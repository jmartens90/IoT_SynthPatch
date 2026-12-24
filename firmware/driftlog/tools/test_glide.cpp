// g++ -std=c++17 -Wall -Iinclude tools/test_glide.cpp -o /tmp/t && /tmp/t
#include "glide.h"

#include <cassert>
#include <cstdio>

int main() {
  Glide g;
  assert(g.tick(1, false, 0.001f, 0.1f) == 1);  // the first note: nothing to slide from
  // An octave up in 100 ms: always closer, never past it, 95 % after 100 ms
  float last = 1;
  for (int ms = 1; ms <= 100; ms++) {
    const float v = g.tick(2, false, 0.001f, 0.1f);
    assert(v > last && v < 2);
    last = v;
  }
  assert(fabsf(last - 1.95f) < 0.01f && g.moving(2));
  for (int ms = 0; ms < 400; ms++) last = g.tick(2, false, 0.001f, 0.1f);
  assert(last == 2 && !g.moving(2));  // arrives exactly
  assert(g.tick(0, true, 0.001f, 0.1f) == 0);   // not tied: jumps
  assert(g.tick(-1, false, 0.001f, 0) == -1);   // 0 ms = off
  g.reset();
  assert(g.tick(3, false, 0.001f, 1) == 3);
  printf("all glide tests passed\n");
}
