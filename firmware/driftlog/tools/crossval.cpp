// The cross-validation of predict.h on the PC, with the files that you downloaded (v3.70). The same code as on the module:
//   g++ -std=c++17 -O2 -Iinclude -I../synthpatch/lib/engine tools/crossval.cpp -o crossval && ./crossval adaptive_warmup_*.csv thermal_validation_*.csv
// It expects the built-in calibration table without a trim (the files say which table they used: see calibration_id).
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

#include "predict.h"
using namespace predict;

struct File {
  std::vector<adaptive::Sweep> sweeps;
  adaptive::Head head;
  Track track;
  std::string name;
  int restarts = 0;
};
static bool read(const char *path, File &f) {
  std::ifstream in(path);
  std::string line, cell;
  std::vector<std::string> col;
  if (!std::getline(in, line)) return false;
  for (std::stringstream s(line); std::getline(s, cell, ',');) col.push_back(cell);
  uint32_t boot = 0;
  bool table = false;
  thermal::builtin(f.head.base.setup.cal);
  while (std::getline(in, line)) {
    std::map<std::string, std::string> v;
    std::stringstream s(line);
    for (size_t i = 0; i < col.size() && std::getline(s, cell, ','); i++) v[col[i]] = cell;
    auto num = [&](const char *k) { return v[k].empty() ? (double)NAN : atof(v[k].c_str()); };
    if (!table && (table = true) && v["calibration_id"] != thermal::idOf(f.head.base.setup.cal)) return printf("%s: another calibration table\n", path), false;
    const int o = (int)num("oscillator") - 1, step = (int)num("step") - 1;
    const uint32_t id = (uint32_t)num("sweep_id");
    const bool last = v["flags"].find("final_88") != std::string::npos;
    if ((uint32_t)num("boot_id") != boot) f.restarts += boot != 0, boot = (uint32_t)num("boot_id");
    if (f.sweeps.empty() || f.sweeps.back().id != id || step >= f.sweeps.back().first + adaptive::PLACES) {
      adaptive::Sweep w{};
      const double a = num("raw_elapsed_s"), b = num("current_elapsed_s");
      w.id = id, w.bootId = boot, w.last = last, w.first = (uint8_t)step, w.sinceOnMs = (uint32_t)(1000 * (std::isfinite(a) ? std::min(a, b) : b)) - 500;
      f.sweeps.push_back(w);
    }
    adaptive::Sweep &w = f.sweeps.back();
    const int i = step - w.first;
    w.n = std::max<int>(w.n, i + 1);
    w.plain[o].ct = (float)num("residual_scale_ct_oct"), w.bracket[o].ct = (float)num("residual_scale_bracketed_ct_oct");
    adaptive::Place &p = w.place[i];
    p.key = (uint8_t)num("midi"), p.refCt[o] = (float)num("reference_c4_error_ct"), p.usedC = (float)num("temp_filtered_c");
    p.rawC100 = std::isfinite(num("temp_raw_c")) ? (int16_t)std::lround(num("temp_raw_c") * 100) : INT16_MIN;
    p.scale[o].ct = (float)num("applied_scale_ct_oct"), p.flags |= adaptive::flag::DONE;
    if (v["raw_dac_code"].empty()) p.flags |= adaptive::flag::NO_RAW;
    const char *WAY[] = {"raw", "current", "adaptive"};
    for (int k = 0; k < adaptive::WAYS; k++) {
      const std::string n = WAY[k];
      const double at = num((n + "_elapsed_s").c_str());
      if (!num((n + "_valid").c_str()) || !std::isfinite(at)) continue;
      auto &q = p.p[k][o];
      q.hz = (float)num((n + "_hz").c_str()), q.atMs = (uint32_t)std::max(0.0, at * 1000 - w.sinceOnMs), q.flags = 0;
      if (k == adaptive::CURRENT && !last && i == 2) w.plain[o].onMs = (uint32_t)(at * 1000);
    }
  }
  if (f.sweeps.empty()) return false;
  f.head.beganOnMs = f.sweeps[0].sinceOnMs, f.name = path;
  f.track.clear(), f.track.warm = f.head.beganOnMs < 600000;
  static Collector c;
  c.begin(&f.track);
  for (const auto &w : f.sweeps)
    for (int i = 0; i < w.n && !w.last; i++)
      for (int o = 0; o < OSCS; o++) c.row(adaptsim::rowOf(w, i, o), w.place[i].rawC100 == INT16_MIN ? NAN : w.place[i].rawC100 / 100.0f);
  return true;
}
static bool readAb(const char *path, File &f) {
  std::ifstream in(path);
  std::string line, cell;
  std::vector<std::string> col;
  if (!std::getline(in, line)) return false;
  for (std::stringstream s(line); std::getline(s, cell, ',');) col.push_back(cell);
  f.name = path, f.track.clear();
  double zero = NAN;
  while (std::getline(in, line)) {
    std::map<std::string, std::string> v;
    std::stringstream s(line);
    for (size_t i = 0; i < col.size() && std::getline(s, cell, ','); i++) v[col[i]] = cell;
    if (v["midi"] != "60" || v["raw_valid"] != "1" || v["temp_raw_c"].empty()) continue;
    const double t = atof(v["raw_unix_time"].c_str());
    if (std::isnan(zero)) zero = t;
    f.track.add(atoi(v["oscillator"].c_str()) - 1, {(float)(t - zero), (float)atof(v["temp_raw_c"].c_str()), (float)atof(v["raw_error_ct"].c_str()), 0});
  }
  return f.track.n[0] > 10;
}
static void line(const char *name, const adaptive::Tally &t) { printf("    %-20s RMS %6.2f  P95 %5.1f  max %5.1f  in 5 ct %5.1f%%  (%u notes)\n", name, t.rms(), t.p95(), t.max, t.within(2), (unsigned)t.n); }

int main(int argc, char **argv) {
  // --kind=6: always this kind (the numbers of predict::Kind)
  int force = -1;
  if (argc > 1 && !strncmp(argv[1], "--kind=", 7)) force = atoi(argv[1] + 7), argc--, argv++;
  std::vector<File *> f;
  for (int i = 1; i < argc && (int)f.size() < SESSIONS; i++) {
    File *x = new File();
    if (std::string(argv[i]).find("thermal_validation") == std::string::npos && read(argv[i], *x)) f.push_back(x);
  }
  // (files of A/B tests: how C4 follows the temperature)
  for (int i = 1; i < argc && (int)f.size() < SESSIONS; i++) {
    File *x = new File();
    if (std::string(argv[i]).find("thermal_validation") != std::string::npos && readAb(argv[i], *x)) f.push_back(x);
  }
  const int n = (int)f.size();
  if (n < 2) return printf("Give at least two files\n"), 1;
  const Track *t[SESSIONS];
  for (int i = 0; i < n; i++) {
    t[i] = &f[i]->track;
    printf("%d %s: octaves at the start %.2f / %.2f ct, %d restarts, %zu rounds\n", i + 1, f[i]->name.c_str(), t[i]->x[0], t[i]->x[1], f[i]->restarts, f[i]->sweeps.size());
  }
  auto rest = [] { return false; };
  Fitter fit(t, n, rest);
  static Predictor p;
  for (int o = 0; o < OSCS; o++) {
    const float refC = f[0]->head.base.setup.cal.osc[0].refTemp;
    float cost[SESSIONS + 1][KINDS];
    const float perC = fit.perDegree(o);
    printf("\nct per degree from the A/B tests: %.2f", perC);
    costs(fit, t, n, o, refC, perC, cost, p, rest);
    printf("\nVCO %d, every kind on tests that it did not see (RMS):", o + 1);
    for (int k = 0; k < KINDS; k++) printf("  %s %.2f%s", KIND_NAME[k], cost[n][k], k == simplest(cost[n]) ? "*" : "");
    printf("\n");
    static adaptive::Tally all[2][STOPS][CHECKS];
    memset((void *)all, 0, sizeof all);
    for (int i = 0; i < n; i++) {
      if (f[i]->sweeps.empty()) continue;
      Model m, now;
      now.refC = refC, now.pitch.perC = std::isfinite(perC) ? perC : 0;
      const int kind = force >= 0 ? force : simplest(cost[i]);
      if (!fit.fit(m, kind, o, ((1u << n) - 1) & ~(1u << i), refC, perC)) return printf("can't learn\n"), 1;
      static adaptive::Tally one[STOPS][CHECKS];
      memset((void *)one, 0, sizeof one);
      static Replay r;
      r.begin(&f[i]->head, o, &m, &now, t[i]->warm);
      for (const auto &w : f[i]->sweeps)
        r.sweep(w, [&](int, const adaptive::Place &, const Errors &x) {
          for (int s = 0; s < STOPS; s++) {
            if (!x.after[s] || !std::isfinite(x.e[s][0] + x.e[s][1] + x.e[s][2])) continue;
            for (int z = 0; z < CHECKS; z++) {
              all[w.last][s][z].add(x.e[s][z]);
              if (!w.last) one[s][z].add(x.e[s][z]);
            }
          }
        });
      printf("  test %d with %s: predicted RMS", i + 1, KIND_NAME[kind]);
      for (int s = 0; s < STOPS; s++) printf(" %.2f", one[s][PREDICTED].rms());
      printf("   max");
      for (int s = 0; s < STOPS; s++) printf(" %.1f", one[s][PREDICTED].max);
      printf("   pitch %.1f ct per degree\n", m.pitch.perC);
    }
    for (int s = 0; s < STOPS; s++) {
      printf("  measuring stops: %s\n", STOP_NAME[s]);
      for (int z = 0; z < CHECKS; z++) line(WAY_NAME[z], all[0][s][z]);
      line("88 keys, predicted", all[1][s][PREDICTED]);
    }
  }
}
