// tempoclock.h - the module's master clock, in MIDI clock "ticks" (24 per quarter note).
//
// Everything that follows the tempo (clock outputs, synced LFOs, clocked envelopes, the
// sequencer) asks this one object "where are we?" as a position in ticks, with a fraction:
// pos() = 36.5 means one and a half quarter notes after the start. A note length is a
// number of ticks too (DIV_TICKS in patch.h: a quarter = 24, an eighth = 12, an eighth
// triplet = 8 ...), so "which eighth note are we in" is just pos() / 12.
//
// Sources:
//   internal - pos grows at bpm / 60 * 24 ticks per second.
//   MIDI     - every MIDI clock byte (0xF8) is one tick. Between two bytes the position is
//              filled in smoothly with the measured tick time, so LFOs don't step.
//              Start (0xFA) goes back to 0, Stop (0xFC) halts, Continue (0xFB) goes on.
//              No clock byte for 0.5 s: back to the internal clock, from where we were,
//              at the last tempo MIDI had. That's the "default to internal" you asked for.
//
// Plain C++ (no Arduino code), so it can be tested on a PC.
#pragma once
#include <stdint.h>

#include <cmath>

class TempoClock {
 public:
  // Call these from the MIDI parser. nowMs = a millisecond counter (millis()).
  void midiTick(uint32_t nowMs) { extTick(nowMs, 1, 500); }

  // v3.16: a clock pulse on a gate input = `step` ticks (6 = a 1/16 note). Slow clocks are
  // normal on a gate, so it waits 2 s before it falls back to the internal clock.
  void gateTick(uint32_t nowMs, uint16_t step) { extTick(nowMs, step ? step : 1, 2000); }

  // An external clock event worth `step` ticks. timeoutMs = no event for this long: internal clock.
  void extTick(uint32_t nowMs, uint16_t step, uint32_t timeoutMs) {
    timeoutMs_ = timeoutMs;
    if (lastMidiMs_ && nowMs - lastMidiMs_ < timeoutMs) {
      float dt = (float)(nowMs - lastMidiMs_) / step;  // time of one tick
      // A smoothed tick time: MIDI clock jitters by a millisecond or so per byte.
      tickMs_ = tickMs_ > 0 && step == lastStep_ ? tickMs_ * 0.9f + dt * 0.1f : dt;
    }
    lastStep_ = step;
    lastMidiMs_ = nowMs;
    if (!followingMidi_) {  // first event after a while: take over from here, on a whole step
      followingMidi_ = true;
      midiTicks_ = std::floor(pos_ / step + 0.5) * step;
    } else if (firstAfterStart_) {
      firstAfterStart_ = false;  // the first clock after Start IS tick 0
    } else if (running_) {
      midiTicks_ += step;
    }
    sinceTickMs_ = 0;
  }

  // v3.16 gate inputs: back to the start (reset), and stop / go (run)
  void resetPos() {
    pos_ = midiTicks_ = 0;
    split();
    sinceTickMs_ = 0;
    restarted_ = true;
  }
  // held_ remembers that somebody pressed Stop: losing the MIDI clock must not start it again
  void setRunning(bool r) {
    running_ = r;
    held_ = !r;
  }
  void midiStart() {
    pos_ = midiTicks_ = 0;
    split();
    sinceTickMs_ = 0;
    running_ = restarted_ = firstAfterStart_ = true;
    held_ = false;
  }
  void midiStop() { running_ = false; }
  void midiContinue() { setRunning(true); }

  // Call every engine tick. useMidi = the menu says "MIDI clock if there is one".
  void tick(float dtS, uint32_t nowMs, bool useMidi) {
    if (followingMidi_ && (!useMidi || nowMs - lastMidiMs_ > timeoutMs_)) {
      followingMidi_ = false;  // MIDI stopped sending: carry on by ourselves
      running_ = !held_;
      if (tickMs_ > 0) midiBpm_ = 60000.0f / (tickMs_ * 24.0f);
    }
    if (followingMidi_) {
      sinceTickMs_ += dtS * 1000.0f;
      // Fill in between clock bytes, but never run past the next one.
      float f = tickMs_ > 0 ? sinceTickMs_ / tickMs_ : 0;
      float lim = lastStep_ - 0.001f;  // never run past the next pulse
      pos_ = midiTicks_ + (f < lim ? f : lim);
    } else if (running_) {
      pos_ += dtS * bpm() * (24.0f / 60.0f);
    }
    split();
  }

  void setBpm(float b) { bpm_ = b; midiBpm_ = 0; }  // a new tempo from the menu wins
  float bpm() const {
    if (followingMidi_ && tickMs_ > 0) return 60000.0f / (tickMs_ * 24.0f);
    return midiBpm_ > 0 ? midiBpm_ : bpm_;
  }
  double pos() const { return pos_; }
  bool running() const { return running_; }
  bool external() const { return followingMidi_; }
  // true once after a MIDI Start, so the sequencer can go back to step 1
  bool consumeRestart() { bool r = restarted_; restarted_ = false; return r; }

  // Helpers for a note length of `div` ticks:
  bool pulse(uint16_t div) const { return running_ && in(div) < div * 0.5f; }  // 50 % duty
  // High for the first half of every `div` ticks, but never longer than a 1/8: a trigger for long notes
  bool mark(uint16_t div) const { return running_ && in(div) < (div < 24 ? div * 0.5f : 12.0f); }
  uint32_t count(uint16_t div) const { return whole_ / div; }       // which one we're in
  float phase(uint16_t div) const { return in(div) / div; }  // 0..1 inside it

  // How many ticks (with a fraction) are we inside the note length we're in now?
  float in(uint16_t div) const { return (float)(whole_ % div) + part_; }

 private:
  // v3.60.1: the ESP32 can only calculate with a double in software, and slowly. More than 20 questions a millisecond
  // ("where are we in this note length?") did that. Now the position is split once: whole ticks and the rest.
  void split() {
    whole_ = (uint32_t)pos_;
    part_ = (float)(pos_ - whole_);
    if (part_ > 0.9998f) part_ = 0.9998f;  // so that adding whole ticks never rounds it up to the next one
  }
  uint32_t whole_ = 0;
  float part_ = 0;
  double pos_ = 0, midiTicks_ = 0;
  float bpm_ = 120, midiBpm_ = 0, tickMs_ = 0, sinceTickMs_ = 0;
  uint32_t lastMidiMs_ = 0, timeoutMs_ = 500;
  uint16_t lastStep_ = 1;
  bool held_ = false;
  bool followingMidi_ = false, running_ = true, restarted_ = false, firstAfterStart_ = false;
};
