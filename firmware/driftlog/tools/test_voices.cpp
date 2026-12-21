// PC test for the MIDI voice allocator:  g++ -std=c++17 -Iinclude tools/test_voices.cpp -o t && ./t
#include <cstdio>

#include "voices.h"

static int fails = 0;
#define CHECK(c)                                     \
  do {                                               \
    if (!(c)) {                                      \
      printf("FAIL line %d: %s\n", __LINE__, #c);    \
      fails++;                                       \
    }                                                \
  } while (0)

int main() {
  VoiceAllocator v;
  // two voices: C then E -> one each
  v.setVoices(2);
  v.noteOn(60, 100);
  v.noteOn(64, 90);
  CHECK(v.voice(0).gate && v.voice(0).note == 60);
  CHECK(v.voice(1).gate && v.voice(1).note == 64);
  // third note G steals the oldest (C, voice 0)
  v.noteOn(67, 80);
  CHECK(v.voice(0).note == 67 && v.voice(1).note == 64);
  // release G while C is still held -> voice 0 goes back to C
  v.noteOff(67);
  CHECK(v.voice(0).gate && v.voice(0).note == 60);
  v.noteOff(60);
  v.noteOff(64);
  CHECK(!v.voice(0).gate && !v.voice(1).gate);

  // mono: last note priority, back to the held one, retrigger counts
  v.setVoices(1);
  v.noteOn(48, 100);
  uint32_t t = v.voice(0).trigCount;
  v.noteOn(55, 100);
  CHECK(v.voice(0).note == 55 && v.voice(0).trigCount == t + 1);
  v.noteOff(55);
  CHECK(v.voice(0).gate && v.voice(0).note == 48);
  v.noteOff(48);
  CHECK(!v.voice(0).gate);
  CHECK(!v.voice(1).gate);
  printf(fails ? "%d checks failed\n" : "all voice checks passed\n", fails);
  return fails != 0;
}
