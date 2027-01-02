// The 88-note drift test (v3.48): all piano keys A0..C8 on both oscillators, every 10 minutes or so.
// It belongs to the multi-octave test (octdrift.h): the same schedule, jacks and page, another sweep.
//
// One sweep = 97 measurements. A sweep takes minutes, and the oscillators drift in that time. So C4 is
// measured at the start, after every 12 keys and at the end (the REFERENCES). Between two references
// the drift of C4 is a straight line, and that is taken off to see how a key tracks by itself.
//   up:   C4  A0 .. G#1  C4  A1 .. G#2  C4 ...  A7 .. C8  C4       down: the same with C8 .. A0
// Sweeps go up and down in turns: a difference between the two means the note before still matters.
//
// Like octdrift.h this is only maths and a state machine, tested with tools/test_keydrift.cpp.
#pragma once
#include "octdrift.h"
#include "tonemeter.h"

namespace keydrift {
using octdrift::Line;

constexpr int OSCS = 2, KEYS = 88, FIRST = 21, LAST_KEY = 108, REF = 60, GROUP = 12;
constexpr int REFS = (KEYS + GROUP - 1) / GROUP + 1, STEPS = KEYS + REFS;  // 9 references, 97 steps
constexpr bool isRef(int step) { return step == STEPS - 1 || step % (GROUP + 1) == 0; }
constexpr int keyOf(bool down, int step) {  // the MIDI note of a step
  return isRef(step) ? REF : down ? LAST_KEY - (step - step / (GROUP + 1) - 1) : FIRST + (step - step / (GROUP + 1) - 1);
}
constexpr int stepOf(bool down, int key) {  // the other way round (never a reference)
  const int k = down ? LAST_KEY - key : key - FIRST;
  return k + k / GROUP + 1;
}
constexpr float voltsOf(int key) { return (key - REF) / 12.0f; }
inline double targetHz(int key) { return 440.0 * std::pow(2.0, (key - 69) / 12.0); }
inline void noteName(int key, char out[8]) {
  static const char *N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  snprintf(out, 8, "%s%d", N[key % 12], (int8_t)(key / 12 - 1));
}

// ---- the file: one record per sweep, about 5 KB (0.7 MB per day at one sweep per 10 minutes)
namespace flag {  // of one measurement. The first five mean the same as in octdrift.h
using namespace octdrift::flag;
constexpr uint8_t WRONG_NOTE = 32;  // the zero crossings say more than 100 ct something else
constexpr uint8_t HOLE = 64;        // v3.72.4 samples got lost during it, so it was measured again (only a remark)
constexpr uint8_t BAD = NO_SIGNAL | UNSTABLE | CLIPPED | WRONG_NOTE;
// of a sweep
constexpr uint8_t DOWN = 2;
}  // namespace flag

struct Point {
  float hz;                  // NAN = nothing measured, never 0
  uint32_t atMs;             // middle of the measurement, since the sweep began
  uint16_t jitC100, spreadC100, sureC100;  // cents x 100
  uint16_t dac;
  uint16_t settleMs, measureMs;  // waited after the note began, and measured
  uint8_t vpp20, count;      // volts x 20, number of phase points
  uint8_t tries, flags;      // tries = how often it was measured AGAIN
  bool valid() const { return !(flags & flag::BAD) && hz > 0; }
};
struct Step {
  Point osc[OSCS];
  int16_t tempC100;  // INT16_MIN = no sensor
  uint16_t rhC100;
};
struct Sweep {
  uint32_t magic, t, id;  // unix time it began, place in the schedule
  uint32_t tookMs;
  uint8_t flags, spare[3];
  Step step[STEPS];
  bool down() const { return flags & flag::DOWN; }
  int good(int o) const {  // keys, without the references
    int n = 0;
    for (int s = 0; s < STEPS; s++) n += !isRef(s) && step[s].osc[o].valid();
    return n;
  }
};
struct End {  // after the last sweep. Not there = the test runs, or was cut off
  uint32_t magic, t, why;  // why: 1 = finished, 2 = stopped
};
constexpr uint32_t HEAD = 0x3159454B, SWEEP = 0x3253454B, END = 0x3345454B;  // "KEY1" ...
static_assert(sizeof(Point) == 24 && sizeof(Step) == 52 && sizeof(Sweep) == 20 + 97 * 52, "file layout");

// ---- calculations. NAN = can't be calculated
inline double errorCents(const Sweep &w, int o, int step) {
  const float hz = w.step[step].osc[o].hz;
  return hz > 0 ? 1200.0 * std::log2(hz / targetHz(keyOf(w.down(), step))) : NAN;
}
// The error of C4 at the moment of this step, between the nearest good reference before and after it
inline double referenceCents(const Sweep &w, int o, int step) {
  auto good = [&](int s) { return isRef(s) && w.step[s].osc[o].valid(); };
  int a = step, b = step;
  while (a >= 0 && !good(a)) a--;
  while (b < STEPS && !good(b)) b++;
  if (a < 0 || b >= STEPS) return NAN;
  const double ea = errorCents(w, o, a), eb = errorCents(w, o, b);
  const double ta = w.step[a].osc[o].atMs, tb = w.step[b].osc[o].atMs, t = w.step[step].osc[o].atMs;
  return tb > ta ? ea + (eb - ea) * (t - ta) / (tb - ta) : ea;
}
inline double relativeCents(const Sweep &w, int o, int step) { return errorCents(w, o, step) - referenceCents(w, o, step); }
// Only good measurements, for statistics
inline double goodRelative(const Sweep &w, int o, int key) {
  const int s = stepOf(w.down(), key);
  return w.step[s].osc[o].valid() ? relativeCents(w, o, s) : NAN;
}

// Per key: the first good measurement of the test. Drift is counted from there.
struct Baseline {
  float error[OSCS][KEYS + 1], relative[OSCS][KEYS + 1];  // the last one = the reference
  Baseline() {
    for (int o = 0; o < OSCS; o++)
      for (int k = 0; k <= KEYS; k++) error[o][k] = relative[o][k] = NAN;
  }
  static int place(const Sweep &w, int step) { return isRef(step) ? KEYS : keyOf(w.down(), step) - FIRST; }
  void add(const Sweep &w) {
    for (int o = 0; o < OSCS; o++)
      for (int s = 0; s < STEPS; s++) {
        const int k = place(w, s);
        if (!w.step[s].osc[o].valid()) continue;
        if (std::isnan(error[o][k])) error[o][k] = errorCents(w, o, s);
        if (std::isnan(relative[o][k])) relative[o][k] = relativeCents(w, o, s);
      }
  }
  double drift(const Sweep &w, int o, int s) const { return errorCents(w, o, s) - error[o][place(w, s)]; }
  double tracking(const Sweep &w, int o, int s) const { return relativeCents(w, o, s) - relative[o][place(w, s)]; }
};

struct Stats {  // one oscillator, one sweep
  int good = 0, bad = 0;
  double max = NAN, rms = NAN;       // of the relative errors: max = the largest, without its sign
  double perOct = NAN;               // slope of the relative error over all good keys, ct per octave
  double span = NAN;                 // C2 .. C7: off from 5 octaves
  double refChange = NAN;            // last good reference - first good one
};
inline Stats stats(const Sweep &w, int o) {
  Stats r;
  double sq = 0, sx = 0, sy = 0, sxx = 0, sxy = 0, top = 0;
  int n = 0;
  for (int k = FIRST; k <= LAST_KEY; k++) {
    w.step[stepOf(w.down(), k)].osc[o].valid() ? r.good++ : r.bad++;
    const double e = goodRelative(w, o, k);
    if (std::isnan(e)) continue;
    const double x = voltsOf(k);
    n++, sq += e * e, sx += x, sy += e, sxx += x * x, sxy += x * e, top = std::max(top, std::fabs(e));
  }
  if (n) r.max = top, r.rms = std::sqrt(sq / n);
  if (n >= 12) r.perOct = (n * sxy - sx * sy) / (n * sxx - sx * sx);
  r.span = goodRelative(w, o, 96) - goodRelative(w, o, 36);
  double first = NAN, last = NAN;
  for (int s = 0; s < STEPS; s++)
    if (isRef(s) && w.step[s].osc[o].valid()) {
      last = errorCents(w, o, s);
      if (std::isnan(first)) first = last;
    }
  r.refChange = last - first;
  return r;
}

// ---- for the graphs on the web page (v3.49): one short line per oscillator per sweep. Only good measurements:
// sweep, unix time, temperature, down, oscillator, average error of C4, and then the error of every key with
// that of C4 taken off. Not measured = empty. The page calculates the rest.
constexpr int GRAPH_LINE = 1000;
struct GraphLine {  // puts values in a line, with commas between them
  char *out;
  int size, n;
  void add(double v, int decimals) {
    n += std::isfinite(v) && std::fabs(v) < 1e5 ? snprintf(out + n, size - n, ",%.*f", decimals, v) : snprintf(out + n, size - n, ",");
    n = std::min(n, size - 2);
  }
  int close() {
    out[n++] = '\n', out[n] = 0;
    return n;
  }
};
inline int graphLine(char *out, int size, const Sweep &w, int o) {
  double temp = 0, c4 = 0;
  int nt = 0, nc = 0;
  for (int s = 0; s < STEPS; s++) {
    if (w.step[s].tempC100 != INT16_MIN) temp += w.step[s].tempC100 / 100.0, nt++;
    if (isRef(s) && w.step[s].osc[o].valid()) c4 += errorCents(w, o, s), nc++;
  }
  GraphLine g{out, size, snprintf(out, size, "%lu,%lu", (unsigned long)w.id, (unsigned long)w.t)};
  g.add(nt ? temp / nt : NAN, 2), g.add(w.down(), 0), g.add(o, 0), g.add(nc ? c4 / nc : NAN, 2);
  for (int k = FIRST; k <= LAST_KEY; k++) g.add(goodRelative(w, o, k), 2);
  return g.close();
}
// The same for the test with six notes
inline int graphLine(char *out, int size, const octdrift::Sweep &w, int o) {
  double temp = 0;
  int nt = 0;
  for (const octdrift::Step &s : w.step)
    if (s.tempC100 != INT16_MIN) temp += s.tempC100 / 100.0, nt++;
  auto good = [&](int s) { return w.step[s].osc[o].valid(); };
  const bool refs = good(0) && good(octdrift::LAST);
  GraphLine g{out, size, snprintf(out, size, "%lu,%lu", (unsigned long)w.id, (unsigned long)w.t)};
  g.add(nt ? temp / nt : NAN, 2), g.add(0, 0), g.add(o, 0);
  g.add(refs ? (octdrift::errorCents(w, o, 0) + octdrift::errorCents(w, o, octdrift::LAST)) / 2 : NAN, 2);
  for (int s : octdrift::LADDER) g.add(refs && good(s) ? octdrift::relativeCents(w, o, s) : NAN, 2);
  return g.close();
}

// ---- CSV
constexpr const char *RAW_HEAD =
    "unix_time,utc,session_id,sweep_id,direction,step,oscillator,is_reference,temp_c,rh_pct,midi,note,requested_cv,dac_code,"
    "target_hz,measured_hz,error_cents,reference_error_cents,relative_error_cents,drift_cents,tracking_drift_cents,jitter_cents,"
    "spread_cents,vpp,sample_count,settling_ms,measurement_ms,retries,valid,flags,std_error_cents,ms_in_sweep\n";
constexpr const char *SUMMARY_HEAD =
    "session_id,sweep_id,direction,start_unix,start_utc,end_unix,end_utc,duration_s,oscillator,temp_min_c,temp_max_c,temp_avg_c,"
    "reference_change_ct,valid_notes,invalid_notes,max_relative_ct,rms_relative_ct,scale_error_ct_per_oct,c2_c7_span_error_ct,flags\n";

inline int rawLine(char *out, int size, uint32_t session, const Sweep &w, const Baseline &b, int step, int o) {
  const Step &s = w.step[step];
  const Point &p = s.osc[o];
  const bool heard = p.hz > 0;
  const int key = keyOf(w.down(), step);
  char name[8];
  noteName(key, name);
  Line l{out, out + size};
  octdrift::timeCols(l, w.t + p.atMs / 1000);
  l.put(",%lu,%lu,%s,%d,%d,%d", (unsigned long)session, (unsigned long)w.id, w.down() ? "down" : "up", step + 1, o + 1, isRef(step) ? 1 : 0);
  l.num(s.tempC100 != INT16_MIN ? s.tempC100 / 100.0 : NAN, 2);
  l.num(s.tempC100 != INT16_MIN ? s.rhC100 / 100.0 : NAN, 2);
  l.put(",%d,%s,%.6f,%u,%.6f", key, name, voltsOf(key), p.dac, targetHz(key));
  l.num(heard ? p.hz : NAN, 5);
  l.num(errorCents(w, o, step), 3);
  l.num(referenceCents(w, o, step), 3);
  l.num(relativeCents(w, o, step), 3);
  l.num(b.drift(w, o, step), 3);
  l.num(b.tracking(w, o, step), 3);
  l.num(heard ? p.jitC100 / 100.0 : NAN, 2);
  l.num(heard ? p.spreadC100 / 100.0 : NAN, 2);
  l.num(p.vpp20 / 20.0, 2);
  l.put(",%u,%u,%u,%u,%d,", p.count, p.settleMs, p.measureMs, p.tries, p.valid() ? 1 : 0);
  const char *sep = "";
  auto flagName = [&](bool on, const char *n) {
    if (on) l.put("%s%s", sep, n), sep = "|";
  };
  flagName(p.flags & flag::NO_SIGNAL, "no_signal");
  flagName(p.flags & flag::UNSTABLE, "unstable");
  flagName(p.flags & flag::CLIPPED, "dac_clipped");
  flagName(p.flags & flag::WRONG_NOTE, "wrong_note");
  flagName(p.flags & flag::RETRIED, "retried");
  flagName(p.flags & flag::FAR, "far_off");
  flagName(w.flags & flag::RESTART, "after_restart");
  l.num(heard ? p.sureC100 / 100.0 : NAN, 2);
  l.put(",%lu\n", (unsigned long)p.atMs);
  return (int)(l.at - out);
}
inline int summaryLine(char *out, int size, uint32_t session, const Sweep &w, int o) {
  double lo = 1e9, hi = -1e9, sum = 0;
  int n = 0;
  for (const Step &s : w.step)
    if (s.tempC100 != INT16_MIN) {
      const double c = s.tempC100 / 100.0;
      lo = std::min(lo, c), hi = std::max(hi, c), sum += c, n++;
    }
  const Stats r = stats(w, o);
  Line l{out, out + size};
  l.put("%lu,%lu,%s,", (unsigned long)session, (unsigned long)w.id, w.down() ? "down" : "up");
  octdrift::timeCols(l, w.t);
  l.put("%s", ",");
  octdrift::timeCols(l, w.t + (w.tookMs + 500) / 1000);
  l.put(",%.1f,%d", w.tookMs / 1000.0, o + 1);
  l.num(n ? lo : NAN, 2);
  l.num(n ? hi : NAN, 2);
  l.num(n ? sum / n : NAN, 3);
  l.num(r.refChange, 3);
  l.put(",%d,%d", r.good, r.bad);
  l.num(r.max, 3);
  l.num(r.rms, 3);
  l.num(r.perOct, 4);
  l.num(r.span, 3);
  l.put(",%s\n", w.flags & flag::RESTART ? "after_restart" : "");
  return (int)(l.at - out);
}

// ---- one note on both oscillators
// How long a note takes is decided while it sounds. After the first wait it measures 1 second (40 periods
// for a low note), and then looks at the result: sure enough, and are both halves the same? If it is still
// sliding, the older part is dropped (= more settling). If it is noisy, it goes on (= more averaging).
// (v3.59: on its own, because the thermal validation in abtest.h measures its notes in the same way.)
class NoteMeter {
 public:
  static constexpr int TRIES = 2;                // measured again once
  static constexpr double SURE = 0.3, SAME = 0.4;  // cents: good enough to go to the next note
  static constexpr double SURE_MAX = 1, SAME_MAX = 3;  // cents: more than this = "unstable"
  static constexpr uint32_t MAX_MS = 5000;       // per try
  static constexpr int ROOM = 240;               // points: 6 seconds
  static constexpr float MIN_LEVEL = 0.001f;     // -60 dB: no fundamental to measure

  void restart() {  // a new sweep: forget that an oscillator was silent
    on_ = false;
    for (Osc &o : osc_) o.dead = 0;
  }
  void stop() { on_ = false; }
  bool on() const { return on_; }
  const Point &point(int i) const { return p_[i]; }

  // The jacks just got the voltage of this key. expect = the frequency to look around (the note itself when
  // nothing better is known), waitMs = first let it settle, zeroMs = the time that atMs counts from
  void began(int key, const double expect[OSCS], uint32_t waitMs, const uint32_t fastSeq[OSCS], const uint16_t dac[OSCS],
             const bool clipped[OSCS], uint32_t ms, uint32_t zeroMs) {
    on_ = true;
    key_ = key, noteMs_ = ms, began_ = zeroMs;
    for (int i = 0; i < OSCS; i++) {
      Osc &o = osc_[i];
      const int dead = o.dead;
      o = Osc();
      o.dead = dead;
      o.expect = expect[i];
      o.from = ms + waitMs;
      o.seq = fastSeq[i] + 3;  // the first zero-crossing reading that only holds this note
      Point &p = p_[i];
      p = Point{};
      p.hz = NAN;
      p.atMs = ms - began_;
      p.dac = dac[i];
      p.flags = clipped[i] ? flag::CLIPPED : 0;
    }
  }
  // True = start the tone meter of this oscillator now, around hz
  bool wantsMeter(int i, uint32_t ms, double &hz) {
    Osc &o = osc_[i];
    if (!on_ || o.done || o.listening || (int32_t)(ms - o.from) < 0) return false;
    // The second try goes where the zero crossings are, if that is elsewhere
    o.centre = o.tries && o.rough > 0 && std::fabs(1200 * std::log2(o.rough / o.expect)) > 100 ? o.rough : o.expect;
    o.listening = true, o.startMs = ms, o.lookMs = ms;
    o.first = o.n = 0;
    hz = o.centre;
    return true;
  }
  bool listening(int i) const { return on_ && osc_[i].listening && !osc_[i].done; }
  void add(int i, const tonemeter::Point &p, uint32_t ms) {
    Osc &o = osc_[i];
    if (!listening(i)) return;
    if (o.n && p.t <= pts_[i][o.n - 1].t) {  // samples got lost and the meter began again: so do we
      o.first = o.n = 0;
      p_[i].flags |= flag::HOLE;
      o.startMs = ms - (uint32_t)(p.t * 1000);
    }
    if (o.n < ROOM) pts_[i][o.n++] = p;
  }
  // The normal counter: only to check that it is the right note, and how loud
  void rough(int i, uint32_t seq, bool ok, float hz, float vpp) {
    if (!on_) return;
    Osc &o = osc_[i];
    if ((int32_t)(seq - o.seq) < 0) return;
    if (ok) o.rough = hz;
    Point &p = p_[i];
    if (!o.done) p.vpp20 = (uint8_t)std::min(255.0f, vpp * 20);
  }
  // Every few ms. True = both oscillators are ready, look at point()
  bool tick(uint32_t ms) {
    if (!on_) return false;
    for (int i = 0; i < OSCS; i++)
      if (listening(i)) look(i, ms);
    if (!osc_[0].done || !osc_[1].done) return false;
    on_ = false;
    return true;
  }

 private:
  struct Osc {
    bool done = false, listening = false;
    uint32_t from = 0, startMs = 0, lookMs = 0, seq = 0;
    double expect = 0, centre = 0;
    float rough = 0, best = 1e9;
    int first = 0, n = 0, tries = 0;
    int dead = 0;  // notes in a row without any signal
  };
  static uint16_t c100(double c) { return (uint16_t)std::min(65535.0, std::fabs(c) * 100 + 0.5); }

  void look(int i, uint32_t ms) {
    Osc &o = osc_[i];
    if (ms - o.lookMs < 100) return;  // the maths takes some time: 10 times a second is enough
    o.lookMs = ms;
    const uint32_t spent = ms - o.startMs;
    const bool late = spent >= MAX_MS || o.n >= ROOM;
    const float need = std::max(1.0, 40 / o.centre);
    tonemeter::Point *p = pts_[i] + o.first;
    const int n = o.n - o.first;
    if (n < 5 || (!late && p[n - 1].t - p[0].t < need)) {
      if (late) again(i, ms, flag::NO_SIGNAL);
      return;
    }
    std::copy(p, p + n, copy_);
    const tonemeter::Fit f = tonemeter::fit(copy_, n, o.centre, work_);
    if (f.level < MIN_LEVEL) return again(i, ms, flag::NO_SIGNAL);
    const bool good = f.ok && f.sure < SURE && std::fabs(f.halves) < std::max(SAME, 4 * f.sure);  // (chance alone gives that much)
    if (!good && !late) {
      // Sliding: drop the first third, and go on
      if (std::fabs(f.halves) > std::max(SAME, 5 * f.sure)) o.first += n / 3;
      return;
    }
    const bool wrong = o.rough > 0 && std::fabs(1200 * std::log2(o.rough / f.hz)) > 100;
    const bool shaky = !f.ok || f.sure > SURE_MAX || std::fabs(f.halves) > SAME_MAX;
    // Keep the best of the tries
    const double bad = f.sure + std::fabs(f.halves) + (wrong ? 1000 : 0) + (f.ok ? 0 : 500);
    if (bad < o.best) {
      o.best = bad;
      Point &q = p_[i];
      const float t0 = p[0].t, t1 = p[n - 1].t;
      q.hz = f.hz;
      q.atMs = o.startMs - began_ + (uint32_t)(500 * (t0 + t1));
      q.jitC100 = c100(f.jitter), q.spreadC100 = c100(f.spread), q.sureC100 = c100(f.sure);
      q.settleMs = (uint16_t)std::min<uint32_t>(65535, o.startMs - noteMs_ + (uint32_t)(1000 * t0));
      q.measureMs = (uint16_t)(1000 * (t1 - t0));
      q.count = n;
      q.flags = (q.flags & (flag::CLIPPED | flag::HOLE)) | (shaky ? flag::UNSTABLE : 0) | (wrong ? flag::WRONG_NOTE : 0) |
                (std::fabs(1200 * std::log2(f.hz / targetHz(key_))) > 100 ? flag::FAR : 0);
    }
    if (shaky || wrong) return again(i, ms, 0);
    finish(i);
  }
  void again(int i, uint32_t ms, uint8_t why) {
    Osc &o = osc_[i];
    Point &p = p_[i];
    if (why && !(p.hz > 0)) p.flags |= why;
    // Nothing plugged in? Then trying everything twice would only make the sweep too long
    if (++o.tries >= TRIES || (why == flag::NO_SIGNAL && o.dead >= 3)) return finish(i);
    o.listening = false;
    o.from = ms;
  }
  void finish(int i) {
    Osc &o = osc_[i];
    Point &p = p_[i];
    if (p.hz > 0) p.flags &= ~flag::NO_SIGNAL;
    o.dead = p.flags & flag::NO_SIGNAL ? o.dead + 1 : 0;
    p.tries = std::min(o.tries, TRIES - 1);
    if (p.tries) p.flags |= flag::RETRIED;
    o.done = true;
  }

  bool on_ = false;
  int key_ = REF;
  uint32_t began_ = 0, noteMs_ = 0;
  Point p_[OSCS] = {};
  Osc osc_[OSCS];
  tonemeter::Point pts_[OSCS][ROOM], copy_[ROOM];
  float work_[ROOM];
};
// A big step (from C4 to A0) gets more time: 0.25 s per octave
inline uint32_t waitFor(uint32_t settleMs, float fromV, float toV) { return settleMs + (uint32_t)(250 * std::fabs(toV - fromV)); }

// ---- one sweep
class Runner {
 public:
  void start(uint32_t t, uint32_t id, uint32_t ms, uint32_t settleMs, uint8_t flags) {
    memset(&w_, 0, sizeof w_);  // (w_ = Sweep{} would make 5 KB on the stack first)
    w_.magic = SWEEP, w_.t = t, w_.id = id, w_.flags = flags;
    began_ = ms, settle_ = settleMs;
    step_ = 0, fresh_ = true, volts_ = 0;
    note_.restart();
  }
  void stop() { step_ = -1, note_.stop(); }
  bool running() const { return step_ >= 0; }
  int step() const { return step_; }
  int key() const { return keyOf(w_.down(), step_); }
  bool down() const { return w_.down(); }
  const Sweep &sweep() const { return w_; }

  bool wantsNote() const { return running() && fresh_; }
  void began(const uint32_t fastSeq[OSCS], const uint16_t dac[OSCS], const bool clipped[OSCS], uint32_t ms) {
    fresh_ = false;
    const float v = voltsOf(key());
    const double want[OSCS] = {targetHz(key()), targetHz(key())};
    note_.began(key(), want, waitFor(settle_, volts_, v), fastSeq, dac, clipped, ms, began_);
    volts_ = v;
  }
  bool wantsMeter(int i, uint32_t ms, double &hz) { return note_.wantsMeter(i, ms, hz); }
  bool listening(int i) const { return note_.listening(i); }
  void add(int i, const tonemeter::Point &p, uint32_t ms) { note_.add(i, p, ms); }
  void rough(int i, uint32_t seq, bool ok, float hz, float vpp) { note_.rough(i, seq, ok, hz, vpp); }
  // Every few ms. True = the sweep is complete
  bool tick(uint32_t ms, float tempC, float rh, bool climateOk) {
    if (!running() || fresh_ || !note_.tick(ms)) return false;
    Step &s = w_.step[step_];
    for (int i = 0; i < OSCS; i++) s.osc[i] = note_.point(i);
    s.tempC100 = climateOk ? (int16_t)std::lround(tempC * 100) : INT16_MIN;
    s.rhC100 = climateOk ? (uint16_t)std::lround(rh * 100) : 0;
    if (++step_ < STEPS) {
      fresh_ = true;
      return false;
    }
    step_ = -1;
    w_.tookMs = ms - began_;
    return true;
  }

 private:
  Sweep w_{};
  int step_ = -1;
  bool fresh_ = false;
  float volts_ = 0;
  uint32_t began_ = 0, settle_ = 500;
  NoteMeter note_;
};

}  // namespace keydrift
