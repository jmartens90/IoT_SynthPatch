// drumseq.h - the drum sequencer and its record button (v3.25).
//
// A pattern has 8 lanes (one per sample pad) of up to 64 steps. Every tick it says which lanes
// are high; the engine plays the pads with that, and offers each lane as the trigger "Drum seq n".
//
// Recording works like in Ableton: press Record at any moment, it waits for the next downbeat (the
// first beat of the next bar), and from there every hit you play lands on the nearest step.
// It stops after recBeats beats, or when you press Record again (recBeats 0 = only then).
//   - The pattern has hits already: the new ones are added while it keeps playing (overdub).
//   - It is empty, or recNew is on: a new pattern, as long as what you record. Stopping by hand
//     rounds the length to whole bars. Nothing played = the old pattern comes back.
//
// Plain C++, PC-testable: tools/test_drumseq.cpp.
#pragma once
#include <stdint.h>

#include <cmath>

#include "patch.h"
#include "tempoclock.h"

class DrumSeq {
 public:
  enum class Rec : uint8_t { Idle, Armed, Recording };
  void setBar(int beats) { bar_ = (beats < 1 ? 1 : beats) * 24; }  // quarter notes of 24 ticks
  // Another pattern starts here: its step 1 falls on clock position `pos`
  void startAt(double pos) {
    origin_ = pos;
    clearSkips();
  }

  static bool get(const patch::DrumSeqCfg &c, int lane, int step) { return c.hit[lane][step >> 3] >> (step & 7) & 1; }
  static void put(patch::DrumSeqCfg &c, int lane, int step, bool on) {
    uint8_t &b = c.hit[lane][step >> 3];
    b = on ? b | 1 << (step & 7) : b & ~(1 << (step & 7));
  }
  static bool empty(const patch::DrumSeqCfg &c) {
    for (auto &l : c.hit)
      for (uint8_t b : l)
        if (b) return false;
    return true;
  }

  // The Record button: arm, or cancel while waiting, or stop.
  void toggleRecord(const TempoClock &clk, patch::DrumSeqCfg &c) {
    if (rec_ == Rec::Recording) return finish(clk.pos(), c);
    if (rec_ == Rec::Armed) {
      rec_ = Rec::Idle;
      return;
    }
    rec_ = Rec::Armed;
    early_ = 0;
    // A clock that stands still at 0 begins with a downbeat: start right there
    start_ = clk.pos() <= 0 ? 0 : (std::floor(clk.pos() / bar_) + 1) * bar_;
  }
  void cancel() { rec_ = Rec::Idle; }  // another patch was loaded

  // Once per engine tick, after the clock. Returns the lanes that are high now.
  uint8_t tick(const TempoClock &clk, patch::DrumSeqCfg &c) {
    const double pos = clk.pos();
    if (pos < last_ - 1) {  // the clock went back to the start (reset, MIDI Start)
      if (rec_ == Rec::Recording) finish(last_, c);
      origin_ = 0;
      clearSkips();
      start_ = 0;  // while armed: this IS a downbeat
    }
    last_ = pos;
    if (rec_ == Rec::Armed && pos >= start_) begin(c);
    if (rec_ == Rec::Recording && c.recBeats && pos >= start_ + c.recBeats * 24) finish(pos, c);
    if (!c.on || !clk.running()) {  // nothing to play: no arithmetic
      step_ = -1;
      return 0;
    }
    const int div = ticks(c);
    const double p = (pos - origin_) / div;
    const int64_t k = (int64_t)std::floor(p);
    uint8_t out = 0;
    if (k >= 0) {
      step_ = (int)(k % length(c));
      if (p - k < 0.5)  // high for the first half of the step
        for (int l = 0; l < patch::NUM_PADS; l++)
          if (get(c, l, step_) && k != skip_[l]) out |= 1 << l;
    } else {
      step_ = -1;
    }
    return out;
  }

  // Someone played this lane. true = it went into the pattern.
  bool hit(int lane, const TempoClock &clk, patch::DrumSeqCfg &c) {
    const int div = ticks(c);
    if (rec_ == Rec::Armed) {
      // People play a little early: just before the downbeat counts as on it
      if (start_ - clk.pos() < div * 0.5) early_ |= 1 << lane;
      return false;
    }
    if (rec_ != Rec::Recording) return false;
    const int64_t k = (int64_t)std::floor((clk.pos() - origin_) / div + 0.5);  // the nearest step
    put(c, lane, (int)(k % length(c)), true);
    skip_[lane] = k;  // you just heard this one: the pattern must not play it again right away
    any_ = true;
    return true;
  }

  Rec state() const { return rec_; }
  int step() const { return step_; }  // -1 = not playing
  // For the screen: beats until it starts (4, 3, 2, 1), or beats recorded so far
  int beats(const TempoClock &clk) const {
    if (rec_ == Rec::Armed) return (int)std::ceil((start_ - clk.pos()) / 24);
    return rec_ == Rec::Recording ? (int)((clk.pos() - start_) / 24) : 0;
  }
  // true once after a recording ended with something in it: the pattern must be saved
  bool takeDone() {
    bool d = done_;
    done_ = false;
    return d;
  }

 private:
  static int ticks(const patch::DrumSeqCfg &c) {
    return patch::DIV_TICKS[c.div < patch::DIV_COUNT ? c.div : patch::DIV_DEFAULT];
  }
  static int length(const patch::DrumSeqCfg &c) { return clampSteps(c.steps); }
  static int clampSteps(int n) { return n < 1 ? 1 : n > patch::DRUM_STEPS ? patch::DRUM_STEPS : n; }
  void clearSkips() {
    for (auto &s : skip_) s = -1;
  }

  void begin(patch::DrumSeqCfg &c) {
    rec_ = Rec::Recording;
    before_ = c;
    c.on = 1;
    any_ = false;
    fresh_ = c.recNew || empty(c);
    if (fresh_) {
      for (auto &l : c.hit)
        for (auto &b : l) b = 0;
      c.steps = (uint8_t)clampSteps(c.recBeats ? c.recBeats * 24 / ticks(c) : patch::DRUM_STEPS);
      origin_ = start_;  // step 1 = the downbeat where the recording began
      clearSkips();
    }
    for (int l = 0; l < patch::NUM_PADS; l++) {
      if (!(early_ >> l & 1)) continue;
      const int64_t k = (int64_t)std::floor((start_ - origin_) / ticks(c) + 0.5);
      put(c, l, (int)(k % length(c)), true);
      skip_[l] = k;
      any_ = true;
    }
  }

  void finish(double pos, patch::DrumSeqCfg &c) {
    rec_ = Rec::Idle;
    if (!any_) {  // nothing played: as if nothing happened
      c = before_;
      return;
    }
    done_ = true;
    if (!fresh_ || c.recBeats) return;
    int bars = (int)std::floor((pos - start_) / bar_ + 0.5);
    int n = clampSteps((bars < 1 ? 1 : bars) * bar_ / ticks(c));
    for (int l = 0; l < patch::NUM_PADS; l++)
      for (int s = n; s < patch::DRUM_STEPS; s++) put(c, l, s, false);
    c.steps = (uint8_t)n;
  }

  int bar_ = 96;  // ticks in a bar
  Rec rec_ = Rec::Idle;
  double start_ = 0, origin_ = 0, last_ = 0;  // clock positions, in ticks
  int64_t skip_[patch::NUM_PADS] = {-1, -1, -1, -1, -1, -1, -1, -1};
  uint8_t early_ = 0;
  int step_ = -1;
  bool fresh_ = false, any_ = false, done_ = false;
  patch::DrumSeqCfg before_;
};
