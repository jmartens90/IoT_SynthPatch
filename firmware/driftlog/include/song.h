// song.h - a long sequence for the sequencer: up to 2048 steps, 2 voices.
//
// The 16-step sequencer is fine for a riff; a "song" is for a whole part imported from a
// MIDI file: 2048 steps = 256 beats (64 bars of 4/4) at 1/32, or 512 beats at 1/16.
//
// Every step of every voice is one byte:
//     0        rest (the gate is low, the V/oct keeps the last pitch)
//     1..127   a NEW note starts on this step (the gate retriggers, an envelope fires)
//     129..255 the note (value - 128) is still held from the step before (a tie: the gate
//              stays high, nothing retriggers). That is how long notes and legato survive
//              the step grid.
// Voice 1 plays on V/oct A, voice 2 on V/oct B (when they are set to "Sequencer").
//
// The file on the SD card (/songs/<name>.txt) is text:
//     steps=256
//     div=14             step length, index into DIV_TICKS (14 = 1/16)
//     a=36,164,164,0,...  voice 1, one value per step
//     b=...               voice 2 (optional)
//
// Plain C++ (no Arduino): tools/test_song.cpp tests it on a PC.
//
// C++ lesson: SongBank is a "double buffer". The 1 kHz engine reads one Song while the web
// task fills the other; publish() then swaps them with one atomic write. The engine never
// sees a half-loaded song, and nobody has to wait for a lock.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <string>

#include "patch.h"

struct Song {
  static constexpr int MAX_STEPS = 2048;
  static constexpr uint8_t TIE = 128;
  uint16_t steps = 0;  // 0 = empty
  uint8_t div = patch::DIV_EIGHTH + 3;  // 1/16
  uint8_t voices = 1;
  uint8_t v[2][MAX_STEPS] = {};

  static bool isNew(uint8_t x) { return x > 0 && x < TIE; }
  static bool isTie(uint8_t x) { return x > TIE; }
  static uint8_t noteOf(uint8_t x) { return x & 0x7F; }

  std::string toText() const {
    std::string out = "# SynthPatch song\nsteps=" + std::to_string(steps) + "\ndiv=" + std::to_string(div) + "\n";
    for (int k = 0; k < voices; k++) {
      out += k ? "b=" : "a=";
      for (int i = 0; i < steps; i++) out += (i ? "," : "") + std::to_string(v[k][i]);
      out += "\n";
    }
    return out;
  }

  // false = not a song file. Values out of range are clamped, missing steps are rests.
  bool fromText(const std::string &t) {
    // Not "*this = Song()": that builds a second song of 4 KB on the stack first
    steps = 0;
    div = patch::DIV_EIGHTH + 3;
    voices = 1;
    memset(v, 0, sizeof(v));
    bool any = false;
    size_t pos = 0;
    while (pos < t.size()) {
      size_t nl = t.find('\n', pos);
      if (nl == std::string::npos) nl = t.size();
      size_t eq = t.find('=', pos);
      if (eq != std::string::npos && eq < nl && t[pos] != '#') {
        std::string key = t.substr(pos, eq - pos);
        const char *p = t.c_str() + eq + 1, *end = t.c_str() + nl;
        if (key == "steps") {
          long n = strtol(p, nullptr, 10);
          steps = (uint16_t)(n < 1 ? 1 : n > MAX_STEPS ? MAX_STEPS : n);
          any = true;
        } else if (key == "div") {
          long d = strtol(p, nullptr, 10);
          div = (uint8_t)(d >= 0 && d < patch::DIV_COUNT ? d : patch::DIV_EIGHTH + 3);
        } else if (key == "a" || key == "b") {
          int k = key == "a" ? 0 : 1;
          if (k == 1) voices = 2;
          for (int i = 0; i < MAX_STEPS && p < end; i++) {
            char *e;
            long x = strtol(p, &e, 10);
            v[k][i] = (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x);
            if (e == p) break;
            p = *e == ',' ? e + 1 : e;
          }
        }
      }
      pos = nl + 1;
    }
    return any && steps > 0;
  }
};

class SongBank {
 public:
  const Song *current() const { return buf_[cur_.load()].steps ? &buf_[cur_.load()] : nullptr; }
  Song &spare() { return buf_[1 - cur_.load()]; }  // fill this one ...
  void publish() { cur_.store(1 - cur_.load()); }  // ... then make it the current one
  void clear() {
    spare().steps = 0;
    publish();
  }

 private:
  Song buf_[2];
  std::atomic<int> cur_{0};
};
