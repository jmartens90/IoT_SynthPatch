// Which correction keeps an oscillator in tune while you play, when nobody can measure it? (v3.63)
//
// The drift tests measure every note raw and compensated. This file calculates afterwards what OTHER corrections
// would have done with the same notes. Nothing here touches a jack: it is an experiment on paper.
//
//   A raw          nothing corrected                                                               (measured)
//   B static       only the 88 numbers of the table, and the scale trim
//   C current      thermal.h as it is now, with a C4 every few minutes              (measured, and also calculated:
//                  the difference between those two tells how far the calculated ones can be trusted)
//   D adaptive     C, but with the temperature the oscillator itself has: it follows the sensor slowly
//   E + warm-up    D, and what the oscillator still does because it was just switched on
//   F playback     one C4 at the start, and then never a measurement again. This is what playing is like
//   G periodic     F, with a new C4 every 5, 15, 30 or 60 minutes
//
// Fair play: a model may only use what was known BEFORE the note. What is measured later is only used to count
// how wrong the model was.
//
// Every oscillator has its own numbers, a Profile. The Learner finds them in some tests, and another test must show
// that they are right. Only maths, tested with tools/test_thermalmodels.cpp. src/models.cpp reads the files.
#pragma once
#include <cstring>
#include <string>
#include <vector>

#include "abtest.h"
#include "startup.h"

namespace models {
constexpr int OSCS = 2, REF = 60;

// ---- the numbers of one oscillator
struct Profile {  // written to a file like this
  uint32_t magic, version;
  float refTempC = 23.5f;              // of the table that belongs to it
  float pitchCt = 0;                   // the whole oscillator, ct per degree
  float scaleCt = 0;                   // the octaves, ct per octave per degree
  float heatS = 0, coolS = 0;          // how slowly it follows the sensor. 0 = at once
  float warmPitchCt = 0, warmPitchS = 600;  // off by this at power on, and that fades away
  float warmScaleCt = 0, warmScaleS = 600;  // the same for ct per octave
  float minC = NAN, maxC = NAN;        // learned between these temperatures
  float rms = NAN, p95 = NAN, max = NAN, within5 = NAN;  // model F on a test that it did NOT learn from
  uint32_t sessions = 0, coldStarts = 0;
  uint32_t learnedAt = 0, checkedOn = 0;    // unix time, and the number of that test
  // What it belongs to. Anything else than this: the numbers don't count any more
  uint32_t calSum = 0;                 // the table
  float trim = 0;
  uint8_t output = 0, swapped = 0;     // which jack
  uint8_t valid = 0;                   // checked with another test, and it was no worse there than the simplest one
  uint8_t coldCheck = 0;               // v3.64 the test for the check began cold too
  uint32_t train[8] = {};              // v3.64 the tests it learned from. 0 = not known (made with 3.63)
  uint32_t sum = 0;
};
constexpr uint32_t MAGIC = 0x31465250, VERSION = 2;  // "PRF1"
static_assert(sizeof(Profile) == 132, "file layout");
inline uint32_t sumOf(const Profile &p) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(Profile, sum); i++) h = (h ^ ((const uint8_t *)&p)[i]) * 16777619u;
  return h;
}
inline void seal(Profile &p) { p.magic = MAGIC, p.version = VERSION, p.sum = sumOf(p); }
// A file of 3.63 has no `train` yet: 100 bytes, with the checksum right after `coldCheck`
constexpr size_t OLD_SIZE = 100;
inline bool upgrade(Profile &p) {  // p = those 100 bytes. False = it is no such file
  uint32_t sum, h = 2166136261u;
  memcpy(&sum, (const uint8_t *)&p + OLD_SIZE - 4, 4);
  for (size_t i = 0; i < OLD_SIZE - 4; i++) h = (h ^ ((const uint8_t *)&p)[i]) * 16777619u;
  if (p.magic != MAGIC || p.version != 1 || h != sum) return false;
  memset(p.train, 0, sizeof p.train), p.coldCheck = 0;
  seal(p);
  return true;
}
inline const char *check(const Profile &p) {  // "" = fine
  if (p.magic != MAGIC || p.sum != sumOf(p)) return "the profile is damaged";
  if (p.version != VERSION) return "the profile is of another version";
  auto in = [](float v, float lo, float hi) { return v >= lo && v <= hi; };  // (NAN is never in)
  if (!in(p.refTempC, -20, 60) || !in(p.pitchCt, -200, 200) || !in(p.scaleCt, -50, 50)) return "a coefficient is not possible";
  if (!in(p.heatS, 0, 7200) || !in(p.coolS, 0, 7200) || !in(p.warmPitchS, 1, 14400) || !in(p.warmScaleS, 1, 14400)) return "a time is not possible";
  if (!in(p.warmPitchCt, -600, 600) || !in(p.warmScaleCt, -100, 100)) return "a warm-up number is not possible";
  return "";
}
inline bool knowsWarmUp(const Profile &p) { return p.warmPitchCt != 0 || p.warmScaleCt != 0; }
// One cold start says too little about the next one: the warm-up must come from two of them at least
inline bool enoughColdStarts(const Profile &p) { return !knowsWarmUp(p) || p.coldStarts + p.coldCheck >= 2; }
// Did it learn from this test, or after it? Then a good score on that test says nothing
inline bool sawTest(const Profile &p, uint32_t session) {
  bool known = false;
  for (uint32_t t : p.train) {
    if (t && t == session) return true;
    known |= t != 0;
  }
  return !known && p.learnedAt >= session;
}
// The table, the trim, the coefficient or the jack changed: "" = it still fits
inline const char *fits(const Profile &p, const abtest::Setup &s, int o, bool swapped) {
  if (p.calSum != s.cal.sum) return "made for another table";
  if (std::fabs(p.trim - s.trim[o]) > 0.005f) return "made with another scale trim";
  if (p.output != o || p.swapped != swapped) return "made for another jack";
  return "";
}
inline Profile blank(const abtest::Setup &s, int o, bool swapped) {  // nothing learned yet: as the table says
  Profile p{};
  p.refTempC = s.cal.osc[o].refTemp, p.scaleCt = s.cal.osc[o].scale;
  p.calSum = s.cal.sum, p.trim = s.trim[o], p.output = o, p.swapped = swapped;
  seal(p);
  return p;
}
inline std::string idOf(const Profile &p) {
  char b[24];
  snprintf(b, sizeof b, "vco%d-%08lx", p.output + 1, (unsigned long)p.sum);
  return b;
}
// As text, to save it on a PC or to take it to another module: one "name=value" per line
struct Field {
  const char *name;
  float Profile::*f;
};
inline const Field *fields(int &n) {
  static const Field F[] = {{"reference_temp_c", &Profile::refTempC}, {"pitch_ct_per_c", &Profile::pitchCt}, {"scale_ct_per_oct_per_c", &Profile::scaleCt},
                            {"heating_tau_s", &Profile::heatS}, {"cooling_tau_s", &Profile::coolS}, {"warmup_pitch_ct", &Profile::warmPitchCt},
                            {"warmup_pitch_tau_s", &Profile::warmPitchS}, {"warmup_scale_ct_per_oct", &Profile::warmScaleCt},
                            {"warmup_scale_tau_s", &Profile::warmScaleS}, {"learned_min_c", &Profile::minC}, {"learned_max_c", &Profile::maxC},
                            {"validation_rms_ct", &Profile::rms}, {"validation_p95_ct", &Profile::p95}, {"validation_max_ct", &Profile::max},
                            {"validation_within_5ct_pct", &Profile::within5}, {"manual_scale_trim", &Profile::trim}};
  n = sizeof F / sizeof *F;
  return F;
}
inline std::string toText(const Profile &p) {
  char b[96];
  std::string s = "# The Voltage Shack, thermal profile\n";
  auto num = [&](const char *name, unsigned long v) { snprintf(b, sizeof b, "%s=%lu\n", name, v), s += b; };
  num("version", p.version), num("oscillator", p.output + 1), num("swapped", p.swapped);
  num("table", p.calSum), num("learning_sessions", p.sessions), num("cold_starts", p.coldStarts);
  num("learned_at", p.learnedAt), num("checked_on", p.checkedOn), num("valid", p.valid);
  num("cold_check", p.coldCheck);
  for (uint32_t t : p.train)
    if (t) num("learned_from", t);
  int n;
  const Field *f = fields(n);
  for (int i = 0; i < n; i++) snprintf(b, sizeof b, "%s=%.9g\n", f[i].name, p.*f[i].f), s += b;
  return s;
}
inline std::string fromText(const char *text, Profile &out) {  // "" = out is filled in
  Profile p{};
  int n, known = 0, trains = 0;
  const Field *f = fields(n);
  while (*text) {
    const char *end = text + strcspn(text, "\r\n");
    const std::string line(text, end);
    text = end + strspn(end, "\r\n");
    const size_t eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
    const std::string name = line.substr(0, eq), value = line.substr(eq + 1);
    const unsigned long u = strtoul(value.c_str(), nullptr, 10);
    if (name == "version" && u != VERSION && u != 1) return "The profile is of another version";
    if (name == "oscillator") p.output = u == 2;
    if (name == "swapped") p.swapped = u != 0;
    if (name == "table") p.calSum = u, known++;
    if (name == "learning_sessions") p.sessions = u;
    if (name == "cold_starts") p.coldStarts = u;
    if (name == "learned_at") p.learnedAt = u;
    if (name == "checked_on") p.checkedOn = u;
    if (name == "cold_check") p.coldCheck = u == 1;
    if (name == "learned_from" && trains < 8) p.train[trains++] = u;
    if (name == "valid") p.valid = u == 1;
    for (int i = 0; i < n; i++)
      if (name == f[i].name) p.*f[i].f = strtof(value.c_str(), nullptr), known++;
  }
  if (known < n + 1) return "Some numbers are missing in this file";
  seal(p);
  if (const char *why = check(p); *why) return std::string("Not used: ") + why;
  out = p;
  return "";
}

// ---- one measured note, whatever test it comes from. t = seconds, always going up
struct Row {
  double t = 0, onS = NAN;       // onS = since power on, NAN = not known
  int o = 0, key = REF;
  double raw = NAN, comp = NAN;  // measured errors in cents, NAN = no good measurement
  float refCt = NAN, refAgeS = 0;  // the C4 that the compensated one used
  float usedC = NAN, rate = NAN;   // the temperature it used, and degrees per minute
  bool exact = false, counts = false;  // counts = a note for the statistics (not a C4 reference)
  bool pair() const { return std::isfinite(raw) && std::isfinite(comp) && std::isfinite(refCt); }
};
// A place of the A/B test or the warm-up test. baseS = the time its milliseconds count from, onS = the same since power on
inline Row rowOf(const abtest::Place &p, int key, int o, double baseS, double onS, bool counts) {
  const abtest::Point &a = p.p[abtest::RAW][o], &b = p.p[abtest::COMP][o];
  Row r;
  r.t = baseS + a.atMs / 1000.0, r.onS = onS + a.atMs / 1000.0, r.o = o, r.key = key;
  if (a.valid()) r.raw = abtest::errorOf(a, key);
  if (b.valid()) r.comp = abtest::errorOf(b, key);
  r.refCt = p.refCt[o], r.refAgeS = p.refAgeMs[o] / 1000.0f;
  r.usedC = p.usedC, r.rate = p.rateMilli == INT16_MIN ? NAN : p.rateMilli / 1000.0f;
  r.exact = p.flags & abtest::flag::EXACT, r.counts = counts;
  return r;
}
inline double fade(double onS, float tau) { return std::isfinite(onS) ? std::exp(-(float)onS / tau) : 0; }

// The temperature inside the oscillator. A delay can be tried too: then it hears of the sensor that much later
class Effective {
 public:
  void begin(float heatS, float coolS, float delayS = 0) { heat_ = heatS, cool_ = coolS, delay_ = delayS, have_ = false, n_ = 0; }
  void add(double t, float c) {
    if (!std::isfinite(c)) return;
    if (delay_ > 0) {
      past_[n_++ % ROOM] = {t, c};
      float old = NAN;
      for (int i = std::max(0, n_ - ROOM); i < n_ && past_[i % ROOM].t <= t - delay_; i++) old = past_[i % ROOM].c;
      if (std::isnan(old)) old = past_[n_ > ROOM ? n_ % ROOM : 0].c;  // not that long ago yet: the oldest one
      c = old;
    }
    if (!have_) c_ = c;
    else {
      const float tau = c > c_ ? heat_ : cool_, dt = (float)(t - t_);
      c_ += (tau > 0 ? 1 - std::exp(-std::max(0.0f, dt) / tau) : 1) * (c - c_);
    }
    t_ = t, have_ = true;
  }
  float now() const { return have_ ? c_ : NAN; }

 private:
  static constexpr int ROOM = 256;
  struct Past {
    double t;
    float c;
  } past_[ROOM];
  float heat_ = 0, cool_ = 0, delay_ = 0, c_ = NAN;
  double t_ = 0;
  int n_ = 0;
  bool have_ = false;
};

// ---- what every model would have done
enum Model { RAW, STATIC, CURRENT, SIMULATED, ADAPTIVE, WARM, PLAYBACK, EVERY5, EVERY15, EVERY30, EVERY60, MODELS };
constexpr const char *MODEL_NAME[MODELS] = {"Raw", "Static", "Current, measured", "Current, calculated", "Adaptive", "Adaptive + warm-up", "Playback",
                                            "C4 every 5 min", "C4 every 15 min", "C4 every 30 min", "C4 every 60 min"};
constexpr int EVERY_MIN[5] = {0, 5, 15, 30, 60};  // PLAYBACK, EVERY5 ..

// How wrong the oscillator is at a key (also between two keys, and just past the last one), without its shift
inline double shape(const thermal::Table &t, float key, float c, float trim) {
  const float at = std::min(thermal::KEYS - 1.0f, std::max(0.0f, key - thermal::FIRST)), oct = (key - REF) / 12;
  const int i = std::min((int)at, thermal::KEYS - 2);
  return t.error[i] + (t.error[i + 1] - t.error[i]) * (at - i) + ((std::isfinite(c) ? t.scale * (c - t.refTemp) : 0) - trim) * oct;
}

constexpr double DAC_STEP = 10.0 / 65536;  // volts
// A note was measured with a correction of `was` volts, and was wrong by `ct`. How wrong would it be with `volts`? The
// new voltage is a bit further on, and there the oscillator is a bit more or less wrong: that is its real sensitivity,
// near but not exactly 1200 ct per volt. With the steps and the limits of the DAC.
inline double leftWith(const abtest::Setup &s, int o, int key, float c, double ct, double was, double volts, bool &clipped) {
  const double v = keydrift::voltsOf(key);
  auto real = [](double x) { return std::min(5.0, std::max(-5.0, std::round(x / DAC_STEP) * DAC_STEP)); };
  if (std::fabs(v + volts) > 5) clipped = true;
  const double a = real(v + was) - v, b = real(v + volts) - v;
  const thermal::Table &t = s.cal.osc[o];
  return ct + (b - a) * 1200 + shape(t, key + (float)b * 12, c, s.trim[o]) - shape(t, key + (float)a * 12, c, s.trim[o]);
}

struct Out {
  double err[MODELS];      // cents that are left. NAN = this model has nothing to go on yet
  float effC = NAN, pitchCt = NAN, scaleCt = NAN;  // of the playback model: moved since its C4, and ct per octave
  float warmPitchCt = 0, warmScaleCt = 0, refAgeS = NAN;
  bool clipped = false, extrapolated = false;
};
class Evaluator {  // one oscillator, one test, from the first note to the last
 public:
  // only = true: just the playback model (while learning)
  void begin(const abtest::Setup *s, int o, const Profile &p, float delayS = 0, bool only = false) {
    s_ = s, o_ = o, p_ = p, only_ = only;
    eff_.begin(p.heatS, p.coolS, delayS);
    for (Anchor &a : anchor_) a = Anchor();
  }
  void temp(double t, float c) { eff_.add(t, c); }
  Out row(const Row &r) {
    Out x;
    std::fill(x.err, x.err + MODELS, NAN);
    const thermal::Table &table = s_->cal.osc[o_];
    const float trim = s_->trim[o_], eff = eff_.now();
    const thermal::Slope now{table.scale, table.refTemp, trim}, mine{p_.scaleCt, p_.refTempC, trim};
    const float wp = p_.warmPitchCt * fade(r.onS, p_.warmPitchS), ws = p_.warmScaleCt * fade(r.onS, p_.warmScaleS);
    // What it does wrong in ct per octave is corrected the other way, just like a trim
    const thermal::Slope warm{p_.scaleCt, p_.refTempC, trim - ws};
    x.effC = eff, x.warmPitchCt = wp, x.warmScaleCt = ws;
    x.scaleCt = std::isnan(eff) ? NAN : p_.scaleCt * (eff - p_.refTempC) + ws - trim;
    x.extrapolated = r.usedC < s_->cal.trainLo || r.usedC > s_->cal.trainHi;
    if (std::isfinite(r.raw)) {
      if (!only_) {
        x.err[RAW] = r.raw;
        x.err[STATIC] = left(r, NAN, 0, now, x);
        x.err[CURRENT] = r.comp;
        if (std::isfinite(r.refCt)) {
          x.err[SIMULATED] = left(r, r.usedC, r.refCt, now, x);
          x.err[ADAPTIVE] = left(r, eff, r.refCt, mine, x);
          // The C4 has the warming up in it already. Only what happened since then comes on top
          x.err[WARM] = left(r, eff, r.refCt + wp - p_.warmPitchCt * fade(r.onS - r.refAgeS, p_.warmPitchS), warm, x);
        }
      }
      for (int i = 0; i < (only_ ? 1 : 5); i++) {
        const Anchor &a = anchor_[i];
        if (std::isnan(a.ct)) continue;
        const float moved = (std::isnan(eff) || std::isnan(a.effC) ? 0 : p_.pitchCt * (eff - a.effC)) + wp - a.warm;
        x.err[PLAYBACK + i] = left(r, eff, a.ct + moved, warm, x);
        if (!i) x.pitchCt = a.ct + moved, x.refAgeS = (float)(r.t - a.t);
      }
      // Only now, after all of them were counted, a C4 may become a new start
      if (r.key == REF)
        for (int i = 0; i < 5; i++) {
          Anchor &a = anchor_[i];
          if (std::isnan(a.ct) || (i && r.t - a.t >= EVERY_MIN[i] * 60 - 1)) a = {r.t, (float)r.raw, eff, wp};
        }
    }
    return x;
  }

 private:
  struct Anchor {
    double t = 0;
    float ct = NAN, effC = NAN, warm = 0;
  };
  double left(const Row &r, float c, float refCt, const thermal::Slope &slope, Out &x) const {
    thermal::Options opt = s_->opt;
    opt.exact = r.exact;
    const thermal::Correction k = thermal::correct(s_->cal, opt, o_, r.key, c, refCt, slope);
    x.clipped |= k.clipped;
    return leftWith(*s_, o_, r.key, r.usedC, r.raw, 0, k.volts(), x.clipped);
  }
  const abtest::Setup *s_ = nullptr;
  Profile p_{};
  int o_ = 0;
  bool only_ = false;
  Effective eff_;
  Anchor anchor_[5];
};

// ---- the score of a model: how large were the errors?
struct Score {
  static constexpr int BINS = 291;  // 0.1 ct up to 20, then 2 ct up to 200
  uint32_t n = 0, in5 = 0;
  double sq = 0;
  float max = 0;
  uint32_t bin[BINS] = {};
  void clear() { memset((void *)this, 0, sizeof *this); }
  void add(double e) {
    if (!std::isfinite(e)) return;
    const float a = (float)std::fabs(e);
    n++, sq += (double)a * a, in5 += a <= 5, max = std::max(max, a);
    bin[a < 20 ? (int)(a * 10) : std::min(BINS - 1, 200 + (int)((a - 20) / 2))]++;
  }
  float rms() const { return n ? std::sqrt(sq / n) : NAN; }
  float within5() const { return n ? 100.0f * in5 / n : NAN; }
  float p95() const {  // the top of the bin
    if (!n) return NAN;
    uint32_t left = (uint32_t)std::ceil(0.95 * n);
    for (int i = 0; i < BINS; i++) {
      if (bin[i] >= left) return std::min(max, i < 200 ? (i + 1) / 10.0f : 20 + (i - 199) * 2.0f);
      left -= bin[i];
    }
    return max;
  }
};
// Parts of a test
enum Part { ALL, FIRST20, AFTER, HEATING, COOLING, STABLE, PARTS };
constexpr const char *PART_NAME[PARTS] = {"The whole test", "First 20 minutes", "After the warm-up", "Getting warmer", "Getting colder", "Stable temperature"};
inline uint8_t partsOf(const Row &r) {
  uint8_t m = 1 << ALL;
  m |= r.onS < startup::WARM_UP_S ? 1 << FIRST20 : 1 << AFTER;  // (not known when it was switched on: long ago)
  if (std::isfinite(r.rate)) m |= r.rate > startup::STABLE ? 1 << HEATING : r.rate < -startup::STABLE ? 1 << COOLING : 1 << STABLE;
  return m;
}

// ---- learning: least squares, for every pair of times out of a short list
constexpr int TAUS = 9, FADES = 8, PAIRS = TAUS * TAUS;
constexpr float TAU[TAUS] = {0, 30, 60, 120, 180, 300, 450, 600, 900};
constexpr float FADE[FADES] = {120, 200, 300, 450, 600, 900, 1200, 1800};
constexpr double NOTES_SQ = 4.4;  // average of (octaves from C4) squared over the 88 keys

// y = p x temperature + w x fading. Sums only, so a test of two weeks takes no more memory than one of an hour
struct Sums {
  double n = 0, y = 0, yy = 0;
  double e[PAIRS] = {}, ee[PAIRS] = {}, ey[PAIRS] = {}, ef[PAIRS][FADES] = {};
  double f[FADES] = {}, ff[FADES] = {}, fy[FADES] = {};
  void clear() { memset((void *)this, 0, sizeof *this); }  // ("= Sums()" would need 7 KB of the stack)
  void add(const float *eff, float refC, const float *fade, double v, double weight) {
    n += weight, y += weight * v, yy += weight * v * v;
    for (int k = 0; k < FADES; k++) f[k] += weight * fade[k], ff[k] += weight * fade[k] * fade[k], fy[k] += weight * fade[k] * v;
    for (int i = 0; i < PAIRS; i++) {
      const double c = weight * (eff[i] - refC);
      e[i] += c, ee[i] += c * (eff[i] - refC), ey[i] += c * v;
      for (int k = 0; k < FADES; k++) ef[i][k] += c * fade[k];
    }
  }
  // Takes the averages off (each test has its own tuning, that is no drift), and adds it to the total
  void centredInto(Sums &to) const {
    if (n < 2) return;
    to.n += n, to.yy += yy - y * y / n;
    for (int k = 0; k < FADES; k++) to.ff[k] += ff[k] - f[k] * f[k] / n, to.fy[k] += fy[k] - f[k] * y / n;
    for (int i = 0; i < PAIRS; i++) {
      to.ee[i] += ee[i] - e[i] * e[i] / n, to.ey[i] += ey[i] - e[i] * y / n;
      for (int k = 0; k < FADES; k++) to.ef[i][k] += ef[i][k] - e[i] * f[k] / n;
    }
  }
};
struct Fit {
  double p = 0, w = 0, cost = 1e30;  // cost = average of (what is left) squared
  int fade = 0;
};
// prior = where p stays when the test says nothing about it (the temperature stood still). pull = how hard, degrees squared
inline Fit solve(const Sums &s, int pair, bool warm, double prior, double pull) {
  Fit best;
  if (s.n <= 0) return best.p = prior, best.cost = 0, best;
  const double a = s.ee[pair] + pull * s.n, b = s.ey[pair] + pull * s.n * prior;
  if (!warm) {
    best.p = b / a;
    best.cost = std::max(0.0, s.yy - 2 * best.p * s.ey[pair] + best.p * best.p * s.ee[pair]) / s.n;
    return best;
  }
  for (int k = 0; k < FADES; k++) {
    const double c = s.ef[pair][k], d = s.ff[k] + 1e-6 * s.n, det = a * d - c * c;
    if (det <= 1e-9 * a * d) continue;
    Fit f;
    f.fade = k, f.p = (b * d - c * s.fy[k]) / det, f.w = (a * s.fy[k] - b * c) / det;
    f.cost = std::max(0.0, s.yy - 2 * f.p * s.ey[pair] - 2 * f.w * s.fy[k] + f.p * f.p * s.ee[pair] + f.w * f.w * s.ff[k] + 2 * f.p * f.w * c) / s.n;
    if (f.cost < best.cost) best = f;
  }
  return best;
}

// From simple to complicated. The simplest one that is good enough wins
enum Kind { PLAIN, LAG, LAG_WARM, KINDS };
constexpr const char *KIND_NAME[KINDS] = {"temperature only", "with a slow response", "with a slow response and warm-up"};
class Learner {  // both oscillators, some tests one after the other. About 35 KB, so in the PSRAM
 public:
  void begin() {
    for (int o = 0; o < OSCS; o++) pitch_[o].clear(), scale_[o].clear();
    tests_ = cold_ = 0, lo_ = 1e9f, hi_ = -1e9f;
  }
  void beginTest(const abtest::Setup *s) {
    s_ = s, have_ = false, sawCold_ = false;
    for (int o = 0; o < OSCS; o++) one_[o].clear(), n_[o] = 0, last_[o] = NAN;
  }
  void temp(double t, float c) {
    if (!std::isfinite(c)) return;
    lo_ = std::min(lo_, c), hi_ = std::max(hi_, c);
    float alpha[TAUS];
    for (int i = 0; i < TAUS; i++) alpha[i] = TAU[i] > 0 && have_ ? 1 - std::exp(-(float)std::max(0.0, t - t_) / TAU[i]) : 1;
    for (int h = 0; h < TAUS; h++)
      for (int k = 0; k < TAUS; k++) {
        float &e = eff_[h * TAUS + k];
        e = have_ ? e + alpha[c > e ? h : k] * (c - e) : c;
      }
    t_ = t, have_ = true;
  }
  void row(const Row &r) {
    if (!have_ || !std::isfinite(r.raw)) return;
    const int o = r.o;
    if (r.onS < 900) sawCold_ = true;
    if (r.key != REF) {
      if (n_[o] < ROOM && std::isfinite(last_[o])) {
        if (!n_[o]) std::copy(eff_, eff_ + PAIRS, effA_[o]);
        note_[o][n_[o]++] = {r.t, r.onS, r.key, (float)r.raw};
      }
      return;
    }
    float f[FADES];
    for (int k = 0; k < FADES; k++) f[k] = fade(r.onS, FADE[k]);
    one_[o].add(eff_, s_->cal.osc[o].refTemp, f, r.raw, 1);
    // The notes since the last C4: their error without the shift, against the table, gives ct per octave
    double xx = 0, xy = 0, on = 0;
    for (int i = 0; i < n_[o]; i++) {
      const Note &q = note_[o][i];
      const double x = (q.key - REF) / 12.0, part = r.t > lastT_[o] ? (q.t - lastT_[o]) / (r.t - lastT_[o]) : 0;
      const double e = q.ct - (last_[o] + (r.raw - last_[o]) * part) - s_->cal.osc[o].error[q.key - thermal::FIRST] + s_->trim[o] * x;
      xx += x * x, xy += x * e, on += q.on / n_[o];
    }
    if (xx > 0) {
      for (int i = 0; i < PAIRS; i++) effA_[o][i] = (effA_[o][i] + eff_[i]) / 2;
      for (int k = 0; k < FADES; k++) f[k] = fade(on, FADE[k]);
      scale_[o].add(effA_[o], s_->cal.osc[o].refTemp, f, xy / xx, xx);
    }
    last_[o] = (float)r.raw, lastT_[o] = r.t, n_[o] = 0;
  }
  // realCold = the power was really off for a while. Beginning soon after power on is not enough: that is also so after 10 s
  void endTest(bool realCold = true) {
    for (int o = 0; o < OSCS; o++) one_[o].centredInto(pitch_[o]);
    tests_++, cold_ += sawCold_ && realCold;
  }
  bool cold() const { return cold_ > 0; }  // without a cold start nothing can be said about warming up
  // The numbers of this kind that fit best. old = what was known before (for a test in which the temperature stood still)
  // rest() gets called now and then: the task can let others work there. True = stop, the answer is not wanted any more
  template <typename R>
  Profile result(const Profile &old, int o, Kind kind, R rest) const {
    Profile p = old;
    double best = 1e30;
    const bool warm = kind == LAG_WARM && cold();
    for (int i = 0; i < (kind == PLAIN ? 1 : PAIRS) && !rest(); i++) {
      const Fit a = solve(pitch_[o], i, warm, old.pitchCt, 0.01), b = solve(scale_[o], i, warm, old.scaleCt, 0.05);
      const double cost = a.cost + NOTES_SQ * b.cost;
      if (cost >= best - 1e-6) continue;  // (equal: the shortest times)
      best = cost;
      p.pitchCt = a.p, p.scaleCt = b.p, p.heatS = TAU[i / TAUS], p.coolS = TAU[i % TAUS];
      p.warmPitchCt = warm ? a.w : 0, p.warmPitchS = FADE[a.fade], p.warmScaleCt = warm ? b.w : 0, p.warmScaleS = FADE[b.fade];
    }
    p.minC = lo_, p.maxC = hi_, p.sessions = tests_, p.coldStarts = cold_;
    p.rms = p.p95 = p.max = p.within5 = NAN, p.checkedOn = 0, p.valid = 0;
    return p;
  }
  Profile result(const Profile &old, int o, Kind kind) const {
    return result(old, o, kind, [] { return false; });
  }

 private:
  static constexpr int ROOM = 16;
  struct Note {
    double t, on;
    int key;
    float ct;
  };
  const abtest::Setup *s_ = nullptr;
  Sums pitch_[OSCS], scale_[OSCS], one_[OSCS];
  float eff_[PAIRS] = {}, effA_[OSCS][PAIRS] = {};
  Note note_[OSCS][ROOM];
  int n_[OSCS] = {};
  float last_[OSCS] = {NAN, NAN}, lo_ = 0, hi_ = 0;
  double lastT_[OSCS] = {}, t_ = 0;
  bool have_ = false, sawCold_ = false;
  uint32_t tests_ = 0, cold_ = 0;
};
// Is b (more complicated) worth it? It must be clearly better, and not pay for that with larger outliers
inline bool betterThan(const Score &b, const Score &a) {
  if (!a.n || !b.n) return false;
  return b.rms() < 0.95f * a.rms() && b.max <= 1.1f * a.max + 0.2f;
}
constexpr float TARGET = 99;  // % of the notes within 5 cents
inline int choose(const Score s[KINDS], int kinds) {
  int k = 0;
  for (int i = 1; i < kinds; i++) {
    if (s[k].within5() >= TARGET && s[k].max <= 5) break;  // good enough already
    if (betterThan(s[i], s[k])) k = i;
  }
  return k;
}

// ---- CSV: one line per note per oscillator
constexpr int CSV_LINE = 700;
constexpr const char *CSV_HEAD =
    "session_id,boot_id,sweep_id,timestamp,uptime_ms,oscillator,midi_note,note,target_hz,temperature_raw_c,temperature_filtered_c,"
    "temperature_effective_c,temperature_rate_c_per_min,startup_temperature_c,thermal_state,raw_error_ct,static_error_ct,"
    "current_measured_error_ct,current_simulated_error_ct,adaptive_error_ct,adaptive_warmup_error_ct,playback_error_ct,"
    "periodic_5min_error_ct,periodic_15min_error_ct,periodic_30min_error_ct,periodic_60min_error_ct,predicted_pitch_offset_ct,"
    "predicted_scale_error_ct_oct,predicted_warmup_pitch_ct,predicted_warmup_scale_ct_oct,reference_age_seconds,heating_tau_seconds,"
    "cooling_tau_seconds,profile_id,measurement_valid,saturated,extrapolated,flags\n";
struct Where {
  uint32_t session = 0, sweep = UINT32_MAX;  // UINT32_MAX = a C4 between two sweeps
  uint32_t unix = 0;                         // 0 = never known
  float rawC = NAN;
  bool saturated = false;
};
inline int csvLine(char *out, int size, const Where &w, const startup::Info &boot, const Row &r, const Out &x, const Profile &p) {
  octdrift::Line l{out, out + size};
  char name[8];
  keydrift::noteName(r.key, name);
  auto whole = [&](bool on, unsigned long v) { on ? l.put(",%lu", v) : l.put("%s", ","); };
  l.put("%lu", (unsigned long)w.session);
  whole(boot.bootId, boot.bootId), whole(w.sweep != UINT32_MAX, w.sweep), whole(w.unix, w.unix);
  whole(std::isfinite(r.onS), std::isfinite(r.onS) ? (unsigned long)(r.onS * 1000) : 0);
  l.put(",%d,%d,%s,%.6f", r.o + 1, r.key, name, keydrift::targetHz(r.key));
  l.num(w.rawC, 2), l.num(r.usedC, 3), l.num(x.effC, 3), l.num(r.rate, 3), l.num(boot.tempC, 2);
  l.put(",%s", startup::name(std::isfinite(r.onS) ? startup::now(boot, (uint32_t)r.onS, r.rate) : r.rate > startup::STABLE ? startup::State::Heating
                             : r.rate < -startup::STABLE ? startup::State::Cooling : std::isnan(r.rate) ? startup::State::Unknown : startup::State::Stable));
  for (double e : x.err) l.num(e, 3);
  l.num(x.pitchCt, 3), l.num(x.scaleCt, 4), l.num(x.warmPitchCt + 0.0f, 3), l.num(x.warmScaleCt + 0.0f, 4), l.num(x.refAgeS, 0);
  l.put(",%.0f,%.0f,%s,%d,%d,%d,", p.heatS, p.coolS, idOf(p).c_str(), r.pair(), w.saturated || x.clipped, x.extrapolated);
  const char *sep = "";
  auto flag = [&](bool on, const char *n) {
    if (on) l.put("%s%s", sep, n), sep = "|";
  };
  flag(!r.counts, "reference"), flag(x.clipped, "correction_clipped"), flag(w.saturated, "dac_clipped"), flag(!p.valid, "profile_not_validated");
  l.put("%s", "\n");
  return (int)(l.at - out);
}
}  // namespace models
