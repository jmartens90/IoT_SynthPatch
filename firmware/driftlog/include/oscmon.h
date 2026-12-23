// Oscillator monitor (v3.37, new in v3.41): listens to an oscillator and never touches its voltage.
//
// Once a second it gets the pitch. When that has stayed within 6 cents for 5 readings (5 s) the note is
// "stable" and the measurement starts:
//
//   deviation = how far the pitch is from the closest note, as you hear it now       (cents)
//   drift     = how far the oscillator itself moved since the measurement started    (cents)
//
// Those differ when the module corrects the pitch (hold or quantize): then you hear 0 deviation, but the
// correction shows what the oscillator does:  drift = deviation - correction - (the same at the start).
//
// Play another note and it waits for 5 stable seconds again. Back on the same note within 10 cents of
// where it was, the measurement goes on; otherwise a new one starts.
//
// No Arduino code in here, so a PC can test it (tools/test_oscmon.cpp).
#pragma once
#include <cmath>
#include <cstdint>

class OscMon {
 public:
  static constexpr int POINTS = 120;  // of the graph on the screen
  static constexpr int SETTLE = 5;    // readings
  static constexpr float MOVE = 6, SAME = 10;  // cents
  enum class State : uint8_t { Off, NoSignal, Waiting, Stable };

  void setOn(bool on) {
    if (on != (state_ != State::Off)) {
      *this = OscMon(limit_);
      state_ = on ? State::NoSignal : State::Off;
    }
  }
  void restart() {
    if (!on()) return;
    *this = OscMon(limit_);
    state_ = State::NoSignal;
  }
  // Warn when the deviation is larger than this many cents. 0 = never.
  void setLimit(float cents) {
    limit_ = cents;
    over_ = 0;
    warn_ = false;
  }

  // Once a second. corrVolts = what the module adds to the V/oct voltage to correct the pitch.
  // hz <= 0: no signal, or the tuner or a calibration uses the oscillator now.
  void add(float hz, float corrVolts) {
    if (!on()) return;
    if (!(hz > 0)) {
      state_ = State::NoSignal;
      still_ = 0;
      return;
    }
    const float pitch = 6900 + 1200 * std::log2(hz / 440.0f);  // cents, 100 per MIDI note
    const float raw = pitch - corrVolts * 1200;                // without the correction
    if (state_ == State::Stable && std::fabs(pitch - last_) <= MOVE) {
      last_ = pitch;
      measure(pitch, raw);
      return;
    }
    // The first reading of the 5 is the reference, so a slow slide does not count as stable
    if (state_ != State::Waiting || still_ == 0 || std::fabs(pitch - first_) > MOVE) {
      state_ = State::Waiting;
      still_ = 0;
      first_ = pitch;
      sum0_ = 0;
    }
    last_ = pitch;
    sum0_ += raw;
    if (++still_ < SETTLE) return;
    still_ = 0;
    over_ = 0;
    state_ = State::Stable;
    const int note = (int)std::lround(pitch / 100);
    const float start = sum0_ / SETTLE;
    if (!started_ || note != note_ || std::fabs(start - zero_ - drift_) > SAME) {
      note_ = note;
      zero_ = start;
      drift_ = low_ = high_ = 0;
      seconds_ = 0;
      n_ = inSum_ = 0;
      sum_ = 0;
      every_ = 5;
      started_ = true;
    }
    measure(pitch, raw);
  }

  bool on() const { return state_ != State::Off; }
  State state() const { return state_; }
  bool started() const { return started_; }        // there is a measurement (maybe waiting to go on)
  int note() const { return note_; }               // the closest note, a MIDI number
  float deviation() const { return dev_; }
  float drift() const { return drift_; }
  float low() const { return low_; }
  float high() const { return high_; }
  uint32_t seconds() const { return seconds_; }    // time measured, without the gaps
  float limit() const { return limit_; }
  // Stays on while you play other notes, until a stable note is well within the limit again
  bool warning() const { return warn_; }
  int points() const { return n_; }
  float point(int i) const { return pt_[i] / 100.0f; }
  int secondsPerPoint() const { return every_; }

  explicit OscMon(float limit = 0) : limit_(limit) {}

 private:
  void measure(float pitch, float raw) {
    // Drifting past halfway makes another note the closest one, but this is still the note it had:
    // only from 60 cents on it counts as the next one.
    if (std::fabs(pitch - note_ * 100.0f) > 60) {
      note_ = (int)std::lround(pitch / 100);
    }
    dev_ = pitch - note_ * 100.0f;
    seconds_++;
    drift_ = raw - zero_;
    low_ = std::fmin(low_, drift_);
    high_ = std::fmax(high_, drift_);
    if (limit_ > 0) {  // 3 readings in a row: one odd reading is no alarm
      over_ = std::fabs(dev_) > limit_ ? (over_ < 3 ? over_ + 1 : 3) : 0;
      if (over_ == 3) warn_ = true;
      else if (std::fabs(dev_) < 0.8f * limit_) warn_ = false;
    }
    sum_ += drift_;
    if (++inSum_ < every_) return;
    if (n_ == POINTS) squeeze();
    else push();
  }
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

  State state_ = State::Off;
  bool started_ = false, warn_ = false;
  int note_ = 60, still_ = 0, over_ = 0;
  float limit_ = 0;
  float first_ = 0, last_ = 0, sum0_ = 0, zero_ = 0;
  float dev_ = 0, drift_ = 0, low_ = 0, high_ = 0;
  uint32_t seconds_ = 0;
  float sum_ = 0;
  int inSum_ = 0, every_ = 5, n_ = 0;
  int16_t pt_[POINTS] = {};
};
