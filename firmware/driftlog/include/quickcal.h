// Quick Cal (v3.61): somebody turned the SCALE screw of an oscillator. How much does the correction have to change?
//
// It plays C4, C2 .. C7, C4 with the correction that is in use now, on both oscillators at once, three times
// (the second time downwards), and measures what is STILL wrong. The two C4's around it take off the drift.
// Then it draws the best straight line through "octaves from C4" (x) and "cents wrong" (y):
//
//   slope = sum(xy) / sum(xx)   with the averages taken off first (linear regression)
//   slope > 0: the octaves are too wide -> the trim goes down by the slope:   suggested = trim - slope
//
// It takes about 45 seconds. The 88 numbers of the table stay as they are: a screw only tilts the line. If what
// is left after the line is still big, the shape itself changed, and only a new 88-key test can repair that.
//
// Only maths and a state machine: tested with tools/test_quickcal.cpp. src/octdrift.cpp plays it.
#pragma once
#include "keydrift.h"
#include "thermal.h"

namespace quickcal {
using keydrift::OSCS;
using keydrift::Point;
constexpr int NOTES = 6, STEPS = 8, PASSES = 3;
constexpr int KEY[NOTES] = {36, 48, 60, 72, 84, 96};  // C2 .. C7
constexpr double LEFT_OK = 3;   // cents (RMS) next to the line: more = the shape changed
constexpr double SHAKY = 2;     // cents between the passes: more = something moved meanwhile
inline double octavesOf(int note) { return (KEY[note] - 60) / 12.0; }

struct Model {  // what is measured with. It doesn't change halfway, whatever is imported or turned meanwhile
  thermal::Cal cal;  // with the coefficient and temperature that are in use (thermal::fill)
  thermal::Options opt;
  float trim[OSCS];
};
enum class Verdict : uint8_t { None, Good, Adjust, Curved, Shaky, TooFar, NoSignal };
struct Result {  // of one oscillator
  Verdict verdict = Verdict::None;
  bool usable() const { return verdict == Verdict::Good || verdict == Verdict::Adjust || verdict == Verdict::Curved; }
  bool wantsChange() const { return verdict == Verdict::Adjust || verdict == Verdict::Curved; }
  double ct[NOTES] = {NAN, NAN, NAN, NAN, NAN, NAN};  // still wrong, with C4 taken off (the middle one of the passes)
  double c4 = NAN;         // the whole oscillator is off by
  double slope = NAN;      // ct per octave
  double suggested = NAN;  // the new trim
  double rms = NAN;        // now
  double predicted = NAN;  // with the new trim
  double shaky = NAN;      // the largest difference between two passes
  int good = 0;            // notes
};
inline const char *text(Verdict v) {
  switch (v) {
    case Verdict::Good: return "good";
    case Verdict::Adjust: return "adjust";
    case Verdict::Curved: return "curved, do an 88-key test";
    case Verdict::Shaky: return "not steady, again please";
    case Verdict::TooFar: return "too far, turn SCALE first";
    case Verdict::NoSignal: return "no good signal";
    default: return "";
  }
}

// y[pass][note] = cents wrong with C4 taken off, NAN = no good measurement
inline Result solve(const double y[PASSES][NOTES], float trim) {
  Result r;
  r.shaky = 0;
  double x1 = 0, y1 = 0;
  for (int n = 0; n < NOTES; n++) {
    double v[PASSES];
    int k = 0;
    for (int p = 0; p < PASSES; p++)
      if (std::isfinite(y[p][n])) {  // put it in its place: small to large
        int at = k++;
        for (; at && v[at - 1] > y[p][n]; at--) v[at] = v[at - 1];
        v[at] = y[p][n];
      }
    if (k < 2) continue;  // once is not enough to trust it
    r.ct[n] = k % 2 ? v[k / 2] : (v[k / 2 - 1] + v[k / 2]) / 2;
    r.shaky = std::max(r.shaky, v[k - 1] - v[0]);
    r.good++, x1 += octavesOf(n), y1 += r.ct[n];
  }
  // A line needs both ends
  const bool ends = (std::isfinite(r.ct[0]) || std::isfinite(r.ct[1])) && (std::isfinite(r.ct[4]) || std::isfinite(r.ct[5]));
  if (r.good < 4 || !ends) {
    r.verdict = Verdict::NoSignal;
    return r;
  }
  x1 /= r.good, y1 /= r.good;
  double xy = 0, xx = 0;
  for (int n = 0; n < NOTES; n++)
    if (std::isfinite(r.ct[n])) xy += (octavesOf(n) - x1) * (r.ct[n] - y1), xx += (octavesOf(n) - x1) * (octavesOf(n) - x1);
  r.slope = xy / xx;
  r.suggested = std::round((trim - r.slope) * 100) / 100;  // steps of 0.01, as with the encoder
  double now = 0, then = 0, beside = 0;
  for (int n = 0; n < NOTES; n++) {
    if (!std::isfinite(r.ct[n])) continue;
    const double x = octavesOf(n), after = r.ct[n] + (r.suggested - trim) * x, off = r.ct[n] - y1 - r.slope * (x - x1);
    now += r.ct[n] * r.ct[n], then += after * after, beside += off * off;
  }
  r.rms = std::sqrt(now / r.good), r.predicted = std::sqrt(then / r.good);
  r.verdict = std::fabs(r.suggested) > thermal::MAX_TRIM ? Verdict::TooFar
              : r.shaky > SHAKY                          ? Verdict::Shaky
              : std::sqrt(beside / r.good) > LEFT_OK     ? Verdict::Curved
              : std::fabs(r.slope) < 0.15                ? Verdict::Good
                                                         : Verdict::Adjust;
  return r;
}

// Asks for one voltage after the other, gets the measurements, and has two Results at the end
class Runner {
 public:
  // The model is big, so it is filled in here, in place, before start()
  Model model{};
  void start(uint32_t ms) {
    for (auto &p : y_)
      for (auto &o : p)
        for (double &v : o) v = NAN;
    for (int o = 0; o < OSCS; o++) off_[o] = NAN, slope_[o] = 0, before_[o] = 0;
    pass_ = step_ = 0, fresh_ = true, began_ = ms;
    note_.restart();
  }
  void stop() { step_ = -1, note_.stop(); }
  bool running() const { return step_ >= 0; }
  int done() const { return running() ? pass_ * STEPS + step_ : 0; }  // of PASSES * STEPS
  int key() const { return KEY[noteOf(step_)]; }
  const Result &result(int o) const { return result_[o]; }

  bool wantsNote() const { return running() && fresh_; }
  // Which voltage each jack must get. hint = the frequency that is heard now at C4 (0 = unknown)
  void prepare(float tempC, const float hint[OSCS], float volts[OSCS]) {
    const int k = key();
    const double x = (k - 60) / 12.0;
    for (int o = 0; o < OSCS; o++) {
      const thermal::Correction c = thermal::correct(model.cal, model.opt, o, k, tempC, 0, model.trim[o]);
      volts[o] = volts_[o] = keydrift::voltsOf(k) + c.volts();
      double ct = 0;  // where to look for it: as far off as the notes before it
      if (std::isfinite(off_[o])) ct = off_[o] + slope_[o] * x;
      else if (hint[o] > 0 && std::fabs(std::log2(hint[o] / 261.625565)) < 0.8) ct = 1200 * std::log2(hint[o] / 261.625565);
      expect_[o] = keydrift::targetHz(k) * std::pow(2.0, ct / 1200);
    }
  }
  void began(const uint32_t fastSeq[OSCS], const uint16_t dac[OSCS], const bool clipped[OSCS], uint32_t ms) {
    fresh_ = false;
    float jump = 0;
    for (int o = 0; o < OSCS; o++) jump = std::max(jump, std::fabs(volts_[o] - before_[o])), before_[o] = volts_[o];
    note_.began(key(), expect_, keydrift::waitFor(500, 0, jump), fastSeq, dac, clipped, ms, began_);
  }
  bool wantsMeter(int i, uint32_t ms, double &hz) { return note_.wantsMeter(i, ms, hz); }
  bool listening(int i) const { return note_.listening(i); }
  void add(int i, const tonemeter::Point &p, uint32_t ms) { note_.add(i, p, ms); }
  void rough(int i, uint32_t seq, bool ok, float hz, float vpp) { note_.rough(i, seq, ok, hz, vpp); }
  // Every few ms. True = ready, look at result()
  bool tick(uint32_t ms) {
    if (!running() || fresh_ || !note_.tick(ms)) return false;
    for (int o = 0; o < OSCS; o++) {
      const Point &p = note_.point(o);
      ct_[o][step_] = p.valid() ? 1200 * std::log2(p.hz / keydrift::targetHz(key())) : NAN;
      at_[o][step_] = p.atMs;
      learn(o);
    }
    fresh_ = true;
    if (++step_ < STEPS) return false;
    for (int o = 0; o < OSCS; o++) endPass(o);
    step_ = 0;
    if (++pass_ < PASSES) return false;
    stop();
    for (int o = 0; o < OSCS; o++) {
      result_[o] = solve(y_[o], model.trim[o]);
      result_[o].c4 = off_[o];
    }
    return true;
  }

 private:
  // C4, then the six notes up or down, then C4
  int noteOf(int step) const { return step == 0 || step == STEPS - 1 ? 2 : pass_ % 2 ? NOTES - step : step - 1; }
  void learn(int o) {  // only for where to look for the next note
    const double v = ct_[o][step_], x = octavesOf(noteOf(step_));
    if (!std::isfinite(v)) return;
    if (x == 0) off_[o] = v;
    else if (std::isfinite(off_[o])) slope_[o] = (v - off_[o]) / x;
  }
  void endPass(int o) {
    const double a = ct_[o][0], b = ct_[o][STEPS - 1], span = (double)at_[o][STEPS - 1] - at_[o][0];
    if (!std::isfinite(a) && !std::isfinite(b)) return;
    for (int s = 1; s < STEPS - 1; s++) {
      const double part = std::isfinite(a) && std::isfinite(b) && span > 0 ? ((double)at_[o][s] - at_[o][0]) / span : std::isfinite(a) ? 0 : 1;
      const double c4 = (part < 1 ? a * (1 - part) : 0) + (part > 0 ? b * part : 0);
      y_[o][pass_][noteOf(s)] = ct_[o][s] - c4;
    }
  }
  int step_ = -1, pass_ = 0;
  bool fresh_ = false;
  uint32_t began_ = 0;
  float volts_[OSCS] = {}, before_[OSCS] = {};
  double expect_[OSCS] = {}, off_[OSCS] = {}, slope_[OSCS] = {};
  double ct_[OSCS][STEPS] = {}, y_[OSCS][PASSES][NOTES] = {};
  uint32_t at_[OSCS][STEPS] = {};
  Result result_[OSCS];
  keydrift::NoteMeter note_;
};

// ---- for the screen and the web page
enum class Phase : uint8_t { None, Measuring, Suggest, Verifying, Verified, Failed };
struct Live {
  Phase phase = Phase::None;
  int done = 0, key = 60;        // while it measures: of PASSES * STEPS
  Result now[OSCS];              // the last measurement
  double before[OSCS] = {NAN, NAN}, predicted[OSCS] = {NAN, NAN};  // RMS before Apply, and what it promised
  float trim[OSCS] = {0, 0};     // that it was measured with
  const char *note = "";
  bool busy() const { return phase == Phase::Measuring || phase == Phase::Verifying; }
  bool canApply() const { return (phase == Phase::Suggest || phase == Phase::Verified) && (now[0].wantsChange() || now[1].wantsChange()); }
};
}  // namespace quickcal
