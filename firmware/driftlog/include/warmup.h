// Warm-up test (v3.62): what do the oscillators do in the first hour after they are switched on?
//
// You arm it, switch the power off, and at the next power on it begins by itself, before the WiFi is there.
// One sweep = C4, C1, C2, C3, C4, C5, C6, C7, C8, C4. Every note is measured twice, as in abtest.h:
//   raw          exactly 1 V per octave
//   compensated  with the correction of thermal.h, and the last raw C4 from BEFORE this note
// Raw C4 shows how the whole oscillator moves (the pitch), the other notes how the octaves change (the scale).
//
// Good measurements are more important than the interval: a sweep takes as long as it needs (about 40 seconds),
// two sweeps never overlap, and every measurement has its own time since power on.
//
// Only maths and a state machine, tested with tools/test_warmup.cpp. src/octdrift.cpp plays and saves it.
#pragma once
#include "abtest.h"
#include "startup.h"

namespace warmup {
using abtest::COMP;
using abtest::OSCS;
using abtest::Place;
using abtest::Point;
using abtest::RAW;
using octdrift::Line;
constexpr int PLACES = 10, REF = 60;
constexpr int KEY[PLACES] = {60, 24, 36, 48, 60, 72, 84, 96, 108, 60};

struct Config {
  uint32_t durationS = 3600, intervalS = 30;
};
inline Config checked(Config c) {
  c.durationS = std::min<uint32_t>(24 * 3600, std::max<uint32_t>(300, c.durationS));
  c.intervalS = std::min<uint32_t>(3600, std::max<uint32_t>(10, c.intervalS));
  return c;
}

// ---- the file /multi/<start>.wrm: the head, then records. 1.3 KB per sweep, 0.12 MB per hour
constexpr uint32_t HEAD = 0x314D5257, SWEEP = 0x324D5257, MARK = 0x334D5257;  // "WRM1" ..
struct Head {
  uint32_t magic, session;
  Config cfg;
  char fw[24];
  startup::Info start;
  abtest::Setup setup;  // the table and the settings: it keeps using those
};
struct Sweep {
  uint32_t magic, id, bootId;
  uint32_t sinceOnMs;       // when it began, since power on
  uint32_t tookMs, lateMs;  // lateMs = after its place in the schedule
  uint8_t flags, spare[3];  // keydrift::flag::RESTART or abtest::CUT
  Place place[PLACES];
};
// CLOCK = the clock is known from here on. That also gives the time of everything before it
enum Kind : uint32_t { FINISHED = 1, STOPPED = 2, CLOCK = 3, RESTARTED = 4 };
struct Mark {
  uint32_t magic, kind, unix, bootId, sinceOnMs;
};
static_assert(sizeof(Sweep) == 28 + PLACES * 128 && sizeof(Mark) == 20 && sizeof(Head) == 40 + 40 + sizeof(abtest::Setup), "file layout");

// ---- calculations. NAN = can't be calculated
inline bool good(const Sweep &w, int way, int o, int s) { return abtest::done(w.place[s]) && w.place[s].p[way][o].valid(); }
inline double errorOf(const Sweep &w, int way, int o, int s) { return good(w, way, o, s) ? abtest::errorOf(w.place[s].p[way][o], KEY[s]) : NAN; }
// With C4 taken off: on a straight line between the C4 before and after it
inline double relative(const Sweep &w, int way, int o, int s) {
  auto c4 = [&](int i) { return KEY[i] == REF && good(w, way, o, i); };
  int a = s, b = s;
  while (a >= 0 && !c4(a)) a--;
  while (b < PLACES && !c4(b)) b++;
  if (!good(w, way, o, s) || (a < 0 && b >= PLACES)) return NAN;
  if (a < 0) a = b;  // cut off: the one that is there
  if (b >= PLACES) b = a;
  const double ea = errorOf(w, way, o, a), eb = errorOf(w, way, o, b), ta = w.place[a].p[way][o].atMs, tb = w.place[b].p[way][o].atMs;
  return errorOf(w, way, o, s) - (tb > ta ? ea + (eb - ea) * (w.place[s].p[way][o].atMs - ta) / (tb - ta) : ea);
}
struct Result {         // one oscillator, one sweep
  double c4[2] = {NAN, NAN};     // the average C4, raw and compensated: the pitch
  double scale = NAN;   // raw: ct per octave too wide (+) or narrow, next to the 88 numbers of the table
  double rms = NAN, max = NAN;   // of the compensated notes
  int good = 0, bad = 0;
};
inline Result result(const Sweep &w, int o, const thermal::Cal &cal) {
  Result r;
  for (int way = 0; way < 2; way++) {
    double sum = 0;
    int n = 0;
    for (int s = 0; s < PLACES; s++)
      if (KEY[s] == REF && good(w, way, o, s)) sum += errorOf(w, way, o, s), n++;
    if (n) r.c4[way] = sum / n;
  }
  // The line goes through C4, because that is what "relative" means
  double xy = 0, xx = 0, sq = 0;
  int n = 0, nx = 0;
  for (int s = 0; s < PLACES; s++) {
    if (!abtest::done(w.place[s])) continue;
    abtest::pairOk(w.place[s], o) ? r.good++ : r.bad++;
    const double x = (KEY[s] - REF) / 12.0, y = relative(w, RAW, o, s) - cal.osc[o].error[KEY[s] - thermal::FIRST];
    if (x != 0 && std::isfinite(y)) xy += x * y, xx += x * x, nx++;
    const double e = std::fabs(errorOf(w, COMP, o, s));
    if (abtest::pairOk(w.place[s], o)) sq += e * e, n++, r.max = std::isnan(r.max) ? e : std::max(r.max, e);
  }
  if (nx >= 3) r.scale = xy / xx;
  if (n) r.rms = std::sqrt(sq / n);
  return r;
}

// ---- CSV: one line per note per oscillator, with both measurements
constexpr int CSV_LINE = 900;
constexpr const char *CSV_HEAD =
    "session_id,boot_id,sweep_id,step,oscillator,is_reference,midi,note,target_hz,raw_elapsed_s,comp_elapsed_s,raw_unix_time,raw_utc,"
    "thermal_state,temp_raw_c,temp_filtered_c,temp_rate_c_per_min,rh_pct,raw_dac_code,raw_hz,raw_error_ct,raw_relative_error_ct,"
    "reference_error_ct,reference_age_ms,static_error_ct,thermal_error_ct,manual_scale_trim,total_correction_v,compensated_cv,"
    "compensated_dac_code,compensated_hz,compensated_error_ct,raw_std_error_ct,compensated_std_error_ct,raw_jitter_ct,compensated_jitter_ct,"
    "raw_valid,compensated_valid,retries,flags,order,calibration_id,startup_state,startup_temperature_c,startup_humidity,"
    "previous_temperature_c,previous_effective_temperature_c,previous_shutdown_timestamp,estimated_power_off_seconds,"
    "initial_reference_error_ct,firmware\n";
constexpr int CSV_COLS = 51;
// onUnix = the unix time of power on (0 = never known), first = raw C4 of the very first measurement
inline int csvLine(char *out, int size, uint32_t session, const Head &h, const Sweep &w, uint32_t onUnix, int s, int o, float first) {
  const Place &pl = w.place[s];
  const Point &a = pl.p[RAW][o], &b = pl.p[COMP][o];
  const thermal::Correction c = abtest::correctionOf(pl, h.setup, o, KEY[s]);
  auto deg = [](int16_t v) { return v == INT16_MIN ? (double)NAN : v / 100.0; };
  const double rate = pl.rateMilli == INT16_MIN ? (double)NAN : pl.rateMilli / 1000.0;
  startup::Info start = h.start;
  start.onUnix = onUnix;
  char name[8];
  keydrift::noteName(KEY[s], name);
  Line l{out, out + size};
  l.put("%lu,%lu,%lu,%d,%d,%d,%d,%s,%.6f", (unsigned long)session, (unsigned long)w.bootId, (unsigned long)w.id, s + 1, o + 1, KEY[s] == REF, KEY[s], name,
        keydrift::targetHz(KEY[s]));
  const uint32_t at = w.sinceOnMs + a.atMs;
  l.num(at / 1000.0, 2), l.num((w.sinceOnMs + b.atMs) / 1000.0, 2);
  if (onUnix) {
    l.put(",%lu", (unsigned long)(onUnix + at / 1000));
    abtest::cell(l, onUnix + at / 1000);
  } else {
    l.put("%s", ",,");
  }
  l.put(",%s", startup::name(startup::now(start, at / 1000, (float)rate)));
  l.num(deg(pl.rawC100[RAW]), 2), l.num(pl.usedC, 3), l.num(rate, 3), l.num(pl.rawC100[RAW] == INT16_MIN ? NAN : pl.rhC100 / 100.0, 2);
  l.put(",%u", a.dac);
  l.num(a.hz > 0 ? a.hz : NAN, 5), l.num(abtest::errorOf(a, KEY[s]), 3), l.num(relative(w, RAW, o, s), 3);
  l.num(c.noReference ? NAN : c.reference, 3);
  if (c.noReference) l.put("%s", ",");
  else l.put(",%lu", (unsigned long)pl.refAgeMs[o]);
  l.num(c.fixed, 4), l.num(c.thermal, 4), l.num(h.setup.trim[o], 3), l.num(c.volts(), 6), l.num(keydrift::voltsOf(KEY[s]) + c.volts(), 6);
  l.put(",%u", b.dac);
  l.num(b.hz > 0 ? b.hz : NAN, 5), l.num(abtest::errorOf(b, KEY[s]), 3);
  auto both = [&](auto f) { l.num(a.hz > 0 ? f(a) : NAN, 2), l.num(b.hz > 0 ? f(b) : NAN, 2); };
  both([](const Point &p) { return p.sureC100 / 100.0; }), both([](const Point &p) { return p.jitC100 / 100.0; });
  l.put(",%d,%d,%d,", a.valid(), b.valid(), a.tries + b.tries);
  const char *sep = "";
  abtest::pointFlags(l, sep, a, "raw_"), abtest::pointFlags(l, sep, b, "comp_");
  auto flagName = [&](bool on, const char *n) {
    if (on) l.put("%s%s", sep, n), sep = "|";
  };
  flagName(c.noReference, "no_reference"), flagName(c.noTemp, "no_temperature"), flagName(c.clipped, "correction_clipped");
  flagName(c.extrapolated, "outside_training"), flagName(w.flags & keydrift::flag::RESTART, "after_restart"), flagName(w.flags & abtest::CUT, "sweep_interrupted");
  l.put(",%s,%s,%s", pl.flags & abtest::flag::COMP_FIRST ? "comp_raw" : "raw_comp", thermal::idOf(h.setup.cal).c_str(), startup::name(startup::kind(start)));
  l.num(start.tempC, 2), l.num(start.rh, 2), l.num(start.prevC, 2), l.num(start.prevEffC[o], 3);
  if (start.prevUnix) l.put(",%lu", (unsigned long)start.prevUnix);
  else l.put("%s", ",");
  if (start.offS() != startup::UNKNOWN_S) l.put(",%lu", (unsigned long)start.offS());
  else l.put("%s", ",");
  l.num(first, 3);
  l.put(",%.23s\n", h.fw);
  return (int)(l.at - out);
}

// ---- the measuring
class Runner {
 public:
  void setup(const abtest::Setup &s) {
    set_ = s;
    for (int o = 0; o < OSCS; o++) ref_[o] = NAN;
    stop();
  }
  void start(uint32_t id, uint32_t bootId, uint32_t sinceOnMs, uint32_t ms, uint8_t flags, uint32_t lateMs) {
    memset(&w_, 0, sizeof w_);
    w_.magic = SWEEP, w_.id = id, w_.bootId = bootId, w_.sinceOnMs = sinceOnMs, w_.flags = flags, w_.lateMs = lateMs;
    began_ = ms, step_ = half_ = 0, fresh_ = true;
    before_[0] = before_[1] = 0;
    note_.restart();
  }
  void stop() { step_ = -1, note_.stop(); }
  bool cut(uint32_t ms) {  // stopped halfway: is it worth saving?
    const bool some = step_ > 1;
    if (some) w_.flags |= abtest::CUT, w_.tookMs = ms - began_;
    stop();
    return some;
  }
  bool running() const { return step_ >= 0; }
  int step() const { return step_; }
  int key() const { return KEY[step_]; }
  int way() const { return half_ ^ (w_.id % 2 && key() != REF ? 1 : 0); }  // C4 always raw first: the next notes need it
  const Sweep &sweep() const { return w_; }

  bool wantsNote() const { return running() && fresh_; }
  void prepare(const abtest::Climate &now, uint32_t ms, const float hint[OSCS], float volts[OSCS]) {
    Place &p = w_.place[step_];
    const int k = key(), w = way();
    if (!half_) {
      p.flags = (w == COMP ? abtest::flag::COMP_FIRST : 0) | (set_.opt.exact ? abtest::flag::EXACT : 0);
      p.rhC100 = std::isfinite(now.rh) ? (uint16_t)std::lround(now.rh * 100) : 0;
      p.rateMilli = std::isfinite(now.rate) ? (int16_t)std::lround(std::max(-32.0f, std::min(32.0f, now.rate)) * 1000) : INT16_MIN;
      p.usedC = NAN;
    }
    p.rawC100[w] = std::isfinite(now.rawC) ? (int16_t)std::lround(now.rawC * 100) : INT16_MIN;
    if (w == COMP) p.usedC = now.filteredC;
    for (int o = 0; o < OSCS; o++) {
      if (w == COMP) p.refCt[o] = ref_[o], p.refAgeMs[o] = std::isnan(ref_[o]) ? 0 : ms - refMs_[o];
      const thermal::Correction c = thermal::correct(set_.cal, set_.opt, o, k, now.filteredC, ref_[o], set_.trim[o]);
      const double target = keydrift::targetHz(k);
      volts[o] = volts_[o] = keydrift::voltsOf(k) + (w == COMP ? c.volts() : 0);
      // Where to LOOK for the note (as in abtest.h)
      expect_[o] = w == COMP && !c.noReference ? target : target * std::pow(2.0, c.predicted() / 1200);
      if (c.noReference && hint[o] > 0 && std::fabs(std::log2(hint[o] / 261.625565)) < 0.8) expect_[o] *= hint[o] / 261.625565;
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
  bool tick(uint32_t ms) {  // true = the sweep is ready
    if (!running() || fresh_ || !note_.tick(ms)) return false;
    Place &p = w_.place[step_];
    const int w = way();
    for (int o = 0; o < OSCS; o++) {
      p.p[w][o] = note_.point(o);
      // The very first C4 has nothing before it, so it may be used at once. Later ones only after their own pair
      if (key() == REF && w == RAW && std::isnan(ref_[o])) adopt(o, p);
    }
    fresh_ = true;
    if (!half_) {
      half_ = 1;
      return false;
    }
    half_ = 0;
    p.flags |= abtest::flag::DONE;
    for (int o = 0; key() == REF && o < OSCS; o++) adopt(o, p);
    if (++step_ < PLACES) return false;
    stop();
    w_.tookMs = ms - began_;
    return true;
  }

 private:
  void adopt(int o, const Place &p) {
    if (p.p[RAW][o].valid()) ref_[o] = (float)abtest::errorOf(p.p[RAW][o], REF), refMs_[o] = began_ + p.p[RAW][o].atMs;
  }
  abtest::Setup set_{};
  Sweep w_{};
  int step_ = -1, half_ = 0;
  bool fresh_ = false;
  float ref_[OSCS] = {NAN, NAN}, volts_[OSCS] = {}, before_[OSCS] = {};
  uint32_t refMs_[OSCS] = {}, began_ = 0;
  double expect_[OSCS] = {};
  keydrift::NoteMeter note_;
};

// ---- for the screen and the web page
struct Live {
  Config cfg;
  bool armed = false, running = false;
  uint32_t session = 0, elapsedS = 0;  // elapsed since the test began
  uint32_t sweeps = 0, tookS = 0;
  int step = -1, key = REF;            // -1 = waits for the next sweep
  bool have = false;
  float first[OSCS] = {NAN, NAN}, c4[OSCS] = {NAN, NAN}, scale[OSCS] = {NAN, NAN}, rms[OSCS] = {NAN, NAN};
  const char *note = "";
};
}  // namespace warmup
