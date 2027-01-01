#include "thermalcal.h"

#include <LittleFS.h>
#include <Preferences.h>

#include "psram_alloc.h"
#include "tuner.h"
#include "ui_task.h"
#include "voct.h"

namespace thermalcal {
static constexpr const char *NOW = "/thermal.cal", *OLD = "/thermal.old";

// Two places for the table: the new one is filled in first and then becomes the one in use, so the tasks
// that are calculating never see half a table.
struct Tables {
  thermal::Cal t[2];
};
static Tables &tables() {
  static Tables &x = inPsram<Tables>();
  return x;
}
static volatile int inUse = 0;
static Settings cfg;
static thermal::Temperature temp;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;  // guards cfg and temp
static volatile bool old = false;
static thermal::Adjust adj, adjOld, adjPrev;  // now, the ones of the table before this one, and for "undo"
static bool prev = false;
static volatile uint32_t adjMs = 0;           // changed then, and not saved yet. 0 = saved
static const char *volatile adjWhy = "";
static thermal::Slope live[thermal::OSCS];    // what the jacks use: glides to `adj`

static bool load(const char *path, thermal::Cal &c) {
  File f = LittleFS.open(path, FILE_READ);
  return f && f.read((uint8_t *)&c, sizeof c) == sizeof c && !*thermal::check(c);
}
static bool save(const char *path, const thermal::Cal &c) {
  File f = LittleFS.open(path, FILE_WRITE);
  const bool ok = f && f.write((const uint8_t *)&c, sizeof c) == sizeof c;
  f.close();
  return ok;
}

// ---- the log: a small text file, and the one before it when it gets long
static void log(const char *what) {
  char ts[24] = "";
  const time_t t = time(nullptr);
  struct tm g;
  gmtime_r(&t, &g);
  strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &g);
  const float c = climate(NAN).filteredC;
  const thermal::Adjust a = adjust();
  const thermal::Cal &cal = tables().t[inUse];
  thermal::Slope s[2] = {thermal::slopeOf(cal, a, 0), thermal::slopeOf(cal, a, 1)};
  char line[240];
  const int n = snprintf(line, sizeof line, "%lu,%s,%s,%.3f,%.3f,%.6f,%.6f,%.2f,%.2f,%s,%s\n", (unsigned long)t, ts, what, s[0].trim, s[1].trim,
                         s[0].scale, s[1].scale, s[0].refTemp, s[1].refTemp, std::isnan(c) ? "" : String(c, 2).c_str(), thermal::idOf(cal).c_str());
  File f = LittleFS.open(LOG, FILE_APPEND);
  if (f && f.size() > 16000) {
    f.close();
    LittleFS.remove(LOG_OLD);
    LittleFS.rename(LOG, LOG_OLD);
    f = LittleFS.open(LOG, FILE_APPEND);
  }
  if (f) f.write((const uint8_t *)line, std::min(n, (int)sizeof line - 1));
}
static void saveAdjust() {
  thermal::Adjust a[3];
  bool p3;
  portENTER_CRITICAL(&mux);
  a[0] = adj, a[1] = adjOld, a[2] = adjPrev, p3 = prev;
  adjMs = 0;
  portEXIT_CRITICAL(&mux);
  Preferences p;
  if (!p.begin("thermal", false)) return;
  p.putBytes("adj", a, sizeof a);
  p.putBool("undo", p3);
  p.end();
}
thermal::Adjust adjust() {
  portENTER_CRITICAL(&mux);
  const thermal::Adjust a = adj;
  portEXIT_CRITICAL(&mux);
  return a;
}
void setAdjust(const thermal::Adjust &n, const char *why, bool step) {
  thermal::Adjust a = n;
  a.limit();
  portENTER_CRITICAL(&mux);
  if (!(a == adj)) {
    if (!adjMs || step) adjPrev = adj, prev = true;
    adj = a, adjWhy = why, adjMs = millis() | 1;
  }
  portEXIT_CRITICAL(&mux);
}
thermal::Slope slope(int o) { return thermal::slopeOf(tables().t[inUse], adjust(), o); }
bool canUndo() { return prev; }
void undoAdjust() {
  portENTER_CRITICAL(&mux);
  if (prev) std::swap(adj, adjPrev), adjWhy = "undo", adjMs = millis() | 1;
  portEXIT_CRITICAL(&mux);
}
void frozen(thermal::Cal &out, float trim[thermal::OSCS]) {
  const thermal::Adjust a = adjust();
  out = tables().t[inUse];
  thermal::fill(out, a);  // (nothing adjusted = the same numbers, so also the same id)
  for (int o = 0; o < thermal::OSCS; o++) trim[o] = a.trim[o];
}
void poll() {
  static uint32_t last = 0;
  const uint32_t ms = millis();
  if (ms - last < 10) return;
  const float dt = std::min<uint32_t>(ms - last, 50) / 1000.0f;
  last = ms;
  const thermal::Adjust a = adjust();
  bool moved = false;
  for (int o = 0; o < thermal::OSCS; o++) {
    const thermal::Slope want = thermal::slopeOf(tables().t[inUse], a, o);
    thermal::Slope s = live[o];
    auto go = [&](float &v, float to, float perS) {
      if (v == to) return;
      v = std::fabs(to - v) <= perS * dt ? to : v + std::copysign(perS * dt, to - v);
      moved = true;
    };
    go(s.trim, want.trim, 40), go(s.scale, want.scale, 5), go(s.refTemp, want.refTemp, 10);
    portENTER_CRITICAL(&mux);
    live[o] = s;
    portEXIT_CRITICAL(&mux);
  }
  if (moved && cfg.play)
    for (auto &t : tuner::tuners) t.refresh();
  if (adjMs && ms - adjMs > 5000 && voct::flashQuiet()) {
    voct::Busy busy("save scale trim");
    const char *why = adjWhy;
    saveAdjust();
    log(why);
  }
}

void begin() {
  if (!LittleFS.exists(NOW) || !load(NOW, tables().t[0])) thermal::builtin(tables().t[0]);
  old = LittleFS.exists(OLD);
  Preferences p;
  for (int o = 0; o < thermal::OSCS; o++) live[o] = thermal::slopeOf(tables().t[inUse], adj, o);
  if (!p.begin("thermal", true)) return;  // never saved anything
  cfg.play = p.getBool("play", false);
  cfg.opt.exact = p.getBool("exact", false);
  cfg.opt.beyond = p.getBool("beyond", true);
  cfg.opt.limitCt = p.getFloat("limit", 600);
  cfg.tauS = temp.tauS = p.getFloat("tau", 60);
  cfg.turns = p.getBool("turns", false);
  thermal::Adjust a[3];
  if (p.getBytesLength("adj") == sizeof a && p.getBytes("adj", a, sizeof a) == sizeof a) {
    for (auto &x : a) x.limit();
    adj = a[0], adjOld = a[1], adjPrev = a[2], prev = p.getBool("undo", false);
  }
  p.end();
  for (int o = 0; o < thermal::OSCS; o++) live[o] = thermal::slopeOf(tables().t[inUse], adj, o);
}
Settings settings() {
  portENTER_CRITICAL(&mux);
  const Settings s = cfg;
  portEXIT_CRITICAL(&mux);
  return s;
}
void set(const Settings &n) {
  Settings s = n;
  s.tauS = std::isfinite(s.tauS) ? constrain(s.tauS, 0.0f, 3600.0f) : 60;
  s.opt.limitCt = std::isfinite(s.opt.limitCt) ? constrain(s.opt.limitCt, 10.0f, 1200.0f) : 600;
  portENTER_CRITICAL(&mux);
  if (temp.tauS == cfg.tauS) temp.tauS = s.tauS;  // (else a test has its own)
  cfg = s;
  portEXIT_CRITICAL(&mux);
  Preferences p;
  if (p.begin("thermal", false)) {
    p.putBool("play", s.play), p.putBool("exact", s.opt.exact), p.putBool("beyond", s.opt.beyond), p.putBool("turns", s.turns);
    p.putFloat("limit", s.opt.limitCt), p.putFloat("tau", s.tauS);
    p.end();
  }
  for (auto &t : tuner::tuners) t.refresh();
}
void get(thermal::Cal &out) { out = tables().t[inUse]; }
bool hasOld() { return old; }

static std::string use(const thermal::Cal &c, const thermal::Adjust &with, const char *why) {  // c is in the free place already
  if (!save(OLD, tables().t[inUse]) || !save(NOW, c)) return "Could not save it on the flash";
  old = true;
  inUse = inUse ^ 1;
  portENTER_CRITICAL(&mux);
  adjOld = adj, adj = with, prev = false;
  portEXIT_CRITICAL(&mux);
  saveAdjust();
  log(why);
  for (auto &t : tuner::tuners) t.refresh();
  return "";
}
std::string import(const char *csv, const char *name, bool keep) {
  thermal::Cal &c = tables().t[inUse ^ 1];
  const std::string err = thermal::parse(csv, name, c);
  return err.empty() ? use(c, keep ? adjust() : thermal::Adjust(), keep ? "table imported with the adjustments kept" : "table imported") : err;
}
std::string restore() {
  thermal::Cal &c = tables().t[inUse ^ 1];
  if (!load(OLD, c)) return "There is no earlier table";
  portENTER_CRITICAL(&mux);
  const thermal::Adjust with = adjOld;  // that table had its own
  portEXIT_CRITICAL(&mux);
  return use(c, with, "back to the table before");
}
std::string factory() {
  thermal::Cal &c = tables().t[inUse ^ 1];
  thermal::builtin(c);
  return use(c, thermal::Adjust(), "built-in table");
}

void addTemp(bool ok, float c) {
  static float applied = NAN;
  portENTER_CRITICAL(&mux);
  temp.add(ok, c, millis());
  const float now = temp.filtered(millis());
  const bool play = cfg.play;
  portEXIT_CRITICAL(&mux);
  // A note that is held also has to follow: 0.02 degree is at most a third of a cent
  if (play && !(std::fabs(now - applied) < 0.02f)) {
    applied = now;
    for (auto &t : tuner::tuners) t.refresh();
  }
}
void smoothing(float tauS) {
  portENTER_CRITICAL(&mux);
  temp.tauS = std::isnan(tauS) ? cfg.tauS : tauS;
  portEXIT_CRITICAL(&mux);
}
abtest::Climate climate(float rh) {
  abtest::Climate c;
  const uint32_t ms = millis();
  portENTER_CRITICAL(&mux);
  c.rawC = temp.raw(ms), c.filteredC = temp.filtered(ms), c.rate = temp.rate();
  portEXIT_CRITICAL(&mux);
  if (std::isfinite(c.rawC)) c.rh = rh;
  c.screen = ui_task::info().on;
  return c;
}
float playVolts(int osc, float pitchV) {
  if (!cfg.play || !voct::bipolar()) return 0;
  const uint32_t ms = millis();
  portENTER_CRITICAL(&mux);
  const float c = temp.filtered(ms);
  const thermal::Options opt = cfg.opt;
  const thermal::Slope s = live[osc & 1];
  portEXIT_CRITICAL(&mux);
  // C4 itself is not measured while you play, so the shift of the whole oscillator stays (the tuner or Pitch
  // hold can take that off). Outside the piano: as the last key, or the pitch would jump there.
  const float key = std::min((float)thermal::LAST_KEY, std::max((float)thermal::FIRST, thermal::REF + pitchV * 12));
  return thermal::correct(tables().t[inUse], opt, osc, key, c, 0, s).volts();
}
}  // namespace thermalcal
