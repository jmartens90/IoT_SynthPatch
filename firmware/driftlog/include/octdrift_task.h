// The multi-octave drift test on the module (v3.47): see octdrift.h for what it measures.
// This part holds both V/oct jacks, keeps to the schedule and saves every sweep.
//
// Files: /multi/<unix time of the start>.oct on the flash: a head and then 288 bytes per sweep, written
// as soon as a sweep is ready. /multi/run exists while a test runs: after a power cut, a crash or a
// firmware update the test goes on by itself, and the next sweep is marked "after_restart".
//
// v3.48: the 88-note test (keydrift.h) runs here too. Its files are /multi/<start>.key, on the SD card when
// there is one (0.7 MB per day), else on the flash: a head, a record of 5 KB per sweep, and an end mark.
//
// v3.59: and the thermal validation (abtest.h), in /multi/<start>.abt, in the same place. 12 KB per sweep.
#pragma once
#include <Arduino.h>

#include <functional>
#include <vector>

#include "abtest.h"
#include "adaptive.h"
#include "keydrift.h"
#include "octdrift.h"
#include "quickcal.h"
#include "warmmodel.h"
#include "warmup.h"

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
// v3.61 Quick Cal (quickcal.h). It uses the jacks and the tone meter too, so it lives here. stop() = cancel
const char *quickStart();  // measure. Again = measure once more
const char *quickApply();  // the suggested trims, and then it measures by itself what that did
quickcal::Live quickLive();
// v3.62 the warm-up test (warmup.h). stop() = stop it. Files: /multi/<start>.wrm, on the SD card or the flash.
// Armed: it begins by itself at the next power on. A restart of the firmware is no power on: then it stays armed.
const char *warmStart(const warmup::Config &c);
const char *warmArm(bool on, const warmup::Config &c);
warmup::Live warmLive();
std::vector<uint32_t> warmSessions();  // oldest first
// All readers: nothing filled in = only the head is read. enough() = true: stop reading, the rest is not needed (v3.69)
struct WarmReader {
  std::function<void(const warmup::Sweep &)> sweep;
  std::function<void(const warmup::Mark &)> mark;
  std::function<bool()> enough;
};
bool readWarm(uint32_t session, warmup::Head &head, const WarmReader &to);
// v3.64 the three-point test (adaptive.h), in the same way. Files: /multi/<start>.adp. One of the two can be armed
const char *adaptStart(const adaptive::Config &c);
const char *adaptArm(bool on, const adaptive::Config &c);
adaptive::Live adaptLive();
void adaptTable(const std::function<void(const adaptive::Table &)> &fn);  // the measured statistics, while nobody changes them
std::vector<uint32_t> adaptSessions();
struct AdaptReader {
  std::function<void(const adaptive::Sweep &)> sweep;
  std::function<void(const warmup::Mark &)> mark;
  std::function<bool()> enough;
  std::function<void(const predict::Record &)> played;  // v3.71 what it predicts with, before the first sweep
};
bool readAdapt(uint32_t session, adaptive::Head &head, const AdaptReader &to);
// v3.72.4 what is being measured right now? For the log of the audio input (caplog.h), only from the control task
struct Where {
  const char *phase = "", *what = "";  // "" = no test. what = raw, current ...
  uint32_t session = 0;
  int sweep = 0, key = -1;             // key -1 = between two sweeps
};
Where where();
bool active();  // tuning or running: the jacks are not free
bool longTest();  // v3.72 a drift, A/B, warm-up or three-point test: the screen stays dark for it

struct Session {
  uint32_t id;
  bool keys;  // all 88
  bool ab;    // v3.59 the thermal validation (then keys is true too)
};
std::vector<Session> sessions();  // oldest first
// The 88-note test, sweep by sweep. why = 0: runs or was cut off, 1 = finished, 2 = stopped
bool readKeys(uint32_t session, FileHead &head, uint32_t &why, const std::function<void(const keydrift::Sweep &)> &fn);
// The last complete sweep of it: fn gets it while nobody changes it. False = there is none
bool lastKeys(const std::function<void(const keydrift::Sweep &, const keydrift::Baseline &)> &fn);
// v3.59 the thermal validation. `mark` gets everything that is not a sweep or a check
struct AbReader {
  std::function<void(const abtest::Sweep &)> sweep;
  std::function<void(const abtest::Check &)> check;
  std::function<void(const abtest::Mark &)> mark;
  std::function<bool()> enough;
};
bool readAb(uint32_t session, abtest::Head &head, const AbReader &to);
abtest::Live abLive();
bool read(uint32_t session, FileHead &head, const std::function<void(const Sweep &)> &fn);
bool erase(uint32_t session);  // not the one that runs

}  // namespace octdrift
