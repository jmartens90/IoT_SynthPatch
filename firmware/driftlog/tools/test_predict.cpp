// PC test for the prediction of the warm-up: g++ -std=c++17 -O2 -Iinclude tools/test_predict.cpp && ./a.out
// The oscillators are a small heat model here: a chip that warms up fast, on a board that does it slowly. That is none of
// the formulas in predict.h, so this also shows whether those can follow something that is not exactly like them.
#include "predict.h"

#include <cstdlib>

using namespace predict;
static int bad = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(printf("FAILED line %d: %s\n", __LINE__, #x), bad++))
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }
static adaptive::Head &h = *new adaptive::Head();

struct Vco {
  float pitch, scale;             // ct per degree of the room
  float chip, board;              // degrees that they get warmer than the room, seconds
  float chipS, boardS;
  float pitchIn, scaleIn;         // ct per degree inside
};
static const Vco V[2] = {{12, -3.9f, 5, 9, 200, 1100, 11, -1.6f}, {13, -3.5f, 6, 8, 260, 1300, 11.5f, -1.55f}};
struct Night {  // one start
  float roomC, rise, off;  // rise = how much the sensor warms up in the rack. off = seconds without power
  float knob;              // ct: somebody turned the tuning
};
// How much colder than when it is warm, as a part: 1 = all the way
static double cold(float off, float s, double t) { return (1 - std::exp(-off / (1.4 * s))) * std::exp(-t / s); }
static float room(const Night &n, double t) { return n.roomC - n.rise * (float)cold(n.off, 1800, t); }
static double wrong(const Night &n, int o, float key, double t) {
  const Vco &v = V[o];
  const double in = -v.chip * cold(n.off, v.chipS, t) - v.board * cold(n.off, v.boardS, t), dT = room(n, t) - 23.5;
  return models::shape(h.base.setup.cal.osc[o], key, NAN, 0) + n.knob + v.pitch * dT + v.pitchIn * in + (v.scale * dT + v.scaleIn * in) * (key - 60) / 12;
}
// Plays a test with the real Runner. messAfter = from this second on every C4, C2 and C6 is nonsense
static std::vector<adaptive::Sweep> play(const Night &n, double minutes, double messAfter = 1e9) {
  std::vector<adaptive::Sweep> file;
  static adaptive::Runner &r = *new adaptive::Runner;
  r.setup(h.base.setup, h.cfg);
  uint32_t ms = 1000;
  const uint32_t zero = 5000;
  for (int id = 0;; id++) {
    const bool last = ms / 60000.0 >= minutes;
    r.start(id, 1, ms + zero, ms, 0, last);
    uint32_t seq = 1;
    while (r.running()) {
      if (!r.wantsNote()) continue;
      const float hint[2] = {0, 0};
      float v[2];
      const double t = (ms + zero) / 1000.0;
      abtest::Climate c;
      c.rawC = c.filteredC = room(n, t), c.rh = 40, c.rate = room(n, t) - room(n, std::max(0.0, t - 60));
      const int key = r.key();
      r.prepare(c, ms, hint, v);
      const uint16_t dac[2] = {1, 1};
      const bool clip[2] = {false, false};
      const uint32_t s[2] = {seq, seq};
      r.began(s, dac, clip, ms);
      double hz[2], centre[2] = {0, 0};
      for (int o = 0; o < 2; o++) {
        double ct = wrong(n, o, 60 + v[o] * 12, t + 1) + v[o] * 1200 + 0.1 * rnd();
        if (t > messAfter && adaptive::isReference(key)) ct += 80 * rnd();
        hz[o] = 261.6255653 * std::pow(2.0, ct / 1200);
      }
      bool on[2] = {false, false};
      uint32_t from[2] = {0, 0};
      while (!r.wantsNote() && r.running()) {
        ms += 25;
        for (int o = 0; o < 2; o++) {
          r.rough(o, seq + 10, true, hz[o], 2);
          if (r.wantsMeter(o, ms, centre[o])) on[o] = true, from[o] = ms;
          if (!on[o]) continue;
          tonemeter::Point p{};
          p.t = (ms - from[o]) / 1000.0, p.turns = (hz[o] - centre[o]) * p.t, p.level = 0.3f;
          r.add(o, p, ms);
        }
        if (r.tick(ms)) file.push_back(r.sweep());
      }
      seq += 20;
    }
    if (last) return file;
  }
}
static Track *trackOf(const std::vector<adaptive::Sweep> &f, uint32_t id) {
  Track *t = new Track();
  t->clear(), t->session = id, t->warm = 1;
  static Collector &c = *new Collector;
  c.begin(t);
  for (const adaptive::Sweep &w : f) {
    if (w.last) continue;
    for (int i = 0; i < w.n; i++)
      for (int o = 0; o < 2; o++) c.row(adaptsim::rowOf(w, i, o), w.place[i].rawC100 / 100.0f);
  }
  return t;
}
struct Said {
  adaptive::Tally t[STOPS][CHECKS], keys[STOPS][CHECKS];
};
static Said &replay(const std::vector<adaptive::Sweep> &f, int o, const Model &m, const Model *base, std::vector<double> *all = nullptr) {
  Said &s = *new Said;
  memset((void *)&s, 0, sizeof s);
  static Replay &r = *new Replay;
  r.begin(&h, o, &m, base, true);
  for (const adaptive::Sweep &w : f)
    r.sweep(w, [&](int, const adaptive::Place &, const Errors &x) {
      for (int k = 0; k < STOPS; k++)
        for (int q = 0; q < CHECKS; q++) {
          if (x.after[k]) (w.last ? s.keys : s.t)[k][q].add(x.e[k][q]);
          if (all && !w.last && k < 5) all->push_back(x.e[k][q]);
        }
    });
  return s;
}

int main() {
  thermal::builtin(h.base.setup.cal);
  h.base.setup.opt.exact = true, h.beganOnMs = 6000;
  srand(3);
  // Like the five of 1 January: two nights, and breaks of 10 s, 10 min and half an hour. The tuning is never the same
  const Night N[5] = {{21, 4, 40000, 0}, {20.5f, 3.6f, 30000, -35}, {22.5f, 2, 10, 12}, {22.8f, 2.4f, 600, 60}, {23, 2.5f, 1802, -20}};
  std::vector<adaptive::Sweep> file[5];
  const Track *t[5];
  for (int i = 0; i < 5; i++) file[i] = play(N[i], 90), t[i] = trackOf(file[i], 100 + i);
  for (int i = 0; i < 5; i++) printf("test %d: octaves at the start %.2f / %.2f ct, %d points\n", i, t[i]->x[0], t[i]->x[1], t[i]->n[0]);
  CHECK(t[0]->x[0] > t[4]->x[0] && t[4]->x[0] > t[3]->x[0] && t[3]->x[0] > t[2]->x[0]);  // colder inside = more

  Fitter fit(t, 5, [] { return false; });
  double rms[KINDS] = {}, most[KINDS] = {};
  for (int held = 0; held < 5; held++)
    for (int o = 0; o < 2; o++) {
      printf("learned without test %d, VCO %d. Measuring stops at 0 / 10 / 30 min:\n", held, o + 1);
      Model base;
      CHECK(fit.fit(base, TEMPERATURE, o, 31 & ~(1 << held), 23.5f, 12));
      for (int k = 0; k < KINDS; k++) {
        Model m;
        CHECK(fit.fit(m, k, o, 31 & ~(1 << held), 23.5f, 12));
        const Said &s = replay(file[held], o, m, &base);
        printf("  %-18s %6.2f %6.2f %6.2f   88 keys after 10 min %6.2f   (now: %6.2f %6.2f %6.2f)\n", KIND_NAME[k], s.t[0][PREDICTED].rms(), s.t[2][PREDICTED].rms(),
               s.t[4][PREDICTED].rms(), s.keys[2][PREDICTED].rms(), s.t[0][NOW].rms(), s.t[2][NOW].rms(), s.t[4][NOW].rms());
        rms[k] += s.t[2][PREDICTED].sq, most[k] = std::max(most[k], (double)s.t[2][PREDICTED].max);
        if (k) CHECK(s.t[7][PREDICTED].rms() < 1.5);
        CHECK(s.t[0][NOW].n == s.t[0][PREDICTED].n && s.keys[2][PREDICTED].n >= 84);
      }
    }
  for (int k = 0; k < KINDS; k++) printf("%-18s together %.1f, max %.1f ct\n", KIND_NAME[k], std::sqrt(rms[k]), most[k]);
  // The kind is chosen without the test for the check, and then it must do well there
  auto rest = [] { return false; };
  Fitter fit2(t, 5, rest);
  static Predictor p;
  for (int o = 0; o < 2; o++) {
    float cost[SESSIONS + 1][KINDS];
    CHECK(costs(fit2, t, 5, o, 23.5f, 12, cost, p, rest));
    for (int held = 0; held < 5; held++) {
      const int k = simplest(cost[held]);
      Model m, base;
      fit2.fit(m, k, o, 31 & ~(1 << held), 23.5f, 12), base.refC = 23.5f, base.pitch.perC = 12;
      const Said &s = replay(file[held], o, m, &base);
      printf("VCO %d, test %d: %-16s after 10 min RMS %.2f, P95 %.1f, max %.1f, in 5 ct %.1f%% (now %.2f)\n", o + 1, held, KIND_NAME[k], s.t[2][PREDICTED].rms(),
             s.t[2][PREDICTED].p95(), s.t[2][PREDICTED].max, s.t[2][PREDICTED].within(2), s.t[2][NOW].rms());
      CHECK(k != TEMPERATURE);
      CHECK(s.t[2][PREDICTED].rms() < std::max(1.0f, s.t[2][NOW].rms()));
    }
  }
  // Two tests are too few to compare the kinds: then the double one, and no crash
  float few[SESSIONS + 1][KINDS];
  CHECK(costs(fit2, t, 2, 0, 23.5f, 12, few, p, rest));
  CHECK(simplest(few[0]) == DOUBLE);
  const float same[KINDS] = {20, 3, 1.05f, 1, 2, 0.95f, 0.95f};
  CHECK(simplest(same) == DOUBLE);

  // Nothing that is measured after the stop may change the prediction: the same start, with nonsense after minute 12
  {
    Model m;
    CHECK(fit2.fit(m, STATE, 0, 30, 23.5f, 12));
    srand(8);
    const auto good = play({21, 4, 40000, 0}, 30);
    srand(8);
    auto messy = good;
    for (auto &w : messy)
      for (int i = 0; i < w.n; i++)
        for (int o = 0; o < 2; o++)
          for (auto &way : w.place[i].p)
            if ((w.sinceOnMs + way[o].atMs) / 1000.0 > 700 && adaptive::isReference(w.place[i].key)) way[o].hz *= 1.03f;
    std::vector<double> a, b;
    static Replay r[2];
    const std::vector<adaptive::Sweep> *f[2] = {&good, &messy};
    for (int z = 0; z < 2; z++) {
      r[z].begin(&h, 0, &m, &m, true);
      for (const auto &w : *f[z])
        r[z].sweep(w, [&](int i, const adaptive::Place &q, const Errors &x) {
          if (!adaptive::isReference(q.key))
            for (int s = 0; s < 3; s++) (z ? b : a).push_back(x.e[s][PREDICTED]);
        });
    }
    CHECK(a.size() == b.size() && a.size() > 400);
    double most = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); i++)
      if (std::isfinite(a[i])) most = std::max(most, std::fabs(a[i] - b[i]));
    printf("nonsense after the stop changes the prediction by %.6f ct\n", most);
    CHECK(most < 1e-6);
    // The power goes off in the middle: everything after that is left out
    auto cut = good;
    for (size_t i = cut.size() / 2; i < cut.size(); i++) cut[i].sinceOnMs -= cut[cut.size() / 2].sinceOnMs - 5000;
    const Track *half = trackOf(cut, 9);
    CHECK(half->n[0] < t[0]->n[0] / 2 && half->p[0][half->n[0] - 1].on > 500);
    r[0].begin(&h, 0, &m, &m, true);
    int notes = 0;
    for (const auto &w : cut) r[0].sweep(w, [&](int, const adaptive::Place &, const Errors &) { notes++; });
    CHECK(r[0].over() && notes < (int)a.size() / 3);
    // The tuning knob turned 300 ct: the same prediction
    const auto turned = play({21, 4, 40000, 300}, 30);
    const Said &s1 = replay(good, 0, m, &m), &s2 = replay(turned, 0, m, &m);
    CHECK(std::fabs(s1.t[0][PREDICTED].rms() - s2.t[0][PREDICTED].rms()) < 0.3);
    // A file line
    char line[CSV_LINE];
    r[0].begin(&h, 0, &m, &m, true);
    int commas = -1, heads = 0;
    for (char c : csvHead()) heads += c == ',';
    r[0].sweep(good[1], [&](int i, const adaptive::Place &, const Errors &x) {
      const int len = csvLine(line, sizeof line, 1798758536, good[1], i, 0, x, KIND_NAME[2], 22.3f);
      commas = 0;
      for (int c = 0; c < len; c++) commas += line[c] == ',';
    });
    CHECK(commas == heads);
  }
  // A long test: the track keeps half of it, both sorts
  {
    Track *x = new Track();
    x->clear();
    for (int i = 0; i < 5000; i++) x->add(0, {(float)i, 20, 1, (uint8_t)(i % 6 == 0)});
    int sc = 0;
    for (int i = 0; i < x->n[0]; i++) sc += x->p[0][i].scale;
    CHECK(x->n[0] <= Track::ROOM && x->p[0][x->n[0] - 1].on > 4990 && sc > x->n[0] / 12);
  }
  // Ct per degree of the room comes from a test where it was warm already. Without one: not known
  {
    CHECK(std::isnan(fit2.perDegree(0)));
    Track *calm = new Track(), *flat = new Track();
    calm->clear(), flat->clear();
    Collector col;
    col.begin(calm, true);  // it used another table: only C4 counts
    for (int i = 0; i < 400; i++) {
      models::Row q;
      const float c = 22 + 2 * std::sin(i / 40.0f);
      for (int key : {60, 36, 84}) q.t = 1.798e9 + i * 300 + key, q.key = key, q.raw = 12.5 * (c - 23.5) + 300 + 0.2 * rnd(), q.comp = 5, q.refCt = 0, col.row(q, c);
      flat->add(0, {i * 300.0f, 22, 1, 0});
    }
    bool none = true;
    for (int i = 0; i < calm->n[0]; i++) none = none && !calm->p[0][i].scale;
    CHECK(none && calm->n[0] == 400 && calm->p[0][1].on - calm->p[0][0].on == 300);
    const Track *one[1] = {calm}, *still[1] = {flat};
    Fitter a(one, 1, rest), b(still, 1, rest);
    printf("%.2f ct per degree\n", a.perDegree(0));
    CHECK(std::fabs(a.perDegree(0) - 12.5f) < 0.3f && std::isnan(b.perDegree(0)));
  }
  // v3.72 Equilibrium: the tuning stays the same, and it may not be fooled when somebody does turn the knob
  {
    const Night E[6] = {{21, 4, 40000, 50}, {20.5f, 3.6f, 30000, 50}, {22.5f, 2, 10, 50}, {22.8f, 2.4f, 600, 50}, {23, 2.5f, 1802, 50}, {21.5f, 3.8f, 35000, 50}};
    std::vector<adaptive::Sweep> f[6];
    const Track *e[6];
    for (int i = 0; i < 6; i++) f[i] = play(E[i], 90), e[i] = trackOf(f[i], 200 + i);
    Fitter q(e, 6, rest);
    for (int o = 0; o < 2; o++) {
      Model m;
      CHECK(!q.fit(m, EQUILIBRIUM, o, 31, 23.5f, NAN));  // it must know ct per degree
      CHECK(!q.fit(m, EQUILIBRIUM, o, 1, 23.5f, 12));    // and one test is not enough
      CHECK(q.fit(m, EQUILIBRIUM, o, 31, 23.5f, 12 + o));
      for (int k = 0; k < 2; k++)
        for (int c = 0; c < CUTS; c++) CHECK(m.left[k][c][0] > 65000 && m.left[k][c][6] < 62000 && leftOver(m, k, c, 1e6f) == m.left[k][c][KNOTS - 1] / 65535.0f);
      CHECK(std::fabs(leftOver(m, false, 2, 450 + 75) * 65535 - (m.left[0][2][7] + m.left[0][2][8]) / 2.0f) < 1);
      const Said &s = replay(f[5], o, m, &m);
      auto knobbed = E[5];
      knobbed.knob = 90;
      const Said &z = replay(play(knobbed, 90), o, m, &m);
      printf("Equilibrium, VCO %d: stop at 10 min RMS %.2f max %.1f, 30 min %.2f. Knob turned 40 ct: %.2f and %.2f\n", o + 1, s.t[2][PREDICTED].rms(), s.t[2][PREDICTED].max,
             s.t[4][PREDICTED].rms(), z.t[2][PREDICTED].rms(), z.t[4][PREDICTED].rms());
      CHECK(s.t[2][PREDICTED].rms() < 2 && s.t[2][PREDICTED].within(2) > 99 && s.t[4][PREDICTED].rms() < 1.5);
      CHECK(z.t[2][PREDICTED].rms() < 6 && z.t[4][PREDICTED].rms() < 2);
    }
    CHECK(cutOf(0) == 0 && cutOf(100) == 0 && cutOf(590) == 2 && cutOf(9999) == CUTS - 1);
  }
  CHECK(goal(1.9f, 4.9f, 99.5f).all() && !goal(1.9f, 5.1f, 99.5f).all());
  CHECK(rms[DOUBLE] < rms[TEMPERATURE] / 5 && rms[COMBINED] < rms[TEMPERATURE] / 5);
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
