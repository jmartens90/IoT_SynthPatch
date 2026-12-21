// IoT_SYNTHPATCH driftlog: two-week oscillator stability test.
//
//   oscillator out  -> J26 (audio in L)      frequency is counted here
//   J23 (V/oct A)   -> oscillator V/oct in   base voltage + correction
//   SHT45 on J21                              temperature + humidity
//
// Every second the frequency counter gives a reading and the tuner nudges J23 so the
// oscillator stays on the target (Hold mode). Every 10 s one record goes into the log:
// mean frequency, remaining error, jitter, correction, temperature, humidity.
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

static const char *FW_VERSION = "driftlog-1.0";
static constexpr uint32_t LOG_INTERVAL_S = 10;

static bool timeValid() { return time(nullptr) > 1700000000; }

// ---------------------------------------------------------------- 10 s interval statistics
struct Interval {
  uint32_t n = 0, nValid = 0;
  double refHz = 0;          // first valid reading, cents are taken relative to it
  double sumHz = 0, sumErr = 0, sumC = 0, sumC2 = 0;
  float maxVpp = 0;
  uint32_t nT = 0;
  double sumT = 0, sumRh = 0;
  bool outOfRange = false, clamped = false;

  void addReading(const freq::Reading &r, const tuner::State &s) {
    n++;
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
  void addSht(float t, float rh) {
    nT++;
    sumT += t;
    sumRh += rh;
  }
  datalog::Record record(uint32_t t, const tuner::State &s) const {
    datalog::Record r{};
    r.t = t;
    r.hz = nValid ? sumHz / nValid : 0;
    r.errC100 = nValid ? constrain(lround(sumErr / nValid * 100), -32767L, 32767L) : 0;
    double var = nValid > 1 ? (sumC2 - sumC * sumC / nValid) / (nValid - 1) : 0;
    r.jitC100 = constrain(lround(sqrt(var > 0 ? var : 0) * 100), 0L, 65535L);
    r.corr10k = constrain(lroundf((s.outV - s.baseV) * 10000), -32767L, 32767L);  // applied correction
    r.tempC100 = nT ? constrain(lround(sumT / nT * 100), -32767L, 32767L) : INT16_MIN;
    r.rhC100 = nT ? constrain(lround(sumRh / nT * 100), 0L, 65534L) : 0xFFFF;
    r.vpp20 = constrain(lroundf(maxVpp * 20), 0L, 255L);
    if (s.mode == tuner::Mode::Hold) r.flags |= datalog::flag::HOLD;
    if (nValid) r.flags |= datalog::flag::SIGNAL;
    if (clamped) r.flags |= datalog::flag::CLAMPED;
    if (outOfRange) r.flags |= datalog::flag::OUTRANGE;
    return r;
  }
};

// ---------------------------------------------------------------- control task
static TaskHandle_t controlHandle = nullptr;

static void controlTask(void *) {
  uint32_t lastSeq = 0, lastShtMs = 0, lastSlot = 0;
  bool firstRecord = true;
  Interval iv;
  web::Env env{};
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(20));

    freq::Reading r = freq::latest();
    if (r.seq != lastSeq) {  // a new 1 s reading
      lastSeq = r.seq;
      tuner::update(r);
      tuner::State s = tuner::state();
      iv.addReading(r, s);
      uint32_t now = timeValid() ? (uint32_t)time(nullptr) : millis() / 1000;
      web::pushLive(now, r.valid ? r.hz : 0, s.errCents, s.corrV);
      env.vpp = r.vpp;
      env.dbfs = r.dbfs;
      web::setEnv(env);
      digitalWrite(PIN_STATUS_LED, !digitalRead(PIN_STATUS_LED));  // 0.5 Hz blink = alive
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

    // One record per 10 s slot of the wall clock (no records until NTP gave us the time).
    if (!timeValid()) continue;
    uint32_t now = time(nullptr);
    uint32_t slot = now / LOG_INTERVAL_S;
    if (lastSlot == 0) {  // first valid time: start a clean interval
      lastSlot = slot;
      iv = Interval();
      continue;
    }
    if (slot != lastSlot) {
      lastSlot = slot;
      datalog::Record rec = iv.record(slot * LOG_INTERVAL_S, tuner::state());
      if (tuner::consumeChanged()) rec.flags |= datalog::flag::CHANGED;
      if (firstRecord) rec.flags |= datalog::flag::BOOT;
      firstRecord = false;
      datalog::add(rec);
      iv = Interval();
    }
  }
}

// ---------------------------------------------------------------- serial commands
static void printStatus() {
  auto s = tuner::state();
  auto r = freq::latest();
  Serial.printf("%s  %s  in J%d  %s\n", FW_VERSION, s.mode == tuner::Mode::Hold ? "HOLD" : "FREE",
                freq::channel() ? 28 : 26, r.valid ? "" : "(no signal)");
  Serial.printf("  freq %.4f Hz  target %.4f Hz  error %+.2f ct  Vpp %.2f\n", s.lastHz, s.targetHz, s.errCents,
                r.vpp);
  Serial.printf("  J23 %.4f V = base %.4f + corr %+.5f V (%+.1f ct)%s  gain %.2f  SW3 %s\n", s.outV, s.baseV,
                s.corrV, s.corrV * 1200, s.clamped ? " CLAMPED" : "", s.gain,
                voct::bipolar() ? "-5..+5" : "0..10");
  Serial.printf("  log: %u records since boot, flash %u/%u KB, SD %s, time %s\n", datalog::recordCount(),
                (unsigned)(datalog::fsUsed() / 1024), (unsigned)(datalog::fsTotal() / 1024),
                datalog::sdPresent() ? "yes" : "no", timeValid() ? "ok" : "not set (NTP)");
  Serial.printf("  WiFi %s  http://%s/\n", WiFi.isConnected() ? "ok" : "down", WiFi.localIP().toString().c_str());
}

static void command(String line) {
  line.trim();
  int sp = line.indexOf(' ');
  String cmd = sp < 0 ? line : line.substring(0, sp);
  float arg = sp < 0 ? NAN : line.substring(sp + 1).toFloat();
  if (cmd == "s" || cmd == "status") printStatus();
  else if (cmd == "hold") tuner::setMode(tuner::Mode::Hold);
  else if (cmd == "free") tuner::setMode(tuner::Mode::Free);
  else if (cmd == "lock") Serial.println(tuner::lockNow() ? "locked" : "no signal");
  else if (cmd == "target" && isfinite(arg)) tuner::setTarget(arg);
  else if (cmd == "base" && isfinite(arg)) tuner::setBase(arg);
  else if (cmd == "gain" && isfinite(arg)) tuner::setGain(arg);
  else if (cmd == "maxcorr" && isfinite(arg)) tuner::setMaxCorr(arg);
  else if (cmd == "bipolar" && isfinite(arg)) tuner::setBipolar(arg != 0);
  else if (cmd == "chan" && isfinite(arg)) freq::setChannel((int)arg);
  else if (cmd == "resetcorr") tuner::resetCorrection();
  else if (cmd == "fegain" && isfinite(arg)) freq::setFrontEndGain(arg);
  else if (cmd == "flush") datalog::flush();
  else if (cmd == "days") datalog::listDays([](uint32_t d, size_t b) { Serial.printf("  %u  %u bytes\n", d, (unsigned)b); });
  else if (cmd == "reboot") {
    datalog::flush();
    ESP.restart();
  } else
    Serial.println("commands: status, hold, free, lock, target <Hz>, base <V>, gain <0..1>, maxcorr <V>,\n"
                   "          bipolar 0|1 (SW3), chan 0|1 (J26|J28), resetcorr, fegain <1|0.27>, flush, days, reboot");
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
  if (!freq::begin(0)) Serial.println("I2S start failed");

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
    if (controlHandle) vTaskSuspend(controlHandle);  // J23 keeps its last voltage meanwhile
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
