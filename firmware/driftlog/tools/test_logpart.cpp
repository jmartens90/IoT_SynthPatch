// The log in pieces for the app: g++ -std=c++17 -Iinclude tools/test_logpart.cpp -o t && ./t
#include <vector>

#include "logpart.h"

static int checks = 0, wrong = 0;
#define CHECK(x) (checks++, (x) ? 0 : (wrong++, printf("line %d: %s\n", __LINE__, #x)))

struct Ch { float hz; int16_t errC100; uint16_t jitC100; int16_t corr10k; uint8_t vpp20, flags; };
struct Rec { uint32_t t; int16_t tempC100; uint16_t rhC100; Ch ch[2]; };

int main() {
  using namespace logpart;
  {  // one minute, and a second one without a sensor, with a played note
    Minutes m;
    std::string s;
    for (int i = 1; i <= 4; i++) m.add(Rec{6000u + i * 15, (int16_t)(2200 + i), 4500, {{261.5f, 100, 0, 50, 0, 0}, {0, 0, 0, 0, 0, 0}}}, 64, s);
    CHECK(s.empty());
    for (int i = 1; i <= 4; i++) m.add(Rec{6060u + i * 15, INT16_MIN, 0xFFFF, {{130.0f, -7, 0, 0, 0, (uint8_t)(i == 1 ? 64 : 0)}, {440.0f, 5, 0, 0, 0, 64}}}, 64, s);
    CHECK(s == "6000,2202,4500,26150.00,-500,,\n" || s == "6000,2203,4500,26150.00,-500,,\n");
    s.clear(), m.finish(s);
    CHECK(s == "6060,,,13000.00,-7,,\n");
    s.clear(), m.finish(s);
    CHECK(s.empty());
  }
  // the ranges follow each other without a hole, and end at the last whole minute
  CHECK(lastLine(range(0, 0, 100000)) == "end,99960\n");           // no log yet
  CHECK(lastLine(range(200000, 5000, 100000)) == "end,99960\n");   // the phone's clock is ahead
  uint32_t at = 0, now = 1798490437, oldest = now - 16 * 86400 - 7;
  int parts = 0;
  for (;; parts++) {
    const Range r = range(at, oldest, now);
    CHECK(r.from % 60 == 0 && r.to % 60 == 0 && r.to - r.from <= SPAN && (at == 0 || r.from == at));
    at = r.to;
    if (!r.more) break;
  }
  CHECK(at == now - now % 60 && parts == 63);
  // every record lands in exactly one minute, whatever the pieces are
  std::string all;
  for (uint32_t from = 6000; from < 6000 + 7200; from += 1800) {
    Minutes m;
    for (uint32_t t = 6007; t < 13200; t += 15)
      if (t > from && t <= from + 1800) m.add(Rec{t, 2000, 5000, {{100, 0, 0, 0, 0, 0}, {100, 0, 0, 0, 0, 0}}}, 64, all);
    m.finish(all);
  }
  int lines = 0;
  for (char c : all) lines += c == '\n';
  CHECK(lines == 120);
  printf("logpart: %d checks, %d wrong\n", checks, wrong);
  return wrong ? 1 : 0;
}
