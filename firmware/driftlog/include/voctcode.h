// voctcode.h - v3.32: from volts at a V/oct jack to the 16-bit code for its DAC, and whether that
// code had to be limited. Plain C++ (no Arduino code), tested with tools/test_vcosweep.cpp.
//
// Why: the DAC has codes 0..65535 for 0..10 V. +5 V (or 10 V) needs code 65536 on a perfect board,
// and more on a board whose calibration line is a little steeper. The code is then cut off at
// 65535, so the voltage is too low and a note there is flat. That is the DAC's fault and not the
// oscillator's, so a measurement has to know about it.
//
// The analogue side can run out too, close to its supply. No code can show that. That is why the
// last MARGIN volts at both ends are left out of every calculation as well.
#pragma once
#include <cmath>
#include <cstdint>

namespace voctcode {

constexpr float MARGIN = 0.050f;  // volts at both ends that are measured, but not used (default)
constexpr int ZERO_NOTE = 60;     // v3.33: C4 = 0 V at -5..+5 V: the 88 keys then need -3.25 .. +4 V

constexpr float minVolts(bool bipolar) { return bipolar ? -5.0f : 0.0f; }
constexpr float maxVolts(bool bipolar) { return bipolar ? 5.0f : 10.0f; }

struct Code {
  int32_t wanted = 0;  // the code this voltage needs, BEFORE it is limited: may be < 0 or > 65535
  uint16_t code() const { return (uint16_t)(wanted < 0 ? 0 : wanted > 65535 ? 65535 : wanted); }
  int clip() const { return wanted < 0 ? -1 : wanted > 65535 ? 1 : 0; }  // -1 = low end, +1 = high end
};

// code = a * V + b on the 0..10 V scale (a, b = the calibration of the jack).
// With SW3 at -5..+5 V the board subtracts 5 V after the DAC.
inline Code toCode(float a, float b, bool bipolar, float volts) {
  Code c;
  c.wanted = (int32_t)std::lround(a * (bipolar ? volts + 5.0f : volts) + b);
  return c;
}
// The voltage at the jack for a code: the other way round
inline float toVolts(float a, float b, bool bipolar, float code) { return (code - b) / a - (bipolar ? 5.0f : 0.0f); }

// Too close to an end of the range to trust? (0.1 mV of room for rounding)
inline bool nearLimit(float volts, float minV, float maxV, float margin = MARGIN) {
  return volts < minV + margin - 0.0001f || volts > maxV - margin + 0.0001f;
}
// Where to tune an oscillator and take the reference: 0 V, unless that is an end of the range
constexpr float tuneVolts(bool bipolar) { return bipolar ? 0.0f : 1.0f; }

}  // namespace voctcode
