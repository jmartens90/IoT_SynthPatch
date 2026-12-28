// vcotable.h - v3.33: the correction table of one oscillator, made from a raw piano sweep.
// Plain C++ (no Arduino code), tested with tools/test_vcosweep.cpp.
//
//   volts on the jack = pitch volts + tuning corrections + table.volts(pitch volts)
//
// The table has one entry per piano key: how much to ADD so that this key is in tune. In between
// (pitch bend) it draws a straight line. It is only right for the situation it was measured in:
// the note at 0 V, the SW3 range and the jack. If one of those changes it does not fit any more
// and gives 0, until you set it back or measure again.
#pragma once
#include "vcosweep.h"

struct VcoTable {
  static constexpr int KEY_LO = VcoSweep::KEY_LO, KEYS = VcoSweep::KEYS;
  static constexpr float MAX_CENTS = 200;  // more than this is a wrong patch, not an oscillator
  uint8_t version = 1;
  uint8_t zeroNote = 0;  // 0 = no table
  uint8_t bipolar = 0, swapped = 0;
  int16_t add100[KEYS] = {};  // 1/100 cent to add per key

  bool empty() const { return zeroNote == 0; }
  bool fits(int zero, bool bi, bool sw) const {
    return !empty() && version == 1 && zeroNote == zero && (bipolar != 0) == bi && (swapped != 0) == sw;
  }
  // The volts to add at this pitch voltage (0 V = zeroNote)
  float volts(float pitchV) const {
    if (empty()) return 0;
    float at = pitchV * 12 + zeroNote - KEY_LO;
    at = at < 0 ? 0 : at > KEYS - 1 ? KEYS - 1 : at;  // outside the piano: as the last key
    const int i = std::min((int)at, KEYS - 2);
    const float ct = add100[i] + (add100[i + 1] - add100[i]) * (at - i);
    return ct / 120000.0f;
  }

  // Makes the table. "" = done, otherwise why it can't be used (and `out` is left alone).
  static std::string make(const VcoSweep &s, int zero, bool bi, bool sw, VcoTable &out) {
    if (s.state() != VcoSweep::State::Done) return "no complete sweep";
    if (s.corrected()) return "sweep was corrected already";  // it would be applied twice
    if (std::fabs(s.drift()) > 3) return "it drifted too much";
    if (s.zeroKey() != zero) return "not tuned to the 0 V note";
    if (s.count(VcoSweep::Key::Ok) < 36) return "too few good keys";
    VcoTable t;
    t.zeroNote = (uint8_t)zero;
    t.bipolar = bi;
    t.swapped = sw;
    int last = -1;  // the last good key
    for (int i = 0; i < KEYS; i++) {
      float v;
      if (!s.correction(KEY_LO + i, v)) continue;  // bad, clipped, at the edge: never in the table
      const float ct = v * 1200;
      if (std::fabs(ct) > MAX_CENTS) return "errors too large: check the patch";
      t.add100[i] = (int16_t)std::lround(ct * 100);
      // Fill the gap since the last good key: a straight line, or flat before the first one
      for (int k = last + 1; k < i; k++)
        t.add100[k] = last < 0 ? t.add100[i]
                               : (int16_t)std::lround(t.add100[last] + (t.add100[i] - t.add100[last]) * float(k - last) / (i - last));
      last = i;
    }
    for (int k = last + 1; k < KEYS; k++) t.add100[k] = t.add100[last];
    out = t;
    return "";
  }
};
