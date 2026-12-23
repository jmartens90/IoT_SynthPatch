// g++ -std=c++17 -Wall -Iinclude tools/test_distort.cpp -o /tmp/t && /tmp/t
#undef NDEBUG
#include "distort.h"

#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace distort;

int main() {
  for (int t = 0; t < (int)Type::COUNT; t++)
    for (float drive : {0.0f, 0.3f, 1.0f, 5.0f}) {
      Distortion d;
      Set s{(Type)t, drive, 1, 1};
      float most = 0, dry = 0, change = 0;
      for (int k = 0; k < 400; k++) {
        float x[16], in[16];
        for (int i = 0; i < 16; i++) in[i] = x[i] = 0.5f * sinf(2 * (float)M_PI * 220 * (k * 16 + i) / 20000);
        d.process(x, 16, s);
        for (int i = 0; i < 16; i++) {
          assert(x[i] == x[i]);
          most = fmaxf(most, fabsf(x[i]));
          dry = fmaxf(dry, fabsf(in[i]));
          change = fmaxf(change, fabsf(x[i] - in[i]));
        }
      }
      assert(most <= 1.0001f && most > 0.4f);
      if (drive == 0) assert(change < 0.08f);  // almost clean
      if (drive >= 1) assert(change > 0.2f);
      float zero[16] = {};  // silence stays silence
      for (int k = 0; k < 20; k++) {
        for (float &z : zero) z = 0;
        d.process(zero, 16, s);
      }
      for (float z : zero) assert(z == 0);
    }
  // mix 0 = the sound as it came in; a slider that jumps does not make the sound jump
  Distortion d;
  float x[16];
  for (float &v : x) v = 0.25f;
  d.process(x, 16, {Type::Fold, 1, 0, 1});
  assert(x[3] == 0.25f);
  Distortion e;
  float last = 0;
  for (int k = 0; k < 60; k++) {
    for (float &v : x) v = 0.1f;
    e.process(x, 16, {Type::Soft, k < 10 ? 0.0f : 1.0f, 1, 1});
    if (k)
      for (float v : x) assert(fabsf(v - last) < 0.06f), last = v;
    last = x[15];
  }
  printf("all distort tests passed\n");
}
