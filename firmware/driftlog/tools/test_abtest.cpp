// PC test for the thermal A/B validation: g++ -std=c++17 -Iinclude tools/test_abtest.cpp && ./a.out
// Two oscillators of real sound, that follow the VOLTS they get and the temperature of the room.
#include "abtest.h"

#include <cstdlib>

using namespace abtest;
static int bad = 0;
#define CHECK_(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(double a, double b, double e) { return std::fabs(a - b) < e; }
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }

static Setup set;
static Runner &r = *new Runner;
static int64_t at = 0;  // samples since the module started: goes on between the sweeps
struct World {
  double tempC = 23.5, perMin = 0;  // of the room
  double shift[2] = {4, -6};        // of the whole oscillator, ct
  double perDegree = 12;            // that moves this much per degree
  double scaleOff = 0;              // the real scale coefficient is this much different from the table
  bool sensor = true, on[2] = {true, true};
  double temp() const { return tempC + perMin * at / 48000.0 / 60; }
  double cents(int o, double v) const {  // how far this oscillator is off at v volts
    const thermal::Table &t = set.cal.osc[o];
    const double k = std::min(87.0, std::max(0.0, v * 12 + 39));
    const int i = std::min(86, (int)k);
    const double fixed = t.error[i] + (t.error[i + 1] - t.error[i]) * (k - i), dt = temp() - 23.5;
    return shift[o] + perDegree * dt + fixed + (t.scale + scaleOff) * v * dt;
  }
};
static uint32_t now() { return 1000 + (uint32_t)(at / 48); }
// Plays until the sweep or the check is ready. cutAt = stop at this step
static Runner::Ready run(const World &w, int cutAt = -1) {
  static tonemeter::Meter meter[2];
  static double ph[2] = {0, 0};
  static uint32_t seq = 100;
  double f[2] = {261.6, 261.6};
  float v[2] = {0, 0};
  int quarter = 0;
  for (int guard = 0; guard < 900000; guard++) {
    const uint32_t ms = now();
    if (r.step() == cutAt) return Runner::Ready::No;
    if (r.wantsNote()) {
      Climate c;
      c.filteredC = (float)w.temp(), c.rate = (float)w.perMin;
      if (w.sensor) c.rawC = c.filteredC, c.rh = 44;
      const float hint[2] = {(float)f[0], (float)f[1]};
      r.prepare(c, ms, hint, v);
      const uint16_t dac[2] = {(uint16_t)std::lround(32768 + v[0] * 6553.6), (uint16_t)std::lround(32768 + v[1] * 6553.6)};
      const bool clip[2] = {false, false};
      const uint32_t s[2] = {seq, seq};
      r.began(s, dac, clip, ms);
    }
    double hz;
    for (int o = 0; o < 2; o++) {
      if (r.wantsMeter(o, ms, hz)) meter[o].start(hz, 48000);
      f[o] = 261.6255653 * std::pow(2.0, v[o] + w.cents(o, v[o]) / 1200);
      for (int i = 0; i < 256; i++) {
        ph[o] += f[o] / 48000, ph[o] -= (int)ph[o];
        const float x = (float)((w.on[o] ? 0.6 * ph[o] - 0.3 : 0) + 0.002 * rnd());
        tonemeter::Point p;
        if (meter[o].on() && meter[o].add(x, p) && r.listening(o)) r.add(o, p, ms);
      }
    }
    at += 256;
    if ((quarter += 256) >= 12000) {
      quarter -= 12000, seq++;
      for (int o = 0; o < 2; o++) r.rough(o, seq, w.on[o], (float)f[o], w.on[o] ? 2 : 0);
    }
    const Runner::Ready d = r.tick(now());
    if (d != Runner::Ready::No) return d;
  }
  CHECK_(!"it never ended");
  return Runner::Ready::No;
}
static int cells(const std::string &s) { return 1 + (int)std::count(s.begin(), s.end(), ','); }
static std::string col(const char *head, const std::string &line, const char *name) {
  std::string h = head;
  int n = 0;
  for (size_t p = 0; p < h.size(); n++) {
    const size_t e = std::min(h.find_first_of(",\n", p), h.size());
    if (h.substr(p, e - p) == name) {
      size_t q = 0;
      while (n--) q = line.find(',', q) + 1;
      return line.substr(q, line.find_first_of(",\n", q) - q);
    }
    p = e + 1;
  }
  printf("no column %s\n", name), bad++;
  return "";
}

int main() {
  thermal::builtin(set.cal);
  set.tauS = 60;
  r.setup(set);
  World w;

  // the check that a test begins with: the first C4 may correct itself, there is nothing older
  r.startCheck(1800000000, UINT32_MAX, now(), 500);
  CHECK_(r.running() && !r.sweeping() && run(w) == Runner::Ready::Check);
  const Place &c = r.check().place;
  CHECK_(near(errorOf(c.p[RAW][0], 60), 4, 0.05) && near(errorOf(c.p[COMP][0], 60), 0, 0.05) && near(c.refCt[1], -6, 0.05));

  // 8 degrees colder than the table was made at, and the table is right: raw is far off, compensated is not
  w.tempC = 15.5;
  r.startCheck(1800000060, UINT32_MAX, now(), 500);
  run(w);
  CHECK_(near(errorOf(r.check().place.p[COMP][0], 60), -96, 0.2));  // corrected with the C4 of before: honest
  static Sweep a;
  // first with the plain formula: it leaves (correction x error per octave), which grows with the cold
  r.start(1800000500, 0, now(), 500, 0, 0, 0);
  run(w);
  a = r.sweep();
  Stats s = stats(a, 0), s1 = stats(a, 1);
  printf("8 degrees colder, plain formula: raw %.2f, compensated %.2f / %.2f ct\n", s.way[RAW].rms, s.way[COMP].rms, s1.way[COMP].rms);
  CHECK_(s.way[COMP].rms > 1.5 && s.way[COMP].rms < 3 && !(a.place[1].flags & flag::EXACT));
  set.opt.exact = true;
  r.setup(set);
  r.start(1800000600, 0, now(), 500, 0, 0, 1500);
  CHECK_(run(w) == Runner::Ready::Sweep);
  a = r.sweep();
  s = stats(a, 0), s1 = stats(a, 1);
  printf("cold, up: %.0f s, raw %.2f, compensated %.3f / %.3f ct, %.1f %% better, %.1f %% than C4 only\n", a.tookMs / 1000.0, s.way[RAW].rms,
         s.way[COMP].rms, s1.way[COMP].rms, s.better, s.betterC4);
  CHECK_(s.pairs == 88 && s.badPairs == 0 && s.way[RAW].rms > 80 && s.way[COMP].rms < 0.1 && s1.way[COMP].rms < 0.1 && s.better > 99);
  CHECK_(s.within[0] == 100 && s.way[COMP].max < 0.3 && near(s.way[RAW].span27, set.cal.osc[0].error[75] - set.cal.osc[0].error[15] + 3.716761 * 40, 0.3));
  CHECK_(near(s.way[COMP].span27, 0, 0.2) && near(s.way[COMP].spanAll, 0, 0.3) && near(s.way[RAW].c4, -92, 0.1) && s.betterC4 > 99);
  CHECK_(a.tookMs < 420000);
  // A0 is more than 200 ct from its note here: also found at the first try
  CHECK_(near(errorOf(a.place[1].p[RAW][0], 21), -92 - 4.61211 - 3.716761 * -3.25 * -8, 0.2) && a.place[1].p[RAW][0].tries == 0);
  CHECK_(a.place[1].p[RAW][0].atMs < a.place[1].p[COMP][0].atMs && a.place[1].p[RAW][0].dac != a.place[1].p[COMP][0].dac);

  // a note never corrects itself: only one oscillator's key 70 is suddenly 5 ct off -> still 5 ct off after the correction
  // (here: a wrong scale in the table must stay visible in the compensated notes)
  w.scaleOff = -0.5, w.perMin = 0.05;
  r.startCheck(1800001190, 1, now(), 500);  // (the room just jumped: a fresh C4 first, as in the module)
  run(w);
  static Sweep b;
  r.start(1800001200, 2, now(), 500, keydrift::flag::DOWN, 2, 0);
  CHECK_(run(w) == Runner::Ready::Sweep);
  b = r.sweep();
  s = stats(b, 0);
  const double dt = w.temp() - 23.5;
  CHECK_(b.down() && b.place[1].flags & flag::COMP_FIRST && !(b.place[0].flags & flag::COMP_FIRST) && !(b.place[13].flags & flag::COMP_FIRST));
  CHECK_(b.place[1].p[RAW][0].atMs > b.place[1].p[COMP][0].atMs);
  CHECK_(near(s.way[COMP].spanAll, -0.5 * 7.25 * dt, 1.2));
  // the reference of a place is from before it, also for C4 itself
  for (int i = 0; i < PLACES; i++) CHECK_(b.place[i].refAgeMs[0] > 0 && b.place[i].refAgeMs[0] < 120000);
  CHECK_(b.place[13].refAgeMs[0] > 30000 && b.place[14].refAgeMs[0] < 8000);
  CHECK_(b.place[13].refCt[0] == b.place[12].refCt[0] && b.place[14].refCt[0] == (float)errorOf(b.place[13].p[RAW][0], 60));
  printf("warming, down, scale 0.5 wrong: %.2f ct left, C4 %.3f ct\n", s.way[COMP].rms, s.way[COMP].c4);

  // one oscillator silent, the sensor gone, stopped halfway
  w = World(), w.on[1] = false, w.sensor = false;
  r.setup(set);
  r.start(1800001800, 3, now(), 500, 0, 0, 0);
  CHECK_(!r.cut(now()));
  r.start(1800001800, 3, now(), 500, 0, 0, 0);
  run(w, 20);
  CHECK_(r.cut(now()) && !r.running());
  static Sweep d;
  d = r.sweep();
  s = stats(d, 0), s1 = stats(d, 1);
  CHECK_(d.flags & CUT && s.pairs == 18 && s.badPairs == 0 && s1.pairs == 0 && s1.badPairs == 18 && std::isnan(s1.better) && std::isnan(s1.way[COMP].rms));
  CHECK_(!done(d.place[20]) && done(d.place[19]) && d.place[5].flags & flag::TEMP_HELD && std::isnan(d.place[5].refCt[1]));

  // CSV: every line as many cells as its head, and the numbers make sense
  Head h{};
  h.base.session = 1800000000, h.setup = set;
  snprintf(h.base.fw, sizeof h.base.fw, "driftlog-3.59");
  const std::string id = thermal::idOf(set.cal);
  static char line[CSV_LINE];
  size_t longest = 0;
  auto test = [&](const char *head, int n) {
    const std::string t(line, n);
    longest = std::max(longest, t.size());
    CHECK_(t.back() == '\n' && cells(t) == cells(head));
    CHECK_(t.find("nan") == std::string::npos && t.find("inf") == std::string::npos);
    return t;
  };
  for (const Sweep *x : {&a, &b, &d})
    for (int o = 0; o < 2; o++) {
      for (int i = 0; i < PLACES; i++)
        if (done(x->place[i])) test(RAW_HEAD, rawLine(line, sizeof line, 1800000000, set, id, x->t, x->id, x, i, x->place[i], o));
      test(SUMMARY_HEAD, summaryLine(line, sizeof line, h, *x, o));
    }
  std::string t = test(RAW_HEAD, rawLine(line, sizeof line, 1800000000, set, id, a.t, a.id, &a, 1, a.place[1], 0));
  printf("%s", t.c_str());
  CHECK_(col(RAW_HEAD, t, "note") == "A0" && col(RAW_HEAD, t, "extrapolated") == "1" && col(RAW_HEAD, t, "calibration_id") == id);
  CHECK_(col(RAW_HEAD, t, "calculation") == "exact");
  // the voltage can be calculated again from the line itself
  const double cv = -3.25 - (atof(col(RAW_HEAD, t, "reference_error_ct").c_str()) + atof(col(RAW_HEAD, t, "static_error_ct").c_str()) +
                             atof(col(RAW_HEAD, t, "thermal_error_ct").c_str())) / 1200;
  CHECK_(near(atof(col(RAW_HEAD, t, "compensated_cv").c_str()), cv, 2e-6));
  CHECK_(near(a.place[1].p[COMP][0].dac, 32768 + cv * 6553.6, 1));
  // v3.61 with a scale trim: the four layers together are the voltage, and the first sweep of a file without one stays as it was
  Setup tr = set;
  tr.trim[0] = -5.03f;
  t = test(RAW_HEAD, rawLine(line, sizeof line, 1800000000, tr, id, a.t, a.id, &a, 1, a.place[1], 0));
  double sum = 0;
  for (const char *n : {"live_offset_ct", "static_correction_ct", "thermal_correction_ct", "scale_correction_ct"}) sum += atof(col(RAW_HEAD, t, n).c_str());
  CHECK_(near(sum / 1200, atof(col(RAW_HEAD, t, "total_correction_v").c_str()), 2e-6) && near(atof(col(RAW_HEAD, t, "scale_correction_ct").c_str()), 5.03 * 3.25, 1));
  CHECK_(col(RAW_HEAD, t, "manual_scale_trim") == "-5.030" && offsetof(Setup, trim) == 776);
  t = test(RAW_HEAD, rawLine(line, sizeof line, 1800000000, set, id, d.t, d.id, &d, 5, d.place[5], 1));
  CHECK_(col(RAW_HEAD, t, "raw_hz").empty() && col(RAW_HEAD, t, "raw_valid") == "0" && col(RAW_HEAD, t, "flags").find("raw_no_signal") == 0);
  CHECK_(t.find("no_reference") != std::string::npos && t.find("temperature_held") != std::string::npos);
  test(RAW_HEAD, rawLine(line, sizeof line, 1800000000, set, id, r.check().t, UINT32_MAX, nullptr, 0, r.check().place, 0));
  t = test(SUMMARY_HEAD, summaryLine(line, sizeof line, h, a, 0));
  printf("%s", t.c_str());
  CHECK_(cells(SUMMARY_HEAD) == SUMMARY_COLS && col(SUMMARY_HEAD, t, "valid_pairs") == "88" && col(SUMMARY_HEAD, t, "firmware") == "driftlog-3.59" && col(SUMMARY_HEAD, t, "calculation") == "exact");
  t = test(SUMMARY_HEAD, markLine(line, sizeof line, 1800000000, 1800002000, 4, "module_restarted"));
  CHECK_(col(SUMMARY_HEAD, t, "flags") == "module_restarted" && col(SUMMARY_HEAD, t, "start_unix") == "1800002000");
  static char g[keydrift::GRAPH_LINE];
  CHECK_(cells(std::string(g, graphLine(g, sizeof g, a, 0, COMP))) == 6 + 88);
  printf("longest line %d, record %d bytes, runner %d bytes\n", (int)longest, (int)sizeof(Sweep), (int)sizeof(Runner));
  CHECK_(longest < CSV_LINE - 100);
  if (!bad) printf("abtest ok\n");
  return bad != 0;
}
