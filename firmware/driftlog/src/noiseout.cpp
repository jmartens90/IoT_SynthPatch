#pragma GCC optimize("O2")  // render() runs 1250 times a second
#include "noiseout.h"

#include <atomic>

#include "Hot.h"
#include "voct.h"

namespace noiseout {

struct Set {  // written by the engine, read by the synth task
  std::atomic<uint8_t> type{0};
  std::atomic<float> level{0}, offset{0};
};
static Set sets[3];
static noise::Hiss hisses[3];

void set(int out, noise::Type type, float level, float offset) {
  sets[out].type = (uint8_t)type;
  sets[out].level = level;
  sets[out].offset = offset;
}

// false = "this is not music": noise can go on for hours, and the settings and the log have to be saved some time
HOT static bool render(float *a, float *b, float *cv, int n) {
  float *const to[3] = {a, b, cv};
  for (int k = 0; k < 3; k++) {
    for (int i = 0; i < n; i++) to[k][i] = 0;
    const float level = sets[k].level, offset = sets[k].offset;
    if (level != 0 || offset != 0 || !hisses[k].silent()) hisses[k].add((noise::Type)(uint8_t)sets[k].type, level, offset, to[k], n);
  }
  return false;
}

void begin() { voct::audioBegin(render); }

}  // namespace noiseout
