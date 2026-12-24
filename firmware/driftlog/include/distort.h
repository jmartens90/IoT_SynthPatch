// distort.h - the distortion block for the samples (v3.39). Plain C++, tested on a PC with
// tools/test_distort.cpp.
//
// It works on the sum of the pads that are patched into it, one block of samples at a time. A
// distortion is one small formula per sample, so it costs about as much as one extra pad.
#pragma once
#include <math.h>
#include <stdint.h>

#include "samplemath.h"

namespace distort {

enum class Type : uint8_t { Soft, Hard, Fold, Crush, COUNT };
constexpr const char *TYPE_NAMES[] = {"Soft", "Hard", "Fold", "Crush"};
static_assert(sizeof(TYPE_NAMES) / sizeof(TYPE_NAMES[0]) == (int)Type::COUNT, "a name per type");

struct Set {
  Type type = Type::Soft;
  float drive = 0.4f, mix = 1, level = 0.8f;  // 0..1
};

class Distortion {
 public:
  // Changes x[0..n-1] in place. The sliders glide to their new place: a jump would be a click.
  void process(float *x, int n, const Set &s) {
    const float d = clamp(s.drive);
    const float to[4] = {1 + d * d * 30, clamp(s.mix), clamp(s.level), powf(2.0f, 1 + (1 - d) * 11)};
    float inc[4];
    for (int k = 0; k < 4; k++) {
      if (!ready_) now_[k] = to[k];
      inc[k] = (to[k] - now_[k]) * (0.25f / n);
    }
    ready_ = true;
    const int hold = 1 + (int)(d * d * 20);  // Crush: how many samples it stands still
    for (int i = 0; i < n; i++) {
      const float g = now_[0];
      float y;
      switch (s.type) {
        case Type::Hard: {  // cut off flat
          y = x[i] * g;
          y = y > 1 ? 1 : y < -1 ? -1 : y;
          break;
        }
        case Type::Fold: {  // what goes over the edge comes back: a triangle, up and down again
          float t = x[i] * g * 0.25f + 0.25f;
          t -= floorf(t);
          y = t < 0.5f ? 4 * t - 1 : 3 - 4 * t;
          break;
        }
        case Type::Crush:  // few steps in height and in time, like an old sampler
          if (++age_ >= hold) {
            age_ = 0;
            const float v = x[i] * now_[3];
            held_ = (float)(int)(v + (v < 0 ? -0.5f : 0.5f)) / now_[3];
          }
          y = held_;
          break;
        default: y = sampler::saturate(x[i] * g); break;
      }
      x[i] = (x[i] + (y - x[i]) * now_[1]) * now_[2];
      for (int k = 0; k < 4; k++) now_[k] += inc[k];
    }
  }

 private:
  static float clamp(float v) { return v > 0 ? (v < 1 ? v : 1) : 0; }
  float now_[4] = {1, 1, 1, 4096};  // gain, mix, level, steps
  bool ready_ = false;
  int age_ = 0;
  float held_ = 0;
};

}  // namespace distort
