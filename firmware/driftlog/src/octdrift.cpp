#include "octdrift_task.h"

#include <LittleFS.h>
#include <SD.h>

#include <algorithm>

#include "datalog.h"
#include "freq.h"
#include "modengine.h"
#include "psram_alloc.h"
#include "tftbus.h"
#include "tuner.h"
#include "voct.h"

extern const char *FW_VERSION;  // main.cpp

namespace octdrift {

static constexpr const char *RUN_FILE = "/multi/run";
static constexpr uint32_t TUNE_MAX_MS = 60 * 60000UL;  // forgotten: give the jacks back after an hour
static constexpr uint32_t CLOCK_OK = 1700000000;

enum class Ask : uint8_t { None, Start, Tune, Stop };

// Everything the control task needs, in the PSRAM
struct Test {
  Status st;
  Runner run;
  Baseline base;
  keydrift::Runner keyRun;       // v3.48 the 88 keys
  keydrift::Baseline keyBase;
  keydrift::Sweep keyLast;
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

static String pathOf(uint32_t session, bool keys = false) { return "/multi/" + String(session) + (keys ? ".key" : ".oct"); }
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
    const bool keys = n.endsWith(".key");
    if (keys || n.endsWith(".oct")) v.push_back({(uint32_t)strtoul(n.c_str(), nullptr, 10), keys});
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

// One file, on the card or the flash. Between two sweeps the screen gets its turn.
static bool readKeyFile(bool sd, uint32_t session, FileHead &head, uint32_t &why, keydrift::Sweep &w,
                        const std::function<void(const keydrift::Sweep &)> &fn) {
  File f;
  bool ok;
  size_t at = sizeof head, size = 0;
  {
    CardLock lk(sd);
    const String path = pathOf(session, true);
    if (!fsOf(sd).exists(path)) return false;
    f = fsOf(sd).open(path, FILE_READ);
    ok = f && f.read((uint8_t *)&head, sizeof head) == sizeof head && head.magic == keydrift::HEAD;
    if (ok) size = f.size();
  }
  int lost = 0;
  while (ok && at + 12 <= size && lost < 64) {
    uint32_t mark[3];
    bool sweep = false;
    {
      CardLock lk(sd);
      if (!f.seek(at) || f.read((uint8_t *)mark, 12) != 12) break;
      if (mark[0] == keydrift::SWEEP && at + sizeof w <= size) {
        memcpy(&w, mark, 12);
        sweep = f.read((uint8_t *)&w + 12, sizeof w - 12) == sizeof w - 12;
      }
    }
    if (sweep) {
      why = 0;  // it went on after a restart
      at += sizeof w;
      fn(w);
    } else if (mark[0] == keydrift::END) {
      why = mark[2];
      at += sizeof(keydrift::End);
    } else {  // a record that was cut off by a power cut: look for the next one
      lost++;
      bool found = false;
      uint8_t part[64];
      for (at++; at + 4 <= size && !found;) {
        CardLock lk(sd);
        if (!f.seek(at)) break;
        const int n = f.read(part, sizeof part);
        if (n < 4) break;
        int i = 0;
        for (; i + 4 <= n; i++) {
          uint32_t m;
          memcpy(&m, part + i, 4);
          if (m == keydrift::SWEEP || m == keydrift::END) {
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
bool readKeys(uint32_t session, FileHead &head, uint32_t &why, const std::function<void(const keydrift::Sweep &)> &fn) {
  // Two tasks may read: each its own buffer, 5 KB from the PSRAM for a moment
  std::vector<keydrift::Sweep, PsramAllocator<keydrift::Sweep>> w(1);
  why = 0;
  bool ok = datalog::sdPresent() && readKeyFile(true, session, head, why, w[0], fn);
  // The card failed halfway? Then the rest went to the flash
  if (readKeyFile(false, session, head, why, w[0], fn)) ok = true;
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
  const String keys = pathOf(session, true);
  if (LittleFS.exists(keys)) ok |= LittleFS.remove(keys);
  if (datalog::sdPresent()) {
    CardLock lk(true);
    if (SD.exists(keys)) ok |= SD.remove(keys);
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
  const String path = pathOf(x.session, true);
  if (!x.keyOnFlash) {
    if (append(path, data, n, true)) return true;
    x.keyOnFlash = true;
  }
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < n + 100 * 1024) return false;
  if (!LittleFS.exists(path)) {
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
  return (uint64_t)((c.durationS ? c.durationS : 7 * 86400) / c.intervalS + 1) * sizeof(keydrift::Sweep);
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

static void leave(const char *why) {
  t().run.stop();
  t().keyRun.stop();
  freq::toneStop();
  if (state == State::Running) {
    LittleFS.remove(RUN_FILE);
    if (t().st.cfg.keys) {
      const keydrift::End e = {keydrift::END, now(), strcmp(why, "Finished") ? 2u : 1u};
      appendKeys(&e, sizeof e);
    }
  }
  state = State::Off;
  holdBoth(NAN, true);
  modengine::setTestHold(false);
  Guard lk;
  t().st.state = State::Off;
  t().st.step = -1;
  t().st.note = why;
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
  x.st.cfg.keys = true;
  x.st.cfg = checked(x.st.cfg);
  x.st.sd = !x.keyOnFlash;
  return true;
}
bool lastKeys(const std::function<void(const keydrift::Sweep &, const keydrift::Baseline &)> &fn) {
  Guard lk;
  if (!t().st.cfg.keys || !t().st.done) return false;
  fn(t().keyLast, t().keyBase);
  return true;
}

// Fills in everything from the file: after a restart, and for the last test when none runs
static bool recall(uint32_t session) {
  if (LittleFS.exists(pathOf(session, true))) return recallKeys(session);
  if (datalog::sdPresent()) {
    bool there;
    {
      CardLock lk(true);
      there = SD.exists(pathOf(session, true));
    }
    if (there) return recallKeys(session);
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
  x.st.cfg.keys = false;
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
  Guard lk;
  ask = Ask::Tune;
  return "";
}
const char *start(const Plan &c) {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running already";
  if (now() < CLOCK_OK) return "No clock yet: it needs WiFi once";
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < 100 * 1024) return "The memory is full: delete an old test";
  if (c.keys && roomFor(datalog::sdPresent()) < needs(checked(c)))
    return datalog::sdPresent() ? "Not enough room on the SD card for this test" : "No SD card, and not enough room on the flash";
  Guard lk;
  askCfg = checked(c);
  ask = Ask::Start;
  return "";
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
  const bool ok = append(pathOf(h.session, c.keys), &h, sizeof h, sd);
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
  const bool sweeping = x.run.running() || kr.running();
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
    if (id >= 0) {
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
    x.st.step = x.run.running() ? x.run.step() : kr.running() ? kr.step() : -1;
    x.st.steps = x.st.cfg.keys ? keydrift::STEPS : STEPS;
    if (kr.running()) x.st.key = kr.key(), x.st.down = kr.down();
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
