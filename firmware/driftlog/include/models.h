// The models of thermalmodels.h, on the module (v3.63): reads the tests from the SD card, calculates in a task of its
// own with the lowest priority, and keeps a profile per oscillator.
//
// Files: /profile/vco1.prf = in use for the comparisons, .bak = the one before that, .new = learned, and waiting for
// you to say yes. On the SD card, or on the flash without a card. Nothing here changes what you play.
#pragma once
#include <Arduino.h>

#include <functional>
#include <vector>

#include "adaptsim.h"
#include "predict.h"
#include "psram_alloc.h"
#include "thermalmodels.h"
#include "warmmodel.h"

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
struct Plans {  // v3.64 of one three-point test: what other plans would have done (adaptsim.h)
  uint32_t session = 0;  // 0 = there is none
  bool own[OSCS] = {}, warm[OSCS] = {};  // a profile fits; and it may be used for the warm-up here
  float check[OSCS][2] = {};             // RMS of (calculated - measured), of Current and Adaptive
  Cell cell[OSCS][adaptive::PERIODS][adaptsim::PLANS];
  adaptive::Table measured;              // and what was really measured
};
// v3.70 the cross-validation (predict.h): every test is once kept apart, and predicted by what the others teach
struct Cross {
  static constexpr int ALL = predict::SESSIONS;  // all tests together
  int n = 0;                                     // 0 = there is none
  struct One {
    uint32_t session = 0;
    const char *left = "";      // why it did not count. "" = it did
    bool scored = false;        // it is a three-point test: it was predicted too. The others were only learned from
    bool warm = false;          // it has the warm-up in it
    uint8_t interrupted = 0;    // restarts of the firmware in the middle
    bool pitchOnly = false;     // another table: only how C4 follows the temperature was used
    bool cut = false;           // the power was off in the middle: only the part before that counts
    startup::Info boot;
    bool own[OSCS] = {};        // a thermal profile fitted: that is used for "now"
    uint8_t kind[OSCS] = {};    // chosen without this test
    float x[OSCS] = {NAN, NAN}; // the first octave error
  } one[predict::SESSIONS];
  Cell notes[predict::SESSIONS + 1][OSCS][predict::STOPS][predict::CHECKS];
  Cell keys[predict::SESSIONS + 1][OSCS][predict::STOPS][predict::CHECKS];  // the 88 at the end
  float perC[OSCS] = {NAN, NAN};     // ct per degree of the room that was used. NAN = not known
  uint8_t perCFrom[OSCS] = {};       // 0 = only guessed from the warm-ups, 1 = from tests that were warm, 2 = the thermal profile
  float cost[OSCS][predict::KINDS];  // every kind on the tests that it did not see, RMS
  uint8_t best[OSCS] = {};           // the simplest good one, with all tests
  predict::Model model[predict::SESSIONS][OSCS];  // what predicted this test: for the CSV
};
struct Job {
  bool busy = false;
  char text[64] = "";              // what it does now, or how it ended
  uint32_t stackFree = 0;          // v3.72.2 bytes of its stack that the last job never used. Near 0 = almost a crash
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
const char *plan(uint32_t session);  // v3.64 calculates the plans
const char *cross(const std::vector<uint32_t> &tests, int kind = -1);  // v3.70. kind = only this predict::Kind, -1 = it chooses
void crossed(const std::function<void(const Cross &)> &fn);
bool crossCsv(const std::function<bool(const char *, int)> &fn);  // every note of every test
void plans(const std::function<void(const Plans &)> &fn);
bool planCsv(uint32_t session, const std::function<bool(const char *, int)> &fn);
void cancel();
Job job();
void table(const std::function<void(const Table &)> &fn);  // the last comparison, while nobody changes it
Stored stored(int o);
const char *fitsNow(const Profile &p, int o);  // with the calibration table that is used now. "" = yes
bool use(int o);                               // the new one, the one in use becomes the one before that.
                                               // Not when its warm-up comes from a single cold start
bool back(int o);                              // the one before that and the one in use change places
void forget(int o);                            // throws the new one away
std::string import(const char *text);          // becomes a new one. "" = ok
// v3.71 the warm-up models that the cross-validation learned (warmmodel.h). The same three places: /profile/warm1.prf, .bak
// and .new. "In use" means: the test that really plays a prediction takes it. What you play still does not change
struct WarmStored {
  bool have[3] = {};
  predict::Saved p[3];
};
// v3.72.2 a copy of the three, in the PSRAM. They are 2.7 KB together: as a normal local variable that is a third of the
// stack of a small task, and the cross-validation crashed on it. C++ lesson: a vector keeps its contents outside the
// stack and cleans them up by itself. The -> makes it read like a pointer: s->have[0]
class WarmCopy {
  std::vector<WarmStored, PsramAllocator<WarmStored>> v{1};
 public:
  WarmStored *operator->() { return v.data(); }
  const WarmStored *operator->() const { return v.data(); }
};
WarmCopy warmStored(int o);
const char *warmFits(const predict::Saved &s, int o);  // "" = it belongs to what is used now
bool warmUse(int o);
bool warmBack(int o);
void warmForget(int o);
bool warmName(int o, int slot, const char *name);
// For the test: of each oscillator the new one, and without that the one in use. "" = s is filled in
const char *warmToPlay(const abtest::Setup &now, predict::Saved s[OSCS]);
// That test has finished: how well did it do? Goes to the model with the same number, wherever that is
void warmPlayed(int o, const predict::Saved &played, uint32_t session, uint8_t stopMin, const predict::Check &c);
// Every line of the CSV, for one test. fn = false: stop
bool csv(uint32_t session, bool fresh, const std::function<bool(const char *, int)> &fn);
}  // namespace models
