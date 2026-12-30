// The models of thermalmodels.h, on the module (v3.63): reads the tests from the SD card, calculates in a task of its
// own with the lowest priority, and keeps a profile per oscillator.
//
// Files: /profile/vco1.prf = in use for the comparisons, .bak = the one before that, .new = learned, and waiting for
// you to say yes. On the SD card, or on the flash without a card. Nothing here changes what you play.
#pragma once
#include <Arduino.h>

#include <functional>
#include <vector>

#include "thermalmodels.h"

namespace models {
struct Cell {
  uint32_t n = 0;
  float rms = NAN, p95 = NAN, max = NAN, within5 = NAN;
};
struct Table {  // of one comparison
  uint32_t session = 0;            // 0 = there is none
  bool fresh = false;              // with the new profiles, not those in use
  bool own[OSCS] = {};             // false = no profile fits this test: only the coefficient of the calibration table
  float check[OSCS] = {NAN, NAN};  // RMS of (C calculated - C measured): how far the calculated ones can be trusted
  Cell cell[OSCS][PARTS][MODELS];
};
struct Job {
  bool busy = false;
  char text[64] = "";              // what it does now, or how it ended
  bool failed = false;
  bool haveKinds = false;          // of the last learning: model F, for each kind of profile
  int kinds = 0, chosen[OSCS] = {};
  Cell kind[OSCS][KINDS];
};
struct Stored {
  bool have[3] = {};               // in use, before that, new
  Profile p[3];
};
enum Slot { USED, BEFORE, FRESH };

void begin();  // after the SD card
// "" = ok, else why not. compare: fresh = with the new profiles. learn: check must be a test that is not in train
const char *compare(uint32_t session, bool fresh);
const char *learn(const std::vector<uint32_t> &train, uint32_t check);
void cancel();
Job job();
void table(const std::function<void(const Table &)> &fn);  // the last comparison, while nobody changes it
Stored stored(int o);
const char *fitsNow(const Profile &p, int o);  // with the calibration table that is used now. "" = yes
bool use(int o);                               // the new one, the one in use becomes the one before that
bool back(int o);                              // the one before that and the one in use change places
void forget(int o);                            // throws the new one away
std::string import(const char *text);          // becomes a new one. "" = ok
// Every line of the CSV, for one test. fn = false: stop
bool csv(uint32_t session, bool fresh, const std::function<bool(const char *, int)> &fn);
}  // namespace models
