// PC test for the reference voltage of the tuner: g++ -std=c++17 -Iinclude tools/test_vref.cpp && ./a.out
#include "vref.h"

#include <cstdio>
#include <cstring>

using namespace vref;
static int bad = 0;
#define CHECK(x) \
  if (!(x)) printf("FAILED line %d: %s\n", __LINE__, #x), bad++
static bool near(float a, float b, float e) { return std::fabs(a - b) < e; }

int main() {
  // 0 V = C4: -3 V is C1, +4 V is C8
  CHECK(noteAt(60, -3) == 24 && noteAt(60, 4) == 108 && noteAt(36, 1) == 48);
  CHECK(near(hzOf(60), 261.6256f, 0.001f) && near(hzOf(24), 32.7032f, 0.001f) && near(hzOf(108), 4186.009f, 0.01f));
  CHECK(near(centsOff(hzOf(61), hzOf(60)), 100, 0.01f) && near(centsOff(hzOf(59), hzOf(60)), -100, 0.01f));
  CHECK(std::isnan(centsOff(0, 261)));

  Keeper k;
  CHECK(k.state().mask == 0);  // it starts with only listening
  CHECK(!*k.set(1, 0, Owner::Module, 1000, true) && k.state().holds(0) && !k.state().holds(1));
  CHECK(!*k.set(3, -3, Owner::Module, 1000, true) && k.state().mask == 3 && k.state().volts == -3);
  // What can't be done is refused, and changes nothing
  CHECK(*k.set(1, 5, Owner::Module, 1000, true) && *k.set(1, -4, Owner::Module, 1000, true) && *k.set(4, 0, Owner::Web, 1000, true));
  CHECK(k.state().mask == 3 && k.state().volts == -3);
  // Somebody else's tuner that closes doesn't let go, your own does
  k.leave(Owner::Web);
  CHECK(k.state().mask == 3);
  k.leave(Owner::Module);
  CHECK(!k.state().mask && !*k.state().why);
  // SW3 at 0..10 V
  CHECK(*k.set(2, -1, Owner::Web, 0, false) && !k.state().mask && !*k.set(2, 0, Owner::Web, 0, false));
  k.check(100, true);  // the switch was turned meanwhile
  CHECK(!k.state().mask && *k.state().why);
  // The web page: stays as long as it says so. Also when the clock goes round (after 49 days)
  const uint32_t t = 0xFFFFFFFFu - 5000;
  CHECK(!*k.set(2, 1, Owner::Web, t, true));
  k.beat(t + 10000);
  k.check(t + 20000, true);
  CHECK(k.state().mask == 2);
  k.check(t + 10000 + WEB_GONE_MS + 1, true);
  CHECK(!k.state().mask && strstr(k.state().why, "web page"));
  // On the module it doesn't need that, but not longer than an hour
  k.set(1, 1, Owner::Module, 0, true);
  k.check(FORGOTTEN_MS, true);
  CHECK(k.state().mask == 1);
  k.check(FORGOTTEN_MS + 1, true);
  CHECK(!k.state().mask);
  // A test or a calibration goes first, and keeps it until it is ready
  k.set(3, 2, Owner::Web, 0, true);
  k.take(CALIBRATION);
  CHECK(!k.state().mask && *k.state().why && *k.set(1, 0, Owner::Module, 0, true) && !k.state().mask);
  k.take(TEST);
  k.give(CALIBRATION);
  CHECK(*k.busy() && !*k.set(0, 0, Owner::Module, 0, true));
  k.give(TEST);
  CHECK(!*k.busy() && !*k.set(1, 0, Owner::Module, 0, true));
  printf(bad ? "%d checks failed\n" : "vref: all checks ok\n", bad);
  return bad != 0;
}
