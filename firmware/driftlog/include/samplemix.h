// samplemix.h - reading WAV files and mixing drum samples (v3.23). Plain C++, no Arduino, so it
// is tested on a PC: tools/test_samplemix.cpp. The SD card and the DAC side are in sampler.cpp.
//
// Everything plays at one rate: RATE = 20,000 samples a second, mono, 16 bit. A file with another
// rate is converted once, while it is loaded, so that playing it costs as little as possible.
#pragma once
#include "Hot.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "distort.h"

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

  // Starts pad v from the beginning. out (the order of patch::PAD_OUT_NAMES): 0 = A, 1 = B, 2 = both,
  // 3 = nowhere, 4..7 = the CV jack: alone, with A, with B, with both. outMask: bit 0 A, 1 B, 2 CV jack.
  static constexpr uint8_t outMask(int out) { return (const uint8_t[]){1, 2, 3, 0, 4, 5, 6, 7}[out & 7]; }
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
    o.now.arrive();
    o.age = 0;
    o.out = outMask(out);
  }
  // Changes the sound of a pad while it plays (a cable moves its pitch, length, decay or drive)
  void change(int v, const Fx &fx) {
    if (v_[v].now.data) v_[v].now.set(fx);
  }
  // The memory behind this sample is about to go away: stop reading it at once
  void forget(const int16_t *data) {
    for (Voice &o : v_) {
      if (o.now.data == data) stop(o, o.now, 1.0f);
      if (o.old.data == data) stop(o, o.old, (float)o.fade / FADE);
    }
  }
  static constexpr int MAX_BLOCK = 32;
  // v3.39: the pads in `pads` (bit n = pad n) go through the distortion, and that goes to `out`
  void setDistortion(uint8_t pads, int out, const distort::Set &set) {
    distPads_ = pads;
    distOut_ = outMask(out);
    distSet_ = set;
  }
  // Fills n (up to MAX_BLOCK) samples for V/oct A, V/oct B and the CV jack, -1..+1. false = it was
  // all silence.
  // v3.28: a pad is worked out a block at a time instead of sample by sample. The checks ("does it
  // stretch? has it a decay?") are then done once per block, and the loops stay short and fast.
  bool render(float *a, float *b, int n) {
    float c[MAX_BLOCK];
    return render(a, b, c, n);
  }
  HOT_PART bool render(float *a, float *b, float *c, int n) {
    float dist[MAX_BLOCK] = {};
    float *const to[3] = {a, b, c};
    for (int i = 0; i < n; i++) a[i] = b[i] = c[i] = 0;
    bool any = false, dirty = false;
    int nr = -1;
    looked_ = false;
    thinOut();
    for (Voice &o : v_) {
      nr++;
      if (!o.now.data && !o.old.data && o.tail == 0) continue;
      any = true;
      float x[MAX_BLOCK] = {}, y[MAX_BLOCK];
      const float tailWas = o.tail;
      if (o.now.data) {
        const int m = run(o.now, x, n);
        if (m < n) end(o, o.now, 1, x, m, n);
      }
      if (o.old.data) {
        const int want = o.fade < n ? o.fade : n, m = run(o.old, y, want);
        for (int i = 0; i < m; i++) x[i] += y[i] * o.fade-- * (1.0f / FADE);
        if (m < want) end(o, o.old, (float)o.fade / FADE, x, m, n);
        else if (o.fade <= 0) o.old.data = nullptr;
      }
      if (tailWas != 0) {  // of a sound that had to stop in an earlier block (gone in ~6 ms)
        float t = tailWas;
        for (int i = 0; i < n; i++) x[i] += t *= 0.96f;
        o.tail += t - tailWas;
      }
      o.age += n;
      if (distPads_ >> nr & 1) {
        dirty = true;
        for (int i = 0; i < n; i++) dist[i] += x[i];
      } else addTo(to, o.out, x, n);
      if (fabsf(o.tail) < 1e-4f) o.tail = 0;
    }
    if (dirty) {
      dist_.process(dist, n, distSet_);
      addTo(to, distOut_, dist, n);
    }
    if (any)
      for (float *y : to)
        for (int i = 0; i < n; i++) y[i] = softClip(y[i]);
    return any;
  }
  // The most pads that may sound together (1..8). When more play, the softest one fades out in 10 ms.
  void setLimit(int n) { limit_ = n < 1 ? 1 : n > VOICES ? VOICES : n; }
  int limit() const { return limit_; }
  uint8_t playing() const {
    uint8_t m = 0;
    for (int i = 0; i < VOICES; i++) m |= v_[i].now.data ? 1 << i : 0;
    return m;
  }

 private:
  // align() compares POINTS points, EVERY samples apart (at the original pitch)
  static constexpr int POINTS = 48, EVERY = 8, MAX_GAP = 16;
  struct Play {  // one sample being played
    const int16_t *data = nullptr;
    uint32_t len = 0;
    uint32_t step = 65536, adv = 65536;  // 65536 = one sample per sample
    uint64_t at = 0;         // where we are in the sound, 16 bits after the "decimal point"
    uint64_t a = 0, b = 0;   // the two heads
    int solo = 0, fade = -1; // samples since head a took over; how far the fade to head b is, -1 = none
    float gain = 1, last = 0;
    float att = 1, attInc = 0, dec = 1, decMul = 1;  // the envelope
    // The S-curve: gain into it, gain after it (back to full level), and how much of it is mixed in.
    // [0] = now, [1] = where it is going: it glides there, because a jump would be a click.
    float pre[2] = {1, 1}, post[2] = {1, 1}, wet[2] = {0, 0};

    void set(const Fx &fx) {
      const float p = exp2f(fx.semis / 12.0f);
      step = (uint32_t)(65536.0f * p);
      adv = fx.stretch == 1.0f && !fx.keep ? step : (uint32_t)(65536.0f * (fx.keep ? 1.0f : p) / fx.stretch);
      // Down to 1/1000 (-60 dB) in `decay` ms: every sample a tiny bit softer
      decMul = fx.decay >= WHOLE ? 1.0f : expf(-6.9078f * 1000.0f / ((fx.decay < 1 ? 1 : fx.decay) * RATE));
      pre[1] = 1 + fx.drive * fx.drive * 20;
      post[1] = 1 / saturate(pre[1]);
      wet[1] = fx.drive >= 0.1f ? 1 : fx.drive * 10;  // the first 10 % of the slider fades it in
    }
    void arrive() {  // a new hit starts with the right drive
      pre[0] = pre[1];
      post[0] = post[1];
      wet[0] = wet[1];
    }
    // The wave at position p: between two samples a straight line, after the end silence
    HOT_PART float read(uint64_t p) const {
      const uint32_t k = (uint32_t)(p >> 16);
      if (k + 1 >= len) return 0;
      return (data[k] + (data[k + 1] - data[k]) * ((float)(uint32_t)(p & 0xFFFF) * (1 / 65536.0f))) * (1 / 32768.0f);
    }
    // Where head b must start: near `at`, where the wave looks most like what head a plays next.
    // v3.28: the piece of sound it searches is first copied from the (slow) PSRAM to `w` in the
    // internal RAM, and compared with whole numbers instead of floats: many times less work.
    uint64_t align(int16_t *w) const {
      const int64_t here = (int64_t)(at >> 16), from = (int64_t)(a >> 16);
      const uint32_t g = (uint32_t)(((uint64_t)step * EVERY) >> 16);
      const int gap = g < 1 ? 1 : g > MAX_GAP ? MAX_GAP : (int)g;
      const int64_t lo = here - 100 < 60 ? 60 : here - 100, hi = here + 300;  // never the punch again
      if (hi < lo) return at;
      const int range = (int)(hi - lo);
      // >> 3 leaves 13 bits: 48 products of 24 bits still fit in 32 bits
      auto x = [&](int64_t k) { return (int16_t)(k >= 0 && k < (int64_t)len ? data[k] >> 3 : 0); };
      for (int i = 0; i < range + 7 + (POINTS - 1) * gap; i++) w[i] = x(lo + i);
      int16_t ref[POINTS];
      for (int i = 0; i < POINTS; i++) ref[i] = x(from + i * gap);
      int best = (int)(here - lo);
      if (best < 0) best = 0;
      float top = 0;
      auto tryAt = [&](int c) {
        int32_t same = 0, power = 1;
        const int16_t *p = w + c;
        for (int i = 0; i < POINTS; i++, p += gap) {
          same += ref[i] * *p;
          power += *p * *p;
        }
        if (same <= 0) return;
        const float s = (float)same * (float)same / (float)power;
        if (s > top) {
          top = s;
          best = c;
        }
      };
      for (int c = 0; c <= range; c += 8) tryAt(c);
      const int mid = best;
      if (top > 0)
        for (int c = mid - 6; c <= mid + 6; c += 2)
          if (c != mid && c >= 0) tryAt(c);
      return (uint64_t)(lo + best) << 16;
    }
  };
  struct Voice {
    Play now, old;     // the hit, and the one before it that is fading out
    int fade = 0;      // samples left of that fade
    uint32_t age = 0;  // samples since the last trigger
    float tail = 0;    // what is left of a sound that had to stop at once: fades to 0
    uint8_t out = 0;
  };
  // The next n samples of p, into y. Fewer than n = it has ended there.
  HOT_PART int run(Play &p, float *y, int n) {
    if (p.dec < 0.001f) return 0;
    int m = 0;
    if (p.adv == p.step && p.fade < 0) {  // it simply plays: one head, one speed
      const int16_t *d = p.data;
      const uint32_t last = p.len ? p.len - 1 : 0, step = p.step;
      uint32_t k = (uint32_t)(p.a >> 16), f = (uint32_t)(p.a & 0xFFFF);
      const float s = 1 / 32768.0f, u = 1 / 65536.0f;
      if ((uint32_t)(p.at >> 16) >= last) return 0;
      for (; m < n && k < last; m++) {
        const int d0 = d[k];
        y[m] = ((float)d0 + (float)(d[k + 1] - d0) * ((float)f * u)) * s;
        f += step;
        k += f >> 16;
        f &= 0xFFFF;
      }
      p.a = p.at = (uint64_t)k << 16 | f;
    } else {
      for (; m < n && (uint32_t)(p.at >> 16) + 1 < p.len; m++) y[m] = stretched(p);
    }
    if (p.wet[0] > 0 || p.wet[1] > 0) {  // drive, gliding to its setting in a few ms
      float v[3] = {p.pre[0], p.post[0], p.wet[0]}, inc[3];
      const float to[3] = {p.pre[1], p.post[1], p.wet[1]};
      for (int k = 0; k < 3; k++) inc[k] = (to[k] - v[k]) * (0.25f / n);
      for (int i = 0; i < m; i++) {
        y[i] += (saturate(y[i] * v[0]) * v[1] - y[i]) * v[2];
        for (int k = 0; k < 3; k++) v[k] += inc[k];
      }
      p.pre[0] = v[0];
      p.post[0] = v[1];
      p.wet[0] = v[2] < 0.001f && p.wet[1] == 0 ? 0 : v[2];
    }
    int i = 0;
    for (; i < m && p.att < 1; i++, p.att += p.attInc) y[i] *= p.att * p.gain;
    if (p.decMul < 1) {
      float g = p.dec * p.gain;
      const float mul = p.decMul;
      for (; i < m; i++, g *= mul) {
        y[i] *= g;
        p.dec *= mul;
      }
    } else {
      const float g = p.gain * p.dec;
      for (; i < m; i++) y[i] *= g;
    }
    if (m) p.last = y[m - 1];
    return m;
  }
  // One sample of a sound that is made longer or shorter
  HOT_PART float stretched(Play &p) {
    float y = p.read(p.a);
    p.a += p.step;
    p.at += p.adv;
    if (p.fade < 0) {
      // Looking for the right spot is the most work: one pad per block, the others wait 1 ms
      if (++p.solo >= SOLO && !looked_) {
        looked_ = true;
        p.b = p.align(window_);
        p.fade = 0;
      }
    } else {
      y += (p.read(p.b) - y) * (p.fade + 1) * (1.0f / (XFADE + 1));
      p.b += p.step;
      if (++p.fade >= XFADE) {
        p.a = p.b;
        p.fade = -1;
        p.solo = 0;
      }
    }
    return y;
  }
  // p ended at sample m of this block: what is left of its level fades to 0 from there
  static void end(Voice &o, Play &p, float level, float *x, int m, int n) {
    float t = p.last * level;
    for (int i = m; i < n; i++) x[i] += t *= 0.96f;
    o.tail += t;
    p.data = nullptr;
    p.last = 0;
  }
  static void addTo(float *const to[3], uint8_t mask, const float *x, int n) {
    for (int k = 0; k < 3; k++)
      if (mask >> k & 1)
        for (int i = 0; i < n; i++) to[k][i] += x[i];
  }
  void thinOut() {
    for (;;) {
      int count = 0;
      Voice *soft = nullptr;
      float least = 1e9f;
      for (Voice &o : v_) {
        if (!o.now.data) continue;
        count++;
        const float loud = o.now.gain * o.now.dec * (o.age < (uint32_t)SOLO ? 10 : 1);  // a new hit stays
        if (loud < least) {
          least = loud;
          soft = &o;
        }
      }
      if (count <= limit_) return;
      retire(*soft);
      soft->now.data = nullptr;
    }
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
  int limit_ = VOICES;
  uint8_t distPads_ = 0, distOut_ = 0;
  distort::Set distSet_;
  distort::Distortion dist_;
  bool looked_ = false;  // align() ran in this block
  int16_t window_[400 + 7 + (POINTS - 1) * MAX_GAP];  // its workspace (2.3 KB)
};

}  // namespace sampler
