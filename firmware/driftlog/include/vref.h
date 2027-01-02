// v3.68 The reference voltage of the tuner. You tune an oscillator at a voltage you are sure of: 0 V, or a whole number
// of octaves from it (-3 .. +4 V). As long as it is on, that V/oct jack hears nothing else: no patch, MIDI, sequencer,
// modulation, offset or oscillator correction. Only the calibration of the DAC itself stays, that makes 1 V really 1 V.
//
//   reference note = the note at 0 V + 12 * volts        (1 V per octave, 12 semitones per octave)
//   cents          = 1200 * log2(measured / expected)
//
// Nothing here is saved, so after letting go (or a power cut) the patch is back as it was.
//
// This file is only the maths and the rules (who has it, when does it stop): tested with tools/test_vref.cpp.
// src/vref.cpp does it on the real jacks.
#pragma once
#include <cmath>
#include <cstdint>

namespace vref {
constexpr int MIN_V = -3, MAX_V = 4;                 // volts
constexpr uint32_t WEB_GONE_MS = 15000;           // the web page says "still here" more often than this
constexpr uint32_t FORGOTTEN_MS = 60 * 60 * 1000;  // nobody changed anything for an hour

inline int lowest(bool bipolar) { return bipolar ? MIN_V : 0; }  // SW3 at 0..10 V has no voltage under 0
inline int noteAt(int zeroNote, int volts) { return zeroNote + 12 * volts; }
inline float hzOf(int note) { return 440.0f * std::pow(2.0f, (note - 69) / 12.0f); }
inline float centsOff(float hz, float expected) {
  return hz > 0 && expected > 0 ? 1200.0f * std::log2(hz / expected) : NAN;
}

enum class Owner : uint8_t { Nobody, Module, Web };  // who switched it on: leaving that tuner lets go
enum Taker : uint8_t { TEST = 1, CALIBRATION = 2 };  // who needs the jacks more than the tuner

struct State {
  uint8_t mask = 0;  // bit 0 = V/oct A, bit 1 = V/oct B, 0 = the tuner only listens
  int8_t volts = 0;
  Owner owner = Owner::Nobody;
  const char *why = "";  // why it stopped by itself
  bool holds(int o) const { return mask >> o & 1; }
};

class Keeper {
 public:
  const State &state() const { return s_; }
  const char *busy() const {
    return taken_ & TEST ? "A test has the jacks. Stop it first"
           : taken_      ? "Close calibration or sweep first"
                         : "";
  }
  // "" = done, else why not (then nothing changed). mask 0 = let go
  const char *set(int mask, int volts, Owner who, uint32_t now, bool bipolar) {
    if (!mask) return letGo(""), "";
    if (mask < 0 || mask > 3) return "Choose V/oct A, B or both";
    if (*busy()) return busy();
    if (volts < MIN_V || volts > MAX_V) return "The reference goes from -3 to +4 V";
    if (volts < lowest(bipolar)) return "SW3 is set to 0..10 V: that has no voltage under 0";
    s_.mask = (uint8_t)mask;
    s_.volts = (int8_t)volts;
    s_.owner = who;
    s_.why = "";
    changed_ = beat_ = now;
    bipolar_ = bipolar;
    return "";
  }
  void beat(uint32_t now) { beat_ = now; }  // the web page is still open
  void leave(Owner who) {                   // that tuner was closed
    if (s_.owner == who) letGo("");
  }
  void take(Taker t) {  // a test or a calibration starts: that one goes first
    taken_ |= t;
    if (s_.mask) letGo(t == TEST ? "Let go: a test needs the V/oct jacks" : "Let go: calibration or sweep opened");
  }
  void give(Taker t) { taken_ &= ~t; }
  void check(uint32_t now, bool bipolar) {  // a few times per second
    if (!s_.mask) return;
    if (bipolar != bipolar_) letGo("Let go: the SW3 setting was changed");
    else if (s_.owner == Owner::Web && now - beat_ > WEB_GONE_MS) letGo("Let go: the web page was closed");
    else if (now - changed_ > FORGOTTEN_MS) letGo("Let go: it was on for an hour");
  }

 private:
  void letGo(const char *why) {
    s_.mask = 0;
    s_.owner = Owner::Nobody;
    s_.why = why;
  }
  State s_;
  uint8_t taken_ = 0;
  bool bipolar_ = true;
  uint32_t changed_ = 0, beat_ = 0;
};
}  // namespace vref
