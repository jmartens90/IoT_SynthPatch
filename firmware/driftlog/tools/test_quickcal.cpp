// PC test for Quick Cal: g++ -std=c++17 -Iinclude tools/test_quickcal.cpp && ./a.out
// Two oscillators of real sound whose SCALE screw was turned after the table was made.
#include "quickcal.h"

#include <cstdlib>

using namespace quickcal;
static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }

static Runner &r = *new Runner;
struct World {
  double screw[2] = {5.03, 6.03}, shift[2] = {40, -250}, bend = 0, driftPerS = 0.02;
  double tempC = 21;
  bool on[2] = {true, true};
};
static int64_t at = 0;
static double seconds = 0;
static void run(const World &w) {
  static tonemeter::Meter meter[2];
  static double ph[2] = {0, 0};
  static uint32_t seq = 100;
  static thermal::Cal truth;
  thermal::builtin(truth);
  double f[2] = {261.6 * std::pow(2, w.shift[0] / 1200), 261.6 * std::pow(2, w.shift[1] / 1200)};
  float v[2] = {0, 0};
  int quarter = 0;
  const int64_t t0 = at;
  r.start(1000 + (uint32_t)(at / 48));
  for (int guard = 0; guard < 90000; guard++) {
    const uint32_t ms = 1000 + (uint32_t)(at / 48);
    if (r.wantsNote()) {
      const float hint[2] = {(float)f[0], (float)f[1]};
      r.prepare((float)w.tempC, hint, v);
      const uint16_t dac[2] = {0, 0};
      const bool clip[2] = {false, false};
      const uint32_t s[2] = {seq, seq};
      r.began(s, dac, clip, ms);
    }
    for (int o = 0; o < 2; o++) {
      double hz;
      if (r.wantsMeter(o, ms, hz)) meter[o].start(hz, 48000);
      // the oscillator: at `k` keys it is as wrong as the table says, plus what the screw does
      const float k = v[o] * 12 + 60;
      const double wrong = thermal::correct(truth, {}, o, k, (float)w.tempC, 0).predicted() + w.screw[o] * v[o] + w.bend * v[o] * v[o];
      f[o] = 261.6255653 * std::pow(2.0, v[o] + (wrong + w.shift[o] + w.driftPerS * (at - t0) / 48000.0) / 1200);
      for (int i = 0; i < 256; i++) {
        ph[o] += f[o] / 48000, ph[o] -= (int)ph[o];
        const float x = (float)((w.on[o] ? (ph[o] < 0.5 ? 0.3 : -0.3) : 0) + 0.002 * rnd());
        tonemeter::Point p;
        if (meter[o].on() && meter[o].add(x, p) && r.listening(o)) r.add(o, p, ms);
      }
    }
    at += 256;
    if ((quarter += 256) >= 12000) {
      quarter -= 12000, seq++;
      for (int o = 0; o < 2; o++) r.rough(o, seq, w.on[o], (float)f[o], w.on[o] ? 2 : 0);
    }
    if (r.tick(1000 + (uint32_t)(at / 48))) {
      seconds = (at - t0) / 48000.0;
      return;
    }
  }
  CHECK(!"it never ended");
}

int main() {
  thermal::builtin(r.model.cal);
  r.model.opt.exact = true;
  r.model.trim[0] = r.model.trim[1] = 0;
  World w;
  // The screws of 29 December: it must find what the 88-key test found
  run(w);
  for (int o = 0; o < 2; o++) {
    const Result &a = r.result(o);
    printf("VCO %d: slope %+.3f, suggested %+.2f, rms %.2f -> %.2f (%s), %.0f s\n", o + 1, a.slope, a.suggested, a.rms, a.predicted, text(a.verdict), seconds);
    CHECK(a.verdict == Verdict::Adjust && near(a.slope, w.screw[o], 0.1) && near(a.suggested, -w.screw[o], 0.1) && a.rms > 7 && a.predicted < 0.5);
    r.model.trim[o] = (float)a.suggested;
  }
  CHECK(near(r.result(0).c4, 40, 2) && near(r.result(1).c4, -250, 2) && seconds < 75);
  // Applied: now it is really good, and it doesn't walk away
  run(w);
  for (int o = 0; o < 2; o++) CHECK(r.result(o).verdict == Verdict::Good && r.result(o).rms < 0.5 && near(r.result(o).suggested, r.model.trim[o], 0.15));
  // Turned a lot (27 ct per octave), and the plain formula in use
  w.screw[0] = 27, w.screw[1] = -22, r.model.trim[0] = r.model.trim[1] = 0, r.model.opt.exact = false;
  run(w);
  for (int o = 0; o < 2; o++) CHECK(r.result(o).verdict == Verdict::Adjust && near(r.result(o).suggested, -w.screw[o], 0.8));
  // More than the trim can do; one oscillator not plugged in: the other one still counts
  w.screw[0] = 41, w.on[1] = false;
  run(w);
  CHECK(r.result(0).verdict == Verdict::TooFar && !r.result(0).usable() && r.result(1).verdict == Verdict::NoSignal);
  // Bent: a line can't repair it
  w = World();
  w.screw[0] = w.screw[1] = 1, w.bend = 4;
  run(w);
  CHECK(r.result(0).verdict == Verdict::Curved && r.result(0).usable());

  // The maths on its own: one wild pass doesn't change the answer much, but is reported
  double y[PASSES][NOTES];
  for (int p = 0; p < PASSES; p++)
    for (int n = 0; n < NOTES; n++) y[p][n] = -4 * octavesOf(n);
  Result s = solve(y, 2);
  CHECK(near(s.slope, -4, 1e-9) && near(s.suggested, 6, 1e-9) && near(s.predicted, 0, 1e-9) && s.good == 6);
  y[1][5] += 30;
  s = solve(y, 2);
  CHECK(near(s.slope, -4, 1e-9) && s.verdict == Verdict::Shaky);
  y[1][5] = NAN;
  CHECK(solve(y, 2).verdict == Verdict::Adjust);
  for (auto &p : y) p[4] = p[5] = NAN;
  CHECK(solve(y, 2).verdict == Verdict::NoSignal);

  // Trim, other coefficient and reference temperature: worked into a new table it gives the same voltages
  static thermal::Cal c, b;
  thermal::builtin(c);
  thermal::Adjust a;
  a.trim[0] = -5.03f, a.trim[1] = 6.5f, a.coef[1] = -3, a.refTemp[1] = 21;
  b = c;
  thermal::bake(b, a);
  CHECK(!*thermal::check(b) && b.osc[0].refTemp == b.osc[1].refTemp);
  for (int o = 0; o < 2; o++)
    for (float k : {21.0f, 36.0f, 60.0f, 77.5f, 108.0f})
      for (float t : {15.0f, 23.5f, 26.0f})
        CHECK(near(thermal::correct(c, {}, o, k, t, 0, thermal::slopeOf(c, a, o)).total, thermal::correct(b, {}, o, k, t, 0).total, 2e-3));
  // + makes the octaves wider: more volts above C4, less below
  CHECK(thermal::correct(c, {}, 0, 84, 23.5f, 0, 3).total - thermal::correct(c, {}, 0, 84, 23.5f, 0).total > 5.99);
  CHECK(thermal::correct(c, {}, 0, 36, 23.5f, 0, 3).total - thermal::correct(c, {}, 0, 36, 23.5f, 0).total < -5.99);
  a.trim[0] = 99, a.refTemp[0] = -5, a.coef[0] = INFINITY;
  a.limit();
  CHECK(a.trim[0] == 30 && a.refTemp[0] == 5 && std::isnan(a.coef[0]) && a == a);
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
