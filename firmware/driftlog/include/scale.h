// scale.h - musical keys and scales, for quantizing in key (v3.13).
//
// A scale is stored as a 12-bit "mask": bit n set = the note n semitones above the key's root
// belongs to the scale. C major = root C, steps 0 2 4 5 7 9 11 -> bits 0,2,4,5,7,9,11.
// Used by the pitch quantizer (tuner.cpp: the VCO is pulled to the nearest note IN the scale),
// and to snap MIDI and sequencer notes before they go to the V/oct jacks (modengine.cpp).
//
// Plain C++ (no Arduino), tested on a PC in tools/test_scale.cpp.
//
// C++ lesson: `constexpr` functions can run at compile time. mask() below turns a list of
// semitones into the bit mask while compiling, so the table costs no work on the ESP32.
#pragma once
#include <stdint.h>
#include <math.h>

#include <initializer_list>

namespace scale {

constexpr const char *KEY_NAMES[] = {"C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

// The same scales and order as the web page's sequencer grid (patchpage.h, SCALES).
constexpr const char *SCALE_NAMES[] = {"Chromatic", "Major/Ionian", "Minor/Aeolian", "Dorian", "Phrygian",
                                       "Lydian",    "Mixolydian",   "Locrian",       "Pentatonic minor",
                                       "Pentatonic major", "Blues", "Harmonic minor"};
constexpr int COUNT = sizeof(SCALE_NAMES) / sizeof(SCALE_NAMES[0]);

constexpr uint16_t bits(std::initializer_list<int> steps) {
  uint16_t m = 0;
  for (int s : steps) m |= 1u << s;
  return m;
}
constexpr uint16_t MASKS[COUNT] = {
    0xFFF,                              // chromatic: every note
    bits({0, 2, 4, 5, 7, 9, 11}),       // major
    bits({0, 2, 3, 5, 7, 8, 10}),       // natural minor
    bits({0, 2, 3, 5, 7, 9, 10}),       // dorian
    bits({0, 1, 3, 5, 7, 8, 10}),       // phrygian
    bits({0, 2, 4, 6, 7, 9, 11}),       // lydian
    bits({0, 2, 4, 5, 7, 9, 10}),       // mixolydian
    bits({0, 1, 3, 5, 6, 8, 10}),       // locrian
    bits({0, 3, 5, 7, 10}),             // minor pentatonic
    bits({0, 2, 4, 7, 9}),              // major pentatonic
    bits({0, 3, 5, 6, 7, 10}),          // blues
    bits({0, 2, 3, 5, 7, 8, 11}),       // harmonic minor
};

// Is this MIDI note (or any semitone number, also negative) in the scale?
inline bool inScale(int note, int key, int sc) {
  if (sc <= 0 || sc >= COUNT) return true;
  int d = ((note - key) % 12 + 12) % 12;  // % of a negative number is negative in C++: fix it
  return MASKS[sc] >> d & 1;
}

// The scale note closest to a pitch given in semitones (a float: 60.3 = C4 + 30 cents).
// On a tie the lower note wins. Every scale has a note in any 12 semitones, so the search
// over 7 notes below and above always finds one.
inline int nearest(float semis, int key, int sc) {
  int n = (int)floorf(semis), best = n;
  float bestD = 1e9f;
  for (int c = n - 7; c <= n + 7; c++) {  // low to high, so on a tie the lower note stays
    float d = fabsf(semis - c);
    if (inScale(c, key, sc) && d < bestD) {
      bestD = d;
      best = c;
    }
  }
  return best;
}

// Snap a MIDI note (0 = rest stays 0) to the scale.
inline uint8_t snap(uint8_t note, int key, int sc) {
  if (!note) return 0;
  int n = nearest((float)note, key, sc);
  return (uint8_t)(n < 1 ? 1 : n > 127 ? 127 : n);
}

// With hysteresis, for a pitch that wanders (the quantizer listening to a VCO): keep the
// current note until another scale note is at least `hyst` semitones closer. That stops a pitch
// right between two notes from flipping back and forth.
inline int nearestHyst(float semis, int current, int key, int sc, float hyst) {
  int c = nearest(semis, key, sc);
  if (c == current || !inScale(current, key, sc)) return c;
  return fabsf(semis - current) - fabsf(semis - c) > hyst ? c : current;
}

}  // namespace scale
