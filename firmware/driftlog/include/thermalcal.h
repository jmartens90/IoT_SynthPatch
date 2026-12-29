// Keeps the thermal calibration of thermal.h on the module (v3.59): the table in use, the one before it, the
// settings, and the smoothed temperature. The validation test takes a copy when it starts and stays with that.
#pragma once
#include <Arduino.h>

#include "abtest.h"

namespace thermalcal {
struct Settings {
  bool play = false;      // also correct when you just play (MIDI, sequencers). Off until the test has proved it
  thermal::Options opt;   // for the test, and for playing
  float tauS = 60;
  bool turns = false;     // test: plain formula and exact calculation in turns
};
void begin();  // after LittleFS
Settings settings();
void set(const Settings &s);
void get(thermal::Cal &out);
bool hasOld();  // is there a table to go back to?
// "" = it is in use now, and the one before it was kept
std::string import(const char *csv, const char *name);
std::string restore();  // the one before. Again = back
std::string factory();  // the table of 28 December that is built in

void addTemp(bool ok, float c);  // from the control task, at every reading of the sensor
abtest::Climate climate(float rh);
void smoothing(float tauS);      // the test keeps its own while it runs, NAN = back to the setting
float playVolts(int osc, float pitchV);  // what to add at this pitch voltage (0 V = C4). 0 when it is off
}  // namespace thermalcal
