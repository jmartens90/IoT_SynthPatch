// octavetrim.h - the maths of the octave (scale) trim guide. Plain C++, PC-testable.
//
// The V/oct output steps through 0 V, 1 V, 2 V ... span V. At each step the oscillator's
// frequency is measured. A perfect 1 V/oct oscillator doubles its frequency every volt, so
//   deviation at octave k = 1200 * log2(f_k / f_0) - 1200 * k     (cents)
// is 0 everywhere. If the octaves are too WIDE (each one a bit more than 2x) the deviation
// grows with k: the scale trimmer is set too high. Too NARROW: it shrinks.
//
// scale() = cents per octave, the best straight line through the deviations (least squares,
// through 0). That is the number to trim to 0 with the scale trimmer.
// hf()    = how far the top point is from that line. A clearly flat top octave (negative)
//           while the rest is straight is the typical "high frequency" droop: that is what the
//           HF trimmer (CEM3340 and most VCOs have one) is for. Trim scale first, then HF.
#pragma once
#include <algorithm>
#include <cmath>

class OctaveTrim {
 public:
  static constexpr int MAX = 6;  // up to 5 octaves (6 points)
  void reset(int span) {
    span_ = span < 1 ? 1 : (span > MAX - 1 ? MAX - 1 : span);
    for (double &f : hz_) f = 0;
    for (double &n : noise_) n = 0;
  }
  // A new measurement of octave k. It is averaged with the earlier ones (half/half, in cents),
  // and noise() remembers how much it moved, so you can see what is measurement noise.
  void set(int k, double hz) {
    if (k < 0 || k > span_ || hz <= 0) return;
    if (hz_[k] > 0) {
      double move = 1200.0 * std::fabs(std::log2(hz / hz_[k]));
      noise_[k] = noise_[k] > 0 ? noise_[k] * 0.7 + move * 0.3 : move;
      hz_[k] = std::sqrt(hz_[k] * hz);  // the average of the two pitches (geometric mean)
    } else {
      hz_[k] = hz;
    }
  }
  // Typical change between two sweeps, in cents (the biggest of all octaves).
  double noise() const {
    double n = 0;
    for (int k = 0; k <= span_; k++) n = std::max(n, noise_[k]);
    return n;
  }
  int span() const { return span_; }
  bool have(int k) const { return hz_[k] > 0; }
  double hz(int k) const { return hz_[k]; }
  // Deviation of octave k in cents (needs points 0 and k)
  double dev(int k) const { return have(0) && have(k) ? 1200.0 * std::log2(hz_[k] / hz_[0]) - 1200.0 * k : 0; }
  bool ready() const {  // at least the bottom and two more points
    int n = 0;
    for (int k = 1; k <= span_; k++) n += have(k);
    return have(0) && n >= 2;
  }
  // With 3 or more octaves the top one is left out of the scale line, so an HF droop at the
  // top doesn't pull the scale reading (you'd trim the scale wrong to hide the droop).
  double scale() const {
    double sxy = 0, sxx = 0;
    int top = span_ >= 3 ? span_ - 1 : span_;
    for (int k = 1; k <= top; k++)
      if (have(k)) {
        sxy += k * dev(k);
        sxx += (double)k * k;
      }
    return sxx > 0 ? sxy / sxx : 0;
  }
  double hf() const { return have(span_) ? dev(span_) - scale() * span_ : 0; }

 private:
  int span_ = 3;
  double hz_[MAX] = {}, noise_[MAX] = {};
};
