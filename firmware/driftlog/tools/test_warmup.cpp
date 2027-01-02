// PC test for the warm-up test: g++ -std=c++17 -Iinclude tools/test_warmup.cpp && ./a.out
// Two oscillators of real sound that were just switched on.
#include "bootlog.h"
#include "warmup.h"

#include <cstdlib>
#include <string>

using namespace warmup;
static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }

static Runner &r = *new Runner;
static thermal::Cal truth;
static int64_t at = 0;  // samples since power on
static double shiftAt(int o, double s) { return (o ? -50 : 38) * std::exp(-s / 400); }
static double scaleAt(int o, double s) { return (o ? 2.5 : -1.5) * std::exp(-s / 600); }
static bool on[2] = {true, true};
static double sweep(uint32_t id) {
  static tonemeter::Meter meter[2];
  static double ph[2] = {0, 0}, f[2] = {261, 261};
  static uint32_t seq = 100;
  float v[2] = {0, 0};
  int quarter = 0;
  const int64_t t0 = at;
  auto now = [] { return 5000 + (uint32_t)(at / 48); };  // (millis is not the time since power on)
  r.start(id, 7, (uint32_t)(at / 48), now(), 0, 0);
  for (int guard = 0; guard < 90000; guard++) {
    const uint32_t ms = now();
    if (r.wantsNote()) {
      const float hint[2] = {(float)f[0], (float)f[1]};
      abtest::Climate c;
      c.rawC = c.filteredC = 21, c.rh = 45, c.rate = 0.05f;
      r.prepare(c, ms, hint, v);
      const uint16_t dac[2] = {1, 2};
      const bool clip[2] = {false, false};
      const uint32_t s[2] = {seq, seq};
      r.began(s, dac, clip, ms);
    }
    for (int o = 0; o < 2; o++) {
      double hz;
      if (r.wantsMeter(o, ms, hz)) meter[o].start(hz, 48000);
      const double s = at / 48000.0;
      const double wrong = thermal::correct(truth, {}, o, v[o] * 12 + 60, 21, 0).predicted() + shiftAt(o, s) + scaleAt(o, s) * v[o];
      f[o] = 261.6255653 * std::pow(2.0, v[o] + wrong / 1200);
      for (int i = 0; i < 256; i++) {
        ph[o] += f[o] / 48000, ph[o] -= (int)ph[o];
        const float x = (float)((on[o] ? (ph[o] < 0.5 ? 0.3 : -0.3) : 0) + 0.002 * rnd());
        tonemeter::Point p;
        if (meter[o].on() && meter[o].add(x, p) && r.listening(o)) r.add(o, p, ms);
      }
    }
    at += 256;
    if ((quarter += 256) >= 12000) {
      quarter -= 12000, seq++;
      for (int o = 0; o < 2; o++) r.rough(o, seq, on[o], (float)f[o], on[o] ? 2 : 0);
    }
    if (r.tick(now())) return (at - t0) / 48000.0;
  }
  CHECK(!"it never ended");
  return 0;
}

int main() {
  thermal::builtin(truth);
  Head &h = *new Head();
  h.setup.cal = truth, h.setup.opt.exact = true;
  snprintf(h.fw, sizeof h.fw, "test");
  h.start.bootId = 7, h.start.powerOn = 1, h.start.tempC = 20.5f, h.start.prevC = 23, h.start.prevUnix = 1798600000;
  r.setup(h.setup);
  at = 6 * 48000;  // the module needs a few seconds to start
  for (int i = 0; i < 4; i++) {
    const double from = at / 48000.0, took = sweep(i);
    const Sweep &w = r.sweep();
    if (!i) printf("one sweep takes %.0f s\n", took);
    CHECK(took < 55);
    for (int o = 0; o < 2; o++) {
      const Result a = result(w, o, truth);
      const double mid = from + took / 2, cold = truth.osc[o].scale * (21 - truth.osc[o].refTemp);  // (raw: also what the temperature does)
      if (i % 3 == 0) printf("  %3.0f s VCO %d: C4 %+.2f (%+.2f), scale %+.2f (%+.2f), compensated %.2f ct\n", mid, o + 1, a.c4[0], shiftAt(o, mid), a.scale, scaleAt(o, mid) + cold, a.rms);
      CHECK(a.good == PLACES && !a.bad);
      CHECK(near(a.c4[RAW], shiftAt(o, mid), 0.4) && near(a.scale, scaleAt(o, mid) + cold, 0.2));
      // What is left is the warming up since the last C4, and the scale. So never perfect, but much better than raw
      CHECK(a.rms < 8 && std::fabs(a.c4[COMP]) < std::fabs(a.c4[RAW]) / 3);
      // the time of a measurement: since power on
      CHECK(near((w.sinceOnMs + w.place[0].p[RAW][o].atMs) / 1000.0, from + 1, 0.8));
    }
    CHECK(!!(w.place[2].flags & abtest::flag::COMP_FIRST) == (i % 2) && !(w.place[4].flags & abtest::flag::COMP_FIRST));
    // A correction never uses the measurement it corrects: the C4 is older than the note
    for (int s = 1; s < PLACES; s++) CHECK(w.place[s].refAgeMs[0] > 1000);
    char line[CSV_LINE];
    for (const char *t : {CSV_HEAD, (const char *)line}) {
      const int n = t == line ? csvLine(line, sizeof line, 5, h, w, i ? 1798610000 : 0, 3, 1, 12.5f) : (int)strlen(t);
      CHECK(n < CSV_LINE && t[strlen(t) - 1] == '\n' && std::count(t, t + strlen(t), ',') == CSV_COLS - 1);
    }
    if (i == 1) printf("%s", line);
    if (i == 1) CHECK(strstr(line, ",10000,") && strstr(line, "COLD_START"));
    if (i == 0) CHECK(strstr(line, "UNKNOWN"));
  }
  // One oscillator not plugged in: the other one still counts. Stopped halfway: marked
  on[1] = false;
  const double took = sweep(9);
  CHECK(took < 80 && result(r.sweep(), 0, truth).good == PLACES && result(r.sweep(), 1, truth).good == 0 && std::isnan(result(r.sweep(), 1, truth).scale));
  r.start(10, 7, 0, 0, 0, 0);
  CHECK(!r.cut(100) && !r.running());

  // How it started
  using startup::State;
  startup::Info s;
  CHECK(startup::kind(s) == State::WarmRestart && s.offS() == 0);  // only the firmware restarted
  s.powerOn = 1;
  CHECK(startup::kind(s) == State::Unknown);  // no clock, or nothing saved: not guessed
  s.prevUnix = 1000000, s.onUnix = 1000000 + 7200;
  CHECK(startup::kind(s) == State::ColdStart && s.offS() == 7200);
  s.onUnix = 1000000 + 90;
  CHECK(startup::kind(s) == State::WarmRestart);
  s.onUnix = 999990;  // the clock was wrong
  CHECK(startup::kind(s) == State::Unknown);
  CHECK(startup::now(s, 10, 0) == State::Unknown && startup::now(s, 600, 0) == State::WarmingUp && startup::now(s, 5000, 0.01f) == State::Stable);
  CHECK(startup::now(s, 5000, 0.1f) == State::Heating && startup::now(s, 5000, -0.1f) == State::Cooling && startup::now(s, 5000, NAN) == State::Unknown);
  // v3.69 how sure is the time without power? Old tests keep their number
  startup::Info u;
  u.powerOn = 1, u.prevUnix = 1000000, u.onUnix = 1000000 + 676;
  CHECK(u.offS() == 676 && u.offMostS() == 676 && u.offLeastS() == 376);
  u.from = (uint8_t)startup::From::Card, u.gapS = 61, u.onUnix = 1000000 + 40;  // really 10 s, and the card was 30 s old
  CHECK(u.offLeastS() == 0 && u.offMostS() == 40 && u.offS() == 20);
  u.onUnix = 1000000 + 1830;  // really 1802 s
  CHECK(u.offLeastS() <= 1802 && u.offMostS() >= 1802 && u.offMostS() - u.offLeastS() == 61 && startup::kind(u) == State::ColdStart);
  u.offByHand(600);
  CHECK(u.offS() == 600 && u.offLeastS() == 600 && u.offMostS() == 600 && startup::kind(u) == State::WarmRestart);
  u.from = (uint8_t)startup::From::Lost;
  CHECK(u.offS() == startup::UNKNOWN_S && startup::kind(u) == State::Unknown);
  // Only the firmware restarted (also by a watchdog): the temperature at the power on is still known, and it is no cold start
  startup::Info again;
  again.bootId = 8, again.sinceOnMs = 60000, u.tempC = 16.1f;
  startup::keepFrom(again, u);
  CHECK(again.tempC == 16.1f && again.bootId == 8 && again.sinceOnMs == 60000 && again.offS() == 0 && startup::kind(again) == State::WarmRestart);
  // The list of starts
  bootlog::Entry e;
  e.bootId = 41, e.reason = 6, e.haveBefore = 1, e.depth = 1, e.bt[0] = 0x4037c5ba;
  strcpy(e.before.job, "Comparing, round 5"), strcpy(e.task, "models"), strcpy(e.build, "de01ae36fdc");
  const std::string said = bootlog::text(e);
  CHECK(said.find("start 41: watchdog (a task kept core 0 busy)") == 0 && said.find("busy with: Comparing, round 5") != std::string::npos);
  CHECK(said.find("task models, build de01ae36fdc: 0x4037c5ba") != std::string::npos);
  Config c;
  c.durationS = 1, c.intervalS = 0;
  CHECK(checked(c).durationS == 300 && checked(c).intervalS == 10);
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
