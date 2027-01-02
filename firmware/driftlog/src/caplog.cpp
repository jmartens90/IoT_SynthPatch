#include "caplog.h"

#include <Arduino.h>
#include <SD.h>

#include "datalog.h"
#include "freq.h"
#include "octdrift_task.h"
#include "psram_alloc.h"
#include "tftbus.h"
#include "thermstate.h"
#include "voct.h"

namespace caplog {
static constexpr const char *HEAD =
    "session_id,boot_id,clock,uptime_s,kind,frames_received,frames_expected,overflow_blocks,missed_blocks,longest_gap_ms,longest_work_ms,driver_queue,"
    "phase,sweep_id,midi,measurement,busy_with,sd_busy,samples_per_s,lowest_per_s,overflow_total,missed_total,windows_with_loss,flat_total,read_fails,partial_reads\n";
static constexpr const char *FILE_NOW = "/capture.csv", *FILE_OLD = "/capture_old.csv";
static constexpr size_t FULL = 1024 * 1024;
static constexpr int ROWS = 64, WIDE = 240;

struct Rows {  // the last ones. Only the control task writes them; the web task reads under the lock
  char text[ROWS][WIDE];
};
static Rows &rows() {  // (made at the first use: before setup() there is no PSRAM yet)
  static Rows &r = inPsram<Rows>();
  return r;
}
static uint32_t made = 0, saved = 0;  // rows since the start
static SemaphoreHandle_t mtx;
struct Hold {
  Hold() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Hold() { xSemaphoreGive(mtx); }
};

void begin() {
  mtx = xSemaphoreCreateMutex();
  rows();
}

static void line(const char *kind, const rxhealth::Event &e, const octdrift::Where &w) {
  const rxhealth::Report r = freq::health();
  const uint32_t unix = time(nullptr);
  const bool sd = strstr(e.who, "SD");
  char note[8] = "", sweep[12] = "";
  if (w.key >= 0) snprintf(note, sizeof note, "%d", w.key), snprintf(sweep, sizeof sweep, "%d", w.sweep);
  Hold lk;
  snprintf(rows().text[made % ROWS], WIDE, "%lu,%lu,%lu,%.2f,%s,%lu,%lu,%lu,%lu,%.1f,%.1f,%lu,%s,%s,%s,%s,%s,%d,%.0f,%.0f,%lu,%lu,%lu,%lu,%lu,%lu\n", (unsigned long)w.session,
           (unsigned long)thermstate::info().bootId, (unsigned long)(unix > 1700000000 ? unix : 0), e.atUs / 1e6, kind, (unsigned long)e.got, (unsigned long)e.due, (unsigned long)e.lost,
           (unsigned long)e.missed, e.gapUs / 1000.0, e.busyUs / 1000.0, (unsigned long)e.waiting, w.phase, sweep, note, w.what, e.who, sd, r.takenFps, r.takenLow,
           (unsigned long)r.lost, (unsigned long)r.missed, (unsigned long)r.badWindows, (unsigned long)r.flat, (unsigned long)r.fails, (unsigned long)r.partial);
  made++;
}

static void save() {
  voct::Busy busy("capture log to SD");
  tftbus::Lock lk;
  File f = SD.open(FILE_NOW, FILE_APPEND);
  if (!f) return;
  if (f.size() > FULL) {
    f.close();
    SD.remove(FILE_OLD), SD.rename(FILE_NOW, FILE_OLD);
    f = SD.open(FILE_NOW, FILE_APPEND);
    if (!f) return;
  }
  if (!f.size()) f.print(HEAD);
  if (made - saved > ROWS) saved = made - ROWS;
  for (; saved != made; saved++) f.print(rows().text[saved % ROWS]);
}

void poll() {
  static uint32_t minuteMs = 0, savedMs = 0;
  static bool was = false;
  const uint32_t ms = millis();
  const octdrift::Where w = octdrift::where();
  rxhealth::Event e;
  while (freq::nextProblem(e)) line(e.missed || e.lost ? "lost" : e.flat ? "silent" : "late", e, w);
  const bool test = *w.phase;
  if (test != was || (test && ms - minuteMs >= 60000)) {  // the totals: at the begin, every minute, and at the end
    e = rxhealth::Event(), e.atUs = esp_timer_get_time();
    line(test == was ? "minute" : test ? "begin" : "end", e, w);
    minuteMs = ms, was = test;
  }
  if (saved != made && ms - savedMs > 10000 && datalog::sdPresent()) savedMs = ms, save();
}

void read(const std::function<bool(const char *, int)> &to) {
  static char buf[1024];  // (only the web task comes here)
  if (datalog::sdPresent()) {
    size_t at = 0;
    for (;;) {
      int n = 0;
      {
        tftbus::Lock lk;  // a short piece at a time: the screen needs the same wires
        File f = SD.open(FILE_NOW, FILE_READ);
        if (f && f.seek(at)) n = f.read((uint8_t *)buf, sizeof buf);
      }
      if (n <= 0) break;
      at += n;
      if (!to(buf, n)) return;
      voct::breathe();
    }
    if (at) return;
  }
  if (!to(HEAD, strlen(HEAD))) return;
  for (uint32_t i = made > ROWS ? made - ROWS : 0; i != made; i++) {
    {
      Hold lk;
      strlcpy(buf, rows().text[i % ROWS], WIDE);
    }
    if (!to(buf, strlen(buf))) return;
  }
}
}  // namespace caplog
