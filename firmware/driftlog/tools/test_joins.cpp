// Test for joins.h: more than one cable into a trigger input.
#undef NDEBUG
#include <cassert>
#include <cstdio>

#include "patchio.h"

using namespace patch;
using namespace joins;

int main() {
  static Settings s;
  // every input has the name of a setting that exists, and that is the same byte
  for (int i = 0; i < IN_COUNT; i++) {
    s.defaults();
    assert(inOf(keyOf(i)) == i);
    setFirst(s, i, 3);
    assert(patchio::set(s, keyOf(i), "0"));
    assert(setting(s, i) == 0);
  }
  assert(inOf("out1.mode") == -1);

  // saved with the patch, and gone in a new one
  s.defaults();
  for (auto &p : s.pads) p.trigger = TRIG_NONE;
  s.out[2].mode = OutMode::Envelope;
  s.out[2].trigger = 0;
  s.join[0] = {IN_TRIG + 2 + 1, 5};
  s.join[1] = {IN_TRIG + 2 + 1, TRIG_CLOCK};
  static Settings r;
  assert(patchio::fromText(r, patchio::toText(s)) > 100 && r.join[0].src == 5 && r.join[1].src == TRIG_CLOCK && r.join[1].to == 3);
  assert(patchio::toJson(s, true).find("\"joins\":\"0305030b\"") != std::string::npos);
  assert(patchio::set(r, "joins", "") && !r.join[0].to);
  assert(patchio::set(r, "joins", "ffffffffff"));  // nonsense from outside goes
  tidy(r);
  for (auto &j : r.join) assert(!j.to);

  // the first cable goes out: the next one takes its place. Module off: all go
  s.out[2].trigger = TRIG_NONE;
  assert(tidy(s) && s.out[2].trigger == 5 && !s.join[0].to && s.join[1].to && !tidy(s));
  s.join[5] = {IN_TRIG + 2 + 1, 5};  // twice the same cable
  assert(tidy(s) && !s.join[5].to);
  s.out[2].mode = OutMode::Off;
  assert(tidy(s) && !s.join[1].to);
  s.port[1].retrig = 0;  // restart counts from 1
  s.join[0] = {IN_RETRIG + 1 + 1, 7};
  s.out[1].mode = OutMode::Envelope;
  assert(tidy(s) && s.port[1].retrig == 8);
  s.join[0] = {IN_CLOCK + 1, TRIG_SEQ};  // the clock only takes gate jacks
  assert(tidy(s) && s.gatein.clock == 0);

  // while it runs
  Settings &c = r;
  c.defaults();
  c.out[0].mode = OutMode::Envelope;
  c.join[0] = {IN_TRIG + 1, 1};
  c.join[1] = {IN_SEQ + 2 + 1, 1};
  bool on[TRIG_COUNT] = {}, again[TRIG_COUNT] = {};
  static Inputs in;
  int starts = 0, resets = 0;
  bool was = false, level = false;
  uint8_t vel = 0;
  auto tick = [&](bool a, bool b) {  // a = the first cable (source 0), b = the second (source 1)
    on[0] = a, on[1] = b;
    in.scan(c, [&](uint8_t src, int) { return on[src]; }, again);
    bool ag = false;
    vel = 0;
    const bool t = in.module(IN_TRIG, a, ag, vel);
    if ((t && !level) || (t && ag)) starts++;
    level = t;
    const bool e = in.edges(IN_SEQ + 2, a);
    if (e && !was) resets++;
    was = e;
  };
  tick(0, 0);
  tick(1, 0), tick(1, 0);
  assert(starts == 1 && resets == 1 && vel == 0);
  tick(1, 1), tick(1, 1), tick(1, 1);  // the second one comes while the first is held: it starts again
  assert(starts == 2 && resets == 2 && vel == 1);
  tick(0, 1), tick(0, 1);              // the first goes off: still on, nothing new
  assert(level && starts == 2 && resets == 2);
  tick(1, 1), tick(1, 1), tick(1, 1);
  assert(starts == 3 && resets == 3 && vel == 0);
  tick(0, 0), tick(0, 0);
  assert(!level && !was);
  tick(1, 1), tick(1, 1), tick(1, 1);  // both together are one
  assert(starts == 4 && resets == 4);
  tick(0, 0), tick(0, 0);
  tick(1, 0), tick(0, 1), tick(0, 0), tick(0, 0);  // two short ones right after each other: both count
  assert(starts == 6 && resets == 6 && !level && !was);
  // an input without extra cables is not touched
  assert(in.high(IN_B, true) && !in.high(IN_B, false) && in.edges(IN_PAD, true) && in.edges(IN_PAD, true) && !in.edges(IN_PAD, false));
  printf("joins ok\n");
}
