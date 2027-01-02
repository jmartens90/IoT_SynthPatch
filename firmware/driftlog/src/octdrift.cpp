#include "octdrift_task.h"

#include <LittleFS.h>
#include <SD.h>

#include <algorithm>

#include "datalog.h"
#include "freq.h"
#include "models.h"
#include "modengine.h"
#include "psram_alloc.h"
#include "tftbus.h"
#include "thermalcal.h"
#include "thermstate.h"
#include "tuner.h"
#include "voct.h"
#include "vref_jacks.h"

extern const char *FW_VERSION;  // main.cpp

namespace octdrift {

static constexpr const char *RUN_FILE = "/multi/run";
static constexpr uint32_t TUNE_MAX_MS = 60 * 60000UL;  // forgotten: give the jacks back after an hour
static constexpr uint32_t CLOCK_OK = 1700000000;

enum class Ask : uint8_t { None, Start, Tune, Stop, Quick, Apply, Warm };

// Everything the control task needs, in the PSRAM
struct Test {
  Status st;
  Runner run;
  Baseline base;
  keydrift::Runner keyRun;       // v3.48 the 88 keys
  keydrift::Baseline keyBase;
  keydrift::Sweep keyLast;
  abtest::Runner ab;             // v3.59 the thermal validation
  abtest::Sweep abLast;
  abtest::Head abHead;
  abtest::Live live;
  quickcal::Runner quick;        // v3.61
  quickcal::Live ql;
  thermal::Adjust qAdj;          // what it was measured with
  warmup::Runner warm;           // v3.62
  warmup::Head warmHead;
  warmup::Live wl;
  uint32_t warmMs = 0, warmBeganOnMs = 0;  // when its last sweep began (millis), and the test (since power on)
  int32_t warmId = -1;
  bool warmHeadOk = false, warmClock = false, warmOnFlash = false, warmAgain = false;
  bool ada = false;              // v3.64 State::Warm is the three-point test. It shares warmHead (= its base) and warmMs ..
  bool adaDone = false;          // all keys at the end are measured
  adaptive::Runner adapt;
  adaptive::Head adHead;
  adaptive::Sweep adLast;        // after a restart: the last one with a good scale
  adaptive::Table adTable;       // its statistics, for as long as the module is on
  adaptive::Live al;
  predict::Player player;        // v3.71 when it plays a prediction
  predict::Record record;
  uint32_t checkMs = 0;          // when C4 was last checked
  bool checked = false;          // since the test (re)started
  bool nextDown = false, keyOnFlash = false;
  uint32_t session = 0;
  int32_t lastId = -1;
  bool swapped = false, restarted = false;
  uint32_t tuneMs = 0, reassertMs = 0, sweepEndMs = 0;
  bool sweptBefore = false;
};
static Test &t() {
  static Test &x = inPsram<Test>();
  return x;
}
static SemaphoreHandle_t mtx;  // guards t().st, ask and askCfg
struct Guard {
  Guard() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(mtx); }
};
static Ask ask = Ask::None;
static Plan askCfg;
static warmup::Config askWarm;
static adaptive::Config askAdapt;
static bool askAda = false;
static volatile State state = State::Off;

enum class Kind : uint8_t { Six, Keys, Ab };
static Kind kindOf(const Plan &p) { return p.ab ? Kind::Ab : p.keys ? Kind::Keys : Kind::Six; }
static String pathOf(uint32_t session, Kind k = Kind::Six) {
  return "/multi/" + String(session) + (k == Kind::Ab ? ".abt" : k == Kind::Keys ? ".key" : ".oct");
}
static uint32_t now() { return (uint32_t)time(nullptr); }
static String warmPath(uint32_t session, bool ada) { return "/multi/" + String(session) + (ada ? ".adp" : ".wrm"); }
static volatile bool warmListOk = false;

// ---------------------------------------------------------------- files
// The SD card shares its wires with the screen: every use needs the lock. The flash doesn't.
struct CardLock {
  bool sd;
  explicit CardLock(bool sd) : sd(sd) {
    if (sd) tftbus::lock();
  }
  ~CardLock() {
    if (sd) tftbus::unlock();
  }
};
static fs::FS &fsOf(bool sd) { return sd ? (fs::FS &)SD : (fs::FS &)LittleFS; }

static void listDir(bool sd, std::vector<Session> &v) {
  CardLock lk(sd);
  File dir = fsOf(sd).open("/multi");
  if (!dir || !dir.isDirectory()) return;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    String n = f.name();
    n = n.substring(n.lastIndexOf('/') + 1);
    const bool ab = n.endsWith(".abt"), keys = ab || n.endsWith(".key");
    if (keys || n.endsWith(".oct")) v.push_back({(uint32_t)strtoul(n.c_str(), nullptr, 10), keys, ab});
  }
}
// The web page asks for this every 5 seconds, so it is remembered until something changes
static std::vector<Session> known;
static volatile bool listOk = false;
std::vector<Session> sessions() {
  if (!listOk) {
    std::vector<Session> v;
    listOk = true;  // first: a test that starts meanwhile sets it back
    listDir(false, v);
    if (datalog::sdPresent()) listDir(true, v);
    std::sort(v.begin(), v.end(), [](const Session &a, const Session &b) { return a.id < b.id; });
    v.erase(std::unique(v.begin(), v.end(), [](const Session &a, const Session &b) { return a.id == b.id; }), v.end());
    Guard lk;
    known.swap(v);
  }
  Guard lk;
  return known;
}

static bool onlyHead() { return true; }
// One file, on the card or the flash: a head and then records that each begin with their own magic number.
// size(magic) = how long such a record is (0 = there is no such record), take(buf) gets every whole one.
// Between two records the screen gets its turn.
static bool walk(bool sd, const String &path, void *head, size_t headSize, uint32_t headMagic, uint8_t *buf,
                 const std::function<size_t(uint32_t)> &sizeOf, const std::function<void()> &take,
                 const std::function<bool()> &enough = {}) {
  File f;
  bool ok;
  size_t at = headSize, size = 0;
  {
    CardLock lk(sd);
    if (!fsOf(sd).exists(path)) return false;
    f = fsOf(sd).open(path, FILE_READ);
    ok = f && f.read((uint8_t *)head, headSize) == headSize && !memcmp(head, &headMagic, 4);
    if (ok) size = f.size();
  }
  int lost = 0;
  while (ok && at + 12 <= size && lost < 64 && !(enough && enough())) {
    size_t n = 0;
    {
      CardLock lk(sd);
      uint32_t magic;
      if (!f.seek(at) || f.read((uint8_t *)&magic, 4) != 4) break;
      n = sizeOf(magic);
      if (n && at + n <= size) {
        memcpy(buf, &magic, 4);
        if (f.read(buf + 4, n - 4) != n - 4) n = 0;
      } else {
        n = 0;
      }
    }
    if (n) {
      at += n;
      take();
    } else {  // a record that was cut off by a power cut: look for the next one
      lost++;
      bool found = false;
      uint8_t part[64];
      at++;
      for (int k = 1; at + 4 <= size && !found; k++) {
        if (k % 32 == 0) voct::breathe();
        CardLock lk(sd);
        if (!f.seek(at)) break;
        const int got = f.read(part, sizeof part);
        if (got < 4) break;
        int i = 0;
        for (; i + 4 <= got; i++) {
          uint32_t m;
          memcpy(&m, part + i, 4);
          if (sizeOf(m)) {
            found = true;
            break;
          }
        }
        at += i;
      }
      if (!found) break;
    }
    voct::breathe();
  }
  CardLock lk(sd);
  f.close();
  return ok;
}
template <typename T>
using PsramVector = std::vector<T, PsramAllocator<T>>;
bool readKeys(uint32_t session, FileHead &head, uint32_t &why, const std::function<void(const keydrift::Sweep &)> &fn) {
  // Two tasks may read: each its own buffer, 5 KB from the PSRAM for a moment
  PsramVector<keydrift::Sweep> w(1);
  uint8_t *buf = (uint8_t *)w.data();
  why = 0;
  auto size = [](uint32_t m) -> size_t { return m == keydrift::SWEEP ? sizeof(keydrift::Sweep) : m == keydrift::END ? sizeof(keydrift::End) : 0; };
  auto take = [&] {
    if (w[0].magic == keydrift::SWEEP) why = 0, fn(w[0]);  // (0: it went on after a restart)
    else why = ((const keydrift::End *)buf)->why;
  };
  const String path = pathOf(session, Kind::Keys);
  bool ok = datalog::sdPresent() && walk(true, path, &head, sizeof head, keydrift::HEAD, buf, size, take);
  // The card failed halfway? Then the rest went to the flash
  if (walk(false, path, &head, sizeof head, keydrift::HEAD, buf, size, take)) ok = true;
  return ok;
}
bool readAb(uint32_t session, abtest::Head &head, const AbReader &to) {
  PsramVector<abtest::Sweep> w(1);
  uint8_t *buf = (uint8_t *)w.data();
  auto size = [](uint32_t m) -> size_t {
    return m == abtest::SWEEP ? sizeof(abtest::Sweep) : m == abtest::CHECK ? sizeof(abtest::Check) : m == abtest::MARK ? sizeof(abtest::Mark) : 0;
  };
  auto take = [&] {
    if (w[0].magic == abtest::SWEEP && to.sweep) to.sweep(w[0]);
    if (w[0].magic == abtest::CHECK && to.check) to.check(*(const abtest::Check *)buf);
    if (w[0].magic == abtest::MARK && to.mark) to.mark(*(const abtest::Mark *)buf);
  };
  const String path = pathOf(session, Kind::Ab);
  const std::function<bool()> enough = to.sweep || to.check || to.mark ? to.enough : onlyHead;
  bool ok = datalog::sdPresent() && walk(true, path, &head, sizeof head, abtest::HEAD, buf, size, take, enough);
  if (walk(false, path, &head, sizeof head, abtest::HEAD, buf, size, take, enough)) ok = true;
  return ok;
}

bool read(uint32_t session, FileHead &head, const std::function<void(const Sweep &)> &fn) {
  File f = LittleFS.open(pathOf(session), FILE_READ);
  if (!f || f.read((uint8_t *)&head, sizeof head) != sizeof head || head.magic != MAGIC) return false;
  Sweep w;
  while (f.read((uint8_t *)&w, sizeof w) == sizeof w) {
    if (w.magic == MAGIC) fn(w);
    voct::breathe();
  }
  return true;
}

bool erase(uint32_t session) {
  if (state == State::Running && session == t().session) return false;
  if (state == State::Warm && session == t().warmHead.session) return false;
  listOk = warmListOk = false;
  bool ok = LittleFS.remove(pathOf(session));
  for (int i = 0; i < 4; i++) {
    const bool sd = i & 1;
    if (sd && !datalog::sdPresent()) continue;
    CardLock lk(sd);
    const String path = warmPath(session, i & 2);
    if (fsOf(sd).exists(path)) ok |= fsOf(sd).remove(path);
  }
  for (Kind k : {Kind::Keys, Kind::Ab}) {
    const String path = pathOf(session, k);
    if (LittleFS.exists(path)) ok |= LittleFS.remove(path);
    if (datalog::sdPresent()) {
      CardLock lk(true);
      if (SD.exists(path)) ok |= SD.remove(path);
    }
  }
  return ok;
}

static bool append(const String &path, const void *data, size_t n, bool sd = false) {
  voct::Busy busy(sd ? "test to SD" : "test to flash");
  CardLock lk(sd);
  File f = fsOf(sd).open(path, FILE_APPEND);
  if (!f) return false;
  const bool ok = f.write((const uint8_t *)data, n) == n;
  f.close();
  return ok;
}

// For the 88 keys: to the card, and if that fails from there on to the flash
static bool appendKeys(const void *data, size_t n) {
  Test &x = t();
  const String path = pathOf(x.session, kindOf(x.st.cfg));
  if (!x.keyOnFlash) {
    if (append(path, data, n, true)) return true;
    x.keyOnFlash = true;
  }
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < n + 100 * 1024) return false;
  if (!LittleFS.exists(path) && x.st.cfg.ab) {
    if (!append(path, &x.abHead, sizeof x.abHead)) return false;
  } else if (!LittleFS.exists(path)) {
    FileHead h{};
    h.magic = keydrift::HEAD, h.session = x.session, h.cfg = x.st.cfg;
    snprintf(h.fw, sizeof h.fw, "%s", FW_VERSION);
    if (!append(path, &h, sizeof h)) return false;
  }
  return append(path, data, n);
}
static uint64_t roomFor(bool sd) {  // bytes. The drift log wants to keep 300 KB of the flash
  if (sd) {
    CardLock lk(true);
    return SD.totalBytes() - SD.usedBytes();
  }
  const int64_t left = (int64_t)LittleFS.totalBytes() - LittleFS.usedBytes() - 300 * 1024;
  return left > 0 ? left : 0;
}
static uint64_t needs(const Plan &c) {  // no end = count on a week
  const uint32_t s = c.durationS ? c.durationS : 7 * 86400;
  if (c.ab) return (uint64_t)(s / c.intervalS + 1) * (sizeof(abtest::Sweep) + sizeof(abtest::Mark)) + s / 60 * sizeof(abtest::Check);
  return (uint64_t)(s / c.intervalS + 1) * sizeof(keydrift::Sweep);
}

// ---------------------------------------------------------------- the jacks
static void holdBoth(float v, bool steady) {
  for (auto &x : tuner::tuners) x.hold(v, steady);
}

static void enter(State s) {
  if (state == State::Off) {
    vref::take(vref::TEST);  // the reference of the tuner lets go, and has to wait
    modengine::setTestHold(true);
    delay(5);  // the engine finishes the tick it is in
  }
  t().swapped = voct::swapped();
  holdBoth(0, true);
  state = s;
  Guard lk;
  t().st.state = s;
  t().st.note = "";
}

static bool markAb(uint32_t kind) {
  const abtest::Mark m = {abtest::MARK, now(), kind, (uint32_t)t().lastId};
  return appendKeys(&m, sizeof m);
}

static void warmLeave(const char *why);

static void leave(const char *why) {
  t().run.stop();
  t().keyRun.stop();
  t().quick.stop();
  const bool part = t().ab.cut(millis());  // half a validation sweep is worth keeping, marked
  freq::toneStop();
  const bool warm = state == State::Warm;
  if (warm) warmLeave(why);
  if (state == State::Running) {
    LittleFS.remove(RUN_FILE);
    if (t().st.cfg.ab) {
      if (part) appendKeys(&t().ab.sweep(), sizeof(abtest::Sweep));
      markAb(strcmp(why, "Finished") ? abtest::STOPPED : abtest::FINISHED);
    } else if (t().st.cfg.keys) {
      const keydrift::End e = {keydrift::END, now(), strcmp(why, "Finished") ? 2u : 1u};
      appendKeys(&e, sizeof e);
    }
  }
  thermalcal::smoothing(NAN);
  state = State::Off;
  holdBoth(NAN, true);
  modengine::setTestHold(false);
  vref::give(vref::TEST);
  Guard lk;
  t().st.state = State::Off;
  t().st.step = -1;
  t().st.note = why;
  if (t().ql.busy()) t().ql.phase = quickcal::Phase::Failed, t().ql.note = why;  // cancelled, or the switch was turned
}

// The jacks and the tone meter for a test that gives each jack its own voltage. prepare(hint, volts) says which
template <typename R, typename P>
static void play(R &q, const freq::Reading r[OSCS], uint32_t ms, P prepare) {
  if (q.wantsNote()) {
    float v[OSCS], hint[OSCS];
    uint16_t dac[OSCS];
    bool clip[OSCS];
    uint32_t seq[OSCS];
    for (int o = 0; o < OSCS; o++) hint[o] = r[o].valid ? r[o].hz : 0;
    prepare(hint, v);
    for (int o = 0; o < OSCS; o++) {
      tuner::tuners[o].hold(v[o], false);
      const voctcode::Code code = voct::codeFor(o, v[o]);
      dac[o] = code.code();
      clip[o] = code.clip() != 0;
      seq[o] = freq::latestFast(o).seq;
    }
    q.began(seq, dac, clip, ms);
  }
  if (!q.running()) return;
  for (int o = 0; o < OSCS; o++) {
    tonemeter::Point p[8];
    const int n = freq::tonePoints(o, p, 8);
    for (int i = 0; i < n; i++) q.add(o, p[i], ms);
    double hz;
    if (q.wantsMeter(o, ms, hz)) freq::toneStart(o, hz);
    q.rough(o, r[o].seq, r[o].valid, r[o].hz, r[o].vpp);
  }
}

// The results of a sweep, for the screen and the web page
static void show(const Sweep &w) {
  Test &x = t();
  Guard lk;
  x.st.done++;
  if (!w.valid(0) || !w.valid(1)) x.st.failed++;
  x.st.last = w;
  x.st.have = true;
  for (int o = 0; o < OSCS; o++) {
    for (int s = 0; s < STEPS; s++) {
      x.st.drift[o][s] = x.base.drift(w, o, s);
      x.st.tracking[o][s] = x.base.tracking(w, o, s);
    }
    x.st.spanDrift[o] = x.base.span(w, o);
  }
}

// count = only add it to the totals: reading a long test back would take too long with all the maths
static void showKeys(const keydrift::Sweep &w, bool count = false) {
  Test &x = t();
  Guard lk;
  bool bad = false;
  if (&w != &x.keyLast) x.keyLast = w;
  x.keyBase.add(w);
  for (int o = 0; o < OSCS; o++) {
    const int good = w.good(o);
    x.st.good[o] += good, x.st.bad[o] += keydrift::KEYS - good;
    bad |= good < keydrift::KEYS;
    if (count) continue;
    const keydrift::Stats s = keydrift::stats(w, o);
    x.st.rms[o] = s.rms, x.st.perOct[o] = s.perOct;
    x.st.refDrift[o] = x.keyBase.drift(w, o, 0);
  }
  x.st.done++;
  x.st.failed += bad;
  x.st.tookS = (w.tookMs + 500) / 1000;
  x.st.missed = w.id + 1 - x.st.done;
  x.st.fileKb = (uint32_t)((uint64_t)x.st.done * sizeof w / 1024);
  x.nextDown = !w.down();
}
// v3.59 the thermal validation
static void showC4(const abtest::Place &p, uint32_t at) {  // needs the Guard
  abtest::Live &l = t().live;
  for (int o = 0; o < OSCS; o++) {
    l.c4Raw[o] = p.p[abtest::RAW][o].valid() ? abtest::errorOf(p.p[abtest::RAW][o], 60) : NAN;
    l.c4Comp[o] = p.p[abtest::COMP][o].valid() ? abtest::errorOf(p.p[abtest::COMP][o], 60) : NAN;
  }
  l.c4At = at;
  l.haveCheck = true;
}
static void showAb(const abtest::Sweep &w, bool count = false) {
  Test &x = t();
  Guard lk;
  bool bad = false;
  abtest::Live &l = x.live;
  if (!count) x.abLast = w;
  for (int o = 0; o < OSCS; o++) {
    int good = 0, all = 0;
    for (int s = 0; s < abtest::PLACES; s++)
      if (!abtest::isRef(s) && abtest::done(w.place[s])) all++, good += abtest::pairOk(w.place[s], o);
    x.st.good[o] += good, x.st.bad[o] += all - good;
    bad |= good < all;
    if (count) continue;
    const abtest::Stats s = abtest::stats(w, o);
    const abtest::Errors &a = s.way[abtest::RAW], &b = s.way[abtest::COMP];
    l.rawRms[o] = a.rms, l.compRms[o] = b.rms, l.p95[o] = b.p95, l.max[o] = b.max;
    l.better[o] = s.better, l.betterC4[o] = s.betterC4, l.raw27[o] = a.span27, l.comp27[o] = b.span27;
  }
  if (!count) {
    l.haveSweep = true;
    if (!(w.flags & abtest::CUT)) showC4(w.place[abtest::PLACES - 1], w.t + w.tookMs / 1000);
  }
  x.st.done++;
  x.st.failed += bad;
  x.st.tookS = (w.tookMs + 500) / 1000;
  x.st.missed = w.id + 1 - x.st.done;
  x.st.fileKb = (uint32_t)((uint64_t)x.st.done * sizeof w / 1024);
}
static void newLive() {  // needs the Guard
  abtest::Live &l = t().live;
  l = abtest::Live();
  for (float *v : {l.rawRms, l.compRms, l.p95, l.max, l.better, l.betterC4, l.raw27, l.comp27, l.c4Raw, l.c4Comp}) v[0] = v[1] = NAN;
}
static bool recallAb(uint32_t session) {
  Test &x = t();
  {
    Guard lk;
    newLive();
    x.lastId = -1;
    x.st.good[0] = x.st.good[1] = x.st.bad[0] = x.st.bad[1] = 0;
    x.st.done = x.st.failed = x.st.missed = x.st.tookS = x.st.fileKb = 0;
    x.st.have = false;
  }
  AbReader to;
  to.sweep = [&](const abtest::Sweep &w) {
    x.lastId = w.id;
    x.abLast = w;
    showAb(w, true);
  };
  to.mark = [&](const abtest::Mark &m) {  // a sweep that began but was lost must not be done twice
    if (m.kind == abtest::BEGAN) x.lastId = std::max(x.lastId, (int32_t)m.id);
  };
  if (!readAb(session, x.abHead, to)) return false;
  if (x.st.done) {  // the numbers of the last one
    const uint32_t kb = x.st.fileKb, good[2] = {x.st.good[0], x.st.good[1]}, bad[2] = {x.st.bad[0], x.st.bad[1]};
    const uint32_t n = x.st.done, failed = x.st.failed, missed = x.st.missed;
    showAb(x.abLast);
    Guard lk;
    x.st.done = n, x.st.failed = failed, x.st.missed = missed, x.st.fileKb = kb;
    for (int o = 0; o < OSCS; o++) x.st.good[o] = good[o], x.st.bad[o] = bad[o];
  }
  x.keyOnFlash = !datalog::sdPresent();
  x.ab.setup(x.abHead.setup);  // the table of when it began, whatever was imported since
  x.checked = false;
  Guard lk;
  x.session = x.st.session = session;
  static_cast<Config &>(x.st.cfg) = x.abHead.base.cfg;
  x.st.cfg.keys = x.st.cfg.ab = true;
  x.st.cfg = octdrift::checked(x.st.cfg);
  x.st.sd = !x.keyOnFlash;
  x.live.refTemp = x.abHead.setup.cal.osc[0].refTemp;
  snprintf(x.live.id, sizeof x.live.id, "%s", thermal::idOf(x.abHead.setup.cal).c_str());
  return true;
}
abtest::Live abLive() {
  Guard lk;
  return t().live;
}

static bool recallKeys(uint32_t session) {
  Test &x = t();
  FileHead h;
  uint32_t why;
  {
    Guard lk;
    x.keyBase = keydrift::Baseline();
    x.lastId = -1;
    x.nextDown = false;
    x.st.good[0] = x.st.good[1] = x.st.bad[0] = x.st.bad[1] = 0;
    x.st.done = x.st.failed = x.st.missed = x.st.tookS = x.st.fileKb = 0;
    x.st.have = false;  // that is the last sweep of the six notes
    for (int o = 0; o < OSCS; o++) x.st.rms[o] = x.st.perOct[o] = x.st.refDrift[o] = NAN;
  }
  if (!readKeys(session, h, why, [&](const keydrift::Sweep &w) {
        x.lastId = w.id;
        showKeys(w, true);
      }))
    return false;
  x.keyOnFlash = !datalog::sdPresent();
  Guard lk;
  x.session = x.st.session = session;
  static_cast<Config &>(x.st.cfg) = h.cfg;
  x.st.cfg.keys = true, x.st.cfg.ab = false;
  x.st.cfg = checked(x.st.cfg);
  x.st.sd = !x.keyOnFlash;
  return true;
}
bool lastKeys(const std::function<void(const keydrift::Sweep &, const keydrift::Baseline &)> &fn) {
  Guard lk;
  if (!t().st.cfg.keys || t().st.cfg.ab || !t().st.done) return false;
  fn(t().keyLast, t().keyBase);
  return true;
}

// Fills in everything from the file: after a restart, and for the last test when none runs
static bool recall(uint32_t session) {
  for (Kind k : {Kind::Keys, Kind::Ab}) {
    bool there = LittleFS.exists(pathOf(session, k));
    if (!there && datalog::sdPresent()) {
      CardLock lk(true);
      there = SD.exists(pathOf(session, k));
    }
    if (there) return k == Kind::Ab ? recallAb(session) : recallKeys(session);
  }
  Test &x = t();
  FileHead h;
  x.base = Baseline();
  x.lastId = -1;
  x.st.done = x.st.failed = 0;
  x.st.have = false;
  const bool ok = read(session, h, [&](const Sweep &w) {
    x.base.add(w);
    x.lastId = w.id;
    show(w);
  });
  if (!ok) return false;
  x.session = x.st.session = session;
  static_cast<Config &>(x.st.cfg) = checked(h.cfg);
  x.st.cfg.keys = x.st.cfg.ab = false;
  return true;
}

// A drift test that was cut off by a restart or a power cut
static bool goOn() {
  uint32_t session = 0;
  if (File f = LittleFS.open(RUN_FILE, FILE_READ)) f.read((uint8_t *)&session, sizeof session);
  if (session && recall(session) && voct::bipolar()) {
    t().restarted = true;
    if (t().st.cfg.ab) markAb(abtest::RESTARTED), thermalcal::smoothing(t().abHead.setup.tauS);
    enter(State::Running);  // the jacks go to 0 V now, the sweeps wait for the clock
    return true;
  }
  if (session) LittleFS.remove(RUN_FILE);
  return false;
}

// ---------------------------------------------------------------- the warm-up test (v3.62, warmup.h)
// What must survive without power: is it armed, and which test is running
static constexpr const char *WARM_FILE = "/multi/warm";
struct WarmPlan {
  uint32_t magic;
  warmup::Config cfg;
  uint32_t armed, session;  // session 0 = none runs
  uint32_t ada;             // v3.64 it is the three-point test
  adaptive::Config adapt;
};
constexpr size_t OLD_PLAN = offsetof(WarmPlan, ada);  // the file of 3.62 ends here
static WarmPlan warmPlan{warmup::HEAD, {}, 0, 0, 0, {}};
static bool saveWarmPlan() {
  File f = LittleFS.open(WARM_FILE, FILE_WRITE);
  const bool ok = f && f.write((const uint8_t *)&warmPlan, sizeof warmPlan) == sizeof warmPlan;
  f.close();
  Guard lk;
  t().wl.armed = warmPlan.armed && !warmPlan.ada;
  t().al.armed = warmPlan.armed && warmPlan.ada;
  return ok;
}
static bool there(bool sd, const String &path) {
  if (sd && !datalog::sdPresent()) return false;
  CardLock lk(sd);
  return fsOf(sd).exists(path);
}
static bool appendWarm(const void *data, size_t n);
static bool appendWarmHead(bool flash) {
  Test &x = t();
  if (x.ada) x.adHead.base = x.warmHead;
  const void *h = x.ada ? (const void *)&x.adHead : &x.warmHead;
  const size_t n = x.ada ? sizeof x.adHead : sizeof x.warmHead;
  const bool ok = flash ? append(warmPath(x.warmHead.session, x.ada), h, n) : appendWarm(h, n);
  if (!ok || !x.ada || !x.adHead.cfg.predict) return ok;
  return flash ? append(warmPath(x.warmHead.session, true), &x.record, sizeof x.record) : appendWarm(&x.record, sizeof x.record);
}
static bool appendWarm(const void *data, size_t n) {
  Test &x = t();
  const String path = warmPath(x.warmHead.session, x.ada);
  if (!x.warmOnFlash) {
    if (append(path, data, n, true)) return true;
    x.warmOnFlash = true;
  }
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < n + 100 * 1024) return false;
  if (!LittleFS.exists(path) && data != &x.warmHead && data != &x.adHead && !appendWarmHead(true)) return false;
  return append(path, data, n);
}
static bool markWarm(uint32_t kind) {
  const uint32_t clock = now();
  const warmup::Mark m = {warmup::MARK, kind, clock >= CLOCK_OK ? clock : 0, thermstate::info().bootId, thermstate::sinceOnMs()};
  return appendWarm(&m, sizeof m);
}
static std::vector<uint32_t> warmFiles(bool ada) {
  static std::vector<uint32_t> list[2];  // remembered until something changes, like sessions()
  if (!warmListOk) {
    std::vector<uint32_t> v[2];
    warmListOk = true;
    for (bool sd : {false, true}) {
      if (sd && !datalog::sdPresent()) continue;
      CardLock lk(sd);
      File dir = fsOf(sd).open("/multi");
      if (!dir || !dir.isDirectory()) continue;
      for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
        String n = f.name();
        n = n.substring(n.lastIndexOf('/') + 1);
        if (n.endsWith(".wrm") || n.endsWith(".adp")) v[n.endsWith(".adp")].push_back(strtoul(n.c_str(), nullptr, 10));
      }
    }
    for (auto &a : v) std::sort(a.begin(), a.end()), a.erase(std::unique(a.begin(), a.end()), a.end());
    Guard lk;
    list[0].swap(v[0]), list[1].swap(v[1]);
  }
  Guard lk;
  return list[ada];
}
std::vector<uint32_t> warmSessions() { return warmFiles(false); }
std::vector<uint32_t> adaptSessions() { return warmFiles(true); }
bool readAdapt(uint32_t session, adaptive::Head &head, const AdaptReader &to) {
  PsramVector<adaptive::Sweep> w(1);
  uint8_t *buf = (uint8_t *)w.data();
  auto size = [](uint32_t m) -> size_t { return m == adaptive::SWEEP ? sizeof(adaptive::Sweep) : m == predict::RECORD ? sizeof(predict::Record) : m == predict::RECORD_371 ? predict::RECORD_371_SIZE : m == warmup::MARK ? sizeof(warmup::Mark) : 0; };
  auto take = [&] {
    if (w[0].magic == adaptive::SWEEP && w[0].n <= adaptive::PLACES && to.sweep) to.sweep(w[0]);
    if (w[0].magic == warmup::MARK && to.mark) to.mark(*(const warmup::Mark *)buf);
    if (w[0].magic == predict::RECORD && to.played) to.played(*(const predict::Record *)buf);
  };
  const String path = warmPath(session, true);
  const std::function<bool()> enough = to.sweep || to.mark || to.played ? to.enough : onlyHead;
  bool ok = datalog::sdPresent() && walk(true, path, &head, sizeof head, adaptive::HEAD, buf, size, take, enough);
  if (walk(false, path, &head, sizeof head, adaptive::HEAD, buf, size, take, enough)) ok = true;
  return ok;
}
bool readWarm(uint32_t session, warmup::Head &head, const WarmReader &to) {
  PsramVector<warmup::Sweep> w(1);
  uint8_t *buf = (uint8_t *)w.data();
  auto size = [](uint32_t m) -> size_t { return m == warmup::SWEEP ? sizeof(warmup::Sweep) : m == warmup::MARK ? sizeof(warmup::Mark) : 0; };
  auto take = [&] {
    if (w[0].magic == warmup::SWEEP && to.sweep) to.sweep(w[0]);
    if (w[0].magic == warmup::MARK && to.mark) to.mark(*(const warmup::Mark *)buf);
  };
  const std::function<bool()> enough = to.sweep || to.mark ? to.enough : onlyHead;
  bool ok = datalog::sdPresent() && walk(true, warmPath(session, false), &head, sizeof head, warmup::HEAD, buf, size, take, enough);
  if (walk(false, warmPath(session, false), &head, sizeof head, warmup::HEAD, buf, size, take, enough)) ok = true;
  return ok;
}
static void showWarm(const warmup::Sweep &w) {
  Test &x = t();
  Guard lk;
  for (int o = 0; o < OSCS; o++) {
    const warmup::Result r = warmup::result(w, o, x.warmHead.setup.cal);
    x.wl.c4[o] = r.c4[warmup::RAW], x.wl.scale[o] = r.scale, x.wl.rms[o] = r.rms;
    if (std::isnan(x.wl.first[o])) x.wl.first[o] = warmup::errorOf(w, warmup::RAW, o, 0);
  }
  x.wl.sweeps++, x.wl.tookS = (w.tookMs + 500) / 1000, x.wl.have = true;
}
static void showAdapt(const adaptive::Sweep &w) {
  Test &x = t();
  Guard lk;
  x.adTable.add(w, adaptive::originS(x.adHead), x.adHead.cfg);
  adaptive::Live &l = x.al;
  if (!w.last) l.sweeps++, l.tookS = (w.tookMs + 500) / 1000, l.have = true;
  for (int o = 0; o < OSCS; o++) {
    if (!w.last && w.n > 3) l.valid[o] = std::isfinite(w.plain[o].ct);
    for (int k = 0; k < adaptive::WAYS; k++) {
      double sq = 0;
      int n = 0;
      for (int i = 0; i < w.n; i++) {
        const double e = adaptive::Table::counts(w.place[i]) ? adaptive::errorOf(w.place[i], k, o) : NAN;
        if (std::isfinite(e)) sq += e * e, n++;
      }
      l.rms[o][k] = n ? std::sqrt(sq / n) : NAN;
    }
  }
}
// v3.71 it plays a prediction: which models? They are copied now, so nothing you do on the page changes the test
static const char *readyToPredict() {
  Test &x = t();
  if (!warmPlan.ada || !warmPlan.adapt.predict) return "";
  static abtest::Setup &now = inPsram<abtest::Setup>();
  thermalcal::frozen(now.cal, now.trim);
  x.record.magic = predict::RECORD;
  return models::warmToPlay(now, x.record.s);
}
// From here on it has the jacks. The file begins at the first sweep, because then the temperature is known
static void warmEnter(bool again) {
  Test &x = t();
  x.warmAgain = again, x.warmHeadOk = again;
  if (!again) {
    x.warmId = -1, x.warmBeganOnMs = thermstate::sinceOnMs();
    x.warmClock = false, x.warmOnFlash = !datalog::sdPresent();
    memset((void *)&x.warmHead, 0, sizeof x.warmHead);
    x.warmHead.magic = x.ada ? adaptive::HEAD : warmup::HEAD, x.warmHead.cfg = warmPlan.cfg;
    snprintf(x.warmHead.fw, sizeof x.warmHead.fw, "%s", FW_VERSION);
    const thermalcal::Settings s = thermalcal::settings();
    abtest::Setup &u = x.warmHead.setup;
    thermalcal::frozen(u.cal, u.trim);
    u.opt = s.opt, u.tauS = s.tauS;
    Guard lk;
    if (x.ada) {
      x.adHead.cfg = warmPlan.adapt, x.adHead.beganOnMs = x.warmBeganOnMs;
      x.warmHead.cfg = {warmPlan.adapt.durationS, warmPlan.adapt.everyS};
      x.al = adaptive::Live(), x.adTable.clear();
    } else {
      x.wl = warmup::Live();
    }
  }
  x.adaDone = false;
  if (x.ada) {
    if (!again && x.adHead.cfg.predict)
      x.player.begin(x.record.s, adaptive::stopS(x.adHead.cfg), adaptive::originS(x.adHead), x.adHead.beganOnMs / 1000.0, adaptive::againS(x.adHead.cfg));
    x.adapt.setup(x.warmHead.setup, x.adHead.cfg, &x.player);
    if (again) x.adapt.restore(x.adLast);
  } else {
    x.warm.setup(x.warmHead.setup);
  }
  thermalcal::smoothing(x.warmHead.setup.tauS);
  enter(State::Warm);
  x.warmMs = millis();
  Guard lk;
  if (x.ada) x.al.cfg = x.adHead.cfg, x.al.armed = warmPlan.armed, x.al.running = true, x.al.note = "";
  else x.wl.cfg = warmPlan.cfg, x.wl.armed = warmPlan.armed, x.wl.running = true, x.wl.note = "";
}
// At the start of the firmware. True = the warm-up test has the jacks
static bool warmBegin() {
  Test &x = t();
  if (File f = LittleFS.open(WARM_FILE, FILE_READ)) {
    WarmPlan p{};
    const size_t got = f.read((uint8_t *)&p, sizeof p);
    if ((got == sizeof p || got == OLD_PLAN) && p.magic == warmup::HEAD) {
      warmPlan = p, warmPlan.cfg = warmup::checked(p.cfg);
      warmPlan.adapt = adaptive::checked(got == sizeof p ? p.adapt : adaptive::Config());
    }
  }
  x.wl.cfg = warmPlan.cfg, x.wl.armed = warmPlan.armed && !warmPlan.ada;
  x.al.cfg = warmPlan.adapt, x.al.armed = warmPlan.armed && warmPlan.ada;
  x.ada = warmPlan.ada;
  const bool on = thermstate::info().powerOn;
  if (!on && warmPlan.session && voct::bipolar()) {  // only the firmware restarted: it goes on
    if (x.ada) {
      x.warmId = -1, x.warmClock = false, x.adTable.clear();
      memset((void *)&x.adLast, 0, sizeof x.adLast);
      for (int o = 0; o < OSCS; o++) x.adLast.plain[o] = x.adLast.bracket[o] = adaptive::Estimate();
      AdaptReader to;
      to.sweep = [&](const adaptive::Sweep &w) {
        x.warmId = w.id;
        for (int o = 0; o < OSCS; o++) {
          if (std::isfinite(w.plain[o].ct)) x.adLast.plain[o] = w.plain[o];
          if (std::isfinite(w.bracket[o].ct)) x.adLast.bracket[o] = w.bracket[o];
        }
        if (x.adHead.cfg.predict) x.player.again(w);
        showAdapt(w);
      };
      bool known = false;
      to.played = [&](const predict::Record &r) {
        if (known) return;
        known = true, x.record = r;
        x.player.begin(r.s, adaptive::stopS(x.adHead.cfg), adaptive::originS(x.adHead), x.adHead.beganOnMs / 1000.0, adaptive::againS(x.adHead.cfg));
      };
      if (readAdapt(warmPlan.session, x.adHead, to)) {
        x.warmHead = x.adHead.base, x.warmHead.session = warmPlan.session;
        x.warmOnFlash = !datalog::sdPresent(), x.warmBeganOnMs = x.adHead.beganOnMs;
        x.al.session = warmPlan.session;
        markWarm(warmup::RESTARTED);
        if (x.adHead.cfg.predict && !known) x.adHead.cfg.predict = 0;  // (damaged file: then it is a normal three-point test)
        warmEnter(true);
        return true;
      }
    }
    WarmReader to;
    x.warmId = -1, x.warmClock = false;
    uint32_t began = 0;
    to.sweep = [&](const warmup::Sweep &w) {
      if (x.warmId < 0) began = w.sinceOnMs;
      x.warmId = w.id;
      showWarm(w);
    };
    if (!x.ada && readWarm(warmPlan.session, x.warmHead, to)) {
      x.warmHead.session = warmPlan.session;
      x.warmOnFlash = !datalog::sdPresent();
      x.warmBeganOnMs = x.warmId < 0 ? thermstate::sinceOnMs() : began;
      x.wl.session = warmPlan.session;
      markWarm(warmup::RESTARTED);
      warmEnter(true);
      return true;
    }
  }
  if (warmPlan.session) warmPlan.session = 0, saveWarmPlan();  // cut off by the power: that one is over
  if (!on || !warmPlan.armed) return false;
  if (!voct::bipolar()) {
    (x.ada ? x.al.note : x.wl.note) = "Not started: SW3 stands at 0..10 V";
    return false;
  }
  if (const char *no = readyToPredict(); *no) {
    x.al.note = no;
    return false;
  }
  warmEnter(false);
  return true;
}
static const char *arm(bool on, bool ada) {  // (one can be armed: the last one)
  if (on && !voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (!on && warmPlan.armed && !!warmPlan.ada != ada) return "";  // the other one is armed: leave that
  warmPlan.armed = on, warmPlan.ada = ada;
  if (!saveWarmPlan()) return "Could not save that on the flash";
  Guard lk;
  t().wl.cfg = warmPlan.cfg, t().al.cfg = warmPlan.adapt;
  (ada ? t().al.note : t().wl.note) = "";
  return "";
}
const char *warmArm(bool on, const warmup::Config &c) {
  if (state == State::Warm) return "A warm-up test is running";
  warmPlan.cfg = warmup::checked(c);
  return arm(on, false);
}
static const char *mayPredict(const adaptive::Config &c) {  // (of the web or the screen: only looking)
  if (!c.predict) return "";
  static abtest::Setup &now = inPsram<abtest::Setup>();
  static predict::Saved *s = (predict::Saved *)heap_caps_malloc(2 * sizeof(predict::Saved), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s) return "Not enough memory now";
  thermalcal::frozen(now.cal, now.trim);
  return models::warmToPlay(now, s);
}
const char *adaptArm(bool on, const adaptive::Config &c) {
  if (state == State::Warm) return "A warm-up test is running";
  const adaptive::Config was = warmPlan.adapt;
  warmPlan.adapt = adaptive::checked(c);
  if (const char *no = on ? mayPredict(warmPlan.adapt) : ""; *no) return warmPlan.adapt = was, no;
  return arm(on, true);
}
static const char *mayWarm() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "A drift test is running";
  if (state == State::Quick) return "Quick Cal is measuring";
  if (state == State::Warm) return "A warm-up test is running already";
  if (!datalog::sdPresent() && LittleFS.totalBytes() - LittleFS.usedBytes() < 400 * 1024) return "The memory is full: delete an old test";
  return "";
}
const char *warmStart(const warmup::Config &c) {
  if (const char *no = mayWarm(); *no) return no;
  Guard lk;
  askWarm = warmup::checked(c), askAda = false;
  ask = Ask::Warm;
  return "";
}
const char *adaptStart(const adaptive::Config &c) {
  if (const char *no = mayWarm(); *no) return no;
  if (const char *no = mayPredict(adaptive::checked(c)); *no) return no;
  Guard lk;
  askAdapt = adaptive::checked(c), askAda = true;
  ask = Ask::Warm;
  return "";
}
adaptive::Live adaptLive() {
  Guard lk;
  return t().al;
}
void adaptTable(const std::function<void(const adaptive::Table &)> &fn) {
  Guard lk;
  fn(t().adTable);
}
warmup::Live warmLive() {
  Guard lk;
  return t().wl;
}
// The clock is there: note it, and give the file its real time as a name
static void warmClockNow() {
  Test &x = t();
  const uint32_t clock = now();
  if (x.warmClock || !x.warmHeadOk || clock < CLOCK_OK) return;
  x.warmClock = true;
  markWarm(warmup::CLOCK);
  const uint32_t began = clock - (thermstate::sinceOnMs() - x.warmBeganOnMs) / 1000, old = x.warmHead.session;
  if (began == old || there(true, warmPath(began, x.ada)) || there(false, warmPath(began, x.ada))) return;
  bool ok = false;
  for (bool sd : {true, false})
    if (there(sd, warmPath(old, x.ada))) {
      CardLock lk(sd);
      ok |= fsOf(sd).rename(warmPath(old, x.ada), warmPath(began, x.ada));
    }
  if (!ok) return;
  warmListOk = false;
  x.warmHead.session = warmPlan.session = began;
  saveWarmPlan();
  Guard lk;
  (x.ada ? x.al.session : x.wl.session) = began;
}
// Writes the head of a new test. A real unix time as its number when there is a clock, else the first free one after the last
static bool warmHeadNow() {
  Test &x = t();
  x.warmHead.start = thermstate::info();
  uint32_t id = now();
  if (id < CLOCK_OK) {
    id = std::max<uint32_t>(x.warmHead.start.prevUnix, 1) + 1;
    for (bool ada : {false, true}) {
      const auto all = warmFiles(ada);
      if (!all.empty()) id = std::max(id, all.back() + 1);
    }
  }
  x.warmHead.session = id;
  if (!appendWarmHead(false)) return false;
  warmListOk = false;
  warmPlan.session = id;
  saveWarmPlan();
  x.warmHeadOk = true;
  Guard lk;
  (x.ada ? x.al.session : x.wl.session) = id;
  return true;
}
static void warmLeave(const char *why) {  // part of leave()
  Test &x = t();
  const bool done = !strcmp(why, "Finished");
  if (x.ada && x.adapt.cut(millis())) appendWarm(&x.adapt.sweep(), sizeof(adaptive::Sweep));
  if (!x.ada && x.warm.cut(millis())) appendWarm(&x.warm.sweep(), sizeof(warmup::Sweep));
  if (x.warmHeadOk) markWarm(done ? warmup::FINISHED : warmup::STOPPED);
  if (done && x.ada && x.adHead.cfg.predict && !adaptive::againS(x.adHead.cfg))  // (with a C4 more it is no proof of the model alone)
    for (int o = 0; o < OSCS; o++) {  // the notes after the stop, and the 88 keys
      static adaptive::Tally &all = inPsram<adaptive::Tally>();
      all = x.adTable.cell[o][adaptive::ALL][adaptive::ADAPTIVE], all.add(x.adTable.cell[o][adaptive::KEYS88][adaptive::ADAPTIVE]);
      const uint8_t stop = x.adHead.cfg.predict == adaptive::NEVER ? 255 : x.adHead.cfg.predict - 1;
      if (all.n > 50) models::warmPlayed(o, x.record.s[o], x.warmHead.session, stop, {all.rms(), all.p95(), all.max, all.within(2)});
    }
  warmPlan.session = 0, warmPlan.armed = 0;  // it did what it was armed for (or somebody stopped it)
  saveWarmPlan();
  Guard lk;
  if (x.ada) x.al.running = x.al.last = false, x.al.step = -1, x.al.leftS = 0, x.al.note = why;
  else x.wl.running = false, x.wl.step = -1, x.wl.note = why;
}
// v3.64 the three-point test: one sweep after the other, and all the keys at the end
static bool adaptPoll(uint32_t ms, float rh) {
  Test &x = t();
  adaptive::Runner &w = x.adapt;
  const uint32_t on = thermstate::sinceOnMs(), since = on - x.warmBeganOnMs, whole = x.adHead.cfg.durationS * 1000;
  const bool last = since >= whole;
  if (!w.running()) {
    if (last && (x.adaDone || !x.adHead.cfg.last88)) {
      warmClockNow();
      leave("Finished");
      return true;
    }
    const abtest::Climate c = thermalcal::climate(rh);
    if (std::isnan(c.filteredC) && ms - x.warmMs < 3000 && x.warmId < 0) return true;  // the first temperature takes a moment
    if (!x.warmHeadOk && !warmHeadNow()) {
      leave("Could not write the file");
      return true;
    }
    warmClockNow();
    w.start(++x.warmId, thermstate::info().bootId, on, ms, x.warmAgain ? keydrift::flag::RESTART : 0, last);
    x.warmAgain = false;
  }
  if (w.tick(ms)) {  // (of all the keys: after every ten, and then it goes on)
    if (!w.running()) {
      freq::toneStop();
      holdBoth(0, false);
      x.sweepEndMs = ms, x.sweptBefore = true;
      x.adaDone = w.sweep().last;
    }
    if (!appendWarm(&w.sweep(), sizeof(adaptive::Sweep))) {
      Guard lk;
      x.al.note = "Could not save the last sweep";
    }
    showAdapt(w.sweep());
  }
  if (ms - x.reassertMs >= 250) {
    x.reassertMs = ms;
    if (!w.running()) holdBoth(0, false);
    Guard lk;
    adaptive::Live &l = x.al;
    l.elapsedS = since / 1000, l.last = w.running() && w.last();
    l.step = w.running() ? w.step() : -1;
    if (w.running()) l.key = w.key(), l.way = w.way(), l.steps = w.steps();
    // About 3.5 s per key at the end
    l.leftS = l.last ? (l.steps - l.step) * 7 / 2 : (last ? 0 : (whole - since) / 1000) + (x.adHead.cfg.last88 && !x.adaDone ? 340 : 0);
    for (int o = 0; o < OSCS; o++) l.scale[o] = w.scale(o), l.scaleOnMs[o] = w.scaleOnMs(o);
  }
  return true;
}
// True = it plays notes, or just did
static bool warmPoll(uint32_t ms, float rh) {
  Test &x = t();
  warmup::Runner &w = x.warm;
  const uint32_t on = thermstate::sinceOnMs(), since = on - x.warmBeganOnMs;
  if (!w.running()) {
    if (since >= x.warmHead.cfg.durationS * 1000) {
      warmClockNow();
      leave("Finished");
      return true;
    }
    const abtest::Climate c = thermalcal::climate(rh);
    if (std::isnan(c.filteredC) && ms - x.warmMs < 3000 && x.warmId < 0) return true;  // the first temperature takes a moment
    if (!x.warmHeadOk && !warmHeadNow()) {
      leave("Could not write the file");
      return true;
    }
    warmClockNow();
    // The schedule: every interval, or at once when the sweep before took longer. Never two at the same time
    const uint32_t every = x.warmHead.cfg.intervalS * 1000;
    if (x.warmId < 0 || x.warmAgain || ms - x.warmMs >= every) {
      const uint32_t late = x.warmId < 0 || x.warmAgain ? 0 : ms - x.warmMs - every;
      w.start(++x.warmId, thermstate::info().bootId, on, ms, x.warmAgain ? keydrift::flag::RESTART : 0, late);
      x.warmMs = ms, x.warmAgain = false;
    }
  }
  if (w.tick(ms)) {
    freq::toneStop();
    holdBoth(0, false);
    x.sweepEndMs = ms, x.sweptBefore = true;
    if (!appendWarm(&w.sweep(), sizeof(warmup::Sweep))) {
      Guard lk;
      x.wl.note = "Could not save the last sweep";
    }
    showWarm(w.sweep());
  }
  if (ms - x.reassertMs >= 250) {
    x.reassertMs = ms;
    if (!w.running()) holdBoth(0, false);
    Guard lk;
    x.wl.elapsedS = since / 1000;
    x.wl.step = w.running() ? w.step() : -1;
    if (w.running()) x.wl.key = w.key();
  }
  return true;
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  LittleFS.mkdir("/multi");
  if (datalog::sdPresent()) {
    CardLock lk(true);
    SD.mkdir("/multi");
  }
  if (warmBegin()) return;  // (a drift test that was running goes on after it)
  if (goOn()) return;
  const auto all = sessions();
  // (a long 88-note test would keep the module from starting for seconds: that one only when asked for)
  if (!all.empty() && !all.back().keys) recall(all.back().id);
}

// ---------------------------------------------------------------- asking
const char *tune() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running";
  if (state == State::Quick) return "Quick Cal is measuring";
  if (state == State::Warm) return "A warm-up test is running";
  Guard lk;
  ask = Ask::Tune;
  return "";
}
const char *start(const Plan &c) {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running already";
  if (state == State::Quick) return "Quick Cal is measuring";
  if (state == State::Warm) return "A warm-up test is running";
  if (now() < CLOCK_OK) return "No clock yet: it needs WiFi once";
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < 100 * 1024) return "The memory is full: delete an old test";
  if (c.keys && roomFor(datalog::sdPresent()) < needs(checked(c)))
    return datalog::sdPresent() ? "Not enough room on the SD card for this test" : "No SD card, and not enough room on the flash";
  Guard lk;
  askCfg = checked(c);
  ask = Ask::Start;
  return "";
}
const char *quickStart() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "A drift test is running";
  if (state == State::Warm) return "A warm-up test is running";
  if (std::isnan(thermalcal::climate(NAN).filteredC)) return "No temperature: the sensor does not answer";
  Guard lk;
  if (t().ql.busy()) return "It is measuring already";
  ask = Ask::Quick;
  return "";
}
const char *quickApply() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "A drift test is running";
  if (state == State::Warm) return "A warm-up test is running";
  const thermal::Adjust a = thermalcal::adjust();
  static thermal::Cal &now = inPsram<thermal::Cal>();
  Guard lk;
  float trim[2];
  thermalcal::frozen(now, trim);
  if (!t().ql.canApply()) return "Measure first";
  if (!(a == t().qAdj) || now.sum != t().quick.model.cal.sum) return "The calibration changed since: measure again";
  ask = Ask::Apply;
  return "";
}
quickcal::Live quickLive() {
  Guard lk;
  return t().ql;
}
void stop() {
  Guard lk;
  ask = Ask::Stop;
}
bool active() { return state != State::Off; }
bool longTest() { return state == State::Running || state == State::Warm; }

Where where() {
  static constexpr const char *WAY[] = {"raw", "current"};
  const Test &x = t();
  Where w;
  if (state == State::Warm && x.ada) {
    const bool on = x.adapt.running();
    w = {on && x.adapt.last() ? "88 keys at the end" : on ? "three-point sweep" : "between sweeps", "", x.adHead.base.session, x.warmId, on ? x.adapt.key() : -1};
    if (on) w.what = x.adapt.way() < 2 ? WAY[x.adapt.way()] : x.adHead.cfg.predict ? "predicted" : "adaptive";
  } else if (state == State::Warm) {
    w = {x.warm.running() ? "warm-up sweep" : "between sweeps", "", x.warmHead.session, x.warmId, x.warm.running() ? x.warm.key() : -1};
  } else if (state == State::Quick) {
    w.phase = "quick cal";
  } else if (state == State::Running) {
    const bool ab = x.ab.running(), on = ab || x.keyRun.running();
    w = {x.st.cfg.ab ? "A/B test" : "drift test", "", x.session, (int)x.st.done, ab ? x.ab.key() : on ? x.keyRun.key() : -1};
  }
  return w;
}
Status status() {
  Guard lk;
  return t().st;
}

static void startNow(const Plan &c) {
  Test &x = t();
  FileHead h{};
  h.magic = c.keys ? keydrift::HEAD : MAGIC;
  h.session = now();
  h.cfg = c;
  snprintf(h.fw, sizeof h.fw, "%s", FW_VERSION);
  const bool sd = c.keys && datalog::sdPresent();
  bool ok;
  if (c.ab) {  // the table and the settings go into the file: what happens to them later doesn't matter
    abtest::Head &a = x.abHead;
    memset((void *)&a, 0, sizeof a);
    const thermalcal::Settings s = thermalcal::settings();
    h.magic = abtest::HEAD;
    a.base = h;
    thermalcal::frozen(a.setup.cal, a.setup.trim);
    a.setup.opt = s.opt, a.setup.tauS = s.tauS, a.setup.turns = s.turns;
    ok = append(pathOf(h.session, Kind::Ab), &a, sizeof a, sd);
    thermalcal::smoothing(s.tauS);
  } else {
    ok = append(pathOf(h.session, kindOf(c)), &h, sizeof h, sd);
  }
  listOk = false;
  File f = LittleFS.open(RUN_FILE, FILE_WRITE);
  const bool marked = f && f.write((const uint8_t *)&h.session, 4) == 4;
  f.close();
  if (!ok || !marked || !recall(h.session)) return leave("Could not write the file");
  x.restarted = false;
  if (c.keys) {
    const uint32_t mb10 = (uint32_t)(roomFor(sd) * 10 / 1048576);
    Guard lk;
    x.st.freeMb10 = mb10;
  }
  enter(State::Running);
}

// ---------------------------------------------------------------- Quick Cal (v3.61)
static void quickNow(bool apply) {
  Test &x = t();
  quickcal::Live l = quickLive();
  if (apply) {
    thermal::Adjust a = thermalcal::adjust();
    for (int o = 0; o < OSCS; o++) {
      l.before[o] = l.now[o].rms, l.predicted[o] = NAN;
      if (l.now[o].wantsChange()) a.trim[o] = (float)l.now[o].suggested, l.predicted[o] = l.now[o].predicted;
    }
    thermalcal::setAdjust(a, "quick cal", true);
  } else {
    l = quickcal::Live();
  }
  x.qAdj = thermalcal::adjust();
  thermalcal::frozen(x.quick.model.cal, x.quick.model.trim);
  x.quick.model.opt = thermalcal::settings().opt;
  for (int o = 0; o < OSCS; o++) l.trim[o] = x.quick.model.trim[o];
  l.phase = apply ? quickcal::Phase::Verifying : quickcal::Phase::Measuring;
  l.done = 0, l.note = "";
  enter(State::Quick);
  x.quick.start(millis());
  Guard lk;
  x.ql = l;
}
static void quickReady() {
  Test &x = t();
  const quickcal::Result &a = x.quick.result(0), &b = x.quick.result(1);
  {
    Guard lk;
    quickcal::Live &l = x.ql;
    l.now[0] = a, l.now[1] = b;
    // (after Apply too: if it is still off, the new suggestion can be applied again)
    l.phase = !a.usable() && !b.usable() ? quickcal::Phase::Failed
              : l.phase == quickcal::Phase::Verifying ? quickcal::Phase::Verified : quickcal::Phase::Suggest;
  }
  leave("");
}

// ---------------------------------------------------------------- from the control task
bool poll(bool climateOk, float tempC, float rh) {
  Test &x = t();
  Ask a;
  Plan c;
  {
    Guard lk;
    a = ask, c = askCfg;
    ask = Ask::None;
  }
  if (a == Ask::Stop && state != State::Off) {
    const bool warm = state == State::Warm;
    leave("Stopped");
    if (warm) goOn();
  }
  if (a == Ask::Tune && state != State::Running && state != State::Warm) enter(State::Tuning), x.tuneMs = millis();
  if (a == Ask::Start && state != State::Running && state != State::Warm) startNow(c);
  if (a == Ask::Warm && state != State::Running && state != State::Quick && state != State::Warm) {
    if (askAda) warmPlan.adapt = askAdapt;
    else warmPlan.cfg = askWarm;
    x.ada = askAda, warmPlan.ada = askAda;
    const char *no = readyToPredict();
    if (!*no) {
      warmEnter(false);
    } else {
      Guard lk;
      x.al.note = no;
    }
  }
  if ((a == Ask::Quick || a == Ask::Apply) && state != State::Running && state != State::Quick && state != State::Warm) quickNow(a == Ask::Apply);
  const uint32_t ms = millis();
  if (state == State::Off) return false;
  // v3.72.4 writing the flash stops both cores, and then samples get lost. So during a test the logs wait for the flash, just like
  // while you play. (Without an SD card they can't wait: that log would be gone after a power cut)
  if (state != State::Tuning && datalog::sdPresent()) voct::music();

  if (!voct::bipolar()) leave("Stopped: SW3 was set to 0..10 V");
  else if (voct::swapped() != x.swapped) leave("Stopped: the pairing of the jacks was changed");
  else if (state == State::Tuning && ms - x.tuneMs > TUNE_MAX_MS) leave("Tuning closed after an hour");
  if (state == State::Off) return false;

  // --- the sweep that runs
  freq::Reading r[OSCS];
  for (int o = 0; o < OSCS; o++) r[o] = freq::latestFast(o);
  if (state == State::Warm) {
    if (x.ada) {
      play(x.adapt, r, ms, [&](const float *hint, float *v) { x.adapt.prepare(thermalcal::climate(rh), ms, hint, v); });
      adaptPoll(ms, rh);
    } else {
      play(x.warm, r, ms, [&](const float *hint, float *v) { x.warm.prepare(thermalcal::climate(rh), ms, hint, v); });
      warmPoll(ms, rh);
    }
    if (state == State::Off) goOn();  // finished: a drift test that was cut off gets its turn
    return true;
  }
  if (x.run.wantsNote()) {
    const float v = voltsOf(x.run.step());
    uint16_t dac[OSCS];
    bool clip[OSCS];
    uint32_t seq[OSCS];
    holdBoth(v, false);
    for (int o = 0; o < OSCS; o++) {
      const voctcode::Code code = voct::codeFor(o, v);
      dac[o] = code.code();
      clip[o] = code.clip() != 0;
      seq[o] = freq::latestFast(o).seq;  // after the voltage changed
    }
    x.run.began(seq, dac, clip, ms);
  }
  for (int o = 0; o < OSCS; o++) x.run.add(o, r[o].seq, r[o].valid, r[o].hz, r[o].vpp, ms);
  if (x.run.tick(ms, tempC, rh, climateOk)) {
    holdBoth(0, false);
    x.sweepEndMs = ms;
    x.sweptBefore = true;
    x.base.add(x.run.sweep());
    if (!append(pathOf(x.session), &x.run.sweep(), sizeof(Sweep))) {
      Guard lk;
      x.st.note = "Could not save the last sweep";
    }
    show(x.run.sweep());
  }
  // --- or all 88 keys: the same, only the tone meter does the measuring
  keydrift::Runner &kr = x.keyRun;
  if (kr.wantsNote()) {
    const float v = keydrift::voltsOf(kr.key());
    uint16_t dac[OSCS];
    bool clip[OSCS];
    uint32_t seq[OSCS];
    holdBoth(v, false);
    for (int o = 0; o < OSCS; o++) {
      const voctcode::Code code = voct::codeFor(o, v);
      dac[o] = code.code();
      clip[o] = code.clip() != 0;
      seq[o] = freq::latestFast(o).seq;
    }
    kr.began(seq, dac, clip, ms);
  }
  if (kr.running()) {
    for (int o = 0; o < OSCS; o++) {
      tonemeter::Point p[8];
      const int n = freq::tonePoints(o, p, 8);
      for (int i = 0; i < n; i++) kr.add(o, p[i], ms);
      double hz;
      if (kr.wantsMeter(o, ms, hz)) freq::toneStart(o, hz);
      kr.rough(o, r[o].seq, r[o].valid, r[o].hz, r[o].vpp);
    }
    if (kr.tick(ms, tempC, rh, climateOk)) {
      freq::toneStop();
      holdBoth(0, false);
      x.sweepEndMs = ms;
      x.sweptBefore = true;
      if (!appendKeys(&kr.sweep(), sizeof(keydrift::Sweep))) {
        Guard lk;
        x.st.note = "Could not save the last sweep";
      } else if (x.keyOnFlash && datalog::sdPresent()) {
        Guard lk;
        x.st.sd = false;
        x.st.note = "SD card failed: saving to the flash";
      }
      showKeys(kr.sweep());
      if (x.st.freeMb10) {  // looked up before: then it is quick
        const uint32_t mb10 = (uint32_t)(roomFor(!x.keyOnFlash) * 10 / 1048576);
        Guard lk;
        x.st.freeMb10 = mb10;
      }
    }
  }
  // --- or the thermal validation: each note raw and compensated, so each jack gets its own voltage
  abtest::Runner &ab = x.ab;
  play(ab, r, ms, [&](const float *hint, float *v) { ab.prepare(thermalcal::climate(rh), ms, hint, v); });
  if (ab.running()) {
    const abtest::Runner::Ready ready = ab.tick(ms);
    if (ready != abtest::Runner::Ready::No) {
      freq::toneStop();
      holdBoth(0, false);
      x.sweepEndMs = x.checkMs = ms;
      x.sweptBefore = x.checked = true;
      const bool sweep = ready == abtest::Runner::Ready::Sweep;
      if (!(sweep ? appendKeys(&ab.sweep(), sizeof(abtest::Sweep)) : appendKeys(&ab.check(), sizeof(abtest::Check)))) {
        Guard lk;
        x.st.note = "Could not save the last measurement";
      } else if (x.keyOnFlash && datalog::sdPresent()) {
        Guard lk;
        x.st.sd = false;
        x.st.note = "SD card failed: saving to the flash";
      }
      if (sweep) {
        showAb(ab.sweep());
        if (x.st.freeMb10) {  // looked up before: then it is quick
          const uint32_t mb10 = (uint32_t)(roomFor(!x.keyOnFlash) * 10 / 1048576);
          Guard lk;
          x.st.freeMb10 = mb10;
        }
      } else {
        Guard lk;
        showC4(ab.check().place, ab.check().t);
      }
    }
  }
  // --- or Quick Cal
  quickcal::Runner &q = x.quick;
  play(q, r, ms, [&](const float *hint, float *v) { q.prepare(thermalcal::climate(rh).filteredC, hint, v); });
  if (q.running()) {
    if (q.tick(ms)) {
      quickReady();
      return true;
    }
  }
  const bool sweeping = x.run.running() || kr.running() || ab.running() || q.running();
  // Back at C4: 3 seconds until the 1 s readings are clean again
  const bool after = x.sweptBefore && !sweeping && ms - x.sweepEndMs < 3000;

  // --- the next one
  const uint32_t clock = now();
  const bool clockOk = clock >= CLOCK_OK;
  if (state == State::Running && clockOk && !sweeping) {
    if (finished(x.session, x.st.cfg, clock)) {
      leave("Finished");
      return after;
    }
    const int32_t id = due(x.session, x.st.cfg, x.lastId, clock);
    const bool isAb = x.st.cfg.ab;
    const uint32_t left = x.st.cfg.intervalS - (clock - x.session) % x.st.cfg.intervalS;
    if (isAb && ((id < 0 && ms - x.checkMs >= 60000 && left > 15) || !x.checked)) {
      // C4 once a minute, and always before the first sweep: that one needs a reference too
      ab.startCheck(clock, x.lastId, ms, x.st.cfg.settleMs);
    } else if (id >= 0 && isAb) {
      x.lastId = id;
      markAb(abtest::BEGAN);
      const uint32_t n = x.st.done;  // up, down, and the order of raw and compensated, in turns
      ab.start(clock, id, ms, x.st.cfg.settleMs, (x.restarted ? flag::RESTART : 0) | (n % 2 ? keydrift::flag::DOWN : 0), n,
               (clock - x.session - id * x.st.cfg.intervalS) * 1000);
      x.restarted = false;
    } else if (id >= 0) {
      x.lastId = id;
      const uint8_t again = x.restarted ? flag::RESTART : 0;
      if (x.st.cfg.keys) kr.start(clock, id, ms, x.st.cfg.settleMs, again | (x.nextDown ? keydrift::flag::DOWN : 0));
      else x.run.start(clock, id, ms, x.st.cfg, again);
      x.restarted = false;
    }
  }

  // Four times a second: the jacks once more (whatever happened to them), and the numbers for the screen
  if (ms - x.reassertMs >= 250) {
    x.reassertMs = ms;
    if (!sweeping) holdBoth(0, !after);
    Guard lk;
    x.st.step = x.run.running() ? x.run.step() : kr.running() ? kr.step() : ab.sweeping() ? ab.step() : -1;
    x.st.steps = x.st.cfg.keys ? keydrift::STEPS : STEPS;
    if (kr.running()) x.st.key = kr.key(), x.st.down = kr.down();
    if (ab.running()) x.st.key = ab.key(), x.st.down = ab.down();
    if (x.st.cfg.ab) {
      const abtest::Climate c = thermalcal::climate(rh);
      const thermal::Cal &cal = x.abHead.setup.cal;
      x.live.filteredC = c.filteredC, x.live.rate = c.rate;
      x.live.beyond = c.filteredC < cal.trainLo || c.filteredC > cal.trainHi;
      x.live.checking = ab.running() && !ab.sweeping();
      x.live.comp = ab.running() && ab.way() == abtest::COMP;
    }
    if (q.running()) x.ql.done = q.done(), x.ql.key = q.key();
    x.st.climateOk = climateOk;
    x.st.tempC = tempC;
    x.st.rh = rh;
    x.st.elapsedS = state == State::Running && clockOk ? clock - x.session : 0;
    x.st.nextS = x.st.cfg.intervalS - x.st.elapsedS % x.st.cfg.intervalS;
    for (int o = 0; o < OSCS; o++) x.st.nowCt[o] = r[o].valid && !sweeping ? 1200 * log2f(r[o].hz / 261.625565f) : NAN;
  }
  return sweeping || after;
}

}  // namespace octdrift
