// noiseout.h - audible noise on a jack that a Noise module plays (v3.46; in a file of its own since v3.65).
//
// The CVs change 1000 times a second. Noise for the ears needs much more, so the synth task (voct.cpp)
// asks render() for 20000 values a second while a jack plays noise.
#pragma once
#include "noise.h"

namespace noiseout {

void begin();  // before modengine::begin()
// out 0 / 1 = V/oct A / B, 2 = the CV jack. level and offset -1..+1. Level 0 = no noise there.
void set(int out, noise::Type type, float level, float offset);

}  // namespace noiseout
