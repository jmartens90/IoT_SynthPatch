// vcosweep.h - v3.30: plays every piano key (A0..C8) on one oscillator and measures how far each
// one is off. Plain C++ (no Arduino code), so it is tested on a PC (tools/test_vcosweep.cpp).
//
// The octave calibration (vcocal.h) looks at 5 octaves to tell you which trimmer to turn. This
// one looks at all the notes, to write down what is left after the trimmers.
//
// How it goes (SweepPage in ui.cpp drives it: put volts() on the jack, hand over every reading):
//   1. 0 V. The pitch there is the reference, so the oscillator does not have to be tuned to a
//      particular note first: the nearest key is taken as "the key at 0 V".
//   2. Every key the jack can reach, from low to high: wait until the pitch has settled, then
//      take the median of some readings. A bad key (no signal, or not steady) gets a 2nd try.
//   3. 0 V again: how far the oscillator drifted during the sweep (it is still warming up?).
//
// error of a key = 1200 * log2(hz / hz at 0 V) - 100 * (semitones above the key at 0 V)
// + = too high. The voltage that would put it right is -error / 1200.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

class VcoSweep {
 public:
  static constexpr int LOW = 21, HIGH = 108, KEYS = HIGH - LOW + 1;  // A0..C8 as MIDI notes
  static constexpr float MAX_SPREAD = 5.0f;  // cents between the readings of one key: more = not steady
  enum class State : uint8_t { Idle, Reference, Keys, Again, Done, Failed };
  enum class Key : uint8_t { Todo, Ok, NoSignal, Unsteady, OutOfRange };
  struct Result {
    Key state = Key::Todo;
    float hz = 0, error = 0, spread = 0;  // Hz, cents, cents
  };

  // minV..maxV = what the jack can do (SW3). seq = the number of the newest reading.
  void start(float minV, float maxV, uint32_t seq) {
    *this = VcoSweep{};
    minV_ = minV;
    maxV_ = maxV;
    state_ = State::Reference;
    go(0.0f, seq, 6, 8);
  }
  void stop() { state_ = State::Idle; }

  State state() const { return state_; }
  bool running() const { return state_ == State::Reference || state_ == State::Keys || state_ == State::Again; }
  float volts() const { return volts_; }       // put this on the jack
  int key() const { return key_; }             // being measured now (MIDI note)
  int zeroKey() const { return zero_; }        // the key that sounds at 0 V
  float zeroHz() const { return zeroHz_; }
  float drift() const { return drift_; }       // cents, end against start
  int low() const { return lo_; }              // the keys the jack can reach
  int high() const { return hi_; }
  const Result &result(int midi) const { return keys_[midi - LOW]; }
  float voltsOf(int midi) const { return (midi - zero_) / 12.0f; }
  int count(Key k) const {
    int n = 0;
    for (const auto &r : keys_) n += r.state == k;
    return n;
  }
  float worst(int *midi = nullptr) const {  // the largest error, with its sign
    float w = 0;
    for (int m = LOW; m <= HIGH; m++)
      if (result(m).state == Key::Ok && std::fabs(result(m).error) > std::fabs(w)) {
        w = result(m).error;
        if (midi) *midi = m;
      }
    return w;
  }

  // Every new reading (a new seq each time). true = the sweep has just ended (Done or Failed).
  bool feed(bool valid, float hz, uint32_t seq) {
    if (!running() || seq == lastSeq_) return false;
    lastSeq_ = seq;
    if ((int32_t)(seq - from_) < 0) return false;  // still settling
    if (valid && hz > 0) r_[good_++] = hz;
    if (++read_ < want_) return false;
    Result m = median();
    switch (state_) {
      case State::Reference:
        if (m.state != Key::Ok) return fail();
        zeroHz_ = m.hz;
        zero_ = (int)std::lround(69 + 12 * std::log2(zeroHz_ / 440.0f));
        // (a hair of room: 5.0 V must count as reachable)
        lo_ = std::max(LOW, zero_ + (int)std::ceil(minV_ * 12 - 0.01f));
        hi_ = std::min(HIGH, zero_ + (int)std::floor(maxV_ * 12 + 0.01f));
        if (lo_ > hi_) return fail();
        for (int k = LOW; k <= HIGH; k++)
          if (k < lo_ || k > hi_) keys_[k - LOW].state = Key::OutOfRange;
        state_ = State::Keys;
        toKey(lo_, seq, 6);
        return false;
      case State::Keys:
        if (m.state != Key::Ok && !retried_) {
          retried_ = true;
          go(volts_, seq, 2, want_);
          return false;
        }
        if (m.hz > 0) m.error = cents(m.hz, zeroHz_) - 100.0f * (key_ - zero_);
        keys_[key_ - LOW] = m;
        if (key_ < hi_) {
          toKey(key_ + 1, seq, 2);
        } else {
          state_ = State::Again;
          go(0.0f, seq, 6, 8);
        }
        return false;
      default:  // Again
        drift_ = m.hz > 0 ? cents(m.hz, zeroHz_) : 0;
        state_ = State::Done;
        return true;
    }
  }

  // The logfile: lines with "#" say how it was measured, then one line per key.
  std::string csv(const std::string &title) const {
    char b[160];
    std::string s;
    s.reserve(6000);
    s += "# " + title + "\n";
    snprintf(b, sizeof(b), "# key at 0 V: %d, %.3f Hz. drift during the sweep: %+.2f cents\n", zero_, zeroHz_, drift_);
    s += b;
    s += "# error: + = too high. correction_v = what to add to the V/oct voltage\n";
    s += "midi,note,volts,target_hz,measured_hz,error_cents,spread_cents,correction_v,state\n";
    static const char *N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const char *ST[] = {"not measured", "ok", "no signal", "not steady", "out of range"};
    for (int m = LOW; m <= HIGH; m++) {
      const Result &r = result(m);
      int n = snprintf(b, sizeof(b), "%d,%s%d,%.4f,%.3f,", m, N[m % 12], m / 12 - 1, voltsOf(m),
                       zeroHz_ * std::pow(2.0, (m - zero_) / 12.0));
      if (r.state == Key::Ok)
        snprintf(b + n, sizeof(b) - n, "%.3f,%.2f,%.2f,%.5f,ok\n", r.hz, r.error, r.spread, -r.error / 1200.0f);
      else
        snprintf(b + n, sizeof(b) - n, ",,,,%s\n", ST[(int)r.state]);
      s += b;
    }
    return s;
  }

 private:
  static float cents(float a, float b) { return 1200.0f * std::log2(a / b); }
  bool fail() {
    state_ = State::Failed;
    return true;
  }
  void toKey(int k, uint32_t seq, int settle) {
    key_ = k;
    retried_ = false;
    // A low note has few periods in one 0.25 s reading: take more of them
    go(voltsOf(k), seq, settle, zeroHz_ * std::pow(2.0f, voltsOf(k)) < 60 ? 8 : 4);
  }
  void go(float v, uint32_t seq, int settle, int want) {
    volts_ = v;
    lastSeq_ = seq;
    from_ = seq + 2 + settle;  // +1 is the reading running now: half old, half new pitch
    want_ = want;
    read_ = good_ = 0;
  }
  Result median() {
    Result m;
    m.state = Key::NoSignal;
    if (good_ * 4 < want_ * 3) return m;  // at least three quarters must be good
    std::sort(r_, r_ + good_);
    m.hz = good_ % 2 ? r_[good_ / 2] : (r_[good_ / 2 - 1] + r_[good_ / 2]) / 2;
    m.spread = cents(r_[good_ - 1], r_[0]);
    m.state = m.spread > MAX_SPREAD ? Key::Unsteady : Key::Ok;
    return m;
  }

  State state_ = State::Idle;
  Result keys_[KEYS];
  float minV_ = 0, maxV_ = 0, volts_ = 0, zeroHz_ = 0, drift_ = 0;
  int key_ = LOW, zero_ = 60, lo_ = LOW, hi_ = HIGH;
  bool retried_ = false;
  uint32_t lastSeq_ = 0, from_ = 0;
  int want_ = 0, read_ = 0, good_ = 0;
  float r_[8] = {};
};
