// PC test for the plans without feedback: g++ -std=c++17 -O2 -Iinclude tools/test_adaptsim.cpp && ./a.out
// A cold start of 100 minutes. The oscillators are formulas here, so what must come out is known.
#include "adaptsim.h"

#include <cstdlib>

using namespace adaptsim;
using models::Profile;
static int bad = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(printf("FAILED line %d: %s\n", __LINE__, #x), bad++))
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }
static adaptive::Head &h = *new adaptive::Head();

static float room(double t) { return 16.1f + 4.2f * (1 - std::exp(-(float)t / 1800)); }
struct Vco {
  float pitch, scale, wp, wpS, ws, wsS;
};
static const Vco V[2] = {{12, -3.9f, -140, 500, 14, 600}, {13, -3.4f, -150, 700, 16, 500}};
static double wrong(int o, float key, double t) {  // temperature and warming up, on top of what the table knows
  const Vco &v = V[o];
  return models::shape(h.base.setup.cal.osc[o], key, NAN, 0) + 20 + v.pitch * (room(t) - 23.5) + v.wp * std::exp(-t / v.wpS) +
         (v.scale * (room(t) - 23.5) + v.ws * std::exp(-t / v.wsS)) * (key - 60) / 12;
}
// Plays the whole test with the real Runner. messAfter = from this second on every C2, C4 and C6 is nonsense
static std::vector<Sweep> play(double minutes, double messAfter = 1e9, uint32_t onAt = 6000) {
  std::vector<Sweep> file;
  static adaptive::Runner &r = *new adaptive::Runner;
  r.setup(h.base.setup, h.cfg);
  uint32_t ms = 1000;
  const uint32_t zero = onAt - ms;  // since power on = ms + zero
  for (int id = 0;; id++) {
    const bool last = (ms + zero - onAt) / 60000.0 >= minutes;
    r.start(id, 1, ms + zero, ms, 0, last);
    uint32_t seq = 1;
    while (r.running()) {
      if (r.wantsNote()) {
        const float hint[2] = {0, 0};
        float v[2];
        const double t = (ms + zero) / 1000.0;
        abtest::Climate c;
        c.rawC = c.filteredC = room(t), c.rh = 40, c.rate = (room(t) - room(std::max(0.0, t - 60)));
        const int key = r.key();
        r.prepare(c, ms, hint, v);
        const uint16_t dac[2] = {1, 1};
        const bool clip[2] = {false, false};
        const uint32_t s[2] = {seq, seq};
        r.began(s, dac, clip, ms);
        double hz[2];
        for (int o = 0; o < 2; o++) {
          double ct = wrong(o, 60 + v[o] * 12, t + 1) + v[o] * 1200 + 0.05 * rnd();
          if (t > messAfter && adaptive::isReference(key)) ct += 80 * rnd();
          hz[o] = 261.6255653 * std::pow(2.0, ct / 1200);
        }
        double centre[2] = {0, 0};
        bool on[2] = {false, false};
        uint32_t from[2] = {0, 0};
        for (; !r.wantsNote() && r.running();) {
          ms += 25;
          for (int o = 0; o < 2; o++) {
            r.rough(o, seq + 10, true, hz[o], 2);
            if (r.wantsMeter(o, ms, centre[o])) on[o] = true, from[o] = ms;
            if (on[o]) {
              tonemeter::Point p{};
              p.t = (ms - from[o]) / 1000.0;
              p.turns = (hz[o] - centre[o]) * p.t;
              p.level = 0.3f;
              r.add(o, p, ms);
            }
          }
          if (r.tick(ms)) file.push_back(r.sweep());
        }
        seq += 20;
      }
    }
    if (last) return file;
  }
}
static Results &run(const std::vector<Sweep> &f, const Profile p[2], bool own, bool warm) {
  Results &r = *new Results;
  r.clear();
  for (int o = 0; o < 2; o++) {
    static Simulator &s = *new Simulator;
    s.begin(&h, o, p[o], own, warm);
    for (const Sweep &w : f) s.sweep(w, &r, [](const Place &, const Errors &) {});
  }
  return r;
}

int main() {
  thermal::builtin(h.base.setup.cal);
  h.base.setup.opt.exact = true, h.beganOnMs = 6000;
  srand(1);
  const std::vector<Sweep> file = play(95);
  printf("%d records\n", (int)file.size());
  Profile p[2];
  for (int o = 0; o < 2; o++) {
    p[o] = models::blank(h.base.setup, o, false);
    p[o].pitchCt = V[o].pitch, p[o].scaleCt = V[o].scale;
    p[o].warmPitchCt = V[o].wp, p[o].warmPitchS = V[o].wpS, p[o].warmScaleCt = V[o].ws, p[o].warmScaleS = V[o].wsS;
    p[o].coldStarts = 2;
    models::seal(p[o]);
  }
  const Results &a = run(file, p, true, true);
  for (int o = 0; o < 2; o++) {
    auto rms = [&](int per, int k) { return a.cell[o][per][k].rms(); };
    printf("VCO %d, from 60 min | after it (88 keys)\n", o + 1);
    for (int k = 0; k < PLANS; k++) printf("  %-45s %7.2f %7.2f | whole test %7.2f\n", PLAN[k].name, rms(adaptive::M60, k), rms(adaptive::KEYS88, k), rms(0, k));
    const double c = std::sqrt(a.diff[o][0] / a.diffs[o]), d = std::sqrt(a.diff[o][1] / a.diffs[o]);
    printf("  calculated against measured: %.2f and %.2f ct\n", c, d);
    CHECK(c < 1 && d < 1);  // (the pitch moves between the raw note and the others)
    // Nothing measured after minute 10: the temperature alone is not enough, a good profile is
    CHECK(rms(adaptive::M60, 4) > 5 && rms(adaptive::M60, 11) < 0.3 && rms(adaptive::KEYS88, 9) < 0.5);
    CHECK(rms(adaptive::M60, 3) > rms(adaptive::M60, 4) && rms(adaptive::M60, 4) > rms(adaptive::M60, 6));
    CHECK(rms(0, 16) < rms(0, 18) && rms(0, 18) < rms(0, 20) && rms(0, 20) < rms(0, 22));  // scale: often is better
    CHECK(rms(0, 16) < rms(0, 23) && rms(0, 23) < rms(0, 25) && rms(0, 25) < rms(0, 27));  // and C4 even more
    CHECK(a.cell[o][adaptive::KEYS88][16].n >= 84);
  }
  // No profile, or one that may not be used here: those plans stay empty, the others don't
  const Results &b = run(file, p, false, true), &c = run(file, p, true, false);
  for (int k = 0; k < PLANS; k++) CHECK(!!b.cell[0][0][k].n == !PLAN[k].warm && !!c.cell[1][0][k].n == !PLAN[k].warm);
  // Never looks ahead: nonsense in the references after minute 32 changes nothing for a plan that stopped before
  {
    srand(1);
    const std::vector<Sweep> mess = play(50, 32 * 60);
    srand(1);
    const std::vector<Sweep> fine = play(50);
    std::vector<double> e[2];
    double cont = 0;
    for (int m = 0; m < 2; m++) {
      static Simulator &s = *new Simulator;
      s.begin(&h, 0, p[0], true, true);
      for (const Sweep &w : m ? mess : fine)
        s.sweep(w, nullptr, [&](const Place &q, const Errors &x) {
          if (adaptive::isReference(q.key) || w.last) return;
          for (int k : {2, 3, 4, 5, 6, 9, 10, 11, 12, 13}) e[m].push_back(x.e[k]);
          if (m && w.sinceOnMs > 34 * 60000) cont = std::max(cont, std::fabs(x.e[16]));
        });
    }
    double most = 0;
    CHECK(e[0].size() == e[1].size() && !e[0].empty());
    for (size_t i = 0; i < std::min(e[0].size(), e[1].size()); i++)
      if (std::isfinite(e[0][i]) || std::isfinite(e[1][i])) most = std::max(most, std::fabs(e[0][i] - e[1][i]));
    printf("nonsense later on: %.2f ct difference for those that stopped, up to %.0f ct for the one that goes on\n", most, cont);
    CHECK(most < 0.5 && cont > 20);  // (0.5: the noise and the times are not the same any more)
  }
  // A profile that learned from this test may not be scored on it
  p[0].train[2] = 77;
  CHECK(models::sawTest(p[0], 77) && !models::sawTest(p[0], 78));
  memset(p[0].train, 0, sizeof p[0].train), p[0].learnedAt = 100;
  CHECK(models::sawTest(p[0], 77) && !models::sawTest(p[0], 101));  // not known: only for tests that came later
  p[0].coldStarts = 1;
  CHECK(!models::enoughColdStarts(p[0]) && models::enoughColdStarts(models::blank(h.base.setup, 0, false)));
  p[0].coldCheck = 1;
  CHECK(models::enoughColdStarts(p[0]));
  // CSV
  const std::string head = csvHead();
  static Simulator &s = *new Simulator;
  s.begin(&h, 1, p[1], true, true);
  char line[CSV_LINE];
  s.sweep(file[3], nullptr, [&](const Place &q, const Errors &x) { csvLine(line, sizeof line, 5, file[3], (int)(&q - file[3].place), 1, x, models::idOf(p[1]), true); });
  printf("%s", line);
  CHECK(std::count(head.begin(), head.end(), ',') == std::count(line, line + strlen(line), ',') && line[strlen(line) - 1] == '\n');
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
