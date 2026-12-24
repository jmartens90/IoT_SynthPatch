// noise.h - noise in colours (v3.38). Pure C++, tested on a PC with tools/test_noise.cpp.
//
// White noise has the same power at every frequency. The other colours are white noise through a
// small filter:
//   pink:  -3 dB per octave, "natural" noise (wind, rain). Also the most musical random voltage
//   brown: -6 dB per octave, a random walk: every value is the last one plus a small step
//   blue:  +3 dB per octave, only fast wobbles
// All of them stay inside -1..+1. How bright it sounds depends on how often you ask for a value:
//   the engine asks once per ms: noise for voltages (modulation, S&H), with nothing above 500 Hz
//   Hiss asks 20000 times a second (v3.46): noise for the ears, up to 10 kHz. It plays on a jack
//   that has a Noise module on it, together with the samples (sampler.cpp)
#pragma once
#include <stdint.h>

namespace noise {

enum class Type : uint8_t { White, Pink, Brown, Blue, COUNT };
constexpr const char *TYPE_NAMES[] = {"White", "Pink", "Brown", "Blue"};
static_assert(sizeof(TYPE_NAMES) / sizeof(TYPE_NAMES[0]) == (int)Type::COUNT, "a name per type");

class Noise {
 public:
  // white = a new random value, -1..+1
  float tick(Type t, float white) {
    switch (t) {
      case Type::Pink: return clip(pink(white) * 1.3f);
      case Type::Blue: {  // the difference between two pink values goes up instead of down
        const float p = pink(white), d = p - lastPink_;
        lastPink_ = p;
        return clip(d * 1.6f);
      }
      case Type::Brown:  // the pull back to 0 (0.995) keeps the walk from drifting away
        brown_ = clip(brown_ * 0.995f + white * 0.06f);
        return brown_;
      default: return white;
    }
  }

 private:
  static float clip(float v) { return v < -1 ? -1 : v > 1 ? 1 : v; }
  // Pink = the sum of a few slow and fast averages of white noise (Paul Kellet's "economy" filter)
  float pink(float w) {
    a_ = 0.99765f * a_ + w * 0.0990460f;
    b_ = 0.96300f * b_ + w * 0.2965164f;
    c_ = 0.57000f * c_ + w * 1.0526913f;
    return (a_ + b_ + c_ + w * 0.1848f) * 0.25f;
  }
  float a_ = 0, b_ = 0, c_ = 0, lastPink_ = 0, brown_ = 0;
};

// Noise at the speed of sound, for one jack
class Hiss {
 public:
  // Adds n values to y. level and offset glide to their new value during the block, because a jump
  // is a click.
  void add(Type t, float level, float offset, float *y, int n) {
    const float dl = (level - level_) / n, dof = (offset - offset_) / n;
    for (int i = 0; i < n; i++) {
      level_ += dl;
      offset_ += dof;
      y[i] += offset_ + level_ * noise_.tick(t, white());
    }
    level_ = level;
    offset_ = offset;
  }
  bool silent() const { return level_ == 0 && offset_ == 0; }

 private:
  // "xorshift": three shifts give the next random number, much faster than asking the chip for one
  float white() {
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return (int32_t)seed_ * (1.0f / 2147483648.0f);
  }
  uint32_t seed_ = 2463534242u;
  float level_ = 0, offset_ = 0;
  Noise noise_;
};

}  // namespace noise
