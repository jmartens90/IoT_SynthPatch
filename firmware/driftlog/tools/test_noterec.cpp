// g++ -std=c++17 -Iinclude -I../synthpatch/lib/engine tools/test_noterec.cpp -o /tmp/t && /tmp/t
#include <cstdio>
#include <cstring>
#include <vector>

#include "../include/noterec.h"
#include "../include/patchio.h"
#include "../include/sequencer.h"

static int fails = 0;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); fails++; } } while (0)

struct Ev { double pos; bool on; uint8_t note, vel; };

struct Rig {
  TempoClock clk;
  NoteRec rec;
  patch::Settings s;
  patch::SeqTake take;
  uint32_t ms = 0;
  double doneAt = -1;
  Rig() { clk.setBpm(120); clk.resetPos(); clk.setRunning(true); }
  void step() { clk.tick(0.001f, ++ms, false); }
  // Runs until clock position `end`, playing the events on the way
  void run(const std::vector<Ev> &ev, double end) {
    size_t k = 0;
    while (clk.pos() < end) {
      step();
      while (k < ev.size() && clk.pos() >= ev[k].pos) {
        if (ev[k].on) rec.noteOn(ev[k].note, ev[k].vel, clk.pos());
        else rec.noteOff(ev[k].note, clk.pos());
        k++;
      }
      rec.tick(clk);
      if (doneAt < 0 && rec.takeDone(take)) doneAt = clk.pos();
    }
  }
};

int main() {
  {  // stopped clock: one bar of count, then 2 bars of 1/16
    Rig r;
    r.rec.arm(r.clk, 4, 2, patch::DIV_16TH);
    CHECK(r.rec.state() == NoteRec::State::Count);
    r.run({{10, true, 40, 100}, {12, false, 40, 0},      // during the count: not recorded
           {94, true, 60, 126}, {107, false, 60, 0},      // a bit early, held for two steps
           {121, true, 64, 60}, {123, false, 64, 0},      // step 5 (a bit late), short
           {200, true, 67, 1}, {500, false, 67, 0}}, 300);  // held past the end
    CHECK(r.take.steps == 32);
    CHECK(r.doneAt >= 288 && r.doneAt < 289);
    CHECK(r.take.note[0] == 60 && r.take.vel[0] == 14);
    CHECK(r.take.note[1] == 60 && r.take.vel[1] == patch::SEQ_TIE);
    CHECK(r.take.note[2] == 0 && r.take.note[4] == 64 && r.take.note[5] == 0);
    CHECK(r.take.note[17] == 67 && r.take.vel[17] == 1 && r.take.note[31] == 67 && r.take.vel[31] == patch::SEQ_TIE);
    CHECK(r.take.note[32] == 0);

    // into bank 3, through a patch file, and played back
    patch::putTake(r.s, 0, 2, r.take);
    CHECK(r.s.seqBank[0].bank == 2 && patch::bankSteps(r.s, 0, 2) == 32 && !patch::bankEmpty(r.s, 0, 2));
    patch::Settings t;
    patchio::fromText(t, patchio::toText(r.s));
    CHECK(!memcmp(&t.seqMore[0], &r.s.seqMore[0], sizeof(t.seqMore[0])));
    CHECK(patch::bankSteps(t, 0, 2) == 32);

    Sequencer q;
    auto c = patch::seqWith(t, 0, 2);
    auto m = patch::seqMoreOf(t, 0, 2);
    q.startAt(r.clk, r.rec.startTicks(), 6);
    int hits = 0, late = 0, tiedLow = 0;
    const double from = r.clk.pos();
    while (r.clk.pos() < from + 192) {
      r.step();
      q.tick(r.clk, c, nullptr, {}, 0, {}, &m);
      const int want = (int)((r.clk.pos() - 96) / 6) % 32;
      if (q.step() != want) late++;
      if (q.retrig()) hits++;
      if (q.step() >= 17 && q.step() < 31 && !q.gate()) tiedLow++;  // a held note never drops
    }
    CHECK(late == 0);
    CHECK(tiedLow == 0);
    CHECK(hits == 3);  // the held notes play once
  }
  {  // a running clock: the count begins at the next bar
    Rig r;
    r.run({}, 30);
    r.rec.arm(r.clk, 4, 1, 11);
    CHECK(r.rec.state() == NoteRec::State::Wait && r.rec.beat(r.clk) == 3);
    r.run({}, 100);
    CHECK(r.rec.state() == NoteRec::State::Count && r.rec.beat(r.clk) == 1);
    r.run({}, 200);
    CHECK(r.rec.state() == NoteRec::State::Record && r.rec.barNow(r.clk) == 1);
    CHECK(r.rec.inBeat(r.clk) >= 8 && r.rec.inBeat(r.clk) < 8.2);  // 200 = 8 beats and 8 ticks
    r.run({}, 300);
    CHECK(r.rec.state() == NoteRec::State::Idle && r.doneAt < 0);  // nothing played: nothing changes
  }
  {  // a second key while the first is down: the new one counts; stop early at a whole bar
    Rig r;
    r.rec.arm(r.clk, 4, 4, patch::DIV_16TH);
    r.run({{96, true, 50, 90}, {108, true, 52, 90}, {114, false, 50, 0}, {120, false, 52, 0}}, 185);
    r.rec.stop(r.clk);
    CHECK(r.rec.takeDone(r.take) && r.take.steps == 16);
    CHECK(r.take.note[1] == 50 && r.take.note[2] == 52 && r.take.note[3] == 52 && r.take.note[4] == 0);
  }
  {  // the first note much too early (almost 1/8): still step 1. Earlier than that is not recorded
    Rig r;
    r.rec.arm(r.clk, 4, 1, patch::DIV_16TH);
    r.run({{80, true, 40, 90}, {82, false, 40, 0}, {85, true, 60, 90}, {100, false, 60, 0}, {118, true, 62, 90}, {122, false, 62, 0}}, 200);
    CHECK(r.take.note[0] == 60 && r.take.note[4] == 62 && r.take.note[3] == 0);  // 118 is 2 ticks early: forward to 120
  }
  {  // a pickup note, then one on the beat: the one on the beat stays
    Rig r;
    r.rec.arm(r.clk, 4, 1, patch::DIV_16TH);
    r.run({{88, true, 55, 90}, {93, false, 55, 0}, {97, true, 60, 90}, {101, false, 60, 0}}, 200);
    CHECK(r.take.note[0] == 60);
  }
  {  // stop during the count = never mind
    Rig r;
    r.rec.arm(r.clk, 3, 2, patch::DIV_16TH);
    r.rec.stop(r.clk);
    CHECK(r.rec.state() == NoteRec::State::Idle && !r.rec.takeDone(r.take));
  }
  CHECK(patch::recBarsMax(4, patch::DIV_16TH) == 4 && patch::recBarsMax(4, 11) == 8 && patch::recBarsMax(3, 16) == 2);
  {  // the click: CV 8 when it is free, another jack when chosen, and it stays when a patch is loaded
    patch::Settings a, b;
    a.out[7].mode = patch::OutMode::Off;
    CHECK(patch::clickJack(a) == 7);
    a.out[7].mode = patch::OutMode::Lfo;
    CHECK(patch::clickJack(a) == -1);
    a.seqMore[0].click = 6;
    patch::copyPatchPart(a, b, true);
    CHECK(patch::clickJack(a) == 5);
    a.seqMore[0].click = patch::CLICK_OFF;
    CHECK(patch::clickJack(a) == -1);
  }
  {  // drawn steps of an old patch: every step its own note, as before
    patch::SeqCfg c{};
    c.steps = 2; c.div = patch::DIV_16TH; c.gateLen = 50;
    c.note[0] = c.note[1] = 60;
    patch::SeqMoreNow m;
    Rig r;
    Sequencer q;
    int hits = 0;
    while (r.clk.pos() < 47) { r.step(); q.tick(r.clk, c, nullptr, {}, 0, {}, &m); hits += q.retrig(); }
    CHECK(hits == 8 && q.vel() == 0);
  }
  printf(fails ? "%d FAILED\n" : "noterec: all passed\n", fails);
  return fails;
}
