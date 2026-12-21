// V/oct output J23 (DAC8562 channel A). Also parks the other DACs and LEDs at a safe state.
#pragma once
#include <Arduino.h>

namespace voct {

void begin();                  // init bus, DAC8562 (int. ref, gain 2), all CV outs 0 V, LEDs off
void setVolts(float volts);    // volts at J23, uses the SW3 setting below
float volts();                 // last value written
void setBipolar(bool b);       // must match toggle switch SW3: true = -5..+5 V, false = 0..10 V
bool bipolar();
float minVolts();
float maxVolts();

}  // namespace voct
