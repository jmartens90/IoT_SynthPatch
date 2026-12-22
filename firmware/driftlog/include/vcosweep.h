// vcosweep.h - v3.30: plays every piano key (A0..C8) on one oscillator and measures how far each
// one is off. Plain C++ (no Arduino code), so it is tested on a PC (tools/test_vcosweep.cpp).
//
// The octave calibration (vcocal.h) looks at 5 octaves to tell you which trimmer to turn. This
// one looks at all the notes, to write down what is left after the trimmers.
//
// How it goes (SweepPage in ui.cpp drives it: put volts() on the jack, hand over every reading):
//   1. 0 V (1 V when SW3 is at 0..10 V: 0 V is the edge there). The pitch is the reference, so the oscillator does not have to be tuned to a
//      particular note first: the nearest key is taken as "the key at 0 V".
//   2. Every key the jack can reach, from low to high: wait until the pitch has settled, then
//      take the median of some readings. A bad key (no signal, or not steady) gets a 2nd try.
//   3. 0 V again: how far the oscillator drifted during the sweep (it is still warming up?).
//
// error of a key = 1200 * log2(hz / hz at 0 V) - 100 * (semitones above the key at 0 V)
// + = too high. The voltage that would put it right is -error / 1200.
//
// v3.32: a key within 50 mV of the lowest or highest voltage, or one whose DAC code had to be
// limited, is still measured and written down, but marked (Edge / Clipped) and used for nothing:
// there you measure the end of the DAC, not the oscillator. correction() is the only way to get
// a number for a correction table, and it says no for those keys.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <functional>
#include <new>

#include "voctcode.h"

class VcoSweep {
 public:
  static constexpr int KEY_LO = 21, KEY_HI = 108, KEYS = KEY_HI - KEY_LO + 1;  // A0..C8 as MIDI notes
  static constexpr float MAX_SPREAD = 5.0f;  // cents between the readings of one key: more = not steady
  enum class State : uint8_t { Idle, Reference, Keys, Again, Done, Failed };
  enum class Key : uint8_t { Todo, Ok, NoSignal, Unsteady, OutOfRange, Edge, Clipped };
  struct Result {
    Key state = Key::Todo;
    float hz = 0, error = 0, spread = 0;  // Hz, cents, cents
    float applied = 0;                    // volts on the jack: the voltage of the key + the correction
    voctcode::Code dac;                   // what the DAC was asked for
  };
  using Dac = std::function<voctcode::Code(float)>;  // volts -> DAC code of this jack
  using Add = std::function<float(float)>;  // volts of a key -> correction to add (vcotable.h)
  struct Octaves {   // how wide the octaves are, over every pair of good keys 12 semitones apart
    int pairs = 0;
    float mean = 0, lowest = 0, highest = 0;  // cents, 0 = exactly an octave, + = too wide
  };

  // Back to the beginning. Built again in its own place ("placement new"): `*this = VcoSweep{}` would
  // first make a 2 KB copy on the stack, and the screen task has only 8 KB.
  void reset() {
    this->~VcoSweep();
    new (this) VcoSweep();
  }
  // minV..maxV = what the jack can do (SW3). seq = the number of the newest reading.
  void start(float minV, float maxV, uint32_t seq, Dac dac = nullptr,
             float margin = voctcode::MARGIN, Add add = nullptr) {
    reset();
    minV_ = minV;
    maxV_ = maxV;
    dac_ = dac;
    margin_ = margin;
    add_ = add;  // none = a raw sweep: nothing is corrected
    refV_ = voctcode::tuneVolts(minV < 0);
    state_ = State::Reference;
    go(refV_, seq, 6, 8);
  }
  void stop() { state_ = State::Idle; }

  State state() const { return state_; }
  bool running() const { return state_ == State::Reference || state_ == State::Keys || state_ == State::Again; }
  float volts() const { return volts_; }       // the voltage that belongs to the key
  float jackVolts() const { return add_ ? volts_ + add_(volts_) : volts_; }  // put this on the jack
  bool corrected() const { return (bool)add_; }
  int key() const { return key_; }             // being measured now (MIDI note)
  int zeroKey() const { return zero_; }        // the key that sounds at 0 V
  float zeroHz() const { return zeroHz_; }
  float drift() const { return drift_; }       // cents, end against start
  int low() const { return lo_; }              // the keys the jack can reach
  int high() const { return hi_; }
  const Result &result(int midi) const { return keys_[midi - KEY_LO]; }
  float voltsOf(int midi) const { return (midi - zero_) / 12.0f; }
  float refVolts() const { return refV_; }     // where the reference is measured
  bool usable(int midi) const { return midi >= KEY_LO && midi <= KEY_HI && result(midi).state == Key::Ok; }
  // What to add to the voltage of a key. false = this key must not be used for a correction.
  bool correction(int midi, float &volts) const {
    if (!usable(midi)) return false;
    volts = -result(midi).error / 1200.0f;
    return true;
  }
  // The octave from this key to the one 12 higher, in cents too wide. false = one of them is no good.
  bool octaveError(int midi, float &ct) const {
    if (!usable(midi) || !usable(midi + 12)) return false;
    ct = result(midi + 12).error - result(midi).error;
    return true;
  }
  Octaves octaves(int from = KEY_LO, int to = KEY_HI) const {  // from..to = the lower key of the pairs
    Octaves o;
    for (int m = from; m <= to; m++) {
      float e;
      if (!octaveError(m, e)) continue;
      o.lowest = o.pairs ? std::min(o.lowest, e) : e;
      o.highest = o.pairs ? std::max(o.highest, e) : e;
      o.mean += e;
      o.pairs++;
    }
    if (o.pairs) o.mean /= o.pairs;
    return o;
  }
  int count(Key k) const {
    int n = 0;
    for (const auto &r : keys_) n += r.state == k;
    return n;
  }
  float worst(int *midi = nullptr) const {  // the largest error, with its sign
    float w = 0;
    for (int m = KEY_LO; m <= KEY_HI; m++)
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
        zeroHz_ = m.hz / std::pow(2.0f, refV_);
        zero_ = (int)std::lround(69 + 12 * std::log2(zeroHz_ / 440.0f));
        // (a hair of room: 5.0 V must count as reachable)
        lo_ = std::max(KEY_LO, zero_ + (int)std::ceil(minV_ * 12 - 0.01f));
        hi_ = std::min(KEY_HI, zero_ + (int)std::floor(maxV_ * 12 + 0.01f));
        if (lo_ > hi_) return fail();
        for (int k = KEY_LO; k <= KEY_HI; k++)
          if (k < lo_ || k > hi_) keys_[k - KEY_LO].state = Key::OutOfRange;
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
        m.applied = jackVolts();
        m.dac = dac_ ? dac_(m.applied) : voctcode::toCode(6553.6f, 0, minV_ < 0, m.applied);
        // Steady, but at the end of what the DAC can do: keep the reading, never use it
        if (m.state == Key::Ok) {
          if (m.dac.clip()) m.state = Key::Clipped;
          else if (voctcode::nearLimit(m.applied, minV_, maxV_, margin_)) m.state = Key::Edge;
        }
        keys_[key_ - KEY_LO] = m;
        if (key_ < hi_) {
          toKey(key_ + 1, seq, 2);
        } else {
          state_ = State::Again;
          go(refV_, seq, 6, 8);
        }
        return false;
      default:  // Again
        drift_ = m.hz > 0 ? cents(m.hz, zeroHz_ * std::pow(2.0f, refV_)) : 0;
        state_ = State::Done;
        return true;
    }
  }

  // The logfile: lines with "#" say how it was measured, then one line per key.
  std::string csv(const std::string &title) const {
    char b[200];
    std::string s;
    s.reserve(10000);
    s += "# " + title + "\n";
    snprintf(b, sizeof(b), "# key at 0 V: %d, %.3f Hz. drift during the sweep: %+.2f cents\n", zero_, zeroHz_, drift_);
    s += b;
    s += "# error: + = too high. correction_v = what to add to the V/oct voltage\n";
    snprintf(b, sizeof(b), "# reference measured at %.2f V. Keys within %.0f mV of %.0f or %.0f V are marked and not used\n",
             refV_, margin_ * 1000, minV_, maxV_);
    s += b;
    s += corrected() ? "# correction table: ON (a check, not used to make a table)\n" : "# correction table: off (raw)\n";
    const Octaves all = octaves();
    snprintf(b, sizeof(b), "# octaves: %+.2f cents on average over %d pairs (%+.2f .. %+.2f)\n", all.mean, all.pairs,
             all.lowest, all.highest);
    s += b;
    s += "# octave_cents: how much too wide the octave from this key up is. dac_wanted: the code before limiting to 0..65535\n";
    s += "midi,note,volts,target_hz,measured_hz,error_cents,spread_cents,correction_v,state,octave_cents,dac_code,dac_wanted,clip,applied_v\n";
    static const char *N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const char *ST[] = {"not measured", "ok", "no signal", "not steady", "out of range", "excluded: voltage limit", "excluded: DAC clipped"};
    for (int m = KEY_LO; m <= KEY_HI; m++) {
      const Result &r = result(m);
      int n = snprintf(b, sizeof(b), "%d,%s%d,%.4f,%.3f,", m, N[m % 12], m / 12 - 1, voltsOf(m),
                       zeroHz_ * std::pow(2.0, (m - zero_) / 12.0));
      // What was measured is always written, also for keys that are not used
      if (r.hz > 0) n += snprintf(b + n, sizeof(b) - n, "%.3f,%.2f,%.2f,", r.hz, r.error, r.spread);
      else n += snprintf(b + n, sizeof(b) - n, ",,,");
      float x;
      if (correction(m, x)) n += snprintf(b + n, sizeof(b) - n, "%.5f", x);
      n += snprintf(b + n, sizeof(b) - n, ",%s,", ST[(int)r.state]);
      if (octaveError(m, x)) n += snprintf(b + n, sizeof(b) - n, "%.2f", x);
      if (r.state == Key::Todo || r.state == Key::OutOfRange)
        snprintf(b + n, sizeof(b) - n, ",,,,\n");
      else
        snprintf(b + n, sizeof(b) - n, ",%u,%ld,%s,%.5f\n", (unsigned)r.dac.code(), (long)r.dac.wanted,
                 r.dac.clip() > 0 ? "high" : r.dac.clip() < 0 ? "low" : "no", r.applied);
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
  Dac dac_;
  Add add_;
  float margin_ = voctcode::MARGIN;
  float refV_ = 0, minV_ = 0, maxV_ = 0, volts_ = 0, zeroHz_ = 0, drift_ = 0;
  int key_ = KEY_LO, zero_ = 60, lo_ = KEY_LO, hi_ = KEY_HI;
  bool retried_ = false;
  uint32_t lastSeq_ = 0, from_ = 0;
  int want_ = 0, read_ = 0, good_ = 0;
  float r_[8] = {};
};
