#include "ui_task.h"
#include "blelink.h"
#include "patchio.h"
#include "wifinet.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <qrcode.h>
#include <time.h>

#include <atomic>

#include "canvas.h"
#include <esp_heap_caps.h>
#include "datalog.h"
#include "freq.h"
#include "modengine.h"
#include "octdrift_task.h"
#include "thermalcal.h"
#include "panel.h"
#include "splash.h"
#include "storage.h"
#include "st7789.h"
#include "tuner.h"
#include "ui.h"
#include "thermstate.h"
#include "voct.h"
#include "vref_jacks.h"
#include "psram_alloc.h"
#include "web.h"
#include "webpatch.h"

extern const char *FW_VERSION;  // defined in main.cpp

extern volatile uint32_t loopsPerSec;  // main.cpp: how often loop() ran in the last second

namespace ui_task {

// THE settings; the Ui edits them through a reference. In the PSRAM (v3.60.2): the engine needs the internal RAM.
// Made by begin(), because the PSRAM does not work yet before setup().
static patch::Settings &settingsRef() {
  static patch::Settings &t = inPsram<patch::Settings>();
  return t;
}
#define cfg settingsRef()
static std::atomic<uint8_t> wifiReq{(uint8_t)patch::WifiMode::On};
static St7789 tft;
static bool screenOn = true;
static uint32_t lastInputMs = 0;
static bool dirty = false;           // settings changed, not yet saved
static uint32_t dirtyMs = 0;
static volatile bool taskStarted = false, canvasGood = false, testReq = false;
static volatile uint32_t frames = 0;
// A patch sent from the web page waits here until the ui task (which owns cfg) takes it.
// In the PSRAM (v3.44, almost 4 KB). A mutex guards it: copying takes too long to switch interrupts off.
static patch::Settings &webPatchRef() {
  static patch::Settings &t = inPsram<patch::Settings>();
  return t;
}
static volatile bool webPatchReady = false;
struct WebLock {
  static SemaphoreHandle_t mutex() {
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
  }
  WebLock() { xSemaphoreTake(mutex(), portMAX_DELAY); }
  ~WebLock() { xSemaphoreGive(mutex()); }
};

// ---------------------------------------------------------------- settings in flash
// Settings from a file or the flash, `len` bytes of them in s. An older firmware saved a shorter
// struct (new settings are added at the END): the new ones keep their defaults.
static bool take(const patch::Settings &s, size_t len) {
  if (len < offsetof(patch::Settings, play) || len > sizeof(s)) return false;
  const bool good = s.version == patch::Settings::VERSION;
  if (good) cfg = s;  // else: an old layout, keep defaults
  patch::upgrade(cfg);
  for (auto &d : cfg.trimDir)
    if (d != 1 && d != 2) d = 1;  // not set yet: Erica Synths VCO3, clockwise = wider
  // Before v3.22 the interval of a Transpose button was an unused 0: that was "Octave up"
  if (len <= offsetof(patch::Settings, seq2))
    for (auto &b : cfg.button) b.semis = 12;
  // Before v3.23 every button started as "Mute". Now the start is "Select its CV"
  if (len <= offsetof(patch::Settings, gateFn))
    for (auto &b : cfg.button)
      if (b.func == patch::BtnFunc::Mute) b.func = patch::BtnFunc::Select;
  return good;
}

// Room to read them into: too big for the stack since v3.44
static patch::Settings &scratch() {
  static patch::Settings &t = inPsram<patch::Settings>();
  t = patch::Settings();
  return t;
}

static void load() {
  Preferences p;
  if (p.begin("app", true)) {
    patch::Settings &s = scratch();  // starts with the defaults
    size_t len = p.getBytesLength("cfg");
    if (len <= sizeof(s) && p.getBytes("cfg", &s, len) == len) take(s, len);
    p.end();
  }
}

// v3.28: while drums play the settings can't go to the flash (writing it stops both cores for
// 30 ms: a loud crackle). They wait on the SD card instead, and move to the flash at the first
// silence. A power cut in between: recover() finds them there at the next boot.
static const char *WAITING = "/settings.bin";
static bool waiting = false;  // there is such a file

void recover() {
  patch::Settings &s = scratch();
  size_t len = storage::readBlob(WAITING, &s, sizeof(s));
  if (!len || !take(s, len)) return;
  wifiReq = (uint8_t)cfg.wifi;
  waiting = dirty = true;  // to the flash as soon as everything runs
  dirtyMs = millis();
}

// Is this a good moment to save a change that is `age` ms old? Not within 3 s (you may still be
// turning the knob), and v3.24: not while a sample sounds, as writing the flash interrupts it.
// v3.28: after an hour of non-stop sound it is saved anyway (it was 5 minutes: a crackle).
static bool flashOk(uint32_t age) { return age > (voct::flashQuiet() ? 3000u : 3600000u); }

static void save() {
  voct::Busy busy("save settings");
  Preferences p;
  if (p.begin("app", false)) {
    if (p.putBytes("cfg", &cfg, sizeof(cfg)) != sizeof(cfg)) Serial.println("settings: no room in the flash");
    p.end();
  }
  dirty = false;
  if (waiting) {  // the flash has the newest now
    waiting = false;
    storage::remove(WAITING);
  }
}

void setScreen(bool on);  // below; declared here because FirmwareHost uses it

// ---------------------------------------------------------------- the UiHost implementation
// The menu (ui.cpp) only knows this interface. Each function forwards to the right module.
class FirmwareHost : public UiHost {
 public:
  void settingsChanged(const patch::Settings &s) override {
    // cfg is the only Settings object, so s IS cfg: an envelope added here shows in the menu too.
    if (&s == &cfg) patch::autoSeqEnvelopes(cfg, prevVoct_), patchio::forgetUnused(cfg);
    prevVoct_[0] = s.voct[0];
    prevVoct_[1] = s.voct[1];
    modengine::apply(s);  // the engine picks it up at its next 1 ms tick
    tft.backlight(screenOn ? s.screen.brightness * 255 / 100 : 0);
    if (s.screen.flip != flip_) {
      flip_ = s.screen.flip;
      tft.setFlip(flip_);
    }
    wifiReq = (uint8_t)s.wifi;
    dirty = true;  // saved a few seconds after the last change, so turning a knob
    dirtyMs = millis();  // doesn't write the flash 20 times a second
  }
  void driftSetMode(int ch, int mode) override { tuner::tuners[ch].setMode((tuner::Mode)mode); }
  void driftSetQuant(int ch, float speed, float amount) override { tuner::tuners[ch].setQuant(speed, amount); }
  void driftLock(int ch) override { tuner::tuners[ch].lockNow(); }
  void driftSnap(int ch) override { tuner::tuners[ch].snapToNote(); }
  void driftSetGain(int ch, float g) override { tuner::tuners[ch].setGain(g); }
  void driftResetCorr(int ch) override { tuner::tuners[ch].resetCorrection(); }
  bool voctRecenter(int ch) override { return tuner::tuners[ch].recenter(freq::latestFast(ch)); }
  void voctResetOffset(int ch) override { tuner::tuners[ch].resetOffset(); }
  void setBipolar(bool bi) override { tuner::setBipolar(bi); }
  void setVoctSwap(bool s) override {
    voct::setSwapped(s);
    // A correction learned for one oscillator means nothing for the other one.
    tuner::tuners[0].resetCorrection();
    tuner::tuners[1].resetCorrection();
  }
  void tunerOpen(int input) override {
    vref::take(vref::CALIBRATION);
    tuner::tuners[input].pause();
  }
  void tunerClose(int input, float hz) override {
    tuner::tuners[input].resume(hz);
    vref::give(vref::CALIBRATION);
  }
  vref::State refState() override { return vref::state(); }
  std::string refSet(int mask, int volts) override { return vref::set(mask, volts, vref::Owner::Module); }
  void refLeave() override { vref::leave(vref::Owner::Module); }
  int refZero(int o) override { return tuner::tuners[o].zeroNote(); }
  voctcode::Code voctCode(int input, float v) override { return voct::codeFor(input, v); }
  void trimVolts(int input, float v) override { tuner::tuners[input].setOverride(v); }
  void monitorSet(int input, bool on, float limit) override { tuner::tuners[input].setMonitor(on, limit); }
  void monitorRestart(int input) override { tuner::tuners[input].restartMonitor(); }
  OscMon monitor(int input) override { return tuner::tuners[input].monitor(); }
  octdrift::Status octStatus() override { return octdrift::status(); }
  std::string octStart(const octdrift::Plan &c) override { return octdrift::start(c); }
  abtest::Live abLive() override { return octdrift::abLive(); }
  int thermalCalc() override {
    const auto s = thermalcal::settings();
    return s.turns ? 2 : s.opt.exact;
  }
  void setThermalCalc(int v) override {
    auto s = thermalcal::settings();
    s.turns = v == 2, s.opt.exact = v == 1;
    thermalcal::set(s);
  }
  bool thermalPlay() override { return thermalcal::settings().play; }
  void setThermalPlay(bool on) override {
    auto s = thermalcal::settings();
    s.play = on;
    thermalcal::set(s);
  }
  quickcal::Live quickLive() override { return octdrift::quickLive(); }
  std::string quickStart() override { return octdrift::quickStart(); }
  std::string quickApply() override { return octdrift::quickApply(); }
  thermal::Adjust thermalAdjust() override { return thermalcal::adjust(); }
  void setThermalAdjust(const thermal::Adjust &a, const char *why) override { thermalcal::setAdjust(a, why); }
  thermal::Slope thermalSlope(int o) override { return thermalcal::slope(o); }
  bool canUndoAdjust() override { return thermalcal::canUndo(); }
  void undoAdjust() override { thermalcal::undoAdjust(); }
  void voctSetOffset(int ch, float cents) override { tuner::tuners[ch].setOffset(cents); }
  warmup::Live warmLive() override { return octdrift::warmLive(); }
  std::string warmStart(const warmup::Config &c) override { return octdrift::warmStart(c); }
  std::string warmArm(bool on, const warmup::Config &c) override { return octdrift::warmArm(on, c); }
  adaptive::Live adaptLive() override { return octdrift::adaptLive(); }
  std::string adaptStart(const adaptive::Config &c) override { return octdrift::adaptStart(c); }
  std::string adaptArm(bool on, const adaptive::Config &c) override { return octdrift::adaptArm(on, c); }
  std::string octTune() override { return octdrift::tune(); }
  void octStop() override { octdrift::stop(); }
  void calMute(bool on) override { modengine::setCalMute(on); }
  void tunerLeds(int mask) override {
    if (mask == leds_) return;
    leds_ = mask;
    modengine::setLedOverride(mask);
  }
  // "/vco/osc1.csv" is always the newest; on the SD card every sweep is also kept under its date,
  // so you can see how an oscillator changes over the months.
  bool saveSweep(int input, const std::string &csv, bool check) override {
    const String base = "/vco/osc" + String(input + 1) + (check ? "_check" : "");
    String text = "# " + String(FW_VERSION) + " ";
    time_t now = time(nullptr);
    char day[24] = "";
    if (now > 1700000000) {
      struct tm tm;
      localtime_r(&now, &tm);
      strftime(day, sizeof(day), "_%Y%m%d-%H%M%S", &tm);
      text += String(day).substring(1);
    }
    text += "\n";
    text += csv.c_str();
    if (day[0] && storage::onSd()) storage::write(base + day + ".csv", text);
    return storage::write(base + ".csv", text);
  }
  void toggleMute(int out) override { modengine::toggleMute(out); }
  bool muted(int out) override { return modengine::live().mutes >> out & 1; }
  void drumRecord() override { modengine::drumRecord(); }
  void noteRecord(int q) override { modengine::noteRecord(q); }
  bool seqRunning() override { return modengine::live().clockRunning; }
  void seqRun(bool on) override { modengine::run(on); }
  void screenOff() override { setScreen(false); }

  // QR code with the encoder built into ESP-IDF (qrcodegen). It hands the result to a callback,
  // so the callback copies it into a static buffer.
  static std::vector<uint8_t> *qrOut;
  static int qrSize;
  static void qrCopy(esp_qrcode_handle_t q) {
    qrSize = esp_qrcode_get_size(q);
    qrOut->assign(qrSize * qrSize, 0);
    for (int y = 0; y < qrSize; y++)
      for (int x = 0; x < qrSize; x++) (*qrOut)[y * qrSize + x] = esp_qrcode_get_module(q, x, y) ? 1 : 0;
  }
  bool qr(const std::string &text, std::vector<uint8_t> &mods, int &size) override {
    esp_qrcode_config_t c = ESP_QRCODE_CONFIG_DEFAULT();
    c.display_func = qrCopy;
    c.max_qrcode_version = 6;  // up to 41 x 41 squares: plenty for a URL, still big on the screen
    c.qrcode_ecc_level = ESP_QRCODE_ECC_LOW;
    qrOut = &mods;
    qrSize = 0;
    bool ok = esp_qrcode_generate(&c, text.c_str()) == ESP_OK && qrSize > 0;
    size = qrSize;
    return ok;
  }
  std::vector<std::string> wifiSaved() override { return wifinet::saved(); }
  void wifiForget(const std::string &s) override { wifinet::forget(s); }
  void wifiAdd(const std::string &s, const std::string &p) override { wifinet::add(s, p); }
  void wifiScan() override { wifinet::scan(); }
  bool btWanted() override { return blelink::wanted(); }
  bool btEnabled() override { return blelink::enabled(); }
  void setBtWanted(bool on) override { blelink::setWanted(on); }
  std::string btCode() override { return blelink::code(); }
  std::string btState() override { return blelink::stateName(); }
  std::string prepareOff() override { return thermstate::prepare(); }
  int shutdownS() override { return thermstate::preparedS(); }
  void restartModule() override {
    datalog::flush();
    ESP.restart();
  }
  bool wifiScanResults(std::vector<std::pair<std::string, int>> &out) override { return wifinet::scanResults(out); }
  std::vector<PatchEntry> patchList() override {
    std::vector<PatchEntry> out;
    for (const auto &e : webpatch::entries()) out.push_back({e.name, e.cat, e.style, e.preset, e.index, e.slot});
    return out;
  }
  void patchToggleInList(const PatchEntry &e) override { webpatch::toggleInList(e.preset, e.name); }
  bool bipolar() override { return voct::bipolar(); }
  int voctOctave(int o) override { return tuner::tuners[o].octave(); }
  void setVoctOctave(int o, int oct) override { tuner::tuners[o].setOctave(oct); }
  int voctZeroNote(int o) override { return tuner::tuners[o].zeroNote(); }
  void setVoctZeroNote(int o, int note) override { tuner::tuners[o].setZeroNote(note); }
  int voctLinState(int o) override { return (int)tuner::tuners[o].linState(); }
  void setVoctLin(int o, bool on) override { tuner::tuners[o].setLin(on); }
  float voctLin(int o, float v) override { return tuner::tuners[o].linVolts(v, true); }
  bool saveVoctTable(int o, const VcoTable &t) override { return tuner::tuners[o].saveTable(t); }
  bool voctSwapped() override { return voct::swapped(); }
  float voctMargin() override { return voct::margin(); }
  void setVoctMargin(float v) override { voct::setMargin(v); }
  void patchLoad(const PatchEntry &e) override { webpatch::requestLoad(e.preset, e.index, e.name); }
  void patchSave(const std::string &name) override { webpatch::requestSave(name); }
  SaveState patchSaveState() override { return (SaveState)webpatch::saveState(); }  // the same four, same order
  std::string patchActive() override { return webpatch::activeName(); }

  uint8_t flip_ = 0;
  int leds_ = -1;
  patch::VoctFunc prevVoct_[2] = {patch::VoctFunc::Drift, patch::VoctFunc::Drift};
};
std::vector<uint8_t> *FirmwareHost::qrOut = nullptr;
int FirmwareHost::qrSize = 0;
static FirmwareHost host;

static volatile uint8_t toolWanted = 0;  // a Ui::Tool
void requestTool(int tool) { toolWanted = (uint8_t)tool; }

// v3.52: the tool that is open, for the phone app. The ui task writes the answer, a few times per second
// and only while somebody asks for it; the web task reads it. Both hold the WebLock.
static volatile uint32_t toolAskedMs = 0;  // 0 = never
static volatile bool toolClose = false;
static std::string toolText = "{\"tool\":0}", toolUse;
static int toolUseD = 0;
std::string toolJson() {
  toolAskedMs = millis() | 1;
  WebLock lk;
  return toolText;
}
void useTool(const std::string &label, int d) {
  WebLock lk;
  toolUse = label;
  toolUseD = d;
}
void closeTool() { toolClose = true; }

// ---------------------------------------------------------------- screen on / off
void setScreen(bool on) {
  if (on == screenOn) return;
  screenOn = on;
  if (on) {
    tft.sleep(false);
    tft.backlight(cfg.screen.brightness * 255 / 100);
  } else {
    tft.backlight(0);  // the backlight is most of the module's current
    tft.sleep(true);   // and the controller goes to sleep too
  }
  lastInputMs = millis();
}

// ---------------------------------------------------------------- live values for the pages
static UiLive collect() {
  UiLive l;
  modengine::Live m = modengine::live();
  for (int i = 0; i < patch::NUM_OUT; i++) l.cv[i] = m.cv[i];
  for (int i = 0; i < patch::NUM_MODULES; i++) {
    l.phase[i] = m.phase[i];
    l.stage[i] = m.stage[i];
    l.hz[i] = m.hz[i];
  }
  l.trig = m.trig;
  l.gates = m.gates;
  l.mutes = m.mutes;
  l.buttons = m.buttons;
  l.drumOut = m.drumOut;
  for (int v = 0; v < 2; v++) l.voctV[v] = m.voctV[v];
  for (int v = 0; v < 4; v++) {
    l.voiceGate[v] = m.voice[v].gate && v < m.voices;
    l.voiceNote[v] = m.voice[v].note;
    l.voiceVel[v] = m.voice[v].velocity;
  }
  l.voices = m.voices;
  l.modWheel = m.modWheel;
  l.bend = m.bend;
  l.midiMessages = m.midiMessages;
  l.midiBytes = m.midiBytes;
  l.midiAgeMs = m.midiAgeMs;
  l.midiLastCh = m.midiLastCh;
  l.tickUs = m.tickUs;
  {
    const rxhealth::Report h = freq::health();
    l.audioFps = (uint32_t)(h.takenFps + 0.5f), l.audioLost = h.lost + h.missed;
  }
  l.load = m.load;
  l.bpm = m.bpm;
  l.clockExt = m.clockExt;
  l.clockRunning = m.clockRunning;
  l.beat = m.beat;
  l.seqStep = m.seqStep;
  l.seqStep2 = m.seqStep2;
  l.drumStep = m.drumStep;
  l.drumPat = m.drumPat;
  l.seqBank[0] = m.seqBank[0];
  l.seqBank[1] = m.seqBank[1];
  l.rec = m.rec;
  l.recBeat = m.recBeat;
  l.noteRec = m.noteRec;
  l.noteBeat = m.noteBeat;
  l.noteBar = m.noteBar;
  l.noteBars = m.noteBars;
  l.noteSeq = m.noteSeq;
  l.noteTick = m.noteTick;
  l.seqNote = m.seqNote;
  l.seqGate = m.seqGate;

  for (int ch = 0; ch < 2; ch++) {
    tuner::State s = tuner::tuners[ch].state();
    UiLive::Drift &d = l.drift[ch];
    d.hold = s.mode == tuner::Mode::Hold;
    d.mode = (uint8_t)s.mode;
    d.qSpeed = s.qSpeed;
    d.qAmount = s.qAmount;
    d.signal = s.signal;
    d.external = s.external;
    d.paused = s.paused;
    d.noResponse = s.noResponse;
    d.settled = s.settled;
    const OscMon mon = tuner::tuners[ch].monitor();
    d.monNote = mon.note();
    d.monDev = mon.deviation();
    d.clamped = s.clamped;
    d.hz = s.lastHz;
    d.targetHz = s.targetHz;
    d.errCents = s.errCents;
    d.corrV = s.corrV;
    d.offsetV = s.offsetV;
    d.gain = s.gain;
    d.outV = s.outV;
    freq::Reading r = freq::latestFast(ch);
    l.in[ch].valid = r.valid;
    l.in[ch].hz = r.hz;
    l.in[ch].vpp = r.vpp;
    l.in[ch].seq = r.seq;
  }
  l.bipolar = voct::bipolar();
  l.voctSwap = voct::swapped();

  web::Env e = web::getEnv();
  l.shtOk = e.shtOk;
  l.tempC = e.tempC;
  l.rh = e.rh;

  if (WiFi.getMode() == WIFI_OFF) l.wifi = UiLive::Wifi::Off;
  else l.wifi = WiFi.isConnected() ? UiLive::Wifi::Connected : UiLive::Wifi::Connecting;
  l.wifiPowerSave = WiFi.getSleep();
  l.hotspot = wifinet::hotspot();
  l.ssid = wifinet::ssid();
  if (l.wifi == UiLive::Wifi::Connected) {
    l.ip = WiFi.localIP().toString().c_str();
    l.rssi = WiFi.RSSI();
    char b[64];
    const uint8_t *bs = WiFi.BSSID();
    snprintf(b, sizeof(b), "gw %s ch%d ..%02X%02X%s", WiFi.gatewayIP().toString().c_str(), (int)WiFi.channel(),
             bs ? bs[4] : 0, bs ? bs[5] : 0, WiFi.getSleep() ? " SLEEP" : "");
    l.netInfo = b;
    l.netDiag = wifinet::diag();
    modengine::Live ml = modengine::live();
    char d[64];
    uint32_t avg, tps, miss;
    modengine::engineStats(avg, tps, miss);
    snprintf(d, sizeof(d), "loop %u/s eng avg %u max %u us %u/s late %u", (unsigned)loopsPerSec, (unsigned)avg,
             (unsigned)ml.tickUs, (unsigned)tps, (unsigned)miss);
    l.netDiag2 = d;
    uint32_t sec[10];
    modengine::sectionUs(sec);  // which part of the engine tick is slow (us, slowest last second)
    char e[64];
    // parts: 0 panel, 1 MIDI, 2 clock+seq, 3 triggers, 4 cables, 5 modules, 6 jacks, 7 V/oct, 8 LEDs, 9 publish
    snprintf(e, sizeof(e), "%u %u %u %u %u %u %u %u %u %u", (unsigned)sec[0], (unsigned)sec[1], (unsigned)sec[2],
             (unsigned)sec[3], (unsigned)sec[4], (unsigned)sec[5], (unsigned)sec[6], (unsigned)sec[7], (unsigned)sec[8],
             (unsigned)sec[9]);
    l.netDiag3 = e;
    l.netDiag4 = web::handlerInfo();
  }
  time_t now = time(nullptr);
  if (now > 1700000000) {
    struct tm tm;
    localtime_r(&now, &tm);  // local time (TZ is set in main.cpp), the log itself stays UTC
    char b[8];
    strftime(b, sizeof(b), "%H:%M", &tm);
    l.clock = b;
  }
  l.logRecords = datalog::recordCount();
  l.flashUsedKB = datalog::fsUsed() / 1024;
  l.flashTotalKB = datalog::fsTotal() / 1024;
  l.sd = datalog::sdPresent();
  l.uptimeS = millis() / 1000;
  l.fw = FW_VERSION;
  return l;
}

// ---------------------------------------------------------------- the task
static std::atomic<float> bootPart{0};
static std::atomic<const char *> bootBusy{"Starting"};
void booting(float part, const char *busy) { bootBusy = busy, bootPart = part; }

static void task(void *) {
  static Canvas canvas;  // 150 KB, in PSRAM if there is any
  // The menu is built from thousands of small objects (every list item keeps its own
  // copy of its names, plus a std::function per setting): about 100 KB in all. Normally
  // only blocks of 4 KB or more go to PSRAM, so all of this landed in the internal RAM
  // that WiFi needs, and WiFi starved (3.10..3.15). While the menu is built, send
  // everything to PSRAM, then switch back to the normal 4 KB limit. (Until v3.28 pieces under 32
  // bytes stayed behind. Every new menu page added some, and in v3.28 that filled the RAM again.)
  heap_caps_malloc_extmem_enable(0);
  static Ui ui(host, cfg);
  heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL);
  taskStarted = true;
  canvasGood = canvas.ok();
  Serial.printf("ui: PSRAM %u KB, screen picture %s\n", (unsigned)(ESP.getPsramSize() / 1024),
                canvas.ok() ? "ok" : "NO MEMORY (screen stays dark)");
  int32_t lastDet = panel::encoderDetents();
  bool prevEnc = false, prevBack = false, prevHome = false;
  uint32_t homeDownMs = 0;
  bool homeHeldDone = false;
  uint32_t encDownMs = 0;
  bool encLong = false, encLongUsed = false, encIgnore = false;
  bool firstFrame = true;

  // v3.53: the loading screen. Until the module has started, but never longer than 8 seconds: without its
  // WiFi network the start takes longer, and you may want to use the module. Any button ends it too.
  if (canvas.ok()) {
    const uint32_t t0 = millis();
    uint32_t readyMs = 0;
    for (;;) {
      const uint32_t t = millis() - t0;
      const float part = bootPart.load();
      splash::draw(canvas, t / 1000.0f, part, bootBusy.load());
      tft.push(canvas, firstFrame);
      if (firstFrame) tft.backlight(cfg.screen.brightness * 255 / 100);
      firstFrame = false;
      if (part >= 1 && !readyMs) readyMs = t;
      if ((readyMs && t > splash::OPEN_S * 1000 + 300 && t > readyMs + 300) || t > 8000) break;
      const panel::State p = modengine::live().panel;
      if (t > 500 && (p.encButton || p.menu1 || p.menu2)) break;
      vTaskDelay(pdMS_TO_TICKS(40));
    }
    lastDet = panel::encoderDetents();
  }

  stall::Heart heart("screen", 500);
  for (;;) {
    heart.beat();
    vTaskDelay(pdMS_TO_TICKS(40));  // ~25 frames per second
    uint32_t now = millis();
    if (testReq) {  // wiring test: bypasses the menu and the canvas completely
      testReq = false;
      setScreen(true);
      tft.begin(cfg.screen.flip);  // reset + start-up sequence again first
      tft.backlight(255);
      for (uint16_t c : {rgb(255, 0, 0), rgb(0, 255, 0), rgb(0, 0, 255), rgb(255, 255, 255), (uint16_t)0}) {
        tft.fill(c);
        vTaskDelay(pdMS_TO_TICKS(600));
      }
      tft.backlight(cfg.screen.brightness * 255 / 100);
    }
    if (webPatchReady) {  // a patch from the web page: copy only the "sound" parts
      {
        WebLock lk;
        patch::copyPatchPart(cfg, webPatchRef(), true);
        webPatchReady = false;
      }
      host.settingsChanged(cfg);  // engine + saved to flash a few seconds later
    }
    {  // v3.25: a drum recording just ended: it becomes part of the patch
      patch::DrumSeqCfg d;
      int p = 0;
      if (modengine::takeDrums(d, p)) {  // only the pattern: the other settings may have changed meanwhile
        auto &h = patch::patHits(cfg, p);
        for (int l = 0; l < patch::NUM_PADS; l++)
          for (int b = 0; b < patch::DRUM_STEPS / 8; b++) h[l][b] = d.hit[l][b];
        patch::patSteps(cfg, p) = d.steps;
        cfg.drum.on = d.on;
        webpatch::markModified();
        host.settingsChanged(cfg);
      }
    }
    {  // v3.44: a note recording just ended: it goes into its bank
      static patch::SeqTake t;
      int q = 0, bank = 0;
      if (modengine::takeNotes(t, q, bank)) {
        patch::putTake(cfg, q, bank, t);
        webpatch::markModified();
        host.settingsChanged(cfg);
      }
    }
    panel::State ps = modengine::live().panel;

    // --- collect input events (edges)
    int32_t det = panel::encoderDetents();
    int turn = det - lastDet;
    lastDet = det;
    bool encPress = ps.encButton && !prevEnc;   // pushed down just now
    bool encUp = !ps.encButton && prevEnc;      // let go just now
    // Encoder push = "select" on release; held 0.6 s = long press (recenter on a V/oct page).
    // So a short push still opens things, and a long one never does both.
    if (encPress) {
      encDownMs = now;
      encLong = false;
    }
    // Top button = SW12 (menu1), bottom button = SW13 (menu2), checked on the V2 panel.
    bool backPress = ps.menu2 && !prevBack;
    bool homeDown = ps.menu1 && !prevHome, homeUp = !ps.menu1 && prevHome;
    prevEnc = ps.encButton;
    prevBack = ps.menu2;
    prevHome = ps.menu1;
    bool anything = turn || encPress || backPress || homeDown;

    // SW12 (top button): short press = menu (again = close it), hold 1 s = screen off (or on).
    // SW13 (bottom button) = back. Encoder push = select.
    // v3.23: a "Select its CV" button (or gate) was pressed. A button also wakes the screen; a
    // gate does not, or a running sequence would keep it on all night.
    bool selByButton;
    int selCv = modengine::takeSelect(selByButton);
    if (selCv >= 0 && (selByButton || screenOn)) {
      if (selByButton) {
        setScreen(true);
        lastInputMs = now;
      }
      ui.showOutput(selCv);
    }
    if (const uint8_t tool = toolWanted) {  // "Open on the module" on the web page
      toolWanted = 0;
      setScreen(true);
      lastInputMs = now;
      ui.openTool((Ui::Tool)tool);
    }
    // v3.52 the phone app looks at a tool: then the screen stays on, because the measuring is done by the page
    const bool appLooks = toolAskedMs && now - toolAskedMs < 5000;
    {
      if (toolClose && ui.tool() != Ui::Tool::None) ui.home();
      toolClose = false;
      std::string label;
      int d;
      {
        WebLock lk;
        label.swap(toolUse);
        d = toolUseD;
      }
      if (!label.empty()) ui.useTool(label, d);
      if (appLooks && screenOn && ui.tool() != Ui::Tool::None) lastInputMs = now;
    }
    {  // v3.41: the oscillator monitor. A new warning wakes the screen, once; it goes away by itself in tune
      static int warned = 0;
      static uint32_t lookMs = 0;
      if (now - lookMs > 500) {
        lookMs = now;
        int warn = 0;
        for (int i = 0; i < tuner::CHANNELS; i++) warn |= tuner::tuners[i].monitor().warning() << i;
        if (warn & ~warned) {
          if (!octdrift::longTest()) setScreen(true), lastInputMs = now;  // (v3.72 a test needs the dark, see below)
          ui.warn(warn);
        } else if (warn != warned && !warn) {
          ui.warn(0);
        }
        warned = warn;
      }
    }
    if (homeDown) {
      homeDownMs = now;
      homeHeldDone = false;
    }
    if (ps.menu1 && !homeHeldDone && now - homeDownMs > 1000) {
      homeHeldDone = true;
      setScreen(!screenOn);
      continue;
    }

    static bool touched = false;  // since power on
    touched |= anything;
    if (!screenOn) {
      // Don't leave the tuner open in the dark: it pauses a drift loop.
      if (ui.current()->holdsJack()) ui.home();
      // Any touch wakes the screen. That touch is used up, so you never change a value blind.
      if (anything && !homeDown) setScreen(true);
      if (encPress) encIgnore = true;  // this push only woke the screen
      if (homeUp && !homeHeldDone) setScreen(true);
      continue;
    }

    if (anything) lastInputMs = now;
    if (turn) ui.turn(turn);
    if (ps.encButton && !encLong && !encIgnore && now - encDownMs > 600) {
      encLong = true;
      encLongUsed = ui.longPress();  // false = this page has no long press: select on release
    }
    if (encUp) {
      if (!encIgnore && !(encLong && encLongUsed)) ui.press();
      encIgnore = encLong = encLongUsed = false;
    }
    if (backPress) ui.back();
    if (homeUp && !homeHeldDone) ui.menu();
    if (!screenOn) continue;  // "Turn screen off now" was just pressed

    // --- auto off
    uint16_t offMin = patch::AUTO_OFF_MIN[cfg.screen.autoOff];
    uint32_t offMs = offMin * 60000UL;
    // v3.72: when this screen goes off, both oscillators jump about 4 ct (seen in six recordings). In the middle of a test that
    // measures tenths of a ct that is the largest error there is. So a long test has the screen off from its beginning, and
    // when you look at it only for half a minute. A test that began by itself at power on does not wait for that
    if (octdrift::longTest()) offMs = touched ? 30000 : 2000;
    if (offMs && now - lastInputMs > offMs && ui.current() != ui.tunerPage() &&
        !ui.current()->keepAwake()) {
      setScreen(false);
      continue;
    }

    // --- draw
    if (canvas.ok()) {
      static uint32_t toolMs = 0;
      if (appLooks && now - toolMs > 250) {
        toolMs = now;
        ToolView v;
        ui.drawTool(canvas, collect(), v);
        std::string j = ui.tool() == Ui::Tool::None ? "{\"tool\":0}" : v.json((int)ui.tool());
        WebLock lk;
        toolText.swap(j);
      } else {
        ui.draw(canvas, collect());
      }
      tft.push(canvas, firstFrame);
      frames++;
      if (firstFrame) {
        tft.backlight(cfg.screen.brightness * 255 / 100);  // light up once there's a picture
        firstFrame = false;
      }
    }

    // --- save settings 3 s after the last change
    if (dirty) {
      static uint32_t onCard = 0;  // the change that is on the SD card already
      if (flashOk(now - dirtyMs)) save();
      else if (now - dirtyMs > 3000 && onCard != dirtyMs) {
        onCard = dirtyMs;
        if (storage::writeBlob(WAITING, &cfg, sizeof(cfg))) waiting = true;
      }
    }

    // --- the mute buttons are remembered too (an LFO you muted stays muted after a
    //     power cycle or a firmware update), also saved 3 s after the last press
    {
      static uint8_t savedMutes = 0xFF;
      static uint32_t mutesChangedMs = 0;
      static bool mutesInit = false;
      uint8_t m = modengine::live().savedMutes;
      if (!mutesInit) {
        savedMutes = m;
        mutesInit = true;
      } else if (m != savedMutes) {
        if (!mutesChangedMs) mutesChangedMs = now;
        if (flashOk(now - mutesChangedMs)) {
          Preferences p;
          if (p.begin("app", false)) {
            p.putUChar("mutes", m);
            p.end();
          }
          savedMutes = m;
          mutesChangedMs = 0;
        }
      }
    }
  }
}

const patch::Settings &begin() {
  load();
  wifiReq = (uint8_t)cfg.wifi;
  host.flip_ = cfg.screen.flip;
  host.prevVoct_[0] = cfg.voct[0];  // only a CHANGE to Sequencer adds the envelopes
  host.prevVoct_[1] = cfg.voct[1];
  tft.begin(cfg.screen.flip);
  return cfg;
}

void start() {
  host.prevVoct_[0] = cfg.voct[0];  // (again: recover() may have changed them)
  host.prevVoct_[1] = cfg.voct[1];
  lastInputMs = millis();
  {
    Preferences p;  // the mutes from before the reboot
    if (p.begin("app", true)) {
      modengine::setMutes(p.getUChar("mutes", 0));
      p.end();
    }
  }
  // Core 0 (next to WiFi), low priority: drawing may take its time, the 1 kHz engine on core 1
  // never waits for it.
  xTaskCreatePinnedToCore(task, "ui", 8192, nullptr, 2, nullptr, 0);
  // v3.28.2: wait until the menu is built. Meanwhile ALL memory requests go to the PSRAM, also those
  // of the WiFi driver, which starts after this and needs some of its memory in the internal RAM.
  for (int i = 0; i < 300 && !taskStarted; i++) delay(10);
}

patch::Settings settings() { return cfg; }

void settingsForEdit(patch::Settings &out) {
  WebLock lk;
  out = webPatchReady ? webPatchRef() : cfg;
}

void requestPatch(const patch::Settings &s) {
  WebLock lk;
  webPatchRef() = s;
  webPatchReady = true;
}

Info info() {
  // getPsramSize() walks through every block of the PSRAM heap while the interrupts are blocked. So: once
  static const uint32_t psramKB = ESP.getPsramSize() / 1024;
  return Info{taskStarted, canvasGood, screenOn, frames, tft.strips(), psramKB};
}
bool isOn() { return screenOn; }
void testPattern() { testReq = true; }
patch::WifiMode wifiRequest() { return (patch::WifiMode)wifiReq.load(); }

}  // namespace ui_task
