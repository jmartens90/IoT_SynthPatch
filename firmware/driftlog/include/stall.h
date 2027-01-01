// stall.h - remembers every long pause, and what the module was doing (v3.28.3)
//
// A crash leaves a report in the flash (crash.h). A pause doesn't: the module stands still for a
// few seconds, goes on, and nobody knows why. So every task calls beat() each time round its
// loop, and voct::Busy times the slow jobs (card, flash, big web pages). What took too long ends up
// in a list of the last 16, shown by /api/crash. It lives in RAM: gone after a restart.
#pragma once
#include <Arduino.h>

namespace stall {

struct Entry {
  uint32_t atMs, ms;  // when it ended, how long it took
  const char *what;   // always a fixed text, so the pointer stays valid
  bool task;          // true = this task stood still, false = this job was slow
};
constexpr int KEEP = 16;
inline Entry list[KEEP];  // "inline" variable (C++17): one copy, shared by all files that include this
inline volatile uint32_t count = 0;
inline portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

inline void note(const char *what, uint32_t ms, bool task) {
  portENTER_CRITICAL(&mux);
  list[count % KEEP] = Entry{millis(), ms, what, task};
  count = count + 1;
  portEXIT_CRITICAL(&mux);
}

// One per task, as a static or local variable. beat() once per round.
class Heart {
 public:
  Heart(const char *name, uint32_t limitMs) : name_(name), limit_(limitMs) {}
  void beat() {
    const uint32_t now = millis();
    if (started_ && now - last_ > limit_) note(name_, now - last_, true);
    last_ = now, started_ = true;  // (until v3.69 this was now | 1: one too far, so two beats in one ms gave 4294967295)
  }

 private:
  const char *name_;
  uint32_t limit_, last_ = 0;
  bool started_ = false;
};

inline String text() {
  String t = "\nlong pauses since the start: " + String((uint32_t)count) + "  (now at " + String(millis() / 1000) + " s)\n";
  const uint32_t n = count, from = n > KEEP ? n - KEEP : 0;
  for (uint32_t i = from; i < n; i++) {
    portENTER_CRITICAL(&mux);
    const Entry e = list[i % KEEP];
    portEXIT_CRITICAL(&mux);
    char b[96];
    snprintf(b, sizeof(b), "  at %u.%u s: %s %s for %u ms\n", (unsigned)(e.atMs / 1000), (unsigned)(e.atMs / 100 % 10),
             e.task ? "the task" : "the job", e.what, (unsigned)e.ms);
    t += b;
  }
  return t;
}

}  // namespace stall
