// PC test for tempoclock.h and sequencer.h:
//   g++ -std=c++17 -Iinclude tools/test_clock.cpp -o test_clock && ./test_clock
#include <cmath>
#include <cassert>
#include <cstdio>

#include "sequencer.h"
#include "tempoclock.h"

int main() {
  int fails = 0;
  auto check = [&](bool ok, const char *what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) fails++;
  };

  // Internal: 120 BPM = 2 quarter notes a second = 48 ticks a second.
  TempoClock k;
  k.setBpm(120);
  uint32_t ms = 1;
  for (int i = 0; i < 1000; i++) k.tick(0.001f, ms++, true);
  check(k.pos() > 47.9 && k.pos() < 48.1, "internal 120 BPM: 48 ticks in 1 s");
  check(k.count(24) == 2 || k.count(24) == 1, "two quarter notes");

  {  // v3.60.1: the split position gives the same answers as the exact division, also after hours
    TempoClock x;
    x.setBpm(133);
    int off = 0;
    for (int i = 0; i < 400000; i++) {
      x.tick(i % 7 ? 0.001f : 0.049f, i, false);
      for (int d : {2, 3, 6, 8, 24, 96, 1536}) {
        const double in = std::fmod(x.pos(), (double)d);
        if (std::fabs(in - d * 0.5) > 1e-3 && x.pulse(d) != (in < d * 0.5)) off++;
        if (x.count(d) != (uint32_t)(x.pos() / d) || std::fabs(x.phase(d) - in / d) > 3e-4 || x.phase(d) >= 1) off++;
      }
    }
    check(!off && x.pos() > 150000, "pulse, count and phase after an hour");
  }

  // MIDI at 140 BPM: one clock byte every 60000 / (140 * 24) = 17.857 ms
  TempoClock m;
  m.setBpm(90);
  double t = 1000;
  m.midiStart();
  for (int i = 0; i < 240; i++) {  // 10 quarter notes
    uint32_t now = (uint32_t)t;
    m.midiTick(now);
    for (int j = 0; j < 17; j++) m.tick(0.001f, now + j, true);
    t += 60000.0 / (140 * 24);
  }
  check(m.external(), "following MIDI");
  check(m.bpm() > 135 && m.bpm() < 145, "MIDI tempo ~140");
  check(m.count(24) == 9, "10 quarters: in the 10th");
  // MIDI goes away: fall back to internal at the MIDI tempo, from where we were
  double before = m.pos();
  for (int j = 0; j < 2000; j++) m.tick(0.001f, (uint32_t)t + j, true);
  check(!m.external(), "fell back to internal");
  check(m.pos() > before + 30, "kept running after MIDI went away");

  // Sequencer: 4 steps of 1/8 (12 ticks), C2 rest E2 G2
  patch::SeqCfg c{4, patch::DIV_EIGHTH, 50, 0, {36, 0, 40, 43}};
  TempoClock s;
  s.setBpm(120);
  Sequencer q;
  int retrigs = 0, steps[64], n = 0;
  int last = -1;
  for (int i = 0; i < 1000; i++) {  // 1 s = 48 ticks = 4 eighths
    s.tick(0.001f, i + 1, false);
    q.tick(s, c, nullptr);
    if (q.retrig()) retrigs++;
    if (q.step() != last && n < 64) steps[n++] = last = q.step();
  }
  check(n >= 4 && steps[0] == 0 && steps[1] == 1 && steps[2] == 2 && steps[3] == 3, "steps 1,2,3,4 in order");
  check(retrigs == 4, "4 triggers in 1 s: C2, E2, G2, C2 again (the rest gives none)");
  check(q.note() == 36, "back on C2 after 4 steps");
  // v3.16 gate clock: a pulse every 125 ms, each worth a 1/16 (6 ticks) = 120 BPM
  {
    TempoClock g;
    uint32_t t = 0;
    for (int p = 0; p < 16; p++) {
      g.gateTick(t, 6);
      for (int k = 0; k < 125; k++) g.tick(0.001f, ++t, true);
    }
    check(g.external(), "gate clock: following the pulses");
    check(std::fabs(g.bpm() - 120.0f) < 1.0f, "gate clock: 1/16 every 125 ms = 120 BPM");
    check(g.count(6) >= 15 && g.count(6) <= 16, "gate clock: one 1/16 per pulse");
    g.resetPos();
    check(g.pos() < 0.01 && g.consumeRestart(), "gate reset: back to the start");
    g.setRunning(false);
    double before = g.pos();
    for (int k = 0; k < 2500; k++) g.tick(0.001f, ++t, true);  // no pulses for 2.5 s
    check(!g.external(), "gate clock: internal clock after 2 s without pulses");
    check(!g.running() && g.pos() < before + 6, "stopped by hand: stays stopped when the pulses end");
    g.setRunning(true);
    for (int k = 0; k < 10; k++) g.tick(0.001f, ++t, true);
    check(g.pos() > before, "start: carries on where it was");
  }
  printf(fails ? "%d FAILED\n" : "all passed\n", fails);
  return fails;
}
