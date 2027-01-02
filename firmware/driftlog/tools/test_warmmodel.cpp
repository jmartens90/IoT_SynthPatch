// PC test for the kept warm-up model, and for really playing it: g++ -std=c++17 -O2 -Iinclude tools/test_warmmodel.cpp && ./a.out
// The oscillators are the heat model of test_predict.cpp.
#include "warmmodel.h"

#include <cstdlib>

using namespace predict;
static int bad = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(printf("FAILED line %d: %s\n", __LINE__, #x), bad++))
static double rnd() { return rand() / (double)RAND_MAX * 2 - 1; }
static adaptive::Head &h = *new adaptive::Head();

struct Vco {
  float pitch, scale;             // ct per degree of the room
  float chip, board;              // degrees that they get warmer than the room, seconds
  float chipS, boardS;
  float pitchIn, scaleIn;         // ct per degree inside
};
static const Vco V[2] = {{12, -3.9f, 5, 9, 200, 1100, 11, -1.6f}, {13, -3.5f, 6, 8, 260, 1300, 11.5f, -1.55f}};
struct Night {  // one start
  float roomC, rise, off;  // rise = how much the sensor warms up in the rack. off = seconds without power
  float knob;              // ct: somebody turned the tuning
};
// How much colder than when it is warm, as a part: 1 = all the way
static double cold(float off, float s, double t) { return (1 - std::exp(-off / (1.4 * s))) * std::exp(-t / s); }
static float room(const Night &n, double t) { return n.roomC - n.rise * (float)cold(n.off, 1800, t); }
static double wrong(const Night &n, int o, float key, double t) {
  const Vco &v = V[o];
  const double in = -v.chip * cold(n.off, v.chipS, t) - v.board * cold(n.off, v.boardS, t), dT = room(n, t) - 23.5;
  return models::shape(h.base.setup.cal.osc[o], key, NAN, 0) + n.knob + v.pitch * dT + v.pitchIn * in + (v.scale * dT + v.scaleIn * in) * (key - 60) / 12;
}
// Plays a test with the real Runner. messAfter = from this second on every C4, C2 and C6 is nonsense
// restart = at this minute the firmware begins again, with only the file
static std::vector<adaptive::Sweep> play(const Night &n, double minutes, Player *who = nullptr, const Saved *model = nullptr, double messAfter = 1e9, double restart = 1e9) {
  std::vector<adaptive::Sweep> file;
  static adaptive::Runner &r = *new adaptive::Runner;
  r.setup(h.base.setup, h.cfg, who);
  if (who) who->begin(model, adaptive::stopS(h.cfg), 0, 6, adaptive::againS(h.cfg));
  uint32_t ms = 1000;
  const uint32_t zero = 5000;
  for (int id = 0;; id++) {
    const bool last = ms / 60000.0 >= minutes;
    if (ms / 60000.0 >= restart) {
      restart = 1e9, *who = Player(), who->begin(model, adaptive::stopS(h.cfg), 0, 6, adaptive::againS(h.cfg));
      for (const adaptive::Sweep &w : file) who->again(w);
    }
    r.start(id, 1, ms + zero, ms, 0, last);
    uint32_t seq = 1;
    while (r.running()) {
      if (!r.wantsNote()) continue;
      const float hint[2] = {0, 0};
      float v[2];
      const double t = (ms + zero) / 1000.0;
      abtest::Climate c;
      c.rawC = c.filteredC = room(n, t), c.rh = 40, c.rate = room(n, t) - room(n, std::max(0.0, t - 60));
      const int key = r.key();
      r.prepare(c, ms, hint, v);
      const uint16_t dac[2] = {1, 1};
      const bool clip[2] = {false, false};
      const uint32_t s[2] = {seq, seq};
      r.began(s, dac, clip, ms);
      double hz[2], centre[2] = {0, 0};
      for (int o = 0; o < 2; o++) {
        double ct = wrong(n, o, 60 + v[o] * 12, t + 1) + v[o] * 1200 + 0.1 * rnd();
        if (t > messAfter && adaptive::isReference(key)) ct += 80 * rnd();
        hz[o] = 261.6255653 * std::pow(2.0, ct / 1200);
      }
      bool on[2] = {false, false};
      uint32_t from[2] = {0, 0};
      while (!r.wantsNote() && r.running()) {
        ms += 25;
        for (int o = 0; o < 2; o++) {
          r.rough(o, seq + 10, true, hz[o], 2);
          if (r.wantsMeter(o, ms, centre[o])) on[o] = true, from[o] = ms;
          if (!on[o]) continue;
          tonemeter::Point p{};
          p.t = (ms - from[o]) / 1000.0, p.turns = (hz[o] - centre[o]) * p.t, p.level = 0.3f;
          r.add(o, p, ms);
        }
        if (r.tick(ms)) file.push_back(r.sweep());
      }
      seq += 20;
    }
    if (last) return file;
  }
}
static Track *trackOf(const std::vector<adaptive::Sweep> &f, uint32_t id) {
  Track *t = new Track();
  t->clear(), t->session = id, t->warm = 1;
  static Collector &c = *new Collector;
  c.begin(t);
  for (const adaptive::Sweep &w : f) {
    if (w.last) continue;
    for (int i = 0; i < w.n; i++)
      for (int o = 0; o < 2; o++) c.row(adaptsim::rowOf(w, i, o), w.place[i].rawC100 / 100.0f);
  }
  return t;
}

static Saved savedOf(const Track *const *t, int n, int kind, int o) {
  static auto rest = [] { return false; };
  Fitter fit(t, n, rest);
  Saved s;
  memset((void *)&s, 0, sizeof s);
  CHECK(fit.fit(s.m, kind, o, (1 << n) - 1, 23.5f, 12));
  nameIt(s, "Rack <1>\n");
  s.calSum = h.base.setup.cal.sum, s.output = o, s.perCFrom = 1, s.trains = n, s.cold = 3, s.breaks = 2, s.lo = 17, s.hi = 24, s.xLo = 0, s.xHi = 23;
  for (Check &c : s.check) c = {1, 2, 3, 100};
  for (int i = 0; i < n; i++) s.train[i] = t[i]->session;
  seal(s);
  return s;
}

int main() {
  thermal::builtin(h.base.setup.cal);
  h.base.setup.opt.exact = true, h.beganOnMs = 6000, h.cfg = adaptive::Config();
  srand(3);
  const Night N[4] = {{21, 4, 40000, 0}, {22.5f, 2, 10, 12}, {22.8f, 2.4f, 600, 60}, {23, 2.5f, 1802, -20}};
  const Track *t[4];
  for (int i = 0; i < 4; i++) t[i] = trackOf(play(N[i], 90), 100 + i);
  const Saved s[2] = {savedOf(t, 4, STATE, 0), savedOf(t, 4, STATE, 1)};
  CHECK(!*check(s[0]) && !strcmp(s[0].name, "Rack 1"));

  // ---- as text and back: the same bytes. And what is wrong is refused
  {
    Saved b;
    const std::string text = toText(s[1]);
    const std::string err = fromText(text.c_str(), b);
    CHECK(err.empty() && !memcmp(&b, &s[1], sizeof b) && idOf(b) == idOf(s[1]) && isWarmText(text.c_str()));
    std::string windows;
    for (char c : text) windows += c == '\n' ? std::string("\r\n") : std::string(1, c);
    CHECK(fromText(windows.c_str(), b).empty() && !memcmp(&b, &s[1], sizeof b));
    CHECK(!fromText(text.substr(0, text.size() - 30).c_str(), b).empty());
    std::string odd = text;
    odd.replace(odd.find("pitch_tau_0="), 13, "pitch_tau_0=-");
    CHECK(!fromText(odd.c_str(), b).empty());
    CHECK(!fromText("warm_version=9\n", b).empty() && !fromText("", b).empty());
    b = s[0], b.m.refC += 1;
    CHECK(!strcmp(check(b), "damaged"));
    b = s[0], b.played = 5, nameIt(b, "other"), seal(b);
    CHECK(!*check(b) && idOf(b) == idOf(s[0]));
  }
  // ---- does it belong to this oscillator, and how sure is it?
  {
    abtest::Setup now = h.base.setup;
    CHECK(!*fits(s[0], now, 0, false) && *fits(s[0], now, 1, false) && *fits(s[0], now, 0, true));
    now.trim[0] = 1;
    CHECK(*fits(s[0], now, 0, false));
    Saved b = s[0];
    CHECK(sure(b, "", 20, 20).level == Sure::MEDIUM && sure(b, "", 20, 20).n == 1);  // only the real test is missing
    b.played = 7, b.real = {1, 2, 3, 100};
    CHECK(sure(b, "", 20, 20).level == Sure::HIGH_ && sure(b, "", NAN, NAN).n == 0);
    CHECK(sure(b, "", 25, 20).level == Sure::MEDIUM && sure(b, "", 30, 20).level == Sure::LOW_ && sure(b, "", 20, 40).level == Sure::LOW_);
    CHECK(sure(b, "made for another table", 20, 20).level == Sure::NONE);
    b.real.in5 = 90;
    CHECK(sure(b, "", 20, 20).level == Sure::LOW_);
    b = s[0], b.cold = 1, b.perCFrom = 0;
    CHECK(sure(b, "", 20, 20).level == Sure::LOW_);
    b = s[0];
    CHECK(readyAt(b) == 0);
    b.check[2].in5 = 95;
    CHECK(readyAt(b) == 3);
    for (Check &c : b.check) c.rms = 3;
    CHECK(readyAt(b) == -1);
  }
  // ---- really playing it, on a start that it has not seen
  const Night fresh = {20, 3.5f, 30000, 25};
  for (int min : {0, 10, 255}) {
    h.cfg.predict = min == 255 ? adaptive::NEVER : min + 1;
    static Player who;
    srand(5);
    const auto file = play(fresh, 60, &who, s);
    static adaptive::Table table;
    table.clear();
    int early = 0, lines = 0;
    char line[PLAY_LINE];
    static Record rec{RECORD, {s[0], s[1]}};
    int heads = 0;
    for (const char *c = PLAY_HEAD; *c; c++) heads += *c == ',';
    for (const auto &w : file) {
      table.add(w, 0, h.cfg);
      for (int i = 0; i < w.n; i++)
        for (int o = 0; o < 2; o++) {
          const adaptive::Place &p = w.place[i];
          if (!adaptive::isReference(p.key) && !(p.flags & adaptive::flag::PREDICTED)) early++;
          const int len = playLine(line, sizeof line, 1, h, rec, w, i, o);
          int commas = 0;
          for (int c = 0; c < len; c++) commas += line[c] == ',';
          CHECK(commas == heads && line[len - 1] == '\n'), lines++;
        }
    }
    for (int o = 0; o < 2; o++) {
      const auto &a = table.cell[o][adaptive::ALL], &k = table.cell[o][adaptive::KEYS88];
      printf("stop after %3d min, VCO %d: played prediction RMS %.2f, max %.1f (%u notes), 88 keys %.2f. Current %.2f\n", min, o + 1, a[adaptive::ADAPTIVE].rms(), a[adaptive::ADAPTIVE].max,
             (unsigned)a[adaptive::ADAPTIVE].n, k[adaptive::ADAPTIVE].rms(), a[adaptive::CURRENT].rms());
      CHECK(a[adaptive::ADAPTIVE].rms() < 9 && a[adaptive::ADAPTIVE].n > (min == 10 ? 150 : 200) && k[adaptive::ADAPTIVE].n >= 84);
    }
    CHECK(early <= 2 * 5 * 1 && lines > 900);  // only the first round has nothing to go on
    // What was played = what the cross-validation calculates for the same notes
    Model base;
    for (int o = 0; o < 2; o++) {
      static Replay r;
      r.begin(&h, o, &s[o].m, &base, true);
      const int q = min == 0 ? 0 : min == 10 ? 2 : 7;
      double most = 0, sq = 0;
      int n = 0;
      for (const auto &w : file)
        r.sweep(w, [&](int, const adaptive::Place &p, const Errors &x) {
          if (!(p.flags & adaptive::flag::PREDICTED) || !std::isfinite(x.e[q][PREDICTED])) return;
          const double d = x.e[q][PREDICTED] - adaptive::errorOf(p, adaptive::ADAPTIVE, o);
          most = std::max(most, std::fabs(d)), sq += d * d, n++;
        });
      printf("  calculated and played differ by %.2f ct RMS, %.2f at most\n", std::sqrt(sq / n), most);
      CHECK(n > 300 && std::sqrt(sq / n) < 0.6);
    }
  }
  // ---- nothing that is measured after the stop changes what is played. And a restart of the firmware goes on with the same
  h.cfg.predict = 11;
  static Player who;
  std::vector<adaptive::Sweep> f[3];
  for (int i = 0; i < 3; i++) srand(6), f[i] = play(fresh, 40, &who, s, i == 1 ? 700 : 1e9, i == 2 ? 25 : 1e9);
  double mess = 0, again = 0;
  for (size_t i = 0; i < f[0].size(); i++)
    for (int k = 0; k < f[0][i].n; k++)
      for (int o = 0; o < 2; o++) {
        const auto &a = f[0][i].place[k], &b = f[1][std::min(i, f[1].size() - 1)].place[k], &c = f[2][std::min(i, f[2].size() - 1)].place[k];
        if (!(a.flags & adaptive::flag::PREDICTED)) continue;
        mess = std::max(mess, (double)std::fabs(adaptive::predictedCt(a, o) - adaptive::predictedCt(b, o)));
        again = std::max(again, (double)std::fabs(adaptive::predictedCt(a, o) - adaptive::predictedCt(c, o)));
      }
  printf("nonsense after the stop changes it by %.3f ct, a restart by %.3f ct\n", mess, again);
  CHECK(mess < 0.3 && again < 0.3);
  // ---- v3.72.4 one more C4, 15 or 20 minutes after the start: the tuning knob was turned 4 ct since the model learned
  for (int o = 0; o < 2; o++) {
    Night off = fresh;
    off.knob = 4;
    double rms[3], late[3];
    for (int i = 0; i < 3; i++) {
      h.cfg.predict = i ? i == 1 ? adaptive::AGAIN_15 : adaptive::AGAIN_20 : 11;
      CHECK(adaptive::checked(h.cfg).predict == h.cfg.predict && adaptive::stopS(h.cfg) == 600);
      srand(7);
      const auto file = play(off, 60, &who, s);
      static adaptive::Table table;
      table.clear();
      for (const auto &w : file) table.add(w, 0, h.cfg);
      rms[i] = table.cell[o][adaptive::ALL][adaptive::ADAPTIVE].rms(), late[i] = table.cell[o][adaptive::KEYS88][adaptive::ADAPTIVE].mean();
      if (!i) continue;
      srand(7);  // what comes after that one C4 changes nothing, and a restart goes on with it
      const auto bad2 = play(off, 60, &who, s, i == 1 ? 960 : 1260);
      srand(7);
      const auto cut = play(off, 60, &who, s, 1e9, 30);
      double d = 0, e = 0;
      for (size_t k = 0; k < file.size(); k++)
        for (int q = 0; q < file[k].n; q++) {
          const auto &a = file[k].place[q];
          if (!(a.flags & adaptive::flag::PREDICTED)) continue;
          d = std::max(d, (double)std::fabs(adaptive::predictedCt(a, o) - adaptive::predictedCt(bad2[k].place[q], o)));
          if (k < cut.size()) e = std::max(e, (double)std::fabs(adaptive::predictedCt(a, o) - adaptive::predictedCt(cut[k].place[q], o)));
        }
      printf("one more C4 after %d min, VCO %d: nonsense later changes it by %.3f ct, a restart by %.3f\n", i == 1 ? 15 : 20, o + 1, d, e);
      CHECK(d < 0.3 && e < 0.3);
    }
    printf("  RMS 10 min %.2f, + C4 at 15 %.2f, at 20 %.2f. Mean of the 88 keys %+.2f %+.2f %+.2f\n", rms[0], rms[1], rms[2], late[0], late[1], late[2]);
  }
  h.cfg.predict = 150;  // (an old file with 149 minutes stays what it was)
  CHECK(adaptive::checked(h.cfg).predict == 150 && adaptive::stopS(h.cfg) == 149 * 60);
  // Without a model (a normal three-point test) everything is as it was
  h.cfg.predict = 0;
  srand(6);
  const auto normal = play(fresh, 10);
  for (const auto &w : normal)
    for (int i = 0; i < w.n; i++) CHECK(!(w.place[i].flags & adaptive::flag::PREDICTED));
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad != 0;
}
