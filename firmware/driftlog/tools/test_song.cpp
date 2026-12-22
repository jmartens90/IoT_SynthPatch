// PC test for song.h + the sequencer's Song mode:
//   g++ -std=c++17 -Iinclude tools/test_song.cpp -o /tmp/ts && /tmp/ts
#include <cassert>
#include <cstdio>

#include "bach.h"
#include "sequencer.h"
#include "song.h"

int main() {
  // A 1/16 song, 2 voices. Voice 1: C3 held for 4 steps, rest, E3 E3 (two new notes).
  Song s;
  s.steps = 8;
  s.div = 14;  // 1/16 = 6 ticks
  s.voices = 2;
  uint8_t a[8] = {48, 128 + 48, 128 + 48, 128 + 48, 0, 52, 52, 0};
  uint8_t b[8] = {43, 0, 0, 0, 43, 0, 0, 0};
  for (int i = 0; i < 8; i++) s.v[0][i] = a[i], s.v[1][i] = b[i];
  // text round trip
  Song t;
  assert(t.fromText(s.toText()));
  assert(t.steps == 8 && t.div == 14 && t.voices == 2 && t.v[0][1] == 176 && t.v[1][4] == 43);
  Song bad;
  assert(!bad.fromText("hello"));
  printf("text ok: %s", s.toText().c_str());

  // play it: 120 BPM, 1/16 = 125 ms
  patch::SeqCfg c{8, 11, 50, 1, {}};
  TempoClock clk;
  clk.setBpm(120);
  Sequencer q;
  int retrig1 = 0, retrig2 = 0, gateMs1 = 0, gateDuringTie = 1;
  for (int ms = 0; ms < 990; ms++) {  // just under 1 s = 8 steps (at 1000 ms it loops)
    clk.tick(0.001f, ms + 1, false);
    q.tick(clk, c, &t);
    retrig1 += q.retrig(0);
    retrig2 += q.retrig(1);
    gateMs1 += q.gate(0);
    if (q.step() >= 0 && q.step() < 3 && !q.gate(0)) gateDuringTie = 0;  // C3 must stay high steps 0..2
  }
  printf("retrig v1 %d (want 3), v2 %d (want 2), v1 gate %d ms, gate held through ties %d\n", retrig1, retrig2,
         gateMs1, gateDuringTie);
  fflush(stdout);
  assert(retrig1 == 3 && retrig2 == 2 && gateDuringTie == 1);
  // C3: 3 full steps + 50 % = 437 ms, E3 2 x 62 ms -> ~560 ms
  assert(gateMs1 > 520 && gateMs1 < 600);
  // no song loaded: silent
  q.tick(clk, c, nullptr);
  assert(!q.gate(0) && !q.gate(1));
  // v3.26 the inputs. 120 BPM, steps of 1/16 = 125 ms; `at(ms)` runs up to ms and gives the step
  auto rig = [&](bool cont, auto body) {
    TempoClock ck;
    ck.setBpm(120);
    Sequencer s;
    patch::SeqCfg sc{8, 11, 50, 0, {}};
    sc.div = 14;
    for (auto &n : sc.note) n = 40;
    Sequencer::Inputs in;
    in.patched = true;
    in.cont = cont;
    in.run = false;
    int ms = 0;
    auto at = [&](int until) {
      for (; ms < until; ms++) {
        ck.tick(0.001f, ms + 1, false);
        s.tick(ck, sc, nullptr, {}, 0, in);
      }
      return s.step();
    };
    body(in, at, s);
  };
  rig(false, [](auto &in, auto at, Sequencer &s) {  // start = from step 1
    at(1010);
    assert(!s.gate());  // stands still while run is low
    in.run = true;
    at(1015);
    assert(s.step() == 0 && s.gate());  // a start just after the beat plays at once
    assert(at(1255) == 2);
    in.run = false;
    at(2000);
    assert(!s.gate());
    in.run = true;
    assert(at(2130) == 1);  // 2000 = step 1 again, 2125 = step 2
  });
  rig(true, [](auto &in, auto at, Sequencer &) {  // start = continue
    in.run = true;
    at(1);
    assert(at(255) == 2);
    in.run = false;
    assert(at(990) == 2);
    in.run = true;
    assert(at(1005) == 3);
    in.reverse = true;
    assert(at(1130) == 2 && at(1255) == 1 && at(1380) == 0 && at(1505) == 7);
    in.reset = true;  // in reverse a reset goes to the last step
    in.reverse = false;
    assert(at(1510) == 0);
    in.reset = false;
    assert(at(1630) == 1);
  });
  // v3.31 the built-in Bach: held steps belong to a note, both voices start and end where they should
  for (int k = 0; k < 2; k++) {
    int notes = 0;
    for (int i = 0; i < bach::STEPS; i++) {
      const uint8_t x = bach::V[k][i];
      notes += Song::isNew(x);
      assert(x != Song::TIE && !(x && (Song::noteOf(x) < 36 || Song::noteOf(x) > 84)));  // C2..C6 = 0..4 V
      if (Song::isTie(x)) assert(i && Song::noteOf(bach::V[k][i - 1]) == Song::noteOf(x));
    }
    printf("bach voice %d: %d notes\n", k + 1, notes);
    assert(notes == (k ? 217 : 238));
  }
  assert(bach::V[0][0] == 0 && bach::V[0][2] == 60 && bach::V[1][16] == 0 && bach::V[1][18] == 48);
  assert(Song::noteOf(bach::V[0][bach::STEPS - 1]) == 72 && Song::noteOf(bach::V[1][bach::STEPS - 1]) == 36);
  printf("all song tests passed\n");
}
