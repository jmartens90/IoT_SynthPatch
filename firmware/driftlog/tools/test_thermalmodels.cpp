// PC test for the correction models: g++ -std=c++17 -O2 -Iinclude tools/test_thermalmodels.cpp && ./a.out
// Two oscillators that follow the room slowly, and other ones while they warm up. Does it find those numbers?
#include "thermalmodels.h"

#include <cstdlib>

using namespace models;
static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }

static abtest::Setup set;
struct Truth {
  float pitch, scale, heat, cool, wp, wpS, ws, wsS;
};
static const Truth VCO[2] = {{12.6f, -3.9f, 300, 60, 45, 450, 1.8f, 600}, {13.2f, -3.4f, 60, 180, -38, 300, -1.2f, 450}};

// A test of `hours`, begun `onS` after power on. room(t) = the temperature. to(row, when, tempC) gets the notes
template <typename Room, typename F>
static void play(double hours, double onS, bool knowsOn, Room room, double noise, F to) {
  Effective eff[2], filtered;
  filtered.begin(60, 60);
  for (int o = 0; o < 2; o++) eff[o].begin(VCO[o].heat, VCO[o].cool);
  float ref[2] = {NAN, NAN}, refT[2] = {0, 0};
  const float tune[2] = {-20, 35};  // where the knobs stand
  thermal::Options real;
  int step = 0;
  for (double t = 0; t < hours * 3600; t += 4, step++) {
    for (int s = 0; s < 4; s++)
      for (Effective *e : {&eff[0], &eff[1], &filtered}) e->add(t - 3 + s, room(t - 3 + s));
    const float c = room(t);
    const float rate = (room(t) - room(t - 120)) / 2;
    const int key = step % 13 == 0 ? REF : thermal::FIRST + (step * 37) % 88;
    for (int o = 0; o < 2; o++) {
      const Truth &v = VCO[o];
      const double on = onS + t;
      auto wrongAt = [&](float k) {  // the oscillator itself
        return shape(set.cal.osc[o], k, NAN, set.trim[o]) + tune[o] + v.pitch * (eff[o].now() - 22) +
               v.wp * std::exp(-on / v.wpS) + (v.scale * (eff[o].now() - set.cal.osc[o].refTemp) + v.ws * std::exp(-on / v.wsS)) * (k - 60) / 12;
      };
      Row r;
      r.t = 1.8e9 + t, r.onS = knowsOn ? on : NAN, r.o = o, r.key = key, r.usedC = filtered.now(), r.rate = rate, r.exact = true;
      r.raw = wrongAt(key) + noise * rnd();
      r.refCt = ref[o], r.refAgeS = (float)(t - refT[o]);
      if (std::isnan(r.refCt)) r.refCt = (float)r.raw, r.refAgeS = 0;
      real.exact = true;
      const float ct = thermal::correct(set.cal, real, o, key, r.usedC, r.refCt, set.trim[o]).total;
      r.comp = wrongAt(key + ct / 100) + ct + noise * rnd();
      r.counts = key != REF;
      to(r, c);
      if (key == REF) ref[o] = (float)r.raw, refT[o] = (float)t;
    }
  }
}
static float cold(double t) { return 19.5f + 3.2f * (1 - std::exp(-(float)std::max(0.0, t) / 5000)) + 0.4f * std::sin((float)t / 900); }
static float cold2(double t) { return 20.5f + 2.0f * (1 - std::exp(-(float)std::max(0.0, t) / 3000)) - 0.6f * std::sin((float)t / 1500); }
static float day(double t) { return 22 + 2.4f * std::sin((float)t / 7000) + 0.5f * std::sin((float)t / 1100); }

struct Result {
  Score s[MODELS];
  double diff = 0;
  int n = 0;
};
static Result evaluate(const Profile p[2], int o, double hours, double onS, bool knows, float (*room)(double), int *late = nullptr) {
  Result &r = *new Result;
  Evaluator e;
  e.begin(&set, o, p[o]);
  play(hours, onS, knows, room, 0.1, [&](const Row &q, float c) {
    if (q.o != o) return;
    e.temp(q.t, c);
    const Out x = e.row(q);
    if (!q.counts || !q.pair()) return;
    for (int m = 0; m < MODELS; m++) r.s[m].add(x.err[m]);
    r.diff += (x.err[SIMULATED] - q.comp) * (x.err[SIMULATED] - q.comp), r.n++;
    if (late) *late += x.refAgeS > 3600;
  });
  return r;
}

int main() {
  thermal::builtin(set.cal);
  set.opt.exact = true;
  set.trim[0] = 0.8f, set.trim[1] = 0;

  // Learning from a cold start and a day, checking on another cold start
  Learner &l = *new Learner;
  l.begin();
  auto train = [&](double hours, double onS, bool knows, float (*room)(double)) {
    l.beginTest(&set);
    play(hours, onS, knows, room, 0.15, [&](const Row &r, float c) {
      if (r.o == 0) l.temp(r.t, c);
      l.row(r);
    });
    l.endTest();
  };
  train(2, 8, true, cold), train(12, 90000, false, day);
  CHECK(l.cold());
  Profile got[KINDS][2];
  for (int o = 0; o < 2; o++)
    for (int k = 0; k < KINDS; k++) got[k][o] = l.result(blank(set, o, false), o, (Kind)k), seal(got[k][o]);
  for (int o = 0; o < 2; o++) {
    const Profile &p = got[LAG_WARM][o];
    const Truth &v = VCO[o];
    printf("VCO %d: pitch %.2f (%.2f), scale %.2f (%.2f), heat %.0f (%.0f), cool %.0f (%.0f), warm-up %.1f ct %.0f s (%.0f, %.0f), %.2f ct/oct %.0f s (%.1f, %.0f)\n", o + 1,
           p.pitchCt, v.pitch, p.scaleCt, v.scale, p.heatS, v.heat, p.coolS, v.cool, p.warmPitchCt, p.warmPitchS, v.wp, v.wpS, p.warmScaleCt, p.warmScaleS, v.ws, v.wsS);
    CHECK(near(p.pitchCt, v.pitch, 0.2) && near(p.scaleCt, v.scale, 0.1) && p.heatS == v.heat && p.coolS == v.cool);
    CHECK(near(p.warmPitchCt, v.wp, 2) && p.warmPitchS == v.wpS && near(p.warmScaleCt, v.ws, 0.3));
    CHECK(p.sessions == 2 && p.coldStarts == 1 && p.minC < 20 && p.maxC > 24 && !p.valid && !*check(p));
    CHECK(got[PLAIN][o].heatS == 0 && got[PLAIN][o].warmPitchCt == 0 && got[LAG][o].warmPitchCt == 0);
  }
  for (int o = 0; o < 2; o++) {
    const Result &a = evaluate(got[LAG_WARM], o, 2, 5, true, cold2);
    printf("VCO %d", o + 1);
    for (int m = 0; m < MODELS; m++) printf(" | %s %.2f/%.1f/%.1f", MODEL_NAME[m], a.s[m].rms(), a.s[m].p95(), a.s[m].max);
    printf("\n  calculated against measured: %.3f ct\n", std::sqrt(a.diff / a.n));
    CHECK(std::sqrt(a.diff / a.n) < 0.2);  // (0.1 ct noise in both, and the steps of the DAC)
    CHECK(a.s[PLAYBACK].within5() == 100 && a.s[PLAYBACK].rms() < 1.5 && a.s[RAW].rms() > 15 && a.s[STATIC].rms() > 10);
    CHECK(a.s[WARM].rms() < a.s[ADAPTIVE].rms() && a.s[ADAPTIVE].rms() < a.s[CURRENT].rms());
    // Without the warm-up numbers playing goes wrong here, and a new C4 now and then helps
    const Result &b = evaluate(got[LAG], o, 2, 5, true, cold2);
    CHECK(b.s[PLAYBACK].rms() > 3 * a.s[PLAYBACK].rms() && b.s[EVERY5].rms() < b.s[EVERY15].rms() && b.s[EVERY15].rms() < b.s[EVERY60].rms());
    Score s[KINDS] = {evaluate(got[PLAIN], o, 2, 5, true, cold2).s[PLAYBACK], b.s[PLAYBACK], a.s[PLAYBACK]};
    CHECK(choose(s, KINDS) == LAG_WARM);
    CHECK(choose(s, 1) == PLAIN);
  }
  // The simplest one that is good enough wins, and a better average may not hide larger outliers
  {
    Score a[KINDS];
    for (int i = 0; i < 1000; i++) a[0].add(i % 3), a[1].add(0.1), a[2].add(0);
    CHECK(choose(a, KINDS) == PLAIN);
    Score b[KINDS];
    for (int i = 0; i < 1000; i++) b[0].add(6), b[1].add(i == 5 ? 20 : 1), b[2].add(5.5);
    CHECK(choose(b, KINDS) == LAG_WARM && !betterThan(b[1], b[0]));
    CHECK(near(b[0].p95(), 6, 0.11) && b[0].within5() == 0 && near(b[0].rms(), 6, 1e-6));
  }
  // Never looks ahead: other measurements later on don't change what was calculated before
  {
    Evaluator e[2];
    e[0].begin(&set, 0, got[LAG_WARM][0]), e[1].begin(&set, 0, got[LAG_WARM][0]);
    int n = 0, wrong = 0;
    double playback = 0;
    play(1, 5, true, cold, 0.1, [&](const Row &r, float c) {
      if (r.o) return;
      n++;
      e[0].temp(r.t, c), e[1].temp(r.t, c);
      Row q = r;
      if (n > 40 && r.key == REF) q.raw += 500;  // nonsense in the C4s after the first ones
      const Out a = e[0].row(r), b = e[1].row(q);
      if (r.key != REF && std::isfinite(a.err[PLAYBACK])) wrong += a.err[PLAYBACK] != b.err[PLAYBACK], playback = a.refAgeS;
      if (n <= 40 && std::isfinite(a.err[EVERY5])) wrong += a.err[EVERY5] != b.err[EVERY5];
    });
    CHECK(!wrong && playback > 3500);  // one C4 at the start, and never another one
  }
  // A test at a steady temperature says nothing about ct per degree: then the old number stays
  l.begin();
  l.beginTest(&set);
  play(1, 90000, false, [](double) { return 22.0f; }, 0.1, [&](const Row &r, float c) {
    if (!r.o) l.temp(r.t, c);
    l.row(r);
  });
  l.endTest();
  CHECK(!l.cold() && near(l.result(got[LAG_WARM][0], 0, LAG).pitchCt, got[LAG_WARM][0].pitchCt, 0.5) && l.result(blank(set, 0, false), 0, LAG_WARM).warmPitchCt == 0);

  // A delay, and the slow response
  Effective d;
  d.begin(0, 0, 60);
  for (int i = 0; i < 2000; i++) d.add(i, i < 1000 ? 20 : 21), i == 1059 ? (void)[&] { CHECK(d.now() == 20); }() : i == 1061 ? (void)[&] { CHECK(d.now() == 21); }() : (void)0;
  d.begin(300, 60);
  d.add(0, 20), d.add(300, 21);
  CHECK(near(d.now(), 20.632, 0.001));
  d.add(360, 20);
  CHECK(near(d.now(), 20.2325, 0.001));

  // Saving, and when a profile doesn't count any more
  Profile p = got[LAG_WARM][1], q;
  p.rms = 1, p.p95 = 2, p.max = 3, p.within5 = 99.5f, p.valid = 1;
  seal(p);
  CHECK(fromText(toText(p).c_str(), q).empty() && !memcmp(&p, &q, sizeof p));
  CHECK(!*fits(p, set, 1, false) && *fits(p, set, 0, false) && *fits(p, set, 1, true));
  abtest::Setup other = set;
  other.trim[1] = 1;
  CHECK(*fits(p, other, 1, false));
  other = set, other.cal.osc[1].error[3] += 1, thermal::seal(other.cal);
  CHECK(*fits(p, other, 1, false));
  CHECK(!fromText("pitch_ct_per_c=3\n", q).empty());
  p.pitchCt = NAN, seal(p);
  CHECK(*check(p));
  q = got[LAG_WARM][1], q.heatS = 30;
  CHECK(*check(q));  // changed without a new checksum: damaged

  // The file: every column is there
  char line[CSV_LINE];
  Evaluator e;
  e.begin(&set, 0, got[LAG_WARM][0]);
  Where w;
  w.session = 5, w.sweep = 2, w.unix = 1800000000, w.rawC = 21;
  startup::Info boot;
  boot.bootId = 12, boot.powerOn = 1, boot.tempC = 19.5f;
  Row r;
  r.t = 1, r.raw = 3;
  const Out x = e.row(r);
  csvLine(line, sizeof line, w, boot, r, x, got[LAG_WARM][0]);
  printf("%s", line);
  CHECK(std::count(line, line + strlen(line), ',') == std::count(CSV_HEAD, CSV_HEAD + strlen(CSV_HEAD), ',') && line[strlen(line) - 1] == '\n');
  CHECK(sizeof(Learner) < 90000);
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
