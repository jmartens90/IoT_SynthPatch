#include "datalog.h"

#include <FS.h>
#include <LittleFS.h>
#include <SD.h>
#include <SPI.h>
#include <time.h>

#include <algorithm>
#include <vector>

#include "pins.h"

namespace datalog {

static constexpr int BUF = 4;                    // 4 x 15 s = write once a minute
static constexpr size_t KEEP_FREE = 300 * 1024;  // trim old days below this
static Record buf[BUF];
static int nBuf = 0;
static uint32_t nTotal = 0;
static bool sdOk = false;
static SPIClass sdSpi(FSPI);
// The control task adds records while the web server may be reading: guard the RAM buffer.
static SemaphoreHandle_t mtx;
static void lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
static void unlock() { xSemaphoreGive(mtx); }

static uint32_t dayOf(uint32_t t) {
  time_t tt = t;
  struct tm tm;
  gmtime_r(&tt, &tm);
  return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

static String pathOf(uint32_t day) { return "/log/" + String(day) + ".bin"; }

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
  return d;
}

static void trim() {
  while (LittleFS.totalBytes() - LittleFS.usedBytes() < KEEP_FREE) {
    auto d = days();
    if (d.size() <= 1) return;  // never delete today's file
    LittleFS.remove(pathOf(d.front()));
    Serial.printf("log: flash full, deleted day %u\n", d.front());
  }
}

static void appendTo(fs::FS &fs, const Record *r, int n) {
  // Records of one flush can straddle midnight: write each to its own day file.
  int i = 0;
  while (i < n) {
    uint32_t day = dayOf(r[i].t);
    int j = i;
    while (j < n && dayOf(r[j].t) == day) j++;
    File f = fs.open(pathOf(day), FILE_APPEND);
    if (f) {
      f.write((const uint8_t *)&r[i], sizeof(Record) * (j - i));
      f.close();
    }
    i = j;
  }
}

bool begin() {
  mtx = xSemaphoreCreateMutex();
  if (!LittleFS.begin(true)) {  // true = format if it can't mount (first boot)
    Serial.println("log: LittleFS mount failed");
    return false;
  }
  LittleFS.mkdir("/log");

  // SD on the display module. Keep the display deselected so it ignores the traffic.
  pinMode(PIN_TFT_CS, OUTPUT);
  digitalWrite(PIN_TFT_CS, HIGH);
  sdSpi.begin(PIN_TFT_SCLK, PIN_TFT_MISO, PIN_TFT_MOSI, PIN_SD_CS);
  sdOk = SD.begin(PIN_SD_CS, sdSpi, 10000000);
  if (sdOk) SD.mkdir("/log");
  Serial.printf("log: flash %u / %u KB used, SD %s\n", (unsigned)(LittleFS.usedBytes() / 1024),
                (unsigned)(LittleFS.totalBytes() / 1024), sdOk ? "found" : "not found");
  return true;
}

void add(const Record &r) {
  lock();
  if (nBuf < BUF) buf[nBuf++] = r;
  nTotal++;
  bool full = nBuf >= BUF;
  unlock();
  if (full) flush();
}

void flush() {
  Record copy[BUF];
  lock();
  int n = nBuf;
  memcpy(copy, buf, sizeof(Record) * n);
  nBuf = 0;
  unlock();
  if (!n) return;
  appendTo(LittleFS, copy, n);
  if (sdOk) appendTo(SD, copy, n);
  trim();
}

bool sdPresent() { return sdOk; }
uint32_t recordCount() { return nTotal; }
size_t fsTotal() { return LittleFS.totalBytes(); }
size_t fsUsed() { return LittleFS.usedBytes(); }

uint32_t oldestTime() {
  auto d = days();
  if (d.empty()) {
    lock();
    uint32_t t = nBuf ? buf[0].t : 0;
    unlock();
    return t;
  }
  File f = LittleFS.open(pathOf(d.front()), FILE_READ);
  Record r;
  if (f && f.read((uint8_t *)&r, sizeof r) == sizeof r) return r.t;
  return 0;
}

void forEach(uint32_t from, uint32_t to, const std::function<void(const Record &)> &fn) {
  uint32_t d0 = dayOf(from), d1 = dayOf(to);
  Record chunk[32];
  for (uint32_t day : days()) {
    if (day < d0 || day > d1) continue;
    File f = LittleFS.open(pathOf(day), FILE_READ);
    if (!f) continue;
    for (;;) {
      size_t got = f.read((uint8_t *)chunk, sizeof(chunk)) / sizeof(Record);
      if (!got) break;
      for (size_t i = 0; i < got; i++)
        if (chunk[i].t >= from && chunk[i].t <= to) fn(chunk[i]);
      yield();
    }
  }
  Record copy[BUF];
  lock();
  int n = nBuf;
  memcpy(copy, buf, sizeof(Record) * n);
  unlock();
  for (int i = 0; i < n; i++)
    if (copy[i].t >= from && copy[i].t <= to) fn(copy[i]);
}

void listDays(std::function<void(uint32_t, size_t)> fn) {
  for (uint32_t day : days()) {
    File f = LittleFS.open(pathOf(day), FILE_READ);
    fn(day, f ? f.size() : 0);
  }
}

bool eraseAll() {
  lock();
  nBuf = 0;
  unlock();
  for (uint32_t day : days()) LittleFS.remove(pathOf(day));
  return true;  // the SD copy is left alone on purpose
}

}  // namespace datalog
