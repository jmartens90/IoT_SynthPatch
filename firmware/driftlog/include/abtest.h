// Thermal A/B validation (v3.59): does the correction of thermal.h really work, also in a colder room?
//
// It is the 88-note sweep of keydrift.h (C4 at both ends and after every 12 keys, up and down in turns), but
// every note is played and measured TWICE:
//   A = raw           exactly 1 V per octave, nothing corrected
//   B = compensated   the voltage that thermal.h calculates
// B is a real measurement of the oscillator, not a sum. Even sweeps measure A first, odd pairs of sweeps B.
//
// Fair play: a correction may only use what was known BEFORE it. That is the frozen table, the temperature,
// and the last raw C4 from before this note. A note never corrects itself, and that also goes for C4: the
// compensated C4 uses the raw C4 of the reference before it (about a minute old).
//
// Between the sweeps the jacks stay at raw 0 V, so the drift log shows the natural drift. Once a minute one
// CHECK measures C4 raw and compensated.
//
// Only maths and a state machine: tested with tools/test_abtest.cpp. src/octdrift.cpp plays and saves it.
#pragma once
#include "keydrift.h"
#include "thermal.h"

namespace abtest {
using keydrift::FIRST;
using keydrift::isRef;
using keydrift::KEYS;
using keydrift::keyOf;
using keydrift::LAST_KEY;
using keydrift::OSCS;
using keydrift::Point;
using keydrift::REF;
using keydrift::stepOf;
using octdrift::Line;
constexpr int PLACES = keydrift::STEPS;  // 97: 88 keys and 9 references
enum Way { RAW = 0, COMP = 1 };

// ---- the file: the head, then records. About 12 KB per sweep, 1.9 MB per day
constexpr uint32_t HEAD = 0x31544241, SWEEP = 0x32544241, CHECK = 0x33544241, MARK = 0x34544241;  // "ABT1" ..
struct Setup {  // what the whole test keeps using, whatever is imported or switched meanwhile
  thermal::Cal cal;
  thermal::Options opt;
  float tauS;
  uint8_t turns;  // 1 = four sweeps with the plain formula, four with the exact one, and so on (thermal.h)
  uint8_t spare[3];
  float trim[OSCS];  // v3.61 the scale trim, ct per octave (older files have 0 here, and that is right)
  uint8_t spare2[4];
};
struct Head {
  octdrift::FileHead base;  // its magic is HEAD
  Setup setup;
};
namespace flag {  // of a place
constexpr uint8_t DONE = 1;         // measured. Not set = the sweep was stopped before it
constexpr uint8_t COMP_FIRST = 2;
constexpr uint8_t TEMP_HELD = 4;    // the sensor was silent: an older temperature was used
constexpr uint8_t EXACT = 8;        // the exact calculation (thermal.h), not the plain formula
}  // namespace flag
struct Place {
  Point p[2][OSCS];         // [RAW or COMP][oscillator]
  float refCt[OSCS];        // the error of raw C4 that B was corrected with. NAN = there was none yet
  uint32_t refAgeMs[OSCS];  // how old that was
  float usedC;              // the filtered temperature B was corrected with. NAN = none
  int16_t rawC100[2];       // the sensor itself, during A and B. INT16_MIN = no reading
  int16_t rateMilli;        // thousandths of a degree per minute. INT16_MIN = not known yet
  uint16_t rhC100;
  uint8_t flags, spare[3];
};
struct Sweep {
  uint32_t magic, t, id, tookMs, lateMs;  // lateMs = began this long after its place in the schedule
  uint8_t flags, spare[3];                // keydrift::flag::RESTART, DOWN, or CUT
  Place place[PLACES];
  bool down() const { return flags & keydrift::flag::DOWN; }
};
constexpr uint8_t CUT = 4;  // sweep flag: stopped halfway
struct Check {
  uint32_t magic, t, id;  // id = of the last sweep that began, 0xffffffff = none yet
  Place place;
};
struct Mark {
  uint32_t magic, t, kind, id;
};
enum Kind : uint32_t { FINISHED = 1, STOPPED = 2, BEGAN = 3, RESTARTED = 4 };
static_assert(sizeof(Head) == 40 + 760 + 8 + 4 + 16 && sizeof(Place) == 128 && sizeof(Sweep) == 24 + 97 * 128 && sizeof(Check) == 140 && sizeof(Mark) == 16,
              "file layout");

// ---- calculations. NAN = can't be calculated
inline double errorOf(const Point &p, int key) { return p.hz > 0 ? 1200.0 * std::log2(p.hz / keydrift::targetHz(key)) : NAN; }
inline thermal::Correction correctionOf(const Place &p, const Setup &s, int o, int key) {
  thermal::Options opt = s.opt;
  opt.exact = p.flags & flag::EXACT;
  return thermal::correct(s.cal, opt, o, key, p.usedC, p.refCt[o], s.trim[o]);
}
inline bool done(const Place &p) { return p.flags & flag::DONE; }
inline bool pairOk(const Place &p, int o) {  // both measurements are good, and B really had a reference
  return done(p) && p.p[RAW][o].valid() && p.p[COMP][o].valid() && std::isfinite(p.refCt[o]);
}
// The error with that of C4 taken off: C4 measured in the same way (raw or compensated), on a straight line
// between the reference before and after this note. For looking back only, the test itself never uses it.
inline double relativeCents(const Sweep &w, int way, int o, int step) {
  auto good = [&](int s) { return isRef(s) && done(w.place[s]) && w.place[s].p[way][o].valid(); };
  int a = step, b = step;
  while (a >= 0 && !good(a)) a--;
  while (b < PLACES && !good(b)) b++;
  if (a < 0 || b >= PLACES) return NAN;
  const Point &pa = w.place[a].p[way][o], &pb = w.place[b].p[way][o], &p = w.place[step].p[way][o];
  const double ea = errorOf(pa, REF), eb = errorOf(pb, REF), span = (double)pb.atMs - pa.atMs;
  return errorOf(p, keyOf(w.down(), step)) - (span > 0 ? ea + (eb - ea) * ((double)p.atMs - pa.atMs) / span : ea);
}
inline double tempOf(const Sweep &w) {
  double sum = 0;
  int n = 0;
  for (const Place &p : w.place)
    for (int16_t c : p.rawC100)
      if (done(p) && c != INT16_MIN) sum += c / 100.0, n++;
  return n ? sum / n : NAN;
}

struct Errors {  // of one oscillator in one sweep, over the good pairs
  double c4 = NAN;                          // C4 itself, the average of the references
  double rms = NAN, mean = NAN, p95 = NAN, max = NAN;  // absolute: against the note it should be
  double relRms = NAN;                      // with C4 taken off
  double span27 = NAN, spanAll = NAN;       // C2..C7 and A0..C8: off by
  double octave[7] = {NAN, NAN, NAN, NAN, NAN, NAN, NAN};  // C1-C2 .. C7-C8
};
struct Stats {
  int pairs = 0, badPairs = 0;
  Errors way[2];
  double within[4] = {NAN, NAN, NAN, NAN};  // % of the compensated notes within 0.5, 1, 2 and 5 ct
  double better = NAN, betterRel = NAN;     // % less error: absolute, and with C4 taken off from both
  double betterC4 = NAN;                    // % less error than when you only keep C4 in tune
};
inline double improvement(double before, double after) { return before > 0 ? 100 * (1 - after / before) : NAN; }
inline Stats stats(const Sweep &w, int o) {
  Stats r;
  double c4only = 0;
  int nc = 0, in[4] = {};
  for (int way = 0; way < 2; way++) {
    Errors &e = r.way[way];
    float all[KEYS];
    double sq = 0, sum = 0, rel = 0, c4 = 0;
    int n = 0, nr = 0, n4 = 0;
    for (int s = 0; s < PLACES; s++) {
      const Place &p = w.place[s];
      if (!done(p)) continue;
      if (isRef(s)) {
        if (p.p[way][o].valid()) c4 += errorOf(p.p[way][o], REF), n4++;
        continue;
      }
      if (!pairOk(p, o)) {
        r.badPairs += way == 0;
        continue;
      }
      const double v = errorOf(p.p[way][o], keyOf(w.down(), s)), a = std::fabs(v), q = relativeCents(w, way, o, s);
      all[n++] = (float)a;
      sq += v * v, sum += a;
      if (!std::isnan(q)) rel += q * q, nr++;
      if (way == RAW) {  // what would be left with only the reference that B had
        c4only += (v - p.refCt[o]) * (v - p.refCt[o]), nc++;
      } else {
        const double limit[4] = {0.5, 1, 2, 5};
        for (int i = 0; i < 4; i++) in[i] += a <= limit[i];
      }
    }
    if (n4) e.c4 = c4 / n4;
    if (n) {
      std::sort(all, all + n);
      e.rms = std::sqrt(sq / n), e.mean = sum / n, e.max = all[n - 1];
      e.p95 = all[std::min(n - 1, (int)std::ceil(0.95 * n) - 1)];
      if (way == COMP)
        for (int i = 0; i < 4; i++) r.within[i] = 100.0 * in[i] / n;
    }
    if (nr) e.relRms = std::sqrt(rel / nr);
    r.pairs = n;
    auto at = [&](int key) {
      const int s = stepOf(w.down(), key);
      return pairOk(w.place[s], o) ? relativeCents(w, way, o, s) : NAN;
    };
    for (int k = 0; k < 7; k++) e.octave[k] = at(36 + 12 * k) - at(24 + 12 * k);
    e.span27 = at(96) - at(36), e.spanAll = at(LAST_KEY) - at(FIRST);
  }
  r.better = improvement(r.way[RAW].rms, r.way[COMP].rms);
  r.betterRel = improvement(r.way[RAW].relRms, r.way[COMP].relRms);
  if (nc) r.betterC4 = improvement(std::sqrt(c4only / nc), r.way[COMP].rms);
  return r;
}

// For the graphs: the same line as the 88-note test. way = RAW: the raw notes with C4 taken off, and C4 itself.
// way = COMP: how far the compensated notes are off, nothing taken off (C4 = 0), because that is the result.
inline int graphLine(char *out, int size, const Sweep &w, int o, int way) {
  double c4 = 0;
  int n = 0;
  for (int s = 0; s < PLACES; s++)
    if (isRef(s) && done(w.place[s]) && w.place[s].p[RAW][o].valid()) c4 += errorOf(w.place[s].p[RAW][o], REF), n++;
  keydrift::GraphLine g{out, size, snprintf(out, size, "%lu,%lu", (unsigned long)w.id, (unsigned long)w.t)};
  g.add(tempOf(w), 2), g.add(w.down(), 0), g.add(o, 0), g.add(way == COMP ? 0 : n ? c4 / n : NAN, 2);
  for (int k = FIRST; k <= LAST_KEY; k++) {
    const int s = stepOf(w.down(), k);
    const Point &p = w.place[s].p[way][o];
    g.add(done(w.place[s]) && p.valid() ? way == COMP ? errorOf(p, k) : relativeCents(w, way, o, s) : NAN, 2);
  }
  return g.close();
}

// ---- CSV: one line per note per oscillator, with both measurements
constexpr int CSV_LINE = 1250;
constexpr const char *RAW_HEAD =
    "session_id,sweep_id,direction,step,oscillator,is_reference,midi,note,target_hz,raw_unix_time,comp_unix_time,raw_utc,comp_utc,"
    "temp_raw_c,temp_filtered_c,temp_rate_c_per_min,rh_pct,nominal_cv,raw_dac_code,raw_hz,raw_error_ct,raw_relative_error_ct,"
    "reference_error_ct,reference_age_ms,static_error_ct,thermal_error_ct,predicted_error_ct,reference_correction_v,"
    "static_correction_v,thermal_correction_v,total_correction_v,compensated_cv,compensated_dac_code,compensated_hz,"
    "compensated_error_ct,compensated_relative_error_ct,raw_jitter_ct,compensated_jitter_ct,raw_spread_ct,compensated_spread_ct,"
    "raw_valid,compensated_valid,retries,saturated,extrapolated,flags,order,temp_comp_raw_c,trend,raw_std_error_ct,"
    "compensated_std_error_ct,raw_ms_in_sweep,compensated_ms_in_sweep,raw_settling_ms,compensated_settling_ms,raw_measurement_ms,"
    "compensated_measurement_ms,raw_vpp,compensated_vpp,calculation,calibration_id,"
    "manual_scale_trim,effective_scale_trim,thermal_scale_coeff,live_offset_ct,static_correction_ct,thermal_correction_ct,scale_correction_ct\n";
inline void cell(Line &l, uint32_t t) {  // ,2026-12-29 01:17:00
  char ts[24];
  const time_t tt = t;
  struct tm g;
  gmtime_r(&tt, &g);
  strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &g);
  l.put(",%s", ts);
}
inline void pointFlags(Line &l, const char *&sep, const Point &p, const char *which) {
  auto name = [&](uint8_t bit, const char *n) {
    if (p.flags & bit) l.put("%s%s%s", sep, which, n), sep = "|";
  };
  using namespace keydrift::flag;
  name(NO_SIGNAL, "no_signal"), name(UNSTABLE, "unstable"), name(CLIPPED, "dac_clipped");
  name(WRONG_NOTE, "wrong_note"), name(RETRIED, "retried"), name(HOLE, "samples_lost"), name(FAR, "far_off");
}
// w = nullptr: a check between two sweeps
inline int rawLine(char *out, int size, uint32_t session, const Setup &set, const std::string &calId, uint32_t t, uint32_t id,
                   const Sweep *w, int step, const Place &pl, int o) {
  const int key = w ? keyOf(w->down(), step) : REF;
  const Point &a = pl.p[RAW][o], &b = pl.p[COMP][o];
  const thermal::Correction c = correctionOf(pl, set, o, key);
  char name[8];
  keydrift::noteName(key, name);
  auto deg = [](int16_t v) { return v == INT16_MIN ? (double)NAN : v / 100.0; };
  const double rate = pl.rateMilli == INT16_MIN ? (double)NAN : pl.rateMilli / 1000.0;
  Line l{out, out + size};
  l.put("%lu,", (unsigned long)session);
  if (id != UINT32_MAX) l.put("%lu", (unsigned long)id);
  l.put(",%s,%d,%d,%d,%d,%s,%.6f", !w ? "check" : w->down() ? "down" : "up", w ? step + 1 : 0, o + 1, !w || isRef(step) ? 1 : 0, key, name,
        keydrift::targetHz(key));
  const uint32_t ta = t + a.atMs / 1000, tb = t + b.atMs / 1000;
  l.put(",%lu,%lu", (unsigned long)ta, (unsigned long)tb);
  cell(l, ta), cell(l, tb);
  l.num(deg(pl.rawC100[RAW]), 2);
  l.num(pl.usedC, 3);
  l.num(rate, 3);
  l.num(pl.rawC100[RAW] == INT16_MIN ? NAN : pl.rhC100 / 100.0, 2);
  l.put(",%.6f,%u", keydrift::voltsOf(key), a.dac);
  l.num(a.hz > 0 ? a.hz : NAN, 5);
  l.num(errorOf(a, key), 3);
  l.num(w ? relativeCents(*w, RAW, o, step) : NAN, 3);
  l.num(c.noReference ? NAN : c.reference, 3);
  if (c.noReference) l.put("%s", ",");
  else l.put(",%lu", (unsigned long)pl.refAgeMs[o]);
  l.num(c.fixed, 4), l.num(c.thermal, 4), l.num(c.predicted(), 4);
  l.num(-c.reference / 1200, 6), l.num(-c.fixed / 1200, 6), l.num(-c.thermal / 1200, 6), l.num(c.volts(), 6);
  l.num(keydrift::voltsOf(key) + c.volts(), 6);
  l.put(",%u", b.dac);
  l.num(b.hz > 0 ? b.hz : NAN, 5);
  l.num(errorOf(b, key), 3);
  l.num(w ? relativeCents(*w, COMP, o, step) : NAN, 3);
  auto both = [&](auto f, int digits) { l.num(a.hz > 0 ? f(a) : NAN, digits), l.num(b.hz > 0 ? f(b) : NAN, digits); };
  both([](const Point &p) { return p.jitC100 / 100.0; }, 2);
  both([](const Point &p) { return p.spreadC100 / 100.0; }, 2);
  const bool saturated = (a.flags | b.flags) & keydrift::flag::CLIPPED;
  l.put(",%d,%d,%d,%d,%d,", a.valid(), b.valid(), a.tries + b.tries, saturated, c.extrapolated);
  const char *sep = "";
  pointFlags(l, sep, a, "raw_"), pointFlags(l, sep, b, "comp_");
  auto flagName = [&](bool on, const char *n) {
    if (on) l.put("%s%s", sep, n), sep = "|";
  };
  flagName(c.noReference, "no_reference"), flagName(c.noTemp, "no_temperature"), flagName(pl.flags & flag::TEMP_HELD, "temperature_held");
  flagName(c.clipped, "correction_clipped"), flagName(c.edge, "temperature_at_edge");
  flagName(w && w->flags & keydrift::flag::RESTART, "after_restart"), flagName(w && w->flags & CUT, "sweep_interrupted");
  l.put(",%s", pl.flags & flag::COMP_FIRST ? "comp_raw" : "raw_comp");
  l.num(deg(pl.rawC100[COMP]), 2);
  l.put(",%s", thermal::trend((float)rate));
  both([](const Point &p) { return p.sureC100 / 100.0; }, 2);
  l.put(",%lu,%lu,%u,%u,%u,%u,%.2f,%.2f,%s,%s", (unsigned long)a.atMs, (unsigned long)b.atMs, a.settleMs, b.settleMs, a.measureMs, b.measureMs,
        a.vpp20 / 20.0, b.vpp20 / 20.0, c.exact ? "exact" : "formula", calId.c_str());
  // v3.61: the layers as corrections in cents. Together: total_correction_v x 1200 (unless it was clipped)
  const thermal::Table &table = set.cal.osc[o];
  l.num(set.trim[o], 3);
  l.num(set.trim[o] - (c.noTemp ? 0 : table.scale * (c.used - table.refTemp)), 3);  // what the octaves get wider by, all in all
  l.num(table.scale, 6);
  l.num(c.noReference ? NAN : -c.reference, 3), l.num(-c.fixed, 4), l.num(-c.thermal, 4), l.num(c.trim + 0.0f, 4);  // (+ 0: no "-0.0000")
  l.put("%s", "\n");
  return (int)(l.at - out);
}

constexpr const char *SUMMARY_HEAD =
    "session_id,sweep_id,oscillator,direction,order,start_unix,start_utc,duration_s,start_delay_s,temp_c,temp_filtered_c,"
    "temp_rate_c_per_min,trend,rh_pct,extrapolated,valid_pairs,invalid_pairs,raw_c4_error_ct,comp_c4_error_ct,raw_rms_ct,comp_rms_ct,"
    "raw_relative_rms_ct,comp_relative_rms_ct,raw_mean_abs_ct,comp_mean_abs_ct,raw_p95_abs_ct,comp_p95_abs_ct,raw_max_abs_ct,"
    "comp_max_abs_ct,raw_c2_c7_span_ct,comp_c2_c7_span_ct,raw_a0_c8_span_ct,comp_a0_c8_span_ct,"
    "raw_c1_c2_ct,raw_c2_c3_ct,raw_c3_c4_ct,raw_c4_c5_ct,raw_c5_c6_ct,raw_c6_c7_ct,raw_c7_c8_ct,"
    "comp_c1_c2_ct,comp_c2_c3_ct,comp_c3_c4_ct,comp_c4_c5_ct,comp_c5_c6_ct,comp_c6_c7_ct,comp_c7_c8_ct,"
    "within_0_5_ct_pct,within_1_ct_pct,within_2_ct_pct,within_5_ct_pct,improvement_pct,improvement_relative_pct,"
    "improvement_over_c4_only_pct,calculation,calibration_id,reference_temp_c,scale_ct_per_oct_per_c,training_min_c,training_max_c,"
    "temp_filter_s,correction_limit_ct,manual_scale_trim,firmware,flags\n";
constexpr int SUMMARY_COLS = 65;
inline int summaryLine(char *out, int size, const Head &h, const Sweep &w, int o) {
  const Setup &set = h.setup;
  const Stats r = stats(w, o);
  double used = 0, rate = 0, rh = 0;
  int n = 0, nr = 0, nh = 0, held = 0, clipped = 0;
  bool beyond = false;
  for (int s = 0; s < PLACES; s++) {
    const Place &p = w.place[s];
    if (!done(p)) continue;
    if (std::isfinite(p.usedC)) used += p.usedC, n++;
    if (p.rateMilli != INT16_MIN) rate += p.rateMilli / 1000.0, nr++;
    if (p.rawC100[RAW] != INT16_MIN) rh += p.rhC100 / 100.0, nh++;
    const thermal::Correction c = correctionOf(p, set, o, keyOf(w.down(), s));
    beyond |= c.extrapolated, clipped += c.clipped, held += (p.flags & flag::TEMP_HELD) != 0;
  }
  const double perMin = nr ? rate / nr : NAN;
  Line l{out, out + size};
  l.put("%lu,%lu,%d,%s,%s,", (unsigned long)h.base.session, (unsigned long)w.id, o + 1, w.down() ? "down" : "up",
        w.place[1].flags & flag::COMP_FIRST ? "comp_raw" : "raw_comp");
  octdrift::timeCols(l, w.t);
  l.num(w.tookMs / 1000.0, 1), l.num(w.lateMs / 1000.0, 1), l.num(tempOf(w), 3), l.num(n ? used / n : NAN, 3), l.num(perMin, 3);
  l.put(",%s", thermal::trend((float)perMin));
  l.num(nh ? rh / nh : NAN, 2);
  l.put(",%d,%d,%d", beyond, r.pairs, r.badPairs);
  const Errors &a = r.way[RAW], &b = r.way[COMP];
  for (double Errors::*m : {&Errors::c4, &Errors::rms, &Errors::relRms, &Errors::mean, &Errors::p95, &Errors::max, &Errors::span27, &Errors::spanAll})
    l.num(a.*m, 3), l.num(b.*m, 3);
  for (const Errors &e : r.way)
    for (double v : e.octave) l.num(v, 3);
  for (double v : r.within) l.num(v, 1);
  l.num(r.better, 2), l.num(r.betterRel, 2), l.num(r.betterC4, 2);
  l.put(",%s,%s", w.place[0].flags & flag::EXACT ? "exact" : "formula", thermal::idOf(set.cal).c_str());
  l.num(set.cal.osc[o].refTemp, 2), l.num(set.cal.osc[o].scale, 6), l.num(set.cal.trainLo, 2), l.num(set.cal.trainHi, 2);
  l.num(set.tauS, 0), l.num(set.opt.limitCt, 0), l.num(set.trim[o], 3);
  l.put(",%.20s,", h.base.fw);
  const char *sep = "";
  auto name = [&](bool on, const char *t) {
    if (on) l.put("%s%s", sep, t), sep = "|";
  };
  name(w.flags & keydrift::flag::RESTART, "after_restart"), name(w.flags & CUT, "sweep_interrupted"), name(held, "temperature_held");
  name(clipped, "correction_clipped"), name(!n, "no_temperature");
  l.put("%s", "\n");
  return (int)(l.at - out);
}
// A line in the summary for something that is not a sweep. `t` = when, id = UINT32_MAX: no sweep
inline int markLine(char *out, int size, uint32_t session, uint32_t t, uint32_t id, const char *what) {
  Line l{out, out + size};
  l.put("%lu,", (unsigned long)session);
  if (id != UINT32_MAX) l.put("%lu", (unsigned long)id);
  l.put("%s", ",,,,");
  octdrift::timeCols(l, t);
  for (int i = 7; i < SUMMARY_COLS; i++) l.put("%s", ",");
  l.put("%s\n", what);
  return (int)(l.at - out);
}

// ---- the measuring
struct Climate {  // now
  float rawC = NAN, filteredC = NAN, rate = NAN, rh = NAN;
  bool screen = false;  // the module's screen is on
};
// Four kinds of sweeps in turn: up/raw first, down/raw first, up/comp first, down/comp first
constexpr bool compFirst(uint32_t nth) { return (nth / 2) % 2; }
class Runner {
 public:
  enum class Ready : uint8_t { No, Sweep, Check };
  void setup(const Setup &s) {  // a new test (or the same one, after a restart)
    set_ = s;
    for (Ref &r : ref_) r = Ref();
    stop();
  }
  const Setup &setup() const { return set_; }
  // nth = 0, 1, 2 ..: decides the order of A and B, and the calculation when they take turns
  void start(uint32_t t, uint32_t id, uint32_t ms, uint32_t settleMs, uint8_t flags, uint32_t nth, uint32_t lateMs) {
    memset(&w_, 0, sizeof w_);
    w_.magic = SWEEP, w_.t = t, w_.id = id, w_.flags = flags, w_.lateMs = lateMs;
    begin(ms, settleMs, compFirst(nth), set_.turns ? nth / 4 % 2 : set_.opt.exact);
    check_ = false;
  }
  void startCheck(uint32_t t, uint32_t id, uint32_t ms, uint32_t settleMs) {
    memset(&c_, 0, sizeof c_);
    c_.magic = CHECK, c_.t = t, c_.id = id;
    begin(ms, settleMs, false, set_.opt.exact);
    check_ = true;
  }
  void stop() { step_ = -1, note_.stop(); }
  // Stopped halfway: what was measured, marked. False = there is nothing worth saving
  bool cut(uint32_t ms) {
    const bool some = running() && !check_ && step_ > 1;
    if (some) w_.flags |= CUT, w_.tookMs = ms - began_;
    stop();
    return some;
  }
  bool running() const { return step_ >= 0; }
  bool sweeping() const { return running() && !check_; }
  int step() const { return step_; }
  int key() const { return check_ ? REF : keyOf(w_.down(), step_); }
  bool down() const { return !check_ && w_.down(); }
  int way() const {  // which of the two now. C4 always raw first: the next notes need it
    const bool swap = compFirst_ && !check_ && !isRef(step_);
    return half_ ^ (swap ? 1 : 0);
  }
  const Sweep &sweep() const { return w_; }
  const Check &check() const { return c_; }
  float referenceCt(int o) const { return ref_[o].ct; }

  bool wantsNote() const { return running() && fresh_; }
  // First this: it says which voltage each jack must get. hint = the frequency that is heard now at C4 (0 = unknown)
  void prepare(const Climate &now, uint32_t ms, const float hint[OSCS], float volts[OSCS]) {
    Place &p = place();
    const int k = key(), w = way();
    if (!half_) {
      p.flags = compFirst_ && !check_ && !isRef(step_) ? flag::COMP_FIRST : 0;
      if (exact_) p.flags |= flag::EXACT;
      p.rhC100 = std::isfinite(now.rh) ? (uint16_t)std::lround(now.rh * 100) : 0;
      p.rateMilli = std::isfinite(now.rate) ? (int16_t)std::lround(std::max(-32.0f, std::min(32.0f, now.rate)) * 1000) : INT16_MIN;
      p.usedC = NAN;
    }
    p.rawC100[w] = std::isfinite(now.rawC) ? (int16_t)std::lround(now.rawC * 100) : INT16_MIN;
    if (w == COMP) {
      p.usedC = now.filteredC;
      if (std::isfinite(now.filteredC) && !std::isfinite(now.rawC)) p.flags |= flag::TEMP_HELD;
    }
    for (int o = 0; o < OSCS; o++) {
      const float ref = ref_[o].ct;
      if (w == COMP) p.refCt[o] = ref, p.refAgeMs[o] = std::isnan(ref) ? 0 : ms - ref_[o].ms;
      thermal::Options opt = set_.opt;
      opt.exact = exact_;
      const thermal::Correction c = thermal::correct(set_.cal, opt, o, k, now.filteredC, ref, set_.trim[o]);
      const double target = keydrift::targetHz(k);
      volts_[o] = keydrift::voltsOf(k) + (w == COMP ? c.volts() : 0);
      // Where to look for the note. A cold oscillator can be more than 100 ct away when it is not corrected.
      // (Only where the meter LOOKS: what it finds does not depend on it.)
      expect_[o] = w == COMP && !c.noReference ? target : target * std::pow(2.0, c.predicted() / 1200);
      if (c.noReference && hint[o] > 0 && std::fabs(std::log2(hint[o] / 261.625565)) < 0.8) expect_[o] *= hint[o] / 261.625565;
      volts[o] = volts_[o];
    }
  }
  void began(const uint32_t fastSeq[OSCS], const uint16_t dac[OSCS], const bool clipped[OSCS], uint32_t ms) {
    fresh_ = false;
    float jump = 0;
    for (int o = 0; o < OSCS; o++) jump = std::max(jump, std::fabs(volts_[o] - before_[o])), before_[o] = volts_[o];
    note_.began(key(), expect_, keydrift::waitFor(settle_, 0, jump), fastSeq, dac, clipped, ms, began_);
  }
  bool wantsMeter(int i, uint32_t ms, double &hz) { return note_.wantsMeter(i, ms, hz); }
  bool listening(int i) const { return note_.listening(i); }
  void add(int i, const tonemeter::Point &p, uint32_t ms) { note_.add(i, p, ms); }
  void rough(int i, uint32_t seq, bool ok, float hz, float vpp) { note_.rough(i, seq, ok, hz, vpp); }
  Ready tick(uint32_t ms) {
    if (!running() || fresh_ || !note_.tick(ms)) return Ready::No;
    Place &p = place();
    const int w = way();
    const bool c4 = check_ || isRef(step_);
    for (int o = 0; o < OSCS; o++) {
      p.p[w][o] = note_.point(o);
      // The very first C4 of a test has nothing before it, so it may be used at once
      if (c4 && w == RAW && std::isnan(ref_[o].ct)) adopt(o, p);
    }
    fresh_ = true;
    if (!half_) {
      half_ = 1;
      return Ready::No;
    }
    half_ = 0;
    p.flags |= flag::DONE;
    for (int o = 0; c4 && o < OSCS; o++) adopt(o, p);
    if (check_) {
      stop();
      return Ready::Check;
    }
    if (++step_ < PLACES) return Ready::No;
    stop();
    w_.tookMs = ms - began_;
    return Ready::Sweep;
  }

 private:
  struct Ref {
    float ct = NAN;
    uint32_t ms = 0;
  };
  void begin(uint32_t ms, uint32_t settleMs, bool first, bool exact) {
    began_ = ms, settle_ = settleMs, compFirst_ = first, exact_ = exact;
    step_ = 0, half_ = 0, fresh_ = true;
    before_[0] = before_[1] = 0;
    note_.restart();
  }
  Place &place() { return check_ ? c_.place : w_.place[step_]; }
  void adopt(int o, const Place &p) {  // a bad C4 is not used: then the older one stays, and its age shows it
    if (p.p[RAW][o].valid()) ref_[o] = {(float)errorOf(p.p[RAW][o], REF), began_ + p.p[RAW][o].atMs};
  }
  Setup set_{};
  Sweep w_{};
  Check c_{};
  Ref ref_[OSCS];
  int step_ = -1, half_ = 0;
  bool check_ = false, fresh_ = false, compFirst_ = false, exact_ = false;
  float volts_[OSCS] = {}, before_[OSCS] = {};
  double expect_[OSCS] = {};
  uint32_t began_ = 0, settle_ = 500;
  keydrift::NoteMeter note_;
};
// ---- for the screen and the web page: the last sweep, and how it is going
struct Live {
  uint32_t pairs[OSCS] = {0, 0}, badPairs[OSCS] = {0, 0};
  bool haveSweep = false, haveCheck = false;
  float rawRms[OSCS], compRms[OSCS], p95[OSCS], max[OSCS], better[OSCS], betterC4[OSCS], raw27[OSCS], comp27[OSCS];
  float c4Raw[OSCS], c4Comp[OSCS];  // the last C4 (check or reference)
  uint32_t c4At = 0;                // unix time of that
  float filteredC = NAN, rate = NAN, refTemp = NAN;
  bool beyond = false, comp = false, checking = false;
  char id[40] = "";
};
}  // namespace abtest
