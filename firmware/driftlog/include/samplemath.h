// samplemath.h - the small formulas that samplemix.h and distort.h share. Plain C++.
#pragma once
#include <math.h>

// Small functions in the innermost loops: always written out in place, a call would cost more than the work
#define HOT __attribute__((always_inline))

namespace sampler {

// Distortion: a soft S-curve (close to tanh, but cheap), flat at +-1 from +-3 on
HOT inline float saturate(float x) {
  if (x > 3) return 1;
  if (x < -3) return -1;
  return x * (27 + x * x) / (27 + 9 * x * x);
}
// Loud sums are rounded off instead of cut off: below 0.6 nothing changes, above it bends
// towards 1.0. Kick + snare + hat together then stay inside the DAC's range.
// (v3.28: with saturate() instead of tanhf(), which cost more than playing the sample itself)
HOT inline float softClip(float x) {
  const float a = fabsf(x);
  if (a <= 0.6f) return x;
  const float y = 0.6f + 0.4f * saturate((a - 0.6f) * 2.5f);
  return x < 0 ? -y : y;
}

}  // namespace sampler
