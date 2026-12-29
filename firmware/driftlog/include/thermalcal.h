// Keeps the thermal calibration of thermal.h on the module (v3.59): the table in use, the one before it, the
// settings, and the smoothed temperature. The validation test takes a copy when it starts and stays with that.
//
// v3.61: the adjustments (thermal::Adjust): scale trim, temperature coefficient and reference temperature per
// oscillator. They are apart from the table, and each table has its own. A change glides to the jack in a
// fraction of a second and is saved 5 seconds after the last one. Every change gets a line in a log.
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
// "" = it is in use now, and the one before it was kept. The adjustments begin at 0, because a new table has
// them in its numbers already. keep = they stay
std::string import(const char *csv, const char *name, bool keep = false);
std::string restore();  // the one before. Again = back
std::string factory();  // the table that is built in (thermal_table.h)

thermal::Adjust adjust();
// step = this is a change of its own, for "undo". Else everything within 5 seconds counts as one change
void setAdjust(const thermal::Adjust &a, const char *why, bool step = false);
thermal::Slope slope(int osc);  // the numbers that count now: of the table, or adjusted
bool canUndo();
void undoAdjust();  // as it was before the last change. Again = back
void frozen(thermal::Cal &out, float trim[thermal::OSCS]);  // table + adjustments of now, for a test
void poll();        // from the control task, every few ms
constexpr const char *LOG = "/thermal.log", *LOG_OLD = "/thermal.lo2";
constexpr const char *LOG_HEAD = "unix_time,utc,change,scale_trim_1,scale_trim_2,thermal_coeff_1,thermal_coeff_2,reference_temp_1,reference_temp_2,temp_c,calibration_id\n";

void addTemp(bool ok, float c);  // from the control task, at every reading of the sensor
abtest::Climate climate(float rh);
void smoothing(float tauS);      // the test keeps its own while it runs, NAN = back to the setting
float playVolts(int osc, float pitchV);  // what to add at this pitch voltage (0 V = C4). 0 when it is off
}  // namespace thermalcal
