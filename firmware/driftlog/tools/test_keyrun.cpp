// Plays the built-in patch "Key Runner" on a PC: does it stop without a key, and start at step 1 with one?
//   g++ -std=c++17 -Iinclude -I../synthpatch/lib/engine tools/test_keyrun.cpp -o t && ./t
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "patchio.h"
#include "presets.h"
#include "sequencer.h"

int main() {
  static patch::Settings s;
  s.defaults();
  const char *text = nullptr;
  for (const auto &p : presets::LIST)
    if (!strcmp(p.name, "Key Runner")) text = p.text;
  assert(text);
  patchio::applyControls(s, text);
  assert(s.seqPort[0].run == patch::TRIG_MIDI_ANY && !s.seqPort[0].cont);

  const patch::SeqCfg steps = patch::seqWith(s, 0, 0);
  const auto more = patch::seqMoreOf(s, 0, 0);
  TempoClock clk;
  clk.setBpm(s.clock.bpm);
  Sequencer q;
  int ms = 0, keys = 0, played = 0, firstStep = -1;
  bool hit = false;
  auto run = [&](int forMs) {  // counts the notes, remembers which step came first
    played = 0;
    firstStep = -1;
    for (int end = ms + forMs; ms < end; ms++) {
      clk.tick(0.001f, ms + 1, false);
      Sequencer::Inputs in;
      in.patched = true;
      in.run = Sequencer::keyRun(keys > 0, hit, s.seqPort[0].cont);
      hit = false;
      q.tick(clk, steps, nullptr, s.play, 0, in, &more);
      if (q.retrig()) {
        if (!played++) firstStep = q.step();
      }
      assert(keys > 0 || !q.gate());  // without a key never a gate, so the envelopes stay closed
    }
  };
  auto press = [&] { keys++, hit = true; };

  run(3000);
  assert(played == 0);  // loaded, no key: silent
  press();
  run(1000);
  assert(firstStep == 0 && played > 3);
  keys--;
  run(1000);
  assert(played == 0);
  press();
  run(777);
  assert(firstStep == 0);
  press();  // the next key while the first is still down: also from step 1
  run(500);
  assert(firstStep == 0);
  keys--;  // one of the two up: goes on
  run(1000);
  assert(played > 3 && firstStep != 0);
  keys--;
  run(1000);
  assert(played == 0);
  printf("keyrun ok\n");
}
