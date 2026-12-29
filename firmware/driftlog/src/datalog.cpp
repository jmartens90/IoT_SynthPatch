#include "datalog.h"

#include <FS.h>
#include <LittleFS.h>
#include <SD.h>
#include <SPI.h>
#include <time.h>

#include <algorithm>
#include <vector>

#include "logday.h"
#include "pins.h"
#include "psram_alloc.h"
#include "tftbus.h"
#include "voct.h"

namespace datalog {

static constexpr int BUF = 240;                  // room for an hour, in PSRAM
static constexpr int WRITE_AT = 4;               // 4 x 15 s = write once a minute (see poll())
static constexpr int CHUNK = 16;                 // records per write
static constexpr size_t KEEP_FREE = 300 * 1024;  // trim old days below this
static Record *buf = nullptr;
static int nBuf = 0;      // records in buf ...
static int nOnSd = 0;     // ... of which the first nOnSd are on the SD card already
static uint32_t oldest = 0;   // time of the first record, 0 = look it up
static size_t usedCache = 0;  // LittleFS counts every block when you ask: remember the answer
static uint32_t nTotal = 0;
static bool sdOk = false;
// The control task adds records while the web server may be reading: guard the RAM buffer.
static SemaphoreHandle_t mtx;
static SemaphoreHandle_t writeMtx;  // one write at a time (control task, web page, serial)
static void lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
static void unlock() { xSemaphoreGive(mtx); }

// File names. Since v3 a day is "/log/YYYYMMDD.r32" (32-byte records). The first driftlog
// (v1) wrote 20-byte records to "/log/YYYYMMDD.bin", and v2/v3 appended their 32-byte records
// to that same .bin file, so an old .bin can hold BOTH sizes one after the other. readDay()
// below untangles that; new records never go into a .bin again.
static String pathOf(uint32_t day) { return "/log/" + String(day) + ".r32"; }
static String legacyPathOf(uint32_t day) { return "/log/" + String(day) + ".bin"; }

#pragma pack(push, 1)
struct RecordV1 {  // driftlog v1: one oscillator, every 10 s
  uint32_t t;
  float hz;
  int16_t errC100;
  uint16_t jitC100;
  int16_t corr10k;
  int16_t tempC100;
  uint16_t rhC100;
  uint8_t vpp20;
  uint8_t flags;
};
#pragma pack(pop)
static_assert(sizeof(RecordV1) == 20, "v1 layout");

static std::vector<uint32_t> days() {
  std::vector<uint32_t> d;
  File dir = LittleFS.open("/log");
  if (!dir || !dir.isDirectory()) return d;
  for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
    String n = f.name();  // "20261221.bin" (some cores return the full path)
    int slash = n.lastIndexOf('/');
    if (slash >= 0) n = n.substring(slash + 1);
    uint32_t v = n.toInt();
    if (v > 20000000) d.push_back(v);
  }
  std::sort(d.begin(), d.end());
  d.erase(std::unique(d.begin(), d.end()), d.end());  // a day can have a .bin and a .r32
  return d;
}

static void trim() {
  while (LittleFS.totalBytes() - LittleFS.usedBytes() < KEEP_FREE) {
    auto d = days();
    if (d.size() <= 1) return;  // never delete today's file
    LittleFS.remove(pathOf(d.front()));
    LittleFS.remove(legacyPathOf(d.front()));
    oldest = 0;
    Serial.printf("log: flash full, deleted day %u\n", d.front());
  }
}

static void appendTo(fs::FS &fs, const Record *r, int n) {
  // Records of one flush can straddle midnight: write each to its own day file.
  int i = 0;
  while (i < n) {
    uint32_t day = logDayOf(r[i].t);
    int j = i;
    while (j < n && logDayOf(r[j].t) == day) j++;
    File f = fs.open(pathOf(day), FILE_APPEND);
    if (f) {
      f.write((const uint8_t *)&r[i], sizeof(Record) * (j - i));
      f.close();
    }
    i = j;
  }
}

// A small read-ahead window over a file, so reading record by record doesn't do a flash
// read for every 20 bytes.
class Window {
 public:
  explicit Window(File &f) : f_(f), size_(f.size()) {}
  size_t size() const { return size_; }
  bool get(size_t pos, void *dst, size_t n) {
    if (pos + n > size_) return false;
    if (pos < start_ || pos + n > start_ + len_) {
      f_.seek(pos);
      start_ = pos;
      len_ = f_.read(buf_, sizeof(buf_));
      voct::breathe();
      if (len_ < n) return false;
    }
    memcpy(dst, buf_ + (pos - start_), n);
    return true;
  }

 private:
  File &f_;
  size_t size_, start_ = 0, len_ = 0;
  uint8_t buf_[1024];
};

static Record fromV1(const RecordV1 &o) {
  Record r{};
  r.t = o.t;
  r.tempC100 = o.tempC100;
  r.rhC100 = o.rhC100;
  r.ch[0] = Channel{o.hz, o.errC100, o.jitC100, o.corr10k, o.vpp20, o.flags};
  return r;
}

// Every record of one day, oldest first: first the old .bin (v1 20-byte records, then maybe
// 32-byte ones appended by v2/v3), then the .r32 file.
static void readDay(uint32_t day, const std::function<void(const Record &)> &fn) {
  // A plausible time for this day file, later than the one before.
  struct tm tm0 = {};
  tm0.tm_year = day / 10000 - 1900;
  tm0.tm_mon = day / 100 % 100 - 1;
  tm0.tm_mday = day % 100;
  // mktime uses the local time zone; the day files are UTC, so allow a day either side.
  uint32_t lo = (uint32_t)mktime(&tm0) - 86400, hi = lo + 3 * 86400;
  uint32_t prev = 0;
  auto ok = [&](uint32_t t) { return t >= lo && t < hi && t > prev; };

  File f = LittleFS.open(legacyPathOf(day), FILE_READ);
  if (f) {
    Window w(f);
    size_t p = 0;
    bool v1 = true;
    while (p < w.size()) {
      if (v1) {
        // A real v1 record: its time is right AND the next 20 bytes are a v1 record too
        // (or the file ends). A 32-byte record read as 20 fails that second check.
        RecordV1 a, b;
        if (w.get(p, &a, sizeof a) && ok(a.t) && a.t % 10 == 0) {
          bool nextOk = !w.get(p + 20, &b, sizeof b) || (b.t > a.t && b.t < a.t + 86400);
          if (nextOk) {
            prev = a.t;
            fn(fromV1(a));
            p += 20;
            continue;
          }
        }
        v1 = false;  // from here on: 32-byte records
      }
      Record r;
      if (!w.get(p, &r, sizeof r)) break;
      if (ok(r.t)) {
        prev = r.t;
        fn(r);
      }
      p += 32;
    }
    f.close();
  }
  f = LittleFS.open(pathOf(day), FILE_READ);
  if (f) {
    Record chunk[32];
    for (;;) {
      size_t got = f.read((uint8_t *)chunk, sizeof(chunk)) / sizeof(Record);
      if (!got) break;
      for (size_t i = 0; i < got; i++)
        if (chunk[i].t > prev) {
          prev = chunk[i].t;
          fn(chunk[i]);
        }
      voct::breathe();
    }
    f.close();
  }
}

bool begin() {
  mtx = xSemaphoreCreateMutex();
  writeMtx = xSemaphoreCreateMutex();
  buf = PsramAllocator<Record>().allocate(BUF);
  if (!LittleFS.begin(true)) {  // true = format if it can't mount (first boot)
    Serial.println("log: LittleFS mount failed");
    return false;
  }
  LittleFS.mkdir("/log");

  // SD on the display module. It shares the SPI bus with the screen, so lock it.
  {
    tftbus::Lock lk;
    sdOk = SD.begin(PIN_SD_CS, tftbus::spi(), 10000000);
    if (sdOk) SD.mkdir("/log");
  }
  Serial.printf("log: flash %u / %u KB used, SD %s\n", (unsigned)(LittleFS.usedBytes() / 1024),
                (unsigned)(LittleFS.totalBytes() / 1024), sdOk ? "found" : "not found");
  oldestTime();  // look these two up now, before anything plays
  fsUsed();
  return true;
}

void add(const Record &r) {
  if (nBuf >= BUF) flush();
  lock();
  if (nBuf < BUF) buf[nBuf++] = r;
  nTotal++;
  unlock();
}

// Copies up to CHUNK records, from place `from` in the buffer
static int peek(int from, Record *out) {
  lock();
  int n = nBuf - from;
  n = n < 0 ? 0 : n > CHUNK ? CHUNK : n;
  if (n) memcpy(out, buf + from, sizeof(Record) * n);
  unlock();
  return n;
}

static void toSd() {  // the SD card has its own chip: writing it doesn't stop the processor
  voct::Busy busy("log to SD");
  Record copy[CHUNK];
  while (int n = peek(nOnSd, copy)) {
    if (sdOk) {
      tftbus::Lock lk;  // the screen may be drawing on the same bus
      appendTo(SD, copy, n);
    }
    lock();
    nOnSd = nOnSd + n > nBuf ? nBuf : nOnSd + n;
    unlock();
  }
}

void flush() {
  xSemaphoreTake(writeMtx, portMAX_DELAY);
  toSd();
  voct::Busy busy("log to flash");
  Record copy[CHUNK];
  while (int n = peek(0, copy)) {
    appendTo(LittleFS, copy, n);
    lock();
    if (nBuf >= n) {  // (eraseAll may have emptied it meanwhile)
      nBuf -= n;
      nOnSd = nOnSd > n ? nOnSd - n : 0;
      memmove(buf, buf + n, sizeof(Record) * nBuf);
    }
    unlock();
  }
  trim();
  usedCache = 0;
  xSemaphoreGive(writeMtx);
}

void poll() {
  // Once a minute the new records go to the SD card and the flash. While the drums play only to
  // the card: the flash gets them at the first 2 s of silence, or after an hour.
  if (nBuf - nOnSd < WRITE_AT && !(nOnSd && voct::flashQuiet())) return;
  if (voct::flashQuiet()) return flush();
  xSemaphoreTake(writeMtx, portMAX_DELAY);
  toSd();
  xSemaphoreGive(writeMtx);
}

bool sdPresent() { return sdOk; }
uint32_t recordCount() { return nTotal; }
// v3.59.1 the size never changes, so ask once. LittleFS.totalBytes() also counts every used block, which
// reads the whole file table, and both cores stand still while the flash is read. The screen asked for it
// on every frame: that made the CV engine need 3 to 5 ms for a round of 1 ms.
size_t fsTotal() {
  static size_t total = 0;
  if (!total) total = LittleFS.totalBytes();  // 0 = not started yet
  return total;
}
size_t fsUsed() {
  if (!usedCache) {  // only after a write
    voct::Busy busy("flash size");
    usedCache = LittleFS.usedBytes();
  }
  return usedCache;
}

static uint32_t oldestUncached() {
  auto d = days();
  if (d.empty()) {
    lock();
    uint32_t t = nBuf ? buf[0].t : 0;
    unlock();
    return t;
  }
  // Read only until the first record (the lambda can't stop readDay, so remember the first).
  uint32_t first = 0;
  for (uint32_t day : d) {
    readDay(day, [&](const Record &r) {
      if (!first) first = r.t;
    });
    if (first) break;
  }
  return first;
}

uint32_t oldestTime() {
  // v3.24.2: finding it means reading a whole day file (180 KB), and that was done again every
  // minute: long enough to interrupt a drum sample. It only changes when a day is deleted.
  if (!oldest) {
    voct::Busy busy("oldest record");
    oldest = oldestUncached();
  }
  return oldest;
}

void forEach(uint32_t from, uint32_t to, const std::function<void(const Record &)> &fn) {
  uint32_t d0 = logDayOf(from), d1 = logDayOf(to), last = 0;
  for (uint32_t day : days()) {
    if (day < d0 || day > d1) continue;
    readDay(day, [&](const Record &r) {
      if (r.t < from || r.t > to) return;
      last = r.t;
      fn(r);
    });
  }
  // then what is not in the flash yet. By time and not by place, as a flush may move them
  Record copy[CHUNK];
  for (int at = 0, n; (n = peek(at, copy)) > 0; at += n)
    for (int i = 0; i < n; i++)
      if (copy[i].t > last && copy[i].t >= from && copy[i].t <= to) {
        last = copy[i].t;
        fn(copy[i]);
      }
}

void listDays(std::function<void(uint32_t, size_t)> fn) {
  for (uint32_t day : days()) {
    File a = LittleFS.open(pathOf(day), FILE_READ), b = LittleFS.open(legacyPathOf(day), FILE_READ);
    fn(day, (a ? a.size() : 0) + (b ? b.size() : 0));
  }
}

bool eraseAll() {
  lock();
  nBuf = nOnSd = 0;
  oldest = 0;
  unlock();
  for (uint32_t day : days()) {
    LittleFS.remove(pathOf(day));
    LittleFS.remove(legacyPathOf(day));
  }
  usedCache = 0;
  oldest = 0;
  return true;  // the SD copy is left alone on purpose
}

}  // namespace datalog
