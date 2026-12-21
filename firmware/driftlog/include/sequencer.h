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
  // play = transpose / direction, keyT = semitones from a MIDI key (0 = none)
  void tick(const TempoClock &clk, const patch::SeqCfg &c, const Song *song, const patch::PlayCfg &play = {},
            int keyT = 0) {
    t_ = play.transpose + keyT;
    bool useSong = c.source == 1;
    if (useSong && !song) {  // Song chosen, but none loaded: silence
      for (auto &v : v_) v.gate = v.retrig = false;
      return;
    }
    uint8_t divIdx = useSong ? song->div : c.div;
    uint16_t div = patch::DIV_TICKS[divIdx < patch::DIV_COUNT ? divIdx : patch::DIV_DEFAULT];
    int steps = useSong ? song->steps : (c.steps < 1 ? 1 : (c.steps > patch::SEQ_MAX ? patch::SEQ_MAX : c.steps));
    int st = position(clk.count(div), steps, play.direction);
    bool newStep = st != step_;
    step_ = st;
    float ph = clk.phase(div);
    for (int k = 0; k < 2; k++) {
      Voice &v = v_[k];
      uint8_t x, next;
      if (useSong) {
        int kk = song->voices > 1 ? k : 0;
        x = song->v[kk][step_];
        next = play.direction == 0 ? song->v[kk][(step_ + 1) % steps] : 0;  // ties only make sense forward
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
  uint8_t note(int k = 0) const {  // MIDI note, transposed
    int n = v_[k].note + t_;
    return (uint8_t)(n < 0 ? 0 : n > 127 ? 127 : n);
  }
  // Which step plays at clock count `pos`: forward, backward, ping-pong (1 2 3 4 3 2 1 2 ...)
  // or random. Random comes from a hash of the count, so it stays on one step for the whole step.
  static int position(uint32_t pos, int n, uint8_t dir) {
    switch (dir) {
      case 1: return n - 1 - (int)(pos % n);
      case 2: {
        if (n < 2) return 0;
        int k = (int)(pos % (2 * n - 2));
        return k < n ? k : 2 * n - 2 - k;
      }
      case 3: {
        uint32_t h = pos * 2654435761u;  // Knuth's multiplicative hash
        return (int)((h >> 16) % n);
      }
      default: return (int)(pos % n);
    }
  }
  bool gate(int k = 0) const { return v_[k].gate; }
  bool retrig(int k = 0) const { return v_[k].retrig; }

 private:
  struct Voice {
    uint8_t note = 36;
    bool gate = false, retrig = false;
  };
  int step_ = -1;
  int t_ = 0;  // transpose now
  Voice v_[2];
};
