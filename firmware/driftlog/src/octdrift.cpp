#include "octdrift_task.h"

#include <LittleFS.h>

#include <algorithm>

#include "freq.h"
#include "modengine.h"
#include "psram_alloc.h"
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
static Config askCfg;
static volatile State state = State::Off;

static String pathOf(uint32_t session) { return "/multi/" + String(session) + ".oct"; }
static uint32_t now() { return (uint32_t)time(nullptr); }

// ---------------------------------------------------------------- files
std::vector<uint32_t> sessions() {
  std::vector<uint32_t> v;
  File dir = LittleFS.open("/multi");
  if (!dir || !dir.isDirectory()) return v;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    String n = f.name();
    n = n.substring(n.lastIndexOf('/') + 1);
    if (n.endsWith(".oct")) v.push_back(strtoul(n.c_str(), nullptr, 10));
  }
  std::sort(v.begin(), v.end());
  return v;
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
  return LittleFS.remove(pathOf(session));
}

static bool append(const String &path, const void *data, size_t n) {
  voct::Busy busy("drift test");
  File f = LittleFS.open(path, FILE_APPEND);
  if (!f) return false;
  const bool ok = f.write((const uint8_t *)data, n) == n;
  f.close();
  return ok;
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
  if (state == State::Running) LittleFS.remove(RUN_FILE);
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

// Fills in everything from the file: after a restart, and for the last test when none runs
static bool recall(uint32_t session) {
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
  x.st.cfg = checked(h.cfg);
  return true;
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  LittleFS.mkdir("/multi");
  uint32_t session = 0;
  if (File f = LittleFS.open(RUN_FILE, FILE_READ)) f.read((uint8_t *)&session, sizeof session);
  if (session && recall(session) && voct::bipolar()) {
    t().restarted = true;
    enter(State::Running);  // the jacks go to 0 V now, the sweeps wait for the clock
    return;
  }
  if (session) LittleFS.remove(RUN_FILE);
  const auto all = sessions();
  if (!all.empty()) recall(all.back());
}

// ---------------------------------------------------------------- asking
const char *tune() {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running";
  Guard lk;
  ask = Ask::Tune;
  return "";
}
const char *start(const Config &c) {
  if (!voct::bipolar()) return "Set SW3 to -5..+5 V first (switch and setting)";
  if (state == State::Running) return "The test is running already";
  if (now() < CLOCK_OK) return "No clock yet: it needs WiFi once";
  if (LittleFS.totalBytes() - LittleFS.usedBytes() < 100 * 1024) return "The memory is full: delete an old test";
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

static void startNow(const Config &c) {
  Test &x = t();
  FileHead h{};
  h.magic = MAGIC;
  h.session = now();
  h.cfg = c;
  snprintf(h.fw, sizeof h.fw, "%s", FW_VERSION);
  const bool ok = append(pathOf(h.session), &h, sizeof h);
  File f = LittleFS.open(RUN_FILE, FILE_WRITE);
  const bool marked = f && f.write((const uint8_t *)&h.session, 4) == 4;
  f.close();
  if (!ok || !marked || !recall(h.session)) return leave("Could not write the file");
  x.restarted = false;
  enter(State::Running);
}

// ---------------------------------------------------------------- from the control task
bool poll(bool climateOk, float tempC, float rh) {
  Test &x = t();
  Ask a;
  Config c;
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
  // Back at C4: 3 seconds until the 1 s readings are clean again
  const bool after = x.sweptBefore && !x.run.running() && ms - x.sweepEndMs < 3000;

  // --- the next one
  const uint32_t clock = now();
  const bool clockOk = clock >= CLOCK_OK;
  if (state == State::Running && clockOk && !x.run.running()) {
    if (finished(x.session, x.st.cfg, clock)) {
      leave("Finished");
      return after;
    }
    const int32_t id = due(x.session, x.st.cfg, x.lastId, clock);
    if (id >= 0) {
      x.lastId = id;
      x.run.start(clock, id, ms, x.st.cfg, x.restarted ? flag::RESTART : 0);
      x.restarted = false;
    }
  }

  // Four times a second: the jacks once more (whatever happened to them), and the numbers for the screen
  if (ms - x.reassertMs >= 250) {
    x.reassertMs = ms;
    if (!x.run.running()) holdBoth(0, !after);
    Guard lk;
    x.st.step = x.run.running() ? x.run.step() : -1;
    x.st.climateOk = climateOk;
    x.st.tempC = tempC;
    x.st.rh = rh;
    x.st.elapsedS = state == State::Running && clockOk ? clock - x.session : 0;
    x.st.nextS = x.st.cfg.intervalS - x.st.elapsedS % x.st.cfg.intervalS;
    for (int o = 0; o < OSCS; o++) x.st.nowCt[o] = r[o].valid && !x.run.running() ? 1200 * log2f(r[o].hz / 261.625565f) : NAN;
  }
  return x.run.running() || after;
}

}  // namespace octdrift
