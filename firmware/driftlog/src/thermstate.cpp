#include "thermstate.h"

#include <LittleFS.h>
#include <Preferences.h>
#include <SD.h>
#include <esp_core_dump.h>
#include <esp_system.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "datalog.h"
#include "octdrift_task.h"
#include "tftbus.h"
#include "voct.h"

namespace thermstate {
static constexpr uint32_t CLOCK_OK = 1700000000, MAGIC = 0x31504D54;  // "TMP1"

// The RTC memory keeps this through a restart, but not without power. Then it holds nonsense, so it is written twice
struct Kept {
  uint32_t ms, check;
};
// v3.69: and this, with a checksum: how this power on began, and what was going on
struct More {
  startup::Info power;
  bootlog::Before now;
  uint32_t sum;
};
struct Rtc {
  Kept kept;
  More more;
};
// (as plain bytes: a variable of type Rtc would be filled in again at every start, by its constructor)
RTC_NOINIT_ATTR alignas(4) static uint8_t rtcBytes[sizeof(Rtc)];
static Rtc &rtc = *reinterpret_cast<Rtc *>(rtcBytes);
static bootlog::Before before;     // of the run before this one
static startup::Info powerInfo;    // of the power on, when only the firmware restarted
static bool haveBefore = false, lost = false;
static volatile uint32_t preparedMs = 0;  // 0 = no
static volatile bool askPrepare = false;
static uint32_t baseMs = 0;
static bool powerOn = true;
static startup::Info me;  // written by the control task, and by begin() before that one runs
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t savedMs = 0;
static bool saved = false;
static Block block{};

uint32_t sinceOnMs() { return baseMs + millis(); }
static void keep() { rtc.kept.ms = sinceOnMs(), rtc.kept.check = ~rtc.kept.ms; }

static uint32_t sumOf(const More &m) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(More, sum); i++) h = (h ^ ((const uint8_t *)&m)[i]) * 16777619u;
  return h;
}
static void keepMore() {  // every second, and when a calculation begins or ends
  const uint32_t heap = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), clock = time(nullptr);
  portENTER_CRITICAL(&mux);
  rtc.more.power = me;
  rtc.more.now.ranMs = millis(), rtc.more.now.heapMin = heap, rtc.more.now.unix = clock > CLOCK_OK ? clock : 0;
  rtc.more.sum = sumOf(rtc.more);
  portEXIT_CRITICAL(&mux);
}
void job(const char *what) {
  portENTER_CRITICAL(&mux);
  strlcpy(rtc.more.now.job, what, sizeof rtc.more.now.job);
  rtc.more.sum = sumOf(rtc.more);
  portEXIT_CRITICAL(&mux);
}

void early() {
  const esp_reset_reason_t why = esp_reset_reason();
  const bool off = why == ESP_RST_POWERON || why == ESP_RST_BROWNOUT, good = rtc.kept.check == ~rtc.kept.ms;
  powerOn = off || !good;
  lost = !off && !good;  // the power stayed on, but for how long already? (the first start after some updates)
  baseMs = powerOn ? 0 : rtc.kept.ms;
  haveBefore = !off && rtc.more.sum == sumOf(rtc.more);
  if (haveBefore) before = rtc.more.now, powerInfo = rtc.more.power;
  memset((void *)&rtc.more, 0, sizeof rtc.more);
  keep();
  esp_register_shutdown_handler(keep);  // at every restart that the firmware does itself. After a crash: at most a second off
}

struct Saved {
  uint32_t unix;
  float tempC, effC[2];
  uint32_t prepared;  // v3.69 1 = "Prepare for shutdown"
};
constexpr size_t OLD_SAVED = offsetof(Saved, prepared);
static std::vector<String> filesOf(uint32_t boot);
// The last second that is on the card, of the run before this one. It can be younger than what the flash knows
static void lastOnCard() {
  const std::vector<String> names = filesOf(0);
  if (names.empty()) return;
  Block b;
  {
    tftbus::Lock lk;
    File f = SD.open("/temp/" + names.back(), FILE_READ);
    const size_t blocks = f ? f.size() / sizeof b : 0;
    if (!blocks || !f.seek((blocks - 1) * sizeof b) || f.read((uint8_t *)&b, sizeof b) != sizeof b || b.magic != MAGIC || !b.n || b.n > Block::ROOM) return;
  }
  if (b.bootId + 1 == me.bootId && !b.unix) me.from = (uint8_t)startup::From::Lost;  // it ran without a clock: nobody knows when
  const uint32_t end = b.unix ? b.unix + b.n : 0;
  if (!end || end <= me.prevUnix + 5) return;  // (about equal: that was "Prepare for shutdown", and it knows better)
  me.prevUnix = end, me.from = (uint8_t)startup::From::Card, me.gapS = Block::ROOM + 1;
  for (int i = b.n - 1; i >= 0; i--)
    if (std::isfinite(b.tempC(i))) {
      me.prevC = b.tempC(i);
      break;
    }
}
// The list of starts: read, and this one added
static constexpr const char *BOOTS = "/boots.bin";
static std::vector<bootlog::Entry> readStarts() {
  std::vector<bootlog::Entry> v;
  File f = LittleFS.open(BOOTS, FILE_READ);
  bootlog::Entry e;
  while (f && v.size() < bootlog::KEEP && f.read((uint8_t *)&e, sizeof e) == sizeof e && e.magic == bootlog::MAGIC) v.push_back(e);
  return v;
}
static void logStart() {
  bootlog::Entry e;
  const esp_reset_reason_t why = esp_reset_reason();
  e.bootId = me.bootId, e.reason = (uint8_t)why, e.power = why == ESP_RST_POWERON || why == ESP_RST_BROWNOUT, e.haveBefore = haveBefore, e.before = before;
  if (why == ESP_RST_PANIC || why == ESP_RST_TASK_WDT || why == ESP_RST_INT_WDT || why == ESP_RST_WDT) {  // then the crash report is of just now
    std::unique_ptr<esp_core_dump_summary_t> s(new esp_core_dump_summary_t());
    if (esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(s.get()) == ESP_OK) {
      strlcpy(e.task, s->exc_task, sizeof e.task);
      strlcpy(e.build, (const char *)s->app_elf_sha256, sizeof e.build);
      e.depth = std::min<uint32_t>(8, s->exc_bt_info.depth);
      std::copy(s->exc_bt_info.bt, s->exc_bt_info.bt + e.depth, e.bt);
    }
  }
  std::vector<bootlog::Entry> v = readStarts();
  const bool full = v.size() >= bootlog::KEEP;
  if (full) v.erase(v.begin(), v.begin() + bootlog::KEEP / 2);  // (not at every start)
  v.push_back(e);
  if (File f = LittleFS.open(BOOTS, full || v.size() == 1 ? FILE_WRITE : FILE_APPEND)) {
    if (full) f.write((const uint8_t *)v.data(), v.size() * sizeof e);
    else f.write((const uint8_t *)&e, sizeof e);
  }
}
std::string starts() {
  const std::vector<bootlog::Entry> v = readStarts();
  std::string s;
  for (auto e = v.rbegin(); e != v.rend(); ++e) s += bootlog::text(*e);
  return s;
}

// ---- the real time without power, filled in by hand: "session seconds" per line
static constexpr const char *OFFS = "/multi/off.txt";
struct Off {
  uint32_t session;
  int32_t s;
};
static std::vector<Off> offs;
static SemaphoreHandle_t offMtx;
static void readOffs() {
  offMtx = xSemaphoreCreateMutex();
  File f = LittleFS.exists(OFFS) ? LittleFS.open(OFFS, FILE_READ) : File();
  while (f && f.available() && offs.size() < 200) {
    const String l = f.readStringUntil('\n');
    unsigned long id;
    long s;
    if (sscanf(l.c_str(), "%lu %ld", &id, &s) == 2 && s >= 0) offs.push_back({(uint32_t)id, (int32_t)s});
  }
}
int32_t offOf(uint32_t session) {
  xSemaphoreTake(offMtx, portMAX_DELAY);
  int32_t s = -1;
  for (const Off &o : offs)
    if (o.session == session) s = o.s;
  xSemaphoreGive(offMtx);
  return s;
}
bool setOff(uint32_t session, int32_t s) {
  xSemaphoreTake(offMtx, portMAX_DELAY);
  offs.erase(std::remove_if(offs.begin(), offs.end(), [&](const Off &o) { return o.session == session; }), offs.end());
  if (s >= 0) offs.push_back({session, s});
  LittleFS.mkdir("/multi");
  File f = LittleFS.open(OFFS, FILE_WRITE);
  bool ok = (bool)f;
  for (const Off &o : offs) ok = ok && f.printf("%lu %ld\n", (unsigned long)o.session, (long)o.s);
  f.close();
  xSemaphoreGive(offMtx);
  return ok;
}
void begin() {
  me.powerOn = powerOn;
  me.sinceOnMs = baseMs;
  Preferences p;
  if (p.begin("warmth", false)) {
    me.bootId = p.getUInt("boot", 0) + 1;
    p.putUInt("boot", me.bootId);
    Saved s{};
    const size_t n = p.getBytesLength("last");
    if ((n == sizeof s || n == OLD_SAVED) && p.getBytes("last", &s, n) == n) {
      me.prevUnix = s.unix, me.prevC = s.tempC, me.prevEffC[0] = s.effC[0], me.prevEffC[1] = s.effC[1];
      me.from = (uint8_t)(s.prepared ? startup::From::Prepared : startup::From::Saved), me.gapS = s.prepared ? startup::PREPARED_S : startup::SAVE_S;
    }
    p.end();
  }
  if (datalog::sdPresent()) {
    {
      tftbus::Lock lk;
      SD.mkdir("/temp");
    }
    if (powerOn) lastOnCard();
  }
  if (lost) me.from = (uint8_t)startup::From::Lost;
  if (!powerOn && haveBefore) startup::keepFrom(me, powerInfo);
  logStart();
  readOffs();
  keepMore();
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

static bool resting() {  // just prepared for the shutdown: now nothing may be written
  if (preparedMs && millis() - preparedMs >= startup::PREPARED_S * 1000) preparedMs = 0;
  return preparedMs;
}
int preparedS() {
  const uint32_t at = preparedMs, ran = millis() - at;
  return at && ran < startup::PREPARED_S * 1000 ? startup::PREPARED_S - ran / 1000 : 0;
}
const char *prepare() {
  if (octdrift::active()) return "Stop the running test first";
  if (time(nullptr) < (time_t)CLOCK_OK) return "No clock yet: connect the WiFi";
  askPrepare = true;
  return "";
}

void add(bool ok, float c, float rh) {
  keep();
  const uint32_t ms = sinceOnMs(), unix = time(nullptr);
  portENTER_CRITICAL(&mux);
  if (ok && std::isnan(me.tempC)) me.tempC = c, me.rh = rh;
  if (!me.onUnix && unix > CLOCK_OK) me.onUnix = unix - ms / 1000;
  portEXIT_CRITICAL(&mux);
  keepMore();
  // Something kept us busy and the seconds don't fit any more? Then a new block begins
  if (block.n && !resting() && (block.n >= Block::ROOM || std::abs((int32_t)(ms - block.sinceOnMs - block.n * 1000)) > 500)) write();
  if (block.n >= Block::ROOM) return;  // (only while it may not write: these seconds are skipped)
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
  static bool wasPrepared = false;
  const bool now = askPrepare, again = wasPrepared && !resting();  // (still on after all: then "prepared" is no longer true)
  if (now) askPrepare = false, write(), datalog::flush();
  else if (resting() || (!again && (ms - savedMs < (saved ? startup::SAVE_S * 1000 : 60000) || !voct::flashQuiet()))) return;
  if (unix < CLOCK_OK || (std::isnan(effC[0]) && !now)) return;
  savedMs = ms, saved = true, wasPrepared = now;
  voct::Busy busy("save the temperature");
  Preferences p;
  if (!p.begin("warmth", false)) return;
  const Saved s = {unix, effC[0], {effC[0], effC[1]}, now};
  p.putBytes("last", &s, sizeof s);
  p.end();
  if (now) preparedMs = millis() | 1;
}

std::vector<String> filesOf(uint32_t boot) {  // 0 = of every boot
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
