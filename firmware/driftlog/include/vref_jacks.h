// The reference voltage of the tuner on the real V/oct jacks (the rules are in vref.h). Safe to call from every task.
#pragma once
#include "vref.h"

namespace vref {
void begin();
void poll();  // from the control task: closed web page, forgotten, SW3 changed
State state();
const char *busy();                                 // "" = free, else who has the jacks
const char *set(int mask, int volts, Owner who);    // "" = done, else why not
void beat();
void leave(Owner who);
void take(Taker t);  // lets go first, and refuses until give()
void give(Taker t);
}  // namespace vref
