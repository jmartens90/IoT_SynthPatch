// vcocal.h - VCO calibration: measures how well an oscillator tracks 1 V/oct, and says which
// trimmer to turn. Plain C++ (no Arduino code), so it is tested on a PC (tools/test_vcocal.cpp).
//
// How a measurement works (the firmware page drives this, see TrimPage in ui.cpp):
//   - The V/oct jack goes through points 0, 1, 2 ... span volts above the lowest one, always
//     upwards, one octave at a time. After every step the page waits (settling), then hands
//     every 0.25 s frequency reading to addReading(). endPoint() turns those into one value:
//     the MEDIAN, plus how much the readings spread (median absolute deviation, in cents).
//     A point with too few valid readings is NO SIGNAL; one that spreads more than
//     jitterMax is UNSTABLE (an LFO on FM, a loose cable...). Bad points are never used.
//   - After the top point, analyse() computes for every interval k-1 -> k
//       width      = 1200 * log2(f_k / f_k-1)            (cents, 1200 = perfect octave)
//       octave err = width - 1200
//       cumulative = 1200 * log2(f_k / f_0) - 1200 * k   (how far point k has drifted)
//     and a straight line (least squares) through the LOWER points: its slope - 1200 is the
//     main SCALE error in cents per octave. How far the upper points are off that line
//     (the residuals) is the high-frequency tracking: that's for the HF trimmer.
//
// Diagnosis, in this order (the first that applies wins):
//   1. a bad point                         -> MEASUREMENT INVALID (says which, and why)
//   2. an interval flipped sign vs the last sweep, both beyond tolerance -> UNSTABLE
//   3. |main scale| > tolerance            -> SCALE TOO WIDE / TOO NARROW
//   4. top residual > tolerance            -> HF: top octaves SHARP or FLAT -> HF trim (R50)
//   5. lower intervals of both signs beyond tolerance -> NONLINEAR TRACKING
//   6. everything within tolerance          -> TRACKING OK (and the tune offset, if any)
// A new verdict is only shown when two sweeps in a row agree (hysteresis), so it can't flick
// between NARROW and WIDE from one sweep to the next.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>

class VcoCal {
 public:
  static constexpr int MAXP = 6;  // up to 5 octaves
  enum class PointState : uint8_t { Empty, Ok, NoSignal, Unstable, Limit };
  enum class Verdict : uint8_t { None, Invalid, Unstable, ScaleWide, ScaleNarrow, HfSharp, HfFlat, Nonlinear, Ok };

  struct Config {
    float tol = 3.0f;        // cents: beyond this, "adjust" (excellent <= 1, good <= 3, acceptable <= 5)
    float jitterMax = 3.0f;  // cents of spread inside one point before it counts as unstable
  };

  void reset(int span) {
    span_ = std::max(1, std::min(MAXP - 1, span));
    for (auto &p : pts_) p = Point{};
    havePrev_ = false;
    shown_ = pending_ = Verdict::None;
    nRead_ = nValid_ = 0;
    sweeps_ = 0;
  }
  int span() const { return span_; }
  Config &config() { return cfg_; }
  const Config &config() const { return cfg_; }

  // ---- measuring one point
  void beginPoint() { nRead_ = nValid_ = 0; }
  void addReading(bool valid, double hz) {
    nRead_++;
    if (valid && hz > 0 && nValid_ < MAXR) r_[nValid_++] = hz;
  }
  // atLimit (v3.32): this voltage is at the end of what the DAC can give. Such a point says
  // nothing about the oscillator, so it is never used.
  void endPoint(int k, bool atLimit = false) {
    Point &p = pts_[k];
    if (nValid_ * 2 < nRead_ || nValid_ < 2) {
      p.state = PointState::NoSignal;
      return;
    }
    std::sort(r_, r_ + nValid_);
    double med = nValid_ % 2 ? r_[nValid_ / 2] : std::sqrt(r_[nValid_ / 2 - 1] * r_[nValid_ / 2]);
    double dev[MAXR];
    for (int i = 0; i < nValid_; i++) dev[i] = std::fabs(1200.0 * std::log2(r_[i] / med));
    std::sort(dev, dev + nValid_);
    p.hz = med;
    p.spread = dev[nValid_ / 2] * 1.4826;  // MAD scaled to be like a standard deviation
    p.state = p.spread > cfg_.jitterMax ? PointState::Unstable : PointState::Ok;
    if (atLimit) p.state = PointState::Limit;
  }
  const char *pointProblem(int k) const {
    if (pts_[k].state == PointState::Limit) return "volt limit";
    return pts_[k].state == PointState::NoSignal ? "no signal" : pts_[k].state == PointState::Unstable ? "unstable" : "";
  }

  // ---- results (valid after analyse())
  double hz(int k) const { return pts_[k].hz; }
  double spread(int k) const { return pts_[k].spread; }
  PointState state(int k) const { return pts_[k].state; }
  double cents(int k) const { return 1200.0 * std::log2(pts_[k].hz / pts_[0].hz); }  // vs point 0
  double width(int k) const { return 1200.0 * std::log2(pts_[k].hz / pts_[k - 1].hz); }  // k >= 1
  double octErr(int k) const { return width(k) - 1200.0; }
  double cumulative(int k) const { return cents(k) - 1200.0 * k; }
  double scale() const { return scale_; }       // main scale error, cents per octave
  double residual(int k) const { return resid_[k]; }
  double hf() const { return resid_[span_]; }   // top point vs the main-scale line
  int lowerTop() const { return span_ <= 3 ? std::min(2, span_) : span_ - 2; }  // last point in the scale fit
  int badPoint() const { return bad_; }
  int sweeps() const { return sweeps_; }
  Verdict verdict() const { return shown_; }

  // Call after the top point of a sweep. Returns the verdict that is SHOWN (with hysteresis).
  Verdict analyse() {
    sweeps_++;
    Verdict v = diagnose();
    if (shown_ == Verdict::None || v == Verdict::Invalid) shown_ = v;  // first sweep / bad data: show at once
    else if (v == pending_) shown_ = v;                                // second sweep in a row agrees
    pending_ = v;
    // remember this sweep's interval errors for the sign-flip check
    if (bad_ < 0) {
      for (int k = 1; k <= span_; k++) prevErr_[k] = octErr(k);
      havePrev_ = true;
    }
    return shown_;
  }

  static const char *verdictText(Verdict v) {
    switch (v) {
      case Verdict::Invalid: return "MEASUREMENT INVALID";
      case Verdict::Unstable: return "UNSTABLE MEASUREMENT";
      case Verdict::ScaleWide: return "SCALE TOO WIDE";
      case Verdict::ScaleNarrow: return "SCALE TOO NARROW";
      case Verdict::HfSharp: return "HF: TOP SHARP";
      case Verdict::HfFlat: return "HF: TOP FLAT";
      case Verdict::Nonlinear: return "NONLINEAR TRACKING";
      case Verdict::Ok: return "TRACKING OK";
      default: return "measuring...";
    }
  }
  // Grade of one octave error
  static const char *grade(double err) {
    double a = std::fabs(err);
    return a <= 1 ? "excellent" : a <= 3 ? "good" : a <= 5 ? "ok" : "adjust";
  }

 private:
  Verdict diagnose() {
    bad_ = -1;
    for (int k = 0; k <= span_; k++)
      if (pts_[k].state != PointState::Ok) {
        bad_ = k;
        return Verdict::Invalid;
      }
    // Main scale: least-squares line cents(k) = a + s * k over points 0..lowerTop()
    int m = lowerTop();
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (int k = 0; k <= m; k++) {
      double y = cents(k);
      sx += k;
      sy += y;
      sxx += (double)k * k;
      sxy += k * y;
    }
    int n = m + 1;
    double s = (n * sxy - sx * sy) / (n * sxx - sx * sx);
    double a = (sy - s * sx) / n;
    scale_ = s - 1200.0;
    for (int k = 0; k <= span_; k++) resid_[k] = cents(k) - (a + s * k);

    const double tol = cfg_.tol;
    // 2. an interval that flips between narrow and wide from one sweep to the next
    if (havePrev_)
      for (int k = 1; k <= span_; k++)
        if (std::fabs(octErr(k)) > tol && std::fabs(prevErr_[k]) > tol && (octErr(k) > 0) != (prevErr_[k] > 0))
          return Verdict::Unstable;
    // 3. main scale
    if (std::fabs(scale_) > tol) return scale_ > 0 ? Verdict::ScaleWide : Verdict::ScaleNarrow;
    // 4. high-frequency end bends away from the line
    if (span_ > m && std::fabs(hf()) > tol) return hf() > 0 ? Verdict::HfSharp : Verdict::HfFlat;
    // 5. lower intervals both narrow and wide
    bool neg = false, pos = false;
    for (int k = 1; k <= m; k++) {
      if (octErr(k) < -tol) neg = true;
      if (octErr(k) > tol) pos = true;
    }
    if (neg && pos) return Verdict::Nonlinear;
    return Verdict::Ok;
  }

  struct Point {
    PointState state = PointState::Empty;
    double hz = 0, spread = 0;
  };
  static constexpr int MAXR = 16;
  Config cfg_;
  int span_ = 3;
  Point pts_[MAXP];
  double r_[MAXR] = {};
  int nRead_ = 0, nValid_ = 0;
  double scale_ = 0, resid_[MAXP] = {}, prevErr_[MAXP] = {};
  bool havePrev_ = false;
  int bad_ = -1, sweeps_ = 0;
  Verdict shown_ = Verdict::None, pending_ = Verdict::None;
};
