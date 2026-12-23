// noise.h - noise in colours (v3.38). Pure C++, tested on a PC with tools/test_noise.cpp.
//
// White noise has the same power at every frequency. The other colours are white noise through a
// small filter:
//   pink:  -3 dB per octave, "natural" noise (wind, rain). Also the most musical random voltage
//   brown: -6 dB per octave, a random walk: every value is the last one plus a small step
//   blue:  +3 dB per octave, only fast wobbles
// All of them stay inside -1..+1. The engine asks for one value per ms, so this is noise for
// voltages (modulation, S&H), with nothing above 500 Hz in it. It is not a hiss for the ears.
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

}  // namespace noise
