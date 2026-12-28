// PC test for the MIDI voice allocator:  g++ -std=c++17 -Iinclude tools/test_voices.cpp -o t && ./t
#include <cstdio>

#include "patch.h"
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
  // v3.34 low / high: voice 0 = lowest key, voice 1 = highest
  VoiceAllocator s;
  s.setMode(2);
  s.noteOn(60, 100);
  CHECK(s.voice(0).gate && s.voice(1).gate && s.voice(0).note == 60 && s.voice(1).note == 60);  // one key: both
  uint32_t t0 = s.voice(0).trigCount, t1 = s.voice(1).trigCount;
  s.noteOn(67, 90);
  CHECK(s.voice(0).note == 60 && s.voice(1).note == 67);
  CHECK(s.voice(0).trigCount == t0 && s.voice(1).trigCount == t1 + 1);  // only the high one starts again
  s.noteOn(64, 80);
  CHECK(s.voice(0).note == 60 && s.voice(1).note == 67 && s.voice(1).trigCount == t1 + 1);  // in between: silent
  s.noteOn(48, 70);
  CHECK(s.voice(0).note == 48 && s.voice(0).velocity == 70 && s.voice(1).note == 67);
  s.noteOff(67, 1000);
  s.tick(1030);
  CHECK(s.voice(1).note == 67 && s.voice(1).gate);  // waits a moment
  s.tick(1042);
  CHECK(s.voice(1).note == 64 && s.voice(1).gate && s.voice(1).trigCount == t1 + 1);  // next highest, no new envelope
  s.noteOff(48, 2000);
  s.noteOff(60, 2010);
  s.noteOff(64, 2020);
  s.tick(2100);
  CHECK(!s.voice(0).gate && !s.voice(1).gate && s.voice(0).note == 48 && s.voice(1).note == 64);  // chord let go: no jump
  s.noteOn(50, 100);  // overlapping melody: both voices follow
  s.noteOn(52, 100);
  s.noteOff(50, 3000);
  s.tick(3050);
  CHECK(s.voice(0).note == 52 && s.voice(1).note == 52 && s.voice(0).gate);
  s.noteOff(52, 3100);
  for (int n = 40; n < 60; n++) {  // every single key reaches both voices
    s.noteOn(n, 100);
    CHECK(s.voice(0).gate && s.voice(1).gate && s.voice(0).note == n && s.voice(1).note == n);
    s.noteOff(n, 4000);
    CHECK(!s.voice(0).gate && !s.voice(1).gate);
  }
  s.setMode(3);  // the old way: in turn
  s.noteOn(60, 100);
  CHECK(s.voice(0).gate != s.voice(1).gate);
  // v3.35 four voices: a chord of four keys, each on its own voice
  VoiceAllocator q;
  q.setMode(4);
  CHECK(q.voices() == 4);
  const uint8_t chord[4] = {48, 55, 64, 71};
  for (uint8_t n : chord) q.noteOn(n, 100);
  for (int i = 0; i < 4; i++) {
    int on = 0;
    for (int k = 0; k < 4; k++) on += q.voice(k).gate && q.voice(k).note == chord[i];
    CHECK(on == 1);
  }
  CHECK(q.newest().note == 71);
  q.noteOn(76, 100);  // a fifth key takes the voice of the oldest one ...
  CHECK(q.voice(0).note == 76 && q.voice(1).note == 55);
  q.noteOff(76);      // ... and gives it back
  CHECK(q.voice(0).note == 48 && q.voice(0).gate);
  for (uint8_t n : chord) q.noteOff(n);
  CHECK(!q.anyGate());
  q.noteOn(60, 100);
  q.setMode(2);  // another mode: nothing keeps hanging
  CHECK(!q.anyGate() && q.voices() == 2);
  for (int v = 0; v < 4; v++) CHECK(patch::voiceOfTrig(patch::trigOfVoice(v)) == v);
  {  // v3.43 the sustain pedal. Low / high: the bass rings on under a melody
    VoiceAllocator p;
    p.setMode(2);
    p.pedal(true);
    p.noteOn(48, 100);
    p.noteOff(48);
    CHECK(p.voice(0).gate && p.voice(0).note == 48);
    p.noteOn(72, 100);
    p.noteOff(72);
    p.noteOn(67, 100);
    CHECK(p.voice(0).note == 48 && p.voice(0).gate && p.voice(1).note == 67 && p.voice(1).gate);
    p.noteOn(40, 90);
    CHECK(p.voice(0).note == 40 && p.voice(1).note == 67);
    p.noteOff(40);
    p.pedal(false, 1000);  // the finger is still on 67
    p.tick(1100);
    CHECK(p.voice(0).note == 67 && p.voice(1).note == 67 && p.anyGate());
    p.noteOff(67);
    CHECK(!p.anyGate());
    VoiceAllocator f;  // a fresh one: its voices are used in the order 0, 1, 2, 3
    f.setMode(4);  // four in turn: a note without a finger is taken first
    f.pedal(true);
    for (int n = 50; n <= 56; n += 2) f.noteOn(n, 100);
    f.noteOff(54);
    CHECK(f.voice(2).gate);
    f.noteOn(80, 100);
    CHECK(f.voice(2).note == 80 && f.voice(0).note == 50);
    f.noteOff(50);
    f.pedal(false);
    CHECK(!f.voice(0).gate && f.voice(1).gate && f.voice(2).gate);
  }
  printf(fails ? "%d checks failed\n" : "all voice checks passed\n", fails);
  return fails != 0;
}
