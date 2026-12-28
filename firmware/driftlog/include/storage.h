// storage.h - small text files (patches, songs) on the SD card, or on the flash without one.
//
// The SD card (on the screen module) has gigabytes, the flash only ~3.4 MB that the drift log
// also needs. So patches and songs go to the SD card when there is one, and to the flash
// (LittleFS) otherwise. At boot, patches/songs that are only on the flash are copied to the SD.
// They are read into RAM when you load them: nothing plays straight from the card.
//
// Every SD access takes the screen bus lock (tftbus.h): the SD shares its SPI bus with the screen.
#pragma once
#include <Arduino.h>

#include <vector>

namespace storage {

struct Entry {
  String name;    // without folder and ".txt"
  uint32_t bytes;
};

void begin();                // after datalog::begin() (which mounts both)
bool onSd();                 // true = files go to the SD card
bool read(const String &path, String &out);   // path like "/songs/bass.txt"
bool write(const String &path, const String &text);
bool remove(const String &path);
bool exists(const String &path);
// A piece of memory as a file, on the SD card only (writing there does not disturb the sound)
bool writeBlob(const char *path, const void *data, size_t len);
size_t readBlob(const char *path, void *data, size_t max);  // the bytes read, 0 = no good file
std::vector<Entry> list(const char *dir);     // the .txt files in "/songs" or "/patches"

}  // namespace storage
