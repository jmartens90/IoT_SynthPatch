// sequencer.h - a step sequencer for the V/oct outputs (and CV outputs / envelopes).
//
// Two sources (SeqCfg::source):
//   16 steps - the little editor in the menu / web page. Each step is a MIDI note, or a rest (0).
//   Song     - a long sequence, e.g. imported from a MIDI file (song.h): up to 2048 steps,
//              2 voices, with ties (held notes).
// The clock moves it one step every `div` ticks. On a new note the gate goes high for gateLen
// of the step and a "retrigger" is given, so an envelope on a CV output with Gate =
// "Sequencer" fires on every note, even when two notes in a row are the same. A tied note in
// a song keeps the gate high for the whole step instead.
//
// The step comes straight from the clock position (count % steps), not from counting
// steps ourselves, so it can never get out of step with the clock or with a MIDI Start.
//
// Voice 1 -> V/oct A, the "Sequencer" gate and the Seq pitch CV mode; voice 2 -> V/oct B and
// the "Seq voice 2" gate. With the 16 steps (or a 1-voice song) both voices play the same.
//
// Plain C++, PC-testable.
#pragma once
#include <stdint.h>

#include "patch.h"
#include "song.h"
#include "tempoclock.h"

class Sequencer {
 public:
  // song = the loaded song, or nullptr (then "Song" plays nothing)
  void tick(const TempoClock &clk, const patch::SeqCfg &c, const Song *song) {
    bool useSong = c.source == 1;
    if (useSong && !song) {  // Song chosen, but none loaded: silence
      for (auto &v : v_) v.gate = v.retrig = false;
      return;
    }
    uint8_t divIdx = useSong ? song->div : c.div;
    uint16_t div = patch::DIV_TICKS[divIdx < patch::DIV_COUNT ? divIdx : patch::DIV_DEFAULT];
    int steps = useSong ? song->steps : (c.steps < 1 ? 1 : (c.steps > patch::SEQ_MAX ? patch::SEQ_MAX : c.steps));
    int st = (int)(clk.count(div) % steps);
    bool newStep = st != step_;
    step_ = st;
    float ph = clk.phase(div);
    for (int k = 0; k < 2; k++) {
      Voice &v = v_[k];
      uint8_t x, next;
      if (useSong) {
        int kk = song->voices > 1 ? k : 0;
        x = song->v[kk][step_];
        next = song->v[kk][(step_ + 1) % steps];
      } else {
        x = c.note[step_];  // 16 steps: every note is a new note
        next = 0;
      }
      if (x) v.note = Song::noteOf(x);  // a rest keeps the last pitch (no jump during the release)
      // Held into the next step (a tie follows): the gate stays high to the end of this step.
      bool held = Song::isTie(next) && Song::noteOf(next) == Song::noteOf(x);
      // (The last step of a long note is like any other step: gateLen of it.)
      v.gate = clk.running() && x && (held || ph < c.gateLen / 100.0f);
      v.retrig = newStep && Song::isNew(x) && clk.running();
    }
  }
  int step() const { return step_; }
  uint8_t note(int k = 0) const { return v_[k].note; }  // MIDI note
  bool gate(int k = 0) const { return v_[k].gate; }
  bool retrig(int k = 0) const { return v_[k].retrig; }

 private:
  struct Voice {
    uint8_t note = 36;
    bool gate = false, retrig = false;
  };
  int step_ = -1;
  Voice v_[2];
};
