#include "vref_jacks.h"

#include <Arduino.h>

#include "modengine.h"
#include "tuner.h"
#include "voct.h"

namespace vref {
static SemaphoreHandle_t mtx;
static Keeper keeper;
static State out;  // what the jacks do now

struct Lock {
  Lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mtx); }
};

// Makes the jacks follow the keeper. The order matters: first the engine stops writing to a jack, then it gets the
// reference. And back: first the drift loop has its own voltage again, then the engine plays on.
static void apply() {
  const State &want = keeper.state();
  if (want.mask == out.mask && want.volts == out.volts) return out = want, void();
  if (want.mask & ~out.mask) {
    modengine::setRefHold(want.mask | out.mask);
    delay(5);  // the engine finishes the tick it is in
  }
  for (int o = 0; o < 2; o++)
    if (want.holds(o) || out.holds(o)) tuner::tuners[o].hold(want.holds(o) ? (float)want.volts : NAN, false);
  modengine::setRefHold(want.mask);
  out = want;
}

void begin() { mtx = xSemaphoreCreateMutex(); }
void poll() {
  Lock lk;
  keeper.check(millis(), voct::bipolar());
  apply();
}
State state() {
  Lock lk;
  return keeper.state();
}
const char *busy() {
  Lock lk;
  return keeper.busy();
}
const char *set(int mask, int volts, Owner who) {
  Lock lk;
  const char *no = keeper.set(mask, volts, who, millis(), voct::bipolar());
  apply();
  return no;
}
void beat() {
  Lock lk;
  keeper.beat(millis());
}
void leave(Owner who) {
  Lock lk;
  keeper.leave(who);
  apply();
}
void take(Taker t) {
  Lock lk;
  keeper.take(t);
  apply();
}
void give(Taker t) {
  Lock lk;
  keeper.give(t);
}
}  // namespace vref
