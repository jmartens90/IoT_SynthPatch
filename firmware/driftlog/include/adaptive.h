// Three-point compensation (v3.64): C4 tells how far the whole oscillator is off, C2 and C6 tell what is wrong with
// the octaves. Does a cold oscillator then play in tune within ten minutes? This test really measures it.
//
//   RAW        exactly 1 V per octave
//   CURRENT    thermal.h as it is: table, temperature, trim, and the last raw C4
//   ADAPTIVE   CURRENT, and what C2 and C6 said:   scale = (error of C6 - error of C2) / 4 octaves
//                                                  extra = -scale x octaves from C4   (cents)
//
// The errors of C2 and C6 are those of CURRENT, never of ADAPTIVE. So a new scale takes the place of the old one and
// nothing adds up over time. A bad C2 or C6 gives no new scale: the older one stays, and is marked as stale.
//
// One sweep: C4 C2 C6 C4 C1 C3 C5 C7 C8 C4. C1 C3 C5 C7 C8 give the score, because the correction never saw those.
// As in the simulation it is based on, a sweep uses the scale of the sweep BEFORE it (or, a setting, the newest one).
// While it warms up the pitch moves between C2 and C6. "Bracketed" takes that off, with the C4 before and after them.
// Both ways are calculated and saved every time, the setting says which one is played.
//
// At the end all 88 keys, CURRENT and ADAPTIVE, with a scale that stands still. Nothing here changes normal playing.
// Only maths and a state machine: tested with tools/test_adaptive.cpp. src/octdrift.cpp plays and saves it.
#pragma once
#include "warmup.h"

namespace adaptive {
using abtest::Climate;
using abtest::OSCS;
using abtest::Point;
using octdrift::Line;
enum Way { RAW, CURRENT, ADAPTIVE, WAYS };
constexpr int REF = 60, LOW_KEY = 36, HIGH_KEY = 84;
constexpr int PLACES = 10;  // of one record. The 88 keys at the end take ten records
constexpr int KEY[PLACES] = {REF, LOW_KEY, HIGH_KEY, REF, 24, 48, 72, 96, 108, REF};
constexpr int LAST_STEPS = keydrift::STEPS;  // 97: 88 keys and 9 times C4
constexpr float MAX_SCALE = 100;             // ct per octave: more than this is no oscillator that warms up
constexpr bool isReference(int key) { return key == REF || key == LOW_KEY || key == HIGH_KEY; }

struct Config {
  uint32_t durationS = 5400;
  uint32_t everyS = 0;     // a new scale at most this often. 0 = every sweep
  uint8_t bracket = 0;     // 1 = play the bracketed scale
  uint8_t newest = 0;      // 1 = use the C2 and C6 of this same sweep, not those of the one before
  uint8_t last88 = 1;      // all keys at the end
  uint8_t predict = 0;     // v3.71 1 = play a prediction instead of the adaptive correction. 1 + minutes: see stopS()
};
constexpr uint8_t NEVER = 255;
// v3.72.4 an experiment: measure for 10 minutes, and then ONE more C4, the first after this moment. Only the pitch moves with it
constexpr uint8_t AGAIN_15 = 201, AGAIN_20 = 202;
inline double againS(const Config &c) { return c.predict == AGAIN_15 ? 900 : c.predict == AGAIN_20 ? 1200 : 0; }
// The prediction may listen until this moment (since power on, or since the test began). After that it only gets the temperature
inline double stopS(const Config &c) { return !c.predict ? 0 : c.predict == NEVER ? 1e9 : againS(c) ? 600 : (c.predict - 1) * 60.0; }
// Notes count after the last thing that it measured. (With a C4 more: that one can be half a round away)
inline double scoreS(const Config &c) { return againS(c) ? againS(c) + 40 : stopS(c); }
inline Config checked(Config c) {
  if (c.predict > 181 && c.predict != NEVER && !againS(c)) c.predict = 0;
  c.durationS = std::min<uint32_t>(24 * 3600, std::max<uint32_t>(300, c.durationS));
  c.everyS = std::min<uint32_t>(7200, c.everyS);
  return c;
}

// ---- the file /multi/<start>.adp: the head, then sweeps and marks (warmup::Mark). About 2.2 KB per sweep
constexpr uint32_t HEAD = 0x31504441, SWEEP = 0x32504441;  // "ADP1" ..
struct Head {
  warmup::Head base;  // its magic is HEAD
  Config cfg;
  uint32_t beganOnMs;  // since power on
};
namespace flag {  // of a place
constexpr uint8_t DONE = 1, ADAPTIVE_FIRST = 2, REUSED = 4, EXACT = 8, STALE = 16, NO_RAW = 32;
constexpr uint8_t PREDICTED = 64;  // v3.71 ADAPTIVE played a prediction here, see predictedCt()
constexpr uint8_t SCREEN = 128;    // v3.72 the module's screen was on: that moves the pitch a few ct
}
struct Estimate {
  float ct = NAN;      // ct per octave that CURRENT leaves. NAN = could not be measured
  uint32_t onMs = 0;   // when its last note was measured, since power on
  int32_t sweep = -1;
};
struct Place {
  Point p[WAYS][OSCS];
  float refCt[OSCS];      // the raw C4 that was used, and when that was measured (since power on)
  uint32_t refOnMs[OSCS];
  Estimate scale[OSCS];   // what was used
  float usedC;
  int16_t rawC100, rateMilli;  // INT16_MIN = not known
  uint16_t rhC100;
  uint8_t key, flags;
};
struct Sweep {
  uint32_t magic, id, bootId, sinceOnMs, tookMs;
  uint8_t last, first, n, flags;  // last = 1: part of the 88 keys, from step `first`. flags = as in warmup.h
  Estimate plain[OSCS], bracket[OSCS];  // measured IN this sweep
  Place place[PLACES];
};
static_assert(sizeof(Place) == 196 && sizeof(Sweep) == 24 + 48 + PLACES * 196, "file layout");

inline bool done(const Place &p) { return p.flags & flag::DONE; }
inline bool usable(const Point &p) { return p.valid() && !(p.flags & keydrift::flag::CLIPPED); }
inline double errorOf(const Place &p, int way, int o) { return p.p[way][o].valid() ? abtest::errorOf(p.p[way][o], p.key) : NAN; }
inline float octaves(int key) { return (key - REF) / 12.0f; }
inline thermal::Correction currentOf(const abtest::Setup &s, const Place &p, int o) {
  thermal::Options opt = s.opt;
  opt.exact = p.flags & flag::EXACT;
  return thermal::correct(s.cal, opt, o, p.key, p.usedC, p.refCt[o], s.trim[o]);
}
inline float extraCt(const Place &p, int o) { return std::isfinite(p.scale[o].ct) ? -p.scale[o].ct * octaves(p.key) : 0; }
// v3.71 a place with PREDICTED keeps what was predicted for it in the same bytes: scale.ct = ct per octave, and the pitch of C4 in
// scale.sweep (0.01 ct). So the files stay the same
inline float predictedCt(const Place &p, int o) { return p.flags & flag::PREDICTED ? p.scale[o].sweep / 100.0f : NAN; }
// The correction of ADAPTIVE, in volts
inline double thirdVolts(const abtest::Setup &s, const Place &p, int o) {
  if (!(p.flags & flag::PREDICTED)) return currentOf(s, p, o).volts() + extraCt(p, o) / 1200;
  Place q = p;
  q.refCt[o] = predictedCt(p, o);  // instead of the C4 that was just measured
  const double c = currentOf(s, q, o).volts(), scale = p.scale[o].ct / 1200;
  if (!s.opt.exact) return c - scale * (p.key - REF) / 12;
  // The octave error counts for the voltage that is really played, and a cold oscillator needs 200 ct more than the note says:
  // with 22 ct per octave that alone is 4 ct. So V = note + c - scale x V, solved for V
  const double note = keydrift::voltsOf(p.key);
  return (note + c) / (1 + scale) - note;
}
struct Sweep;
// Somebody who predicts the error of C4 and the octaves (predict::Player). heard = this place is measured, it may learn from it
struct Prophet {
  virtual ~Prophet() = default;
  virtual void temp(double onS, float c) = 0;
  virtual bool ask(int o, double onS, float &pitchCt, float &scaleCt) = 0;  // false = nothing to go on yet
  virtual void heard(const Sweep &w, int place) = 0;
};
// The scale out of C2 and C6. before, after = the raw C4 around them (nullptr = the plain way)
inline float scaleOf(const Place &low, const Place &high, int o, const Place *before = nullptr, const Place *after = nullptr) {
  if (!usable(low.p[CURRENT][o]) || !usable(high.p[CURRENT][o]) || !std::isfinite(low.refCt[o]) || !std::isfinite(high.refCt[o])) return NAN;
  double e[2] = {errorOf(low, CURRENT, o), errorOf(high, CURRENT, o)};
  if (before) {
    const Point &a = before->p[RAW][o], &b = after->p[RAW][o];
    if (!usable(a) || !usable(b) || b.atMs <= a.atMs) return NAN;
    const double ea = abtest::errorOf(a, REF), eb = abtest::errorOf(b, REF);
    const Place *q[2] = {&low, &high};
    // how far C4 had moved away from the one that corrected this note
    for (int i = 0; i < 2; i++) e[i] -= ea + (eb - ea) * ((double)q[i]->p[CURRENT][o].atMs - a.atMs) / ((double)b.atMs - a.atMs) - q[i]->refCt[o];
  }
  const double s = (e[1] - e[0]) / ((HIGH_KEY - LOW_KEY) / 12.0);
  return std::fabs(s) <= MAX_SCALE ? (float)s : NAN;
}

// ---- the statistics
struct Tally {  // 0.1 ct up to 5, 0.5 up to 20, then 2.5 up to 120
  static constexpr int BINS = 120;
  uint32_t n, bad, in[4];  // within 1, 2, 5 and 10 cents
  float max;
  double sum, sq;
  uint16_t bin[BINS];
  void add(double e) {
    if (!std::isfinite(e)) return;
    const float a = (float)std::fabs(e), limit[4] = {1, 2, 5, 10};
    n++, sum += e, sq += e * e, max = std::max(max, a);
    for (int i = 0; i < 4; i++) in[i] += a <= limit[i];
    uint16_t &b = bin[a < 5 ? (int)(a * 10) : a < 20 ? 50 + (int)((a - 5) * 2) : std::min(BINS - 1, 80 + (int)((a - 20) / 2.5f))];
    if (b < 65535) b++;
  }
  void add(const Tally &t) {
    n += t.n, bad += t.bad, max = std::max(max, t.max), sum += t.sum, sq += t.sq;
    for (int i = 0; i < 4; i++) in[i] += t.in[i];
    for (int i = 0; i < BINS; i++) bin[i] = (uint16_t)std::min(65535, bin[i] + t.bin[i]);
  }
  float rms() const { return n ? std::sqrt(sq / n) : NAN; }
  float mean() const { return n ? sum / n : NAN; }
  float within(int i) const { return n ? 100.0f * in[i] / n : NAN; }
  float p95() const {
    uint32_t left = (uint32_t)std::ceil(0.95 * n);
    for (int i = 0; n && i < BINS; i++) {
      if (bin[i] >= left) return std::min(max, i < 50 ? (i + 1) / 10.0f : i < 80 ? 5 + (i - 49) / 2.0f : 20 + (i - 79) * 2.5f);
      left -= bin[i];
    }
    return n ? max : NAN;
  }
};
enum Period { ALL, M0, M5, M10, M15, M30, M60, KEYS88, PERIODS };
constexpr const char *PERIOD_NAME[PERIODS] = {"The whole test", "0-5 min", "5-10 min", "10-15 min", "15-30 min", "30-60 min", "From 60 min", "88 keys at the end"};
// Minutes count from power on when the test began right after it, else from the start of the test
inline double originS(const Head &h) { return h.beganOnMs < 300000 ? 0 : h.beganOnMs / 1000.0; }
inline Period periodOf(double s) { return s < 300 ? M0 : s < 600 ? M5 : s < 900 ? M10 : s < 1800 ? M15 : s < 3600 ? M30 : M60; }
struct Stable {  // when does it get within 5 cents, and stay there?
  float firstS, fromS;  // NAN = not yet
  void sweep(double s, bool good) {
    if (good && std::isnan(firstS)) firstS = s;
    if (!good) fromS = NAN;
    else if (std::isnan(fromS)) fromS = s;
  }
};
struct Table {  // what was really measured. 14 KB
  Tally cell[OSCS][PERIODS][WAYS];
  Stable stable[OSCS][WAYS];
  uint32_t sweeps;
  void clear() {
    memset((void *)this, 0, sizeof *this);
    for (auto &a : stable)
      for (Stable &s : a) s.firstS = s.fromS = NAN;
  }
  // Only the notes that the correction never saw, and only where every way has a good measurement
  static bool counts(const Place &p) { return done(p) && !isReference(p.key); }
  static bool matched(const Place &p, int o) {
    return ((p.flags & flag::NO_RAW) || p.p[RAW][o].valid()) && p.p[CURRENT][o].valid() && p.p[ADAPTIVE][o].valid() && std::isfinite(p.refCt[o]);
  }
  // In a test that played a prediction only the notes after the stop count
  void add(const Sweep &w, double origin, const Config &cfg = {}) {
    sweeps += !w.last;
    if (w.last && !w.first)  // (began again after a restart: only the last time counts)
      for (auto &a : cell) memset((void *)a[KEYS88], 0, sizeof a[KEYS88]);
    for (int o = 0; o < OSCS; o++) {
      int n = 0;
      bool good[WAYS] = {true, true, true};
      for (int i = 0; i < w.n; i++) {
        const Place &p = w.place[i];
        if (!counts(p)) continue;
        if (cfg.predict && (!(p.flags & flag::PREDICTED) || (!w.last && cfg.predict != NEVER && (w.sinceOnMs + p.p[CURRENT][o].atMs) / 1000.0 - origin <= scoreS(cfg)))) continue;
        const Period at = w.last ? KEYS88 : periodOf((w.sinceOnMs + p.p[CURRENT][o].atMs) / 1000.0 - origin);
        for (int k = 0; k < WAYS; k++) {
          if (k == RAW && (p.flags & flag::NO_RAW)) continue;
          Tally *to[2] = {&cell[o][at][k], w.last ? nullptr : &cell[o][ALL][k]};
          const double e = errorOf(p, k, o);
          for (Tally *t : to)
            if (t) {
              if (matched(p, o)) t->add(e);
              else t->bad += !p.p[k][o].valid();
            }
          if (std::isfinite(e)) good[k] &= std::fabs(e) <= 5, n += k == CURRENT;
        }
      }
      if (!w.last && n)
        for (int k = 0; k < WAYS; k++) stable[o][k].sweep(w.sinceOnMs / 1000.0 - origin, good[k]);
    }
  }
};

// ---- CSV: one line per note per oscillator
constexpr int CSV_LINE = 1100;
constexpr const char *CSV_HEAD =
    "session_id,boot_id,firmware,calibration_id,oscillator,sweep_id,step,midi,note,is_reference,is_independent_evaluation,"
    "uptime_s,raw_elapsed_s,current_elapsed_s,adaptive_elapsed_s,unix_time,startup_temperature_c,temp_raw_c,temp_filtered_c,"
    "temp_rate_c_per_min,rh_pct,thermal_state,estimated_power_off_seconds,initial_reference_error_ct,target_hz,raw_hz,current_hz,adaptive_hz,"
    "raw_error_ct,current_error_ct,adaptive_error_ct,reference_c2_error_ct,reference_c4_error_ct,reference_c6_error_ct,"
    "residual_scale_ct_oct,residual_scale_bracketed_ct_oct,applied_scale_ct_oct,scale_reference_age_s,pitch_reference_age_s,"
    "reference_source_sweep,static_correction_ct,thermal_correction_ct,reference_correction_ct,manual_scale_correction_ct,"
    "adaptive_correction_ct,raw_dac_code,current_dac_code,adaptive_dac_code,raw_std_error_ct,current_std_error_ct,adaptive_std_error_ct,"
    "raw_valid,current_valid,adaptive_valid,saturated,order,scale_method,flags\n";
inline startup::State stateAt(const startup::Info &i, double onS, double rate) { return startup::now(i, (uint32_t)onS, (float)rate); }
// refs = the errors of CURRENT at C2 and C6 that the scale came from (as far as this file knows). first = the first raw C4
inline int csvLine(char *out, int size, uint32_t session, const Head &h, const Sweep &w, uint32_t onUnix, int i, int o, const float refs[2], float first) {
  const Place &p = w.place[i];
  const thermal::Correction c = currentOf(h.base.setup, p, o);
  startup::Info start = h.base.start;
  start.onUnix = onUnix;
  const double rate = p.rateMilli == INT16_MIN ? (double)NAN : p.rateMilli / 1000.0, base = w.sinceOnMs / 1000.0;
  const bool noRaw = p.flags & flag::NO_RAW;
  auto when = [&](int k) { return base + p.p[k][o].atMs / 1000.0; };
  char name[8];
  keydrift::noteName(p.key, name);
  Line l{out, out + size};
  l.put("%lu,%lu,%.23s,%s,%d,%lu,%d,%d,%s,%d,%d", (unsigned long)session, (unsigned long)w.bootId, h.base.fw, thermal::idOf(h.base.setup.cal).c_str(), o + 1,
        (unsigned long)w.id, w.first + i + 1, p.key, name, isReference(p.key), !isReference(p.key));
  l.num(when(CURRENT), 2), l.num(noRaw ? NAN : when(RAW), 2), l.num(when(CURRENT), 2), l.num(when(ADAPTIVE), 2);
  if (onUnix) l.put(",%lu", (unsigned long)(onUnix + (uint32_t)when(CURRENT)));
  else l.put("%s", ",");
  l.num(start.tempC, 2), l.num(p.rawC100 == INT16_MIN ? NAN : p.rawC100 / 100.0, 2), l.num(p.usedC, 3), l.num(rate, 3), l.num(p.rhC100 ? p.rhC100 / 100.0 : NAN, 1);
  l.put(",%s", startup::name(stateAt(start, when(CURRENT), rate)));
  if (start.offS() != startup::UNKNOWN_S) l.put(",%lu", (unsigned long)start.offS());
  else l.put("%s", ",");
  l.num(first, 3), l.num(keydrift::targetHz(p.key), 6);
  for (int k = 0; k < WAYS; k++) l.num(p.p[k][o].hz > 0 ? p.p[k][o].hz : NAN, 5);
  for (int k = 0; k < WAYS; k++) l.num(p.p[k][o].hz > 0 ? abtest::errorOf(p.p[k][o], p.key) : NAN, 3);
  l.num(refs[0], 3), l.num(p.refCt[o], 3), l.num(refs[1], 3);
  l.num(w.plain[o].ct, 4), l.num(w.bracket[o].ct, 4), l.num(p.scale[o].ct, 4);
  const bool have = std::isfinite(p.scale[o].ct), haveRef = std::isfinite(p.refCt[o]);
  l.num(have ? when(ADAPTIVE) - p.scale[o].onMs / 1000.0 : NAN, 1), l.num(haveRef ? when(CURRENT) - p.refOnMs[o] / 1000.0 : NAN, 1);
  if (have) l.put(",%ld", (long)p.scale[o].sweep);
  else l.put("%s", ",");
  l.num(-c.fixed, 4), l.num(-c.thermal, 4), l.num(haveRef ? -p.refCt[o] : NAN, 3), l.num(c.trim + 0.0f, 4), l.num(extraCt(p, o) + 0.0f, 4);
  for (int k = 0; k < WAYS; k++) k == RAW && noRaw ? l.put("%s", ",") : l.put(",%u", p.p[k][o].dac);
  for (int k = 0; k < WAYS; k++) l.num(p.p[k][o].hz > 0 ? p.p[k][o].sureC100 / 100.0 : NAN, 2);
  uint8_t all = 0;
  for (int k = 0; k < WAYS; k++) l.put(",%d", p.p[k][o].valid()), all |= p.p[k][o].flags;
  l.put(",%d,%s,%s,", !!(all & keydrift::flag::CLIPPED) || c.clipped, p.flags & flag::ADAPTIVE_FIRST ? "adaptive_current" : "current_adaptive",
        h.cfg.bracket ? "bracketed" : "plain");
  const char *sep = "";
  auto name1 = [&](bool on, const char *n) {
    if (on) l.put("%s%s", sep, n), sep = "|";
  };
  name1(w.last, "final_88"), name1(!have, "no_scale_yet"), name1(have && (p.flags & flag::STALE), "stale_scale"), name1(!haveRef, "no_reference"), name1(p.flags & flag::SCREEN, "screen_on");
  name1(p.flags & flag::REUSED, "adaptive_is_current"), name1(noRaw, "raw_not_measured"), name1(c.noTemp, "no_temperature"), name1(c.extrapolated, "outside_training");
  name1(c.clipped, "correction_clipped"), name1(w.flags & keydrift::flag::RESTART, "after_restart"), name1(w.flags & abtest::CUT, "sweep_interrupted");
  const char *WAY[WAYS] = {"raw_", "current_", "adaptive_"};
  for (int k = 0; k < WAYS; k++)
    if (!(k == RAW && noRaw) && !(k == ADAPTIVE && (p.flags & flag::REUSED))) abtest::pointFlags(l, sep, p.p[k][o], WAY[k]);
  l.put("%s", "\n");
  return (int)(l.at - out);
}

// ---- the measuring
class Runner {
 public:
  void setup(const abtest::Setup &s, const Config &c, Prophet *who = nullptr) {
    set_ = s, cfg_ = c, who_ = c.predict ? who : nullptr;
    for (int o = 0; o < OSCS; o++) ref_[o] = Ref(), use_[o] = found_[o] = Estimate();
    stop();
  }
  // After a restart of the firmware: the last scale that was measured counts on
  void restore(const Sweep &w) {
    for (int o = 0; o < OSCS; o++) {
      const Estimate &e = cfg_.bracket ? w.bracket[o] : w.plain[o];
      if (std::isfinite(e.ct)) found_[o] = e;
    }
  }
  // last = all the keys
  void start(uint32_t id, uint32_t bootId, uint32_t sinceOnMs, uint32_t ms, uint8_t flags, bool last) {
    began_ = ms, onMs_ = sinceOnMs, step_ = 0, half_ = 0, fresh_ = true;
    record(id, bootId, flags, last, 0);
    before_[0] = before_[1] = 0;
    for (int o = 0; o < OSCS; o++) take(o);
    note_.restart();
  }
  void stop() { step_ = -1, note_.stop(); }
  bool cut(uint32_t ms) {  // stopped halfway: is it worth saving?
    const bool some = running() && w_.n > 1;
    if (some) w_.flags |= abtest::CUT, w_.tookMs = ms - began_;
    if (some) out_ = w_;
    stop();
    return some;
  }
  bool running() const { return step_ >= 0; }
  bool last() const { return w_.last; }
  int step() const { return step_; }
  int steps() const { return w_.last ? LAST_STEPS : PLACES; }
  int key() const { return w_.last ? keydrift::keyOf(false, step_) : KEY[step_]; }
  int way() const {  // which one now. C4: raw first, the next notes need it. Then CURRENT and ADAPTIVE, in turns first
    const bool swap = (w_.last ? step_ : w_.id) % 2;
    const int second = swap ? ADAPTIVE : CURRENT, third = swap ? CURRENT : ADAPTIVE;
    if (key() == REF) return half_ ? CURRENT : RAW;
    if (w_.last) return half_ ? third : second;
    return half_ == 0 ? RAW : half_ == 1 ? second : third;
  }
  const Sweep &sweep() const { return out_; }  // the last one that is ready
  float scale(int o) const { return use_[o].ct; }
  uint32_t scaleOnMs(int o) const { return use_[o].onMs; }

  bool wantsNote() const { return running() && fresh_; }
  void prepare(const Climate &now, uint32_t ms, const float hint[OSCS], float volts[OSCS]) {
    Place &p = place();
    const int k = key(), w = way();
    if (!half_) {
      p.key = k;
      p.flags = (set_.opt.exact ? flag::EXACT : 0) | (w_.last && k != REF ? flag::NO_RAW : 0) | (k == REF ? flag::REUSED : 0) |
                ((w_.last ? step_ : w_.id) % 2 && k != REF ? flag::ADAPTIVE_FIRST : 0) | (now.screen ? flag::SCREEN : 0);
      p.rhC100 = std::isfinite(now.rh) ? (uint16_t)std::lround(now.rh * 100) : 0;
      p.rateMilli = std::isfinite(now.rate) ? (int16_t)std::lround(std::max(-32.0f, std::min(32.0f, now.rate)) * 1000) : INT16_MIN;
      p.rawC100 = std::isfinite(now.rawC) ? (int16_t)std::lround(now.rawC * 100) : INT16_MIN;
      p.usedC = now.filteredC;  // CURRENT and ADAPTIVE get the same temperature and the same C4: only the scale differs
      for (int o = 0; o < OSCS; o++) {
        p.p[RAW][o].hz = p.p[CURRENT][o].hz = p.p[ADAPTIVE][o].hz = NAN;
        p.refCt[o] = ref_[o].ct, p.refOnMs[o] = ref_[o].onMs, p.scale[o] = use_[o];
        if (std::isfinite(use_[o].ct) && !w_.last && use_[o].sweep < (int32_t)w_.id - 1 && !cfg_.everyS) p.flags |= flag::STALE;
      }
      if (who_) predict(now, ms);
    } else if (who_ && w == ADAPTIVE) {
      predict(now, ms);  // again: cold oscillators move in the seconds since RAW
    }
    for (int o = 0; o < OSCS; o++) {
      const thermal::Correction c = currentOf(set_, p, o);
      const float extra = extraCt(p, o);
      const double target = keydrift::targetHz(k);
      volts[o] = volts_[o] = keydrift::voltsOf(k) + (w == RAW ? 0 : w == ADAPTIVE ? thirdVolts(set_, p, o) : c.volts());
      // Only where to LOOK for the note: what is found does not depend on it
      expect_[o] = target * std::pow(2.0, ((w != RAW && !c.noReference ? 0 : c.predicted()) - (w == ADAPTIVE || (p.flags & flag::PREDICTED && w == CURRENT) ? 0 : extra)) / 1200);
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
  // True = sweep() is ready to save. With all the keys that is after every ten, and then it goes on by itself
  bool tick(uint32_t ms) {
    if (!running() || fresh_ || !note_.tick(ms)) return false;
    Place &p = place();
    const int w = way();
    for (int o = 0; o < OSCS; o++) {
      p.p[w][o] = note_.point(o);
      // The very first C4 has nothing before it, so its own second half may use it
      if (key() == REF && w == RAW && std::isnan(ref_[o].ct) && adopt(o, p)) p.refCt[o] = ref_[o].ct, p.refOnMs[o] = ref_[o].onMs;
    }
    fresh_ = true;
    if (++half_ < (key() == REF || w_.last ? 2 : 3)) return false;
    half_ = 0;
    p.flags |= flag::DONE;
    for (int o = 0; o < OSCS; o++) {
      if (key() != REF) continue;
      p.p[ADAPTIVE][o] = p.p[CURRENT][o];  // the same voltage: C4 is where the octaves are counted from
      adopt(o, p);
    }
    w_.n++;
    if (!w_.last) learn();
    if (who_ && !w_.last) who_->heard(w_, w_.n - 1);
    step_++;
    const bool ended = step_ >= steps();
    if (!ended && w_.n < PLACES) return false;
    w_.tookMs = ms - began_;
    out_ = w_;
    if (ended) stop();
    else record(w_.id, w_.bootId, w_.flags, true, step_);
    return true;
  }

 private:
  struct Ref {
    float ct = NAN;
    uint32_t onMs = 0;
  };
  Place &place() { return w_.place[w_.n]; }
  void record(uint32_t id, uint32_t bootId, uint8_t flags, bool last, int first) {
    memset((void *)&w_, 0, sizeof w_);
    w_.magic = SWEEP, w_.id = id, w_.bootId = bootId, w_.sinceOnMs = onMs_, w_.flags = flags, w_.last = last, w_.first = first;
    for (int o = 0; o < OSCS; o++) w_.plain[o] = w_.bracket[o] = Estimate();
  }
  bool adopt(int o, const Place &p) {
    if (!usable(p.p[RAW][o])) return false;
    ref_[o] = {(float)abtest::errorOf(p.p[RAW][o], REF), onMs_ + p.p[RAW][o].atMs};
    return true;
  }
  void predict(const Climate &now, uint32_t ms) {
    Place &p = place();
    const uint32_t on = onMs_ + (ms - began_);
    if (std::isfinite(now.rawC)) who_->temp(on / 1000.0, now.rawC);
    float ct[OSCS], scale[OSCS];
    bool all = p.key != REF;
    for (int o = 0; o < OSCS; o++) all = who_->ask(o, on / 1000.0, ct[o], scale[o]) && std::fabs(ct[o]) < 2000 && all;
    p.flags = (p.flags & ~(flag::STALE | flag::PREDICTED)) | (all ? flag::PREDICTED : 0);
    for (int o = 0; o < OSCS; o++) p.scale[o] = all ? Estimate{scale[o], on, (int32_t)std::lround(ct[o] * 100)} : Estimate();
  }
  void learn() {  // after C6 the plain scale is known, after the C4 behind it the bracketed one
    if (w_.n != 3 && w_.n != 4) return;
    for (int o = 0; o < OSCS; o++) {
      const Place *p = w_.place;
      const bool b = w_.n == 4;
      Estimate &e = b ? w_.bracket[o] : w_.plain[o];
      e.ct = b ? scaleOf(p[1], p[2], o, &p[0], &p[3]) : scaleOf(p[1], p[2], o);
      e.onMs = onMs_ + (b ? p[3].p[RAW][o].atMs : std::max(p[1].p[CURRENT][o].atMs, p[2].p[CURRENT][o].atMs)), e.sweep = w_.id;
      if (b == !!cfg_.bracket && std::isfinite(e.ct)) found_[o] = e;
      if (cfg_.newest && b) take(o);
    }
  }
  void take(int o) {  // replaces the old one, never on top of it
    if (std::isfinite(found_[o].ct) && (std::isnan(use_[o].ct) || found_[o].onMs - use_[o].onMs >= cfg_.everyS * 1000)) use_[o] = found_[o];
  }
  abtest::Setup set_{};
  Config cfg_;
  Prophet *who_ = nullptr;
  Sweep w_{}, out_{};
  Ref ref_[OSCS];
  Estimate use_[OSCS], found_[OSCS];
  int step_ = -1, half_ = 0;
  bool fresh_ = false;
  float volts_[OSCS] = {}, before_[OSCS] = {};
  uint32_t began_ = 0, onMs_ = 0;
  double expect_[OSCS] = {};
  keydrift::NoteMeter note_;
};

// ---- for the screen and the web page
struct Live {
  Config cfg;
  bool armed = false, running = false, last = false;
  uint32_t session = 0, elapsedS = 0, sweeps = 0, tookS = 0, leftS = 0;
  int step = -1, steps = PLACES, key = REF, way = 0;
  bool have = false;
  float rms[OSCS][WAYS] = {{NAN, NAN, NAN}, {NAN, NAN, NAN}};  // of the last sweep
  float scale[OSCS] = {NAN, NAN};                              // that is used now
  uint32_t scaleOnMs[OSCS] = {0, 0};
  bool valid[OSCS] = {false, false};                           // the last C2 and C6 were good
  const char *note = "";
};
}  // namespace adaptive
