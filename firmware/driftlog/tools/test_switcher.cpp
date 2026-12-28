// The rules that switch patches and banks (switcher.h)
#include <cstdio>

#include "switcher.h"

using namespace switcher;
static int checks = 0, wrong = 0;
#define CHECK(c) (checks++, (c) ? 0 : (wrong++, std::printf("line %d: %s\n", __LINE__, #c)))

static Watch watch(const Rule &r, float now = 0) {
  Watch w;
  w.set(r);
  w.tick(0, now, true);  // the first look only remembers how it is
  return w;
}

int main() {
  Rule gate;
  gate.source = Source::Trigger;
  {  // goes on: once per pulse, also when the gate was high at the start
    Watch w = watch(gate, 1);
    CHECK(!w.tick(1, 1, true) && !w.tick(2, 0, true) && w.tick(3, 1, true) && !w.tick(4, 1, true));
    CHECK(!w.tick(5, 0, true) && !w.tick(6, 1, false) && !w.tick(7, 1, true));  // not allowed: that one is gone
    w.set(gate);  // the same rule again changes nothing
    CHECK(!w.tick(8, 0, true) && w.tick(9, 1, true));
  }
  {
    Rule r = gate;
    r.when = When::GoesOff;
    Watch w = watch(r);
    CHECK(!w.tick(1, 1, true) && w.tick(2, 0, true) && !w.tick(3, 0, true));
  }
  {  // twice within half a second. Three quick ones = one time
    Rule r = gate;
    r.when = When::Twice;
    Watch w = watch(r);
    CHECK(!w.tick(100, 1, true) && !w.tick(200, 0, true) && w.tick(400, 1, true) && !w.tick(450, 0, true) && !w.tick(500, 1, true));
    CHECK(!w.tick(600, 0, true) && !w.tick(1200, 1, true) && !w.tick(1300, 0, true) && w.tick(1400, 1, true));
  }
  {  // held for 3 s: one time, not again until it was let go
    Rule r = gate;
    r.when = When::Held, r.n = 3;
    Watch w = watch(r);
    int n = 0;
    for (uint32_t t = 1; t < 10000; t++) n += w.tick(t, 1, true);
    CHECK(n == 1);
    w.tick(10000, 0, true);
    for (uint32_t t = 10001; t < 12900; t++) n += w.tick(t, 1, true);
    CHECK(n == 1);
    for (uint32_t t = 12900; t < 14000; t++) n += w.tick(t, 1, true);
    CHECK(n == 2);
    Watch h = watch(r, 1);  // already held when the rule was made
    for (uint32_t t = 1; t < 9000; t++) n += h.tick(t, 1, true);
    CHECK(n == 2);
  }
  {  // every 4th bar, and only the bars while it may count
    Rule r = gate;
    r.when = When::Every, r.n = 4;
    Watch w = watch(r);
    int n = 0;
    for (int bar = 1; bar <= 12; bar++) n += w.tick(bar * 10, 1, true), w.tick(bar * 10 + 5, 0, true);
    CHECK(n == 3);
    for (int bar = 1; bar <= 7; bar++) n += w.tick(500 + bar * 10, 1, bar > 3), w.tick(505 + bar * 10, 0, true);
    CHECK(n == 4);
  }
  {  // a voltage above 4 V, with some room so that it doesn't rattle
    Rule r;
    r.source = Source::CvOut, r.which = 4, r.level = 40;
    Watch w = watch(r);
    CHECK(!w.tick(1, 3.9f, true) && w.tick(2, 4.1f, true) && !w.tick(3, 3.9f, true) && !w.tick(4, 4.1f, true));
    CHECK(!w.tick(5, 3.7f, true) && w.tick(6, 4.1f, true));
    r.level = -20;
    Watch neg = watch(r, -5);
    CHECK(neg.tick(1, -1, true));
    r.source = Source::Control, r.level = 64;
    Watch cc = watch(r);
    CHECK(!cc.tick(1, 64, true) && cc.tick(2, 65, true) && !cc.tick(3, 62, true) && !cc.tick(4, 66, true));
  }
  {  // as text and back
    Rule r, b;
    r.source = Source::CvOut, r.which = 7, r.level = -35, r.when = When::Every, r.n = 64, r.only = 3, r.target = Target::Seq2, r.to = 9;
    CHECK(toText(r) == "2,7,-35,4,64,3,2,9" && fromText(toText(r), b) && b == r);
    CHECK(fromText(toText(Rule()), b) && b == Rule());
    for (const char *t : {"", "1", "1,2,3", "9,0,0,0,1,0,0,0", "1,0,0,0,0,0,0,0", "1,0,0,0,65,0,0,0", "1,200,0,0,1,0,0,0", "2,8,0,0,1,0,0,0",
                          "1,0,0,0,1,0,1,10", "1,0,0,0,1,0,0,34", "1,0,0,0,1,250,0,0", "a,b,c,d,e,f,g,h", "1;0;0;0;1;0;0;0"})
      CHECK(!fromText(t, b));
    CHECK(b == Rule());  // a wrong text leaves the rule alone
  }
  std::printf("switcher: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
