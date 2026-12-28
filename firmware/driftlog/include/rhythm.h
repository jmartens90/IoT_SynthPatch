#pragma once
// Rhythm and logic modules for the CV outputs (v3.19). Pure C++ (no Arduino): tested on a PC
// with tools/test_rhythm.cpp.
//
// Three new module modes:
//   Euclid - spreads `hits` as evenly as possible over `steps` (Toussaint's Euclidean rhythms:
//            3 in 8 = the tresillo, 5 in 8 = the cinquillo, ...), with rotate, chance and ratchets
//   Drums  - a drum part (kick, snare, hats, percussion) from a map of styles. MAP walks from one
//            style to the next, FILL adds notes: low = only the main hits, high = busy.
//            The idea (a map + density instead of programming steps) comes from Mutable
//            Instruments Grids; the patterns here are new and made for this module.
//   Logic  - two gates in, one gate out: AND, OR, XOR, ..., a flip-flop, a Bernoulli gate (like
//            Mutable Branches: every gate goes through with a chance) and a comparator
//            (another module's voltage above a threshold = high).

#include <stdint.h>

namespace rhythm {

// ---------------------------------------------------------------- Euclid
// Is step `step` a hit? Bresenham's line: a hit wherever (i * hits) mod steps wraps around.
// rotate moves the whole pattern to the right.
inline bool euclid(int steps, int hits, int rotate, uint32_t step) {
  if (steps < 1) return false;
  if (hits <= 0) return false;
  if (hits >= steps) return true;
  int i = (int)((step + (uint32_t)(steps - (rotate % steps))) % (uint32_t)steps);
  return (i * hits) % steps < hits;
}

// ---------------------------------------------------------------- Drums
constexpr int VOICES = 4, STYLES = 5, STEPS = 16;
constexpr const char *VOICE_NAMES[VOICES] = {"Kick", "Snare", "Closed hat", "Perc / open hat"};
constexpr const char *STYLE_NAMES[STYLES] = {"Four on the floor", "Breakbeat", "Half-time", "Electro", "Broken"};
// How important each step is per style and voice, 0..255. A step plays when its weight is above
// (1 - fill) x 255, so FILL 0 plays nothing, ~0.3 only the 255s, 1 everything above 0.
// Above ACCENT it also gives an accent.
constexpr uint8_t ACCENT = 200;
constexpr uint8_t WEIGHT[STYLES][VOICES][STEPS] = {
    {   // four on the floor
        {255, 0, 20, 0, 255, 0, 30, 40, 255, 0, 20, 0, 255, 0, 60, 30},
        {0, 0, 0, 0, 255, 0, 0, 30, 0, 20, 0, 0, 255, 0, 40, 90},
        {80, 60, 255, 60, 80, 60, 255, 60, 80, 60, 255, 60, 80, 60, 255, 120},
        {0, 0, 180, 0, 0, 30, 180, 0, 0, 0, 180, 40, 0, 0, 220, 0}},
    {   // breakbeat
        {255, 0, 60, 20, 0, 0, 40, 130, 0, 30, 255, 40, 0, 0, 70, 20},
        {0, 0, 0, 30, 255, 0, 20, 110, 30, 140, 0, 30, 255, 40, 20, 120},
        {220, 70, 200, 70, 220, 70, 200, 90, 220, 70, 200, 70, 220, 90, 200, 110},
        {0, 40, 0, 120, 0, 20, 90, 0, 0, 60, 0, 140, 0, 0, 40, 180}},
    {   // half-time
        {255, 0, 0, 40, 0, 0, 20, 60, 0, 0, 120, 210, 0, 30, 90, 0},
        {0, 0, 0, 0, 0, 0, 0, 40, 255, 0, 0, 30, 0, 50, 0, 120},
        {230, 40, 140, 40, 230, 40, 140, 60, 230, 40, 140, 40, 230, 60, 140, 90},
        {0, 0, 0, 0, 0, 120, 0, 0, 0, 0, 0, 0, 0, 160, 0, 60}},
    {   // electro
        {255, 0, 0, 120, 0, 0, 230, 0, 0, 30, 140, 0, 0, 50, 0, 90},
        {0, 0, 0, 0, 255, 0, 0, 40, 0, 0, 0, 20, 255, 0, 60, 30},
        {200, 90, 200, 90, 200, 90, 200, 90, 200, 90, 200, 90, 200, 90, 200, 130},
        {0, 160, 0, 0, 0, 0, 0, 170, 0, 0, 120, 0, 0, 180, 0, 0}},
    {   // broken
        {255, 30, 0, 160, 0, 40, 0, 120, 60, 0, 200, 0, 30, 140, 0, 50},
        {0, 60, 0, 30, 220, 0, 90, 0, 0, 150, 0, 60, 200, 0, 110, 40},
        {150, 110, 60, 200, 120, 50, 180, 90, 150, 110, 60, 210, 120, 60, 170, 130},
        {40, 0, 140, 0, 0, 190, 0, 60, 0, 120, 0, 0, 170, 0, 80, 0}},
};

// The weight of one step, with MAP 0..1 sliding between neighbouring styles
inline float drumWeight(int voice, float map, int step) {
  if (voice < 0 || voice >= VOICES) voice = 0;
  if (map < 0) map = 0;
  if (map > 1) map = 1;
  float x = map * (STYLES - 1);
  int a = (int)x;
  if (a >= STYLES - 1) a = STYLES - 2;
  float f = x - a;
  int s = step % STEPS;
  return (WEIGHT[a][voice][s] * (1 - f) + WEIGHT[a + 1][voice][s] * f) / 255.0f;
}
inline bool drumHit(int voice, float map, float fill, int step) {
  float w = drumWeight(voice, map, step);
  return w > 0 && w > 1.0f - fill;
}
inline bool drumAccent(int voice, float map, int step) { return drumWeight(voice, map, step) >= ACCENT / 255.0f; }

// ---------------------------------------------------------------- the step player
// Turns "is this step a hit?" into a gate: high for the first half of the step (or of each
// ratchet repeat). `chance` = probability that a hit really plays (decided once per step).
class StepPlayer {
 public:
  // stepIndex = which step of the clock we're in (counts up), stepPhase = 0..1 inside it,
  // hit = the pattern says play, rnd01 = a random number 0..1 (only used at a new step)
  bool tick(uint32_t stepIndex, float stepPhase, bool hit, float chance, int ratchet, float rnd01) {
    if (stepIndex != lastStep_ || first_) {
      first_ = false;
      lastStep_ = stepIndex;
      fire_ = hit && rnd01 < chance;
    }
    if (!fire_) return false;
    if (ratchet < 1) ratchet = 1;
    float p = stepPhase * ratchet;
    p -= (int)p;
    return p < 0.5f;
  }
  bool fired() const { return fire_; }  // this step plays

 private:
  uint32_t lastStep_ = 0;
  bool first_ = true, fire_ = false;
};

// ---------------------------------------------------------------- Logic
enum class Op : uint8_t { And, Or, Xor, Nand, Nor, NotA, Toggle, Bernoulli, BernoulliInv, Compare, COUNT };
constexpr const char *OP_NAMES[] = {"A and B", "A or B", "A xor B", "not (A and B)", "not (A or B)",
                                    "not A",   "Flip-flop (A)", "Chance (A)", "Chance, other (A)", "Module > level"};

class Logic {
 public:
  // a, b = the two inputs, chance 0..1 (Bernoulli), cmp = true when the compared voltage is
  // above the level (Compare), rnd01 = random 0..1 (only used at a rising edge of A)
  bool tick(Op op, bool a, bool b, float chance, bool cmp, float rnd01) {
    bool rise = a && !lastA_;
    lastA_ = a;
    switch (op) {
      case Op::And: return a && b;
      case Op::Or: return a || b;
      case Op::Xor: return a != b;
      case Op::Nand: return !(a && b);
      case Op::Nor: return !(a || b);
      case Op::NotA: return !a;
      case Op::Toggle:
        if (rise) state_ = !state_;
        return state_;
      case Op::Bernoulli:      // like Branches: on each gate toss a coin; heads = this gate passes
      case Op::BernoulliInv:   // ... the other side of the same coin (put both on two jacks)
        if (rise) coin_ = rnd01 < chance;
        return a && (op == Op::Bernoulli ? coin_ : !coin_);
      case Op::Compare: return cmp;
      default: return false;
    }
  }

 private:
  bool lastA_ = false, state_ = false, coin_ = false;
};

}  // namespace rhythm
