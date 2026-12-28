// The multi-octave drift test on the module (v3.47): see octdrift.h for what it measures.
// This part holds both V/oct jacks, keeps to the schedule and saves every sweep.
//
// Files: /multi/<unix time of the start>.oct on the flash: a head and then 288 bytes per sweep, written
// as soon as a sweep is ready. /multi/run exists while a test runs: after a power cut, a crash or a
// firmware update the test goes on by itself, and the next sweep is marked "after_restart".
//
// v3.48: the 88-note test (keydrift.h) runs here too. Its files are /multi/<start>.key, on the SD card when
// there is one (0.7 MB per day), else on the flash: a head, a record of 5 KB per sweep, and an end mark.
#pragma once
#include <Arduino.h>

#include <functional>
#include <vector>

#include "keydrift.h"
#include "octdrift.h"

namespace octdrift {

void begin();  // after LittleFS and the tuners
// From the control task, every few ms. True = the oscillators play (or just played) test notes, so
// the normal drift log must not see it as drift.
bool poll(bool climateOk, float tempC, float rh);

// These only ask: the control task does it a moment later. Any task may call them.
const char *start(const Plan &c);  // "" = ok, else why not
const char *tune();                  // both jacks at 0 V, to tune the oscillators to C4
void stop();
Status status();
bool active();  // tuning or running: the jacks are not free

struct Session {
  uint32_t id;
  bool keys;
};
std::vector<Session> sessions();  // oldest first
// The 88-note test, sweep by sweep. why = 0: runs or was cut off, 1 = finished, 2 = stopped
bool readKeys(uint32_t session, FileHead &head, uint32_t &why, const std::function<void(const keydrift::Sweep &)> &fn);
// The last complete sweep of it: fn gets it while nobody changes it. False = there is none
bool lastKeys(const std::function<void(const keydrift::Sweep &, const keydrift::Baseline &)> &fn);
bool read(uint32_t session, FileHead &head, const std::function<void(const Sweep &)> &fn);
bool erase(uint32_t session);  // not the one that runs

}  // namespace octdrift
