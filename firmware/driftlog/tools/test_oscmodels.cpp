// PC test for include/oscmodels.h:  g++ -std=c++17 -Iinclude tools/test_oscmodels.cpp && ./a.out
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "oscmodels.h"

static int fails = 0;
#define CHECK(c, ...)            \
  if (!(c)) {                    \
    printf("FAIL: " __VA_ARGS__); \
    printf("\n");                \
    fails++;                     \
  }

int main() {
  const float RATE = 20000;
  // every model, a few pitches and knob settings: always finite and within +-1.2
  for (int m = 0; m < oscmodels::COUNT; m++)
    for (float hz : {30.f, 220.f, 1000.f, 4000.f})
      for (float k : {0.f, 0.5f, 1.f}) {
        oscmodels::Osc o;
        float buf[32];
        float peak = 0;
        bool finite = true;
        for (int b = 0; b < 200; b++) {
          o.render(buf, 32, hz, RATE, m, k, 1 - k);
          for (float v : buf) {
            if (!std::isfinite(v)) finite = false;
            peak = fmaxf(peak, fabsf(v));
          }
        }
        CHECK(finite, "%s %g Hz k=%g: not finite", oscmodels::NAMES[m], hz, k);
        CHECK(peak <= 1.2f, "%s %g Hz: peak %g", oscmodels::NAMES[m], hz, peak);
        CHECK(peak > 0.05f, "%s %g Hz k=%g: silent (peak %g)", oscmodels::NAMES[m], hz, k, peak);
      }
  // the sine has the right pitch: count upward zero crossings over 1 s
  {
    oscmodels::Osc o;
    float buf[32], prev = 0;
    int up = 0;
    for (int b = 0; b < 625; b++) {
      o.render(buf, 32, 440, RATE, 0, 0.5f, 0.5f);
      for (float v : buf) {
        if (prev < 0 && v >= 0) up++;
        prev = v;
      }
    }
    CHECK(up >= 439 && up <= 441, "sine 440 Hz: %d cycles", up);
  }
  // knobs glide: a jump of TIMBRE on Morph from 0 to 1 makes no big step between two samples
  {
    oscmodels::Osc o;
    float a[32], b[32];
    o.render(a, 32, 100, RATE, 4, 0.0f, 1.0f);
    o.render(b, 32, 100, RATE, 4, 1.0f, 1.0f);
    float maxStep = fabsf(b[0] - a[31]);
    for (int i = 1; i < 32; i++) maxStep = fmaxf(maxStep, fabsf(b[i] - b[i - 1]));
    CHECK(maxStep < 0.5f, "morph timbre jump: step %g", maxStep);
  }
  printf(fails ? "%d FAILED\n" : "all oscmodels tests passed\n", fails);
  return fails != 0;
}
