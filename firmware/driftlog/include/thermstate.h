// What the module remembers about its own warmth (v3.62), for the warm-up test and the models after it:
//   - the time since power on. It goes on through a restart of the firmware, because then the oscillators stay on
//   - the last temperature before the power went off, saved every 5 minutes, and only while no sample plays
//   - the temperature of every second, on the SD card: /temp/<boot>-<day>.tmp, 0.2 MB per day. With it another
//     calculation can be tried later, without doing the whole test again
#pragma once
#include <Arduino.h>

#include <functional>
#include <vector>

#include "startup.h"

namespace thermstate {
void early();  // first thing in setup(): how long is the power on?
void begin();  // after the SD card
uint32_t sinceOnMs();
startup::Info info();                       // of this start
startup::State now(float rate);             // at this moment
void add(bool ok, float tempC, float rh);   // from the control task, every second
void poll(const float effC[2]);             // from the control task: saves, when it is time

struct Block {  // of the file: at most a minute
  static constexpr int ROOM = 60;
  uint32_t magic, bootId, sinceOnMs, unix;  // of the first one. unix 0 = there was no clock yet
  uint16_t rhC100;
  uint8_t n, spare;
  uint16_t raw[ROOM];                       // as the sensor gives it: -45 + 175 x raw / 65535. 0xFFFF = no answer
  static uint16_t code(float c) { return (uint16_t)constrain(lroundf((c + 45) / 175 * 65535), 0L, 65534L); }
  float tempC(int i) const { return raw[i] == 0xFFFF ? NAN : -45 + 175.0f * raw[i] / 65535; }
};
static_assert(sizeof(Block) == 140, "file layout");
// Every block of one boot (0 = all of them) between two unix times. `unix` is filled in also for the time before the
// clock was there, when it can be calculated. fn = false: stop
// Every start of the module that wrote something between two unix times, oldest first (looks at two blocks per file only)
struct Boot {
  uint32_t id, onUnix;  // onUnix = when the power came on. A restart of the firmware has the same as the one before
  float tempC;          // the first one of that power on. NAN = not known
};
std::vector<Boot> boots(uint32_t from, uint32_t to);
void read(uint32_t boot, uint32_t from, uint32_t to, const std::function<bool(const Block &)> &fn);
}  // namespace thermstate
