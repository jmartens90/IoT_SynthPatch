// Front panel inputs: gate jacks, mute buttons, menu buttons SW12/SW13, encoder.
//
// The gates and buttons all come in through the 74HC165 shift-register chain on the analog
// board (24 bits). read() is called by the 1 kHz modulation task, so a gate is seen within 1 ms.
// Buttons are debounced here (a state must be stable for 15 ms); gates are not, so short
// trigger pulses are not lost.
#pragma once
#include <Arduino.h>

namespace panel {

struct State {
  uint8_t gates;   // bit n = GATE n+1 (J2+n) is high
  uint8_t mutes;   // bit n = mute button above CV n+1 is pressed (debounced)
  bool menu1;      // SW12 pressed (debounced) - TOP button, "Menu", hold = screen off
  bool menu2;      // SW13 pressed (debounced) - bottom button, "Back"
  bool encButton;  // encoder push (debounced)
};

void begin();
State read();               // reads the chain, ~50 us
int32_t encoderDetents();   // total clicks since boot (turn right = up)

}  // namespace panel
