// Keeps the oscillator on a target frequency by adding a correction to the V/oct output.
//
//   J23 = base + correction
//   error (cents) = 1200 * log2(measured / target)
//   every new 1 s reading:  correction -= gain * error / 1200   (1 V = 1 octave = 1200 cents)
//
// That is an integral controller: it keeps nudging until the error is zero, so the
// correction voltage in the log IS the oscillator's drift, in volts (x1200 = cents).
// gain 0.3 removes ~30 % of the remaining error per second: smooth, and stable even when
// the oscillator's real scaling is off by tens of percent.
//
// Modes:
//   Hold - correct as above.
//   Free - output = base only, the correction is not applied. The error is still logged,
//          so this is the "how much does it drift on its own" experiment.
#pragma once
#include <Arduino.h>

#include "freq.h"

namespace tuner {

enum class Mode : uint8_t { Free = 0, Hold = 1 };

struct State {
  Mode mode;
  float targetHz;    // 0 = not set yet
  float baseV;
  float corrV;       // applied correction (Hold), frozen value shown in Free
  float outV;        // what is on J23 now
  float errCents;    // last error vs target (0 if no target)
  float gain;
  float maxCorrV;    // correction is clamped to +- this
  bool signal;       // last reading valid
  bool clamped;      // correction at its limit
  bool outOfRange;   // |error| > 300 cents: not integrated (re-patched? retuned?)
  float lastHz;
};

void begin();
void update(const freq::Reading &r);  // call once per new reading
State state();

void setMode(Mode m);
void setTarget(float hz);       // 0 clears
bool lockNow();                 // target = last valid measurement
void setBase(float volts);
void setGain(float g);
void setMaxCorr(float volts);
void resetCorrection();
void setBipolar(bool b);       // SW3 position, see voct.h
bool consumeChanged();          // true once after any setting changed (for the log flags)

}  // namespace tuner
