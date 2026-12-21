// IoT_SYNTHPATCH driftlog: two-week oscillator stability test.
//
//   oscillator 1 out -> J26 (audio in L)    J23 (V/oct A) -> oscillator 1 V/oct in
//   oscillator 2 out -> J28 (audio in R)    J22 (V/oct B) -> oscillator 2 V/oct in
//   SHT45 on J21                             temperature + humidity
//
// Every second the frequency counter gives a reading per input and each tuner nudges its
// V/oct output so its oscillator stays on target (Hold mode). Every 15 s one record goes
// into the log: per oscillator mean frequency, remaining error, jitter, correction, plus
// temperature and humidity.
// Browse to http://synthpatch.local/ (or the IP) for live values, graphs and CSV download.
//
// Two FreeRTOS tasks share the work:
//   control task (core 1, priority 3): readings -> tuner -> log, SHT45   (never waits on WiFi)
//   Arduino loop (core 1, priority 1): web server, OTA, serial commands  (may block on a download)

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <WiFi.h>
#include <time.h>

#include "datalog.h"
#include "freq.h"
#include "pins.h"
#include "secrets.h"
#include "sht45.h"
#include "tuner.h"
#include "voct.h"
#include "web.h"

static const char *FW_VERSION = "driftlog-2.0";
static constexpr uint32_t LOG_INTERVAL_S = 15;

static bool timeValid() { return time(nullptr) > 1700000000; }

// ---------------------------------------------------------------- interval statistics
// Collects the 1 s readings of one oscillator between two log records.
struct ChannelStats {
  uint32_t nValid = 0;
  double refHz = 0;  // first valid reading, cents are taken relative to it
  double sumHz = 0, sumErr = 0, sumC = 0, sumC2 = 0;
  float maxVpp = 0;
  bool outOfRange = false, clamped = false;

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
    if (s.mode == tuner::Mode::Hold) c.flags |= datalog::flag::HOLD;
    if (nValid) c.flags |= datalog::flag::SIGNAL;
    if (clamped) c.flags |= datalog::flag::CLAMPED;
    if (outOfRange) c.flags |= datalog::flag::OUTRANGE;
    return c;
  }
};

struct Interval {
  ChannelStats ch[2];
  uint32_t nT = 0;
  double sumT = 0, sumRh = 0;
  void addSht(float t, float rh) {
    nT++;
    sumT += t;
    sumRh += rh;
  }
};

// ---------------------------------------------------------------- control task
static TaskHandle_t controlHandle = nullptr;

static void controlTask(void *) {
  uint32_t lastSeq[2] = {0, 0}, lastShtMs = 0, lastSlot = 0;
  bool firstRecord = true;
  Interval iv;
  web::Env env{};
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(20));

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

    if (millis() - lastShtMs >= 2000) {
      lastShtMs = millis();
      auto t = sht45::read();
      env.shtOk = t.ok;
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
    Serial.printf(" [%d] %s -> %s  %s %s\n", ch, ch ? "J28" : "J26", ch ? "J22" : "J23",
                  s.mode == tuner::Mode::Hold ? "HOLD" : "FREE", r.valid ? "" : "(no signal)");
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
    if (c == "lock") return (void)Serial.println(t.lockNow() ? "locked" : "no signal");
    if (c == "resetcorr") return t.resetCorrection();
    if (c == "target" && v) return t.setTarget(arg);
    if (c == "base" && v) return t.setBase(arg);
    if (c == "gain" && v) return t.setGain(arg);
    if (c == "maxcorr" && v) return t.setMaxCorr(arg);
  }
  Serial.println("per oscillator (ch 0 = J26->J23, 1 = J28->J22):\n"
                 "  hold <ch>, free <ch>, lock <ch>, resetcorr <ch>, target <ch> <Hz>, base <ch> <V>,\n"
                 "  gain <ch> <0..1>, maxcorr <ch> <V>\n"
                 "global: status, bipolar 0|1 (SW3), fegain <1|0.27>, flush, days, reboot");
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  Serial.begin(115200);
  delay(300);
  Serial.printf("\n%s\n", FW_VERSION);

  voct::begin();  // DACs to a known state first (CV outs 0 V)
  sht45::begin();
  datalog::begin();
  tuner::begin();
  if (!freq::begin()) Serial.println("I2S start failed");

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);  // power save makes OTA stall
  WiFi.setHostname("synthpatch");
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(200);
  Serial.printf("WiFi %s, IP %s\n", WiFi.isConnected() ? "ok" : "FAILED (keeps retrying)",
                WiFi.localIP().toString().c_str());

  // UTC on the device; the web page shows local time. NTP re-syncs every hour by default.
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  ArduinoOTA.setHostname("synthpatch");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([] {
    datalog::flush();  // nothing in RAM gets lost
    if (controlHandle) vTaskSuspend(controlHandle);  // J22/J23 keep their last voltage meanwhile
    Serial.println("OTA start");
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("OTA error %u\n", e);
    if (controlHandle) vTaskResume(controlHandle);
  });
  ArduinoOTA.begin();

  web::begin();
  xTaskCreatePinnedToCore(controlTask, "control", 8192, nullptr, 3, &controlHandle, 1);
  printStatus();
  Serial.println("type help for commands");
}

void loop() {
  ArduinoOTA.handle();
  web::loop();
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
