// PC test of the multi-octave drift test:  g++ -std=c++17 -Iinclude tools/test_octdrift.cpp -o t && ./t
#include <ctime>
#include <string>

#include "octdrift.h"
using namespace octdrift;

static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double by = 0.02) { return std::fabs(a - b) < by; }

// Two made-up oscillators: a shift and an octave that is a little too wide
struct Osc {
  double shift = 0, perOct = 0;
  bool on = true;
  double noise = 0;
};
static Sweep play(Osc a, Osc b, uint32_t id = 0, int blip = -1, bool dead = false, uint32_t *took = nullptr) {
  Runner r;
  Osc osc[2] = {a, b};
  uint32_t ms = 1000, seq[2] = {100, 200};
  float v = 0, before = 0;
  int since = 9, blipped = 0;
  r.start(1797000000, id, ms, Config{}, 0);
  for (int guard = 0; guard < 100000; guard++) {
    if (r.wantsNote()) {
      before = v, v = voltsOf(r.step()), since = 0;
      const uint16_t dac[2] = {1, 2};
      const bool clip[2] = {false, false};
      r.began(seq, dac, clip, ms);
    }
    ms += 5;
    if (ms % 250 == 0 && !dead) {
      since++;
      for (int o = 0; o < 2; o++) {
        // The reading in which the voltage changed holds both notes; one more is still sliding
        const double at = since == 1 ? (v + before) / 2 : since == 2 ? v + 0.01 : v;
        double ct = osc[o].shift + osc[o].perOct * at + osc[o].noise * (since & 1 ? 1 : -1);
        if (r.step() == blip && o == 0 && since == 11 && !blipped) ct += 40, blipped = 1;
        r.add(o, ++seq[o], osc[o].on, 261.625565 * std::pow(2.0, at + ct / 1200), 2.0f, ms);
      }
    }
    if (r.tick(ms, 22.45f, 44.5f, true)) break;
  }
  CHECK(!r.running());
  if (took) *took = ms - 1000;
  return r.sweep();
}

int main() {
  CHECK(near(targetHz(1), 65.406391, 1e-5) && near(targetHz(6), 2093.004522, 1e-5));
  CHECK(voltsOf(1) == -2 && voltsOf(6) == 3 && voltsOf(0) == 0);

  uint32_t took;
  Sweep a = play({8.2, 0.26}, {-3, -0.1}, 0, -1, false, &took);
  CHECK(took > 25000 && took < 32000);  // under 4 s per note: 2 s settling, 1 s measuring
  CHECK(a.valid(0) && a.valid(1));
  for (int s = 0; s < STEPS; s++) CHECK(near(errorCents(a, 0, s), 8.2 + 0.26 * voltsOf(s)));  // nothing of the note before
  for (int k = 0; k < OCTAVES; k++) CHECK(near(octaveError(a, 0, k), 0.26) && near(octaveError(a, 1, k), -0.1));
  CHECK(near(spanError(a, 0), 1.3) && near(relativeCents(a, 0, 6), 0.78) && near(referenceChange(a, 0), 0));

  // drift from the first good sweep
  Baseline b;
  Sweep half = play({0, 0}, {0, 0, false});
  CHECK(half.valid(0) && !half.valid(1) && std::isnan(half.step[2].osc[1].hz));  // no signal is never 0 Hz
  CHECK(half.step[2].osc[1].flags & flag::NO_SIGNAL);
  b.add(half);
  CHECK(b.have[0] && !b.have[1]);
  b = Baseline();
  b.add(a);
  Sweep c = play({18.2, 0.46}, {-3, -0.1}, 7);
  b.add(c);
  CHECK(near(b.drift(c, 0, 0), 10) && near(b.tracking(c, 0, 6), 0.6) && near(b.span(c, 0), 1.0) && near(b.drift(c, 1, 3), 0));

  // one bad reading: measured again, then fine. Always noisy: kept and marked, and the test goes on
  Sweep d = play({0, 0}, {0, 0}, 0, 3);
  CHECK(d.valid(0) && d.step[3].osc[0].flags == flag::RETRIED && d.step[4].osc[0].flags == 0 && near(errorCents(d, 0, 3), 0));
  Sweep e = play({0, 0, true, 6}, {0, 0});
  CHECK(!e.valid(0) && e.valid(1) && e.step[1].osc[0].hz > 0 && e.step[1].osc[0].flags & flag::UNSTABLE);
  CHECK(e.step[1].osc[0].spreadC100 > 1100);
  Sweep f = play({0, 0}, {0, 0}, 0, -1, true);  // the frequency counter gives nothing at all
  CHECK(!f.valid(0) && !f.valid(1));
  CHECK(play({150, 0}, {0, 0}).step[0].osc[0].flags == flag::FAR);

  // CSV: as many columns as the header, empty and not 0 where nothing was measured
  auto commas = [](const std::string &s) { return std::count(s.begin(), s.end(), ','); };
  char line[400];
  for (const Sweep *w : {&a, &half, &e, &f})
    for (int o = 0; o < 2; o++) {
      for (int s = 0; s < STEPS; s++) {
        CHECK(rawLine(line, sizeof line, 1797000000, *w, b, s, o) < 300);
        CHECK(commas(line) == commas(RAW_HEAD) && std::string(line).back() == '\n');
      }
      CHECK(summaryLine(line, sizeof line, 1797000000, *w, b, o) < 300);
      CHECK(commas(line) == commas(SUMMARY_HEAD));
    }
  rawLine(line, sizeof line, 1797000000, half, b, 2, 1);
  CHECK(std::string(line).find(",130.812783,,,,,,,,") != std::string::npos);
  CHECK(std::string(line).find(",0,no_signal") != std::string::npos);
  rawLine(line, sizeof line, 1797000000, c, b, 6, 0);
  printf("%s", line);
  summaryLine(line, sizeof line, 1797000000, c, b, 0);
  printf("%s", line);

  // the schedule keeps to the clock
  Config cfg;
  CHECK(planned(cfg) == 288);
  int32_t last = -1;
  int n = 0;
  for (uint32_t t = 1000; t < 1000 + 90000; t++) {
    const int32_t k = due(1000, cfg, last, t);
    if (k < 0) continue;
    CHECK((t - 1000) % 300 == 0);
    last = k, n++;
    t += 25;  // it takes a while
  }
  CHECK(n == 288 && last == 287 && finished(1000, cfg, 1000 + 86400) && !finished(1000, cfg, 1000 + 86399));
  CHECK(due(1000, cfg, 3, 1000 + 300 * 9 + 40) == 9);  // off for a while: straight to the current one
  cfg.durationS = 0;
  CHECK(due(1000, cfg, 999, 1000 + 300 * 1000) == 1000 && !finished(1000, cfg, 99999999));
  CHECK(checked(Config{1, 0, 0}).intervalS == 60 && checked(Config{300, 9, 99999}).settleMs == 5000);

  printf(bad ? "octdrift: %d FAILED\n" : "octdrift: all tests passed\n", bad);
  return bad;
}
