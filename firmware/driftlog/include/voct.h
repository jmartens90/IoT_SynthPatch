// V/oct outputs: channel 0 = J23 (DAC8562 A), channel 1 = J22 (DAC8562 B). Also parks the other DACs and LEDs at a safe state.
#pragma once
#include <Arduino.h>

namespace voct {

void begin();                  // init bus, DAC8562 (int. ref, gain 2), all CV outs 0 V, LEDs off
void setVolts(int ch, float volts);  // volts at the jack, uses the SW3 setting below
float volts(int ch);                 // last value written
void setBipolar(bool b);       // must match toggle switch SW3 (both outputs): true = -5..+5 V, false = 0..10 V
bool bipolar();
float minVolts();
float maxVolts();

}  // namespace voct
