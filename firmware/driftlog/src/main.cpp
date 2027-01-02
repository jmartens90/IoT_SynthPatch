// IoT_SYNTHPATCH driftlog 3: two-week oscillator stability test, now with the full front panel:
// TFT menu, LFOs / envelopes / MIDI on the CV outputs, a tuner, screen and WiFi sleep.
// The drift log keeps running underneath all of it (also with the screen or WiFi off).
//
//   oscillator 1 out -> J26 (audio in L)    J22 -> oscillator 1 V/oct in
//   oscillator 2 out -> J28 (audio in R)    J23 -> oscillator 2 V/oct in
//   (default pairing since v3.1; Drift hold -> Pairing switches back to L>J23 R>J22)
//   SHT45 on J21                             temperature + humidity
//
// Every second the frequency counter gives a reading per input and each tuner nudges its
// V/oct output so its oscillator stays on target (Hold mode). Every 15 s one record goes
// into the log: per oscillator mean frequency, remaining error, jitter, correction, plus
// temperature and humidity.
// Browse to http://synthpatch.local/ (or the IP) for live values, graphs and CSV download.
//
// FreeRTOS tasks share the work:
//   mod task     (core 1, priority 4, 1 kHz): gates, buttons, MIDI, LFOs/envelopes -> CV DACs  (modengine.cpp)
//   control task (core 1, priority 3): readings -> tuner -> log, SHT45   (never waits on WiFi)
//   freq task    (core 0, priority 5): I2S samples -> frequency counter  (freq.cpp)
//   ui task      (core 0, priority 2, 25 Hz): encoder/buttons -> menu -> screen   (ui_task.cpp)
//   Arduino loop (core 1, priority 1): web server, OTA, serial commands, WiFi mode  (may block on a download)

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <time.h>

#include "blelink.h"
#include "caplog.h"
#include "datalog.h"
#include "storage.h"
#include "freq.h"
#include "modengine.h"
#include "models.h"
#include "octdrift_task.h"
#include "pins.h"
#include "webupdate.h"
#include "secrets.h"
#include "sht45.h"
#include "thermalcal.h"
#include "thermstate.h"
#include "tuner.h"
#include "vref_jacks.h"
#include "noiseout.h"
#include "ui_task.h"
#include "voct.h"
#include "web.h"
#include "wifinet.h"

// Not `static`: ui_task.cpp shows it on the Info page (it declares it with `extern`).
const char *FW_VERSION = "driftlog-3.72.4";
static constexpr uint32_t LOG_INTERVAL_S = 15;

static bool timeValid() { return time(nullptr) > 1700000000; }

// ---------------------------------------------------------------- interval statistics
// Collects the 1 s readings of one oscillator between two log records.
struct ChannelStats {
  uint32_t nValid = 0;
  double refHz = 0;  // first valid reading, cents are taken relative to it
  double sumHz = 0, sumErr = 0, sumC = 0, sumC2 = 0;
  float maxVpp = 0;
  bool outOfRange = false, clamped = false, moving = false;

  void add(const freq::Reading &r, const tuner::State &s) {
    if (r.valid) {
      nValid++;
      if (refHz == 0) refHz = r.hz;
      double c = 1200.0 * log2(r.hz / refHz);
      sumHz += r.hz;
      sumC += c;
      sumC2 += c * c;
      sumErr += s.errCents;
      if (r.vpp > maxVpp) maxVpp = r.vpp;
    }
    outOfRange |= s.outOfRange;
    moving |= !s.settled;
    clamped |= s.clamped;
  }

  datalog::Channel result(const tuner::State &s) const {
    datalog::Channel c{};
    c.hz = nValid ? sumHz / nValid : 0;
    c.errC100 = nValid ? constrain(lround(sumErr / nValid * 100), -32767L, 32767L) : 0;
    double var = nValid > 1 ? (sumC2 - sumC * sumC / nValid) / (nValid - 1) : 0;
    c.jitC100 = constrain(lround(sqrt(var > 0 ? var : 0) * 100), 0L, 65535L);
    c.corr10k = constrain(lroundf((s.outV - s.baseV) * 10000), -32767L, 32767L);  // applied correction
    c.vpp20 = constrain(lroundf(maxVpp * 20), 0L, 255L);
    // HOLD only if the loop really corrected (not while MIDI plays the output or the tuner is open)
    if (s.mode == tuner::Mode::Hold && !s.external && !s.paused) c.flags |= datalog::flag::HOLD;
    if (nValid) c.flags |= datalog::flag::SIGNAL;
    if (clamped) c.flags |= datalog::flag::CLAMPED;
    if (outOfRange) c.flags |= datalog::flag::OUTRANGE;
    if (moving) c.flags |= datalog::flag::MOVING;
    return c;
  }
};

struct Interval {
  ChannelStats ch[2];
  uint32_t nT = 0;
  double sumT = 0, sumRh = 0;
  bool sweep = false;  // the multi-octave test played other notes
  void addSht(float t, float rh) {
    nT++;
    sumT += t;
    sumRh += rh;
  }
};

// ---------------------------------------------------------------- control task
static TaskHandle_t controlHandle = nullptr;

static void controlTask(void *) {
  uint32_t lastSeq[2] = {0, 0}, lastQuickSeq[2] = {0, 0}, lastShtMs = 0, lastSlot = 0;
  bool firstRecord = true;
  Interval iv;
  web::Env env{};
  stall::Heart heart("control", 1000);
  for (;;) {
    heart.beat();
    vTaskDelay(pdMS_TO_TICKS(5));  // 5 ms: the quantizer reacts soon after each 50 ms reading

    // Quantizer: every new 50 ms reading (does nothing unless that loop is in Quantize mode)
    for (int ch = 0; ch < 2; ch++) {
      freq::Reading q = freq::latestQuick(ch);
      if (q.seq == lastQuickSeq[ch]) continue;
      lastQuickSeq[ch] = q.seq;
      tuner::tuners[ch].quickUpdate(q);
    }

    datalog::poll();

    for (int ch = 0; ch < 2; ch++) {
      freq::Reading r = freq::latest(ch);
      if (r.seq == lastSeq[ch]) continue;  // no new 1 s reading yet
      lastSeq[ch] = r.seq;
      tuner::Tuner &t = tuner::tuners[ch];
      t.update(r);
      tuner::State s = t.state();
      iv.ch[ch].add(r, s);
      uint32_t now = timeValid() ? (uint32_t)time(nullptr) : millis() / 1000;
      web::pushLive(ch, now, r.valid ? r.hz : 0, s.errCents, s.outV - s.baseV);
      env.vpp[ch] = r.vpp;
      web::setEnv(env);
      if (ch == 0) digitalWrite(PIN_STATUS_LED, !digitalRead(PIN_STATUS_LED));  // 0.5 Hz blink = alive
    }

    thermalcal::poll();
    {
      const float c = thermalcal::climate(NAN).filteredC, eff[2] = {c, c};
      thermstate::poll(eff);
    }
    if (octdrift::poll(env.shtOk, env.tempC, env.rh)) iv.sweep = true;
    caplog::poll();
    vref::poll();
    if (vref::state().mask) iv.sweep = true;  // another note on purpose: not drift

    if (millis() - lastShtMs >= 1000 || !lastShtMs) {  // (v3.62: every second, and at once after the start)
      // Exactly one per second: the temperature log counts on it. After something slow it starts counting again
      lastShtMs = lastShtMs && millis() - lastShtMs < 1500 ? lastShtMs + 1000 : millis();
      auto t = sht45::read();
      thermstate::add(t.ok, t.tempC, t.rh);
      env.shtOk = t.ok;
      thermalcal::addTemp(t.ok, t.tempC);
      if (t.ok) {
        env.tempC = t.tempC;
        env.rh = t.rh;
        iv.addSht(t.tempC, t.rh);
      }
      web::setEnv(env);
    }

    // One record per slot of the wall clock (no records until NTP gave us the time).
    if (!timeValid()) continue;
    uint32_t slot = (uint32_t)time(nullptr) / LOG_INTERVAL_S;
    if (lastSlot == 0) {  // first valid time: start a clean interval
      lastSlot = slot;
      iv = Interval();
      continue;
    }
    if (slot != lastSlot) {
      lastSlot = slot;
      datalog::Record rec{};
      rec.t = slot * LOG_INTERVAL_S;
      rec.tempC100 = iv.nT ? constrain(lround(iv.sumT / iv.nT * 100), -32767L, 32767L) : INT16_MIN;
      rec.rhC100 = iv.nT ? constrain(lround(iv.sumRh / iv.nT * 100), 0L, 65534L) : 0xFFFF;
      for (int ch = 0; ch < 2; ch++) {
        rec.ch[ch] = iv.ch[ch].result(tuner::tuners[ch].state());
        if (tuner::tuners[ch].consumeChanged()) rec.ch[ch].flags |= datalog::flag::CHANGED;
        if (iv.sweep) rec.ch[ch].flags |= datalog::flag::SWEEP;
        if (firstRecord) rec.ch[ch].flags |= datalog::flag::BOOT;
      }
      firstRecord = false;
      datalog::add(rec);
      iv = Interval();
    }
  }
}

// ---------------------------------------------------------------- serial commands
static void printStatus() {
  Serial.printf("%s  SW3 %s\n", FW_VERSION, voct::bipolar() ? "-5..+5" : "0..10");
  for (int ch = 0; ch < 2; ch++) {
    auto s = tuner::tuners[ch].state();
    auto r = freq::latest(ch);
    Serial.printf(" [%d] %s -> %s  %s %s\n", ch, ch ? "J28" : "J26", voct::jack(ch),
                  s.mode == tuner::Mode::Hold ? "HOLD" : s.mode == tuner::Mode::Quantize ? "QUANT" : "FREE", r.valid ? "" : "(no signal)");
    Serial.printf("     freq %.4f Hz  target %.4f Hz  error %+.2f ct  Vpp %.2f\n", s.lastHz, s.targetHz,
                  s.errCents, r.vpp);
    Serial.printf("     out %.4f V = base %.4f + corr %+.5f V (%+.1f ct)%s  gain %.2f\n", s.outV, s.baseV, s.corrV,
                  s.corrV * 1200, s.clamped ? " CLAMPED" : "", s.gain);
  }
  Serial.printf("  log: %u records since boot, flash %u/%u KB, SD %s, time %s\n", datalog::recordCount(),
                (unsigned)(datalog::fsUsed() / 1024), (unsigned)(datalog::fsTotal() / 1024),
                datalog::sdPresent() ? "yes" : "no", timeValid() ? "ok" : "not set (NTP)");
  Serial.printf("  WiFi %s  http://%s/\n", WiFi.isConnected() ? "ok" : "down", WiFi.localIP().toString().c_str());
}

// "<cmd> <ch> [value]", e.g. "lock 0", "target 1 440", "hold 1". Global: status, bipolar, ...
static void command(String line) {
  line.trim();
  char cmd[16] = "";
  int ch = -1;
  float arg = NAN;
  sscanf(line.c_str(), "%15s %d %f", cmd, &ch, &arg);
  String c = cmd;
  if (c == "s" || c == "status") return printStatus();
  if (c == "bipolar" && ch >= 0) return tuner::setBipolar(ch != 0);
  if (c == "fegain") return freq::setFrontEndGain(line.substring(7).toFloat());
  if (c == "flush") return datalog::flush();
  if (c == "tft") {
    auto si = ui_task::info();
    Serial.printf("screen: task %d, picture %d, on %d, frames %u, strips %u, PSRAM %u KB -> test pattern\n",
                  si.started, si.canvasOk, si.on, si.frames, si.strips, si.psramKB);
    return ui_task::testPattern();
  }
  if (c == "days")
    return datalog::listDays([](uint32_t d, size_t b) { Serial.printf("  %u  %u bytes\n", d, (unsigned)b); });
  if (c == "reboot") {
    datalog::flush();
    ESP.restart();
  }
  if (ch == 0 || ch == 1) {
    tuner::Tuner &t = tuner::tuners[ch];
    bool v = isfinite(arg);
    if (c == "hold") return t.setMode(tuner::Mode::Hold);
    if (c == "free") return t.setMode(tuner::Mode::Free);
    if (c == "quant") return t.setMode(tuner::Mode::Quantize);
    if (c == "lock") return (void)Serial.println(t.lockNow() ? "locked" : "no signal");
    if (c == "resetcorr") return t.resetCorrection();
    if (c == "target" && v) return t.setTarget(arg);
    if (c == "base" && v) return t.setBase(arg);
    if (c == "gain" && v) return t.setGain(arg);
    if (c == "maxcorr" && v) return t.setMaxCorr(arg);
  }
  Serial.println("per oscillator (ch 0 = J26->J23, 1 = J28->J22):\n"
                 "  hold <ch>, free <ch>, quant <ch>, lock <ch>, resetcorr <ch>, target <ch> <Hz>, base <ch> <V>,\n"
                 "  gain <ch> <0..1>, maxcorr <ch> <V>\n"
                 "global: status, bipolar 0|1 (SW3), fegain <1|0.27>, flush, days, tft, reboot");
}

// ---------------------------------------------------------------- setup / loop
static bool otaRestart = false;

// v3.17.5: a firmware update gets the whole module to itself. The noise, the engine (CV
// outs, sequencer), the screen, the frequency counter and the drift loop all stop; the jacks keep
// their last voltage. The module restarts after the update, and also when it fails.
void freezeForUpdate() {
  datalog::flush();  // nothing in RAM gets lost
  voct::audioHalt();
  if (controlHandle) vTaskSuspend(controlHandle);
  for (const char *name : {"mod", "ui", "freq"}) {
    TaskHandle_t t = xTaskGetHandle(name);
    if (t) vTaskSuspend(t);
  }
}

// ---------------------------------------------------------------- rescue mode (v3.15.4)
// A way to flash that can't be broken by the rest of the firmware: hold the ENCODER pushed
// while powering on (until the status LED blinks fast). Then the module does nothing but:
//   - open its own hotspot SynthPatch-Setup (password synthpatch), address 192.168.4.1
//   - also try the saved home network the plain 3.9 way
//   - wait for an OTA upload (on both addresses)
// No screen, no CV, no web page: very little code that can go wrong.
// Flash from a PC on the hotspot with:  ... -e ota -t upload --upload-port 192.168.4.1
//
// v3.35.1: the upload script asks for it over WiFi too (POST /api/rescue, tools/rescue_flash.py), so
// the encoder is only needed when the normal firmware doesn't answer. This word is in RTC memory:
// it survives a restart, but not a power cut. Asked that way, the module goes back to normal by
// itself when no upload came within 3 minutes.
RTC_NOINIT_ATTR static uint32_t rescueWord;
static constexpr uint32_t RESCUE_WORD = 0x5E5C0E01;

void restartToRescue() {
  datalog::flush();  // nothing in RAM gets lost
  rescueWord = RESCUE_WORD;
  ESP.restart();
}

static void rescueMode(bool asked) {
  Serial.println("RESCUE MODE: hotspot SynthPatch-Setup, OTA on 192.168.4.1");
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("SynthPatch-Setup", "synthpatch");
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  ArduinoOTA.setHostname("synthpatch");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.begin();
  static WebServer rescueWeb(80);  // only the firmware upload page: http://192.168.4.1/update
  webupdate::addRoutes(rescueWeb);
  rescueWeb.on("/api/rescue", [] { rescueWeb.send(200, "text/plain", "rescue"); });
  rescueWeb.onNotFound([] { rescueWeb.sendHeader("Location", "/update"); rescueWeb.send(302, "text/plain", ""); });
  rescueWeb.begin();
  for (;;) {
    ArduinoOTA.handle();
    rescueWeb.handleClient();
    if (asked && millis() > 180000) ESP.restart();  // nobody came (an upload that runs blocks this loop)
    digitalWrite(PIN_STATUS_LED, (millis() / 100) & 1);  // fast blink = rescue mode
    delay(5);
  }
}

// Free internal RAM (KB) after each start-up step, so we can see which step uses it.
// Shown in /api/status as "boot_heap".
std::string bootHeap;
static void heapMark(const char *what) {
  char b[24];
  snprintf(b, sizeof(b), "%s %u ", what, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  bootHeap += b;
}

static void startControl() {
  if (!controlHandle) xTaskCreatePinnedToCore(controlTask, "control", 8192, nullptr, 3, &controlHandle, 1);
}

void setup() {
  thermstate::early();
  pinMode(PIN_STATUS_LED, OUTPUT);
  Serial.begin(115200);
  delay(300);
  Serial.printf("\n%s\n", FW_VERSION);

  // Encoder held at power-on (pin low for 0.3 s) -> rescue mode, nothing else starts
  pinMode(PIN_ENC_SW, INPUT_PULLUP);
  bool held = true;
  for (int i = 0; i < 30 && held; i++) {
    held = digitalRead(PIN_ENC_SW) == LOW;
    delay(10);
  }
  const bool asked = rescueWord == RESCUE_WORD;
  rescueWord = 0;  // only once: the next start is a normal one
  if (held || asked) rescueMode(asked && !held);

  heapMark("start");
  voct::begin();  // DACs to a known state first (CV outs 0 V)
  sht45::begin();
  // Screen before the SD card (they share a bus): the display starts on a clean bus, like in maintest.
  const patch::Settings &cfg = ui_task::begin();
  heapMark("ui");
  datalog::begin();
  heapMark("log");
  storage::begin();  // patches + songs: SD card if there is one
  ui_task::recover();
  heapMark("storage");
  tuner::begin();
  vref::begin();  // before the test: that one can take the jacks at once
  thermalcal::begin();  // before the test: that one uses the table
  thermstate::begin();
  models::begin();
  octdrift::begin();  // goes on with a test that was running
  caplog::begin();
  if (!freq::begin()) Serial.println("I2S start failed");
  heapMark("freq");

  // Front panel: settings from flash (loaded above) -> engine (CV outs, MIDI) -> screen task
  noiseout::begin();
  modengine::begin(cfg);
  heapMark("engine");
  ui_task::start();
  delay(300);  // let the screen task allocate its buffers
  heapMark("screen");

  // v3.62: an armed warm-up test doesn't wait for the WiFi, because the first minute is the interesting one
  if (octdrift::warmLive().running || octdrift::adaptLive().running) startControl();

  ui_task::booting(0.4f, "Looking for the WiFi");
  // WiFi: the strongest saved network in range, else the setup hotspot (wifinet.h)
  wifinet::begin();
  heapMark("wifi");
  Serial.printf("WiFi %s, IP %s\n", WiFi.isConnected() ? "ok" : "no known network (hotspot SynthPatch-Setup)",
                WiFi.localIP().toString().c_str());

  // The clock counts UTC (the log uses UTC); TZ = Belgian time, only for the clock on the screen.
  // NTP re-syncs every hour while WiFi is on. With WiFi off the ESP keeps counting on its
  // crystal (a second or two per day off).
  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.google.com");

  ArduinoOTA.setHostname("synthpatch");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([] {
    freezeForUpdate();
    Serial.println("OTA start");
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("OTA error %u\n", e);
    delay(200);
    ESP.restart();  // everything was stopped for the update: start fresh
  });
  ArduinoOTA.begin();

  heapMark("ota");
  ui_task::booting(0.8f, "Web page");
  web::begin();
  heapMark("web");
  blelink::begin();  // the phone app, when switched on
  heapMark("ble");
  startControl();
  delay(200);
  heapMark("control");
  ui_task::booting(1, "Ready");
  printStatus();
  Serial.println("type help for commands");
}

// ---------------------------------------------------------------- WiFi mode from the menu
// On: normal. Power save: the radio sleeps between beacons (less current, slower replies, OTA
// may stall). Off: radio off, nothing reachable, logging carries on. At boot WiFi always comes
// up first so NTP can set the clock (without a clock nothing gets logged), then goes off.
static void wifiManage() {
  static patch::WifiMode applied = patch::WifiMode::On;  // what setup() did
  patch::WifiMode want = ui_task::wifiRequest();
  if (want == applied) return;
  if (want == patch::WifiMode::Off) {
    if (!timeValid() && millis() < 120000) return;  // wait for NTP (max 2 min after boot)
    Serial.println("WiFi off (logging continues)");
    ArduinoOTA.end();
    wifinet::radioOff();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  } else {
    if (applied == patch::WifiMode::Off) {
      Serial.println("WiFi on");
      wifinet::radioOn();
      otaRestart = true;  // ArduinoOTA + mDNS again once connected
    }
    WiFi.setSleep(want == patch::WifiMode::PowerSave || blelink::enabled());
  }
  applied = want;
}

// How many times loop() ran in the last second (v3.15.5 diagnostics, shown on Menu > System > WiFi).
// Normally thousands: when it drops to a few, something keeps the web server / OTA from running.
volatile uint32_t loopsPerSec = 0;

void loop() {
  static stall::Heart heart("web", 1000);
  heart.beat();
  {
    static uint32_t n = 0, t = 0;
    n++;
    if (millis() - t >= 1000) {
      loopsPerSec = n;
      n = 0;
      t = millis();
    }
  }
  wifiManage();
  wifinet::loop();
  if (otaRestart && WiFi.isConnected()) {
    otaRestart = false;
    ArduinoOTA.begin();
    web::restartMdns();
  }
  ArduinoOTA.handle();
  web::loop();
  blelink::loop();
  static String line;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (line.length()) command(line);
      line = "";
    } else if (line.length() < 80) {
      line += c;
    }
  }
  delay(2);
}
