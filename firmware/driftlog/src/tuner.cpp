#include "tuner.h"

#include "scale.h"

#include <Preferences.h>

#include <algorithm>

#include "thermalcal.h"
#include "voct.h"

namespace tuner {

Tuner tuners[CHANNELS] = {Tuner(0), Tuner(1)};

// Errors bigger than a semitone are not drift: the knob was turned, the V/oct
// cable was pulled, or another sound is on the input. The loop then waits
// instead of building up a correction that lands on the jack later.
static constexpr float OUT_OF_RANGE_CENTS = 100.0f;
// v3: slower and steadier. 0.05 = 5 % of the remaining error per second (settles in ~1 min),
// at most 1 cent of change per second, and errors under 0.3 cent are left alone.
// Oscillators drift over minutes (warm-up, room temperature), so this is still fast enough.
static constexpr float DEFAULT_GAIN = 0.05f;
static constexpr float MAX_STEP_V = 1.0f / 1200.0f;  // 1 cent
static constexpr float DEADBAND_CENTS = 0.3f;
// Response check: after the loop has moved the voltage by at least CHECK_MIN_CENTS, the
// error must have followed by at least CHECK_MIN_RATIO of that. Otherwise the loop is
// not steering this oscillator (cable on the wrong V/oct jack, oscillator on the other
// input, V/oct input not used) and it would only walk the pitch away.
static constexpr uint32_t CHECK_READINGS = 40;   // about 40 s
static constexpr float CHECK_MIN_CENTS = 8.0f;
static constexpr float CHECK_MIN_RATIO = 0.3f;
// Settle gate (v3.4): a reading more than MOVE_CENTS away from the one before means the
// pitch is being changed on purpose. Correct again only after SETTLE_READINGS still ones.
// Drift is a few cents per MINUTE, so it never trips this; the loop itself moves at most
// 1 cent per reading, also well below it.
static constexpr float MOVE_CENTS = 6.0f;
static constexpr uint8_t SETTLE_READINGS = 5;  // 5 s
// Settled more than this far from the target = a different note is being played:
// the target moves by whole semitones instead of the loop dragging the pitch back.
static constexpr float RETARGET_CENTS = 50.0f;
// update() runs in the control task, the setters in the web/serial task: one lock for all.
static SemaphoreHandle_t mtx;
struct Guard {
  Guard() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(mtx); }  // destructor runs when the function returns (RAII)
};

static const char *ns(int ch) { return ch ? "drift1" : "drift0"; }

void Tuner::save() {
  voct::Busy busy("save tuner");
  Preferences p;
  if (!p.begin(ns(ch_), false)) return;
  p.putUChar("mode", (uint8_t)s_.mode);
  p.putFloat("target", s_.targetHz);
  p.putFloat("base", s_.baseV);
  p.putFloat("gain", s_.gain);
  p.putFloat("maxcorr", s_.maxCorrV);
  p.putFloat("corr", s_.corrV);
  p.putFloat("qspeed", s_.qSpeed);
  p.putFloat("qamount", s_.qAmount);
  p.putFloat("offset", s_.offsetV);
  p.end();
  lastSaveMs_ = millis();
}

void Tuner::apply() {
  s_.external = external_;
  s_.paused = paused_;
  if (!isnan(held_)) {  // the drift test: raw volts, nothing added
    voct::setVolts(ch_, held_);
    s_.outV = voct::volts(ch_);
    return;
  }
  if (external_) return;  // MIDI owns the DAC now
  // v3.33: the table belongs to the base voltage. So the loop only learns what the table leaves
  // over, and nothing is corrected twice when MIDI adds both.
  float v = s_.baseV + lin(s_.baseV, false) + s_.offsetV + (s_.mode == Mode::Hold && !paused_ ? s_.corrV : 0.0f) +
            (s_.mode == Mode::Quantize && !paused_ ? s_.qCorrV : 0.0f);
  if (paused_ && !isnan(override_)) v = override_;  // calibration and sweep: exactly this, nothing added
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
  s_.qSpeed = p.getFloat("qspeed", 0.5f);
  s_.qAmount = p.getFloat("qamount", 1.0f);
  s_.offsetV = p.getFloat("offset", 0.0f);
  octave_ = (int8_t)constrain((int)p.getChar("octave", 0), -4, 4);
  zero_ = (uint8_t)constrain((int)p.getUChar("zeronote", voctcode::ZERO_NOTE), 24, 72);
  if (p.getBytesLength("lin") != sizeof(table_) || p.getBytes("lin", &table_, sizeof(table_)) != sizeof(table_)) table_ = VcoTable{};
  linOn_ = p.getBool("linon", false);
  mon_.setLimit(p.getFloat("monlimit", 0));
  mon_.setOn(p.getBool("monon", false));
  s_.targetHz = p.getFloat("target", 0);
  s_.baseV = p.getFloat("base", voct::bipolar() ? 0.0f : 2.0f);
  s_.gain = p.getFloat("gain", DEFAULT_GAIN);
  if (s_.gain == 0.3f) s_.gain = DEFAULT_GAIN;  // the old (too fast) default from driftlog 2
  s_.maxCorrV = p.getFloat("maxcorr", 0.5f);  // 0.5 V = 600 cents, far more than any drift
  s_.corrV = p.getFloat("corr", 0);           // start where we were before a reboot
  p.end();
  apply();
}

void Tuner::update(const freq::Reading &r) {
  Guard lk;
  if (!isnan(held_)) {  // only listen. The error in the log is against C4, the note at 0 V
    if (heldSteady_) mon_.add(r.valid ? r.hz : 0, 0);
    s_.signal = r.valid;
    s_.lastHz = r.valid ? r.hz : 0;
    s_.errCents = r.valid ? 1200.0f * log2f(r.hz / 261.625565f) : 0;
    return;
  }
  // The monitor hears every reading, whoever plays the oscillator, but not what the tuner or a
  // calibration does with it. A hold that MIDI took over is a fixed voltage now: no correction.
  mon_.add(r.valid && !paused_ ? r.hz : 0, s_.mode == Mode::Quantize ? s_.qCorrV : s_.mode == Mode::Hold && !external_ ? s_.corrV : 0.0f);
  if (offSaveMs_ && millis() - offSaveMs_ > 3000 && voct::flashQuiet()) offSaveMs_ = 0, save();
  if (monSaveMs_ && millis() - monSaveMs_ > 3000 && voct::flashQuiet()) {
    monSaveMs_ = 0;
    voct::Busy busy("save monitor");
    Preferences p;
    if (p.begin(ns(ch_), false)) {
      p.putBool("monon", mon_.on());
      p.putFloat("monlimit", mon_.limit());
      p.end();
    }
  }
  if (s_.mode == Mode::Quantize) return;  // the quantizer (quickUpdate) owns target and error
  s_.signal = r.valid;
  s_.lastHz = r.valid ? r.hz : 0;
  if (!r.valid) notSettled();  // no signal: start the settle wait again when it comes back
  if (!r.valid || s_.targetHz <= 0) {
    s_.errCents = 0;
    s_.outOfRange = false;
    return;
  }
  // --- Is the pitch standing still? ---
  float cents = 1200.0f * log2f(r.hz / 440.0f);
  if (!isnan(prevCents_) && fabsf(cents - prevCents_) > MOVE_CENTS) {
    notSettled();
  } else if (s_.stillFor < 255) {
    s_.stillFor++;
  }
  prevCents_ = cents;
  bool wasSettled = s_.settled;
  s_.settled = s_.stillFor >= SETTLE_READINGS;

  s_.errCents = 1200.0f * log2f(r.hz / s_.targetHz);
  // Just settled on another note? Move the target by whole semitones (an offset you tuned
  // in on purpose, e.g. +20 cents, stays). The correction is kept: it is the drift.
  if (s_.settled && !wasSettled && fabsf(s_.errCents) > RETARGET_CENTS) {
    float semis = roundf(s_.errCents / 100.0f);
    s_.targetHz *= powf(2.0f, semis / 12.0f);
    s_.errCents -= semis * 100.0f;
    nHist_ = 0;
    changed_ = true;  // shows in the log flags; not saved to flash (it changes while playing)
  }
  s_.outOfRange = fabsf(s_.errCents) > OUT_OF_RANGE_CENTS;
  // Median of the last 3 errors: one odd reading can't push the pitch around.
  hist_[nHist_++ % 3] = s_.errCents;
  float e = s_.errCents;
  if (nHist_ >= 3) {
    float a = hist_[0], b = hist_[1], c = hist_[2];
    e = std::max(std::min(a, b), std::min(std::max(a, b), c));
  }
  // Modulation (an LFO on FM, vibrato) makes the readings jump around. The loop must not
  // chase that: if the last 3 readings spread more than 10 cents, it waits.
  bool modulated = nHist_ >= 3 && std::max(hist_[0], std::max(hist_[1], hist_[2])) -
                                          std::min(hist_[0], std::min(hist_[1], hist_[2])) > 10.0f;
  bool active = s_.mode == Mode::Hold && s_.settled && !s_.outOfRange && !modulated && !external_ && !paused_;
  if (active && fabsf(e) > DEADBAND_CENTS) {
    if (chkN_ == 0) { chkCorr0_ = s_.corrV; chkErr0_ = e; }
    float step = constrain(s_.gain * e / 1200.0f, -MAX_STEP_V, MAX_STEP_V);
    s_.corrV -= step;
    s_.clamped = fabsf(s_.corrV) >= s_.maxCorrV;
    s_.corrV = constrain(s_.corrV, -s_.maxCorrV, s_.maxCorrV);
    apply();
    if (++chkN_ >= CHECK_READINGS) {
      // moved = how many cents we changed the voltage (negative = lower).
      // followed = how much the error changed. For a patched oscillator these have the
      // same sign and about the same size (1 V/oct tracking).
      float moved = (s_.corrV - chkCorr0_) * 1200.0f;
      float followed = e - chkErr0_;
      if (fabsf(moved) >= CHECK_MIN_CENTS) s_.response = followed / moved;
      if (fabsf(moved) >= CHECK_MIN_CENTS && followed / moved < CHECK_MIN_RATIO) {
        s_.mode = Mode::Free;  // stop, and put the jack back where you tuned it
        s_.corrV = 0;
        s_.clamped = false;
        s_.noResponse = true;
        settingChanged();
      }
      restartCheck();
    }
  } else {
    restartCheck();  // in the dead band (= on pitch), or not correcting: start over
  }
  // Keep the correction across power cuts without wearing the flash: every 10 min.
  if (millis() - lastSaveMs_ > 600000UL && voct::flashQuiet()) save();
}

State Tuner::state() {
  Guard lk;
  if (isnan(held_)) return s_;
  State s = s_;  // what is true during the drift test, for the log and the screens
  s.mode = Mode::Free;
  s.targetHz = 261.625565f;
  s.baseV = s.outV;
  s.qCorrV = 0;  // (corrV stays: the engine remembers it for afterwards)
  s.clamped = false;  // (external stays true to life: modengine::apply() looks at it)
  s.settled = heldSteady_;
  s.outOfRange = heldSteady_ && fabsf(s.errCents) > OUT_OF_RANGE_CENTS;
  return s;
}

void Tuner::restartCheck() { chkN_ = 0; }

void Tuner::notSettled() {
  s_.stillFor = 0;
  s_.settled = false;
  nHist_ = 0;      // the median must not mix readings from before and after the change
  restartCheck();  // nor the response check
}

// Shared by both tuners; written by the UI task, read in quickUpdate (an int is written in one go).
static volatile int qKey = 0, qScale = 0;

void Tuner::quickUpdate(const freq::Reading &r) {
  Guard lk;
  if (!isnan(held_)) return;
  if (s_.mode != Mode::Quantize || paused_) {
    s_.qCorrV = 0;
    qNote_ = INT32_MIN;
    return;
  }
  if (!r.valid || r.hz <= 0) return;  // keep the last correction through a short gap
  if (bendMs_ && millis() - bendMs_ < 200) return;  // a bend is on purpose (200 ms: old readings pass)
  // The pitch the oscillator would have WITHOUT our correction, in cents from A4.
  // (The 50 ms gate that just ended ran with the correction we have now.)
  float cents = 1200.0f * log2f(r.hz / 440.0f) - s_.qCorrV * 1200.0f;
  // Nearest note of the scale (scale.h), with hysteresis: only switch when another scale note
  // is 20 cents closer than the one we have, so a pitch right between two notes doesn't flip
  // back and forth. qNote_ counts semitones from A4; scale.h works in MIDI notes (A4 = 69).
  float semis = cents / 100.0f + 69.0f;
  int k = qKey, sc = qScale;
  qNote_ = (qNote_ == INT32_MIN ? scale::nearest(semis, k, sc) : scale::nearestHyst(semis, qNote_ + 69, k, sc, 0.2f)) - 69;
  float err = cents - qNote_ * 100.0f;          // + = sharp
  float want = -err * s_.qAmount / 1200.0f;     // volts that would cancel (amount of) it
  s_.qCorrV += (want - s_.qCorrV) * s_.qSpeed;  // move there, speed = fraction per reading
  s_.targetHz = 440.0f * powf(2.0f, qNote_ / 12.0f);
  s_.errCents = 1200.0f * log2f(r.hz / s_.targetHz);
  s_.signal = true;
  s_.lastHz = r.hz;
  apply();
}

// The engine asks these two every millisecond. Reading one float can't go wrong halfway, so they need no lock
float Tuner::quantCorr() {
  return s_.mode == Mode::Quantize && !paused_ ? s_.qCorrV : 0.0f;
}

void Tuner::setScale(int key, int sc) {
  qKey = key;
  qScale = sc;
}

void Tuner::setQuant(float speed, float amount) {
  Guard lk;
  s_.qSpeed = constrain(speed, 0.01f, 1.0f);
  s_.qAmount = constrain(amount, 0.0f, 1.0f);
  settingChanged();
}

void Tuner::setMode(Mode m) {
  Guard lk;
  s_.mode = m;
  s_.noResponse = false;
  restartCheck();
  settingChanged();
}

void Tuner::setTarget(float hz) {
  Guard lk;
  s_.noResponse = false;  // a fresh start: check the response again
  restartCheck();
  nHist_ = 0;
  s_.targetHz = hz > 0 ? hz : 0;
  settingChanged();
}

bool Tuner::lockNow() {
  Guard lk;
  s_.noResponse = false;  // a fresh start: check the response again
  restartCheck();
  nHist_ = 0;
  if (!isnan(held_) || !s_.signal || s_.lastHz <= 0) return false;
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
  s_.noResponse = false;  // a fresh start: check the response again
  restartCheck();
  s_.corrV = 0;
  s_.clamped = false;
  settingChanged();
}

bool Tuner::recenter(const freq::Reading &r) {
  Guard lk;
  if (!isnan(held_) || !r.valid || r.hz <= 0) return false;
  // How far the note that sounds now is from the nearest semitone (+ = sharp) ...
  float cents = 1200.0f * log2f(r.hz / 440.0f);
  float err = cents - 100.0f * roundf(cents / 100.0f);
  // ... and move the jack the other way by that much (1 V = 1200 cents). It adds up, so
  // pressing again later fixes the drift that came since.
  s_.offsetV = constrain(s_.offsetV - err / 1200.0f, -0.5f, 0.5f);
  if (s_.mode == Mode::Hold && s_.targetHz > 0) {
    // Hold: its target follows, so the loop doesn't pull the pitch back where it was.
    s_.targetHz *= powf(2.0f, -err / 1200.0f);
    nHist_ = 0;
  }
  settingChanged();
  return true;
}

void Tuner::setOffset(float cents) {
  Guard lk;
  const float v = constrain(cents / 1200.0f, -0.5f, 0.5f);
  if (s_.mode == Mode::Hold && s_.targetHz > 0) s_.targetHz *= powf(2.0f, v - s_.offsetV), nHist_ = 0;  // (as in recenter)
  s_.offsetV = v;
  changed_ = true;
  offSaveMs_ = millis() | 1;
  apply();
}

void Tuner::resetOffset() {
  Guard lk;
  s_.offsetV = 0;
  settingChanged();
}

void Tuner::setOctave(int o) {
  Guard lk;
  octave_ = (int8_t)constrain(o, -4, 4);
  Preferences p;
  if (p.begin(ns(ch_), false)) {
    p.putChar("octave", octave_);
    p.end();
  }
}

static volatile uint8_t patchZero = 36;
void Tuner::setPatchZero(int n) { patchZero = (uint8_t)n; }
int Tuner::zeroNote() const { return voct::bipolar() ? zero_ : patchZero; }
void Tuner::setZeroNote(int n) {
  Guard lk;
  zero_ = (uint8_t)constrain(n, 24, 72);
  Preferences p;
  if (p.begin(ns(ch_), false)) {
    p.putUChar("zeronote", zero_);
    p.end();
  }
  apply();  // the table may fit, or not fit any more
}

bool Tuner::tableFits() const { return table_.fits(zeroNote(), voct::bipolar(), voct::swapped()); }
float Tuner::lin(float v, bool evenIfOff) const {
  // v3.59: the thermal table takes the place of this one, never both. It only fits when 0 V = C4
  if (!evenIfOff && zeroNote() == 60 && thermalcal::settings().play) return thermalcal::playVolts(ch_, v);
  return (linOn_ || evenIfOff) && tableFits() ? table_.volts(v) : 0.0f;
}
float Tuner::linVolts(float v, bool evenIfOff) {
  Guard lk;
  return lin(v, evenIfOff);
}
Tuner::Lin Tuner::linState() {
  Guard lk;
  return table_.empty() ? Lin::None : !tableFits() ? Lin::NoFit : linOn_ ? Lin::On : Lin::Off;
}
void Tuner::refresh() {
  Guard lk;
  apply();
}
void Tuner::setLin(bool on) {
  Guard lk;
  linOn_ = on;
  Preferences p;
  if (p.begin(ns(ch_), false)) {
    p.putBool("linon", on);
    p.end();
  }
  apply();
}
bool Tuner::saveTable(const VcoTable &t) {
  Guard lk;
  Preferences p;
  if (!p.begin(ns(ch_), false)) return false;
  const bool ok = p.putBytes("lin", &t, sizeof(t)) == sizeof(t) && p.putBool("linon", true);
  p.end();
  if (!ok) return false;
  table_ = t;
  linOn_ = true;
  apply();
  return true;
}

float Tuner::offsetVolts() { return s_.offsetV; }

void Tuner::reapply() {
  Guard lk;
  s_.baseV = constrain(s_.baseV, voct::minVolts(), voct::maxVolts());
  settingChanged();
}

void Tuner::setExternal(bool on) {
  Guard lk;
  if (on == external_) return;
  mon_.restart();  // the correction is counted in another way from here
  external_ = on;
  changed_ = true;  // shows up in the log flags: from here the pitch is not held
  apply();          // when MIDI lets go, the loop's voltage goes back on the jack
}

void Tuner::pause() {
  Guard lk;
  paused_ = true;
  apply();
}

void Tuner::setOverride(float volts) {
  Guard lk;
  override_ = volts;
  apply();
}

void Tuner::hold(float volts, bool steady) {
  Guard lk;
  if (isnan(volts) != isnan(held_)) {
    mon_.restart();
    notSettled();
    prevCents_ = NAN;
    changed_ = true;
  }
  held_ = volts;
  heldSteady_ = steady;
  apply();
}

void Tuner::resume(float targetHz) {
  Guard lk;
  override_ = NAN;
  paused_ = false;
  if (!isnan(held_)) return apply();  // the drift test has the jack: nothing was tuned on that page
  s_.noResponse = false;  // a fresh start: check the response again
  restartCheck();
  nHist_ = 0;
  // The oscillator was just tuned while the jack sat at the base voltage, so
  // that is the voltage it is now in tune at. Any old correction would shift
  // the pitch the moment the tuner closes, so it always starts again from 0.
  s_.corrV = 0;
  s_.clamped = false;
  if (targetHz > 0) s_.targetHz = targetHz;  // left IN TUNE: hold that note
  settingChanged();                          // saves + applies
}

void Tuner::setMonitor(bool on, float limit) {
  Guard lk;
  mon_.setLimit(constrain(limit, 0.0f, 50.0f));
  mon_.setOn(on);
  monSaveMs_ = millis() | 1;  // written by update() when the knob has stopped turning
}

void Tuner::restartMonitor() {
  Guard lk;
  mon_.restart();
}

OscMon Tuner::monitor() {
  Guard lk;
  return mon_;
}

bool Tuner::snapToNote() {
  Guard lk;
  s_.noResponse = false;  // a fresh start: check the response again
  restartCheck();
  if (!isnan(held_) || !s_.signal || s_.lastHz <= 0) return false;
  // Nearest equal-tempered note: midi = 69 + 12 * log2(f / 440), rounded.
  float note = roundf(69.0f + 12.0f * log2f(s_.lastHz / 440.0f));
  s_.targetHz = 440.0f * powf(2.0f, (note - 69.0f) / 12.0f);
  nHist_ = 0;
  settingChanged();
  return true;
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
