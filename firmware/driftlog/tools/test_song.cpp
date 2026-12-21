// PC test for song.h + the sequencer's Song mode:
//   g++ -std=c++17 -Iinclude tools/test_song.cpp -o /tmp/ts && /tmp/ts
#include <cassert>
#include <cstdio>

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
  printf("all song tests passed\n");
}
