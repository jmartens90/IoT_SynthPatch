// g++ -std=c++17 -Wall -Iinclude tools/test_logday.cpp -o /tmp/t && /tmp/t
#include "logday.h"

#include <cassert>
#include <cstdio>
#include <ctime>
#include <initializer_list>

int main() {
  assert(logDayOf(0) == 19700101);
  assert(logDayOf(1797938052) == 20261222);
  assert(logDayOf(0xFFFFFFFF) == 21060207);  // "everything": later than any log file
  // Every day up to 2106, first and last second, against the PC's own calendar (64-bit time)
  for (uint64_t t = 0; t < 0xFFFFFFFF; t += 86400)
    for (uint64_t s : {t, t + 86399}) {
      if (s > 0xFFFFFFFF) continue;
      const time_t tt = (time_t)s;
      const struct tm g = *gmtime(&tt);
      assert(logDayOf((uint32_t)s) == (uint32_t)((g.tm_year + 1900) * 10000 + (g.tm_mon + 1) * 100 + g.tm_mday));
    }
  printf("logday ok\n");
}
