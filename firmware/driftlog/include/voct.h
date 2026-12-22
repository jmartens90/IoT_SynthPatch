// All DAC outputs. Also parks the other DACs and LEDs at a safe state.
// V/oct outputs: the firmware talks about channel 0 (paired with audio in L, J26) and
// channel 1 (paired with in R, J28). Which jack each one is depends on the pairing below:
//   swapped (default since v3.1): ch 0 -> J22 (DAC8562 B), ch 1 -> J23 (DAC8562 A)
//   straight:                     ch 0 -> J23 (DAC8562 A), ch 1 -> J22 (DAC8562 B)
#pragma once
#include <Arduino.h>

namespace voct {

void begin();                  // init bus, DAC8562 (int. ref, gain 2), all CV outs 0 V, LEDs off
void setVolts(int ch, float volts);  // volts at the jack, uses the SW3 setting below
float volts(int ch);                 // last value written
void setBipolar(bool b);       // must match toggle switch SW3 (both outputs): true = -5..+5 V, false = 0..10 V
bool bipolar();
void setSwapped(bool s);       // V/oct pairing, saved in NVS
bool swapped();
const char *jack(int ch);      // "J22" or "J23" for V/oct channel 0/1
float minVolts();
float maxVolts();

// The 8 CV outputs J10..J17 (index 0..7). J10, J11, J14, J15 are 0..10 V, the others -5..+5 V.
constexpr bool CV_BIPOLAR[8] = {false, false, true, true, false, false, true, true};
void setCv(int i, float volts);  // clamped to the output's range; only sent if the code changed
float cvMin(int i);
float cvMax(int i);
// v3.17: a V/oct channel as an audio oscillator. Since 3.17.2 a timer interrupt (core 1 since 3.17.8) makes
// each sample (20,000 a second) and writes it straight to the DAC8562 (only while one is on).
// hz = frequency, amp = peak volts around the middle of the jack's range (0 V on -5..+5,
// 5 V on 0..10), shape = 0 sine, 1 triangle, 2 saw, 3 square. on = false gives the jack back
// to setVolts().
void oscSet(int ch, bool on, float hz, float amp, uint8_t shape);
void oscHalt();  // both off for good (until restart): used before a firmware update
bool oscOn(int ch);
float oscHz(int ch);    // frequency now, 0 = off or silent
uint32_t oscSkipped();
uint32_t oscLoad();     // % of core 1 the oscillator interrupt used in the last second
uint32_t oscRate();     // samples per second now (20000, or 10000 when it had to slow down)  // samples left out because the bus was busy (CV outs writing), since boot
constexpr uint32_t OSC_RATE = 20000;  // samples per second
// Mute LEDs DS4..DS11 (bit 0 = above CV1 ... bit 7 = above CV8)
void setLeds(uint8_t mask);

}  // namespace voct
