// noterec.h - records what you play on a MIDI keyboard into a sequencer (v3.44).
//
// Press Record: it waits for the next bar, counts one bar (1 2 3 4), records the number of bars you
// chose and stops by itself. Every note goes to the nearest step ("quantize" = the step length),
// with how hard you played it, and it is held as long as you held the key.
//   - One note at a time, like the sequencer itself: with two keys down the newest one counts.
//   - A note goes to the nearest step, so forward as often as back. Only the first one gets more room: up
//     to an eighth note before the first beat counts as on it.
//   - A note played just before the end is the first note of the next round.
//   - Nothing played = the bank keeps what it had.
//
// Plain C++, PC-testable: tools/test_noterec.cpp.
#pragma once
#include <stdint.h>

#include <cmath>

#include "patch.h"
#include "tempoclock.h"

class NoteRec {
 public:
  enum class State : uint8_t { Idle, Wait, Count, Record };  // Wait = for the bar where the count begins

  void arm(const TempoClock &clk, int beats, int bars, int div) {
    beats_ = beats < 1 ? 1 : beats;
    ticks_ = patch::DIV_TICKS[div < patch::DIV_COUNT ? div : patch::DIV_16TH];
    take_ = patch::SeqTake();
    take_.div = (uint8_t)div;
    const int most = patch::recBarsMax(beats_, div);
    bars_ = bars < 1 ? 1 : bars > most ? most : bars;
    take_.steps = clampSteps(bars_ * bar() / ticks_);
    any_ = key_ = done_ = false;
    last_ = clk.pos();
    count_ = clk.pos() <= 0 ? 0 : (std::floor(clk.pos() / bar()) + 1) * bar();
    start_ = count_ + bar();
    state_ = clk.pos() >= count_ ? State::Count : State::Wait;
  }
  void cancel() { state_ = State::Idle; }

  // Record pressed again: while counting = never mind, while recording = stop now, at a whole bar
  void stop(const TempoClock &clk) {
    if (state_ != State::Record) return cancel();
    int n = (int)std::floor((clk.pos() - start_) / bar() + 0.5);
    n = n < 1 ? 1 : n > bars_ ? bars_ : n;
    take_.steps = clampSteps(n * bar() / ticks_);
    finish(clk.pos());
  }

  // Once per engine tick, after the clock
  void tick(const TempoClock &clk) {
    if (state_ == State::Idle) return;
    const double pos = clk.pos();
    if (pos < last_ - 1) {  // the clock went back to the start (reset, MIDI Start): count again
      if (state_ == State::Record) return cancel();
      count_ = 0;
      start_ = bar();
    }
    last_ = pos;
    if (state_ == State::Wait && pos >= count_) state_ = State::Count;
    if (state_ == State::Count && pos >= start_) state_ = State::Record;
    if (state_ == State::Record && pos >= start_ + take_.steps * ticks_) finish(start_ + take_.steps * ticks_);
  }

  void noteOn(uint8_t note, uint8_t vel, double pos) {
    if (state_ == State::Count) {
      // People play the first note early: an eighth note before the bar still counts as step 1. If you
      // play another one on the beat, that one replaces it.
      if (start_ - pos > (ticks_ > 24 ? ticks_ * 0.5 : 12)) return;
      pos = start_;
    } else if (state_ != State::Record) {
      return;
    }
    const int k = nearest(pos);
    if (key_) hold(k);  // the note before it ends here
    key_ = false;
    if (k >= take_.steps) {  // closer to the start of the next round
      if (!take_.note[0]) put(0, note, vel);
      return;
    }
    put(k, note, vel);
    key_ = true;
    at_ = k;
  }
  void noteOff(uint8_t note, double pos) {
    if (!key_ || take_.note[at_] != note) return;
    hold(nearest(pos));
    key_ = false;
  }

  State state() const { return state_; }
  double startTicks() const { return start_; }  // where step 1 falls on the clock
  // For the screen: the beat (1, 2, 3, 4) and the bar (1 ...) now. While it waits: beats to go.
  int beat(const TempoClock &clk) const {
    if (state_ == State::Wait) return (int)std::ceil((count_ - clk.pos()) / 24);
    const double from = state_ == State::Count ? count_ : start_;
    return state_ == State::Idle ? 0 : (int)((clk.pos() - from) / 24) % beats_ + 1;
  }
  // How far into the beat: 0..24 ticks. For the click and the flash of the dots
  double inBeat(const TempoClock &clk) const {
    return state_ < State::Count ? 0 : std::fmod(clk.pos() - (state_ == State::Count ? count_ : start_), 24.0);
  }
  int barNow(const TempoClock &clk) const { return state_ == State::Record ? (int)((clk.pos() - start_) / bar()) + 1 : 0; }
  int bars() const { return bars_; }

  // true once after a recording ended with notes in it
  bool takeDone(patch::SeqTake &out) {
    if (!done_) return false;
    done_ = false;
    out = take_;
    return true;
  }

 private:
  int bar() const { return beats_ * 24; }
  static uint8_t clampSteps(int n) { return (uint8_t)(n < 1 ? 1 : n > patch::SEQ_LONG ? patch::SEQ_LONG : n); }
  int nearest(double pos) const {
    const int k = (int)std::floor((pos - start_) / ticks_ + 0.5);
    return k < 0 ? 0 : k;
  }
  void put(int k, uint8_t note, uint8_t vel) {
    take_.note[k] = note;
    const int v = (vel + 4) / 9;
    take_.vel[k] = (uint8_t)(v < 1 ? 1 : v > 14 ? 14 : v);
    any_ = true;
  }
  void hold(int end) {  // the sounding note goes on up to step `end`
    for (int k = at_ + 1; k < end && k < take_.steps; k++) {
      take_.note[k] = take_.note[at_];
      take_.vel[k] = patch::SEQ_TIE;
    }
  }
  void finish(double pos) {
    if (key_) hold(nearest(pos));
    key_ = false;
    state_ = State::Idle;
    for (int k = take_.steps; k < patch::SEQ_LONG; k++) take_.note[k] = take_.vel[k] = 0;
    done_ = any_;
  }

  State state_ = State::Idle;
  int beats_ = 4, bars_ = 1, ticks_ = 6, at_ = 0;
  double count_ = 0, start_ = 0, last_ = 0;  // clock positions, in ticks
  bool any_ = false, key_ = false, done_ = false;
  patch::SeqTake take_;
};
