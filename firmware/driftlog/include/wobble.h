// wobble.h - a slow, random up and down for a voltage (v3.40). Pure C++, tested on a PC with
// tools/test_wobble.cpp.
//
// Made for the pitch of an old record or tape: put a pitch in, and it comes out a few cents too high
// or too low, all the time a bit different. 1 V per octave means 1 cent = 1/1200 V.
//
//   Random: wanders from one random point to the next, along a smooth curve (no steps, no corners)
//   Vinyl:  a record with the hole not quite in the middle: one slow wave per turn, and a bit random.
//           A 33 rpm record turns 0.56 times per second, so that is the natural speed
//   Tape:   mostly random (the motor), plus a small fast shake (the wheels that pull the tape)
// The result stays inside -1..+1; the engine multiplies it by the depth.
#pragma once
#include <math.h>
#include <stdint.h>

namespace wobble {

enum class Type : uint8_t { Random, Vinyl, Tape, COUNT };
constexpr const char *TYPE_NAMES[] = {"Random", "Vinyl", "Tape"};
static_assert(sizeof(TYPE_NAMES) / sizeof(TYPE_NAMES[0]) == (int)Type::COUNT, "a name per type");

class Wobble {
 public:
  // A new seed = another series of random values, so that two wobbles never move together
  void seed(uint32_t s) { rng_ = s ? s : 1; }

  // dt in seconds, hz = turns (or random points) per second. Returns -1..+1
  float tick(float dt, Type type, float hz) {
    turn_ += dt * hz;
    turn_ -= floorf(turn_);
    shake_ += dt * hz * 11.3f;  // not a whole number: the pattern never repeats
    shake_ -= floorf(shake_);
    const float r = random(dt * hz);
    switch (type) {
      case Type::Vinyl: return 0.7f * sinf(TWO_PI_F * turn_) + 0.3f * r;
      case Type::Tape: return 0.85f * r + 0.15f * sinf(TWO_PI_F * shake_);
      default: return r;
    }
  }

 private:
  static constexpr float TWO_PI_F = 6.2831853f;
  // From one random point to the next. Every stretch has another length (0.6 to 1.4 of the normal
  // one), or you would hear a rhythm in it
  float random(float step) {
    t_ += step / length_;
    if (t_ >= 1) {
      t_ -= floorf(t_);
      from_ = to_;
      to_ = 2 * next01() - 1;
      length_ = 0.6f + 0.8f * next01();
    }
    const float s = t_ * t_ * (3 - 2 * t_);  // "smoothstep": starts and ends flat, so without a corner
    return from_ + (to_ - from_) * s;
  }
  float next01() {  // xorshift32, like in modengine.cpp
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return (rng_ >> 8) * (1.0f / 16777216.0f);
  }
  uint32_t rng_ = 0x2545F491u;
  float turn_ = 0, shake_ = 0, t_ = 0, from_ = 0, to_ = 0, length_ = 0.3f;
};

}  // namespace wobble
