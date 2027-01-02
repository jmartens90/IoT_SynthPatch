// How long does it stay in tune when nobody measures any more? (v3.64)
//
// The three-point test (adaptive.h) measures all the time. This calculates from its file what other plans would have
// done with the same notes:
//   feedback stops   C2, C4 and C6 are measured until minute 0, 5, 10 .. 60, and never again. After that only the
//                    temperature counts. "+ warm-up" also uses what a thermal profile learned about warming up
//   scale every ..   C4 goes on every sweep, the scale (C2, C6) only every so many minutes
//   C4 every ..      the scale goes on every sweep, C4 only every so many minutes
//
// A plan only knows what was measured before the note. After its last measurement it adds what CHANGED since then
// (temperature, warm-up), so nothing counts twice. All later measurements are only for the score.
// Only maths: tools/test_adaptsim.cpp. src/models.cpp reads the files.
#pragma once
#include "adaptive.h"
#include "thermalmodels.h"

namespace adaptsim {
using adaptive::OSCS;
using adaptive::Place;
using adaptive::Sweep;
using adaptive::Tally;
struct Plan {
  const char *name, *column;
  int16_t stopMin;      // -1 = never
  int16_t c4Min, scaleMin;  // 0 = every sweep
  bool warm, bracket;
};
constexpr int PLANS = 28, FIRST_STOP = 2, STOPS = 7;
constexpr Plan PLAN[PLANS] = {
    {"Current", "current", -1, 0, 0, false, false},        // these two were also measured: they check the calculation
    {"Adaptive", "adaptive", -1, 0, 0, false, false},
    {"Stops after the first C2 C4 C6", "p0", 0, 0, 0, false, false},
    {"Stops after 5 min", "p5", 5, 0, 0, false, false},
    {"Stops after 10 min", "p10", 10, 0, 0, false, false},
    {"Stops after 15 min", "p15", 15, 0, 0, false, false},
    {"Stops after 30 min", "p30", 30, 0, 0, false, false},
    {"Stops after 45 min", "p45", 45, 0, 0, false, false},
    {"Stops after 60 min", "p60", 60, 0, 0, false, false},
    {"Stops after the first C2 C4 C6, + warm-up", "p0_warmup", 0, 0, 0, true, false},
    {"Stops after 5 min, + warm-up", "p5_warmup", 5, 0, 0, true, false},
    {"Stops after 10 min, + warm-up", "p10_warmup", 10, 0, 0, true, false},
    {"Stops after 15 min, + warm-up", "p15_warmup", 15, 0, 0, true, false},
    {"Stops after 30 min, + warm-up", "p30_warmup", 30, 0, 0, true, false},
    {"Stops after 45 min, + warm-up", "p45_warmup", 45, 0, 0, true, false},
    {"Stops after 60 min, + warm-up", "p60_warmup", 60, 0, 0, true, false},
    {"Everything, every sweep", "continuous", -1, 0, 0, false, false},
    {"The same, bracketed scale", "continuous_bracketed", -1, 0, 0, false, true},
    {"Scale every 2 min", "scale_2min", -1, 0, 2, false, false},
    {"Scale every 5 min", "scale_5min", -1, 0, 5, false, false},
    {"Scale every 10 min", "scale_10min", -1, 0, 10, false, false},
    {"Scale every 15 min", "scale_15min", -1, 0, 15, false, false},
    {"Scale every 30 min", "scale_30min", -1, 0, 30, false, false},
    {"C4 every 2 min", "c4_2min", -1, 2, 0, false, false},
    {"C4 every 5 min", "c4_5min", -1, 5, 0, false, false},
    {"C4 every 10 min", "c4_10min", -1, 10, 0, false, false},
    {"C4 every 15 min", "c4_15min", -1, 15, 0, false, false},
    {"C4 every 30 min", "c4_30min", -1, 30, 0, false, false},
};
struct Results {  // about 135 KB
  Tally cell[OSCS][adaptive::PERIODS][PLANS];
  double diff[OSCS][2];  // (calculated - measured) squared, of Current and Adaptive
  uint32_t diffs[OSCS];
  void clear() { memset((void *)this, 0, sizeof *this); }
};
struct Errors {
  double e[PLANS];
  float effC;
};

class Simulator {  // one oscillator, from the first sweep to the last
 public:
  // own = false: there is no profile that fits. Then the pitch doesn't follow the temperature, and the octaves only with
  // the table. warm = the profile may be used for the warm-up: it learned that from other tests
  void begin(const adaptive::Head *h, int o, const models::Profile &p, bool own, bool warm) {
    h_ = h, o_ = o, p_ = p, own_ = own, warm_ = own && warm && models::knowsWarmUp(p);
    eff_.begin(p.heatS, p.coolS);
    for (int i = 0; i < PLANS; i++) c4_[i] = scale_[i] = Anchor();
  }
  bool warm() const { return warm_; }
  // fn(place, errors) for every note; results get those that count
  template <typename F>
  void sweep(const Sweep &w, Results *to, F fn) {
    for (int i = 0; i < w.n; i++) {
      const Place &p = w.place[i];
      if (!adaptive::done(p)) continue;
      const bool noRaw = p.flags & adaptive::flag::NO_RAW;
      const int way = noRaw ? adaptive::CURRENT : adaptive::RAW;  // (at the end raw is not measured: count from CURRENT)
      const double on = (w.sinceOnMs + p.p[way][o_].atMs) / 1000.0, at = on - adaptive::originS(*h_);
      if (p.rawC100 != INT16_MIN) eff_.add(on, p.rawC100 / 100.0f);
      const State now = state(p, on);
      Errors x;
      x.effC = eff_.now();
      std::fill(x.e, x.e + PLANS, NAN);
      const double got = adaptive::errorOf(p, way, o_);
      if (std::isfinite(got)) {
        const thermal::Correction c = adaptive::currentOf(h_->base.setup, p, o_);
        const double was = noRaw ? c.volts() : 0;
        if (std::isfinite(p.refCt[o_])) {
          x.e[0] = left(p, got, was, p.refCt[o_], 0);
          x.e[1] = left(p, got, was, p.refCt[o_], std::isfinite(p.scale[o_].ct) ? p.scale[o_].ct : 0);
        }
        for (int k = FIRST_STOP; k < PLANS; k++) {
          const Anchor &a = c4_[k], &s = scale_[k];
          if (std::isnan(a.ct) || (PLAN[k].warm && !warm_)) continue;
          const float pitch = a.ct + now.pitch - a.was.pitch + (PLAN[k].warm ? now.warmPitch - a.was.warmPitch : 0);
          const float sc = std::isnan(s.ct) ? 0 : s.ct + now.scale - s.was.scale + (PLAN[k].warm ? now.warmScale - s.was.warmScale : 0);
          x.e[k] = left(p, got, was, pitch, sc);
        }
      }
      if (to && adaptive::Table::counts(p) && adaptive::Table::matched(p, o_)) {
        const adaptive::Period per = w.last ? adaptive::KEYS88 : adaptive::periodOf(at);
        for (int k = 0; k < PLANS; k++) {
          to->cell[o_][per][k].add(x.e[k]);
          if (!w.last) to->cell[o_][adaptive::ALL][k].add(x.e[k]);
        }
        for (int k = 0; k < 2; k++) {
          const double d = x.e[k] - adaptive::errorOf(p, k ? adaptive::ADAPTIVE : adaptive::CURRENT, o_);
          to->diff[o_][k] += d * d;
        }
        to->diffs[o_]++;
      }
      fn(p, x);
      // Only now: what was measured here may be used from the next note on
      if (p.key == adaptive::REF && adaptive::usable(p.p[adaptive::RAW][o_]))
        for (int k = FIRST_STOP; k < PLANS; k++) take(c4_[k], (float)adaptive::errorOf(p, adaptive::RAW, o_), at, PLAN[k].c4Min, k, now);
      if (!w.last && (i == 2 || i == 3))
        for (int k = FIRST_STOP; k < PLANS; k++)
          if (PLAN[k].bracket == (i == 3)) take(scale_[k], i == 3 ? w.bracket[o_].ct : w.plain[o_].ct, at, PLAN[k].scaleMin, k, now);
    }
  }

 private:
  struct State {  // what the profile says about this moment
    float pitch = 0, scale = 0, warmPitch = 0, warmScale = 0;
  };
  struct Anchor {
    float ct = NAN;
    double at = 0;
    State was;
  };
  State state(const Place &p, double on) const {
    State s;
    const float eff = eff_.now();
    if (own_ && std::isfinite(eff)) {
      const thermal::Table &t = h_->base.setup.cal.osc[o_];
      s.pitch = p_.pitchCt * (eff - p_.refTempC);
      // the table's part is in CURRENT already
      s.scale = p_.scaleCt * (eff - p_.refTempC) - (std::isfinite(p.usedC) ? t.scale * (p.usedC - t.refTemp) : 0);
    }
    if (warm_) s.warmPitch = p_.warmPitchCt * models::fade(on, p_.warmPitchS), s.warmScale = p_.warmScaleCt * models::fade(on, p_.warmScaleS);
    return s;
  }
  static void take(Anchor &a, float ct, double at, int everyMin, int k, const State &now) {
    if (!std::isfinite(ct)) return;
    // (one is always needed. After that: not when it has stopped, and not too soon)
    if (std::isfinite(a.ct) && ((PLAN[k].stopMin >= 0 && at > PLAN[k].stopMin * 60) || at - a.at < everyMin * 60 - 1)) return;
    a.ct = ct, a.at = at, a.was = now;
  }
  double left(const Place &p, double got, double was, float refCt, float scaleCt) const {
    Place q = p;
    q.refCt[o_] = refCt, q.scale[o_].ct = scaleCt;
    bool clipped = false;
    return models::leftWith(h_->base.setup, o_, p.key, p.usedC, got, was,
                            adaptive::currentOf(h_->base.setup, q, o_).volts() + adaptive::extraCt(q, o_) / 1200, clipped);
  }
  const adaptive::Head *h_ = nullptr;
  models::Profile p_{};
  models::Effective eff_;
  int o_ = 0;
  bool own_ = false, warm_ = false;
  Anchor c4_[PLANS], scale_[PLANS];
};
// For the learner of thermalmodels.h, and its comparison: this test looks like an A/B test to them
inline models::Row rowOf(const Sweep &w, int i, int o) {
  const Place &p = w.place[i];
  models::Row r;
  r.onS = (w.sinceOnMs + p.p[adaptive::RAW][o].atMs) / 1000.0, r.t = r.onS, r.o = o, r.key = p.key;
  r.raw = adaptive::errorOf(p, adaptive::RAW, o), r.comp = adaptive::errorOf(p, adaptive::CURRENT, o);
  r.refCt = p.refCt[o], r.refAgeS = std::isfinite(r.refCt) ? r.onS - p.refOnMs[o] / 1000.0 : 0;
  r.usedC = p.usedC, r.rate = p.rateMilli == INT16_MIN ? NAN : p.rateMilli / 1000.0f;
  r.exact = p.flags & adaptive::flag::EXACT, r.counts = p.key != adaptive::REF;
  return r;
}

// ---- CSV: one line per note per oscillator. Everything that ends in _sim_ct is calculated, not measured
constexpr int CSV_LINE = 600;
inline std::string csvHead() {
  std::string s = "session_id,oscillator,sweep_id,step,midi,note,is_independent_evaluation,final_88,uptime_s,temp_raw_c,temp_effective_c,"
                  "raw_measured_ct,current_measured_ct,adaptive_measured_ct,profile_id,warmup_available";
  for (const Plan &p : PLAN) s += std::string(",") + p.column + "_sim_ct";
  return s + ",played_model_id\n";
}
// profile = of the learned thermal profile (v3.64), played = the model of the prediction that the test played (v3.71): another thing
inline int csvLine(char *out, int size, uint32_t session, const Sweep &w, int i, int o, const Errors &x, const std::string &profile, bool warm, const char *played = "") {
  const Place &p = w.place[i];
  char name[8];
  keydrift::noteName(p.key, name);
  octdrift::Line l{out, out + size};
  l.put("%lu,%d,%lu,%d,%d,%s,%d,%d", (unsigned long)session, o + 1, (unsigned long)w.id, w.first + i + 1, p.key, name, !adaptive::isReference(p.key), w.last);
  l.num((w.sinceOnMs + p.p[adaptive::CURRENT][o].atMs) / 1000.0, 2), l.num(p.rawC100 == INT16_MIN ? NAN : p.rawC100 / 100.0, 2), l.num(x.effC, 3);
  for (int k = 0; k < adaptive::WAYS; k++) l.num(adaptive::errorOf(p, k, o), 3);
  l.put(",%s,%d", profile.c_str(), warm);
  for (double e : x.e) l.num(e, 2);
  l.put(",%s\n", played);
  return (int)(l.at - out);
}
}  // namespace adaptsim
