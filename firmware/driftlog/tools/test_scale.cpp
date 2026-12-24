// PC test for scale.h:  g++ -std=c++17 -Iinclude tools/test_scale.cpp -o /tmp/ts && /tmp/ts
#include <assert.h>
#include <stdio.h>

#include "scale.h"

int main() {
  using namespace scale;
  // C major: C D E F G A B
  assert(inScale(60, 0, 1) && !inScale(61, 0, 1) && inScale(59, 0, 1));
  assert(inScale(-12, 0, 1));                 // negative semitones work too
  assert(snap(61, 0, 1) == 60);               // C# -> C (tie between C and D: lower wins)
  assert(snap(63, 0, 1) == 62);               // D# -> D (tie D/E)
  assert(snap(66, 0, 1) == 65);               // F# -> F
  assert(nearest(60.6f, 0, 1) == 60);         // 0.6 from C, 1.4 from D
  assert(nearest(61.2f, 0, 1) == 62);         // 1.2 from C, 0.8 from D
  assert(snap(61, 9, 2) == 60);               // A minor = the C major notes: C# -> C (tie C/D)
  assert(snap(0, 0, 1) == 0);                 // a rest stays a rest
  assert(snap(61, 0, 0) == 61);               // chromatic: unchanged
  // minor pentatonic in A: A C D E G
  assert(snap(70, 9, 8) == 69 || snap(70, 9, 8) == 72);
  assert(snap(71, 9, 8) == 72);               // B -> C
  // hysteresis: at 61.0 in C major (exact tie) stay on the note we had
  assert(nearestHyst(61.0f, 62, 0, 1, 0.2f) == 62 && nearestHyst(61.0f, 60, 0, 1, 0.2f) == 60);
  assert(nearestHyst(60.7f, 62, 0, 1, 0.2f) == 60);  // 0.7 vs 1.3: 0.6 closer -> switch
  assert(nearestHyst(60.9f, 62, 0, 1, 0.3f) == 62);  // only 0.2 closer -> stay
  // every scale and key: the result is always in the scale and within 6 semitones
  for (int sc = 0; sc < COUNT; sc++)
    for (int k = 0; k < 12; k++)
      for (float f = 20; f < 100; f += 0.13f) {
        int n = nearest(f, k, sc);
        assert(inScale(n, k, sc) && fabsf(n - f) <= 6.0f);
      }
  printf("all scale tests passed\n");
  return 0;
}
