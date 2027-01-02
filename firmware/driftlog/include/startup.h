// How warm are the oscillators when the module starts? (v3.62)
//
// An oscillator that was just switched on is still warming up and drifts, up to tens of cents. A restart of the
// firmware is something else: then the power stayed on. Not known? Then it says so, it never guesses.
//
//   time since power on = goes on through a restart of the firmware (kept in the RTC memory, src/thermstate.cpp)
//   time without power  = first clock time after power on - the last sign of life before it. That sign is a bit too old,
//                         so the real time is shorter. Since v3.69 it says how much at most: 30 s after "Prepare for
//                         shutdown", a minute with an SD card, else 5 minutes. And you can fill in the real time by hand.
// Only maths, tested with tools/test_warmup.cpp.
#pragma once
#include <cmath>
#include <cstdint>

namespace startup {
constexpr uint32_t UNKNOWN_S = 0xFFFFFFFF;
constexpr uint32_t SAVE_S = 300;        // the thermal state is saved this often
constexpr uint32_t COLD_AFTER_S = 1200; // without power for longer than this = a cold start
constexpr uint32_t WARM_UP_S = 1200;    // after this the warm-up is over (measured on Jokke's VCO3s: 20 minutes)
constexpr float STABLE = 0.02f;         // degrees per minute, the same as thermal::STABLE

enum class State : uint8_t { Unknown, ColdStart, WarmRestart, WarmingUp, Stable, Heating, Cooling };
inline const char *name(State s) {
  static const char *N[] = {"UNKNOWN", "COLD_START", "WARM_RESTART", "WARMING_UP", "STABLE", "HEATING", "COOLING"};
  return N[(int)s];
}

// Where the last sign of life comes from. Old = made before v3.69: the same as Saved
enum class From : uint8_t { Old, Saved, Card, Prepared, ByHand, Lost };  // Lost = it forgot even that: nothing is known
inline const char *name(From f) {
  static const char *N[] = {"saved every 5 minutes", "saved every 5 minutes", "temperature on the SD card", "prepare for shutdown", "filled in by hand", "not known"};
  return (int)f < 6 ? N[(int)f] : N[5];
}
constexpr uint32_t PREPARED_S = 30;  // after "Prepare for shutdown" it waits this long, then it goes on as always

struct Info {  // is written to files like this
  uint32_t bootId = 0;
  uint8_t powerOn = 0;     // 1 = the power was off before this start, 0 = only the firmware restarted
  uint8_t from = 0;        // v3.69 From. Where prevUnix comes from
  uint16_t gapS = 0;       // v3.69 and how long after it the power can have gone off, at most
  uint32_t sinceOnMs = 0;  // when this start of the firmware began: time since power on. 0 for a real power on
  float tempC = NAN, rh = NAN;      // the first reading
  float prevC = NAN, prevEffC[2] = {NAN, NAN};  // the last ones that were saved before
  uint32_t prevUnix = 0;            // when that was. 0 = not known
  uint32_t onUnix = 0;              // when the power came on. 0 = no clock yet
  uint32_t offMostS() const {  // at most this long without power
    if (!powerOn) return 0;
    return From(from) != From::Lost && prevUnix && onUnix > prevUnix ? onUnix - prevUnix : UNKNOWN_S;
  }
  uint32_t offLeastS() const {
    const uint32_t most = offMostS(), gap = From(from) == From::Old ? SAVE_S : gapS;
    return most == UNKNOWN_S || !most ? most : most > gap ? most - gap : 0;
  }
  // The best guess: halfway. (A test made before v3.69 keeps the number that it always had)
  uint32_t offS() const {
    const uint32_t most = offMostS();
    return most == UNKNOWN_S || From(from) == From::Old ? most : offLeastS() + (most - offLeastS()) / 2;
  }
  void offByHand(uint32_t s) {
    powerOn = 1, from = (uint8_t)From::ByHand, gapS = 0;
    if (!onUnix) onUnix = 2000000000;  // (only the difference counts)
    prevUnix = onUnix - s;
  }
};
static_assert(sizeof(Info) == 40, "file layout");
// Only the firmware restarted: the oscillators stayed warm, so what was known at the power on still counts
inline void keepFrom(Info &now, const Info &power) {
  now.tempC = power.tempC, now.rh = power.rh, now.prevC = power.prevC;
  now.prevEffC[0] = power.prevEffC[0], now.prevEffC[1] = power.prevEffC[1];
  now.prevUnix = power.prevUnix, now.onUnix = power.onUnix, now.from = power.from, now.gapS = power.gapS;
}

inline State kind(const Info &i) {  // how it started
  if (!i.powerOn) return State::WarmRestart;
  const uint32_t off = i.offS();
  return off == UNKNOWN_S ? State::Unknown : off > COLD_AFTER_S ? State::ColdStart : State::WarmRestart;
}
// How it is at this moment. rate = degrees per minute, NAN = not known yet
inline State now(const Info &i, uint32_t sinceOnS, float rate) {
  if (sinceOnS < 60) return kind(i);
  // (after a short time without power it may be warm still, but nobody measured that: counted as warming up)
  if (sinceOnS < WARM_UP_S) return State::WarmingUp;
  if (std::isnan(rate)) return State::Unknown;
  return rate > STABLE ? State::Heating : rate < -STABLE ? State::Cooling : State::Stable;
}
}  // namespace startup
