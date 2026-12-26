// Long-term log: one 32-byte record every 15 s (both oscillators + climate),
// one file per UTC day (/log/YYYYMMDD.r32; older firmware used .bin, still read back).
//
// Where it lives:
//  - LittleFS on the ESP's own flash, the 3.4 MB "spiffs" data partition of default_16MB.csv.
//    184 KB per day, so ~16 days fit. When it gets full the OLDEST day is deleted.
//    Uploading new firmware (USB or OTA) only rewrites the app partition, so the log stays.
//    Only "Upload Filesystem Image", "Erase Flash" or a different partition table wipe it.
//  - A copy on the micro-SD card of the display module, if a card is found at boot.
//    The SD copy is never trimmed.
// Records are kept in RAM and written every minute (4 records), so a power cut loses <= 1 min.
#pragma once
#include <Arduino.h>

#include <functional>

namespace datalog {

namespace flag {
// per channel
constexpr uint8_t HOLD = 1;       // correction loop was on
constexpr uint8_t SIGNAL = 2;     // at least one valid frequency reading in the interval
constexpr uint8_t CHANGED = 4;    // a setting (target, mode, base...) changed in the interval
constexpr uint8_t CLAMPED = 8;    // correction hit its limit
constexpr uint8_t BOOT = 16;      // first record after a (re)boot
constexpr uint8_t OUTRANGE = 32;  // error > 100 cents (300 before v3), loop paused
constexpr uint8_t MOVING = 64;    // v3.4: the pitch changed in this interval (played, retuned,
                                  // modulated), so this record is not drift
constexpr uint8_t SWEEP = 128;    // v3.47: the multi-octave drift test played its notes in this interval
}  // namespace flag

#pragma pack(push, 1)
struct Channel {      // one oscillator, 12 bytes
  float hz;           // mean frequency (0 = no signal)
  int16_t errC100;    // mean error vs target, 1/100 cent
  uint16_t jitC100;   // std dev of the 1 s readings within the interval, 1/100 cent
  int16_t corr10k;    // applied correction voltage, 1/10000 V (0.1 mV), +-3.2 V
  uint8_t vpp20;      // signal Vpp at the jack x20
  uint8_t flags;      // see flag::
};
struct Record {
  uint32_t t;         // UTC unix time, end of the interval
  int16_t tempC100;   // SHT45 deg C x100, INT16_MIN = no reading
  uint16_t rhC100;    // SHT45 %RH x100, 0xFFFF = no reading
  Channel ch[2];      // [0] = J26 -> J23, [1] = J28 -> J22
};
#pragma pack(pop)
static_assert(sizeof(Record) == 32, "record layout changed: old logs would not read back");

bool begin();                       // mount LittleFS (formats it on first use) + try SD
void add(const Record &r);
void poll();  // call often: writes the records to the flash at a good moment
void flush();                       // write the RAM buffer now (before OTA / reboot)
bool sdPresent();
uint32_t recordCount();             // records written since boot
size_t fsTotal();
size_t fsUsed();
uint32_t oldestTime();              // first record on flash (0 = none)

// Calls fn for every record with from <= t <= to, oldest first (flash + RAM buffer).
void forEach(uint32_t from, uint32_t to, const std::function<void(const Record &)> &fn);
// Day files, oldest first, as YYYYMMDD numbers.
void listDays(std::function<void(uint32_t day, size_t bytes)> fn);
bool eraseAll();

}  // namespace datalog
