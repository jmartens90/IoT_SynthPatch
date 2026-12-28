// Measures the frequency of ONE known note very precisely (v3.48), also a low one like A0 (27.5 Hz).
//
// The normal counter (freq.cpp) looks at the moments the wave crosses zero. A little noise or a wave
// with a slow slope moves those moments, and a low note has only a few of them. In the 88-note test we
// know which note to expect, so there is a better way:
//
//   1. Make a perfect sine and cosine of the expected note, and multiply the input with both. What is
//      left after averaging is the PHASE of the oscillator against that perfect note. All other
//      frequencies (its harmonics, hum, noise, clicks) average away.
//   2. If the oscillator is exactly in tune, the phase stands still. If it is sharp, the phase runs
//      ahead: 1 turn per second = 1 Hz too high. So the frequency error is the SLOPE of the phase.
//   3. fit() draws the best straight line through all phases and also says how sure that slope is.
//
// The averaging uses a Hann window (it fades in and out) of 8 periods, and two of them that overlap by
// half, so a new phase comes every 4 periods. The expected note may be up to 150 cents wrong.
// Plain C++ without Arduino: tested on a PC with tools/test_keydrift.cpp.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace tonemeter {

struct Point {  // some phases averaged: at most 40 of these per second
  float t;      // seconds since start()
  float level;  // peak of the fundamental, 1 = full scale of the ADC
  double turns; // the phase, counted on: 1 = a whole period ahead
};

class Meter {
 public:
  void start(double hz, double sampleRate) {
    hz_ = hz, rate_ = sampleRate;
    len_ = std::max<int>(16, (int)std::lround(8 * sampleRate / hz) & ~1);
    half_ = len_ / 2;
    step_ = {(float)std::cos(TAU * hz / rate_), (float)std::sin(TAU * hz / rate_)};
    fade_ = {(float)std::cos(TAU / len_), (float)std::sin(TAU / len_)};
    total_ = 0, n_ = 0, blocks_ = 0;
    a_ = b_ = {0, 0};
    haveLast_ = false, turns_ = 0;
    nAvg_ = 0, sumT_ = sumTurns_ = sumLevel_ = 0;
    on_ = true;
    align();
  }
  void stop() { on_ = false; }
  bool on() const { return on_; }
  double hz() const { return hz_; }

  // One sample. True = out is a new point
  inline bool add(float x, Point &out) {
    const float re = x * ref_.c, im = -x * ref_.s;
    const float wa = 0.5f - 0.5f * win_.c, wb = 1 - wa;
    a_.c += re * wa, a_.s += im * wa;
    b_.c += re * wb, b_.s += im * wb;
    turn(ref_, step_), turn(win_, fade_);
    if (++n_ == half_) return block(b_, total_, out);  // b runs from half to half
    if (n_ < len_) return false;
    total_ += len_;
    n_ = 0;
    align();
    return block(a_, total_ - half_, out);
  }

 private:
  static constexpr double TAU = 6.283185307179586;
  struct Pair {
    float c, s;
  };
  static inline void turn(Pair &p, const Pair &by) {
    const float c = p.c * by.c - p.s * by.s;
    p.s = p.s * by.c + p.c * by.s, p.c = c;
  }
  // Start of a block: the exact phase again, so rounding errors don't add up. The tiny error inside a
  // block is the same in every block, and only differences between blocks count.
  void align() {
    const double at = std::fmod(hz_ * ((double)total_ / rate_), 1.0) * TAU;
    ref_ = {(float)std::cos(at), (float)std::sin(at)};
    win_ = {1, 0};
  }
  bool block(Pair &p, int64_t centre, Point &out) {
    const Pair v = p;
    p = {0, 0};
    if (++blocks_ == 1) return false;  // b was only half filled the first time
    const float phase = std::atan2(v.s, v.c) / (float)TAU;
    if (haveLast_) {
      float d = phase - last_;
      d -= std::round(d);  // the shortest way round
      turns_ += d;
    }
    last_ = phase, haveLast_ = true;
    if (!nAvg_) firstT_ = centre / rate_;
    nAvg_++;
    sumT_ += centre / rate_, sumTurns_ += turns_;
    sumLevel_ += std::sqrt(v.c * v.c + v.s * v.s) * 4 / len_;
    if ((centre + half_) / rate_ - firstT_ < 0.025) return false;
    out = {(float)(sumT_ / nAvg_), (float)(sumLevel_ / nAvg_), sumTurns_ / nAvg_};
    nAvg_ = 0, sumT_ = sumTurns_ = sumLevel_ = 0;
    return true;
  }

  bool on_ = false, haveLast_ = false;
  double hz_ = 0, rate_ = 48000, turns_ = 0, firstT_ = 0;
  double sumT_ = 0, sumTurns_ = 0, sumLevel_ = 0;
  int64_t total_ = 0;
  int len_ = 0, half_ = 0, n_ = 0, blocks_ = 0, nAvg_ = 0;
  float last_ = 0;
  Pair ref_{1, 0}, win_{1, 0}, step_{1, 0}, fade_{1, 0}, a_{0, 0}, b_{0, 0};
};

struct Fit {
  bool ok = false;
  double hz = 0;
  double sure = 0;     // standard error of hz, in cents
  double halves = 0;   // second half against the first half, in cents: is it still sliding?
  double jitter = 0, spread = 0;  // of four parts of the measurement: standard deviation, highest - lowest (ct)
  float level = 0;
  int jumps = 0;       // steps in the phase that were taken out (samples that got lost, a click)
};

// The frequency from n points around `hz` (what the meter was started with). Changes `turns` when there
// are jumps in it. work = room for n floats.
inline Fit fit(Point *p, int n, double hz, float *work) {
  Fit f;
  if (n < 5) return f;
  // Jumps: a step that is far from the usual one gets the usual size
  auto slope = [&](int i) { return (float)((p[i + 1].turns - p[i].turns) / (p[i + 1].t - p[i].t)); };
  for (int i = 0; i < n - 1; i++) work[i] = slope(i);
  std::nth_element(work, work + (n - 1) / 2, work + n - 1);
  const float mid = work[(n - 1) / 2];
  for (int i = 0; i < n - 1; i++) work[i] = std::fabs(slope(i) - mid);
  std::nth_element(work, work + (n - 1) / 2, work + n - 1);
  const float far = std::max(8 * 1.48f * work[(n - 1) / 2], (float)(hz * 0.0006));  // at least 1 cent
  double shift = 0, before = p[0].turns;
  for (int i = 1; i < n; i++) {
    const double dt = p[i].t - p[i - 1].t, step = p[i].turns - before;
    before = p[i].turns;
    if (std::fabs(step / dt - mid) > far) shift += mid * dt - step, f.jumps++;
    p[i].turns += shift;
  }
  // The best straight line through the points from..to
  double res = 0;
  auto line = [&](int from, int to, bool rest) {
    const int k = to - from;
    double mt = 0, mp = 0, tt = 0, tp = 0;
    for (int i = from; i < to; i++) mt += p[i].t, mp += p[i].turns;
    mt /= k, mp /= k;
    for (int i = from; i < to; i++) tt += (p[i].t - mt) * (p[i].t - mt), tp += (p[i].t - mt) * (p[i].turns - mp);
    const double s = tp / tt;
    if (rest) {
      double sq = 0;
      for (int i = from; i < to; i++) {
        const double e = p[i].turns - mp - s * (p[i].t - mt);
        sq += e * e;
      }
      res = std::sqrt(sq / std::max(1, k - 2) / tt);
    }
    return s;
  };
  const double s = line(0, n, true);
  const double ct = 1731.234 / hz;  // cents per Hz here
  f.hz = hz + s;
  f.sure = res * ct * 1.5;  // neighbours share half of their samples: a bit less sure than it looks
  f.halves = (line(n / 2, n, false) - line(0, (n + 1) / 2, false)) * ct;
  double lo = 1e9, hi = -1e9, sum = 0, sq = 0;
  const int parts = n >= 12 ? 4 : 2;
  for (int k = 0; k < parts; k++) {
    const double v = line(k * n / parts, (k + 1) * n / parts, false) * ct;
    lo = std::min(lo, v), hi = std::max(hi, v), sum += v, sq += v * v;
  }
  f.spread = hi - lo;
  f.jitter = std::sqrt(std::max(0.0, (sq - sum * sum / parts) / (parts - 1)));
  for (int i = 0; i < n; i++) f.level += p[i].level / n;
  f.ok = f.jumps * 5 <= n;
  return f;
}

}  // namespace tonemeter
