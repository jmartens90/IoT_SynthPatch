#include "models.h"

#include <LittleFS.h>
#include <SD.h>

#include "datalog.h"
#include "octdrift_task.h"
#include "psram_alloc.h"
#include "tftbus.h"
#include "thermalcal.h"
#include "thermstate.h"
#include "voct.h"

namespace models {
static SemaphoreHandle_t mtx;  // guards everything in Shared
struct Guard {
  Guard() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(mtx); }
};
struct Shared {
  Job job;
  Table table;
  Stored stored[OSCS];
  Plans plans;
  Cross cross;
  WarmStored warm[OSCS];
};
static Shared &sh() {
  static Shared &s = inPsram<Shared>();
  return s;
}
static volatile bool stopIt = false;

// ---------------------------------------------------------------- the profiles
static const char *EXT[3] = {".prf", ".bak", ".new"};
static String pathOf(int o, int slot) { return "/profile/vco" + String(o + 1) + EXT[slot]; }
struct Place {  // the card (it shares its wires with the screen) or the flash
  const bool sd = datalog::sdPresent();
  voct::Busy busy{"thermal profile"};
  Place() {
    if (sd) tftbus::lock();
  }
  ~Place() {
    if (sd) tftbus::unlock();
  }
  fs::FS &fs() { return sd ? (fs::FS &)SD : (fs::FS &)LittleFS; }
};
static bool load(int o, int slot, Profile &p) {
  Place at;
  if (!at.fs().exists(pathOf(o, slot))) return false;
  File f = at.fs().open(pathOf(o, slot), FILE_READ);
  const size_t got = f ? f.read((uint8_t *)&p, sizeof p) : 0;
  if (got == OLD_SIZE && !upgrade(p)) return false;  // (saved by 3.63)
  return (got == sizeof p || got == OLD_SIZE) && !*check(p) && p.output == o;
}
static String warmPath(int o, int slot) { return "/profile/warm" + String(o + 1) + EXT[slot]; }
static bool write(const String &path, const void *p, size_t size) {  // first a whole new file, then the old one goes
  Place at;
  const String tmp = path + "~";
  at.fs().mkdir("/profile");
  File f = at.fs().open(tmp, FILE_WRITE);
  const bool ok = f && f.write((const uint8_t *)p, size) == size;
  f.close();
  if (!ok) return false;
  if (at.fs().exists(path)) at.fs().remove(path);
  return at.fs().rename(tmp, path);
}
static void drop(const String &path) {
  Place at;
  if (at.fs().exists(path)) at.fs().remove(path);
}
static bool put(int o, int slot, const Profile &p) {
  if (!write(pathOf(o, slot), &p, sizeof p)) return false;
  Guard lk;
  sh().stored[o].p[slot] = p, sh().stored[o].have[slot] = true;
  return true;
}
static bool loadWarm(int o, int slot, predict::Saved &p) {
  Place at;
  if (!at.fs().exists(warmPath(o, slot))) return false;
  File f = at.fs().open(warmPath(o, slot), FILE_READ);
  return f && f.read((uint8_t *)&p, sizeof p) == sizeof p && !*predict::check(p) && p.output == o;
}
static bool putWarm(int o, int slot, const predict::Saved &p) {
  if (!write(warmPath(o, slot), &p, sizeof p)) return false;
  Guard lk;
  sh().warm[o].p[slot] = p, sh().warm[o].have[slot] = true;
  return true;
}
void begin() {
  mtx = xSemaphoreCreateMutex();
  for (int o = 0; o < OSCS; o++) {
    Stored &s = sh().stored[o];
    for (int i = 0; i < 3; i++) s.have[i] = load(o, i, s.p[i]);
    // Damaged or half written? Then the one before that is used again
    if (!s.have[USED] && s.have[BEFORE]) s.p[USED] = s.p[BEFORE], s.have[USED] = true;
    WarmStored &w = sh().warm[o];
    for (int i = 0; i < 3; i++) w.have[i] = loadWarm(o, i, w.p[i]);
    if (!w.have[USED] && w.have[BEFORE]) w.p[USED] = w.p[BEFORE], w.have[USED] = true;
  }
}
Stored stored(int o) {
  Guard lk;
  return sh().stored[o];
}
static const abtest::Setup &setupNow() {  // of the web task only
  static abtest::Setup &s = inPsram<abtest::Setup>();
  thermalcal::frozen(s.cal, s.trim);
  return s;
}
const char *fitsNow(const Profile &p, int o) { return fits(p, setupNow(), o, voct::swapped()); }
bool use(int o) {
  const Stored s = stored(o);
  if (!s.have[FRESH] || !enoughColdStarts(s.p[FRESH]) || (s.have[USED] && !put(o, BEFORE, s.p[USED])) || !put(o, USED, s.p[FRESH])) return false;
  forget(o);
  return true;
}
bool back(int o) {
  const Stored s = stored(o);
  return s.have[BEFORE] && s.have[USED] && put(o, USED, s.p[BEFORE]) && put(o, BEFORE, s.p[USED]);
}
void forget(int o) {
  drop(pathOf(o, FRESH));
  Guard lk;
  sh().stored[o].have[FRESH] = false;
}
WarmCopy warmStored(int o) {
  WarmCopy c;  // (made before the lock: taking memory can be slow)
  Guard lk;
  *c.operator->() = sh().warm[o];
  return c;
}
const char *warmFits(const predict::Saved &s, int o) { return predict::fits(s, setupNow(), o, voct::swapped()); }
bool warmUse(int o) {
  WarmCopy s = warmStored(o);
  if (!s->have[FRESH] || (s->have[USED] && !putWarm(o, BEFORE, s->p[USED])) || !putWarm(o, USED, s->p[FRESH])) return false;
  warmForget(o);
  return true;
}
bool warmBack(int o) {
  WarmCopy s = warmStored(o);
  return s->have[BEFORE] && s->have[USED] && putWarm(o, USED, s->p[BEFORE]) && putWarm(o, BEFORE, s->p[USED]);
}
void warmForget(int o) {
  drop(warmPath(o, FRESH));
  Guard lk;
  sh().warm[o].have[FRESH] = false;
}
bool warmName(int o, int slot, const char *name) {
  WarmCopy s = warmStored(o);
  if (!s->have[slot]) return false;
  predict::nameIt(s->p[slot], name), predict::seal(s->p[slot]);
  return putWarm(o, slot, s->p[slot]);
}
const char *warmToPlay(const abtest::Setup &now, predict::Saved p[OSCS]) {
  for (int o = 0; o < OSCS; o++) {
    WarmCopy s = warmStored(o);
    int got = -1;
    for (int slot : {FRESH, USED})
      if (got < 0 && s->have[slot] && !*predict::fits(s->p[slot], now, o, voct::swapped())) got = slot;
    if (got < 0) return s->have[FRESH] || s->have[USED] ? "The warm-up model is of another table, trim or jack" : "No warm-up model yet: do a cross-validation";
    p[o] = s->p[got];
  }
  return "";
}
void warmPlayed(int o, const predict::Saved &played, uint32_t session, uint8_t stopMin, const predict::Check &c) {
  WarmCopy s = warmStored(o);
  for (int slot = 0; slot < 3; slot++) {
    if (!s->have[slot] || predict::idOf(s->p[slot]) != predict::idOf(played)) continue;
    predict::Saved &p = s->p[slot];
    p.played = session, p.playedMin = stopMin, p.real = c, predict::seal(p);
    putWarm(o, slot, p);
  }
}
std::string import(const char *text) {
  if (predict::isWarmText(text)) {
    predict::Saved s;
    const std::string err = predict::fromText(text, s);
    return !err.empty() ? err : putWarm(s.output, FRESH, s) ? "" : "Could not save it";
  }
  Profile p;
  const std::string err = fromText(text, p);
  if (!err.empty()) return err;
  return put(p.output, FRESH, p) ? "" : "Could not save it";
}

// ---------------------------------------------------------------- letting the others work
// v3.69: this task runs on core 0, next to the WiFi. Below it is only the idle task, and that one must run now and then,
// or the watchdog restarts the module. So nothing here may calculate for long: every loop calls rest(), and after
// SLICE_MS of work that really sleeps for a moment. Before, only the end of a sweep did, and reading a long test did not.
// True = stop: somebody cancelled it, or a test wants to begin (measuring is more important).
static constexpr uint32_t SLICE_MS = 10;
struct Work;
static Work *work = nullptr;  // of the task, nullptr = it doesn't run (a download uses the same readers)
static uint32_t sliceMs = 0, longestMs = 0;
static volatile bool forTest = false;
static bool rest() {
  if (!work) return stopIt;
  const uint32_t ran = millis() - sliceMs;
  if (ran >= SLICE_MS) {
    longestMs = std::max(longestMs, ran);
    vTaskDelay(1);
    sliceMs = millis();
    if (octdrift::active() && !stopIt) forTest = stopIt = true;
  }
  return stopIt;
}

// ---------------------------------------------------------------- reading a test, from the first note to the last
struct Test {
  uint32_t session = 0;
  abtest::Setup setup;
  startup::Info boot;  // of the note that comes now
};
struct Feed {
  std::function<void()> begin;                 // the setup is known
  std::function<void()> power;                 // the power was off in the middle of the test
  std::function<void(double t, float c)> temp;
  std::function<void(const Row &, const Where &)> row;
  std::function<void(int n)> sweep;            // one is ready
};
static void places(const abtest::Place *p, int n, const std::function<int(int)> &keyOf, const std::function<bool(int)> &counts, double base, double on,
                   Where w, const Feed &to) {
  for (int s = 0; s < n && !rest(); s++) {
    if (!abtest::done(p[s])) continue;
    const bool compFirst = p[s].flags & abtest::flag::COMP_FIRST;
    auto temp = [&](int way) {
      if (p[s].rawC100[way] != INT16_MIN) to.temp(base + p[s].p[way][0].atMs / 1000.0, p[s].rawC100[way] / 100.0f);
    };
    if (compFirst) temp(abtest::COMP);
    temp(abtest::RAW);
    for (int o = 0; o < OSCS; o++) {
      const Row r = rowOf(p[s], keyOf(s), o, base, on, counts(s));
      Where q = w;
      if (rest()) return;
      if (w.unix) q.unix = w.unix + p[s].p[abtest::RAW][o].atMs / 1000;
      q.rawC = p[s].rawC100[abtest::RAW] == INT16_MIN ? NAN : p[s].rawC100[abtest::RAW] / 100.0f;
      q.saturated = (p[s].p[0][o].flags | p[s].p[1][o].flags) & keydrift::flag::CLIPPED;
      to.row(r, q);
    }
    if (!compFirst) temp(abtest::COMP);
  }
}
static void byHand(Test &t) {  // v3.69: you filled in the real time without power
  const int32_t s = thermstate::offOf(t.session);
  if (s >= 0) t.boot.offByHand(s);
}
static bool readWarm(uint32_t id, Test &t, const Feed &to) {
  static auto &h = inPsram<warmup::Head>();  // (one reader at a time, see `reading`)
  uint32_t onUnix = 0;
  octdrift::WarmReader look;  // (only until the clock is known)
  look.enough = [&] { return onUnix || rest(); };
  look.mark = [&](const warmup::Mark &m) {
    if (m.unix && !onUnix) onUnix = m.unix - m.sinceOnMs / 1000;
  };
  if (!octdrift::readWarm(id, h, look)) return false;
  t.session = id, t.setup = h.setup, t.boot = h.start, t.boot.onUnix = onUnix;
  byHand(t);
  to.begin();
  int n = 0;
  octdrift::WarmReader r;
  r.enough = rest;
  r.sweep = [&](const warmup::Sweep &w) {
    if (stopIt) return;
    Where at;
    const double on = w.sinceOnMs / 1000.0;
    at.session = id, at.sweep = w.id, at.unix = onUnix ? onUnix + (uint32_t)on : 0;
    places(w.place, warmup::PLACES, [](int s) { return warmup::KEY[s]; }, [](int s) { return warmup::KEY[s] != REF; }, on, on, at, to);
    to.sweep(++n);
  };
  return octdrift::readWarm(id, h, r);
}
static uint32_t onUnixOf(uint32_t id, adaptive::Head &h) {  // when the power was switched on. 0 = never known
  uint32_t onUnix = 0;
  octdrift::AdaptReader look;
  look.enough = [&] { return onUnix || rest(); };
  look.mark = [&](const warmup::Mark &m) {
    if (m.unix && !onUnix) onUnix = m.unix - m.sinceOnMs / 1000;
  };
  h.base.magic = 0;
  octdrift::readAdapt(id, h, look);
  return onUnix;
}
static bool readAdp(uint32_t id, Test &t, const Feed &to) {  // v3.64 (without the 88 keys: those have no raw notes)
  static auto &h = inPsram<adaptive::Head>();
  const uint32_t onUnix = onUnixOf(id, h);
  if (h.base.magic != adaptive::HEAD) return false;
  t.session = id, t.setup = h.base.setup, t.boot = h.base.start, t.boot.onUnix = onUnix;
  byHand(t);
  to.begin();
  int n = 0;
  octdrift::AdaptReader r;
  r.enough = rest;
  r.sweep = [&](const adaptive::Sweep &w) {
    if (stopIt || w.last) return;
    Where at;
    at.session = id, at.sweep = w.id;
    for (int i = 0; i < w.n; i++) {
      const adaptive::Place &p = w.place[i];
      if (rest()) return;
      if (!adaptive::done(p)) continue;
      const bool known = p.rawC100 != INT16_MIN;
      if (known) to.temp((w.sinceOnMs + p.p[adaptive::RAW][0].atMs) / 1000.0, p.rawC100 / 100.0f);
      for (int o = 0; o < OSCS; o++) {
        const Row q = adaptsim::rowOf(w, i, o);
        at.unix = onUnix ? onUnix + (uint32_t)q.onS : 0;
        at.rawC = known ? p.rawC100 / 100.0f : NAN;
        at.saturated = (p.p[adaptive::RAW][o].flags | p.p[adaptive::CURRENT][o].flags) & keydrift::flag::CLIPPED;
        to.row(q, at);
      }
    }
    to.sweep(++n);
  };
  return octdrift::readAdapt(id, h, r);
}
static bool readAb(uint32_t id, Test &t, const Feed &to) {
  static auto &h = inPsram<abtest::Head>();
  if (!octdrift::readAb(id, h, {})) return false;
  t.session = id, t.setup = h.setup, t.boot = startup::Info();
  to.begin();
  // When was the power switched on? Only known for tests since 3.62, with an SD card
  const uint32_t lasts = h.base.cfg.durationS ? h.base.cfg.durationS + 86400 : 40 * 86400;
  const auto boots = thermstate::boots(id > 86400 ? id - 3600 : 0, id + lasts);
  uint32_t on = 0;
  auto onAt = [&](uint32_t unix) {
    const thermstate::Boot *b = nullptr;
    for (const auto &x : boots)
      if (x.onUnix <= unix) b = &x;
    if (!b) return (double)NAN;
    if (on && b->onUnix > on + 60) to.power();
    if (!on || b->onUnix > on + 60) on = b->onUnix;  // (a restart of the firmware: a second more or less)
    t.boot.bootId = b->id, t.boot.powerOn = 1, t.boot.onUnix = on, t.boot.tempC = b->tempC;
    return (double)unix - on;
  };
  int n = 0;
  octdrift::AbReader r;
  r.enough = rest;
  r.sweep = [&](const abtest::Sweep &w) {
    if (stopIt) return;
    Where at;
    at.session = id, at.sweep = w.id, at.unix = w.t;
    places(w.place, abtest::PLACES, [&](int s) { return abtest::keyOf(w.down(), s); }, [](int s) { return !abtest::isRef(s); }, w.t, onAt(w.t), at, to);
    to.sweep(++n);
  };
  r.check = [&](const abtest::Check &c) {
    if (stopIt) return;
    Where at;
    at.session = id, at.unix = c.t;
    places(&c.place, 1, [](int) { return REF; }, [](int) { return false; }, c.t, onAt(c.t), at, to);
  };
  return octdrift::readAb(id, h, r);
}
static bool readTest(uint32_t id, Test &t, const Feed &to) {
  for (uint32_t s : octdrift::warmSessions())
    if (s == id) return readWarm(id, t, to);
  for (uint32_t s : octdrift::adaptSessions())
    if (s == id) return readAdp(id, t, to);
  for (const auto &s : octdrift::sessions())
    if (s.id == id && s.ab) return readAb(id, t, to);
  return false;
}
// One reader at a time: the task, or a download
static volatile bool reading = false;

// The profile to use for a test: false = none fits, then p is that of the table
static bool profileFor(const abtest::Setup &s, int o, bool fresh, Profile &p) {
  const Stored st = stored(o);
  const int slot = fresh && st.have[FRESH] ? FRESH : USED;
  if (st.have[slot] && !*fits(st.p[slot], s, o, voct::swapped())) return p = st.p[slot], true;
  p = blank(s, o, voct::swapped());
  return false;
}

// ---------------------------------------------------------------- the work
struct Work {
  Test test;
  Learner learner;
  Evaluator eval[OSCS][KINDS];
  Profile prof[OSCS][KINDS], got[OSCS];
  Score score[OSCS][PARTS][MODELS];
  Table table;
  uint32_t check = 0, train[8] = {};
  int trains = 0;
  bool fresh = false, learn = false, plans = false, cross = false;
  int kind = -1;  // v3.72 cross: only this kind of warm-up. -1 = the best one
};

static void say(const char *fmt, ...) {
  char b[sizeof Job::text];
  va_list a;
  va_start(a, fmt);
  vsnprintf(b, sizeof b, fmt, a);
  va_end(a);
  thermstate::job(b);  // (in the list of starts, if it goes wrong here)
  Guard lk;
  strcpy(sh().job.text, b);
}
static Cell cellOf(const Score &s) { return {s.n, s.rms(), s.p95(), s.max, s.within5()}; }
static void progress(const char *what, int n) {
  if (n % 5 == 0) say("%s, round %d", what, n);
  rest();
}

static bool doCompare(Work &w) {
  for (auto &a : w.score)
    for (auto &b : a)
      for (Score &s : b) s.clear();
  Table &t = w.table;
  t.session = 0;
  double sq[OSCS] = {};
  uint32_t n[OSCS] = {};
  auto begin = [&] {
    for (int o = 0; o < OSCS; o++) t.own[o] = profileFor(w.test.setup, o, w.fresh, w.prof[o][0]), w.eval[o][0].begin(&w.test.setup, o, w.prof[o][0]);
  };
  Feed to;
  to.begin = to.power = begin;
  to.temp = [&](double at, float c) { w.eval[0][0].temp(at, c), w.eval[1][0].temp(at, c); };
  to.row = [&](const Row &r, const Where &) {
    const Out x = w.eval[r.o][0].row(r);
    if (!r.counts || !r.pair()) return;  // every model gets the same notes, or the numbers can't be compared
    const uint8_t parts = partsOf(r);
    for (int p = 0; p < PARTS; p++)
      if (parts >> p & 1)
        for (int m = 0; m < MODELS; m++) w.score[r.o][p][m].add(x.err[m]);
    const double d = x.err[SIMULATED] - x.err[CURRENT];
    if (std::isfinite(d)) sq[r.o] += d * d, n[r.o]++;
  };
  to.sweep = [](int k) { progress("Comparing", k); };
  if (!readTest(w.check, w.test, to)) return say("That test can't be read"), false;
  if (stopIt) return false;
  t.session = w.check, t.fresh = w.fresh;
  for (int o = 0; o < OSCS; o++) {
    t.check[o] = n[o] ? std::sqrt(sq[o] / n[o]) : NAN;
    for (int p = 0; p < PARTS; p++)
      for (int m = 0; m < MODELS; m++) t.cell[o][p][m] = cellOf(w.score[o][p][m]), rest();
  }
  if (stopIt) return false;
  Guard lk;
  sh().table = t;
  return true;
}

static bool doLearn(Work &w) {
  Feed to;
  int nth = 0;
  float trim[OSCS] = {};
  uint32_t sum = 0;
  bool mixed = false;
  w.learner.begin();
  to.begin = [&] {
    const abtest::Setup &s = w.test.setup;
    if (nth && (s.cal.sum != sum || std::fabs(s.trim[0] - trim[0]) > 0.005f || std::fabs(s.trim[1] - trim[1]) > 0.005f)) mixed = true;
    sum = s.cal.sum, trim[0] = s.trim[0], trim[1] = s.trim[1];
    w.learner.beginTest(&s);
  };
  to.power = [] {};
  to.temp = [&](double at, float c) { w.learner.temp(at, c); };
  to.row = [&](const Row &r, const Where &) { w.learner.row(r); };
  char what[24];
  to.sweep = [&](int k) { progress(what, k); };
  for (nth = 0; nth < w.trains; nth++) {
    snprintf(what, sizeof what, "Learning, test %d of %d", nth + 1, w.trains);
    if (!readTest(w.train[nth], w.test, to)) return say("A test can't be read"), false;
    if (stopIt) return false;
    w.learner.endTest(startup::kind(w.test.boot) != startup::State::WarmRestart);
  }
  bool coldCheck = false;
  // Checking: how well would playing without any measurement go, in a test that it has never seen?
  const int kinds = w.learner.cold() ? KINDS : LAG_WARM;
  to.begin = [&] {
    const abtest::Setup &s = w.test.setup;
    mixed |= s.cal.sum != sum || std::fabs(s.trim[0] - trim[0]) > 0.005f || std::fabs(s.trim[1] - trim[1]) > 0.005f;
    for (int o = 0; o < OSCS; o++) {
      Profile old;
      profileFor(s, o, false, old);
      for (int k = 0; k < kinds; k++) w.prof[o][k] = w.learner.result(old, o, (Kind)k, rest), w.score[o][0][k].clear();
    }
    to.power();
  };
  to.power = [&] {
    for (int o = 0; o < OSCS; o++)
      for (int k = 0; k < kinds; k++) w.eval[o][k].begin(&w.test.setup, o, w.prof[o][k], 0, true);
  };
  to.temp = [&](double at, float c) {
    for (auto &e : w.eval)
      for (int k = 0; k < kinds; k++) e[k].temp(at, c);
  };
  to.row = [&](const Row &r, const Where &) {
    coldCheck |= r.onS < 900 && startup::kind(w.test.boot) != startup::State::WarmRestart;
    for (int k = 0; k < kinds && !rest(); k++) {
      const Out x = w.eval[r.o][k].row(r);
      if (r.counts && r.pair()) w.score[r.o][0][k].add(x.err[PLAYBACK]);
    }
  };
  to.sweep = [](int k) { progress("Checking", k); };
  if (!readTest(w.check, w.test, to)) return say("The test for the check can't be read"), false;
  if (stopIt) return false;
  if (mixed) return say("These tests used other tables or trims: choose equal ones"), false;
  for (int o = 0; o < OSCS; o++) {
    const Score *s = w.score[o][0];
    if (s[0].n < 50) return say("VCO %d has too few good notes in the check", o + 1), false;
    const int k = choose(s, kinds);
    Profile &p = w.got[o] = w.prof[o][k];
    p.rms = s[k].rms(), p.p95 = s[k].p95(), p.max = s[k].max, p.within5 = s[k].within5();
    p.learnedAt = time(nullptr), p.checkedOn = w.check, p.valid = 1;
    p.coldCheck = coldCheck;
    for (int i = 0; i < 8; i++) p.train[i] = i < w.trains ? w.train[i] : 0;
    seal(p);
    if (*check(p)) return say("VCO %d: %s", o + 1, check(p)), false;
    Guard lk;
    Job &j = sh().job;
    j.kinds = kinds, j.chosen[o] = k, j.haveKinds = o == OSCS - 1;
    for (int i = 0; i < kinds; i++) j.kind[o][i] = cellOf(s[i]);
  }
  for (int o = 0; o < OSCS; o++)
    if (!put(o, FRESH, w.got[o])) return say("The profile can't be saved"), false;
  w.fresh = true;
  return doCompare(w);
}

// v3.64 the plans of adaptsim.h, for one three-point test
struct Planner {
  adaptive::Head h;
  adaptsim::Simulator sim[OSCS];
  Profile prof[OSCS];
  bool own[OSCS], warm[OSCS];
  bool begin(uint32_t id) {
    onUnixOf(id, h);
    if (h.base.magic != adaptive::HEAD) return false;
    for (int o = 0; o < OSCS; o++) {
      own[o] = profileFor(h.base.setup, o, false, prof[o]);
      warm[o] = own[o] && enoughColdStarts(prof[o]) && !sawTest(prof[o], id);
      sim[o].begin(&h, o, prof[o], own[o], warm[o]);
      warm[o] = sim[o].warm();
    }
    return true;
  }
};
static Planner &planner() {
  static Planner &p = inPsram<Planner>();
  return p;
}
static bool doPlans(Work &w) {
  Planner &p = planner();
  static adaptive::Table &seen = inPsram<adaptive::Table>();
  seen.clear();
  auto *all = (adaptsim::Results *)heap_caps_malloc(sizeof(adaptsim::Results), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);  // 135 KB
  if (!all) return say("Not enough memory now"), false;
  all->clear();
  int n = 0;
  octdrift::AdaptReader r;
  r.enough = rest;
  r.sweep = [&](const adaptive::Sweep &x) {
    if (stopIt) return;
    seen.add(x, adaptive::originS(p.h), p.h.cfg);
    for (auto &s : p.sim) s.sweep(x, all, [](const adaptive::Place &, const adaptsim::Errors &) { rest(); });
    progress("Calculating", ++n);
  };
  const bool ok = p.begin(w.check) && octdrift::readAdapt(w.check, p.h, r);
  if (ok && !stopIt) {
    static Plans &t = inPsram<Plans>();  // first everything here: nobody may wait for the lock while this calculates
    t.session = w.check, t.measured = seen;
    for (int o = 0; o < OSCS; o++) {
      t.own[o] = p.own[o], t.warm[o] = p.warm[o];
      for (int k = 0; k < 2; k++) t.check[o][k] = all->diffs[o] && !(k && p.h.cfg.predict) ? std::sqrt(all->diff[o][k] / all->diffs[o]) : NAN;
      for (int a = 0; a < adaptive::PERIODS; a++)
        for (int k = 0; k < adaptsim::PLANS; k++) {
          const adaptive::Tally &c = all->cell[o][a][k];
          t.cell[o][a][k] = {c.n, c.rms(), c.p95(), c.n ? c.max : NAN, c.within(2)};
          rest();
        }
    }
    if (!stopIt) {
      Guard lk;
      sh().plans = t;
    }
  }
  free(all);
  if (!ok) say("That test can't be read");
  return ok && !stopIt;
}

// v3.70 the cross-validation. First every test becomes a short Track. Then, for every test: choose and learn with the
// others, and replay this one with that. It is read twice, and nothing that it says goes into the learning for itself
struct Crosser {
  predict::Track track[predict::SESSIONS];
  predict::Collector collect;
  predict::Predictor predictor;
  predict::Replay replay[OSCS];
  adaptive::Head head;
  Cross out;
  Profile prof[OSCS];
  predict::Model now[OSCS];
  predict::Saved fresh[OSCS];
  struct Sums {
    adaptive::Tally t[predict::STOPS][predict::CHECKS];
  } notes[2][OSCS], keys[2][OSCS];  // of this test, and of all
};
static void startReplay(Crosser &c, int i) {
  for (int o = 0; o < OSCS; o++) {
    c.out.one[i].own[o] = profileFor(c.head.base.setup, o, false, c.prof[o]);
    predict::Model *now = c.now;
    now[o] = predict::nowOf(c.prof[o], c.out.one[i].own[o], c.head.base.setup.cal.osc[o]);
    c.replay[o].begin(&c.head, o, &c.out.model[i][o], &now[o], c.out.one[i].warm);
  }
}
static int marksOf(uint32_t id, adaptive::Head &h) {  // restarts of the firmware in the middle of a three-point test
  uint32_t boot = 0;
  int n = -1;
  octdrift::AdaptReader r;
  r.enough = rest;
  r.mark = [&](const warmup::Mark &m) {
    if (m.bootId != boot) boot = m.bootId, n++;
  };
  return octdrift::readAdapt(id, h, r) ? std::max(0, n) : 0;
}
// (of its own, because this task has a small stack)
static bool __attribute__((noinline)) keepFresh(Crosser &c) {
  const Cross &x = c.out;
  for (int o = 0; o < OSCS; o++) {
    predict::Saved &s = c.fresh[o];
    for (int q = 0; q < predict::STOPS; q++) {
      const Cell &y = x.notes[Cross::ALL][o][q][predict::PREDICTED];
      s.check[q] = {y.rms, y.p95, y.max, y.within5};
    }
    predict::seal(s);
    if (const char *why = predict::check(s); *why) return say("VCO %d: the model is %s", o + 1, why), false;
    // Learned the same thing again? Then its name and its real test stay
    const WarmCopy old = warmStored(o);
    for (int slot : {USED, FRESH})
      if (old->have[slot] && predict::idOf(old->p[slot]) == predict::idOf(s)) {
        memcpy(s.name, old->p[slot].name, sizeof s.name), s.played = old->p[slot].played, s.playedMin = old->p[slot].playedMin, s.real = old->p[slot].real;
        predict::seal(s);
      }
    if (!putWarm(o, FRESH, s)) return say("The model can't be saved"), false;
  }
  return true;
}
static bool crossWith(Work &w, Crosser &c) {
  Cross &x = c.out;
  const auto three = octdrift::adaptSessions();
  auto isThree = [&](uint32_t id) { return std::find(three.begin(), three.end(), id) != three.end(); };
  x.n = w.trains;
  // The newest three-point test says which table and trim count
  uint32_t lead = 0, sum = 0;
  float trim[OSCS] = {};
  for (int i = 0; i < x.n; i++)
    if (isThree(w.train[i])) lead = std::max(lead, w.train[i]);
  if (!lead) return say("Choose three-point tests (the Adaptive VCO card)"), false;
  c.head.base.magic = 0;
  octdrift::AdaptReader look;
  look.enough = [] { return true; };
  if (!octdrift::readAdapt(lead, c.head, look)) return say("A test can't be read"), false;
  sum = c.head.base.setup.cal.sum;
  for (int o = 0; o < OSCS; o++) trim[o] = c.head.base.setup.trim[o];
  const float refC = c.head.base.setup.cal.osc[0].refTemp;

  // 1. reading
  const predict::Track *list[predict::SESSIONS];
  int from[predict::SESSIONS], n = 0, scored = 0;
  for (int i = 0; i < x.n; i++) {
    Cross::One &one = x.one[i];
    predict::Track &t = c.track[i];
    one.session = w.train[i], t.clear(), t.session = one.session;
    bool other = false, begun = false;
    Feed to;
    to.begin = [&] {
      const abtest::Setup &s = w.test.setup;
      other = s.cal.sum != sum;
      for (int o = 0; o < OSCS; o++) other |= std::fabs(s.trim[o] - trim[o]) > 0.005f;
      c.collect.begin(&t, other);
    };
    to.power = [&] { one.cut = true, c.collect.power(); };
    to.temp = [](double, float) {};
    to.row = [&](const Row &r, const Where &at) {
      if (!begun) begun = true, one.boot = w.test.boot, t.warm = w.test.boot.powerOn && std::isfinite(r.onS) && r.onS < 600, one.warm = t.warm;
      c.collect.row(r, at.rawC);
    };
    char what[24];
    snprintf(what, sizeof what, "Reading test %d of %d", i + 1, x.n);
    to.sweep = [&](int k) { progress(what, k); };
    if (!readTest(one.session, w.test, to)) return say("A test can't be read"), false;
    if (stopIt) return false;
    one.scored = isThree(one.session);
    one.cut |= c.collect.over();
    if (one.scored) one.interrupted = (uint8_t)std::min(99, marksOf(one.session, c.head));
    for (int o = 0; o < OSCS; o++) one.x[o] = t.x[o];
    if (other && (t.warm || isThree(one.session))) one.left = "another table or scale trim";
    else if (t.n[0] < 10 || t.n[1] < 10) one.left = "too few good notes";
    one.pitchOnly = other;
    if (*one.left) one.scored = false;
    else list[n] = &t, from[n++] = i, scored += one.scored;
  }
  if (scored < 2) return say("It needs two three-point tests that fit together"), false;

  // 2. learning
  using Fit = predict::Fitter<bool (*)()>;
  void *mem = heap_caps_malloc(sizeof(Fit), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) return say("Not enough memory now. Load a small patch first"), false;
  Fit *fit = new (mem) Fit(list, n, rest);
  bool ok = true;
  for (int o = 0; o < OSCS && ok; o++) {
    say("VCO %d: comparing the kinds of warm-up", o + 1);
    float cost[predict::SESSIONS + 1][predict::KINDS];
    float &perC = x.perC[o] = fit->perDegree(o);
    x.perCFrom[o] = std::isfinite(perC);
    if (!x.perCFrom[o]) {  // the profile in use, if it did not learn from one of these tests
      Profile p;
      bool may = profileFor(c.head.base.setup, o, false, p);
      for (int i = 0; i < x.n; i++) may = may && !sawTest(p, w.train[i]);
      if (may) perC = p.pitchCt, x.perCFrom[o] = 2;
    }
    ok = predict::costs(*fit, list, n, o, refC, perC, cost, c.predictor, rest);
    for (int k = 0; k < predict::KINDS; k++) x.cost[o][k] = cost[n][k];
    auto choose = [&](const float *k) { return (uint8_t)(w.kind >= 0 ? w.kind : predict::simplest(k)); };
    x.best[o] = choose(cost[n]);
    for (int i = 0; i < n && ok; i++) {
      Cross::One &one = x.one[from[i]];
      one.kind[o] = choose(cost[i]);
      if (one.scored) ok = fit->fit(x.model[from[i]][o], one.kind[o], o, ((1u << n) - 1) & ~(1u << i), refC, x.perC[o]);
    }
  }
  // And the one to keep: with everything
  for (int o = 0; o < OSCS && ok; o++) {
    predict::Saved &s = c.fresh[o];
    memset((void *)&s, 0, sizeof s);
    ok = fit->fit(s.m, x.best[o], o, (1u << n) - 1, refC, x.perC[o]);
    s.calSum = sum, s.trim = trim[o], s.output = o, s.swapped = voct::swapped(), s.perCFrom = x.perCFrom[o], s.learnedAt = time(nullptr);
    s.lo = s.xLo = 1e9f, s.hi = s.xHi = -1e9f;
    for (int i = 0; i < n; i++) {
      const predict::Track &t = *list[i];
      const uint32_t off = x.one[from[i]].boot.offS();
      s.train[s.trains++] = t.session;
      if (t.warm && off != startup::UNKNOWN_S) (off >= predict::COLD_S ? s.cold : s.breaks)++;
      if (t.warm && std::isfinite(t.x[o])) s.xLo = std::min(s.xLo, t.x[o]), s.xHi = std::max(s.xHi, t.x[o]);
      for (int k = 0; k < t.n[o]; k++)
        if (std::isfinite(t.p[o][k].c)) s.lo = std::min(s.lo, t.p[o][k].c), s.hi = std::max(s.hi, t.p[o][k].c);
    }
  }
  free(mem);
  if (stopIt) return false;
  if (!ok) return say("These tests teach too little: add one"), false;

  // 3. and now each one with the model that never saw it
  memset((void *)c.notes, 0, sizeof c.notes), memset((void *)c.keys, 0, sizeof c.keys);
  for (int i = 0; i <= x.n; i++) {
    const bool all = i == x.n;
    if (!all && !x.one[i].scored) continue;
    if (!all) {
      memset((void *)&c.notes[0], 0, sizeof c.notes[0]), memset((void *)&c.keys[0], 0, sizeof c.keys[0]);
      octdrift::AdaptReader r;
      r.enough = rest;
      bool first = true;
      int k = 0;
      r.sweep = [&](const adaptive::Sweep &s) {
        if (stopIt) return;
        if (first) startReplay(c, i), first = false;
        for (int o = 0; o < OSCS; o++)
          c.replay[o].sweep(s, [&](int, const adaptive::Place &, const predict::Errors &e) {
            for (int a = 0; a < 2; a++)
              for (int q = 0; q < predict::STOPS; q++) {
                // (every way gets the same notes, or the numbers can't be compared)
                if (!e.after[q] || !std::isfinite(e.e[q][0] + e.e[q][1])) continue;
                for (int z = 0; z < predict::CHECKS; z++) (s.last ? c.keys : c.notes)[a][o].t[q][z].add(e.e[q][z]);
              }
            rest();
          });
        char what[24];
        snprintf(what, sizeof what, "Predicting test %d", i + 1);
        progress(what, ++k);
      };
      if (!octdrift::readAdapt(x.one[i].session, c.head, r)) return say("A test can't be read"), false;
      if (stopIt) return false;
    }
    for (int o = 0; o < OSCS; o++)
      for (int q = 0; q < predict::STOPS; q++)
        for (int z = 0; z < predict::CHECKS; z++) {
          auto cell = [](const adaptive::Tally &y) { return Cell{y.n, y.rms(), y.p95(), y.n ? y.max : NAN, y.within(2)}; };
          const int at = all ? Cross::ALL : i;
          x.notes[at][o][q][z] = cell(c.notes[all][o].t[q][z]), x.keys[at][o][q][z] = cell(c.keys[all][o].t[q][z]);
        }
    rest();
  }
  if (stopIt) return false;
  if (!keepFresh(c)) return false;
  Guard lk;
  sh().cross = x;
  return true;
}
static bool doCross(Work &w) {
  void *mem = heap_caps_malloc(sizeof(Crosser), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!mem) return say("Not enough memory now. Load a small patch first"), false;
  Crosser *c = new (mem) Crosser();
  const bool ok = crossWith(w, *c);
  c->~Crosser();
  free(mem);
  return ok;
}

static void task(void *) {
  Work &w = *work;
  sliceMs = millis(), longestMs = 0;
  const bool ok = w.cross ? doCross(w) : w.plans ? doPlans(w) : w.learn ? doLearn(w) : doCompare(w);
  if (stopIt) say(forTest ? "Stopped, because a test began" : "Stopped");
  else if (ok) say("%s", w.learn ? "Learned. Look at the table before you use it" : "Ready");
  w.~Work();
  free(work);
  work = nullptr;
  thermstate::job("");
  if (longestMs > 1000) stall::note("models, without a pause", longestMs, false);
  {
    Guard lk;
    sh().job.busy = false, sh().job.failed = !ok, sh().job.stackFree = uxTaskGetStackHighWaterMark(nullptr);
  }
  reading = false;
  vTaskDelete(nullptr);
}
static const char *go(const std::function<void(Work &)> &fill) {
  if (reading) return "It is still calculating";
  if (octdrift::active()) return "A test is using the oscillators now. Calculate when it has finished";
  void *mem = heap_caps_malloc(sizeof(Work), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);  // about 270 KB, only while it works
  if (!mem) return "Not enough memory now. Load a small patch first";
  work = new (mem) Work();
  fill(*work);
  reading = true, stopIt = forTest = false;
  {
    Guard lk;
    Job &j = sh().job;
    j.busy = true, j.failed = false;
    if (work->learn) j.haveKinds = false;
    strcpy(j.text, "Starting");
  }
  if (xTaskCreatePinnedToCore(task, "models", 9216, nullptr, 1, nullptr, 0) == pdPASS) return "";
  work->~Work();
  free(work), work = nullptr, reading = false;
  Guard lk;
  sh().job.busy = false;
  return "Not enough memory now: try it without the app connected";
}
const char *compare(uint32_t session, bool fresh) {
  return go([&](Work &w) { w.check = session, w.fresh = fresh; });
}
const char *learn(const std::vector<uint32_t> &train, uint32_t check) {
  if (train.empty() || !check) return "Choose at least one test to learn from, and another one for the check";
  if (train.size() > 8) return "At most 8 tests to learn from";
  for (uint32_t s : train)
    if (s == check) return "The check must be a test that it did not learn from";
  return go([&](Work &w) {
    w.check = check, w.learn = true;
    for (uint32_t s : train) w.train[w.trains++] = s;
  });
}
const char *plan(uint32_t session) {
  return go([&](Work &w) { w.check = session, w.plans = true; });
}
const char *cross(const std::vector<uint32_t> &tests, int kind) {
  if (tests.size() < 2) return "Choose at least two three-point tests";
  if ((int)tests.size() > predict::SESSIONS) return "At most 8 tests in one go";
  for (size_t i = 0; i < tests.size(); i++)
    for (size_t j = 0; j < i; j++)
      if (tests[i] == tests[j]) return "Every test only once";
  return go([&](Work &w) {
    w.cross = true, w.kind = kind;
    for (uint32_t s : tests) w.train[w.trains++] = s;
  });
}
void crossed(const std::function<void(const Cross &)> &fn) {
  Guard lk;
  fn(sh().cross);
}
bool crossCsv(const std::function<bool(const char *, int)> &fn) {
  if (reading) return false;
  reading = true, stopIt = false;
  struct Csv {
    predict::Replay replay[OSCS];
    adaptive::Head head;
    Profile prof[OSCS];
    predict::Model now[OSCS];
    Cross x;
  };
  static Csv &c = inPsram<Csv>();
  {
    Guard lk;
    c.x = sh().cross;
  }
  char line[predict::CSV_LINE];
  bool any = false;
  for (int i = 0; i < c.x.n && !stopIt; i++) {
    const Cross::One &one = c.x.one[i];
    if (!one.scored) continue;
    octdrift::AdaptReader r;
    r.enough = [] { return (bool)stopIt; };
    bool first = true;
    r.sweep = [&](const adaptive::Sweep &w) {
      for (int o = 0; o < OSCS && !stopIt; o++) {
        if (first) {
          const bool own = profileFor(c.head.base.setup, o, false, c.prof[o]) && one.own[o];
          c.now[o] = predict::nowOf(c.prof[o], own, c.head.base.setup.cal.osc[o]);
          c.replay[o].begin(&c.head, o, &c.x.model[i][o], &c.now[o], one.warm);
        }
        c.replay[o].sweep(w, [&](int s, const adaptive::Place &, const predict::Errors &e) {
          any = true;
          if (!stopIt && !fn(line, predict::csvLine(line, sizeof line, one.session, w, s, o, e, predict::KIND_NAME[one.kind[o]], c.replay[o].x()))) stopIt = true;
        });
      }
      first = false;
      delay(1);
    };
    octdrift::readAdapt(one.session, c.head, r);
  }
  reading = false;
  return any;
}
void plans(const std::function<void(const Plans &)> &fn) {
  Guard lk;
  fn(sh().plans);
}
bool planCsv(uint32_t session, const std::function<bool(const char *, int)> &fn) {
  if (reading) return false;
  reading = true, stopIt = false;
  Planner &p = planner();
  char line[adaptsim::CSV_LINE];
  octdrift::AdaptReader r;
  r.enough = [] { return (bool)stopIt; };
  std::string played[OSCS];  // v3.73
  r.played = [&](const predict::Record &q) {
    for (int o = 0; o < OSCS; o++) played[o] = predict::idOf(q.s[o]);
  };
  r.sweep = [&](const adaptive::Sweep &w) {
    for (int o = 0; o < OSCS && !stopIt; o++) {
      const std::string id = p.own[o] ? idOf(p.prof[o]) : "none";
      p.sim[o].sweep(w, nullptr, [&](const adaptive::Place &q, const adaptsim::Errors &x) {
        if (!stopIt && !fn(line, adaptsim::csvLine(line, sizeof line, session, w, (int)(&q - w.place), o, x, id, p.warm[o], played[o].c_str()))) stopIt = true;
      });
    }
    delay(1);
  };
  const bool ok = p.begin(session) && octdrift::readAdapt(session, p.h, r);
  reading = false;
  return ok;
}
void cancel() { stopIt = true; }
Job job() {
  Guard lk;
  return sh().job;
}
void table(const std::function<void(const Table &)> &fn) {
  Guard lk;
  fn(sh().table);
}

bool csv(uint32_t session, bool fresh, const std::function<bool(const char *, int)> &fn) {
  if (reading) return false;
  reading = true, stopIt = false;
  struct Csv {
    Test test;
    Evaluator eval[OSCS];
    Profile prof[OSCS];
  };
  static Csv &c = inPsram<Csv>();
  Feed to;
  to.begin = to.power = [&] {
    for (int o = 0; o < OSCS; o++) profileFor(c.test.setup, o, fresh, c.prof[o]), c.eval[o].begin(&c.test.setup, o, c.prof[o]);
  };
  to.temp = [&](double at, float t) { c.eval[0].temp(at, t), c.eval[1].temp(at, t); };
  char line[CSV_LINE];
  to.row = [&](const Row &r, const Where &w) {
    const Out x = c.eval[r.o].row(r);
    if (!stopIt && !fn(line, csvLine(line, sizeof line, w, c.test.boot, r, x, c.prof[r.o]))) stopIt = true;
  };
  to.sweep = [](int) { delay(1); };
  const bool ok = readTest(session, c.test, to);
  reading = false;
  return ok;
}
}  // namespace models
