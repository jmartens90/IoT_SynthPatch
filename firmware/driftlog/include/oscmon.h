// v3.37 Oscillator monitor: how far has an oscillator drifted since it was tuned?
//
// The hold loop (tuner.h) keeps the pitch right by changing the V/oct voltage a little. So you can't
// hear the drift any more, but you can still calculate it:
//
//   drift = what is still wrong now - what the loop already corrected     (all in cents)
//
// Example: the loop had to add -5 cents and the pitch is now +0.2 off: on its own the oscillator would
// be 5.2 cents too high. The average of the first few readings counts as 0, so a tuning that was not
// quite perfect is not seen as drift.
//
// No Arduino code in here, so a PC can test it (tools/test_oscmon.cpp).
#pragma once
#include <cmath>
#include <cstdint>

class OscMon {
 public:
  static constexpr int POINTS = 120;     // of the graph on the screen
  static constexpr int ZERO_READINGS = 5;

  // The part that is saved, so a power cut doesn't end the experiment (the graph does start again).
  struct Saved {
    uint8_t version = 1, on = 0, note = 60, zeroN = 0;
    float zero = 0, low = 0, high = 0, now = 0;
    uint32_t seconds = 0;
  };

  void start(int note) {
    *this = OscMon();
    s_.on = 1;
    s_.note = (uint8_t)note;
  }
  void stop() { s_.on = 0; }
  void restore(const Saved &s) {
    *this = OscMon();
    if (s.version == 1 && s.note < 128 && s.zeroN <= ZERO_READINGS && std::isfinite(s.zero + s.low + s.high + s.now)) s_ = s;
  }
  const Saved &saved() const { return s_; }

  // Once a second, only with a good, steady reading.
  void add(float errCents, float corrVolts) {
    if (!s_.on) return;
    const float raw = errCents - corrVolts * 1200.0f;  // 1 V = 1 octave = 1200 cents
    s_.seconds++;
    if (s_.zeroN < ZERO_READINGS) {  // running average of the first readings
      s_.zeroN++;
      s_.zero += (raw - s_.zero) / s_.zeroN;
      return;
    }
    s_.now = raw - s_.zero;
    if (s_.now < s_.low) s_.low = s_.now;
    if (s_.now > s_.high) s_.high = s_.now;
    sum_ += s_.now;
    if (++inSum_ < every_) return;
    if (n_ == POINTS) squeeze();
    else push();
  }

  bool on() const { return s_.on; }
  bool ready() const { return s_.zeroN == ZERO_READINGS; }  // the 0 is known
  int note() const { return s_.note; }
  float drift() const { return s_.now; }
  float low() const { return s_.low; }
  float high() const { return s_.high; }
  uint32_t seconds() const { return s_.seconds; }  // time measured, without the gaps
  int points() const { return n_; }
  float point(int i) const { return pt_[i] / 100.0f; }
  int secondsPerPoint() const { return every_; }

 private:
  void push() {
    float v = sum_ / inSum_ * 100;
    v = v > 32000 ? 32000 : v < -32000 ? -32000 : v;
    pt_[n_++] = (int16_t)std::lround(v);
    sum_ = 0;
    inSum_ = 0;
  }
  // The graph is full: every two points become one, and from now on a point takes twice as long.
  // So it always shows everything since the start, whether that is ten minutes or two weeks.
  void squeeze() {
    for (int i = 0; i < POINTS / 2; i++) pt_[i] = (int16_t)((pt_[2 * i] + pt_[2 * i + 1]) / 2);
    n_ = POINTS / 2;
    every_ *= 2;  // the readings in sum_ are the first half of the next point
  }

  Saved s_;
  float sum_ = 0;
  int inSum_ = 0, every_ = 5, n_ = 0;
  int16_t pt_[POINTS] = {};
};
