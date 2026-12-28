// PC test: g++ -std=c++17 -Iinclude tools/test_drumseq.cpp -o /tmp/t && /tmp/t
#undef NDEBUG
#include "drumseq.h"

#include <cassert>
#include <cstdio>
#include <vector>

using patch::DrumSeqCfg;
using Rec = DrumSeq::Rec;

struct Rig {  // the clock + the sequencer, 1 ms at a time. 120 BPM: 1/16 = 125 ms, a bar = 2000 ms
  TempoClock clk;
  DrumSeq d;
  DrumSeqCfg c;
  uint32_t t = 0;
  uint8_t prev = 0;
  std::vector<int> played[8];  // when a lane went high
  Rig() { clk.setBpm(120); }
  void run(uint32_t until) {
    while (t < until) {
      t++;
      clk.tick(0.001f, t, false);
      uint8_t o = d.tick(clk, c);
      for (int l = 0; l < 8; l++)
        if ((o & ~prev) >> l & 1) played[l].push_back(t);
      prev = o;
    }
  }
  void hitAt(uint32_t ms, int lane) {
    run(ms);
    d.hit(lane, clk, c);
  }
  int count(int lane) {
    int n = 0;
    for (int s = 0; s < 64; s++) n += DrumSeq::get(c, lane, s);
    return n;
  }
};

int main() {
  {  // plays its steps, only when on
    Rig r;
    DrumSeq::put(r.c, 2, 4, true);
    r.run(1900);
    assert(r.played[2].empty());
    r.c.on = 1;
    r.run(6000);
    assert(r.played[2].size() == 2 && abs(r.played[2][0] - 2500) < 5 && abs(r.played[2][1] - 4500) < 5);
  }
  {  // empty pattern + 8 beats: starts on the downbeat, quantized, 32 steps, stops by itself
    Rig r;
    r.c.recBeats = 8;
    r.run(700);
    r.d.toggleRecord(r.clk, r.c);
    r.hitAt(1000, 1);  // still counting in: not recorded
    assert(r.d.state() == Rec::Armed && r.d.beats(r.clk) == 2);
    r.hitAt(1960, 0);  // 40 ms early = the downbeat
    r.run(2010);
    assert(r.d.state() == Rec::Recording && r.c.steps == 32 && r.c.on);
    r.hitAt(2530, 1);   // 30 ms late, step 4
    r.hitAt(3090, 2);   // 35 ms early for step 9 (3125)
    r.run(5990);
    assert(r.d.state() == Rec::Recording);
    r.run(6010);
    assert(r.d.state() == Rec::Idle && r.d.takeDone() && !r.d.takeDone());
    assert(DrumSeq::get(r.c, 0, 0) && DrumSeq::get(r.c, 1, 4) && DrumSeq::get(r.c, 2, 9));
    assert(r.count(0) == 1 && r.count(1) == 1 && r.count(2) == 1);
    r.run(9900);
    // what you played is not played again at once, only from the next round (4 s later)
    assert(r.played[0].size() == 1 && abs(r.played[0][0] - 6000) < 5);
    assert(r.played[1].size() == 1 && abs(r.played[1][0] - 6500) < 5);
    assert(r.played[2].size() == 1 && abs(r.played[2][0] - 7125) < 5);
  }
  {  // until you stop: the length becomes whole bars, also when you stop a bit early or late
    for (int stop : {5800, 6200}) {
      Rig r;
      r.c.recBeats = 0;
      r.run(100);
      r.d.toggleRecord(r.clk, r.c);
      r.hitAt(2010, 0);
      r.hitAt(4010, 3);
      r.run(stop);
      r.d.toggleRecord(r.clk, r.c);
      assert(r.d.state() == Rec::Idle && r.c.steps == 32);
      assert(DrumSeq::get(r.c, 0, 0) && DrumSeq::get(r.c, 3, 16));
    }
  }
  {  // overdub: the old hits stay, the length too. It keeps playing meanwhile
    Rig r;
    r.c.on = 1;
    r.c.recBeats = 4;
    DrumSeq::put(r.c, 0, 0, true);
    r.run(500);
    r.d.toggleRecord(r.clk, r.c);
    r.hitAt(2500, 1);
    r.run(4100);
    assert(r.d.state() == Rec::Idle && r.c.steps == 16 && r.count(0) == 1 && DrumSeq::get(r.c, 1, 4));
    assert(r.played[0].size() == 3 && r.played[1].empty());  // 0 s, 2 s, 4 s
    // start a new pattern, but play nothing: the old one comes back
    r.c.recNew = 1;
    r.d.toggleRecord(r.clk, r.c);
    r.run(6500);
    assert(r.d.state() == Rec::Recording && r.count(0) == 0);
    r.d.toggleRecord(r.clk, r.c);
    assert(r.count(0) == 1 && r.count(1) == 1 && !r.d.takeDone() == false);
    // ... and with a hit it replaces it
    r.d.toggleRecord(r.clk, r.c);
    r.hitAt(8020, 5);
    r.run(10100);
    assert(r.count(0) == 0 && r.count(5) == 1 && r.c.steps == 16);
  }
  {  // press again while it counts in = cancel. A clock reset while armed = the downbeat
    Rig r;
    r.run(300);
    r.d.toggleRecord(r.clk, r.c);
    r.d.toggleRecord(r.clk, r.c);
    assert(r.d.state() == Rec::Idle);
    r.d.toggleRecord(r.clk, r.c);
    r.clk.resetPos();
    r.run(302);
    assert(r.d.state() == Rec::Recording);
    r.hitAt(400, 0);
    r.clk.resetPos();
    r.run(402);
    assert(r.d.state() == Rec::Idle && r.count(0) == 1);
  }
  {  // longer than 4 bars: it wraps around and adds
    Rig r;
    r.c.recBeats = 0;
    r.run(1);
    r.d.toggleRecord(r.clk, r.c);
    r.hitAt(2000 + 8000 + 500, 4);
    r.d.toggleRecord(r.clk, r.c);
    assert(r.c.steps == 64 && DrumSeq::get(r.c, 4, 4));
  }
  {  // v3.26: patterns, and a bar of 3 beats
    patch::Settings s;
    assert(patch::patEmpty(s, 0) && patch::patStep(s, 0, 1) == 0);
    s.drum.hit[0][0] = 1;
    patch::patHits(s, 3)[2][1] = 4;
    patch::patSteps(s, 3) = 32;
    assert(patch::patStep(s, 0, 1) == 3 && patch::patStep(s, 3, 1) == 0 && patch::patStep(s, 0, -1) == 3);
    DrumSeqCfg d = patch::drumWith(s, 3);
    assert(d.steps == 32 && DrumSeq::get(d, 2, 10) && !DrumSeq::get(d, 0, 0));
    Rig r;
    r.d.setBar(3);
    r.c.recBeats = 3;
    r.run(100);
    r.d.toggleRecord(r.clk, r.c);
    r.hitAt(1510, 0);  // the second bar of 3/4 starts at 1500 ms
    assert(r.d.state() == Rec::Recording && r.c.steps == 12);
  }
  printf("all drumseq tests passed\n");
}
