// g++ -std=c++17 -Wall -Iinclude tools/test_oscmon.cpp -o /tmp/t && /tmp/t
#include "oscmon.h"

#include <cassert>
#include <cstdio>

static bool near(float a, float b, float t = 0.02f) { return std::fabs(a - b) < t; }

int main() {
  OscMon m;
  m.add(5, 0);
  assert(!m.on() && m.seconds() == 0);  // not started: nothing counts

  // Tuned 2 cents too high. The loop takes that away: that is not drift.
  m.start(60);
  for (int i = 0; i < 5; i++) m.add(2, 0);
  assert(m.ready());
  m.add(0, -2 / 1200.0f);
  assert(near(m.drift(), 0));

  // The oscillator goes 6 cents up and the loop follows completely
  for (int i = 1; i <= 600; i++) m.add(0, -(2 + i / 100.0f) / 1200.0f);
  assert(near(m.drift(), 6) && near(m.high(), 6) && near(m.low(), 0));
  // ... or it can't follow: the same drift, now seen as an error
  m.add(8, 0);
  assert(near(m.drift(), 6));
  // ... and down below where it started
  m.add(-1, 0);
  assert(near(m.drift(), -3) && near(m.low(), -3) && near(m.high(), 6));

  // A long run: the graph keeps all of it, in order
  OscMon g;
  g.start(48);
  const int secs = 14 * 86400;
  for (int i = 0; i < secs; i++) g.add(i * 100.0f / secs, 0);
  assert(g.points() >= OscMon::POINTS / 2 && g.points() <= OscMon::POINTS);
  for (int i = 1; i < g.points(); i++) assert(g.point(i) > g.point(i - 1));
  assert(near(g.point(0), 0, 1.5f) && near(g.point(g.points() - 1), 100, 1.5f));
  assert(g.points() * g.secondsPerPoint() <= secs && g.points() * g.secondsPerPoint() > secs - 2 * g.secondsPerPoint());

  // After a power cut
  OscMon r;
  r.restore(m.saved());
  assert(r.on() && r.note() == 60 && near(r.low(), -3) && r.points() == 0);
  r.add(4, 0);
  assert(near(r.drift(), 2));
  OscMon::Saved bad;
  bad.on = 1;
  bad.version = 9;
  r.restore(bad);
  assert(!r.on());
  printf("oscmon ok\n");
}
