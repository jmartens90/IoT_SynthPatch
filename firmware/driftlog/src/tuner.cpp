#include "tuner.h"

#include <Preferences.h>

#include "voct.h"

namespace tuner {

Tuner tuners[CHANNELS] = {Tuner(0), Tuner(1)};

static constexpr float OUT_OF_RANGE_CENTS = 300.0f;
// update() runs in the control task, the setters in the web/serial task: one lock for all.
static SemaphoreHandle_t mtx;
struct Guard {
  Guard() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(mtx); }  // destructor runs when the function returns (RAII)
};

static const char *ns(int ch) { return ch ? "drift1" : "drift0"; }

void Tuner::save() {
  Preferences p;
  if (!p.begin(ns(ch_), false)) return;
  p.putUChar("mode", (uint8_t)s_.mode);
  p.putFloat("target", s_.targetHz);
  p.putFloat("base", s_.baseV);
  p.putFloat("gain", s_.gain);
  p.putFloat("maxcorr", s_.maxCorrV);
  p.putFloat("corr", s_.corrV);
  p.end();
  lastSaveMs_ = millis();
}

void Tuner::apply() {
  s_.external = external_;
  s_.paused = paused_;
  if (external_) return;  // MIDI owns the DAC now
  float v = s_.baseV + (s_.mode == Mode::Hold && !paused_ ? s_.corrV : 0.0f);
  voct::setVolts(ch_, v);
  s_.outV = voct::volts(ch_);
}

void Tuner::settingChanged() {
  changed_ = true;
  save();
  apply();
}

void Tuner::begin() {
  Preferences p;
  p.begin(ns(ch_), true);
  s_.mode = (Mode)p.getUChar("mode", (uint8_t)Mode::Hold);
  s_.targetHz = p.getFloat("target", 0);
  s_.baseV = p.getFloat("base", voct::bipolar() ? 0.0f : 2.0f);
  s_.gain = p.getFloat("gain", 0.3f);
  s_.maxCorrV = p.getFloat("maxcorr", 0.5f);  // 0.5 V = 600 cents, far more than any drift
  s_.corrV = p.getFloat("corr", 0);           // start where we were before a reboot
  p.end();
  apply();
}

void Tuner::update(const freq::Reading &r) {
  Guard lk;
  s_.signal = r.valid;
  s_.lastHz = r.valid ? r.hz : 0;
  if (!r.valid || s_.targetHz <= 0) {
    s_.errCents = 0;
    s_.outOfRange = false;
    return;
  }
  s_.errCents = 1200.0f * log2f(r.hz / s_.targetHz);
  s_.outOfRange = fabsf(s_.errCents) > OUT_OF_RANGE_CENTS;
  if (s_.mode == Mode::Hold && !s_.outOfRange && !external_ && !paused_) {
    s_.corrV -= s_.gain * s_.errCents / 1200.0f;
    s_.clamped = fabsf(s_.corrV) >= s_.maxCorrV;
    s_.corrV = constrain(s_.corrV, -s_.maxCorrV, s_.maxCorrV);
    apply();
  }
  // Keep the correction across power cuts without wearing the flash: every 10 min.
  if (millis() - lastSaveMs_ > 600000UL) save();
}

State Tuner::state() {
  Guard lk;
  return s_;
}

void Tuner::setMode(Mode m) {
  Guard lk;
  s_.mode = m;
  settingChanged();
}

void Tuner::setTarget(float hz) {
  Guard lk;
  s_.targetHz = hz > 0 ? hz : 0;
  settingChanged();
}

bool Tuner::lockNow() {
  Guard lk;
  if (!s_.signal || s_.lastHz <= 0) return false;
  // Measured with the current output, so keep the correction as it is.
  s_.targetHz = s_.lastHz;
  settingChanged();
  return true;
}

void Tuner::setBase(float v) {
  Guard lk;
  s_.baseV = constrain(v, voct::minVolts(), voct::maxVolts());
  settingChanged();
}

void Tuner::setGain(float g) {
  Guard lk;
  s_.gain = constrain(g, 0.01f, 1.0f);
  settingChanged();
}

void Tuner::setMaxCorr(float v) {
  Guard lk;
  s_.maxCorrV = constrain(v, 0.01f, 2.0f);
  settingChanged();
}

void Tuner::resetCorrection() {
  Guard lk;
  s_.corrV = 0;
  s_.clamped = false;
  settingChanged();
}

void Tuner::reapply() {
  Guard lk;
  s_.baseV = constrain(s_.baseV, voct::minVolts(), voct::maxVolts());
  settingChanged();
}

void Tuner::setExternal(bool on) {
  Guard lk;
  if (on == external_) return;
  external_ = on;
  changed_ = true;  // shows up in the log flags: from here the pitch is not held
  apply();          // when MIDI lets go, the loop's voltage goes back on the jack
}

void Tuner::pause() {
  Guard lk;
  paused_ = true;
  apply();
}

void Tuner::resume(float targetHz) {
  Guard lk;
  paused_ = false;
  if (targetHz > 0) {
    s_.targetHz = targetHz;
    s_.corrV = 0;
    s_.clamped = false;
    settingChanged();  // saves + applies
  } else {
    apply();
  }
}

bool Tuner::consumeChanged() {
  Guard lk;
  bool c = changed_;
  changed_ = false;
  return c;
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  for (auto &t : tuners) t.begin();
}

void setBipolar(bool b) {
  voct::setBipolar(b);
  for (auto &t : tuners) t.reapply();
}

}  // namespace tuner
