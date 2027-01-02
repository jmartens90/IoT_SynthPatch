// Frequency counter on both PCM1808 audio inputs at once (channel 0 = J26 left, 1 = J28 right).
//
// How it measures: the ESP makes the I2S clocks (48 kHz), every sample of the chosen channel
// goes through a DC blocker, and each rising zero crossing (with hysteresis, so noise does
// not count) gets a time stamp with sub-sample precision (linear interpolation).
// Over a gate of ~1 s: frequency = (crossings - 1) / (time of last - time of first).
// The last crossing of one gate is the first of the next, so no period is ever lost.
// Resolution at 1 s is far below 0.01 cent; the reference is the ESP's 40 MHz crystal
// (+-10..20 ppm = +-0.02..0.035 cent, and it drifts with temperature a little too).
#pragma once
#include <Arduino.h>

#include "rxhealth.h"
#include "tonemeter.h"

namespace freq {

constexpr uint32_t SAMPLE_RATE = 48000;

struct Reading {
  bool valid;      // enough clean crossings and enough level
  float hz;
  float vpp;       // peak-to-peak at the jack (volts, nominal scale)
  float dbfs;      // peak level relative to ADC full scale
  uint32_t seq;    // increments every gate, so callers can see a new reading
};

constexpr int CHANNELS = 2;

bool begin();
Reading latest(int ch);        // 0 = J26 (left), 1 = J28 (right), new every 1 s
Reading latestFast(int ch);    // same, but a new reading every 0.25 s (for the tuner screen)
Reading latestQuick(int ch);   // every 50 ms, for the pitch quantizer (needs >= ~40 Hz)
void setFrontEndGain(float g); // analog front-end gain: 1.0 or 0.27 (jumper J25/J27)
float frontEndGain();
// v3.72.3 does every sample arrive? (rxhealth.h)
rxhealth::Report health();
bool nextProblem(rxhealth::Event &e);  // v3.72.4 for the log (caplog.h): false = nothing new
uint32_t stackFree();  // bytes of its stack that the capture task never used

// v3.48 the tone meter (tonemeter.h): measures one expected note very precisely, for the 88-note test.
// toneStart() begins again around hz; tonePoints() hands over what came in since the last call.
void toneStart(int ch, double hz);
void toneStop();  // both
int tonePoints(int ch, tonemeter::Point *out, int max);

}  // namespace freq
