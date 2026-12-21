#include "tuner.h"

#include <Preferences.h>

#include "voct.h"

namespace tuner {

static State s{};
static volatile bool changed = false;
static uint32_t lastSaveMs = 0;
static constexpr float OUT_OF_RANGE_CENTS = 300.0f;
// update() runs in the control task, the setters in the web/serial task: one lock for both.
static SemaphoreHandle_t mtx;
struct Guard {
  Guard() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(mtx); }  // destructor runs when the function returns (RAII)
};

static void save() {
  Preferences p;
  if (!p.begin("drift", false)) return;
  p.putUChar("mode", (uint8_t)s.mode);
  p.putFloat("target", s.targetHz);
  p.putFloat("base", s.baseV);
  p.putFloat("gain", s.gain);
  p.putFloat("maxcorr", s.maxCorrV);
  p.putFloat("corr", s.corrV);
  p.end();
  lastSaveMs = millis();
}

static void apply() {
  float v = s.baseV + (s.mode == Mode::Hold ? s.corrV : 0.0f);
  voct::setVolts(v);
  s.outV = voct::volts();
}

static void settingChanged() {
  changed = true;
  save();
  apply();
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  Preferences p;
  p.begin("drift", true);
  s.mode = (Mode)p.getUChar("mode", (uint8_t)Mode::Hold);
  s.targetHz = p.getFloat("target", 0);
  s.baseV = p.getFloat("base", voct::bipolar() ? 0.0f : 2.0f);
  s.gain = p.getFloat("gain", 0.3f);
  s.maxCorrV = p.getFloat("maxcorr", 0.5f);  // 0.5 V = 600 cents, far more than any drift
  s.corrV = p.getFloat("corr", 0);           // start where we were before a reboot
  p.end();
  apply();
}

void update(const freq::Reading &r) {
  Guard lk;
  s.signal = r.valid;
  s.lastHz = r.valid ? r.hz : 0;
  if (!r.valid || s.targetHz <= 0) {
    s.errCents = 0;
    s.outOfRange = false;
    return;
  }
  s.errCents = 1200.0f * log2f(r.hz / s.targetHz);
  s.outOfRange = fabsf(s.errCents) > OUT_OF_RANGE_CENTS;
  if (s.mode == Mode::Hold && !s.outOfRange) {
    s.corrV -= s.gain * s.errCents / 1200.0f;
    s.clamped = fabsf(s.corrV) >= s.maxCorrV;
    s.corrV = constrain(s.corrV, -s.maxCorrV, s.maxCorrV);
    apply();
  }
  // Keep the correction across power cuts without wearing the flash: every 10 min.
  if (millis() - lastSaveMs > 600000UL) save();
}

State state() {
  Guard lk;
  return s;
}

void setMode(Mode m) {
  Guard lk;
  s.mode = m;
  settingChanged();
}

void setTarget(float hz) {
  Guard lk;
  s.targetHz = hz > 0 ? hz : 0;
  settingChanged();
}

bool lockNow() {
  Guard lk;
  if (!s.signal || s.lastHz <= 0) return false;
  // Measured with the current output, so keep the correction as it is.
  s.targetHz = s.lastHz;
  settingChanged();
  return true;
}

void setBase(float v) {
  Guard lk;
  s.baseV = constrain(v, voct::minVolts(), voct::maxVolts());
  settingChanged();
}

void setGain(float g) {
  Guard lk;
  s.gain = constrain(g, 0.01f, 1.0f);
  settingChanged();
}

void setMaxCorr(float v) {
  Guard lk;
  s.maxCorrV = constrain(v, 0.01f, 2.0f);
  settingChanged();
}

void resetCorrection() {
  Guard lk;
  s.corrV = 0;
  s.clamped = false;
  settingChanged();
}

void setBipolar(bool b) {
  Guard lk;
  voct::setBipolar(b);
  s.baseV = constrain(s.baseV, voct::minVolts(), voct::maxVolts());
  settingChanged();
}

bool consumeChanged() {
  bool c = changed;
  changed = false;
  return c;
}

}  // namespace tuner
