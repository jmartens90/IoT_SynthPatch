// PC test for the three-point test: g++ -std=c++17 -O2 -Iinclude tools/test_adaptive.cpp && ./a.out
// Two oscillators of real sound that were just switched on, as far off as those of Jokke at 16 degrees.
#include "adaptive.h"

#include <cstdlib>
#include <string>
#include <vector>

using namespace adaptive;
static int bad = 0;
#define CHECK(x) \
  ((x) ? (void)0 : (void)(printf("FAILED line %d: %s\n", __LINE__, #x), bad++))
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }

static Runner &r = *new Runner;
static thermal::Cal truth;
static int64_t at = 0;  // samples since power on
static double shiftAt(int o, double s) { return (o ? -200 : -185) * std::exp(-s / 500); }
static double scaleAt(int o, double s) { return (o ? 22 : 21) * std::exp(-s / 600); }
static bool on[2] = {true, true};
static bool lowDead = false;
static Table &table = *new Table;
static Head &h = *new Head();
static std::vector<Sweep> file;
static double sweep(uint32_t id, bool last = false) {
  static tonemeter::Meter meter[2];
  static double ph[2] = {0, 0}, f[2] = {261, 261};
  static uint32_t seq = 100;
  float v[2] = {0, 0};
  int quarter = 0;
  const int64_t t0 = at;
  auto now = [] { return 5000 + (uint32_t)(at / 48); };  // (millis is not the time since power on)
  r.start(id, 7, (uint32_t)(at / 48), now(), 0, last);
  for (int guard = 0; guard < 200000; guard++) {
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
        const float x = (float)((on[o] && !(lowDead && r.running() && r.key() == LOW_KEY) ? (ph[o] < 0.5 ? 0.3 : -0.3) : 0) + 0.002 * rnd());
        tonemeter::Point p;
        if (meter[o].on() && meter[o].add(x, p) && r.listening(o)) r.add(o, p, ms);
      }
    }
    at += 256;
    if ((quarter += 256) >= 12000) {
      quarter -= 12000, seq++;
      for (int o = 0; o < 2; o++) r.rough(o, seq, on[o], (float)f[o], on[o] ? 2 : 0);
    }
    if (r.tick(now())) {
      file.push_back(r.sweep()), table.add(r.sweep(), originS(h));
      if (!r.running()) return (at - t0) / 48000.0;
    }
  }
  CHECK(!"it never ended");
  return 0;
}


int main() {
  thermal::builtin(truth);
  h.base.setup.cal = truth, h.base.setup.opt.exact = true;
  snprintf(h.base.fw, sizeof h.base.fw, "test");
  h.base.start.bootId = 7, h.base.start.powerOn = 1, h.base.start.tempC = 16.1f, h.beganOnMs = 6000;
  auto begin = [&](Config c) { h.cfg = c, r.setup(h.base.setup, c), table.clear(), file.clear(); };
  begin({});
  at = 6 * 48000;
  for (int i = 0; i < 6; i++) {
    const double took = sweep(i);
    if (!i) printf("one sweep takes %.0f s\n", took);
    const Sweep &w = r.sweep();
    CHECK(took < 75 && w.n == PLACES && !w.last);
    for (int o = 0; o < 2; o++) {
      const double s = (w.sinceOnMs + w.place[2].p[RAW][o].atMs) / 1000.0;
      if (i == 0 || i == 5) printf("  VCO %d after %.0f s: scale plain %.2f, bracketed %.2f, really %.2f\n", o + 1, s, w.plain[o].ct, w.bracket[o].ct, scaleAt(o, s));
      CHECK(near(w.bracket[o].ct, scaleAt(o, s), 0.5));
      for (const Place &p : w.place) {
        CHECK(done(p) && p.p[RAW][o].valid() && p.p[CURRENT][o].valid() && p.p[ADAPTIVE][o].valid());
        // What it plays with was measured in the sweep before, and is that number exactly: nothing adds up
        if (i) CHECK(p.scale[o].ct == file[i - 1].plain[o].ct && p.scale[o].sweep == i - 1 && !(p.flags & flag::STALE));
        else CHECK(std::isnan(p.scale[o].ct) && extraCt(p, o) == 0);  // nothing known: CURRENT
        // and always before the note began
        CHECK(!i || p.scale[o].onMs < w.sinceOnMs);
        CHECK(p.key == REF || p.refOnMs[o] < w.sinceOnMs + p.p[RAW][o].atMs);
        CHECK(!!(p.flags & flag::ADAPTIVE_FIRST) == (i % 2 && p.key != REF));
        CHECK(p.key == REF || (p.p[ADAPTIVE][o].atMs < p.p[CURRENT][o].atMs) == (i % 2));
      }
    }
  }
  for (int o = 0; o < 2; o++) {
    const Tally *c = table.cell[o][M0];
    printf("VCO %d, 0-5 min: raw %.1f, current %.1f, adaptive %.1f ct RMS\n", o + 1, c[RAW].rms(), c[CURRENT].rms(), c[ADAPTIVE].rms());
    CHECK(c[ADAPTIVE].n == 5 * 5 || c[ADAPTIVE].n == 5 * 6 || c[ADAPTIVE].n > 20);
    CHECK(c[ADAPTIVE].rms() < c[CURRENT].rms() / 1.5);
  }
  // C2 fails: the older scale stays and says so
  lowDead = true;
  sweep(6);
  CHECK(std::isnan(r.sweep().plain[0].ct) && std::isnan(r.sweep().bracket[1].ct));
  lowDead = false;
  sweep(7);
  CHECK(r.sweep().place[4].scale[0].sweep == 5 && (r.sweep().place[4].flags & flag::STALE) && r.sweep().place[4].scale[0].ct == file[5].plain[0].ct);
  // much later it is warm: all the keys, with a scale that stands still
  at = 5400LL * 48000;
  sweep(8), sweep(9);
  const size_t from = file.size();
  const double took = sweep(10, true);
  printf("all keys take %.1f min\n", took / 60);
  CHECK(file.size() - from == 10 && took < 600);
  int keys = 0;
  for (size_t i = from; i < file.size(); i++)
    for (int k = 0; k < file[i].n; k++) {
      const Place &p = file[i].place[k];
      keys += p.key != REF;
      CHECK(p.scale[0].ct == file[from].place[0].scale[0].ct && p.p[ADAPTIVE][0].valid() && p.p[CURRENT][1].valid());
    }
  CHECK(keys == 87);  // (C4 itself is one of the references)
  for (int o = 0; o < 2; o++) {
    const Tally &a = table.cell[o][KEYS88][ADAPTIVE];
    CHECK(a.n >= 84 && a.rms() < 0.5 && a.within(2) == 100 && !table.cell[o][KEYS88][RAW].n);
    CHECK(std::isfinite(table.stable[o][ADAPTIVE].fromS) && std::isnan(table.stable[o][RAW].firstS) == (table.stable[o][RAW].fromS != table.stable[o][RAW].fromS));
  }
  // The other settings: bracketed, from this same sweep, and at most every 5 minutes
  Config c;
  c.bracket = c.newest = 1;
  begin(c), at = 6 * 48000;
  sweep(0);
  CHECK(std::isnan(r.sweep().place[2].scale[0].ct) && r.sweep().place[4].scale[0].ct == r.sweep().bracket[0].ct);
  printf("newest and bracketed, the very first sweep: adaptive %.2f, current %.2f ct RMS\n", table.cell[0][M0][ADAPTIVE].rms(), table.cell[0][M0][CURRENT].rms());
  CHECK(table.cell[0][M0][ADAPTIVE].rms() < table.cell[0][M0][CURRENT].rms() / 3);  // (what is left: C4 moves 20 ct per minute)
  c = {}, c.everyS = 120;
  begin(c), at = 6 * 48000;
  for (int i = 0; i < 5; i++) sweep(i);
  CHECK(file[1].place[4].scale[0].sweep == 0 && file[2].place[4].scale[0].sweep == 0 && file[4].place[4].scale[0].sweep > 0);
  // stopped halfway, silent oscillators
  on[1] = false;
  sweep(5);
  CHECK(!r.sweep().place[4].p[ADAPTIVE][1].valid() && r.sweep().place[4].p[ADAPTIVE][0].valid());
  // the CSV
  char line[CSV_LINE];
  const float refs[2] = {1, 2};
  int most = 0;
  for (const Sweep &w : file)
    for (int i = 0; i < w.n; i++)
      for (int o = 0; o < 2; o++) {
        most = std::max(most, csvLine(line, sizeof line, 1800000000, h, w, 1799999000, i, o, refs, -189));
        CHECK(std::count(line, line + strlen(line), ',') == std::count(CSV_HEAD, CSV_HEAD + strlen(CSV_HEAD), ',') && line[strlen(line) - 1] == '\n');
      }
  printf("%s%d\n", line, most);
  Tally t{};
  for (int i = 0; i < 100; i++) t.add(i < 96 ? 1.05 : -30);
  CHECK(near(t.p95(), 1.1, 0.11) && t.max == 30 && t.within(1) == 96 && near(t.mean(), -0.192, 0.001));
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
