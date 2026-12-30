// How warm are the oscillators when the module starts? (v3.62)
//
// An oscillator that was just switched on is still warming up and drifts, up to tens of cents. A restart of the
// firmware is something else: then the power stayed on. Not known? Then it says so, it never guesses.
//
//   time since power on = goes on through a restart of the firmware (kept in the RTC memory, src/thermstate.cpp)
//   time without power  = first clock time after power on - the last time that was saved. It is saved every few
//                         minutes, so the real time can be SAVE_S shorter.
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

struct Info {  // is written to files like this
  uint32_t bootId = 0;
  uint8_t powerOn = 0;     // 1 = the power was off before this start, 0 = only the firmware restarted
  uint8_t spare[3] = {};
  uint32_t sinceOnMs = 0;  // when this start of the firmware began: time since power on. 0 for a real power on
  float tempC = NAN, rh = NAN;      // the first reading
  float prevC = NAN, prevEffC[2] = {NAN, NAN};  // the last ones that were saved before
  uint32_t prevUnix = 0;            // when that was. 0 = not known
  uint32_t onUnix = 0;              // when the power came on. 0 = no clock yet
  uint32_t offS() const {
    if (!powerOn) return 0;
    return prevUnix && onUnix > prevUnix ? onUnix - prevUnix : UNKNOWN_S;
  }
};
static_assert(sizeof(Info) == 40, "file layout");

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
