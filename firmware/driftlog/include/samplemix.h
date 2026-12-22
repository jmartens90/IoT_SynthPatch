// samplemix.h - reading WAV files and mixing drum samples (v3.23). Plain C++, no Arduino, so it
// is tested on a PC: tools/test_samplemix.cpp. The SD card and the DAC side are in sampler.cpp.
//
// Everything plays at one rate: RATE = 20,000 samples a second, mono, 16 bit. A file with another
// rate is converted once, while it is loaded, so that playing it costs as little as possible.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#include <initializer_list>

namespace sampler {

constexpr uint32_t RATE = 20000;            // samples per second, the same as voct::AUDIO_RATE
constexpr uint32_t MAX_LEN = RATE * 4;      // 4 s per sample (160 KB of PSRAM)

// ---------------------------------------------------------------- the WAV header
// A WAV file is a list of chunks: 4 letters, a 32-bit length, then the data. "fmt " says how the
// sound is stored, "data" holds it. Other chunks (names, loop points) are skipped.
struct WavInfo {
  uint16_t channels = 0, bits = 0;
  bool isFloat = false;
  uint32_t rate = 0;
  uint32_t dataAt = 0, dataLen = 0;  // where the sound starts in the file, and its bytes
  uint32_t frameBytes() const { return channels * (bits / 8u); }  // one sample for every channel
};

// b = the start of the file. The numbers in a WAV are little endian (lowest byte first).
inline bool parseWav(const uint8_t *b, size_t len, WavInfo &w) {
  auto u16 = [&](size_t i) { return (uint16_t)(b[i] | b[i + 1] << 8); };
  auto u32 = [&](size_t i) { return (uint32_t)b[i] | (uint32_t)b[i + 1] << 8 | (uint32_t)b[i + 2] << 16 | (uint32_t)b[i + 3] << 24; };
  if (len < 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return false;
  bool fmt = false;
  size_t at = 12;
  while (at + 8 <= len) {
    uint32_t n = u32(at + 4);
    if (!memcmp(b + at, "fmt ", 4) && n >= 16 && at + 24 <= len) {
      uint16_t kind = u16(at + 8);  // 1 = whole numbers, 3 = float, 0xFFFE = "see further on"
      if (kind == 0xFFFE && n >= 26 && at + 34 <= len) kind = u16(at + 32);
      w.channels = u16(at + 10);
      w.rate = u32(at + 12);
      w.bits = u16(at + 22);
      w.isFloat = kind == 3;
      fmt = (kind == 1 && (w.bits == 8 || w.bits == 16 || w.bits == 24 || w.bits == 32)) || (kind == 3 && w.bits == 32);
      if (w.channels < 1 || w.channels > 8 || w.rate < 2000 || w.rate > 200000) fmt = false;
    } else if (!memcmp(b + at, "data", 4)) {
      w.dataAt = (uint32_t)(at + 8);
      w.dataLen = n;
      return fmt && n > 0;
    }
    if (n > 0x7FFFFFFF) return false;  // nonsense length: would wrap around
    at += 8 + n + (n & 1);             // chunks start on an even byte
  }
  return false;
}

// One frame (all channels) as a number -1..+1: the channels are averaged to mono.
inline float frameToMono(const uint8_t *p, const WavInfo &w) {
  float sum = 0;
  for (int c = 0; c < w.channels; c++, p += w.bits / 8) {
    if (w.isFloat) {
      float f;
      memcpy(&f, p, 4);
      sum += f == f ? f : 0;  // f != f only for "not a number"
    } else if (w.bits == 8) sum += (p[0] - 128) / 128.0f;  // 8 bit is the odd one: unsigned
    else if (w.bits == 16) sum += (int16_t)(p[0] | p[1] << 8) / 32768.0f;
    else if (w.bits == 24) sum += (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) / 2147483648.0f;
    else sum += (int32_t)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24) / 2147483648.0f;
  }
  return sum / w.channels;
}

// Converts to RATE while the file streams in: every output sample is the average of the piece of
// input it covers. That average also softens what is too high for 20 kHz.
class Resampler {
 public:
  explicit Resampler(uint32_t rate) : step_((double)RATE / rate) {}
  // out(sample) is called 0, 1 or more times
  template <class F>
  void put(float x, F out) {
    double left = step_;  // how much of an output sample this input sample fills
    while (filled_ + left >= 1.0 - 1e-9) {
      double part = 1.0 - filled_;
      out((float)(acc_ + x * part));
      left -= part;
      acc_ = filled_ = 0;
    }
    if (left > 0) {
      acc_ += x * left;
      filled_ += left;
    }
  }

 private:
  double step_, filled_ = 0, acc_ = 0;
};

inline int16_t toInt16(float x) {
  x = x > 1 ? 1 : x < -1 ? -1 : x;
  return (int16_t)lroundf(x * 32767.0f);
}

// Loud sums are rounded off instead of cut off: below 0.6 nothing changes, above it bends
// towards 1.0. Kick + snare + hat together then stay inside the DAC's range.
inline float softClip(float x) {
  float a = fabsf(x);
  if (a <= 0.6f) return x;
  float y = 0.6f + 0.4f * tanhf((a - 0.6f) / 0.4f);
  return x < 0 ? -y : y;
}

// ---------------------------------------------------------------- the mixer: one voice per pad
class Mixer {
 public:
  static constexpr int VOICES = 8;
  static constexpr int FADE = RATE / 100;     // 10 ms: a hit that is replaced fades out under the new one
  static constexpr uint32_t HOLDOFF = RATE / 200;  // 5 ms: a second trigger this soon is a bouncing contact

  // Starts pad v from the beginning. out: 0 = A, 1 = B, 2 = both.
  // v3.24.1: a pad that is still playing plays on while it fades out, so the change makes no click.
  void trigger(int v, const int16_t *data, uint32_t len, float gain, float semis, int out) {
    Voice &o = v_[v];
    if (o.now.data == data && o.age < HOLDOFF) return;
    retire(o);
    o.now.data = data;
    o.now.len = len;
    o.now.pos = 0;
    o.now.step = (uint32_t)(65536.0f * exp2f(semis / 12.0f));  // 65536 = one sample per sample
    o.now.gain = gain;
    o.age = 0;
    o.out = (uint8_t)out;
  }
  // The memory behind this sample is about to go away: stop reading it at once
  void forget(const int16_t *data) {
    for (Voice &o : v_)
      for (Play *p : {&o.now, &o.old})
        if (p->data == data) stop(o, *p, p == &o.old ? (float)o.fade / FADE : 1.0f);
  }
  // Fills n samples for both jacks, -1..+1. false = it was all silence.
  bool render(float *a, float *b, int n) {
    for (int i = 0; i < n; i++) a[i] = b[i] = 0;
    bool any = false;
    for (Voice &o : v_) {
      if (!o.now.data && !o.old.data && o.tail == 0) continue;
      any = true;
      for (int i = 0; i < n; i++) {
        float x = 0;
        if (o.now.data && !next(o.now, x)) stop(o, o.now, 1);
        if (o.old.data) {
          float y = 0;
          if (o.fade <= 0) o.old.data = nullptr;
          else if (next(o.old, y)) x += y * o.fade-- / FADE;
          else stop(o, o.old, (float)o.fade / FADE);
        }
        o.age++;
        o.tail *= 0.96f;  // gone in ~6 ms
        x += o.tail;
        if (o.out != 1) a[i] += x;
        if (o.out != 0) b[i] += x;
      }
      if (fabsf(o.tail) < 1e-4f) o.tail = 0;
    }
    if (any)
      for (int i = 0; i < n; i++) {
        a[i] = softClip(a[i]);
        b[i] = softClip(b[i]);
      }
    return any;
  }
  uint8_t playing() const {
    uint8_t m = 0;
    for (int i = 0; i < VOICES; i++) m |= v_[i].now.data ? 1 << i : 0;
    return m;
  }

 private:
  struct Play {  // one sample being played
    const int16_t *data = nullptr;
    uint32_t len = 0, step = 65536;
    uint64_t pos = 0;  // 16 bits after the "decimal point"
    float gain = 1, last = 0;
  };
  struct Voice {
    Play now, old;     // the hit, and the one before it that is fading out
    int fade = 0;      // samples left of that fade
    uint32_t age = 0;  // samples since the last trigger
    float tail = 0;    // what is left of a sound that had to stop at once: fades to 0
    uint8_t out = 0;
  };
  // The next sample of p. false = it has ended
  static bool next(Play &p, float &x) {
    uint32_t k = (uint32_t)(p.pos >> 16);
    if (k + 1 >= p.len) return false;
    float f = (p.pos & 0xFFFF) / 65536.0f;  // between two samples: a straight line
    x = p.last = (p.data[k] + (p.data[k + 1] - p.data[k]) * f) / 32768.0f * p.gain;
    p.pos += p.step;
    return true;
  }
  static void stop(Voice &o, Play &p, float level) {
    o.tail += p.last * level;
    p.data = nullptr;
    p.last = 0;
  }
  static void retire(Voice &o) {
    if (!o.now.data) return;
    if (o.old.data) stop(o, o.old, (float)o.fade / FADE);
    o.old = o.now;
    o.fade = FADE;
    o.now.last = 0;
  }
  Voice v_[VOICES];
};

}  // namespace sampler
