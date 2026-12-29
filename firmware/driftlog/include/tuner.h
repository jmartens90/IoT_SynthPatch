// Keeps one oscillator on a target frequency by adding a correction to its V/oct output.
// There are two of these: channel 0 = J26 in -> J23 out, channel 1 = J28 in -> J22 out.
//
//   out = base + correction
//   error (cents) = 1200 * log2(measured / target)
//   every new 1 s reading:  correction -= gain * error / 1200   (1 V = 1 octave = 1200 cents)
//
// That is an integral controller: it keeps nudging until the error is zero, so the
// correction voltage in the log IS the oscillator's drift, in volts (x1200 = cents).
// v3: gain 0.05 removes ~5 % of the remaining error per second (settles in about a minute),
// with at most 1 cent of change per second, a 0.3 cent dead band and the median of the last
// 3 readings, so a bad reading can't make the pitch jump.
//
// v3.4: drift is slow, playing is fast. Every 1 s reading is compared with the one before.
// If the pitch moved more than 6 cents, the oscillator is being played, retuned or
// modulated: the loop stops correcting (the correction it learned stays on the jack).
// Only after the pitch has stayed put for 5 readings (5 s) does it correct again. If it
// settled on another note, the target moves along by whole semitones, so the loop holds
// the NEW note and only removes the drift that is left over.
//
// Modes:
//   Hold     - correct as above.
//   Free     - output = base only, the correction is not applied. The error is still logged,
//              so this is the "how much does it drift on its own" experiment.
//   Quantize - fast: 20 readings a second (50 ms gate). Every reading pulls the pitch toward
//              the nearest semitone. "speed" = how much of the way per reading, "amount" = how
//              far (100 % = exactly on the note, 50 % = halfway). This also works while MIDI
//              or the sequencer plays the V/oct output: the engine adds quantCorr() then.
#pragma once
#include <Arduino.h>

#include "freq.h"
#include "oscmon.h"
#include "vcotable.h"

namespace tuner {

enum class Mode : uint8_t { Free = 0, Hold = 1, Quantize = 2 };

struct State {
  Mode mode;
  float targetHz;    // 0 = not set yet
  float baseV;
  float corrV;       // correction (applied only in Hold)
  float outV;        // what is on the jack now
  float errCents;    // last error vs target (0 if no target)
  float gain;
  float maxCorrV;    // correction is clamped to +- this
  bool signal;       // last reading valid
  bool clamped;      // correction at its limit
  bool outOfRange;   // |error| > 100 cents: not integrated (re-patched? retuned?)
  bool noResponse;   // the loop moved the voltage but the pitch didn't follow: switched to
                     // Free with the correction back at 0 (V/oct cable on the other jack?)
  float qSpeed;      // quantizer: 0..1 of the way per reading (50 ms)
  float qAmount;     // quantizer: 0..1 of the error removed (1 = on the note)
  float qCorrV;      // quantizer correction now (volts)
  float response;    // last check: pitch change / voltage change (1.0 = perfect 1 V/oct, 0 = none)
  float lastHz;
  bool external;     // the V/oct output is played by MIDI, this loop only measures
  bool paused;       // tuner screen open on this input: output = base, no correcting
  bool settled;      // the pitch has stayed put for SETTLE_READINGS (5 s): only then is it drift
  uint8_t stillFor;  // how many readings in a row the pitch has stayed put (0..255)
  float offsetV;     // one-shot "recenter" offset, added to the jack in every mode (also MIDI/sequencer)
};

// One correction loop. A class, because there are two identical ones with their own data:
// every Tuner object has its own State and its own settings in NVS ("drift0", "drift1").
class Tuner {
 public:
  explicit Tuner(int channel) : ch_(channel) {}
  void begin();
  void update(const freq::Reading &r);  // call once per new reading
  void quickUpdate(const freq::Reading &r);  // every 50 ms reading: the quantizer
  // v3.34: the pitch wheel is moved. The quantizer would pull every bend back to the nearest note, so
  // it keeps the correction it has until the wheel is back in the middle.
  void bending() { bendMs_ = millis() | 1; }
  float quantCorr();                    // for the engine when MIDI/sequencer plays the jack
  void setQuant(float speed, float amount);
  // The key and scale the quantizer snaps to (both tuners share it). scale 0 = every semitone.
  static void setScale(int key, int scale);
  State state();

  void setMode(Mode m);
  void setTarget(float hz);  // 0 clears
  bool lockNow();            // target = last valid measurement
  void setBase(float volts);
  void setGain(float g);
  void setMaxCorr(float volts);
  void resetCorrection();
  // Recenter (encoder push on a V/oct page): measure once, shift the jack so the note that
  // sounds now is exactly on the nearest semitone, and keep that offset. Unlike Quantize it
  // does not keep adjusting, so you don't hear corrections while you play.
  // false = no signal. offsetVolts() is read by the engine (MIDI / sequencer on this jack).
  bool recenter(const freq::Reading &r);
  void resetOffset();
  void setOffset(float cents);  // v3.61 by hand. Saved when the knob has stopped turning
  float offsetVolts();
  // v3.28.4: whole octaves (1 V each) added to what MIDI or a sequencer plays on this jack. It belongs
  // to the oscillator that is plugged in, not to the patch, so it stays when another patch is loaded.
  int octave() const { return octave_; }
  void setOctave(int o);
  // v3.33: the MIDI note that is 0 V on this jack. At -5..+5 V each oscillator has its own (saved, C4
  // from the factory). At 0..10 V it is the "0 V note" of the patch, as it always was.
  int zeroNote() const;
  void setZeroNote(int n);
  static void setPatchZero(int n);  // the engine tells which note the patch has
  // The correction table (vcotable.h). linVolts() = what to add at this pitch voltage: 0 if there is no
  // table, if it is switched off, or if it was measured with another 0 V note, SW3 setting or jack.
  enum class Lin : uint8_t { None, NoFit, Off, On };
  Lin linState();
  float linVolts(float pitchV, bool evenIfOff = false);
  void setLin(bool on);
  void refresh();  // v3.59: the correction changed (thermalcal.h): give the jack its voltage again
  bool saveTable(const VcoTable &t);  // and switches it on
  void reapply();            // after SW3 changed: clamp base and rewrite the DAC
  bool consumeChanged();     // true once after any setting changed (for the log flags)

  // MIDI plays this V/oct output: stop writing the DAC and stop correcting (the learned
  // correction is kept, MIDI can add it to its own pitch). false = back to the loop.
  void setExternal(bool on);
  // Tuner screen: output only the base voltage while you turn the oscillator's knob, so the
  // loop doesn't fight you. resume(targetHz): continue, and if targetHz > 0 the new target
  // is that note with a fresh correction (you just tuned the oscillator to it at base).
  bool snapToNote();         // target = the nearest note (C, C#, ...) to what is measured now
  void pause();
  bool paused() const { return paused_; }  // read by the engine every tick, so without the lock
  void resume(float targetHz);
  // Octave trim guide: while paused, put exactly this voltage on the jack (NAN = base again).
  void setOverride(float volts);
  // v3.47 the multi-octave drift test: exactly this voltage, stronger than everything else (MIDI, the
  // tuner page, corrections). NAN = off. Nothing that is saved changes, so afterwards all is as before.
  // steady = false while the test plays other notes: the readings are not drift then.
  void hold(float volts, bool steady);
  // Oscillator monitor (oscmon.h): only listens. On/off and the limit are saved. limit = cents, 0 = no warning
  void setMonitor(bool on, float limit);
  void restartMonitor();
  OscMon monitor();

 private:
  void save();
  OscMon mon_;
  uint32_t offSaveMs_ = 0;  // the offset changed then, 0 = saved
  uint32_t monSaveMs_ = 0;  // when its settings changed, 0 = saved
  void apply();
  void settingChanged();
  float lin(float pitchV, bool evenIfOff) const;  // needs the Guard
  bool tableFits() const;
  volatile uint8_t zero_ = voctcode::ZERO_NOTE;
  VcoTable table_;
  bool linOn_ = false;
  volatile uint32_t bendMs_ = 0;  // when the wheel was last out of the middle
  int ch_;
  State s_{};
  bool changed_ = false;
  bool external_ = false;
  volatile bool paused_ = false;
  float override_ = NAN;
  float held_ = NAN;
  bool heldSteady_ = false;
  volatile int8_t octave_ = 0;
  float hist_[3] = {0, 0, 0};  // last 3 errors, for the median
  float prevCents_ = NAN;      // last reading, in cents from A4 (for the "moving" check)
  void notSettled();           // start the 5 s settle wait over
  uint32_t nHist_ = 0;
  uint32_t lastSaveMs_ = 0;
  int qNote_ = INT32_MIN;  // the semitone the quantizer pulls to (0 = A4), with hysteresis
  // Response check: where the correction and the error were when this check window began.
  void restartCheck();
  float chkCorr0_ = 0, chkErr0_ = 0;
  uint32_t chkN_ = 0;
};

constexpr int CHANNELS = 2;
extern Tuner tuners[CHANNELS];  // [0] = J26 -> J23, [1] = J28 -> J22

void begin();                   // begins both
void setBipolar(bool b);        // SW3 position (shared by both outputs), see voct.h

}  // namespace tuner
