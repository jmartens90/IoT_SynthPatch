// g++ -std=c++17 -Wall -Iinclude tools/test_wobble.cpp -o /tmp/t && /tmp/t
#undef NDEBUG
#include "wobble.h"

#include <cassert>
#include <cstdio>
using namespace wobble;

int main() {
  for (int t = 0; t < (int)Type::COUNT; t++) {
    Wobble a, b;
    a.seed(1234), b.seed(99);
    float lo = 0, hi = 0, last = 0, step = 0, apart = 0;
    double sum = 0;
    const int N = 600000;  // 10 minutes at 1 kHz
    for (int k = 0; k < N; k++) {
      const float v = a.tick(0.001f, (Type)t, 0.56f), w = b.tick(0.001f, (Type)t, 0.56f);
      assert(v >= -1.0001f && v <= 1.0001f);
      if (k) step = fmaxf(step, fabsf(v - last));
      last = v, sum += v;
      lo = fminf(lo, v), hi = fmaxf(hi, v), apart = fmaxf(apart, fabsf(v - w));
    }
    assert(hi > 0.8f && lo < -0.8f);    // uses its range
    assert(step < 0.012f);              // smooth: no steps you could hear
    assert(fabs(sum / N) < 0.08);       // in tune on average
    assert(apart > (t == 1 ? 0.3f : 0.8f));  // two of them do not move together
  }
  Wobble f;  // very fast stays in range too
  for (int k = 0; k < 10000; k++) assert(fabsf(f.tick(0.001f, Type::Tape, 50)) <= 1.0001f);
  printf("all wobble tests passed\n");
}
