#include "storage.h"

#include <LittleFS.h>
#include <SD.h>

#include "datalog.h"
#include "tftbus.h"

namespace storage {

bool onSd() { return datalog::sdPresent(); }

// The file system to use now. fs::FS is the common base class of SD and LittleFS, so the
// rest of the code doesn't care which one it is (polymorphism).
static fs::FS &fsNow() { return onSd() ? (fs::FS &)SD : (fs::FS &)LittleFS; }

// Takes the bus lock only for the SD card (the flash is not on that bus).
struct MaybeLock {
  bool sd = onSd();
  MaybeLock() {
    if (sd) tftbus::lock();
  }
  ~MaybeLock() {
    if (sd) tftbus::unlock();
  }
};

static String folderOf(const String &path) { return path.substring(0, path.lastIndexOf('/')); }

bool read(const String &path, String &out) {
  MaybeLock lk;
  File f = fsNow().open(path, FILE_READ);
  if (!f) return false;
  out = f.readString();
  f.close();
  return true;
}

bool write(const String &path, const String &text) {
  MaybeLock lk;
  fsNow().mkdir(folderOf(path));
  File f = fsNow().open(path, FILE_WRITE);
  if (!f) return false;
  size_t n = f.print(text);
  f.close();
  return n == text.length();
}

bool remove(const String &path) {
  MaybeLock lk;
  return fsNow().remove(path);
}

bool exists(const String &path) {
  MaybeLock lk;
  return fsNow().exists(path);
}

std::vector<Entry> list(const char *dir) {
  std::vector<Entry> out;
  MaybeLock lk;
  File d = fsNow().open(dir);
  if (!d || !d.isDirectory()) return out;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String n = f.name();  // just the file name on Arduino-ESP32 2.x
    n = n.substring(n.lastIndexOf('/') + 1);
    if (!n.endsWith(".txt") || f.isDirectory()) continue;
    out.push_back({n.substring(0, n.length() - 4), (uint32_t)f.size()});
  }
  return out;
}

// SD card found: copy what was saved on the flash before (no card, or an older firmware).
static void copyToSd(const char *dir) {
  File d = LittleFS.open(dir);
  if (!d || !d.isDirectory()) return;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String n = f.name();
    n = n.substring(n.lastIndexOf('/') + 1);
    String path = String(dir) + "/" + n;
    String text = f.readString();
    tftbus::Lock lk;
    if (SD.exists(path)) continue;  // the card's copy wins
    SD.mkdir(dir);
    File o = SD.open(path, FILE_WRITE);
    if (o) {
      o.print(text);
      o.close();
      Serial.printf("storage: copied %s to SD\n", path.c_str());
    }
  }
}

void begin() {
  if (onSd()) {
    copyToSd("/patches");
    copyToSd("/songs");
  }
  Serial.printf("storage: patches and songs on %s\n", onSd() ? "the SD card" : "the flash (no SD card)");
}

}  // namespace storage
