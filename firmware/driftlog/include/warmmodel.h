// A learned warm-up, kept: what it belongs to, what it learned from, how well it did, and how sure that is (v3.71)
//
// The cross-validation (predict.h) says which kind of warm-up fits an oscillator. This is that model with its papers. Every
// oscillator has three: in use, the one before that, and a new one that waits for you. Nothing replaces another by itself.
// Player plays it for real: it may listen until you say stop, and after that it only gets the temperature and the time.
// Only maths, tested with tools/test_warmmodel.cpp. src/models.cpp keeps the files, src/octdrift.cpp does the test.
#pragma once
#include <cstdlib>
#include <cstring>

#include "predict.h"

namespace predict {
struct Check {  // how large were the errors? ct, and % within 5 ct
  float rms, p95, max, in5;
};
inline bool good(const Check &c) { return goal(c.rms, c.p95, c.in5).all(); }
struct Saved {  // written to a file like this
  uint32_t magic, version;
  char name[20];
  uint32_t calSum;            // the calibration table
  float trim;                 // the scale trim
  uint8_t output, swapped;    // which jack
  uint8_t perCFrom;           // ct per degree: 0 = guessed, 1 = from tests that were warm, 2 = the thermal profile
  uint8_t trains, cold, breaks;  // tests it learned from: all, after hours without power, after a shorter break
  uint8_t playedMin;          // the test that really played it: measuring stopped after .. minutes (255 = never)
  uint8_t spare;
  uint32_t learnedAt, train[SESSIONS];
  float lo, hi, xLo, xHi;     // seen: degrees, and octave errors at the start
  Check check[STOPS];         // calculated, each test by a model that did not see it
  uint32_t played;            // the number of the test that really played it, 0 = not yet
  Check real;                 // and what was measured there
  Model m;
  uint32_t sum;
};
constexpr uint32_t WARM_MAGIC = 0x314D5756, WARM_VERSION = 4;  // "VWM1". 3 = v3.71, without Equilibrium: learn again. Thermal profiles are version 1 and 2
constexpr float COLD_S = 3 * 3600;  // without power for longer than this = all the way cold
inline uint32_t fnv(const void *p, size_t n, uint32_t h = 2166136261u) {
  for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
  return h;
}
inline void seal(Saved &s) { s.magic = WARM_MAGIC, s.version = WARM_VERSION, s.name[sizeof s.name - 1] = 0, s.sum = fnv(&s, offsetof(Saved, sum)); }
// The number stays the same when you give it a name, or when it was played
inline std::string idOf(const Saved &s) {
  char b[24];
  snprintf(b, sizeof b, "warm%d-%08lx", s.output + 1, (unsigned long)fnv(&s.m, sizeof s.m, s.calSum));
  return b;
}
inline const char *check(const Saved &s) {  // "" = fine
  if (s.magic != WARM_MAGIC || s.version != WARM_VERSION) return "not a warm-up model of this version";
  if (s.sum != fnv(&s, offsetof(Saved, sum))) return "damaged";
  if (s.output > 1 || s.m.kind >= KINDS || s.trains > SESSIONS) return "not possible";
  auto in = [](float v, float most) { return std::isfinite(v) && std::fabs(v) <= most; };
  if (!in(s.m.refC, 60) || !in(s.m.heatS, 7200) || !in(s.m.coolS, 7200) || !in(s.m.own, 100) || s.m.heatS < 0 || s.m.coolS < 0) return "not possible";
  for (const Half *h : {&s.m.pitch, &s.m.scale}) {
    if (!in(h->perC, 200) || !(h->tau[0] >= 1) || !(h->tau[1] >= 1) || !in(h->tau[0], 1e5f) || !in(h->tau[1], 1e5f)) return "not possible";
    for (float a : h->a)
      if (!in(a, 1e4f)) return "not possible";
  }
  if (!in(s.m.rest, 2000)) return "not possible";
  for (int c = 0; c < CUTS; c++)
    if (!in(s.m.perScale[c], 1000) || !in(s.m.doubt[c], 2000)) return "not possible";
  return "";
}
inline const char *fits(const Saved &s, const abtest::Setup &now, int o, bool swapped) {  // "" = it does
  if (s.calSum != now.cal.sum) return "made for another table";
  if (std::fabs(s.trim - now.trim[o]) > 0.005f) return "made with another scale trim";
  return s.output != o || s.swapped != swapped ? "made for another jack" : "";
}
// From which moment on is it good enough, and stays that? -1 = never
inline int readyAt(const Saved &s) {
  int i = STOPS - 1;
  while (i > 0 && good(s.check[i - 1])) i--;
  return i < STOPS - 1 && good(s.check[i]) ? i : -1;
}

// ---------------------------------------------------------------- how sure is it? Only from what was really done
struct Sure {
  enum Level { NONE, LOW_, MEDIUM, HIGH_ } level = HIGH_;
  int n = 0;
  const char *why[10];
  void add(Level most, const char *w) {
    if (n < 10) why[n++] = w;
    level = std::min(level, most);
  }
  const char *name() const {
    static const char *N[] = {"None", "Low", "Medium", "High"};
    return N[level];
  }
};
// c = the temperature now, x = the first octave error of this start, NAN = not known
inline Sure sure(const Saved &s, const char *fit, float c, float x) {
  Sure r;
  if (*fit) return r.add(Sure::NONE, fit), r;
  if (!s.perCFrom) r.add(Sure::LOW_, "pitch per degree is only a guess: add an A/B test");
  if (s.cold < 2) r.add(Sure::LOW_, "fewer than 2 cold starts");
  else if (s.cold < 3) r.add(Sure::MEDIUM, "only 2 cold starts, 3 is better");
  if (s.breaks < 2) r.add(Sure::MEDIUM, "fewer than 2 starts after a short break");
  if (!(s.hi - s.lo >= 3)) r.add(Sure::MEDIUM, "it has seen less than 3 degrees of difference");
  const int ready = readyAt(s);
  if (ready < 0) r.add(Sure::LOW_, "not good enough in the cross-validation");
  else if (STOP_MIN[ready] > 10) r.add(Sure::MEDIUM, "needs more than 10 minutes of measuring");
  if (!s.played) r.add(Sure::MEDIUM, "never really played in a test");
  else if (!good(s.real)) r.add(Sure::LOW_, "the test that really played it was not good enough");
  if (std::isfinite(c) && (c < s.lo - 2 || c > s.hi + 2)) r.add(Sure::LOW_, "far outside the temperatures it knows");
  else if (std::isfinite(c) && (c < s.lo - 0.3f || c > s.hi + 0.3f)) r.add(Sure::MEDIUM, "outside the temperatures it knows");
  if (std::isfinite(x) && (x < s.xLo - 2 || x > s.xHi + 2)) r.add(Sure::LOW_, "this start is not like those it learned from");
  return r;
}

// ---------------------------------------------------------------- as text, to keep it somewhere else
template <typename S, typename F>
void each(S &s, F f) {  // every number with its name. The same list for writing and reading
  char n[32];
  auto many = [&](const char *name, auto &list) {
    int i = 0;
    for (auto &v : list) snprintf(n, sizeof n, "%s_%d", name, i++), f(n, v);
  };
  auto one = [&](const char *name, auto &c) {
    snprintf(n, sizeof n, "%s_rms", name), f(n, c.rms), snprintf(n, sizeof n, "%s_p95", name), f(n, c.p95);
    snprintf(n, sizeof n, "%s_max", name), f(n, c.max), snprintf(n, sizeof n, "%s_in5", name), f(n, c.in5);
  };
  f("table", s.calSum), f("scale_trim", s.trim), f("output", s.output), f("swapped", s.swapped), f("per_degree_from", s.perCFrom);
  f("tests", s.trains), f("cold_starts", s.cold), f("short_breaks", s.breaks), f("learned_at", s.learnedAt), many("learned_from", s.train);
  f("temperature_min", s.lo), f("temperature_max", s.hi), f("first_scale_min", s.xLo), f("first_scale_max", s.xHi);
  for (int i = 0; i < STOPS; i++) {
    char c[24];
    snprintf(c, sizeof c, "check_stop_%d", i);
    one(c, s.check[i]);
  }
  f("played_in", s.played), f("played_stop_min", s.playedMin), one("played", s.real);
  f("kind", s.m.kind), f("reference_c", s.m.refC), f("heating_s", s.m.heatS), f("cooling_s", s.m.coolS), f("own_scale", s.m.own);
  f("pitch_per_degree", s.m.pitch.perC), many("pitch_tau", s.m.pitch.tau), many("pitch_warmup", s.m.pitch.a);
  f("scale_per_degree", s.m.scale.perC), many("scale_tau", s.m.scale.tau), many("scale_warmup", s.m.scale.a);
  f("warm_c4", s.m.rest), many("c4_per_scale", s.m.perScale), many("c4_doubt", s.m.doubt);
  many("pitch_left", s.m.left[0]), many("scale_left", s.m.left[1]);
}
struct ToText {
  std::string &s;
  void put(const char *n, const char *v) const { s += std::string(n) + "=" + v + "\n"; }
  void operator()(const char *n, const float &v) const {
    char b[32];
    snprintf(b, sizeof b, "%.9g", v), put(n, b);
  }
  void operator()(const char *n, const uint32_t &v) const { put(n, std::to_string(v).c_str()); }
  void operator()(const char *n, const uint8_t &v) const { put(n, std::to_string(v).c_str()); }
  void operator()(const char *n, const uint16_t (&v)[KNOTS]) const {  // a line of Equilibrium: 15 numbers, 65535 = 100 %
    std::string all;
    for (uint16_t x : v) all += (all.empty() ? "" : ",") + std::to_string(x);
    put(n, all.c_str());
  }
};
inline std::string toText(const Saved &s) {
  std::string t = "# The Voltage Shack, warm-up model\nwarm_version=" + std::to_string(s.version) + "\nname=" + s.name + "\n";
  each(s, ToText{t});
  return t;
}
struct FromText {
  const std::string &t;  // begins with a new line
  int &lost;
  const char *find(const char *n) const {
    const size_t at = t.find("\n" + std::string(n) + "=");
    if (at == std::string::npos) return lost++, nullptr;
    return t.c_str() + at + 2 + strlen(n);
  }
  void operator()(const char *n, float &v) const {
    if (const char *c = find(n)) v = strtof(c, nullptr);
  }
  void operator()(const char *n, uint32_t &v) const {
    if (const char *c = find(n)) v = strtoul(c, nullptr, 10);
  }
  void operator()(const char *n, uint8_t &v) const {
    if (const char *c = find(n)) v = (uint8_t)std::min(255ul, strtoul(c, nullptr, 10));
  }
  void operator()(const char *n, uint16_t (&v)[KNOTS]) const {
    const char *c = find(n);
    for (int i = 0; c && i < KNOTS; i++) {
      char *end;
      v[i] = (uint16_t)std::min(65535ul, strtoul(c, &end, 10));
      if (end == c || (i < KNOTS - 1 && *end != ',')) return (void)lost++;
      c = end + 1;
    }
  }
};
inline void nameIt(Saved &s, const char *name) {  // only what is safe in a file and on a page
  int n = 0;
  for (; *name && n < (int)sizeof s.name - 1; name++)
    if (isalnum((unsigned char)*name) || strchr(" -_.", *name)) s.name[n++] = *name;
  memset(s.name + n, 0, sizeof s.name - n);
}
inline bool isWarmText(const char *text) { return strstr(text, "warm_version=") != nullptr; }
inline std::string fromText(const char *text, Saved &out) {  // "" = out is filled in
  std::string t = "\n";
  for (const char *c = text; *c; c++)
    if (*c != '\r') t += *c;
  Saved s;
  memset((void *)&s, 0, sizeof s);
  int lost = 0;
  const FromText from{t, lost};
  uint32_t version = 0;
  from("warm_version", version);
  if (version != WARM_VERSION) return "The model is of another version";
  each(s, from);
  if (lost) return "Some numbers are missing in this file";
  if (const char *c = from.find("name")) nameIt(s, std::string(c, strcspn(c, "\n")).c_str());
  seal(s);
  if (const char *why = check(s); *why) return std::string("Not used: ") + why;
  out = s;
  return "";
}

// ---------------------------------------------------------------- playing it
constexpr float STILL_COLD_S = 3600;  // the test began longer than this after power on: it is warm, only the temperature counts
class Player : public adaptive::Prophet {
 public:
  // stopS = after this moment nothing that is measured may be used. originS = where its time begins (adaptive::originS)
  void begin(const Saved s[OSCS], double stopS, double originS, double beganOnS, double againS = 0) {
    stop_ = stopS, origin_ = originS, again_ = againS, shift_[0] = shift_[1] = 0, shifted_[0] = shifted_[1] = false;
    for (int o = 0; o < OSCS; o++) m_[o] = s[o].m, p_[o].begin(&m_[o], beganOnS < STILL_COLD_S), a_[o] = Anchor();
  }
  void temp(double on, float c) override {
    for (Predictor &p : p_) p.temp(on, c);
  }
  bool ask(int o, double on, float &pitch, float &scale) override {
    const Anchor &a = a_[o];
    if (std::isnan(a.ct) || std::isnan(a.scale)) return false;
    pitch = a.pitchAt(p_[o], on) + shift_[o], scale = a.scaleAt(p_[o], on);
    return std::isfinite(pitch) && std::isfinite(scale);
  }
  void heard(const adaptive::Sweep &w, int i) override {
    if (w.last) return;
    const adaptive::Place &p = w.place[i];
    for (int o = 0; o < OSCS; o++) {
      const double on = (w.sinceOnMs + p.p[adaptive::RAW][o].atMs) / 1000.0;
      if (p.key == REF && adaptive::usable(p.p[adaptive::RAW][o])) take(o, false, (float)adaptive::errorOf(p, adaptive::RAW, o), on, on);
      if (i == 3) take(o, true, std::isfinite(w.bracket[o].ct) ? w.bracket[o].ct : w.plain[o].ct, w.plain[o].onMs ? w.plain[o].onMs / 1000.0 : on, on);
    }
  }
  void again(const adaptive::Sweep &w) {  // after a restart of the firmware: the same sweep, out of the file
    for (int i = 0; i < w.n; i++) {
      if (!adaptive::done(w.place[i])) continue;
      if (w.place[i].rawC100 != INT16_MIN) temp((w.sinceOnMs + w.place[i].p[w.last ? adaptive::CURRENT : adaptive::RAW][0].atMs) / 1000.0, w.place[i].rawC100 / 100.0f);
      heard(w, i);
    }
  }
  float x(int o) const { return p_[o].x(); }

 private:
  void take(int o, bool scale, float ct, double on, double when) {
    Anchor &a = a_[o];
    float &v = scale ? a.scale : a.ct;
    if (!std::isfinite(ct)) return;
    if (std::isfinite(v) && when - origin_ > stop_) {
      // v3.72.4 one more C4: how far off is the prediction at that moment? That stays added. Nothing else is learned from it
      if (again_ && !scale && !shifted_[o] && when - origin_ >= again_ && std::isfinite(a_[o].scale)) shift_[o] = ct - a.pitchAt(p_[o], on), shifted_[o] = true;
      return;
    }
    Predictor &p = p_[o];
    scale ? p.scale(on, ct) : p.pitch(on, ct);
    v = ct, a.gain = p.gain();
    if (scale) a.onScale = on, a.envScale = p.envScale();
    else a.onPitch = on, a.envPitch = p.envPitch();
  }
  double stop_ = 0, origin_ = 0, again_ = 0;
  float shift_[OSCS] = {};
  bool shifted_[OSCS] = {};
  Model m_[OSCS];
  Predictor p_[OSCS];
  Anchor a_[OSCS];
};
// In the file of the test, right after its head: what was played must be known forever, also after you throw the model away
struct Record {
  uint32_t magic;
  Saved s[OSCS];
};
constexpr uint32_t RECORD = 0x34504441;  // "ADP4"
constexpr uint32_t RECORD_371 = 0x33504441, RECORD_371_SIZE = 828;  // of v3.71: skipped, its models were smaller
static_assert(sizeof(Record) <= sizeof(adaptive::Sweep), "it is read into the same room");

constexpr const char *PLAY_HEAD =
    "session_id,boot_id,firmware,calibration_id,model_id,stop_after_s,oscillator,sweep_id,step,midi,note,is_reference,all_keys_at_end,predicted,scored,"
    "raw_uptime_s,current_uptime_s,predicted_uptime_s,temp_raw_c,temp_filtered_c,raw_error_ct,current_error_ct,predicted_error_ct,"
    "measured_c4_ct,predicted_c4_ct,predicted_scale_ct_oct,first_scale_known,static_correction_ct,thermal_correction_ct,"
    "raw_dac_code,current_dac_code,predicted_dac_code,raw_valid,current_valid,predicted_valid,saturated,screen_on,manual_scale_correction_ct,extra_c4_after_s,raw_samples_lost,current_samples_lost,predicted_samples_lost\n";
inline int playLine(char *out, int size, uint32_t session, const adaptive::Head &h, const Record &r, const adaptive::Sweep &w, int i, int o) {
  using namespace adaptive;
  const adaptive::Place &p = w.place[i];
  const bool pred = p.flags & adaptive::flag::PREDICTED, noRaw = p.flags & adaptive::flag::NO_RAW;
  const double base = w.sinceOnMs / 1000.0, stop = stopS(h.cfg);
  auto when = [&](int k) { return base + p.p[k][o].atMs / 1000.0; };
  const thermal::Correction c = currentOf(h.base.setup, p, o);
  char name[8];
  keydrift::noteName(p.key, name);
  octdrift::Line l{out, out + size};
  l.put("%lu,%lu,%.23s,%s,%s", (unsigned long)session, (unsigned long)w.bootId, h.base.fw, thermal::idOf(h.base.setup.cal).c_str(), idOf(r.s[o]).c_str());
  if (h.cfg.predict == NEVER) l.put("%s", ",never");
  else l.put(",%ld", (long)stop);
  l.put(",%d,%lu,%d,%d,%s,%d,%d,%d,%d", o + 1, (unsigned long)w.id, w.first + i + 1, p.key, name, isReference(p.key), w.last, pred,
        pred && !isReference(p.key) && (w.last || h.cfg.predict == NEVER || when(CURRENT) - originS(h) > scoreS(h.cfg)));
  l.num(noRaw ? NAN : when(RAW), 2), l.num(when(CURRENT), 2), l.num(when(ADAPTIVE), 2);
  l.num(p.rawC100 == INT16_MIN ? NAN : p.rawC100 / 100.0, 2), l.num(p.usedC, 3);
  for (int k = 0; k < WAYS; k++) l.num(errorOf(p, k, o), 3);
  l.num(p.refCt[o], 3), l.num(predictedCt(p, o), 2), l.num(p.scale[o].ct, 4);
  l.put(",%d", std::isfinite(p.scale[o].ct));
  l.num(-c.fixed, 4), l.num(-c.thermal, 4);
  uint8_t all = 0;
  for (int k = 0; k < WAYS; k++) k == RAW && noRaw ? l.put("%s", ",") : l.put(",%u", p.p[k][o].dac);
  for (int k = 0; k < WAYS; k++) l.put(",%d", p.p[k][o].valid()), all |= p.p[k][o].flags;
  l.put(",%d,%d", !!(all & keydrift::flag::CLIPPED), !!(p.flags & flag::SCREEN));
  l.num(c.trim + 0.0f, 4);  // (+ 0: never "-0")
  if (againS(h.cfg)) l.put(",%d", (int)againS(h.cfg));
  else l.put("%s", ",");
  for (int k = 0; k < WAYS; k++) l.put(",%d", !!(p.p[k][o].flags & keydrift::flag::HOLE));
  l.put("%s", "\n");
  return (int)(l.at - out);
}
constexpr int PLAY_LINE = 560;
}  // namespace predict
