#include "thermalcal.h"

#include <LittleFS.h>
#include <Preferences.h>

#include "psram_alloc.h"
#include "tuner.h"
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

void begin() {
  if (!LittleFS.exists(NOW) || !load(NOW, tables().t[0])) thermal::builtin(tables().t[0]);
  old = LittleFS.exists(OLD);
  Preferences p;
  if (!p.begin("thermal", true)) return;
  cfg.play = p.getBool("play", false);
  cfg.opt.exact = p.getBool("exact", false);
  cfg.opt.beyond = p.getBool("beyond", true);
  cfg.opt.limitCt = p.getFloat("limit", 600);
  cfg.tauS = temp.tauS = p.getFloat("tau", 60);
  cfg.turns = p.getBool("turns", false);
  p.end();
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

static std::string use(const thermal::Cal &c) {  // c is in the free place already
  if (!save(OLD, tables().t[inUse]) || !save(NOW, c)) return "Could not save it on the flash";
  old = true;
  inUse = inUse ^ 1;
  for (auto &t : tuner::tuners) t.refresh();
  return "";
}
std::string import(const char *csv, const char *name) {
  thermal::Cal &c = tables().t[inUse ^ 1];
  const std::string err = thermal::parse(csv, name, c);
  return err.empty() ? use(c) : err;
}
std::string restore() {
  thermal::Cal &c = tables().t[inUse ^ 1];
  if (!load(OLD, c)) return "There is no earlier table";
  return use(c);
}
std::string factory() {
  thermal::Cal &c = tables().t[inUse ^ 1];
  thermal::builtin(c);
  return use(c);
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
  return c;
}
float playVolts(int osc, float pitchV) {
  if (!cfg.play || !voct::bipolar()) return 0;
  const uint32_t ms = millis();
  portENTER_CRITICAL(&mux);
  const float c = temp.filtered(ms);
  const thermal::Options opt = cfg.opt;
  portEXIT_CRITICAL(&mux);
  // C4 itself is not measured while you play, so the shift of the whole oscillator stays (the tuner or Pitch
  // hold can take that off). Outside the piano: as the last key, or the pitch would jump there.
  const float key = std::min((float)thermal::LAST_KEY, std::max((float)thermal::FIRST, thermal::REF + pitchV * 12));
  return thermal::correct(tables().t[inUse], opt, osc, key, c, 0).volts();
}
}  // namespace thermalcal
