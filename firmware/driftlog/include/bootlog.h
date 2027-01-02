// bootlog.h - why did the module start, every time? (v3.69)
//
// crash.h only knows the last crash, and the next one writes over it. So every start adds one line to a list in the
// flash (/boots.bin): the reason, and what the module was doing just before. That last part is kept in the RTC
// memory while it runs (src/thermstate.cpp): a restart or a watchdog leaves it alone, only losing the power erases it.
//   /api/boots = the list as text, newest first
// Only the record and its text: tested with tools/test_warmup.cpp.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace bootlog {
constexpr uint32_t MAGIC = 0x31474C42;  // "BLG1"
constexpr int KEEP = 48;                // starts in the list

// What the run before this one wrote down every second
struct Before {
  uint32_t ranMs = 0, unix = 0;  // how long it ran, and the last clock time. 0 = not known
  uint32_t heapMin = 0;          // the least free internal memory it ever had, bytes
  char job[40] = "";             // the calculation that was going on, "" = none
};
struct Entry {  // of the file
  uint32_t magic = MAGIC, bootId = 0;
  uint8_t reason = 0;       // esp_reset_reason_t
  uint8_t power = 0;        // 1 = the power was off
  uint8_t haveBefore = 0;   // the RTC memory was still good
  uint8_t depth = 0;        // how many addresses there are in `bt`
  Before before;
  char task[16] = "";       // after a crash: which task, and where
  char build[12] = "";      // the build that crashed (the addresses belong to that one)
  uint32_t bt[8] = {};
};
static_assert(sizeof(Entry) == 124, "file layout");

inline const char *reasonName(int r) {  // the numbers of esp_reset_reason_t
  static const char *N[] = {"not known", "power on", "reset pin", "restart by the firmware", "crash", "watchdog (interrupts blocked)",
                            "watchdog (a task kept core 0 busy)", "watchdog", "woke up", "supply voltage too low"};
  return r >= 0 && r < (int)(sizeof N / sizeof *N) ? N[r] : "other";
}
inline std::string text(const Entry &e) {
  char b[160];
  snprintf(b, sizeof b, "start %lu: %s", (unsigned long)e.bootId, reasonName(e.reason));
  std::string s = b;
  if (e.haveBefore) {
    snprintf(b, sizeof b, "\n  before it: ran %lu s, last clock %lu, least free memory %lu KB", (unsigned long)(e.before.ranMs / 1000), (unsigned long)e.before.unix,
             (unsigned long)(e.before.heapMin / 1024));
    s += b;
    if (e.before.job[0]) s += std::string(", busy with: ") + std::string(e.before.job, strnlen(e.before.job, sizeof e.before.job));
  } else {
    s += e.power ? "\n  the power was off, so nothing is known of before" : "\n  nothing is known of before";
  }
  if (e.task[0]) {
    s += "\n  task " + std::string(e.task, strnlen(e.task, sizeof e.task)) + ", build " + std::string(e.build, strnlen(e.build, sizeof e.build)) + ":";
    for (int i = 0; i < e.depth && i < 8; i++) snprintf(b, sizeof b, " 0x%08lx", (unsigned long)e.bt[i]), s += b;
  }
  return s + "\n";
}
}  // namespace bootlog
