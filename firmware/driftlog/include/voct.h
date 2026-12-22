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
// v3.23: audio on a V/oct channel, for the drum samples. A task asks the render function for
// blocks of samples and a timer interrupt (core 1) plays them out of a ring buffer, AUDIO_RATE
// samples a second, straight to the DAC8562. Both sleep while nothing plays.
constexpr uint32_t AUDIO_RATE = 20000;
using AudioRender = bool (*)(float *a, float *b, int n);  // fills n samples (-1..+1) per channel; false = silence
void audioBegin(AudioRender fn);   // once, at start-up
void audioOn(int ch, bool on);     // true: the jack is for audio; false: back to setVolts()
bool audioIsOn(int ch);
void audioWake();                  // something starts to play: ask the render function again
bool audioPlaying();
uint32_t audioUnderruns();         // samples the task was too late for, since boot (should stay 0)
void audioHalt();                  // off until the restart: used before a firmware update
// Mute LEDs DS4..DS11 (bit 0 = above CV1 ... bit 7 = above CV8)
void setLeds(uint8_t mask);

}  // namespace voct
