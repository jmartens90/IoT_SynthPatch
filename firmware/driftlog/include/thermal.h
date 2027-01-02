// Thermal compensation (v3.59): keeps an oscillator in tune over all 88 keys while the temperature changes.
//
// Measuring for two days showed that three things make a note wrong:
//   1. the whole oscillator moves (all notes the same)       -> C4 is measured now and then: `reference`
//   2. every key has its own small fixed error               -> a table with 88 numbers:     `fixed`
//   3. warmer = the octaves get narrower                     -> one number per oscillator:   `thermal`
// The error we expect is the sum of the three, and the jack gets that much LESS voltage (1200 ct = 1 V).
//
//   thermal = scale (ct per octave per degree) x octaves from C4 x (temperature - reference temperature)
//
// C4 has 0 octaves, so 2 and 3 never move C4 itself: nothing is corrected twice.
// v3.61: and on top of those a scale TRIM per oscillator: how many cents per octave to make wider (+) or narrower
// (-). It is for when somebody turned the SCALE screw after the table was made. include/quickcal.h measures it.
// Only maths here, tested on a PC with tools/test_thermal.cpp. src/thermalcal.cpp keeps the table.
#pragma once
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "thermal_table.h"

namespace thermal {
constexpr int KEYS = 88, FIRST = 21, LAST_KEY = 108, REF = 60, OSCS = 2;

struct Table {  // one oscillator
  float refTemp, scale;
  float error[KEYS];  // cents against C4 at refTemp. Positive = sharp
};
// The whole calibration. It is also written to files like this, so only add things at the end.
struct Cal {
  uint32_t magic;
  char name[24];
  float trainLo, trainHi;  // the temperatures it was measured at. Outside of them it is a guess
  Table osc[OSCS];
  uint32_t sum;  // checksum of everything above: also tells two versions apart
};
constexpr uint32_t MAGIC = 0x314C4354;  // "TCL1"
static_assert(sizeof(Cal) == 36 + 2 * 360 + 4, "file layout");

inline uint32_t sumOf(const Cal &c) {  // FNV-1a
  uint32_t h = 2166136261u;
  const uint8_t *p = (const uint8_t *)&c;
  for (size_t i = 0; i < offsetof(Cal, sum); i++) h = (h ^ p[i]) * 16777619u;
  return h;
}
inline void seal(Cal &c) { c.magic = MAGIC, c.sum = sumOf(c); }
inline void builtin(Cal &c) {
  memset(&c, 0, sizeof c);
  snprintf(c.name, sizeof c.name, "scale-ab-20261229");
  c.trainLo = 22.58f, c.trainHi = 24.52f;
  for (int o = 0; o < OSCS; o++) {
    c.osc[o].refTemp = FIT_REF_TEMP, c.osc[o].scale = FIT_SCALE[o];
    std::copy(FIT_ERROR[o], FIT_ERROR[o] + KEYS, c.osc[o].error);
  }
  seal(c);
}
// "" = fine to use, else what is wrong
inline const char *check(const Cal &c) {
  if (c.magic != MAGIC || c.sum != sumOf(c)) return "the file is damaged";
  if (!(c.trainLo < c.trainHi)) return "the training temperatures are wrong";
  for (const Table &t : c.osc) {
    if (!(t.refTemp > -20 && t.refTemp < 60)) return "the reference temperature is not possible";
    if (!(std::fabs(t.scale) <= 50)) return "the scale coefficient is not possible";
    for (float e : t.error)
      if (!(std::fabs(e) <= 300)) return "an error is more than 300 cents";  // (NAN also ends up here)
    if (std::fabs(t.error[REF - FIRST]) > 0.5f) return "the errors must be against C4, so C4 itself must be 0";
  }
  return "";
}
inline std::string idOf(const Cal &c) {
  char b[40];
  snprintf(b, sizeof b, "%.23s-%08lx", c.name, (unsigned long)c.sum);
  return b;
}

// ---- how much to correct
// The table says how wrong a key is at ITS voltage. But the corrected jack gives another voltage, and there the
// oscillator is a little more or less wrong. That is (correction in volts) x (error per octave): nothing in a
// warm room, but 1 to 4 cents when it is 5 to 8 degrees colder.
//   exact = false: the plain formula, the table and the scale at the key itself
//   exact = true:  the same numbers, looked up at the voltage that the jack really gets. The answer changes that
//                  voltage again, so it is done a few times until it stands still.
struct Options {
  float limitCt = 600;    // never correct more than this
  bool beyond = true;     // false: outside the training range use the temperature at its edge (and say so)
  bool exact = false;     // see below
};
struct Correction {  // all in cents of expected ERROR; the voltage goes the other way
  float used = NAN;  // the temperature it was calculated with
  float reference = 0, fixed = 0, thermal = 0;
  float trim = 0;    // v3.61: this one is a correction, not an error, so its sign is the other way
  float total = 0;   // what is really applied, after the limit: trim - (reference + fixed + thermal)
  bool clipped = false, extrapolated = false, edge = false, noTemp = false, noReference = false, exact = false;
  float volts() const { return total / 1200; }
  float predicted() const { return reference + fixed + thermal - trim; }
};
// key may be in between two keys (pitch bend, glide): then a straight line between them.
// tempC / referenceCt = NAN: not known, that part is left out. Outside the piano nothing is known: no correction.
// slope = other numbers than those of the table (thermalcal.cpp glides them)
struct Slope {
  float scale, refTemp, trim;
};
inline Correction correct(const Cal &c, const Options &opt, int osc, float key, float tempC, float referenceCt, const Slope &slope) {
  Correction r;
  if (osc < 0 || osc >= OSCS || !std::isfinite(key)) return r;
  r.noReference = !std::isfinite(referenceCt);
  if (!r.noReference) r.reference = referenceCt;
  r.noTemp = !std::isfinite(tempC);
  const Table &t = c.osc[osc];
  const bool inside = key >= FIRST && key <= LAST_KEY;
  if (inside && !r.noTemp) {
    r.extrapolated = tempC < c.trainLo || tempC > c.trainHi;
    r.edge = r.extrapolated && !opt.beyond;
    r.used = r.edge ? std::min(c.trainHi, std::max(c.trainLo, tempC)) : tempC;
  }
  r.exact = opt.exact;
  float look = key;  // where to look it up
  for (int turn = 0; turn < (opt.exact ? 5 : 1); turn++) {
    if (inside) {
      const float at = std::min((float)KEYS - 1, std::max(0.0f, look - FIRST));
      const int i = std::min((int)at, KEYS - 2);
      r.fixed = t.error[i] + (t.error[i + 1] - t.error[i]) * (at - i);
      if (!r.noTemp) r.thermal = slope.scale * (look - REF) / 12 * (r.used - slope.refTemp);
      r.trim = slope.trim * (look - REF) / 12;
    }
    r.total = -r.predicted();
    if (std::fabs(r.total) > opt.limitCt) r.total = std::copysign(opt.limitCt, r.total), r.clipped = true;
    look = key + r.total / 100;  // 100 cents = 1 key
  }
  return r;
}
inline Correction correct(const Cal &c, const Options &opt, int osc, float key, float tempC, float referenceCt, float trimCt = 0) {
  if (osc < 0 || osc >= OSCS) return Correction();
  return correct(c, opt, osc, key, tempC, referenceCt, Slope{c.osc[osc].scale, c.osc[osc].refTemp, trimCt});
}

// ---- v3.61 what you change by hand, or with Quick Cal. The imported table itself never changes.
constexpr float MAX_TRIM = 30, MAX_COEF = 10, MIN_REF = 5, MAX_REF = 45;
struct Adjust {
  float trim[OSCS] = {0, 0};        // cents per octave
  float coef[OSCS] = {NAN, NAN};    // cents per octave per degree. NAN = as in the table
  float refTemp[OSCS] = {NAN, NAN};
  bool operator==(const Adjust &b) const {
    auto same = [](float x, float y) { return x == y || (std::isnan(x) && std::isnan(y)); };
    for (int o = 0; o < OSCS; o++)
      if (!same(trim[o], b.trim[o]) || !same(coef[o], b.coef[o]) || !same(refTemp[o], b.refTemp[o])) return false;
    return true;
  }
  void limit() {
    auto in = [](float &v, float lo, float hi) { v = std::min(hi, std::max(lo, v)); };
    for (int o = 0; o < OSCS; o++) {
      if (!std::isfinite(trim[o])) trim[o] = 0;
      in(trim[o], -MAX_TRIM, MAX_TRIM);
      if (std::isinf(coef[o])) coef[o] = NAN;
      if (std::isinf(refTemp[o])) refTemp[o] = NAN;
      if (!std::isnan(coef[o])) in(coef[o], -MAX_COEF, MAX_COEF);
      if (!std::isnan(refTemp[o])) in(refTemp[o], MIN_REF, MAX_REF);
    }
  }
};
inline Slope slopeOf(const Cal &c, const Adjust &a, int o) {
  return {std::isnan(a.coef[o]) ? c.osc[o].scale : a.coef[o], std::isnan(a.refTemp[o]) ? c.osc[o].refTemp : a.refTemp[o], a.trim[o]};
}
// The table with another coefficient or reference temperature filled in (a test keeps such a copy). The trim is NOT in it
inline void fill(Cal &c, const Adjust &a) {
  for (int o = 0; o < OSCS; o++) {
    const Slope s = slopeOf(c, a, o);
    c.osc[o].scale = s.scale, c.osc[o].refTemp = s.refTemp;
  }
  seal(c);
}
// Works the trim into the 88 numbers, for a new table. The trim must be 0 when that table is used, or it counts twice
inline void bake(Cal &c, const Adjust &a) {
  fill(c, a);
  for (int o = 0; o < OSCS; o++) {
    Table &t = c.osc[o];
    // (the file has one reference temperature for both, so the second one is calculated to that of the first)
    const float perOct = t.scale * (c.osc[0].refTemp - t.refTemp) - a.trim[o];
    t.refTemp = c.osc[0].refTemp;
    for (int i = 0; i < KEYS; i++) t.error[i] += perOct * (FIRST + i - REF) / 12;
  }
  seal(c);
}

// ---- the temperature: a sensor is a bit restless and can fail, an oscillator is slow
class Temperature {
 public:
  static constexpr uint32_t HOLD_MS = 600000;  // the sensor is gone: this long the last value is still good
  float tauS = 60;                             // smoothing, 0 = none

  void add(bool ok, float c, uint32_t ms) {
    if (!ok || !std::isfinite(c) || c < -30 || c > 80) return;
    // One value that jumps 3 degrees is a glitch, four in a row are the truth
    if (have_ && std::fabs(c - raw_) > 3 && ++odd_ < 4) return;
    odd_ = 0;
    const float dt = have_ ? (ms - ms_) / 1000.0f : 0;
    filtered_ = !have_ || tauS <= 0 || dt > 300 ? c : filtered_ + (c - filtered_) * (1 - std::exp(-dt / tauS));
    raw_ = c, ms_ = ms;
    if (!have_) at_[0] = {ms, filtered_}, n_ = 1;
    have_ = true;
    if (ms - at_[(n_ - 1) % PAST].ms >= 30000) at_[n_++ % PAST] = {ms, filtered_};
    if (n_ >= 2 * PAST) n_ -= PAST;  // (keeps the place in the ring, and stays small)
  }
  bool fresh(uint32_t ms) const { return have_ && ms - ms_ < 10000; }
  float raw(uint32_t ms) const { return fresh(ms) ? raw_ : NAN; }
  float filtered(uint32_t ms) const { return have_ && ms - ms_ < HOLD_MS ? filtered_ : NAN; }
  // Degrees per minute over the last 5 minutes. NAN = not known yet
  float rate() const {
    if (n_ < 3) return NAN;
    const Past &a = at_[n_ > PAST ? n_ % PAST : 0], &b = at_[(n_ - 1) % PAST];
    return b.ms - a.ms < 50000 ? NAN : (b.c - a.c) / ((b.ms - a.ms) / 60000.0f);
  }

 private:
  static constexpr int PAST = 11;
  struct Past {
    uint32_t ms;
    float c;
  } at_[PAST] = {};
  int n_ = 0, odd_ = 0;
  bool have_ = false;
  float raw_ = NAN, filtered_ = NAN;
  uint32_t ms_ = 0;
};
constexpr float STABLE = 0.02f;  // degrees per minute
inline const char *trend(float rate) { return std::isnan(rate) ? "" : rate > STABLE ? "warming" : rate < -STABLE ? "cooling" : "stable"; }

// ---- the CSV, the same columns as the file of the first fit. Two more are allowed: train_min_c, train_max_c
constexpr const char *CSV_HEAD =
    "midi,note,reference_temp_c,vco1_error_ct,vco2_error_ct,vco1_scale_ct_per_oct_per_c,vco2_scale_ct_per_oct_per_c,train_min_c,train_max_c\n";
inline std::string csvLine(const Cal &c, int i) {
  static const char *N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  char b[160];
  const int k = FIRST + i;
  snprintf(b, sizeof b, "%d,%s%d,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g\n", k, N[k % 12], k / 12 - 1, c.osc[0].refTemp, c.osc[0].error[i],
           c.osc[1].error[i], c.osc[0].scale, c.osc[1].scale, c.trainLo, c.trainHi);
  return b;
}
// Reads a whole file. "" = `out` is the new table; else what is wrong, and `out` was not touched.
inline std::string parse(const char *text, const char *name, Cal &out) {
  enum { MIDI, TEMP, E1, E2, S1, S2, LO, HI, COLS };
  static const char *NAMES[COLS] = {"midi", "reference_temp_c", "vco1_error_ct", "vco2_error_ct", "vco1_scale_ct_per_oct_per_c",
                                    "vco2_scale_ct_per_oct_per_c", "train_min_c", "train_max_c"};
  int place[COLS];
  std::fill(place, place + COLS, -1);
  if (!strncmp(text, "\xEF\xBB\xBF", 3)) text += 3;  // Excel puts this in front
  bool seen[KEYS] = {}, head = false;
  int rows = 0, lineNo = 0;
  float first[COLS] = {};
  static Cal n;  // (too big for the stack of a small task. Only the web task comes here)
  memset(&n, 0, sizeof n);
  char msg[96];
  auto wrong = [&](const char *what) {
    snprintf(msg, sizeof msg, "Line %d: %s", lineNo, what);
    return std::string(msg);
  };
  char sep = ',';
  while (*text) {
    const char *end = text + strcspn(text, "\r\n");
    std::string line(text, end);
    text = end + strspn(end, "\r\n");
    lineNo++;
    if (line.find_first_not_of(" \t,;") == std::string::npos) continue;
    if (!head && line.find(';') != std::string::npos) sep = ';';  // a Dutch Excel
    float v[COLS];
    std::fill(v, v + COLS, NAN);
    size_t at = 0;
    for (int col = 0; at <= line.size(); col++) {
      size_t to = line.find(sep, at);
      if (to == std::string::npos) to = line.size();
      std::string cell = line.substr(at, to - at);
      at = to + 1;
      cell.erase(0, cell.find_first_not_of(" \t\""));
      cell.erase(cell.find_last_not_of(" \t\"") + 1);
      if (!head) {
        for (int k = 0; k < COLS; k++)
          if (cell == NAMES[k]) place[k] = col;
        continue;
      }
      for (int k = 0; k < COLS; k++) {
        if (place[k] != col) continue;
        if (sep == ';') std::replace(cell.begin(), cell.end(), ',', '.');
        char *rest;
        v[k] = strtof(cell.c_str(), &rest);
        if (cell.empty() || *rest) v[k] = NAN;
      }
    }
    if (!head) {
      head = true;
      for (int k = 0; k < LO; k++)
        if (place[k] < 0) return "The column " + std::string(NAMES[k]) + " is missing";
      continue;
    }
    for (int k = 0; k < COLS; k++)
      if (place[k] >= 0 && !std::isfinite(v[k])) return wrong("not a number");
    const int i = (int)v[MIDI] - FIRST;
    if (v[MIDI] != std::floor(v[MIDI]) || i < 0 || i >= KEYS) return wrong("midi must be 21 to 108");
    if (seen[i]) return wrong("this key is in the file twice");
    seen[i] = true;
    if (!rows++) std::copy(v, v + COLS, first);
    for (int k : {(int)TEMP, (int)S1, (int)S2, (int)LO, (int)HI})
      if (place[k] >= 0 && v[k] != first[k]) return wrong("temperature and scale must be the same on every line");
    n.osc[0].error[i] = v[E1], n.osc[1].error[i] = v[E2];
  }
  if (rows != KEYS) {
    snprintf(msg, sizeof msg, "%d of the 88 keys are missing", KEYS - rows);
    return msg;
  }
  for (int o = 0; o < OSCS; o++) n.osc[o].refTemp = first[TEMP], n.osc[o].scale = first[o ? S2 : S1];
  // Without those columns: the range of the first fit, when it is the same reference temperature
  const bool range = place[LO] >= 0 && place[HI] >= 0;
  n.trainLo = range ? first[LO] : first[TEMP] - 0.92f, n.trainHi = range ? first[HI] : first[TEMP] + 1.02f;
  snprintf(n.name, sizeof n.name, "%s", name);
  for (char &c : n.name)
    if (c && !isalnum((unsigned char)c) && c != '-' && c != '_' && c != '.') c = '_';  // it goes into CSV and JSON
  seal(n);
  if (const char *why = check(n); *why) return std::string("Not used: ") + why;
  out = n;
  return "";
}
}  // namespace thermal
