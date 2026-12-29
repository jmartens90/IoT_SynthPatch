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
  // in = the inputs (v3.26). While none of them is patched the step comes straight from the clock.
  struct Inputs {
    bool patched = false;  // something is plugged into run, direction or reset
    bool run = true, reverse = false, reset = false;  // levels
    bool cont = false;     // a new start goes on where it stopped, instead of from step 1
  };
  // v3.45.5 the run input when it listens to the MIDI keys ("MIDI any"). held = a key is down, hit = a new
  // key this tick. Low for one tick on every new key: that is a new start, so also a key you press before
  // you let go of the last one plays from step 1. With cont the sequence just goes on.
  static bool keyRun(bool held, bool hit, bool cont) { return held && !(hit && !cont); }
  void tick(const TempoClock &clk, const patch::SeqCfg &c, const Song *song, const patch::PlayCfg &play, int keyT,
            const Inputs &in, const patch::SeqMoreNow *more = nullptr) {
    t_ = play.transpose + keyT;
    bool useSong = c.source == 1;
    if (useSong && !song) {  // Song chosen, but none loaded: silence
      for (auto &v : v_) v.gate = v.retrig = false;
      playing_ = false;
      return;
    }
    uint8_t divIdx = useSong ? song->div : c.div;
    uint16_t div = patch::DIV_TICKS[divIdx < patch::DIV_COUNT ? divIdx : patch::DIV_DEFAULT];
    int steps = useSong ? song->steps : (c.steps < 1 ? 1 : (c.steps > longest(more) ? longest(more) : c.steps));
    const bool playing = clk.running() && follow(clk, div, in);
    div_ = div;
    steps_ = steps;
    dir_ = play.direction;
    playing_ = playing;
    back_ = in.patched && in.reverse;
    int st = wait_ ? step_ < 0 ? 0 : step_ % steps : position(n_, steps, play.direction);
    // (counted, not compared: a sequence of 1 step also plays a new note every step)
    bool newStep = st != step_ || fired_;
    step_ = st;
    float ph = clk.phase(div) - late_;  // a start just after the beat still gives a whole note
    for (int k = 0; k < 2; k++) {
      Voice &v = v_[k];
      uint8_t x, next;
      if (useSong) {
        int kk = song->voices > 1 ? k : 0;
        x = song->v[kk][step_];
        next = play.direction == 0 && !in.reverse ? song->v[kk][(step_ + 1) % steps] : 0;  // ties only make sense forward
      } else {
        x = stepAt(c, more, step_);  // a drawn step is a new note, a recorded one can be held (v3.44)
        next = play.direction == 0 && !in.reverse && step_ + 1 < steps ? stepAt(c, more, step_ + 1) : 0;
        if (more && Song::isNew(x)) v.vel = patch::stepVel(more->vel, step_) * 9;
        if (!more) v.vel = 0;
      }
      if (useSong) v.vel = 0;
      if (x) v.raw = Song::noteOf(x);  // a rest keeps the last pitch (no jump during the release)
      // Held into the next step (a tie follows): the gate stays high to the end of this step.
      bool held = Song::isTie(next) && Song::noteOf(next) == Song::noteOf(x);
      // (The last step of a long note is like any other step: gateLen of it.)
      v.gate = playing && x && (held || ph < c.gateLen / 100.0f);
      v.retrig = newStep && Song::isNew(x) && playing;
    }
  }
  void tick(const TempoClock &clk, const patch::SeqCfg &c, const Song *song, const patch::PlayCfg &play = {},
            int keyT = 0) {  // nothing patched into the inputs
    Inputs none;
    tick(clk, c, song, play, keyT, none);
  }
  int step() const { return step_; }
  // v3.55 where it walks now, so that a screen far away can count along by itself: count `n` of a walk
  // (position() makes a step of it), how far into that count (0..1), and ms per count.
  // ms = 0: it stands still, below 0: it walks back.
  struct Walk {
    int64_t n = 0;
    float phase = 0, ms = 0;
    uint16_t steps = 1;
    uint8_t dir = 0;
  };
  Walk walk(const TempoClock &clk) const {
    Walk w;
    w.n = n_;
    w.steps = (uint16_t)steps_;
    w.dir = dir_;
    w.phase = clk.phase(div_);
    if (playing_ && clk.bpm() > 0) w.ms = (back_ ? -1 : 1) * 60000.0f / 24 * div_ / clk.bpm();
    return w;
  }
  uint8_t note(int k = 0) const {  // MIDI note, transposed
    int n = v_[k].raw + t_;
    return (uint8_t)(n < 0 ? 0 : n > 127 ? 127 : n);
  }
  // Which step plays at clock count `pos`: forward, backward, ping-pong (1 2 3 4 3 2 1 2 ...)
  // or random. Random comes from a hash of the count, so it stays on one step for the whole step.
  // `at` goes below 0 when the direction input turns the walk around.
  static int position(int64_t at, int n, uint8_t dir) {
    const int64_t period = dir == 2 ? (n < 2 ? 1 : 2 * n - 2) : n;
    // (dividing 64 bits is slow on the ESP32; the count almost always fits in 32)
    const uint32_t pos = dir == 3 ? (uint32_t)at
                         : at >= 0 && at <= UINT32_MAX ? (uint32_t)at % (uint32_t)period
                                                      : (uint32_t)(((at % period) + period) % period);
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
  uint8_t vel(int k = 0) const { return v_[k].vel; }  // MIDI velocity, 0 = not known
  // v3.44 step 1 falls on clock position `ticks` (a recording that began there). Until the clock starts again.
  void startAt(const TempoClock &clk, double ticks, uint16_t div) {
    origin_ = (int64_t)std::floor(ticks / div + 0.5);
    last_ = clk.count(div);
    n_ = last_ - origin_;
    first_ = wait_ = false;
  }
  // While you record into this sequencer it plays the key you play, not its steps
  void live(uint8_t note, bool gate, bool retrig) {
    for (auto &v : v_) {
      if (gate) v.raw = note - t_;
      v.gate = gate;
      v.retrig = retrig;
    }
  }
  bool gate(int k = 0) const { return v_[k].gate; }
  bool retrig(int k = 0) const { return v_[k].retrig; }

 private:
  struct Voice {
    bool gate = false, retrig = false;
    uint8_t vel = 0;
    int raw = 36;  // the note, before the transpose
  };
  static int longest(const patch::SeqMoreNow *m) { return m ? patch::SEQ_LONG : patch::SEQ_MAX; }
  // Step i as in a song: 0 = rest, a note, or a note + 128 = held on from the step before
  static uint8_t stepAt(const patch::SeqCfg &c, const patch::SeqMoreNow *m, int i) {
    auto note = [&](int k) { return k < patch::SEQ_MAX ? c.note[k] : m->note[k - patch::SEQ_MAX]; };
    const uint8_t n = note(i) & 127;
    return m && n && i > 0 && patch::stepVel(m->vel, i) == patch::SEQ_TIE && note(i - 1) == n ? n | Song::TIE : n;
  }
  // Keeps n_, "how many steps are we from step 1". Returns false while the run input holds it still.
  // A start or reset in the first half of a clock step plays at once (a gate or a finger is always a
  // bit late); in the second half it waits for the next clock step. So it always stays on the beat.
  bool follow(const TempoClock &clk, uint16_t div, const Inputs &in) {
    const int64_t k = clk.count(div);
    fired_ = false;
    if (!in.patched) {
      if (k < last_) origin_ = 0;  // the clock started again
      n_ = k - origin_;
      last_ = k;
      wait_ = false;
      late_ = 0;
      runWas_ = in.run;
      resetWas_ = in.reset;
      return true;
    }
    const bool started = in.run && !runWas_, reset = in.reset && !resetWas_;
    runWas_ = in.run;
    resetWas_ = in.reset;
    if (reset || k < last_) first_ = true;        // k < last_: the clock itself was reset
    if (started) first_ = !in.cont || first_;
    const bool tick = k != last_;
    int64_t moved = k > last_ ? k - last_ : 1;
    last_ = k;
    if (tick) late_ = 0;
    if (!in.run) {
      wait_ = false;
      return false;
    }
    if (started || reset) wait_ = true;
    if (wait_ && !tick && clk.phase(div) >= 0.5f) return false;  // too late for this one: the next
    if (wait_ || (first_ && tick)) {  // play now: step 1, or the one after the last
      if (wait_ && !tick) late_ = clk.phase(div);
      n_ = first_ ? (in.reverse ? -1 : 0) : n_ + (in.reverse ? -1 : 1);
      first_ = wait_ = false;
      fired_ = true;
    } else if (tick) {
      n_ += in.reverse ? -moved : moved;
      fired_ = true;
    }
    return true;
  }
  int64_t n_ = 0, last_ = 0, origin_ = 0;
  float late_ = 0;
  bool wait_ = false, first_ = false, fired_ = false, runWas_ = true, resetWas_ = false;
  int step_ = -1;
  uint16_t div_ = 6;  // of the last tick, for walk()
  int steps_ = 1;
  uint8_t dir_ = 0;
  bool playing_ = false, back_ = false;
  int t_ = 0;  // transpose now
  Voice v_[2];
};
