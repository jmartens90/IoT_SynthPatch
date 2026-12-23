// g++ -std=c++17 -Wall -Iinclude tools/test_noise.cpp -o /tmp/t && /tmp/t
#undef NDEBUG
#include "noise.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>
using namespace noise;

int main() {
  // slow = how much of the power is in the average of 32 values: high for pink, highest for brown
  float slow[(int)Type::COUNT];
  for (int t = 0; t < (int)Type::COUNT; t++) {
    std::mt19937 r(1);
    std::uniform_real_distribution<float> u(-1, 1);
    Noise n;
    double sum = 0, pow = 0, slowPow = 0, block = 0, top = 0;
    const int N = 320000;
    for (int i = 1; i <= N; i++) {
      float v = n.tick((Type)t, u(r));
      assert(v >= -1 && v <= 1);
      sum += v, pow += v * v, block += v;
      top = std::max(top, (double)std::fabs(v));
      if (i % 32 == 0) slowPow += (block / 32) * (block / 32) * 32, block = 0;
    }
    assert(std::fabs(sum / N) < 0.05);          // swings around 0
    assert(top > 0.8 && pow / N > 0.02);        // and uses the range
    slow[t] = slowPow / pow;
  }
  assert(slow[(int)Type::Blue] < slow[(int)Type::White]);
  assert(slow[(int)Type::White] < slow[(int)Type::Pink]);
  assert(slow[(int)Type::Pink] < slow[(int)Type::Brown]);
  printf("all noise tests passed\n");
}
