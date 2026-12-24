// g++ -std=c++17 -Wall -Iinclude tools/test_oscmon.cpp -o /tmp/t && /tmp/t
#include "oscmon.h"

#include <cassert>
#include <cstdio>

using St = OscMon::State;
static bool near(float a, float b, float t = 0.1f) { return std::fabs(a - b) < t; }
static float hz(float note, float cents = 0) { return 440 * std::pow(2.0f, (note - 69 + cents / 100) / 12); }

int main() {
  OscMon m;
  m.add(440, 0);
  assert(!m.on() && !m.started());  // off: nothing counts

  // 5 stable readings, then it runs. C4, 3 cents sharp: that is deviation, not drift
  m.setOn(true);
  for (int i = 0; i < 4; i++) m.add(hz(60, 3), 0);
  assert(m.state() == St::Waiting);
  m.add(hz(60, 3), 0);
  assert(m.state() == St::Stable && m.note() == 60 && near(m.deviation(), 3) && near(m.drift(), 0));

  // The oscillator goes 6 cents up by itself: both move
  for (int i = 1; i <= 600; i++) m.add(hz(60, 3 + i / 100.0f), 0);
  assert(near(m.deviation(), 9) && near(m.drift(), 6) && near(m.high(), 6) && near(m.low(), 0));
  // Now the hold corrects it back: in tune, but the drift is still seen
  for (int i = 0; i < 9; i++) m.add(hz(60, 8.0f - i), -(i + 1) / 1200.0f);
  assert(near(m.deviation(), 0) && near(m.drift(), 6));

  // Another note, and back: the measurement goes on. A melody never counts as stable
  const uint32_t secs = m.seconds();
  for (int i = 0; i < 20; i++) m.add(hz(62 + i % 3 * 2), 0);
  assert(m.state() == St::Waiting && m.seconds() == secs);
  for (int i = 0; i < 5; i++) m.add(hz(60, 0), -9 / 1200.0f);
  assert(m.state() == St::Stable && m.seconds() == secs + 1 && near(m.high(), 6));
  // 5 s on another note = a new measurement
  for (int i = 0; i < 5; i++) m.add(hz(67, -4), 0);
  assert(m.note() == 67 && m.seconds() == 1 && near(m.drift(), 0) && near(m.deviation(), -4));
  // No signal
  m.add(0, 0);
  assert(m.state() == St::NoSignal && m.started());
  // A slow slide, 3 cents a second, is not stable
  for (int i = 0; i < 40; i++) {
    m.add(hz(50, 3 * i), 0);
    assert(m.state() == St::Waiting);
  }

  // The warning
  m.setLimit(10);
  for (int i = 0; i < 7; i++) m.add(hz(60, 9), 0);
  assert(!m.warning());
  m.add(hz(60, 12), 0);
  m.add(hz(60, 12), 0);
  assert(!m.warning());
  m.add(hz(60, 12), 0);
  assert(m.warning());
  for (int i = 0; i < 3; i++) m.add(hz(64 + i), 0);
  assert(m.warning());  // still true: nothing stable was measured since
  for (int i = 0; i < 6; i++) m.add(hz(60, -2), 0);
  assert(!m.warning());
  // Past halfway: keeps its note until 60 cents
  m.setLimit(0);
  m.restart();
  for (int i = 0; i < 5; i++) m.add(hz(60, 0), 0);
  for (int i = 0; i < 58; i++) m.add(hz(60, i), 0);
  assert(m.note() == 60 && near(m.deviation(), 57) && near(m.drift(), 57));
  for (int i = 58; i < 65; i++) m.add(hz(60, i), 0);
  assert(m.note() == 61 && near(m.deviation(), -36) && near(m.drift(), 64));

  // A long run: the graph keeps all of it, in order
  OscMon g;
  g.setOn(true);
  const int n = 14 * 86400;
  for (int i = 0; i < n; i++) g.add(hz(48, i * 50.0f / n), 0);
  assert(g.points() >= OscMon::POINTS / 2 && g.points() <= OscMon::POINTS);
  for (int i = 1; i < g.points(); i++) assert(g.point(i) > g.point(i - 1));
  assert(near(g.point(0), 0, 1) && near(g.point(g.points() - 1), 50, 1));
  g.setOn(false);
  assert(!g.on() && !g.started());
  printf("oscmon ok\n");
}
