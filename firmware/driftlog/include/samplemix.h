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

// ---------------------------------------------------------------- what a pad does to its sample (v3.27)
constexpr float WHOLE = 4000.0f;  // a decay of 4 s or more = play the whole sample
struct Fx {
  float semis = 0;       // pitch, in semitones
  float stretch = 1;     // length: 2 = twice as long. 0.25..4
  float attack = 0;      // fade in, ms
  float decay = WHOLE;   // time to fade out, ms
  float drive = 0;       // distortion, 0..1
  bool keep = false;     // true: the pitch leaves the length alone. false: like a tape, higher = shorter
};
// Distortion: a soft S-curve (close to tanh, but cheap), flat at +-1 from +-3 on
inline float saturate(float x) {
  if (x > 3) return 1;
  if (x < -3) return -1;
  return x * (27 + x * x) / (27 + 9 * x * x);
}

// ---------------------------------------------------------------- the mixer: one voice per pad
//
// Time stretching: a sample has two speeds. `step` is how fast its wave is read (that is the pitch),
// `adv` how fast we move through the sound (that is the length). When they are equal it simply plays.
// When not, the reading head drifts away from where we should be, so every 25 ms a second head starts
// at the right place and we fade over to it. That head first looks around for the spot where the
// wave looks the same as where the first head is, so the two don't cancel each other out (the
// method is called WSOLA). The first 15 ms of a hit are never touched: that is the punch of a drum.
class Mixer {
 public:
  static constexpr int VOICES = 8;
  static constexpr int FADE = RATE / 100;     // 10 ms: a hit that is replaced fades out under the new one
  static constexpr int SOLO = RATE * 15 / 1000;  // stretching: 15 ms on one head,
  static constexpr int XFADE = RATE / 100;       // then 10 ms fading over to the next one
  static constexpr uint32_t HOLDOFF = RATE / 200;  // 5 ms: a second trigger this soon is a bouncing contact

  // Starts pad v from the beginning. out: 0 = A, 1 = B, 2 = both.
  // v3.24.1: a pad that is still playing plays on while it fades out, so the change makes no click.
  void trigger(int v, const int16_t *data, uint32_t len, float gain, float semis, int out) {
    Fx fx;
    fx.semis = semis;
    trigger(v, data, len, gain, fx, out);
  }
  void trigger(int v, const int16_t *data, uint32_t len, float gain, const Fx &fx, int out) {
    Voice &o = v_[v];
    if (o.now.data == data && o.age < HOLDOFF) return;
    retire(o);
    o.now = Play{};
    o.now.data = data;
    o.now.len = len;
    o.now.gain = gain;
    if (fx.attack > 0.05f) {
      o.now.attInc = 1000.0f / (fx.attack * RATE);
      o.now.att = 0;
    }
    o.now.set(fx);
    o.age = 0;
    o.out = (uint8_t)out;
  }
  // Changes the sound of a pad while it plays (a cable moves its pitch, length, decay or drive)
  void change(int v, const Fx &fx) {
    if (v_[v].now.data) v_[v].now.set(fx);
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
    looked_ = false;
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
    uint32_t len = 0;
    uint32_t step = 65536, adv = 65536;  // 65536 = one sample per sample
    uint64_t at = 0;         // where we are in the sound, 16 bits after the "decimal point"
    uint64_t a = 0, b = 0;   // the two heads
    int solo = 0, fade = -1; // samples since head a took over; how far the fade to head b is, -1 = none
    float gain = 1, last = 0;
    float att = 1, attInc = 0, dec = 1, decMul = 1;  // the envelope
    float drive = 0, norm = 1;                       // gain into the S-curve, and back to full level

    void set(const Fx &fx) {
      const float p = exp2f(fx.semis / 12.0f);
      step = (uint32_t)(65536.0f * p);
      adv = fx.stretch == 1.0f && !fx.keep ? step : (uint32_t)(65536.0f * (fx.keep ? 1.0f : p) / fx.stretch);
      // Down to 1/1000 (-60 dB) in `decay` ms: every sample a tiny bit softer
      decMul = fx.decay >= WHOLE ? 1.0f : expf(-6.9078f * 1000.0f / ((fx.decay < 1 ? 1 : fx.decay) * RATE));
      drive = fx.drive > 0.001f ? 1 + fx.drive * fx.drive * 20 : 0;
      norm = drive > 0 ? 1 / saturate(drive) : 1;
    }
    // The wave at position p: between two samples a straight line, after the end silence
    float read(uint64_t p) const {
      const uint32_t k = (uint32_t)(p >> 16);
      if (k + 1 >= len) return 0;
      return (data[k] + (data[k + 1] - data[k]) * ((p & 0xFFFF) / 65536.0f)) / 32768.0f;
    }
    // Where head b must start: near `at`, where the wave looks most like what head a plays next
    uint64_t align() const {
      constexpr int N = 48, EVERY = 8;  // compare 48 points, 8 samples apart
      const int64_t here = (int64_t)(at >> 16), from = (int64_t)(a >> 16);
      const int gap = (int)(((uint64_t)step * EVERY) >> 16) < 1 ? 1 : (int)(((uint64_t)step * EVERY) >> 16);
      auto x = [&](int64_t k) { return k >= 0 && k < (int64_t)len ? data[k] / 32768.0f : 0.0f; };
      auto score = [&](int64_t c) {
        float same = 0, power = 1e-6f;
        for (int i = 0; i < N; i++) {
          const float y = x(c + i * gap);
          same += x(from + i * gap) * y;
          power += y * y;
        }
        return same * fabsf(same) / power;
      };
      const int64_t lo = here - 100 < 60 ? 60 : here - 100, hi = here + 300;  // never the punch again
      int64_t best = here;
      float top = 0;
      auto tryAt = [&](int64_t c) {
        const float s = score(c);
        if (s > top) {
          top = s;
          best = c;
        }
      };
      for (int64_t c = lo; c <= hi; c += 8) tryAt(c);
      const int64_t mid = best;
      if (top > 0)
        for (int64_t c = mid - 6; c <= mid + 6; c += 2)
          if (c != mid && c >= lo) tryAt(c);
      return (uint64_t)best << 16;
    }
  };
  struct Voice {
    Play now, old;     // the hit, and the one before it that is fading out
    int fade = 0;      // samples left of that fade
    uint32_t age = 0;  // samples since the last trigger
    float tail = 0;    // what is left of a sound that had to stop at once: fades to 0
    uint8_t out = 0;
  };
  // The next sample of p. false = it has ended
  bool next(Play &p, float &x) {
    if ((uint32_t)(p.at >> 16) + 1 >= p.len || p.dec < 0.001f) return false;
    float y = p.read(p.a);
    p.a += p.step;
    if (p.adv == p.step && p.fade < 0) {
      p.at = p.a;
    } else {
      p.at += p.adv;
      if (p.fade < 0) {
        // Looking for the right spot is a lot of work: one pad per block, the others wait 1 ms
        if (++p.solo >= SOLO && !looked_) {
          looked_ = true;
          p.b = p.align();
          p.fade = 0;
        }
      } else {
        y += (p.read(p.b) - y) * (p.fade + 1) / (XFADE + 1);
        p.b += p.step;
        if (++p.fade >= XFADE) {
          p.a = p.b;
          p.fade = -1;
          p.solo = 0;
        }
      }
    }
    if (p.drive > 0) y = saturate(y * p.drive) * p.norm;
    if (p.att < 1) {
      y *= p.att;
      p.att += p.attInc;
    } else if (p.decMul < 1) {
      y *= p.dec;
      p.dec *= p.decMul;
    }
    x = p.last = y * p.gain;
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
  bool looked_ = false;  // align() ran in this block
};

}  // namespace sampler
