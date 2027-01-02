// The bookkeeping of the audio input (rxhealth.h), with a simulated driver.
//   g++ -std=c++17 -O2 -Wall -Iinclude tools/test_rxhealth.cpp -o /tmp/t && /tmp/t
#include <cstdio>
#include <cstring>

#include "rxhealth.h"
#include "tonemeter.h"

static int bad = 0;
static void check(bool ok, const char *what) {
  if (!ok) bad++;
  printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

// A DMA that fills a block every 5333 us into a queue of 7, and a task that needs busyUs per block
// late = every so many blocks the interrupt comes too late, and two blocks give one report
static rxhealth::Report run(double busyUs, double seconds, double stopAtS = 0, double stopMs = 0, int late = 0) {
  rxhealth::Watch w;
  const double every = 256e6 / 48000;
  double now = 1000, next = 1000 + every;
  int queue = 0, made = 0, lost = 0, nr = 0;
  bool stopped = false;
  while (now < seconds * 1e6) {
    auto fill = [&] {
      while (next <= now) {
        if (late && ++nr % late == 0) {
          next += every;
          continue;
        }
        if (queue == 7) lost++;
        else queue++;
        made++, next += every;
      }
    };
    fill();
    while (!queue) now = next, fill();
    queue--;
    w.block((int64_t)now, 256, false, false, made, lost);
    made = lost = 0;
    now += busyUs, w.worked((uint32_t)busyUs);
    if (!stopped && stopMs && now > stopAtS * 1e6) stopped = true, now += stopMs * 1000;
  }
  return w.report();
}

int main() {
  const auto good = run(900, 20);
  printf("     good: taken %.0f made %.0f need %.0f %%\n", good.takenFps, good.madeFps, good.needPercent());
  check(std::abs(good.takenFps - 48000) < 150 && std::abs(good.madeFps - 48000) < 150 && !good.lost, "a fast task gets everything");
  check(!strcmp(rxhealth::verdict(good), "Every sample arrives"), "and it says so");
  const auto slow = run(6400, 20);  // 6.4 ms of work for 5.33 ms of sound = 40000 per second
  printf("     slow: taken %.0f made %.0f lost %u need %.0f %%\n", slow.takenFps, slow.madeFps, slow.lost, slow.needPercent());
  check(std::abs(slow.takenFps - 40000) < 200 && std::abs(slow.madeFps - 48000) < 200, "a slow task: 40000 of the 48000 arrive");
  check(slow.gapTopUs < 38000, "while no gap between two reads is ever long: the old check can't see this");
  check(strstr(rxhealth::verdict(slow), "takes too long"), "the verdict names the work");
  const auto pause = run(900, 20, 5, 120);
  printf("     pause: lost %u at %u s, longest gap %u us, bad windows %u of %u\n", pause.lost, pause.firstLostS, pause.gapTopUs, pause.badWindows, pause.windows);
  check(pause.lost >= 13 && pause.lost <= 17 && pause.badWindows == 1, "one pause of 120 ms loses 15 or so blocks, in one window");
  check(pause.firstLostS >= 4 && pause.firstLostS <= 5 && strstr(rxhealth::verdict(pause), "earlier"), "and it knows when");
  const auto blocked = run(900, 20, 0, 0, 6);
  printf("     blocked: taken %.0f made %.0f lost %u missed %u\n", blocked.takenFps, blocked.madeFps, blocked.lost, blocked.missed);
  check(std::abs(blocked.takenFps - 40000) < 300 && !blocked.lost, "interrupts blocked: 40000 arrive and the driver reports no overflow at all");
  check(std::abs((int)blocked.missed - 625) < 5 && strstr(rxhealth::verdict(blocked), "interrupts"), "the clock still shows how many are gone");
  check(!good.missed && !good.badWindows, "a good run misses nothing");

  // v3.72.4 one short flash write: the interrupt stays away for 20 ms, so three blocks are gone and no read is 38 ms late
  {
    rxhealth::Watch w;
    rxhealth::Event e;
    const double every = 256e6 / 48000;
    int holes = 0, told = 0;
    double t = 1000;
    for (int i = 0; i < 2000; i++) {
      t += i == 1000 ? 4 * every : every;
      const double late = i % 7 == 3 ? 3000 : 0;  // sometimes the task is a bit late: that is no hole
      holes += w.block((int64_t)(t + late), 256, false, false, 1, 0);
      w.blame("log to flash");
      w.worked(900);
      told += w.event(e);
    }
    printf("     short: holes %d missed %u, told %d: got %u due %u gap %u us by %s\n", holes, w.report().missed, told, e.got, e.due, e.gapUs, e.who);
    check(holes == 1 && w.report().missed == 3, "three blocks gone without an overflow or a long gap: seen once, and counted");
    check(told == 1 && e.missed == 3 && !e.lost && std::abs((int)e.due - (int)e.got - 768) < 200 && !strcmp(e.who, "log to flash"), "the log tells how much, and who was busy");
    check(w.report().badWindows == 1 && w.report().firstLostS == 5 && w.report().lastLostS == 5, "one window is marked");
  }
  for (double ppm : {-20, 20}) {  // six hours with a clock that is not quite right
    rxhealth::Watch w;
    int holes = 0;
    for (int i = 0; i < 4000000; i++) holes += w.block(1000 + (int64_t)(i * 256e6 / 48000 * (1 + ppm * 1e-6)) + (i % 7 == 3 ? 2500 : i * 37 % 300), 256, false, false, 1, 0);
    check(!holes && !w.report().missed, "a slightly wrong clock is no loss");
  }
  {
    rxhealth::Watch w;
    rxhealth::Event e;
    int holes = 0, told = 0;
    for (int i = 0; i < 1000; i++) holes += w.block(1000 + (int64_t)(i * 256e6 / 48000), 256, false, i < 34, 1, 0), told += w.event(e);
    check(!holes && told == 1 && e.flat, "a chip that is silent at the start is told once, and is no hole");
  }
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  return bad;
}
