// switcher.h - rules that go to another patch or another sequencer bank by themselves (v3.52).
// Plain C++ (no Arduino code), tested on a PC with tools/test_switcher.cpp.
//
//   When  GATE 3          goes high                    -> next patch
//   When  the downbeat    comes for the 16th time      -> bank 2 of sequencer 1
//   When  CV 5            goes above 4 V, while button 2 is on  -> patch 3 of the patch bay
//
// Every source is first made into on / off: a gate already is, a voltage or a MIDI control is "on"
// above its level. So the conditions (goes on, goes off, twice, held, every n times) work for all of them.
//
// The rules belong to the module, not to a patch: a rule must still be there after it loaded another one.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "patch.h"

namespace switcher {

constexpr int RULES = 8;

enum class Source : uint8_t { None, Trigger, CvOut, Key, Control, COUNT };  // Trigger: a TRIG_...; Key / Control: MIDI
enum class When : uint8_t { GoesOn, GoesOff, Twice, Held, Every, COUNT };
enum class Target : uint8_t { Patch, Seq1, Seq2, AllBanks, COUNT };  // AllBanks: both sequencers and the drums
constexpr int TO_NEXT = 0, TO_PREV = 1, TO_FIRST = 2;                // from 2: number 1, 2, 3 ...
constexpr int MAX_PATCH = 32;                                        // as many as fit in the patch bay

struct Rule {
  Source source = Source::None;
  uint8_t which = 0;                 // the trigger, the CV jack 0..7, the key or the control number
  int16_t level = 10;                // CvOut: tenths of a volt. Control: 0..127
  When when = When::GoesOn;
  uint8_t n = 2;                     // Held: seconds. Every: how many times
  uint8_t only = patch::TRIG_NONE;   // only while this trigger source is high
  Target target = Target::Patch;
  uint8_t to = TO_NEXT;

  bool operator==(const Rule &o) const {
    return source == o.source && which == o.which && level == o.level && when == o.when && n == o.n &&
           only == o.only && target == o.target && to == o.to;
  }
};

inline bool valid(const Rule &r) {
  if (r.source >= Source::COUNT || r.when >= When::COUNT || r.target >= Target::COUNT) return false;
  if (r.source == Source::Trigger && r.which >= patch::TRIG_COUNT) return false;
  if (r.source == Source::CvOut && r.which >= patch::NUM_OUT) return false;
  if (r.which > 127 || r.level < -100 || r.level > 127 || r.n < 1 || r.n > 64 || r.only >= patch::TRIG_COUNT) return false;
  return r.to < TO_FIRST + (r.target == Target::Patch ? MAX_PATCH : patch::SEQ_BANKS);
}

// A rule as text: "1,2,10,0,2,62,0,0", in the order of the struct
inline std::string toText(const Rule &r) {
  char b[64];
  std::snprintf(b, sizeof b, "%d,%d,%d,%d,%d,%d,%d,%d", (int)r.source, r.which, r.level, (int)r.when, r.n, r.only, (int)r.target, r.to);
  return b;
}
inline bool fromText(const std::string &t, Rule &out) {
  long v[8];
  const char *p = t.c_str();
  for (int i = 0; i < 8; i++) {
    char *end;
    v[i] = std::strtol(p, &end, 10);
    if (end == p || (i < 7 && *end != ',') || v[i] < (i == 2 ? -100 : 0) || v[i] > 255) return false;
    p = end + 1;
  }
  Rule r;
  r.source = (Source)v[0], r.which = (uint8_t)v[1], r.level = (int16_t)v[2], r.when = (When)v[3], r.n = (uint8_t)v[4];
  r.only = (uint8_t)v[5], r.target = (Target)v[6], r.to = (uint8_t)v[7];
  if (!valid(r)) return false;
  out = r;
  return true;
}

// Decides at which moment one rule does its thing.
class Watch {
 public:
  void set(const Rule &r) {
    if (r == r_) return;
    r_ = r;
    fresh_ = true;
  }
  const Rule &rule() const { return r_; }

  // value = 0 / 1 for a gate or key, volts for a CV, 0..127 for a control. True = now.
  bool tick(uint32_t ms, float value, bool allowed) {
    if (r_.source == Source::None) return false;
    const bool on = isOn(value);
    if (fresh_) {  // a new rule on a gate that is already high waits for the next time
      fresh_ = false;
      was_ = on;
      done_ = on;
      count_ = 0;
      tapped_ = false;
      return false;
    }
    const bool up = on && !was_, down = !on && was_;
    was_ = on;
    if (up) since_ = ms, done_ = false;
    bool go = false;
    switch (r_.when) {
      case When::GoesOn: go = up; break;
      case When::GoesOff: go = down; break;
      case When::Twice:
        if (up) {
          go = tapped_ && ms - tapMs_ <= TWICE_MS;
          tapped_ = !go;  // a third press starts a new pair
          tapMs_ = ms;
        }
        break;
      case When::Held:
        if (on && !done_ && ms - since_ >= r_.n * 1000u) go = done_ = true;
        break;
      case When::Every:
        if (up && allowed && ++count_ >= r_.n) go = true, count_ = 0;  // only counts while it may
        break;
      default: break;
    }
    return go && allowed;
  }

 private:
  static constexpr uint32_t TWICE_MS = 500;
  // A voltage that hangs around its level would switch on and off all the time: it has to come back
  // a bit further than the level before it is "off" again.
  bool isOn(float v) const {
    if (r_.source == Source::CvOut) return v > r_.level / 10.0f - (was_ ? 0.2f : 0);
    if (r_.source == Source::Control) return v > r_.level - (was_ ? 3 : 0);
    return v > 0.5f;
  }
  Rule r_;
  bool fresh_ = true, was_ = false, done_ = false, tapped_ = false;
  uint32_t since_ = 0, tapMs_ = 0;
  int count_ = 0;
};

}  // namespace switcher
