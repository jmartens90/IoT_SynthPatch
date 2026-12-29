#include "octdrift_task.h"

#include <LittleFS.h>
#include <SD.h>

#include <algorithm>

#include "datalog.h"
#include "freq.h"
#include "modengine.h"
#include "psram_alloc.h"
#include "tftbus.h"
#include "thermalcal.h"
#include "tuner.h"
#include "voct.h"

extern const char *FW_VERSION;  // main.cpp

namespace octdrift {

static constexpr const char *RUN_FILE = "/multi/run";
static constexpr uint32_t TUNE_MAX_MS = 60 * 60000UL;  // forgotten: give the jacks back after an hour
static constexpr uint32_t CLOCK_OK = 1700000000;

enum class Ask : uint8_t { None, Start, Tune, Stop, Quick, Apply };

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
static volatile State state = State::Off;

enum class Kind : uint8_t { Six, Keys, Ab };
static Kind kindOf(const Plan &p) { return p.ab ? Kind::Ab : p.keys ? Kind::Keys : Kind::Six; }
static String pathOf(uint32_t session, Kind k = Kind::Six) {
  return "/multi/" + String(session) + (k == Kind::Ab ? ".abt" : k == Kind::Keys ? ".key" : ".oct");
}
static uint32_t now() { return (uint32_t)time(nullptr); }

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

// One file, on the card or the flash: a head and then records that each begin with their own magic number.
// size(magic) = how long such a record is (0 = there is no such record), take(buf) gets every whole one.
// Between two records the screen gets its turn.
static bool walk(bool sd, const String &path, void *head, size_t headSize, uint32_t headMagic, uint8_t *buf,
                 const std::function<size_t(uint32_t)> &sizeOf, const std::function<void()> &take) {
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
  while (ok && at + 12 <= size && lost < 64) {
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
      for (at++; at + 4 <= size && !found;) {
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
  bool ok = datalog::sdPresent() && walk(true, path, &head, sizeof head, abtest::HEAD, buf, size, take);
  if (walk(false, path, &head, sizeof head, abtest::HEAD, buf, size, take)) ok = true;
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
  listOk = false;
  bool ok = LittleFS.remove(pathOf(session));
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
  voct::Busy busy("drift test");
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

static void leave(const char *why) {
  t().run.stop();
  t().keyRun.stop();
  t().quick.stop();
  const bool part = t().ab.cut(millis());  // half a validation sweep is worth keeping, marked
  freq::toneStop();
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
  Guard lk;
  t().st.state = State::Off;
  t().st.step = -1;
  t().st.note = why;
  if (t().ql.busy()) t().ql.phase = quickcal::Phase::Failed, t().ql.note = why;  // cancelled, or the switch was turned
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

void begin() {
  mtx = xSemaphoreCreateMutex();
  LittleFS.mkdir("/multi");
  if (datalog::sdPresent()) {
    CardLock lk(true);
    SD.mkdir("/multi");
  }
  uint32_t session = 0;
  if (File f = LittleFS.open(RUN_FILE, FILE_READ)) f.read((uint8_t *)&session, sizeof session);
  if (session && recall(session) && voct::bipolar()) {
    t().restarted = true;
    if (t().st.cfg.ab) markAb(abtest::RESTARTED), thermalcal::smoothing(t().abHead.setup.tauS);
    enter(State::Running);  // the jacks go to 0 V now, the sweeps wait for the clock
    return;
  }
  if (session) LittleFS.remove(RUN_FILE);
  const auto all = sessions();
  // (a long 88-note test would keep the module from starting for seconds: that one only when asked for)
  if (!all.empty() && !all.back().keys) recall(all.back().id);
}

// ---------------------------------------------------------------- asking
const char *tune() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running";
  if (state == State::Quick) return "Quick Cal is measuring";
  Guard lk;
  ask = Ask::Tune;
  return "";
}
const char *start(const Plan &c) {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running already";
  if (state == State::Quick) return "Quick Cal is measuring";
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
  if (std::isnan(thermalcal::climate(NAN).filteredC)) return "No temperature: the sensor does not answer";
  Guard lk;
  if (t().ql.busy()) return "It is measuring already";
  ask = Ask::Quick;
  return "";
}
const char *quickApply() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "A drift test is running";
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
  if (a == Ask::Stop && state != State::Off) leave("Stopped");
  if (a == Ask::Tune && state != State::Running) enter(State::Tuning), x.tuneMs = millis();
  if (a == Ask::Start && state != State::Running) startNow(c);
  if ((a == Ask::Quick || a == Ask::Apply) && state != State::Running && state != State::Quick) quickNow(a == Ask::Apply);
  const uint32_t ms = millis();
  if (state == State::Off) return false;

  if (!voct::bipolar()) leave("Stopped: SW3 was set to 0..10 V");
  else if (voct::swapped() != x.swapped) leave("Stopped: the pairing of the jacks was changed");
  else if (state == State::Tuning && ms - x.tuneMs > TUNE_MAX_MS) leave("Tuning closed after an hour");
  if (state == State::Off) return false;

  // --- the sweep that runs
  freq::Reading r[OSCS];
  for (int o = 0; o < OSCS; o++) r[o] = freq::latestFast(o);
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
  if (ab.wantsNote()) {
    float v[OSCS], hint[OSCS];
    uint16_t dac[OSCS];
    bool clip[OSCS];
    uint32_t seq[OSCS];
    for (int o = 0; o < OSCS; o++) hint[o] = r[o].valid ? r[o].hz : 0;
    ab.prepare(thermalcal::climate(rh), ms, hint, v);
    for (int o = 0; o < OSCS; o++) {
      tuner::tuners[o].hold(v[o], false);
      const voctcode::Code code = voct::codeFor(o, v[o]);
      dac[o] = code.code();
      clip[o] = code.clip() != 0;
      seq[o] = freq::latestFast(o).seq;
    }
    ab.began(seq, dac, clip, ms);
  }
  if (ab.running()) {
    for (int o = 0; o < OSCS; o++) {
      tonemeter::Point p[8];
      const int n = freq::tonePoints(o, p, 8);
      for (int i = 0; i < n; i++) ab.add(o, p[i], ms);
      double hz;
      if (ab.wantsMeter(o, ms, hz)) freq::toneStart(o, hz);
      ab.rough(o, r[o].seq, r[o].valid, r[o].hz, r[o].vpp);
    }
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
  if (q.wantsNote()) {
    float v[OSCS], hint[OSCS];
    uint16_t dac[OSCS];
    bool clip[OSCS];
    uint32_t seq[OSCS];
    for (int o = 0; o < OSCS; o++) hint[o] = r[o].valid ? r[o].hz : 0;
    q.prepare(thermalcal::climate(rh).filteredC, hint, v);
    for (int o = 0; o < OSCS; o++) {
      tuner::tuners[o].hold(v[o], false);
      const voctcode::Code code = voct::codeFor(o, v[o]);
      dac[o] = code.code();
      clip[o] = code.clip() != 0;
      seq[o] = freq::latestFast(o).seq;
    }
    q.began(seq, dac, clip, ms);
  }
  if (q.running()) {
    for (int o = 0; o < OSCS; o++) {
      tonemeter::Point p[8];
      const int n = freq::tonePoints(o, p, 8);
      for (int i = 0; i < n; i++) q.add(o, p[i], ms);
      double hz;
      if (q.wantsMeter(o, ms, hz)) freq::toneStart(o, hz);
      q.rough(o, r[o].seq, r[o].valid, r[o].hz, r[o].vpp);
    }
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
