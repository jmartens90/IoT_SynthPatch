// sequencer.h - a step sequencer for the V/oct outputs (and CV outputs / envelopes).
//
// Up to 16 steps. Each step is a MIDI note, or a rest (0). The clock moves it one step every
// `div` ticks (an eighth note by default). On every step that is not a rest, the gate goes
// high for gateLen of the step and a "retrigger" is given, so an envelope on a CV output
// with Gate = "Sequencer" fires on every step, even when two notes in a row are the same.
//
// The step comes straight from the clock position (count % steps), not from counting
// steps ourselves, so it can never get out of step with the clock or with a MIDI Start.
//
// Plain C++, PC-testable.
#pragma once
#include <stdint.h>

#include "patch.h"
#include "tempoclock.h"

class Sequencer {
 public:
  void tick(const TempoClock &clk, const patch::SeqCfg &c) {
    uint16_t div = patch::DIV_TICKS[c.div < patch::DIV_COUNT ? c.div : patch::DIV_DEFAULT];
    int steps = c.steps < 1 ? 1 : (c.steps > patch::SEQ_MAX ? patch::SEQ_MAX : c.steps);
    int st = (int)(clk.count(div) % steps);
    retrig_ = st != step_;
    step_ = st;
    uint8_t n = c.note[step_];
    if (n) note_ = n;  // a rest keeps the last pitch on the V/oct jack (no jump during the release)
    gate_ = clk.running() && n && clk.phase(div) < c.gateLen / 100.0f;
    retrig_ = retrig_ && n && clk.running();
  }
  int step() const { return step_; }
  uint8_t note() const { return note_; }  // MIDI note
  bool gate() const { return gate_; }
  bool retrig() const { return retrig_; }

 private:
  int step_ = -1;
  uint8_t note_ = 36;
  bool gate_ = false, retrig_ = false;
};
