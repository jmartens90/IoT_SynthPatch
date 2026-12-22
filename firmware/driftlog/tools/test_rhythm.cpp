// PC test for include/rhythm.h:  g++ -std=c++17 -Iinclude tools/test_rhythm.cpp && ./a.out
#include <cstdio>
#include <string>

#include "rhythm.h"

static int fails = 0;
#define CHECK(c, ...)            \
  if (!(c)) {                    \
    printf("FAIL: " __VA_ARGS__); \
    printf("\n");                \
    fails++;                     \
  }

static std::string pattern(int steps, int hits, int rot) {
  std::string s;
  for (int i = 0; i < steps; i++) s += rhythm::euclid(steps, hits, rot, i) ? 'x' : '.';
  return s;
}

int main() {
  // Euclid: the right number of hits, and the classic tresillo
  for (int n = 1; n <= 32; n++)
    for (int k = 0; k <= n; k++) {
      int c = 0;
      for (int i = 0; i < n; i++) c += rhythm::euclid(n, k, 0, i);
      CHECK(c == k, "euclid %d in %d gave %d hits", k, n, c);
    }
  CHECK(pattern(8, 3, 0) == "x..x..x.", "3 in 8 = %s", pattern(8, 3, 0).c_str());
  CHECK(pattern(8, 3, 1) == ".x..x..x", "3 in 8 rot 1 = %s", pattern(8, 3, 1).c_str());
  CHECK(pattern(4, 4, 0) == "xxxx", "4 in 4");
  CHECK(rhythm::euclid(16, 4, 0, 16) == rhythm::euclid(16, 4, 0, 0), "pattern repeats");
  // Drums: fill 0 = silent, fill 1 = every step with a weight, the kick of style 0 on the beats
  for (int v = 0; v < rhythm::VOICES; v++)
    for (int st = 0; st < 16; st++) CHECK(!rhythm::drumHit(v, 0.3f, 0.0f, st), "fill 0 plays");
  for (int st = 0; st < 16; st += 4) CHECK(rhythm::drumHit(0, 0, 0.3f, st), "kick on beat %d", st);
  CHECK(!rhythm::drumHit(0, 0, 0.3f, 1), "kick on step 1 at low fill");
  CHECK(rhythm::drumAccent(0, 0, 0), "accent on the downbeat");
  // the step player: gate high for the first half, ratchet 2 = two pulses, chance 0 = none
  {
    rhythm::StepPlayer p;
    CHECK(p.tick(5, 0.1f, true, 1, 1, 0.5f), "first half high");
    CHECK(!p.tick(5, 0.7f, true, 1, 1, 0.5f), "second half low");
    CHECK(p.tick(6, 0.6f, true, 1, 2, 0.5f), "ratchet 2: high at 0.6");
    CHECK(!p.tick(6, 0.8f, true, 1, 2, 0.5f), "ratchet 2: low at 0.8");
    CHECK(!p.tick(7, 0.1f, true, 0, 1, 0.5f), "chance 0 never plays");
  }
  // logic
  {
    rhythm::Logic l;
    using rhythm::Op;
    CHECK(l.tick(Op::And, true, true, 0, false, 0) && !l.tick(Op::And, true, false, 0, false, 0), "and");
    CHECK(l.tick(Op::Xor, true, false, 0, false, 0) && !l.tick(Op::Xor, true, true, 0, false, 0), "xor");
    rhythm::Logic t;
    bool a = t.tick(Op::Toggle, true, false, 0, false, 0);   // rise: on
    t.tick(Op::Toggle, false, false, 0, false, 0);
    bool b = t.tick(Op::Toggle, true, false, 0, false, 0);   // rise: off
    CHECK(a && !b, "flip-flop");
    rhythm::Logic c1, c2;
    bool x = c1.tick(Op::Bernoulli, true, false, 0.5f, false, 0.2f);
    bool y = c2.tick(Op::BernoulliInv, true, false, 0.5f, false, 0.2f);
    CHECK(x && !y, "chance: the two sides are opposite");
    CHECK(l.tick(Op::Compare, false, false, 0, true, 0), "compare");
  }
  printf(fails ? "%d FAILED\n" : "all rhythm tests passed\n", fails);
  return fails != 0;
}
