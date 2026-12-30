#include "thermstate.h"

#include <Preferences.h>
#include <SD.h>
#include <esp_system.h>

#include <algorithm>
#include <vector>

#include "datalog.h"
#include "tftbus.h"
#include "voct.h"

namespace thermstate {
static constexpr uint32_t CLOCK_OK = 1700000000, MAGIC = 0x31504D54;  // "TMP1"

// The RTC memory keeps this through a restart, but not without power. Then it holds nonsense, so it is written twice
struct Kept {
  uint32_t ms, check;
};
RTC_NOINIT_ATTR static Kept kept;
static uint32_t baseMs = 0;
static bool powerOn = true;
static startup::Info me;  // written by the control task, and by begin() before that one runs
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t savedMs = 0;
static bool saved = false;
static Block block{};

uint32_t sinceOnMs() { return baseMs + millis(); }
static void keep() { kept.ms = sinceOnMs(), kept.check = ~kept.ms; }

void early() {
  const esp_reset_reason_t why = esp_reset_reason();
  powerOn = why == ESP_RST_POWERON || why == ESP_RST_BROWNOUT || kept.check != ~kept.ms;
  baseMs = powerOn ? 0 : kept.ms;
  keep();
  esp_register_shutdown_handler(keep);  // at every restart that the firmware does itself. After a crash: at most a second off
}

struct Saved {
  uint32_t unix;
  float tempC, effC[2];
};
void begin() {
  me.powerOn = powerOn;
  me.sinceOnMs = baseMs;
  Preferences p;
  if (p.begin("warmth", false)) {
    me.bootId = p.getUInt("boot", 0) + 1;
    p.putUInt("boot", me.bootId);
    Saved s;
    if (p.getBytesLength("last") == sizeof s && p.getBytes("last", &s, sizeof s) == sizeof s)
      me.prevUnix = s.unix, me.prevC = s.tempC, me.prevEffC[0] = s.effC[0], me.prevEffC[1] = s.effC[1];
    p.end();
  }
  if (datalog::sdPresent()) {
    tftbus::Lock lk;
    SD.mkdir("/temp");
  }
}
startup::Info info() {
  portENTER_CRITICAL(&mux);
  const startup::Info i = me;
  portEXIT_CRITICAL(&mux);
  return i;
}
startup::State now(float rate) { return startup::now(info(), sinceOnMs() / 1000, rate); }

static String pathOf(uint32_t boot, uint32_t day) {
  char b[40];
  snprintf(b, sizeof b, "/temp/%06lu-%03lu.tmp", (unsigned long)boot, (unsigned long)day);
  return b;
}
static void write() {
  if (block.n && datalog::sdPresent()) {
    voct::Busy busy("temperature to SD");
    tftbus::Lock lk;
    // (a new file every day, so none of them gets endless)
    if (File f = SD.open(pathOf(me.bootId, (block.sinceOnMs - me.sinceOnMs) / 86400000), FILE_APPEND)) f.write((const uint8_t *)&block, sizeof block);
  }
  block.n = 0;
}

void add(bool ok, float c, float rh) {
  keep();
  const uint32_t ms = sinceOnMs(), unix = time(nullptr);
  portENTER_CRITICAL(&mux);
  if (ok && std::isnan(me.tempC)) me.tempC = c, me.rh = rh;
  if (!me.onUnix && unix > CLOCK_OK) me.onUnix = unix - ms / 1000;
  portEXIT_CRITICAL(&mux);
  // Something kept us busy and the seconds don't fit any more? Then a new block begins
  if (block.n && (block.n >= Block::ROOM || std::abs((int32_t)(ms - block.sinceOnMs - block.n * 1000)) > 500)) write();
  if (!block.n) {
    block = Block{};
    std::fill(block.raw, block.raw + Block::ROOM, 0xFFFF);
    block.magic = MAGIC, block.bootId = me.bootId, block.sinceOnMs = ms, block.unix = unix > CLOCK_OK ? unix : 0;
    block.rhC100 = ok ? (uint16_t)lroundf(rh * 100) : 0xFFFF;
  }
  block.raw[block.n++] = ok ? Block::code(c) : 0xFFFF;
}
void poll(const float effC[2]) {
  // The first time after a minute, then every 5: a few hundred small writes a day are nothing for the flash (NVS
  // spreads them). Without a clock there is nothing to remember.
  const uint32_t ms = millis(), unix = time(nullptr);
  if (ms - savedMs < (saved ? startup::SAVE_S * 1000 : 60000) || unix < CLOCK_OK || !voct::flashQuiet() || std::isnan(effC[0])) return;
  savedMs = ms, saved = true;
  voct::Busy busy("save the temperature");
  Preferences p;
  if (!p.begin("warmth", false)) return;
  const Saved s = {unix, effC[0], {effC[0], effC[1]}};
  p.putBytes("last", &s, sizeof s);
  p.end();
}

static std::vector<String> filesOf(uint32_t boot) {  // 0 = of every boot
  std::vector<String> names;
  if (!datalog::sdPresent()) return names;
  {
    tftbus::Lock lk;
    File dir = SD.open("/temp");
    if (!dir) return names;
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String n = f.name();
      n = n.substring(n.lastIndexOf('/') + 1);
      if (n.endsWith(".tmp") && (!boot || strtoul(n.c_str(), nullptr, 10) == boot)) names.push_back(n);
    }
  }
  std::sort(names.begin(), names.end());  // boot, then day
  return names;
}
std::vector<Boot> boots(uint32_t from, uint32_t to) {
  std::vector<Boot> v;
  uint32_t lastId = 0;
  float first = NAN;
  for (const String &n : filesOf(0)) {
    Block a, b;
    {
      tftbus::Lock lk;
      File f = SD.open("/temp/" + n, FILE_READ);
      const size_t blocks = f ? f.size() / sizeof a : 0;
      if (!blocks || f.read((uint8_t *)&a, sizeof a) != sizeof a || !f.seek((blocks - 1) * sizeof b) || f.read((uint8_t *)&b, sizeof b) != sizeof b) continue;
    }
    if (a.magic != MAGIC || b.magic != MAGIC) continue;
    // (a restart of the firmware is a new number, but the warmth goes on: it keeps the first temperature)
    if (a.bootId != lastId && a.sinceOnMs < 60000) first = a.tempC(0);
    else if (a.bootId != lastId && a.bootId != lastId + 1) first = NAN;
    lastId = a.bootId;
    if (!b.unix || b.unix + 60 < from || b.unix - (b.sinceOnMs - a.sinceOnMs) / 1000 > to) continue;
    if (v.empty() || v.back().id != a.bootId) v.push_back({a.bootId, b.unix - b.sinceOnMs / 1000, first});
    voct::breathe();
  }
  return v;
}
void read(uint32_t boot, uint32_t from, uint32_t to, const std::function<bool(const Block &)> &fn) {
  const std::vector<String> names = filesOf(boot);
  for (const String &n : names) {
    File f;
    size_t blocks = 0;
    uint32_t onUnix = 0;
    Block b;
    auto get = [&](size_t i) { return f.seek(i * sizeof b) && f.read((uint8_t *)&b, sizeof b) == sizeof b && b.magic == MAGIC && b.n <= Block::ROOM; };
    {
      tftbus::Lock lk;
      f = SD.open("/temp/" + n, FILE_READ);
      if (!f) continue;
      blocks = f.size() / sizeof b;
      if (!blocks) continue;
      if (get(blocks - 1) && b.unix) {  // the last one knows the clock, or none does
        if (b.unix + 60 < from) continue;
        onUnix = b.unix - b.sinceOnMs / 1000;
      }
    }
    if (!onUnix && (from || to != UINT32_MAX)) continue;  // asked by time, and nobody knows when this was
    for (size_t i = 0; i < blocks; i++) {
      {
        tftbus::Lock lk;
        if (!get(i)) continue;
      }
      // (the clock is set again every hour, and jumps a little then: count from power on, that is always even)
      if (onUnix) b.unix = onUnix + b.sinceOnMs / 1000;
      if (b.unix > to) return;
      if (b.unix + 60 >= from && !fn(b)) return;
      if (i % 16 == 15) voct::breathe();
    }
    tftbus::Lock lk;
    f.close();
  }
}
}  // namespace thermstate
