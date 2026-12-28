// PC test for the 88-note drift test: g++ -std=c++17 -Iinclude tools/test_keydrift.cpp && ./a.out
// The oscillators here are real sound (samples), so the tone meter is tested as well.
#include "keydrift.h"

#include <cstdlib>
#include <string>

using namespace keydrift;
static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }

struct Osc {
  double shift = 0, perOct = 0;  // cents, cents per octave (from C4)
  double noise = 0.002, hum = 0; // of full scale
  double wobble = 0;             // cents of slow random movement
  double slide = 0;              // cents that are left right after a new note, gone in tau s
  double tau = 0.2;
  int shape = 0;                 // 0 saw, 1 = strong 3rd harmonic: crosses zero more than once per period
  bool on = true;
  int badKey = 0;                // this key is far off by badCents
  double badCents = 0;
  double perSecond = 0;          // the pitch moves, cents per second
};
static Sweep play(Osc a, Osc b, bool down, int loseEvery = 0) {
  static Runner r;
  static tonemeter::Meter meter[2];
  Osc osc[2] = {a, b};
  double ph[2] = {0, 0}, wob[2] = {0, 0}, rough[2] = {0, 0};
  uint32_t seq = 100;
  int64_t at = 0, noteAt = 0;
  int quarter = 0;
  float v = 0;
  r.start(1797000000, down ? 1 : 0, 1000, 500, down ? flag::DOWN : 0);
  for (int guard = 0; guard < 400000; guard++) {
    const uint32_t ms = 1000 + (uint32_t)(at / 48);
    if (r.wantsNote()) {
      v = voltsOf(r.key());
      const uint16_t dac[2] = {1, 2};
      const bool clip[2] = {false, false};
      const uint32_t s[2] = {seq, seq};
      r.began(s, dac, clip, ms);
      noteAt = at;
    }
    double hz;
    for (int o = 0; o < 2; o++)
      if (r.wantsMeter(o, ms, hz)) meter[o].start(hz, 48000);
    const bool lose = loseEvery && guard % loseEvery == loseEvery - 1;  // the flash was written: 20 ms are gone
    for (int o = 0; o < 2; o++) {
      Osc &x = osc[o];
      wob[o] += rnd() * x.wobble * 0.1 - wob[o] * 0.01;
      const double since = (at - noteAt) / 48000.0;
      double ct = x.shift + x.perOct * v + wob[o] + x.slide * std::exp(-since / x.tau) + x.perSecond * at / 48000.0;
      if (x.badKey && std::lround(v * 12) + 60 == x.badKey) ct += x.badCents;
      const double f = 261.6255653 * std::pow(2.0, v + ct / 1200);
      if (lose) ph[o] = std::fmod(ph[o] + f * 0.02, 1), meter[o].start(meter[o].hz(), 48000);
      rough[o] = f;
      for (int i = 0; i < 256; i++) {
        ph[o] += f / 48000;
        ph[o] -= (int)ph[o];
        double s = x.shape ? 0.15 * std::sin(6.28318530718 * ph[o]) + 0.25 * std::sin(6.28318530718 * 3 * ph[o]) : 0.6 * ph[o] - 0.3;
        if (!x.on) s = 0;
        s += x.noise * rnd() + x.hum * std::sin(6.28318530718 * 50 * (at + i) / 48000.0) + 0.05;
        tonemeter::Point p;
        if (meter[o].on() && meter[o].add((float)s, p) && r.listening(o)) r.add(o, p, ms);
      }
    }
    at += 256;
    if ((quarter += 256) >= 12000) {
      quarter -= 12000, seq++;
      for (int o = 0; o < 2; o++) r.rough(o, seq, osc[o].on, rough[o], osc[o].on ? 2 : 0);
    }
    if (r.tick(1000 + (uint32_t)(at / 48), 22.45f, 44.5f, true)) return r.sweep();
  }
  CHECK(!"the sweep never ended");
  return r.sweep();
}
static double worst(const Sweep &w, int o, const Osc &x) {  // the largest error of a good measurement, ct
  double m = 0;
  for (int s = 0; s < STEPS; s++)
    if (w.step[s].osc[o].valid())
      m = std::max(m, std::fabs(errorCents(w, o, s) - x.shift - x.perOct * voltsOf(keyOf(w.down(), s)) -
                                x.perSecond * w.step[s].osc[o].atMs / 1000.0));
  return m;
}
static int commas(const std::string &s) {
  int n = 0;
  for (char c : s) n += c == ',';
  return n;
}

int main() {
  // the order of the notes
  for (bool down : {false, true}) {
    int seen[128] = {}, refs = 0;
    for (int s = 0; s < STEPS; s++) {
      if (isRef(s)) {
        refs++;
        continue;
      }
      seen[keyOf(down, s)]++;
      CHECK(stepOf(down, keyOf(down, s)) == s);
    }
    CHECK(refs == 9 && STEPS == 97 && isRef(0) && isRef(STEPS - 1));
    for (int k = 0; k < 128; k++) CHECK(seen[k] == (k >= 21 && k <= 108));
  }
  CHECK(keyOf(false, 1) == 21 && keyOf(false, 12) == 32 && isRef(13) && keyOf(false, 95) == 108 && keyOf(true, 1) == 108 && keyOf(true, 95) == 21);
  CHECK(voltsOf(21) == -3.25f && voltsOf(108) == 4 && near(targetHz(21), 27.5, 1e-9));
  char nm[8];
  noteName(32, nm);
  CHECK(std::string(nm) == "G#1");

  // two normal oscillators, one with a slow drift. Every note must be right, the low ones too
  Osc a{8.2, 0.26}, b{-30, -4};
  b.perSecond = 0.02;
  const Sweep up = play(a, b, false);
  printf("up: %.0f s, worst %.3f / %.3f ct\n", up.tookMs / 1000.0, worst(up, 0, a), worst(up, 1, b));
  CHECK(up.good(0) == 88 && up.good(1) == 88 && worst(up, 0, a) < 0.15 && worst(up, 1, b) < 0.15);
  CHECK(up.tookMs < 240000);
  const Stats sb = stats(up, 1);
  CHECK(near(sb.perOct, -4, 0.02) && near(sb.span, -20, 0.2) && near(sb.refChange, 0.02 * up.tookMs / 1000, 0.15));
  for (int k = FIRST; k <= LAST_KEY; k++) CHECK(near(goodRelative(up, 1, k), -4 * voltsOf(k), 0.2));  // the drift is gone

  // a wave that crosses zero three times, with hum and noise, that still slides 30 ct after each note
  Osc c{5, -2}, d{0, 0};
  c.shape = 1, c.hum = 0.007, c.noise = 0.02, c.slide = 30, c.tau = 0.4;
  d.wobble = 1.5, d.noise = 0.01;
  const Sweep dn = play(c, d, true, 400);  // and every 2 s some samples get lost
  printf("down, difficult: %.0f s, good %d / %d, worst %.3f / %.3f ct\n", dn.tookMs / 1000.0, dn.good(0), dn.good(1), worst(dn, 0, c), worst(dn, 1, d));
  CHECK(dn.down() && dn.good(0) >= 87 && dn.good(1) >= 85 && worst(dn, 0, c) < 1.2 && worst(dn, 1, d) < 3);

  // one oscillator unplugged, the other with one key far off: found by the second try
  Osc e, g;
  e.on = false, e.noise = 0.0002;
  g.badKey = 40, g.badCents = 400;
  const Sweep h = play(e, g, false);
  const Point &q = h.step[stepOf(false, 40)].osc[1];
  printf("one unplugged: %.0f s, far key %.2f ct, flags %d\n", h.tookMs / 1000.0, errorCents(h, 1, stepOf(false, 40)), q.flags);
  CHECK(h.good(0) == 0 && std::isnan(h.step[5].osc[0].hz) && h.step[5].osc[0].flags & flag::NO_SIGNAL);
  CHECK(h.good(1) == 88 && near(errorCents(h, 1, stepOf(false, 40)), 400, 0.5) && q.flags == (flag::FAR | flag::RETRIED) && q.tries == 1);
  CHECK(h.tookMs < 420000);
  CHECK(std::isnan(stats(h, 0).rms) && stats(h, 0).bad == 88 && std::isnan(relativeCents(h, 0, 5)));

  // drift against the first sweep, CSV
  static Baseline base;
  base.add(up);
  Osc a2 = a;
  a2.shift += 10, a2.perOct += 0.5;
  const Sweep later = play(a2, b, true);
  CHECK(near(base.drift(later, 0, stepOf(true, 60)), 10, 0.2) && near(base.tracking(later, 0, stepOf(true, 96)), 1.5, 0.3));
  char line[400];
  for (const Sweep *w : {&up, &h, &later})
    for (int o = 0; o < 2; o++) {
      for (int s = 0; s < STEPS; s++) {
        CHECK(rawLine(line, sizeof line, 1797000000, *w, base, s, o) < 330);
        CHECK(commas(line) == commas(RAW_HEAD) && std::string(line).back() == '\n' && std::string(line).find("nan") == std::string::npos);
      }
      CHECK(summaryLine(line, sizeof line, 1797000000, *w, o) < 330 && commas(line) == commas(SUMMARY_HEAD) && std::string(line).find("nan") == std::string::npos);
    }
  {  // the short line for the graphs: 6 fields and one per key
    static char big[GRAPH_LINE];
    CHECK(graphLine(big, sizeof big, h, 0) < 600);
    CHECK(commas(big) == 5 + KEYS && std::string(big).find("nan") == std::string::npos);
    static octdrift::Sweep six;
    for (octdrift::Step &st : six.step) st.osc[0].hz = 100;
    CHECK(graphLine(big, sizeof big, six, 0) > 10 && commas(big) == 5 + 6 && std::string(big).back() == '\n');
  }
  rawLine(line, sizeof line, 1797000000, later, base, 3, 0);
  printf("%s", line);
  // a missing reference: the ones around it are used. No reference at one side: empty, but the rest stays
  Sweep m = up;
  m.step[13].osc[0].flags |= flag::UNSTABLE;
  CHECK(near(relativeCents(m, 0, 14), relativeCents(up, 0, 14), 0.2));
  m.step[0].osc[0].flags |= flag::NO_SIGNAL;
  CHECK(std::isnan(relativeCents(m, 0, 5)) && !std::isnan(errorCents(m, 0, 5)));

  printf(bad ? "keydrift: %d FAILED\n" : "keydrift: all tests passed\n", bad);
  return bad;
}
