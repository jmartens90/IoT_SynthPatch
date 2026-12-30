// The multi-octave drift test (v3.47): does warming up only move the pitch of an oscillator, or
// also the width of its octaves? Every few minutes both oscillators play C4 C2 C3 C4 C5 C6 C7 C4
// with exact, uncorrected voltages (C4 = 0 V, 1 V per octave) and each note is measured for a second.
//
// This header is only the measuring and the maths, so it can be tested on a PC
// (tools/test_octdrift.cpp). src/octdrift.cpp holds the jacks, keeps the time and writes the file.
//
// C++ lesson: Runner is a STATE MACHINE. It never waits: every call to add() or tick() does a tiny
// step and returns, so WiFi, screen and logging carry on while a sweep runs.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace octdrift {

constexpr int STEPS = 8, OSCS = 2, OCTAVES = 5;
constexpr uint8_t NOTES[STEPS] = {60, 36, 48, 60, 72, 84, 96, 60};
constexpr const char *NOTE_NAMES[STEPS] = {"C4", "C2", "C3", "C4", "C5", "C6", "C7", "C4"};
constexpr int LAST = STEPS - 1;             // the final C4
constexpr int LADDER[OCTAVES + 1] = {1, 2, 3, 4, 5, 6};  // the steps C2 .. C7
constexpr float voltsOf(int step) { return (NOTES[step] - 60) / 12.0f; }
inline double targetHz(int step) { return 440.0 * std::pow(2.0, (NOTES[step] - 69) / 12.0); }

struct Config {
  uint32_t intervalS = 300;
  uint32_t durationS = 86400;  // 0 = until you stop it
  uint32_t settleMs = 2000;
};
// v3.48: which test. All 88 keys (keydrift.h) take about 3 minutes and find out the waiting time themselves
struct Plan : Config {
  bool keys = false;
  bool ab = false;  // v3.59: the thermal validation (abtest.h): all keys, raw and compensated. Then keys is true too
  static Plan standard(bool keys, bool ab = false) {
    Plan p;
    p.keys = keys || ab, p.ab = ab;
    if (p.keys) p.intervalS = 600, p.settleMs = 500;
    if (ab) p.durationS = 48 * 3600;
    return p;
  }
};
inline Config checked(Config c) {
  c.intervalS = std::min<uint32_t>(3600, std::max<uint32_t>(60, c.intervalS));
  c.durationS = std::min<uint32_t>(14 * 86400, c.durationS);
  c.settleMs = std::min<uint32_t>(5000, std::max<uint32_t>(250, c.settleMs));
  return c;
}

inline Plan checked(Plan p) {
  static_cast<Config &>(p) = checked(static_cast<Config>(p));
  if (p.keys) p.intervalS = std::max<uint32_t>(240, p.intervalS);
  return p;
}

// ---- what goes into the file: 288 bytes per sweep, 83 KB for 24 hours
namespace flag {  // of one measurement
constexpr uint8_t NO_SIGNAL = 1;   // no usable reading at all: hz is NAN, never 0
constexpr uint8_t UNSTABLE = 2;    // the readings were too far apart
constexpr uint8_t CLIPPED = 4;     // the DAC could not make this voltage
constexpr uint8_t RETRIED = 8;     // measured again (only a remark)
constexpr uint8_t FAR = 16;        // more than 100 ct off (only a remark): really tuned to C4 at 0 V?
constexpr uint8_t INVALID = NO_SIGNAL | UNSTABLE | CLIPPED;
constexpr uint8_t RESTART = 1;     // of a sweep: the first one after the module restarted
}  // namespace flag

struct Point {  // one oscillator, one note
  float hz;
  uint16_t jitC100, spreadC100;  // standard deviation and highest - lowest, cents x 100
  uint16_t dac;
  uint8_t vpp20;
  uint8_t flags;
  bool valid() const { return !(flags & flag::INVALID); }
};
struct Step {
  Point osc[OSCS];
  int16_t tempC100;  // INT16_MIN = no sensor
  uint16_t rhC100;
  uint16_t after10;  // tenths of a second since the sweep began
  uint16_t spare;
};
struct Sweep {
  uint32_t magic;
  uint32_t t;   // unix time it began
  uint32_t id;  // the place in the schedule: a missing number = a sweep that didn't happen
  uint8_t flags, spare[19];
  Step step[STEPS];
  bool valid(int osc) const {
    for (const Step &s : step)
      if (!s.osc[osc].valid()) return false;
    return true;
  }
};
struct FileHead {
  uint32_t magic;
  uint32_t session;  // = unix time of the start
  Config cfg;
  char fw[20];
};
constexpr uint32_t MAGIC = 0x3154434F;  // "OCT1"
static_assert(sizeof(Point) == 12 && sizeof(Step) == 32 && sizeof(Sweep) == 288 && sizeof(FileHead) == 40, "file layout");

// ---- calculations. NAN = can't be calculated (a note is missing)
inline double errorCents(const Sweep &s, int osc, int step) {
  const float hz = s.step[step].osc[osc].hz;
  return hz > 0 ? 1200.0 * std::log2(hz / targetHz(step)) : NAN;
}
// The error without the shift that all notes share. That shift is C4, which was measured at both
// ends of the sweep: in between it is taken from the straight line between those two.
inline double relativeCents(const Sweep &s, int osc, int step) {
  const double a = errorCents(s, osc, 0), b = errorCents(s, osc, LAST);
  return errorCents(s, osc, step) - (a + (b - a) * step / LAST);
}
inline double octaveError(const Sweep &s, int osc, int k) {  // k = 0: C2-C3 .. 4: C6-C7
  return errorCents(s, osc, LADDER[k + 1]) - errorCents(s, osc, LADDER[k]);
}
inline double spanError(const Sweep &s, int osc) { return errorCents(s, osc, LADDER[OCTAVES]) - errorCents(s, osc, LADDER[0]); }
inline double referenceChange(const Sweep &s, int osc) { return errorCents(s, osc, LAST) - errorCents(s, osc, 0); }

// The first sweep in which all notes of an oscillator were good. Drift is counted from there.
struct Baseline {
  Sweep s[OSCS];
  bool have[OSCS] = {false, false};
  void add(const Sweep &w) {
    for (int o = 0; o < OSCS; o++)
      if (!have[o] && w.valid(o)) s[o] = w, have[o] = true;
  }
  double drift(const Sweep &w, int o, int step) const { return have[o] ? errorCents(w, o, step) - errorCents(s[o], o, step) : NAN; }
  double tracking(const Sweep &w, int o, int step) const { return have[o] ? relativeCents(w, o, step) - relativeCents(s[o], o, step) : NAN; }
  double span(const Sweep &w, int o) const { return have[o] ? spanError(w, o) - spanError(s[o], o) : NAN; }
};

// ---- CSV: one line, returns its length. A value that is not there stays empty, never 0
constexpr const char *RAW_HEAD =
    "unix_time,utc,session_id,sweep_id,step,oscillator,temp_c,rh_pct,midi,note,requested_cv,dac_code,target_hz,measured_hz,"
    "error_cents,relative_error_cents,drift_cents,tracking_drift_cents,jitter_cents,spread_cents,vpp,valid,flags\n";
constexpr const char *SUMMARY_HEAD =
    "unix_time,utc,session_id,sweep_id,oscillator,temp_c,rh_pct,c4_offset_ct,c4_drift_ct,c2_c3_ct,c3_c4_ct,c4_c5_ct,c5_c6_ct,"
    "c6_c7_ct,span_error_ct,scale_error_ct_per_oct,span_drift_ct,reference_change_ct,valid\n";

struct Line {
  char *at, *end;
  template <typename... A>
  void put(const char *f, A... a) {
    if (at >= end) return;
    at += std::min<long>(end - at, snprintf(at, end - at, f, a...));
  }
  void num(double v, int digits) {
    if (std::isnan(v)) put("%s", ",");
    else put(",%.*f", digits, v);
  }
};
inline void timeCols(Line &l, uint32_t t) {
  char ts[24];
  const time_t tt = t;
  struct tm g;
  gmtime_r(&tt, &g);
  strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &g);
  l.put("%lu,%s", (unsigned long)t, ts);
}
inline void climate(Line &l, const Step &s) {
  const bool ok = s.tempC100 != INT16_MIN;
  l.num(ok ? s.tempC100 / 100.0 : NAN, 2);
  l.num(ok ? s.rhC100 / 100.0 : NAN, 2);
}
inline int rawLine(char *out, int size, uint32_t session, const Sweep &w, const Baseline &b, int step, int o) {
  const Step &s = w.step[step];
  const Point &p = s.osc[o];
  const bool heard = p.hz > 0;
  Line l{out, out + size};
  timeCols(l, w.t + s.after10 / 10);
  l.put(",%lu,%lu,%d,%d", (unsigned long)session, (unsigned long)w.id, step + 1, o + 1);
  climate(l, s);
  l.put(",%d,%s,%.3f,%u,%.6f", NOTES[step], NOTE_NAMES[step], voltsOf(step), p.dac, targetHz(step));
  l.num(heard ? p.hz : NAN, 5);
  l.num(errorCents(w, o, step), 3);
  l.num(relativeCents(w, o, step), 3);
  l.num(b.drift(w, o, step), 3);
  l.num(b.tracking(w, o, step), 3);
  l.num(heard ? p.jitC100 / 100.0 : NAN, 2);
  l.num(heard ? p.spreadC100 / 100.0 : NAN, 2);
  l.num(p.vpp20 / 20.0, 2);
  l.put(",%d,", p.valid() ? 1 : 0);
  const char *sep = "";
  auto name = [&](bool on, const char *n) {
    if (on) l.put("%s%s", sep, n), sep = "|";
  };
  name(p.flags & flag::NO_SIGNAL, "no_signal");
  name(p.flags & flag::UNSTABLE, "unstable");
  name(p.flags & flag::CLIPPED, "dac_clipped");
  name(p.flags & flag::RETRIED, "retried");
  name(p.flags & flag::FAR, "far_off");
  name(w.flags & flag::RESTART, "after_restart");
  l.put("%s", "\n");
  return (int)(l.at - out);
}
inline int summaryLine(char *out, int size, uint32_t session, const Sweep &w, const Baseline &b, int o) {
  Line l{out, out + size};
  timeCols(l, w.t);
  l.put(",%lu,%lu,%d", (unsigned long)session, (unsigned long)w.id, o + 1);
  climate(l, w.step[0]);
  l.num(errorCents(w, o, 0), 3);
  l.num(b.drift(w, o, 0), 3);
  for (int k = 0; k < OCTAVES; k++) l.num(octaveError(w, o, k), 3);
  l.num(spanError(w, o), 3);
  l.num(spanError(w, o) / OCTAVES, 4);
  l.num(b.span(w, o), 3);
  l.num(referenceChange(w, o), 3);
  l.put(",%d\n", w.valid(o) ? 1 : 0);
  return (int)(l.at - out);
}

// ---- the schedule: sweep k belongs at start + k * interval, however late the one before was
// The number of the sweep to start now, or -1. last = the number of the previous one, -1 = none yet
inline int32_t due(uint32_t start, const Config &c, int32_t last, uint32_t now) {
  if (now < start || (c.durationS && now - start >= c.durationS)) return -1;
  const int32_t k = (now - start) / c.intervalS;
  return k > last ? k : -1;
}
inline bool finished(uint32_t start, const Config &c, uint32_t now) { return c.durationS && now >= start + c.durationS; }
inline uint32_t planned(const Config &c) { return c.durationS ? (c.durationS + c.intervalS - 1) / c.intervalS : 0; }

// ---- one sweep
class Runner {
 public:
  static constexpr int READINGS = 4;          // of 0.25 s: about 1 second per note
  static constexpr int TRIES = 3;
  static constexpr float MAX_SPREAD = 10.0f;  // cents, the same as the VCO calibration (the CSV has the spread itself)
  static constexpr uint32_t TIMEOUT_MS = 4000;  // no readings at all: go on without them

  void start(uint32_t t, uint32_t id, uint32_t ms, const Config &c, uint8_t flags) {
    w_ = Sweep{};
    w_.magic = MAGIC, w_.t = t, w_.id = id, w_.flags = flags;
    began_ = ms;
    // the reading that is running holds two notes, the one after it is the first clean one
    skip_ = 2 + (c.settleMs + 249) / 250;
    step_ = 0;
    fresh_ = true;
  }
  void stop() { step_ = -1; }
  bool running() const { return step_ >= 0; }
  int step() const { return step_; }
  const Sweep &sweep() const { return w_; }

  // True once per step: put voltsOf(step()) on both jacks now, then call began()
  bool wantsNote() const { return running() && fresh_; }
  void began(const uint32_t seq[OSCS], const uint16_t dac[OSCS], const bool clipped[OSCS], uint32_t ms) {
    fresh_ = false;
    for (int o = 0; o < OSCS; o++) {
      from_[o] = seen_[o] = seq[o];
      from_[o] += skip_;
      n_[o] = all_[o] = tries_[o] = 0;
      done_[o] = false;
      Point &p = w_.step[step_].osc[o];
      p = Point{};
      p.hz = NAN;
      p.dac = dac[o];
      p.flags = clipped[o] ? flag::CLIPPED : 0;
      heard_[o] = ms;
    }
  }
  void add(int o, uint32_t seq, bool ok, float hz, float vpp, uint32_t ms) {
    if (!running() || fresh_ || done_[o] || seq == seen_[o]) return;
    seen_[o] = seq;
    heard_[o] = ms;
    if ((int32_t)(seq - from_[o]) < 0) return;  // still from before, or settling
    Point &p = w_.step[step_].osc[o];
    p.vpp20 = (uint8_t)std::min(255.0f, std::max((float)p.vpp20, vpp * 20));
    all_[o]++;
    if (ok && hz > 0) hz_[o][n_[o]++] = hz;
    if (all_[o] >= READINGS) judge(o);
  }
  // Every few ms. True = the sweep is complete
  bool tick(uint32_t ms, float tempC, float rh, bool climateOk) {
    if (!running() || fresh_) return false;
    for (int o = 0; o < OSCS; o++)
      if (!done_[o] && ms - heard_[o] > TIMEOUT_MS) tries_[o] = TRIES, judge(o);
    if (!done_[0] || !done_[1]) return false;
    Step &s = w_.step[step_];
    s.tempC100 = climateOk ? (int16_t)std::lround(tempC * 100) : INT16_MIN;
    s.rhC100 = climateOk ? (uint16_t)std::lround(rh * 100) : 0;
    s.after10 = (uint16_t)((ms - began_) / 100);
    if (++step_ < STEPS) {
      fresh_ = true;
      return false;
    }
    step_ = -1;
    return true;
  }

 private:
  void judge(int o) {
    Point &p = w_.step[step_].osc[o];
    const int n = n_[o];
    uint8_t f = 0;
    if (n) {
      float *h = hz_[o];
      std::sort(h, h + n);
      const float mid = n & 1 ? h[n / 2] : (h[n / 2 - 1] + h[n / 2]) / 2;
      double sum = 0, sq = 0;
      for (int i = 0; i < n; i++) {
        const double c = 1200 * std::log2(h[i] / mid);
        sum += c, sq += c * c;
      }
      const double spread = 1200 * std::log2(h[n - 1] / h[0]);
      p.hz = mid;
      p.jitC100 = cents100(n > 1 ? std::sqrt(std::max(0.0, (sq - sum * sum / n) / (n - 1))) : 0);
      p.spreadC100 = cents100(spread);
      if (spread > MAX_SPREAD || n < READINGS - 1) f = flag::UNSTABLE;
    } else if (!(p.hz > 0)) {
      f = flag::NO_SIGNAL;
    } else {
      f = flag::UNSTABLE;  // an earlier try did hear something: keep that, marked
    }
    if (std::fabs(1200 * std::log2(p.hz / targetHz(step_))) > 100) f |= flag::FAR;
    p.flags = (p.flags & (flag::CLIPPED | flag::RETRIED)) | f;
    if ((f & (flag::NO_SIGNAL | flag::UNSTABLE)) && ++tries_[o] < TRIES) {
      p.flags |= flag::RETRIED;
      n_[o] = all_[o] = 0;
      return;
    }
    done_[o] = true;
  }
  static uint16_t cents100(double c) { return (uint16_t)std::min(65535.0, c * 100 + 0.5); }

  Sweep w_{};
  int step_ = -1;
  bool fresh_ = false;
  uint32_t began_ = 0, skip_ = 4;
  uint32_t from_[OSCS] = {}, seen_[OSCS] = {}, heard_[OSCS] = {};
  int n_[OSCS] = {}, all_[OSCS] = {}, tries_[OSCS] = {};
  bool done_[OSCS] = {};
  float hz_[OSCS][READINGS] = {};
};

// ---- for the screen and the web page
enum class State : uint8_t { Off, Tuning, Running, Quick, Warm };  // Quick = Quick Cal (quickcal.h), Warm = warmup.h
struct Status {
  State state = State::Off;
  Plan cfg;
  uint32_t session = 0;     // of the test that runs, or of the last one
  uint32_t elapsedS = 0, nextS = 0;
  uint32_t done = 0, failed = 0;  // failed = with at least one bad measurement
  uint32_t missed = 0;      // sweeps that didn't happen: the one before took too long, or the module was off
  int step = -1;            // the note that is being measured, -1 = waits at C4
  // Only for the 88 keys (cfg.keys), and then last, drift ... stay empty
  int steps = STEPS, key = 60;
  bool down = false;
  uint32_t good[OSCS] = {0, 0}, bad[OSCS] = {0, 0};  // keys measured in this test
  uint32_t tookS = 0;       // the last sweep
  float rms[OSCS] = {NAN, NAN}, perOct[OSCS] = {NAN, NAN}, refDrift[OSCS] = {NAN, NAN};  // of the last sweep
  bool sd = false;          // where it is kept
  uint32_t fileKb = 0, freeMb10 = 0;  // freeMb10 = tenths of a MB
  bool climateOk = false;
  float tempC = 0, rh = 0;
  float nowCt[OSCS] = {NAN, NAN};  // measured now, against C4 (NAN = no signal)
  bool have = false;        // last is filled in
  Sweep last{};
  float drift[OSCS][STEPS], tracking[OSCS][STEPS], spanDrift[OSCS];
  const char *note = "";    // why it stopped
};

}  // namespace octdrift
