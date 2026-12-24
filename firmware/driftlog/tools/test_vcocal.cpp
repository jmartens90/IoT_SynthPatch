// PC test for vcocal.h:
//   g++ -std=c++17 -Iinclude tools/test_vcocal.cpp -o test_vcocal && ./test_vcocal
// Simulates oscillators with known faults and checks the diagnosis.
#include <cstdio>
#include <random>

#include "vcocal.h"

static std::mt19937 rng(1);

// One sweep of a simulated VCO. scaleCt = main scale error per octave, hfCt = extra error
// that grows with the square of the octave (high-frequency droop or rise), noiseCt = reading noise.
static VcoCal::Verdict sweep(VcoCal &c, double scaleCt, double hfCt, double noiseCt, double f0 = 65.4,
                             double fmJitterAt = -1, bool noSignalAt3 = false) {
  std::normal_distribution<double> nd(0, 1);
  for (int k = 0; k <= c.span(); k++) {
    c.beginPoint();
    for (int r = 0; r < 6; r++) {
      double ct = k * (1200 + scaleCt) + hfCt * k * k / (c.span() * c.span()) + noiseCt * nd(rng);
      if (k == fmJitterAt) ct += 40 * nd(rng);  // an LFO on FM
      bool valid = !(noSignalAt3 && k == 3);
      c.addReading(valid, f0 * std::pow(2.0, ct / 1200));
    }
    c.endPoint(k);
  }
  return c.analyse();
}

int main() {
  int fails = 0;
  auto check = [&](bool ok, const char *what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
  };
  using V = VcoCal::Verdict;

  VcoCal c;
  c.reset(5);
  sweep(c, 0, 0, 0.3);
  check(sweep(c, 0, 0, 0.3) == V::Ok, "perfect VCO -> TRACKING OK");
  check(std::fabs(c.scale()) < 0.5, "scale ~0");

  c.reset(5);
  sweep(c, 6, 0, 0.3);
  check(sweep(c, 6, 0, 0.3) == V::ScaleWide, "+6 ct/oct -> SCALE TOO WIDE");
  check(std::fabs(c.scale() - 6) < 0.7, "scale reads +6");

  c.reset(5);
  sweep(c, -5, 0, 0.3);
  check(sweep(c, -5, 0, 0.3) == V::ScaleNarrow, "-5 ct/oct -> SCALE TOO NARROW");

  c.reset(5);
  sweep(c, 0, -25, 0.3);
  check(sweep(c, 0, -25, 0.3) == V::HfFlat, "top bends flat -> HF: TOP FLAT");
  check(c.hf() < -8, "hf residual clearly negative");

  c.reset(5);
  sweep(c, 0, 25, 0.3);
  check(sweep(c, 0, 25, 0.3) == V::HfSharp, "top bends sharp -> HF: TOP SHARP");

  c.reset(5);
  check(sweep(c, 0, 0, 0.3, 65.4, 2) == V::Invalid && c.badPoint() == 2, "FM on point 2 -> INVALID (point 2)");
  c.reset(5);
  check(sweep(c, 0, 0, 0.3, 65.4, -1, true) == V::Invalid && c.badPoint() == 3, "no signal at point 3 -> INVALID");

  // Hysteresis: a single different sweep does not change what is shown
  c.reset(3);
  sweep(c, 6, 0, 0.2);
  sweep(c, 6, 0, 0.2);
  check(c.verdict() == V::ScaleWide, "wide shown");
  check(sweep(c, 0, 0, 0.2) == V::ScaleWide, "one OK sweep: still shows WIDE");
  check(sweep(c, 0, 0, 0.2) == V::Ok, "second OK sweep: now OK");

  // v3.32: a point at the end of the DAC's range
  c.reset(3);
  sweep(c, 0, 0, 0.2);
  c.endPoint(3, true);
  check(c.analyse() == V::Invalid && c.badPoint() == 3, "a point at the voltage limit is never used");

  // Not tuned to a note: still works
  c.reset(4);
  sweep(c, 4, 0, 0.3, 71.3);
  check(sweep(c, 4, 0, 0.3, 71.3) == V::ScaleWide, "detuned start (71.3 Hz) still measures scale");
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails;
}
