// webpatch.cpp - the "Sequencer" and "Patches" tabs of the web page, and their REST API.
//
//   GET  /patch                        the page (tabs: Sequencer, Song, Outputs, Patches)
//   GET  /api/patch                    the live patch: {"name":..,"modified":..,"values":{"out1.mode":3,...}}
//                                      ?short=1: without the notes and hits (for the app, v3.51)
//   GET  /api/patch/choices            names for the drop-downs ({"out.mode":["Off","LFO",...],...})
//   POST /api/patch?out1.mode=3&seq.notes=36,48,...   change live settings (any number at once)
//   GET  /api/patches                  {"active":..,"modified":..,"list":[{"name":..,"bytes":..}]}
//   POST /api/patches/save?name=       store the live patch as /patches/<name>.txt
//   POST /api/patches/load?name=       load a stored patch (missing settings = defaults)
//   GET  /api/presets (?short=1: only the names)   POST /api/presets/load?i=   built-in patches with wiring tips (presets.h)
//   GET  /api/styles                   the patching styles and their cables (presets.h)
//   GET  /api/monitor  POST /api/monitor?on=1&limit=10&restart=1   the oscillator monitor (oscmon.h)
//   POST /api/patches/new              the default voice, not stored until you save
//   POST /api/patches/delete?name=
//   GET  /api/patches/file?name=       the patch file (text, "name=value" per line) - download
//   POST /api/patches/upload?name=     body = a patch file - store it (e.g. from your PC)
//   GET  /api/songs                    {"loaded":..,"steps":..,"voices":..,"list":[...]}
//   POST /api/songs/upload?name=&load=1   body = a song (song.h text; the page makes it from a .mid)
//   POST /api/songs/load?name=  /api/songs/delete?name=   GET /api/songs/file?name=
//   GET  /api/song                     the song in RAM, as text
//   A saved patch remembers its song ("seq.song=name"); loading the patch loads the song.
//
// The files are plain text, so you can also keep and edit patches on your PC and send them back.
// Patches and songs are stored on the SD card, or on the flash without one (storage.h). On the
// flash they are in their own folders: the log's
// clean-up only ever deletes files in /log.
#include "psram_alloc.h"
#include "webpatch.h"

#include "bach.h"

#include <memory>
#include <Preferences.h>

#include <algorithm>
#include <cmath>

#include "modengine.h"
#include "caplog.h"
#include "datalog.h"
#include "models.h"
#include "octdrift_task.h"
#include "thermstate.h"
#include "tuner.h"
#include "vref_jacks.h"
#include <LittleFS.h>

#include "thermalcal.h"
#include "patchio.h"
#include "patchpage.h"
#include "presets.h"
#include "templates.h"
#include "storage.h"
#include "tuner.h"
#include "ui_task.h"
#include "freq.h"
#include <esp_timer.h>
#include "voct.h"

namespace webpatch {

static WebServer *srv;
static String active;          // name of the patch that was loaded / saved last ("" = none)
static bool modified = false;  // changed since then

static String pathOf(const String &name) { return "/patches/" + name + ".txt"; }
static String songPath(const String &name) { return "/songs/" + name + ".txt"; }
static void remember();
static bool saveNow(const String &name);
static String songName;  // the song in RAM (sequencer source "Song"), "" = none

// Song file -> the spare buffer -> swap: the engine switches at its next tick (song.h).
static bool loadSong(const String &name) {
  String text;
  Song &sp = modengine::songs().spare();
  if (storage::read(songPath(name), text)) {
    if (!sp.fromText(text.c_str())) return false;
  } else if (name == bach::NAME) {  // v3.31: this one is built in, no file needed
    memset(sp.v, 0, sizeof(sp.v));
    for (int k = 0; k < 2; k++) memcpy(sp.v[k], bach::V[k], bach::STEPS);
    sp.steps = bach::STEPS;
    sp.div = bach::DIV;
    sp.voices = 2;
  } else {
    return false;
  }
  modengine::songs().publish();
  if (songName != name) {
    songName = name;
    remember();
  }
  return true;
}

// The names of the patch and its song survive a reboot. They are written 5 s after the last
// change (see loop()): since v3.23 a gate can step through the patches, and writing the
// flash on every step would wear it out.
static uint32_t rememberMs = 0;  // when the last change was, 0 = nothing to write
static void remember() { rememberMs = millis() | 1; }  // | 1: never 0
static void rememberNow() {
  voct::Busy busy("save patch name");
  rememberMs = 0;
  Preferences p;
  if (p.begin("app", false)) {
    p.putString("pname", active);
    p.putBool("pmod", modified);
    p.putString("song", songName);
    p.end();
  }
}

// Name from ?name=, cleaned up so it can't escape the folder ("../x") or break the file system.
static bool nameArg(String &out) {
  std::string n = patchio::cleanName(srv->arg("name").c_str());
  if (n.empty()) {
    srv->send(400, "text/plain", "give a name: letters, digits, space, - and _");
    return false;
  }
  out = n.c_str();
  return true;
}

// v3.28.2 The settings a web request works on. They are 2 KB: with them on the stack (8 KB) little
// was left for reading a song or writing the card. One is enough: requests come one at a time.
static patch::Settings &editCopy() {
  static patch::Settings &s = inPsram<patch::Settings>();
  ui_task::settingsForEdit(s);
  return s;
}

static void sendPatch() {
  patch::Settings &s = editCopy();
  String j = "{\"name\":\"" + active + "\",\"modified\":" + (modified ? "true" : "false") + ",\"values\":";
  j += patchio::toJson(s, srv->hasArg("short"), srv->arg("part").c_str()).c_str();
  srv->send(200, "application/json", j + "}");
}

static void handleSet() {
  patch::Settings &s = editCopy();  // includes an edit that isn't applied yet
  String bad;
  for (int i = 0; i < srv->args(); i++) {
    if (srv->argName(i) == "plain" || srv->argName(i) == "brief") continue;  // the (empty) body, see below
    if (!patchio::set(s, srv->argName(i).c_str(), srv->arg(i).c_str())) bad += " " + srv->argName(i);
  }
  patch::upgrade(s);
  joins::tidy(s);
  ui_task::requestPatch(s);
  modified = true;
  if (bad.length()) {
    srv->send(400, "text/plain", "unknown setting or not a number:" + bad);
    return;
  }
  // While a slider moves the page sends up to 10 changes a second and knows its own values
  if (srv->hasArg("brief")) return srv->send(200, "text/plain", "ok");
  sendPatch();
}

static void handleList() {
  String j = "{\"active\":\"" + active + "\",\"modified\":" + (modified ? "true" : "false") +
             ",\"sd\":" + (storage::onSd() ? "true" : "false") + ",\"list\":[";
  bool first = true;
  for (const auto &e : storage::list("/patches")) {
    j += String(first ? "" : ",") + "{\"name\":\"" + e.name + "\",\"bytes\":" + String(e.bytes) + "}";
    first = false;
  }
  srv->send(200, "application/json", j + "]}");
}

// The rest of the line that starts with `key` in a patch file, "" if there is none
static String metaOf(const String &text, const char *key) {
  int at = text.indexOf(key);
  if (at < 0) return "";
  at += strlen(key);
  const int nl = text.indexOf('\n', at);
  String v = text.substring(at, nl < 0 ? text.length() : nl);
  v.trim();
  return v;
}
static bool knownStyle(const String &s) {
  for (const auto &st : presets::STYLES)
    if (s == st.name) return true;
  return false;
}
// The style of a saved patch is in its file. The module's screen asks for it often, so it is
// remembered until a file changes.
static volatile bool stylesOld = true;

// The live patch -> /patches/<name>.txt. An empty category or style = what that file already has.
static bool store(const String &name, String cat, String style) {
  patch::Settings &s = editCopy();
  if (!cat.length() || !style.length()) {
    String old;
    if (storage::read(pathOf(name), old)) {
      if (!cat.length()) cat = metaOf(old, "meta.category=");
      if (!style.length()) style = metaOf(old, "meta.style=");
    }
  }
  if (!knownStyle(style)) style = "";
  String text = "# SynthPatch patch - one setting per line, name=value. Missing lines = default.\n";
  if (cat.length()) text += "meta.category=" + cat + "\n";  // these two are only for sorting, not settings
  if (style.length()) text += "meta.style=" + style + "\n";
  text += patchio::toText(s).c_str();
  if (songName.length()) text += "seq.song=" + songName + "\n";  // the song this patch plays
  if (!storage::write(pathOf(name), text)) return false;
  stylesOld = true;
  return true;
}

static void handleSave() {
  String name;
  if (!nameArg(name)) return;
  if (!srv->hasArg("cat")) {  // v3.51 the app: category and style stay those of the patch that plays
    if (saveNow(name)) return handleList();
    return srv->send(500, "text/plain", "could not write the file (card or flash full?)");
  }
  if (!store(name, patchio::cleanName(srv->arg("cat").c_str()).c_str(), srv->arg("style"))) {
    srv->send(500, "text/plain", "could not write the file (card or flash full?)");
    return;
  }
  active = name;
  modified = false;
  remember();
  handleList();
}

// A patch text -> the live settings (patch part from defaults first), + its song if it names one.
// The patch part of the settings back to defaults (screen, WiFi and calibration stay; the buttons and
// gate functions are up to the caller).
static void resetPatchPart(patch::Settings &s) {
  static const patch::Settings &fresh = inPsram<patch::Settings>();  // 2 KB: not on the stack
  patch::copyPatchPart(s, fresh, false);
}

void markModified() { modified = true; }

static void applyPatchText(const String &text) {
  modengine::drumRecordCancel();
  patch::Settings &s = editCopy();  // keeps screen / WiFi / calibration
  resetPatchPart(s);
  // A patch file (or preset) lists what it uses; everything else is OFF, not the default voice.
  for (int i = 0; i < patch::NUM_OUT; i++) {
    s.out[i].mode = patch::OutMode::Off;
    s.out[i].trigger = (uint8_t)i;  // a file that names no trigger means the gate jack above it (9..16 have none)
  }
  patchio::applyControls(s, text.c_str());  // v3.24.3: the buttons and gate functions follow the patch
  // A CV that was muted with a Mute button must not stay silent when that button is now something else
  uint8_t muteBtns = 0;
  for (int b = 0; b < patch::NUM_OUT; b++)
    if (s.button[b].func == patch::BtnFunc::Mute) muteBtns |= 1 << b;
  modengine::keepMutes(muteBtns);
  ui_task::requestPatch(s);
  int at = text.indexOf("seq.song=");  // the patch's song, if it has one
  if (at >= 0) {
    int nl = text.indexOf('\n', at);
    String sn = text.substring(at + 9, nl < 0 ? text.length() : nl);
    sn.trim();
    if (sn.length() && !loadSong(sn)) Serial.printf("patch: song %s not found\n", sn.c_str());
    else if (sn.length()) modengine::rewind();  // v3.31: a piece starts at its first bar
  }
}

static void presetList() {
  const bool names = srv->hasArg("short");
  String j = "[";
  for (int i = 0; i < presets::COUNT; i++) {
    auto esc = [](const char *t) {
      String o;
      for (; *t; t++) {
        if (*t == '"' || *t == '\\') o += '\\';
        if (*t == '\n') o += "\\n";
        else o += *t;
      }
      return o;
    };
    const auto &p = presets::LIST[i];
    if (names) {
      j += String(i ? "," : "") + "{\"name\":\"" + esc(p.name) + "\",\"cat\":\"" + esc(p.category) + "\"}";
      continue;
    }
    j += String(i ? "," : "") + "{\"name\":\"" + esc(p.name) + "\",\"about\":\"" + esc(p.about) +
         "\",\"wiring\":\"" + esc(p.wiring) +
         "\",\"text\":\"" + esc(p.text) + "\",\"cat\":\"" + esc(p.category) + "\",\"style\":\"" + esc(p.style) + "\"}";
  }
  srv->send(200, "application/json", j + "]");
}

// v3.41 the patching styles: [{"name":..,"about":..,"cables":[["CV 1","VCA 1"],...]}]
static void styleList() {
  String j = "[";
  for (const auto &s : presets::STYLES) {
    j += String(j.length() > 1 ? "," : "") + "{\"name\":\"" + s.name + "\",\"about\":\"" + s.about + "\",\"cables\":[";
    for (int i = 0; i < 9 && s.cables[i].jack; i++)
      j += String(i ? "," : "") + "[\"" + s.cables[i].jack + "\",\"" + s.cables[i].to + "\"]";
    j += "]}";
  }
  srv->send(200, "application/json", j + "]");
}

// v3.41 the oscillator monitor (oscmon.h), for the Tools tab
static void sendMonitor() {
  String j = "{\"osc\":[";
  const OscMon first = tuner::tuners[0].monitor();
  for (int i = 0; i < tuner::CHANNELS; i++) {
    const OscMon m = tuner::tuners[i].monitor();
    j += String(i ? "," : "") + "{\"state\":" + String((int)m.state()) + ",\"started\":" + (m.started() ? "true" : "false") +
         ",\"note\":" + String(m.note()) + ",\"dev\":" + String(m.deviation(), 1) + ",\"drift\":" + String(m.drift(), 1) +
         ",\"low\":" + String(m.low(), 1) + ",\"high\":" + String(m.high(), 1) + ",\"seconds\":" + String(m.seconds()) +
         ",\"warn\":" + (m.warning() ? "true" : "false") + "}";
  }
  srv->send(200, "application/json", j + "],\"on\":" + (first.on() ? "true" : "false") + ",\"limit\":" + String(first.limit(), 0) + "}");
}
static void setMonitor() {  // on=0/1, limit=cents, restart=1: only what changes
  for (auto &t : tuner::tuners) {
    const OscMon m = t.monitor();
    if (srv->hasArg("on") || srv->hasArg("limit"))
      t.setMonitor(srv->hasArg("on") ? srv->arg("on") == "1" : m.on(), srv->hasArg("limit") ? srv->arg("limit").toFloat() : m.limit());
    if (srv->arg("restart") == "1") t.restartMonitor();
  }
  sendMonitor();
}

// v3.47 the multi-octave drift test (octdrift.h), for the Tools tab. A number that is not there = null
static String jnum(double v, int digits) { return std::isnan(v) ? String("null") : String(v, digits); }
// v3.59 the thermal validation: the live numbers, the settings, and which table there is
static String thermalJson() {
  const abtest::Live l = octdrift::abLive();
  const thermalcal::Settings c = thermalcal::settings();
  static thermal::Cal &cal = inPsram<thermal::Cal>();
  thermalcal::get(cal);
  const abtest::Climate k = thermalcal::climate(NAN);
  auto two = [](const char *name, const float *v, int digits) { return ",\"" + String(name) + "\":[" + jnum(v[0], digits) + "," + jnum(v[1], digits) + "]"; };
  String j;
  j.reserve(1900);
  j = "{\"id\":\"" + String(thermal::idOf(cal).c_str()) + "\",\"test\":\"" + l.id + "\",\"ref\":" + String(cal.osc[0].refTemp, 2) + ",\"scale\":[" +
      String(cal.osc[0].scale, 6) + "," + String(cal.osc[1].scale, 6) + "],\"range\":[" + String(cal.trainLo, 2) + "," + String(cal.trainHi, 2) +
      "],\"old\":" + String((int)thermalcal::hasOld()) + ",\"play\":" + String((int)c.play) + ",\"calc\":" + String(c.turns ? 2 : c.opt.exact ? 1 : 0) +
      ",\"beyond\":" + String((int)c.opt.beyond) + ",\"tau\":" + String(c.tauS, 0) + ",\"limit\":" + String(c.opt.limitCt, 0) +
      ",\"temp\":" + jnum(k.filteredC, 2) + ",\"rate\":" + jnum(k.rate, 3) + ",\"trend\":\"" + thermal::trend(k.rate) + "\",\"out\":" +
      String((int)(k.filteredC < cal.trainLo || k.filteredC > cal.trainHi)) + ",\"comp\":" + String((int)l.comp) + ",\"check\":" + String((int)l.checking);
  if (l.haveCheck) j += two("c4raw", l.c4Raw, 2) + two("c4comp", l.c4Comp, 2) + ",\"c4at\":" + String(l.c4At);
  if (l.haveSweep)
    j += two("raw", l.rawRms, 2) + two("rms", l.compRms, 2) + two("p95", l.p95, 2) + two("max", l.max, 2) + two("better", l.better, 1) +
         two("betterc4", l.betterC4, 1) + two("span0", l.raw27, 2) + two("span1", l.comp27, 2);
  // v3.61 the trims, and Quick Cal
  const thermal::Slope s[2] = {thermalcal::slope(0), thermalcal::slope(1)};
  const quickcal::Live q = octdrift::quickLive();
  auto duo = [](const char *name, double a, double b, int digits) { return ",\"" + String(name) + "\":[" + jnum(a, digits) + "," + jnum(b, digits) + "]"; };
  const thermal::Adjust adj = thermalcal::adjust();
  j += duo("trim", s[0].trim, s[1].trim, 2) + duo("coef", s[0].scale, s[1].scale, 4) + duo("reft", s[0].refTemp, s[1].refTemp, 1) +
       duo("off", tuner::tuners[0].offsetVolts() * 1200, tuner::tuners[1].offsetVolts() * 1200, 1) + ",\"undo\":" + String((int)thermalcal::canUndo()) +
       ",\"own\":" + String((int)!(std::isnan(adj.coef[0]) && std::isnan(adj.coef[1]) && std::isnan(adj.refTemp[0]) && std::isnan(adj.refTemp[1])));
  j += ",\"q\":{\"phase\":" + String((int)q.phase) + ",\"done\":" + String(q.done) + ",\"all\":" + String(quickcal::PASSES * quickcal::STEPS) +
       ",\"key\":" + String(q.key) + ",\"apply\":" + String((int)q.canApply()) + ",\"note\":\"" + q.note + "\"";
  if (q.now[0].verdict != quickcal::Verdict::None) {
    const quickcal::Result &a = q.now[0], &b = q.now[1];
    j += duo("slope", a.slope, b.slope, 2) + duo("suggest", a.suggested, b.suggested, 2) + duo("rms", a.rms, b.rms, 2) + duo("pred", a.predicted, b.predicted, 2) +
         duo("before", q.before[0], q.before[1], 2) + duo("promised", q.predicted[0], q.predicted[1], 2) + ",\"say\":[\"" + quickcal::text(a.verdict) +
         "\",\"" + quickcal::text(b.verdict) + "\"],\"ct\":[";
    for (int o = 0; o < 2; o++)
      for (int n = 0; n < quickcal::NOTES; n++) j += String(n ? "," : o ? ",[" : "[") + jnum(q.now[o].ct[n], 2) + (n == quickcal::NOTES - 1 ? "]" : "");
    j += "]";
  }
  return j + "}}";
}
// v3.62 the warm-up test (warmup.h) and how warm the module thinks it is
// The time without power before a start: [most likely, at least, at most, where it comes from], or null
static String offJson(const startup::Info &i) {
  if (i.offMostS() == startup::UNKNOWN_S) return "null";
  return "[" + String(i.offS()) + "," + String(i.offLeastS()) + "," + String(i.offMostS()) + ",\"" + (i.powerOn ? startup::name(startup::From(i.from)) : "the power stayed on") + "\"]";
}
static String warmJson() {
  const warmup::Live l = octdrift::warmLive();
  const startup::Info i = thermstate::info();
  const abtest::Climate c = thermalcal::climate(NAN);
  auto two = [](const char *name, const float *v, int digits) { return ",\"" + String(name) + "\":[" + jnum(v[0], digits) + "," + jnum(v[1], digits) + "]"; };
  String j;
  j.reserve(900);
  j = "{\"armed\":" + String((int)l.armed) + ",\"run\":" + String((int)l.running) + ",\"duration\":" + String(l.cfg.durationS) + ",\"interval\":" +
      String(l.cfg.intervalS) + ",\"session\":" + String(l.session) + ",\"elapsed\":" + String(l.elapsedS) + ",\"sweeps\":" + String(l.sweeps) +
      ",\"took\":" + String(l.tookS) + ",\"step\":" + String(l.step) + ",\"steps\":" + String(warmup::PLACES) + ",\"key\":" + String(l.key) +
      ",\"note\":\"" + l.note + "\"";
  if (l.have) j += two("first", l.first, 2) + two("c4", l.c4, 2) + two("scale", l.scale, 2) + two("rms", l.rms, 2);
  j += ",\"state\":\"" + String(startup::name(thermstate::now(c.rate))) + "\",\"start\":\"" + startup::name(startup::kind(i)) + "\",\"on\":" +
       String(thermstate::sinceOnMs() / 1000) + ",\"off\":" + (i.offS() == startup::UNKNOWN_S ? String("null") : String(i.offS())) +
       ",\"temp\":" + jnum(c.filteredC, 2) + ",\"temp0\":" + jnum(i.tempC, 2) + ",\"sd\":" + String((int)datalog::sdPresent()) + ",\"sessions\":[";
  bool first = true;
  for (uint32_t s : octdrift::warmSessions()) j += (first ? "" : ",") + String(s), first = false;
  return j + "]}";
}
// v3.69 "Prepare for shutdown": saves the temperature and the time now, and then writes nothing for 30 s
static void prepareOff() {
  const char *err = thermstate::prepare();
  if (*err) return srv->send(409, "text/plain", err);
  for (int i = 0; i < 100 && !thermstate::preparedS(); i++) delay(20);  // the control task does it
  srv->send(thermstate::preparedS() ? 200 : 500, "text/plain", thermstate::preparedS() ? String(thermstate::preparedS()) : String("Could not save it"));
}
static void sendWarm() { srv->send(200, "application/json", warmJson()); }
static void setWarm() {  // do = arm | disarm | start (minutes, interval = s) | stop | delete (session)
  const String what = srv->arg("do");
  warmup::Config c = octdrift::warmLive().cfg;
  if (srv->hasArg("minutes")) c.durationS = lroundf(srv->arg("minutes").toFloat() * 60);
  if (srv->hasArg("interval")) c.intervalS = srv->arg("interval").toInt();
  const char *err = "";
  if (what == "arm" || what == "disarm") err = octdrift::warmArm(what == "arm", c);
  else if (what == "start") err = octdrift::warmStart(c);
  else if (what == "stop" && octdrift::warmLive().running) octdrift::stop();  // (never another test)
  else if (what == "delete") err = octdrift::erase(strtoul(srv->arg("session").c_str(), nullptr, 10)) ? "" : "That test is running, or it is gone already";
  if (*err) return srv->send(409, "text/plain", err);
  delay(60);  // the control task does it: then the answer shows it
  sendWarm();
}
// Text in pieces, so nothing big is kept in the memory. False = the download was cancelled
struct Pieces {
  String chunk;
  Pieces(const char *name, const char *head) {
    srv->sendHeader("Content-Disposition", "attachment; filename=\"" + String(name) + "\"");
    srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
    srv->send(200, "text/csv", "");
    chunk.reserve(4096);
    chunk = head;
  }
  bool put(const char *s, int n) {
    if (chunk.length() + n > 3900) srv->sendContent(chunk), chunk = "";
    chunk.concat(s, n);
    return srv->client().connected();
  }
  ~Pieces() {
    if (chunk.length()) srv->sendContent(chunk);
    srv->sendContent("");
  }
};
static String stamp(uint32_t t) {
  char b[24];
  const time_t tt = t;
  struct tm g;
  localtime_r(&tt, &g);
  strftime(b, sizeof b, "%Y%m%d_%H%M", &g);
  return b;
}
static void warmCsv() {
  const auto all = octdrift::warmSessions();
  const uint32_t id = srv->hasArg("session") ? strtoul(srv->arg("session").c_str(), nullptr, 10) : all.empty() ? 0 : all.back();
  static warmup::Head &h = inPsram<warmup::Head>();
  struct Boots {  // per start of the firmware: when was the power switched on?
    uint32_t onUnix = 0;
    float first[2] = {NAN, NAN};
  } b;
  octdrift::WarmReader look;  // first the clock: it was only known after the first sweeps
  look.mark = [&](const warmup::Mark &m) {
    if (m.unix && !b.onUnix) b.onUnix = m.unix - m.sinceOnMs / 1000;
  };
  look.sweep = [&](const warmup::Sweep &w) {
    for (int o = 0; o < 2; o++)
      if (std::isnan(b.first[o])) b.first[o] = warmup::errorOf(w, warmup::RAW, o, 0);
  };
  if (!octdrift::readWarm(id, h, look)) return srv->send(404, "text/plain", "no such warm-up test");
  Pieces out(("warmup_" + stamp(id) + ".csv").c_str(), warmup::CSV_HEAD);
  octdrift::WarmReader to;
  bool here = true;
  char line[warmup::CSV_LINE];
  to.sweep = [&](const warmup::Sweep &w) {
    for (int s = 0; s < warmup::PLACES && here; s++)
      for (int o = 0; o < warmup::OSCS && here; o++)
        if (abtest::done(w.place[s])) here = out.put(line, warmup::csvLine(line, sizeof line, id, h, w, b.onUnix, s, o, b.first[o]));
  };
  octdrift::readWarm(id, h, to);
}
// The temperature of every second. boot = one start of the module, or from and to = unix times, or session = a warm-up test.
// step = only one in so many seconds
static void temperatureCsv() {
  uint32_t boot = srv->arg("boot").toInt(), from = 0, to = UINT32_MAX;
  if (srv->hasArg("from")) from = strtoul(srv->arg("from").c_str(), nullptr, 10);
  if (srv->hasArg("to")) to = strtoul(srv->arg("to").c_str(), nullptr, 10);
  if (srv->hasArg("session")) {
    static warmup::Head &h = inPsram<warmup::Head>();
    static adaptive::Head &a = inPsram<adaptive::Head>();
    const uint32_t id = strtoul(srv->arg("session").c_str(), nullptr, 10);
    if (octdrift::readAdapt(id, a, {})) h.start = a.base.start;
    else if (!octdrift::readWarm(id, h, {})) return srv->send(404, "text/plain", "no such warm-up test");
    boot = h.start.bootId;
  }
  if (!boot && !from) boot = thermstate::info().bootId;
  const uint32_t step = std::max(1L, srv->arg("step").toInt());
  Pieces out(boot ? ("temperature_boot" + String(boot) + ".csv").c_str() : ("temperature_" + stamp(from) + ".csv").c_str(),
             "unix_time,utc,boot_id,uptime_s,temp_c,rh_pct\n");
  thermstate::read(boot, from, to, [&](const thermstate::Block &b) {
    char line[120];
    for (int i = 0; i < b.n; i++) {
      const uint32_t on = b.sinceOnMs / 1000 + i, t = b.unix ? b.unix + i : 0;
      if (on % step || (from && t < from) || t > to) continue;
      octdrift::Line l{line, line + sizeof line};
      if (t) octdrift::timeCols(l, t);
      else l.put("%s", ",");
      l.put(",%lu,%lu", (unsigned long)b.bootId, (unsigned long)on);
      l.num(b.tempC(i), 3);
      l.num(b.rhC100 == 0xFFFF ? NAN : b.rhC100 / 100.0, 1);
      l.put("%s", "\n");
      if (!out.put(line, l.at - line)) return false;
    }
    return true;
  });
}

// v3.63 the models and the profiles (models.h)
static String cellJson(const models::Cell &c) {
  if (!c.n) return "null";
  return "[" + jnum(c.rms, 2) + "," + jnum(c.p95, 1) + "," + jnum(c.max, 1) + "," + jnum(c.within5, 1) + "," + String(c.n) + "]";
}
static void sendModels() {
  const models::Job k = models::job();
  String j;
  j.reserve(9000);
  j = "{\"busy\":" + String((int)k.busy) + ",\"failed\":" + String((int)k.failed) + ",\"text\":\"" + k.text + "\",\"warm\":[";
  bool first = true;
  for (uint32_t s : octdrift::warmSessions()) j += (first ? "" : ",") + String(s), first = false;
  j += "],\"adp\":[", first = true;
  for (uint32_t s : octdrift::adaptSessions()) j += (first ? "" : ",") + String(s), first = false;
  j += "],\"ab\":[", first = true;
  for (const auto &s : octdrift::sessions())
    if (s.ab) j += (first ? "" : ",") + String(s.id), first = false;
  auto names = [&](const char *key, const char *const *n, int count) {
    j += String("],\"") + key + "\":[";
    for (int i = 0; i < count; i++) j += String(i ? ",\"" : "\"") + n[i] + "\"";
  };
  names("models", models::MODEL_NAME, models::MODELS), names("parts", models::PART_NAME, models::PARTS), names("kindnames", models::KIND_NAME, models::KINDS);
  j += "]";
  if (k.haveKinds) {
    j += ",\"kinds\":[";
    for (int o = 0; o < models::OSCS; o++) {
      j += String(o ? "," : "") + "{\"best\":" + String(k.chosen[o]) + ",\"cells\":[";
      for (int i = 0; i < k.kinds; i++) j += (i ? "," : "") + cellJson(k.kind[o][i]);
      j += "]}";
    }
    j += "]";
  }
  models::table([&](const models::Table &t) {
    if (!t.session) return;
    j += ",\"table\":{\"session\":" + String(t.session) + ",\"fresh\":" + String((int)t.fresh) + ",\"own\":[" + String((int)t.own[0]) + "," +
         String((int)t.own[1]) + "],\"check\":[" + jnum(t.check[0], 2) + "," + jnum(t.check[1], 2) + "],\"cells\":[";
    for (int o = 0; o < models::OSCS; o++)
      for (int p = 0; p < models::PARTS; p++)
        for (int m = 0; m < models::MODELS; m++) j += (m ? "," : p ? "],[" : o ? "]],[[" : "[[") + cellJson(t.cell[o][p][m]);
    j += "]]]}";
  });
  j += ",\"prof\":[";
  for (int o = 0; o < models::OSCS; o++) {
    const models::Stored s = models::stored(o);
    j += o ? ",[" : "[";
    for (int i = 0; i < 3; i++) {
      const models::Profile &p = s.p[i];
      if (i) j += ",";
      if (!s.have[i]) {
        j += "null";
        continue;
      }
      j += "{\"id\":\"" + String(models::idOf(p).c_str()) + "\",\"why\":\"" + models::fitsNow(p, o) + "\",\"valid\":" + String(p.valid) + ",\"tests\":" +
           String(p.sessions) + ",\"cold\":" + String(p.coldStarts) + ",\"at\":" + String(p.learnedAt);
      auto num = [&](const char *n, float v, int digits) { j += String(",\"") + n + "\":" + jnum(v, digits); };
      num("pitch", p.pitchCt, 2), num("scale", p.scaleCt, 3), num("heat", p.heatS, 0), num("cool", p.coolS, 0), num("wp", p.warmPitchCt, 1);
      num("wpt", p.warmPitchS, 0), num("ws", p.warmScaleCt, 2), num("wst", p.warmScaleS, 0), num("lo", p.minC, 1), num("hi", p.maxC, 1);
      num("rms", p.rms, 2), num("p95", p.p95, 1), num("max", p.max, 1), num("in5", p.within5, 1);
      j += "}";
    }
    j += "]";
  }
  srv->send(200, "application/json", j + "]}");
}
static std::vector<uint32_t> numbers(const String &list) {  // with a comma between them
  std::vector<uint32_t> v;
  for (int at = 0; at < (int)list.length();) {
    int end = list.indexOf(',', at);
    if (end < 0) end = list.length();
    if (const uint32_t x = strtoul(list.substring(at, end).c_str(), nullptr, 10)) v.push_back(x);
    at = end + 1;
  }
  return v;
}
// do = compare (session, fresh=1: with the new profiles) | learn (train = numbers with a comma between, check) | stop
//      use | back | forget (osc = 1, 2). Or name=.. and the text of a profile as the body
static void setModels() {
  const String what = srv->arg("do");
  const int o = srv->arg("osc").toInt() - 1;
  std::string err;
  auto num = [](const String &s) { return (uint32_t)strtoul(s.c_str(), nullptr, 10); };
  if (srv->hasArg("name")) {
    const String body = srv->arg("plain");
    err = body.length() > 4000 ? "That is no profile" : models::import(body.c_str());
  } else if (what == "compare") {
    err = models::compare(num(srv->arg("session")), srv->arg("fresh") == "1");
  } else if (what == "learn") {
    err = models::learn(numbers(srv->arg("train")), num(srv->arg("check")));
  } else if (what == "stop") {
    models::cancel();
  } else if (o == 0 || o == 1) {
    const models::Stored st = models::stored(o);
    if (what == "use" && st.have[models::FRESH] && !models::enoughColdStarts(st.p[models::FRESH]))
      err = "Its warm-up comes from one cold start only: learn from two of them at least (the check counts too)";
    else if (what == "use" && !models::use(o)) err = "There is no new profile, or it can't be saved";
    if (what == "back" && !models::back(o)) err = "There is no profile from before";
    if (what == "forget") models::forget(o);
  }
  if (!err.empty()) return srv->send(409, "text/plain", err.c_str());
  sendModels();
}
static void modelsCsv() {
  const uint32_t id = strtoul(srv->arg("session").c_str(), nullptr, 10);
  if (models::job().busy) return srv->send(409, "text/plain", "It is still calculating: try again in a moment");
  std::unique_ptr<Pieces> out;  // made at the first line, so a wrong number still gives a 404
  const bool ok = models::csv(id, srv->arg("fresh") == "1", [&](const char *s, int n) {
    if (!out) out.reset(new Pieces(("thermal_models_" + stamp(id) + ".csv").c_str(), models::CSV_HEAD));
    return out->put(s, n);
  });
  if (!out) srv->send(404, "text/plain", ok ? "There are no notes in that test yet" : "no such test");
}
// v3.70 the cross-validation (predict.h). GET: how far it is and the result. stop = which moment (0 = only the first C2 C4 C6,
// 7 = never), so the answer stays small. POST: do=go (tests = numbers with a comma between, kind = always that one, -1 = it chooses) | stop
// v3.72.3 does every sample of the audio inputs arrive? (rxhealth.h)
static void sendCapture() {
  const rxhealth::Report r = freq::health();
  const modengine::Live m = modengine::live();
  uint32_t avgUs, rounds, late;
  modengine::engineStats(avgUs, rounds, late);
  // How slow is the PSRAM now: read one number of each cache line of 64 KB, twice what the cache can hold
  float psramNs = NAN;
  constexpr size_t BYTES = 64 * 1024, LINE = 32;
  if (volatile uint32_t *p = (volatile uint32_t *)heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM)) {
    for (size_t i = 0; i < BYTES / 4; i += LINE / 4) p[i] = i;
    const int64_t t = esp_timer_get_time();
    for (size_t i = 0; i < BYTES / 4; i += LINE / 4) (void)p[i];
    psramNs = (esp_timer_get_time() - t) * 1000.0f / (BYTES / LINE);
    heap_caps_free((void *)p);
  }
  String j;
  j.reserve(900);
  j = "{\"say\":\"" + String(rxhealth::verdict(r)) + "\",\"good\":" + String((int)(r.windows && !r.lostNow && r.madeFps >= rxhealth::LOW_FPS && r.madeFps < 48400)) + ",\"taken_fps\":" + jnum(r.takenFps, 0) +
      ",\"taken_low_fps\":" + jnum(r.takenLow, 0) + ",\"made_fps\":" + jnum(r.madeFps, 0) + ",\"overflows\":" + String(r.lost) + ",\"overflows_now\":" + String(r.lostNow) +
      ",\"missed\":" + String(r.missed) + ",\"first_lost_s\":" + String(r.firstLostS) + ",\"last_lost_s\":" + String(r.lastLostS) + ",\"windows\":" + String(r.windows) + ",\"bad_windows\":" + String(r.badWindows) +
      ",\"read_fails\":" + String(r.fails) + ",\"partial_reads\":" + String(r.partial) + ",\"flat_blocks\":" + String(r.flat) + ",\"gap_us\":[" + jnum(r.gapAvgUs, 0) + "," + String(r.gapMaxUs) + "," +
      String(r.gapTopUs) + "],\"work_us\":[" + String(r.busyLowUs) + "," + jnum(r.busyAvgUs, 0) + "," + String(r.busyMaxUs) + "," + String(r.busyTopUs) + "],\"need_perc\":" + jnum(r.needPercent(), 1) +
      ",\"stack_free\":" + String(freq::stackFree()) + ",\"psram_ns\":" + jnum(psramNs, 0) + ",\"cpu_mhz\":" + String(getCpuFrequencyMhz()) + ",\"power_saving\":" +
#ifdef CONFIG_PM_ENABLE
      "1" +
#else
      "0" +  // (this firmware is built without it: the clock speed never changes)
#endif
      String(",\"engine_rounds\":") + String(rounds) + ",\"engine_late\":" + String(m.lateTicks) + ",\"uptime\":" + String(millis() / 1000) + "}";
  srv->send(200, "application/json", j);
}
// v3.72.4 every moment with lost samples, and what happened then (caplog.h)
static void captureCsv() {
  Pieces out("capture_log.csv", "");
  caplog::read([&](const char *s, int n) { return out.put(s, n); });
}
static void sendPredict() {
  const int q = constrain(srv->arg("stop").toInt(), 0L, (long)predict::STOPS - 1);
  const models::Job k = models::job();
  String j;
  j.reserve(7000);
  j = "{\"busy\":" + String((int)k.busy) + ",\"failed\":" + String((int)k.failed) + ",\"text\":\"" + k.text + "\",\"stack\":" + String(k.stackFree) + ",\"stop\":" + String(q) + ",\"adp\":[";
  bool first = true;
  for (uint32_t s : octdrift::adaptSessions()) j += (first ? "" : ",") + String(s), first = false;
  j += "],\"other\":[", first = true;
  for (uint32_t s : octdrift::warmSessions()) j += (first ? "" : ",") + String(s), first = false;
  for (const auto &s : octdrift::sessions())
    if (s.ab) j += (first ? "" : ",") + String(s.id), first = false;
  j += "],\"ab\":[", first = true;  // (which of those are A/B tests: the page says it behind the date)
  for (const auto &s : octdrift::sessions())
    if (s.ab) j += (first ? "" : ",") + String(s.id), first = false;
  auto names = [&](const char *key, const char *const *n, int count) {
    j += String("],\"") + key + "\":[";
    for (int i = 0; i < count; i++) j += String(i ? ",\"" : "\"") + n[i] + "\"";
  };
  names("stops", predict::STOP_NAME, predict::STOPS), names("kinds", predict::KIND_NAME, predict::KINDS), names("ways", predict::WAY_NAME, predict::CHECKS);
  j += "]";
  models::crossed([&](const models::Cross &x) {
    if (!x.n) return;
    auto cells = [&](const models::Cell (&c)[2][predict::STOPS][predict::CHECKS]) {
      for (int o = 0; o < 2; o++)
        for (int w = 0; w < predict::CHECKS; w++) j += (w ? "," : o ? "],[" : "[[") + cellJson(c[o][q][w]);
      j += "]]";
    };
    j += ",\"tests\":[";
    for (int i = 0; i < x.n; i++) {
      const auto &t = x.one[i];
      const uint32_t off = t.boot.offS();
      j += String(i ? "," : "") + "{\"id\":" + String(t.session) + ",\"left\":\"" + t.left + "\",\"scored\":" + String((int)t.scored) + ",\"warm\":" + String((int)t.warm) +
           ",\"restarts\":" + String(t.interrupted) + ",\"cut\":" + String((int)t.cut) + ",\"pitch\":" + String((int)t.pitchOnly) + ",\"off\":" + (t.warm && off != startup::UNKNOWN_S ? String(off) : String("null")) +
           ",\"x\":[" + jnum(t.x[0], 1) + "," + jnum(t.x[1], 1) + "],\"kind\":[" + String(t.kind[0]) + "," + String(t.kind[1]) + "]";
      if (t.scored) j += ",\"notes\":", cells(x.notes[i]), j += ",\"keys\":", cells(x.keys[i]);
      j += "}";
    }
    j += "],\"all\":", cells(x.notes[models::Cross::ALL]), j += ",\"allkeys\":", cells(x.keys[models::Cross::ALL]);
    j += ",\"per\":[";  // together, for every stop: RMS and % within 5 ct, predicted
    for (int o = 0; o < 2; o++)
      for (int s = 0; s < predict::STOPS; s++) j += (s ? "," : o ? "],[" : "[") + cellJson(x.notes[models::Cross::ALL][o][s][predict::PREDICTED]);
    j += "]],\"cost\":[";
    for (int o = 0; o < 2; o++)
      for (int i = 0; i < predict::KINDS; i++) j += (i ? "," : o ? "],[" : "[") + jnum(x.cost[o][i], 2);
    j += "]],\"perc\":[" + jnum(x.perC[0], 1) + "," + jnum(x.perC[1], 1) + "],\"percfrom\":[" + String(x.perCFrom[0]) + "," + String(x.perCFrom[1]);
    j += "],\"best\":[" + String(x.best[0]) + "," + String(x.best[1]) + "]";
  });
  srv->send(200, "application/json", j + "}");
}
static void setPredict() {
  if (srv->arg("do") == "stop") models::cancel();
  else if (const char *err = models::cross(numbers(srv->arg("tests")), srv->hasArg("kind") ? constrain(srv->arg("kind").toInt(), -1L, (long)predict::KINDS - 1) : -1); *err) return srv->send(409, "text/plain", err);
  sendPredict();
}
static void predictCsv() {
  if (models::job().busy) return srv->send(409, "text/plain", "It is still calculating: try again in a moment");
  std::unique_ptr<Pieces> out;
  models::crossCsv([&](const char *s, int n) {
    if (!out) out.reset(new Pieces("cross_validation.csv", predict::csvHead().c_str()));
    return out->put(s, n);
  });
  if (!out) srv->send(404, "text/plain", "Do a cross-validation first");
}
static void profileFile() {  // osc = 1, 2; slot = 0 in use, 1 before that, 2 new
  const int o = srv->arg("osc") == "2", i = constrain(srv->arg("slot").toInt(), 0L, 2L);
  const models::Stored s = models::stored(o);
  if (!s.have[i]) return srv->send(404, "text/plain", "no such profile");
  srv->sendHeader("Content-Disposition", "attachment; filename=\"" + String(models::idOf(s.p[i]).c_str()) + ".txt\"");
  srv->send(200, "text/plain", models::toText(s.p[i]).c_str());
}

// v3.71 the warm-up models (warmmodel.h): per oscillator in use, the one before, and a new one, with how sure they are
static void sendWarmModels() {
  static thermal::Cal &cal = inPsram<thermal::Cal>();
  thermalcal::get(cal);
  const abtest::Climate c = thermalcal::climate(NAN);
  auto four = [](const predict::Check &k) { return "[" + jnum(k.rms, 2) + "," + jnum(k.p95, 1) + "," + jnum(k.max, 1) + "," + jnum(k.in5, 1) + "]"; };
  String j;
  j.reserve(6000);
  j = "{\"table\":\"" + String(thermal::idOf(cal).c_str()) + "\",\"temp\":" + jnum(c.filteredC, 2) + ",\"bipolar\":" + String((int)voct::bipolar()) + ",\"swap\":" +
      String((int)voct::swapped()) + ",\"hz\":[";
  for (int o = 0; o < 2; o++) {
    const freq::Reading r = freq::latestFast(o);
    j += String(o ? "," : "") + jnum(r.valid ? r.hz : NAN, 1);
  }
  j += "],\"osc\":[";
  for (int o = 0; o < 2; o++) {
    const models::WarmCopy st = models::warmStored(o);
    j += o ? ",[" : "[";
    for (int i = 0; i < 3; i++) {
      if (i) j += ",";
      if (!st->have[i]) {
        j += "null";
        continue;
      }
      const predict::Saved &s = st->p[i];
      const char *why = models::warmFits(s, o);
      const predict::Sure sure = predict::sure(s, why, c.filteredC, NAN);
      j += "{\"id\":\"" + String(predict::idOf(s).c_str()) + "\",\"name\":\"" + s.name + "\",\"kind\":\"" + predict::KIND_NAME[s.m.kind] + "\",\"why\":\"" + why + "\",\"tests\":" +
           String(s.trains) + ",\"cold\":" + String(s.cold) + ",\"breaks\":" + String(s.breaks) + ",\"at\":" + String(s.learnedAt) + ",\"lo\":" + jnum(s.lo, 1) + ",\"hi\":" +
           jnum(s.hi, 1) + ",\"perc\":" + jnum(s.m.pitch.perC, 1) + ",\"from\":" + String(s.perCFrom) + ",\"ready\":" + String(predict::readyAt(s)) + ",\"check\":[";
      for (int q = 0; q < predict::STOPS; q++) j += (q ? "," : "") + four(s.check[q]);
      j += "],\"played\":" + String(s.played) + ",\"stop\":" + String(s.playedMin) + ",\"real\":" + (s.played ? four(s.real) : String("null")) + ",\"level\":\"" + sure.name() + "\",\"reasons\":[";
      for (int k = 0; k < sure.n; k++) j += String(k ? ",\"" : "\"") + sure.why[k] + "\"";
      j += "]}";
    }
    j += "]";
  }
  srv->send(200, "application/json", j + "]}");
}
// do = use | back | forget | name (slot, name), osc = 1, 2. do = import: the text is the body, it becomes a new one
static void setWarmModels() {
  const String what = srv->arg("do");
  const int o = srv->arg("osc") == "2", slot = constrain(srv->arg("slot").toInt(), 0L, 2L);
  std::string err;
  if (octdrift::adaptLive().running) err = "A test is running: wait until it has finished";
  else if (what == "import") err = srv->arg("plain").length() > 9000 || !predict::isWarmText(srv->arg("plain").c_str()) ? "That is no warm-up model" : models::import(srv->arg("plain").c_str());
  else if (what == "use" && !models::warmUse(o)) err = "There is no new model, or it can't be saved";
  else if (what == "back" && !models::warmBack(o)) err = "There is no model from before";
  else if (what == "forget") models::warmForget(o);
  else if (what == "name" && !models::warmName(o, slot, srv->arg("name").c_str())) err = "Could not save the name";
  if (!err.empty()) return srv->send(409, "text/plain", err.c_str());
  sendWarmModels();
}
static void warmFile() {  // osc = 1, 2; slot = 0 in use, 1 before that, 2 new
  const int o = srv->arg("osc") == "2", i = constrain(srv->arg("slot").toInt(), 0L, 2L);
  const models::WarmCopy s = models::warmStored(o);
  if (!s->have[i]) return srv->send(404, "text/plain", "no such model");
  srv->sendHeader("Content-Disposition", "attachment; filename=\"" + String(predict::idOf(s->p[i]).c_str()) + ".txt\"");
  srv->send(200, "text/plain", predict::toText(s->p[i]).c_str());
}

// v3.64 the three-point test (adaptive.h) and what other plans would have done (adaptsim.h). One part of the test per
// answer, so it stays small: part = 0 the whole test .. 7 the 88 keys, session = which one
static void sendAdaptive() {
  const adaptive::Live l = octdrift::adaptLive();
  const startup::Info i = thermstate::info();
  const abtest::Climate c = thermalcal::climate(NAN);
  const models::Job k = models::job();
  const int part = constrain(srv->arg("part").toInt(), 0L, (long)adaptive::PERIODS - 1);
  uint32_t id = strtoul(srv->arg("session").c_str(), nullptr, 10);
  const auto all = octdrift::adaptSessions();
  if (!id) id = l.session ? l.session : all.empty() ? 0 : all.back();
  const uint32_t on = thermstate::sinceOnMs();
  // How long was the power off before this test? The file is only opened when another test is chosen
  static uint32_t headOf = 0;
  static adaptive::Head &head = inPsram<adaptive::Head>();
  static startup::Info start;
  if (id && id != headOf) {
    headOf = 0;
    uint32_t onUnix = 0;
    octdrift::AdaptReader look;  // (until the clock is known)
    look.mark = [&](const warmup::Mark &m) {
      if (m.unix && !onUnix) onUnix = m.unix - m.sinceOnMs / 1000;
    };
    look.enough = [&] { return onUnix != 0; };
    if (octdrift::readAdapt(id, head, look)) {
      start = head.base.start;
      if (onUnix) start.onUnix = onUnix;
      if (onUnix || l.session != id || !l.running) headOf = id;  // (else the clock may still come)
    }
  }
  startup::Info off = start;
  const int32_t hand = thermstate::offOf(id);
  if (hand >= 0) off.offByHand(hand);
  String j;
  j.reserve(6000);
  j = "{\"off\":" + (id && (headOf == id || hand >= 0) ? offJson(off) : String("null")) + ",\"hand\":" + String((int)hand) + ",\"armed\":" + String((int)l.armed) + ",\"run\":" + String((int)l.running) + ",\"last\":" + String((int)l.last) + ",\"duration\":" + String(l.cfg.durationS) +
      ",\"predict\":" + String(l.cfg.predict) + ",\"was\":" + String(headOf == id ? head.cfg.predict : l.session == id ? l.cfg.predict : 0) + ",\"every\":" + String(l.cfg.everyS) + ",\"bracket\":" + String(l.cfg.bracket) + ",\"newest\":" + String(l.cfg.newest) + ",\"last88\":" + String(l.cfg.last88) +
      ",\"now\":" + String(l.session) + ",\"elapsed\":" + String(l.elapsedS) + ",\"left\":" + String(l.leftS) + ",\"sweeps\":" + String(l.sweeps) + ",\"took\":" +
      String(l.tookS) + ",\"step\":" + String(l.step) + ",\"steps\":" + String(l.steps) + ",\"key\":" + String(l.key) + ",\"way\":" + String(l.way) + ",\"note\":\"" +
      l.note + "\",\"scale\":[" + jnum(l.scale[0], 2) + "," + jnum(l.scale[1], 2) + "],\"age\":[";
  for (int o = 0; o < 2; o++) j += String(o ? "," : "") + (std::isfinite(l.scale[o]) && l.running ? String((on - l.scaleOnMs[o]) / 1000) : String("null"));
  j += "],\"ok\":[" + String((int)l.valid[0]) + "," + String((int)l.valid[1]) + "],\"rms\":[";
  for (int o = 0; o < 2; o++)
    for (int w = 0; w < adaptive::WAYS; w++) j += (w ? "," : o ? "],[" : "[") + jnum(l.rms[o][w], 2);
  j += "]],\"state\":\"" + String(startup::name(thermstate::now(c.rate))) + "\",\"temp\":" + jnum(c.filteredC, 2) + ",\"temp0\":" + jnum(i.tempC, 2) + ",\"sd\":" +
       String((int)datalog::sdPresent()) + ",\"busy\":" + String((int)k.busy) + ",\"failed\":" + String((int)k.failed) + ",\"text\":\"" + k.text + "\",\"part\":" + String(part) +
       ",\"session\":" + String(id) + ",\"sessions\":[";
  bool first = true;
  for (uint32_t s : all) j += (first ? "" : ",") + String(s), first = false;
  j += "],\"parts\":[";
  for (int p = 0; p < adaptive::PERIODS; p++) j += String(p ? ",\"" : "\"") + adaptive::PERIOD_NAME[p] + "\"";
  j += "]";
  auto measured = [&](const adaptive::Table &t) {
    j += ",\"meas\":[";
    for (int o = 0; o < 2; o++) {
      j += o ? ",[" : "[";
      for (int w = 0; w < adaptive::WAYS; w++) {
        const adaptive::Tally &a = t.cell[o][part][w];
        const adaptive::Stable &s = t.stable[o][w];
        j += String(w ? ",[" : "[") + jnum(a.rms(), 2) + "," + jnum(a.mean(), 2) + "," + jnum(a.n ? a.max : NAN, 2) + "," + jnum(a.p95(), 1);
        for (int n = 0; n < 4; n++) j += "," + jnum(a.within(n), 1);
        j += "," + String(a.n) + "," + String(a.bad) + "," + jnum(s.firstS, 0) + "," + jnum(s.fromS, 0) + "]";
      }
      j += "]";
    }
    j += "]";
  };
  bool have = l.session == id && (l.running || l.have);  // (the one of just now is in the memory)
  if (have) octdrift::adaptTable(measured);
  models::plans([&](const models::Plans &t) {
    if (!id || t.session != id) return;
    if (!have) measured(t.measured);
    j += ",\"own\":[" + String((int)t.own[0]) + "," + String((int)t.own[1]) + "],\"warm\":[" + String((int)t.warm[0]) + "," + String((int)t.warm[1]) + "],\"check\":[" +
         jnum(t.check[0][0], 2) + "," + jnum(t.check[0][1], 2) + "," + jnum(t.check[1][0], 2) + "," + jnum(t.check[1][1], 2) + "],\"plans\":[";
    for (int n = 0; n < adaptsim::PLANS; n++)
      j += String(n ? ",[\"" : "[\"") + adaptsim::PLAN[n].name + "\"," + cellJson(t.cell[0][part][n]) + "," + cellJson(t.cell[1][part][n]) + "]";
    j += "]";
  });
  srv->send(200, "application/json", j + "}");
}
// do = arm | disarm | start (minutes, every = s, bracket, newest, last88) | stop | delete (session) | plans (session) | cancel
// v3.69: off (session, s = the real time without power before that test, in seconds. "" = forget it)
static void setAdaptive() {
  const String what = srv->arg("do");
  adaptive::Config c = octdrift::adaptLive().cfg;
  if (srv->hasArg("minutes")) c.durationS = lroundf(constrain(srv->arg("minutes").toFloat(), 5.0f, 1440.0f) * 60);
  if (srv->hasArg("every")) c.everyS = std::max(0L, srv->arg("every").toInt());
  if (srv->hasArg("bracket")) c.bracket = srv->arg("bracket") == "1";
  if (srv->hasArg("newest")) c.newest = srv->arg("newest") == "1";
  if (srv->hasArg("last88")) c.last88 = srv->arg("last88") == "1";
  if (srv->hasArg("predict")) c.predict = constrain(srv->arg("predict").toInt(), 0L, 255L);  // 0 = no, 1 + minutes, 255 = never stops
  const uint32_t id = strtoul(srv->arg("session").c_str(), nullptr, 10);
  const char *err = "";
  if (what == "arm" || what == "disarm") err = octdrift::adaptArm(what == "arm", c);
  else if (what == "start") err = octdrift::adaptStart(c);
  else if (what == "stop" && octdrift::adaptLive().running) octdrift::stop();  // (never another test)
  else if (what == "delete") err = octdrift::erase(id) ? "" : "That test is running, or it is gone already";
  else if (what == "plans") err = models::plan(id);
  else if (what == "off" && id) err = thermstate::setOff(id, srv->arg("s").length() ? constrain(srv->arg("s").toInt(), 0L, 30 * 86400L) : -1) ? "" : "Could not save it";
  else if (what == "cancel") models::cancel();
  if (*err) return srv->send(409, "text/plain", err);
  delay(60);  // the control task does it: then the answer shows it
  sendAdaptive();
}
static uint32_t adaptArg() {
  const auto all = octdrift::adaptSessions();
  return srv->hasArg("session") ? strtoul(srv->arg("session").c_str(), nullptr, 10) : all.empty() ? 0 : all.back();
}
static void adaptiveCsv() {
  const uint32_t id = adaptArg();
  static adaptive::Head &h = inPsram<adaptive::Head>();
  uint32_t onUnix = 0;
  float first[2] = {NAN, NAN};
  octdrift::AdaptReader look;  // first the clock: it was only known after the first sweeps
  look.mark = [&](const warmup::Mark &m) {
    if (m.unix && !onUnix) onUnix = m.unix - m.sinceOnMs / 1000;
  };
  look.sweep = [&](const adaptive::Sweep &w) {
    for (int o = 0; o < 2; o++)
      if (std::isnan(first[o])) first[o] = adaptive::errorOf(w.place[0], adaptive::RAW, o);
  };
  static predict::Record &rec = inPsram<predict::Record>();
  bool known = false;
  look.played = [&](const predict::Record &r) { rec = r, known = true; };
  if (!octdrift::readAdapt(id, h, look)) return srv->send(404, "text/plain", "no such three-point test");
  if (h.cfg.predict && known) {  // v3.71 it played a prediction: that has a file of its own
    Pieces own(("predictive_playback_" + stamp(id) + ".csv").c_str(), predict::PLAY_HEAD);
    char line[predict::PLAY_LINE];
    bool here = true;
    octdrift::AdaptReader each;
    each.sweep = [&](const adaptive::Sweep &w) {
      for (int s = 0; s < w.n && here; s++)
        for (int o = 0; o < 2 && here; o++)
          if (adaptive::done(w.place[s])) here = own.put(line, predict::playLine(line, sizeof line, id, h, rec, w, s, o));
    };
    octdrift::readAdapt(id, h, each);
    return;
  }
  Pieces out(("adaptive_warmup_" + stamp(id) + ".csv").c_str(), adaptive::CSV_HEAD);
  struct Refs {  // the errors of C2 and C6, of the last sweeps: a scale can be a few sweeps old
    int32_t sweep;
    float ct[2][2];
  };
  std::vector<Refs> refs(64, Refs{-1, {{NAN, NAN}, {NAN, NAN}}});
  char line[adaptive::CSV_LINE];
  bool here = true;
  octdrift::AdaptReader to;
  to.sweep = [&](const adaptive::Sweep &w) {
    if (!w.last && w.n > 2) {
      Refs &r = refs[w.id % refs.size()];
      r.sweep = w.id;
      for (int o = 0; o < 2; o++) r.ct[o][0] = adaptive::errorOf(w.place[1], adaptive::CURRENT, o), r.ct[o][1] = adaptive::errorOf(w.place[2], adaptive::CURRENT, o);
    }
    for (int s = 0; s < w.n && here; s++)
      for (int o = 0; o < 2 && here; o++) {
        if (!adaptive::done(w.place[s])) continue;
        const adaptive::Estimate &e = w.place[s].scale[o];
        const Refs &r = refs[(e.sweep < 0 ? 0 : e.sweep) % refs.size()];
        const float none[2] = {NAN, NAN};
        here = out.put(line, adaptive::csvLine(line, sizeof line, id, h, w, onUnix, s, o, std::isfinite(e.ct) && r.sweep == e.sweep ? r.ct[o] : none, first[o]));
      }
  };
  octdrift::readAdapt(id, h, to);
}
static void plansCsv() {
  const uint32_t id = adaptArg();
  if (models::job().busy) return srv->send(409, "text/plain", "It is still calculating: try again in a moment");
  std::unique_ptr<Pieces> out;
  const bool ok = models::planCsv(id, [&](const char *s, int n) {
    if (!out) out.reset(new Pieces(("adaptive_models_" + stamp(id) + ".csv").c_str(), adaptsim::csvHead().c_str()));
    return out->put(s, n);
  });
  if (!out) srv->send(404, "text/plain", ok ? "There are no notes in that test yet" : "no such test");
}

static void sendThermal() { srv->send(200, "application/json", thermalJson()); }
// calc = 0 plain formula, 1 exact, 2 in turns; play, beyond, tau (s), limit (ct); do = restore | factory.
// A table: the text of the CSV as the body, name = what to call it, keep = 1: the trims stay
// v3.61: osc = 1 or 2 with trim, coef, reft or off = a number ("" = back to that of the table);
// do = quick | apply | cancel | undo
static void setThermal() {
  std::string err;
  if (srv->hasArg("name")) {
    const String body = srv->arg("plain");
    err = body.length() > 20000 ? "That file is too big for a table" : thermalcal::import(body.c_str(), srv->arg("name").c_str(), srv->arg("keep") == "1");
  } else if (srv->arg("do") == "restore") {
    err = thermalcal::restore();
  } else if (srv->arg("do") == "factory") {
    err = thermalcal::factory();
  } else if (srv->arg("do") == "quick") {
    err = octdrift::quickStart();
    delay(60);  // the control task does it: then the answer shows it
  } else if (srv->arg("do") == "apply") {
    err = octdrift::quickApply();
    delay(60);
  } else if (srv->arg("do") == "cancel") {
    if (octdrift::quickLive().busy()) octdrift::stop();  // (never a drift test)
    delay(60);
  } else if (srv->arg("do") == "undo") {
    thermalcal::undoAdjust();
  } else if (srv->hasArg("osc")) {
    const int o = srv->arg("osc") == "2";
    thermal::Adjust a = thermalcal::adjust();
    auto num = [](const char *n, float &v) {
      if (srv->hasArg(n)) v = srv->arg(n).length() ? srv->arg(n).toFloat() : NAN;
    };
    num("trim", a.trim[o]), num("coef", a.coef[o]), num("reft", a.refTemp[o]);  // (no trim = 0, see Adjust::limit)
    thermalcal::setAdjust(a, "by hand");
    if (srv->hasArg("off")) tuner::tuners[o].setOffset(srv->arg("off").toFloat());
  } else {
    thermalcal::Settings c = thermalcal::settings();
    if (srv->hasArg("play")) c.play = srv->arg("play") == "1";
    if (srv->hasArg("beyond")) c.opt.beyond = srv->arg("beyond") == "1";
    if (srv->hasArg("tau")) c.tauS = srv->arg("tau").toFloat();
    if (srv->hasArg("limit")) c.opt.limitCt = srv->arg("limit").toFloat();
    if (srv->hasArg("calc")) c.opt.exact = srv->arg("calc") == "1", c.turns = srv->arg("calc") == "2";
    thermalcal::set(c);
  }
  if (!err.empty()) return srv->send(400, "text/plain", err.c_str());
  sendThermal();
}
static void thermalCsv() {
  static thermal::Cal &cal = inPsram<thermal::Cal>();
  thermalcal::get(cal);
  if (srv->arg("baked") == "1") {  // v3.61: with the trims worked into the 88 numbers
    snprintf(cal.name, sizeof cal.name, "with-trim");
    thermal::bake(cal, thermalcal::adjust());
  }
  String text = thermal::CSV_HEAD;
  text.reserve(6000);
  for (int i = 0; i < thermal::KEYS; i++) text += thermal::csvLine(cal, i).c_str();
  srv->sendHeader("Content-Disposition", "attachment; filename=\"" + String(thermal::idOf(cal).c_str()) + ".csv\"");
  srv->send(200, "text/csv", text);
}

// v3.61: every change of a trim or a table, with the time
static void thermalLog() {
  srv->sendHeader("Content-Disposition", "attachment; filename=\"calibration_changes.csv\"");
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "text/csv", thermalcal::LOG_HEAD);
  char b[512];
  for (const char *path : {thermalcal::LOG_OLD, thermalcal::LOG}) {
    if (!LittleFS.exists(path)) continue;
    File f = LittleFS.open(path, FILE_READ);
    for (int n; f && (n = f.read((uint8_t *)b, sizeof b)) > 0;) srv->sendContent(b, n);
  }
  srv->sendContent("");
}

// v3.68 the tuner: what is heard on both inputs, and the reference voltage (vref.h).
// GET ?beat=1 = the page that switched it on is still open. on = 0..3 (bit 0 = V/oct A), v = volts
static void sendTuner() {
  if (srv->arg("beat") == "1") vref::beat();
  const vref::State r = vref::state();
  String j = "{\"on\":" + String(r.mask) + ",\"v\":" + String(r.volts) + ",\"low\":" + String(vref::lowest(voct::bipolar())) +
             ",\"web\":" + (r.owner == vref::Owner::Web ? "true" : "false") + ",\"busy\":\"" + vref::busy() + "\",\"why\":\"" + r.why +
             "\",\"osc\":[";
  for (int o = 0; o < 2; o++) {
    const freq::Reading in = freq::latestFast(o);
    const int zero = tuner::tuners[o].zeroNote(), note = vref::noteAt(zero, r.volts);
    const bool on = r.holds(o);
    j += String(o ? "," : "") + "{\"hz\":" + jnum(in.valid ? in.hz : NAN, 3) + ",\"zero\":" + String(zero) + ",\"seq\":" + String(in.seq) +
         ",\"out\":" + jnum(on ? (float)r.volts : NAN, 3) + ",\"note\":" + (on ? String(note) : String("null")) +
         ",\"want\":" + jnum(on ? vref::hzOf(note) : NAN, 3) +
         ",\"ct\":" + jnum(on && in.valid ? vref::centsOff(in.hz, vref::hzOf(note)) : NAN, 2) + "}";
  }
  srv->send(200, "application/json", j + "]}");
}
static void setTuner() {
  const char *no = vref::set(srv->arg("on").toInt(), srv->arg("v").toInt(), vref::Owner::Web);
  if (*no) return srv->send(409, "text/plain", no);
  sendTuner();
}

static void sendOct() {
  const octdrift::Status s = octdrift::status();
  String j;
  j.reserve(5600);
  j = "{\"state\":" + String((int)s.state) + ",\"interval\":" + String(s.cfg.intervalS) + ",\"duration\":" + String(s.cfg.durationS) +
      ",\"settle\":" + String(s.cfg.settleMs) + ",\"session\":" + String(s.session) + ",\"elapsed\":" + String(s.elapsedS) +
      ",\"next\":" + String(s.nextS) + ",\"done\":" + String(s.done) + ",\"failed\":" + String(s.failed) +
      ",\"keys\":" + String((int)s.cfg.keys) + ",\"ab\":" + String((int)s.cfg.ab) + ",\"steps\":" + String(s.steps) + ",\"key\":" + String(s.key) + ",\"down\":" + String((int)s.down) +
      ",\"missed\":" + String(s.missed) + ",\"took\":" + String(s.tookS) + ",\"good\":[" + String(s.good[0]) + "," + String(s.good[1]) +
      "],\"bad\":[" + String(s.bad[0]) + "," + String(s.bad[1]) + "],\"rms\":[" + jnum(s.rms[0], 2) + "," + jnum(s.rms[1], 2) + "],\"peroct\":[" +
      jnum(s.perOct[0], 2) + "," + jnum(s.perOct[1], 2) + "],\"c4drift\":[" + jnum(s.refDrift[0], 2) + "," + jnum(s.refDrift[1], 2) +
      "],\"sd\":" + String((int)s.sd) + ",\"kb\":" + String(s.fileKb) + ",\"free\":" + String(s.freeMb10 / 10.0, 1) +
      ",\"planned\":" + String(octdrift::planned(s.cfg)) + ",\"step\":" + String(s.step) +
      ",\"temp\":" + jnum(s.climateOk ? s.tempC : NAN, 2) + ",\"rh\":" + jnum(s.climateOk ? s.rh : NAN, 1) +
      ",\"now\":[" + jnum(s.nowCt[0], 1) + "," + jnum(s.nowCt[1], 1) + "],\"note\":\"" + s.note + "\",\"sessions\":[";
  bool first = true;
  for (const octdrift::Session &x : octdrift::sessions()) j += (first ? "" : ",") + String(x.id), first = false;
  j += "],\"full\":[";  // which of them are 88-note tests
  first = true;
  for (const octdrift::Session &x : octdrift::sessions())
    if (x.keys) j += (first ? "" : ",") + String(x.id), first = false;
  j += "],\"valid\":[";  // and which are a thermal validation
  first = true;
  for (const octdrift::Session &x : octdrift::sessions())
    if (x.ab) j += (first ? "" : ",") + String(x.id), first = false;
  j += "],\"th\":" + thermalJson() + ",\"warm\":" + warmJson() + ",\"osc\":[";
  for (int o = 0; s.have && o < octdrift::OSCS; o++) {
    j += o ? ",{\"notes\":[" : "{\"notes\":[";
    for (int i = 0; i < octdrift::STEPS; i++) {  // [Hz, error, drift, tracking drift, jitter, valid]
      const octdrift::Point &p = s.last.step[i].osc[o];
      j += String(i ? ",[" : "[") + jnum(p.hz, 3) + "," + jnum(octdrift::errorCents(s.last, o, i), 2) + "," + jnum(s.drift[o][i], 2) + "," +
           jnum(s.tracking[o][i], 2) + "," + String(p.jitC100 / 100.0, 2) + "," + (p.valid() ? "1]" : "0]");
    }
    j += "],\"octaves\":[";
    for (int k = 0; k < octdrift::OCTAVES; k++) j += String(k ? "," : "") + jnum(octdrift::octaveError(s.last, o, k), 2);
    j += "],\"span\":" + jnum(octdrift::spanError(s.last, o), 2) + ",\"spandrift\":" + jnum(s.spanDrift[o], 2) + "}";
  }
  srv->send(200, "application/json", j + "]}");
}
static void setOct() {  // do=start (keys = 1: all 88, 2: thermal validation, interval = min, hours, settle = ms) | tune | stop | delete (session)
  const String what = srv->arg("do");
  const char *err = "";
  if (what == "start") {
    octdrift::Plan c = octdrift::Plan::standard(srv->arg("keys") == "1", srv->arg("keys") == "2");
    if (srv->hasArg("interval")) c.intervalS = lroundf(srv->arg("interval").toFloat() * 60);
    if (srv->hasArg("hours")) c.durationS = lroundf(srv->arg("hours").toFloat() * 3600);
    if (srv->hasArg("settle")) c.settleMs = srv->arg("settle").toInt();
    err = octdrift::start(c);
  } else if (what == "tune") {
    err = octdrift::tune();
  } else if (what == "stop") {
    octdrift::stop();
  } else if (what == "delete") {
    if (!octdrift::erase(strtoul(srv->arg("session").c_str(), nullptr, 10))) err = "That test is running, or it is gone already";
  } else {
    err = "do = start, tune, stop or delete";
  }
  if (*err) return srv->send(409, "text/plain", err);
  delay(60);  // the control task does it: then the answer shows it
  sendOct();
}
// The whole test as text, made line by line from the small file. summary=1: one line per oscillator per
// sweep. session=all: every test with six notes, session=allkeys: every one with 88. Works while a test runs.
// v3.59 the thermal validation as text: every measurement, or (sum) one line per oscillator per sweep. What
// happened in between (a restart, a sweep that was lost) has its own line in the summary.
static void abCsv(uint32_t id, bool sum, String &chunk) {
  struct Line {
    char s[abtest::CSV_LINE];
  };
  static Line &line = inPsram<Line>();
  static abtest::Head &h = inPsram<abtest::Head>();
  auto put = [&](int n) {
    chunk.concat(line.s, n);
    if (chunk.length() > 3000) srv->sendContent(chunk), chunk = "";
  };
  auto here = [] { return srv->client().connected(); };  // else the download was cancelled
  std::string cal;
  bool open = false, ended = false;  // open = a sweep began, and its result has not come yet
  uint32_t began = 0, beganId = 0;
  auto lost = [&] {
    if (open && sum && here()) put(abtest::markLine(line.s, sizeof line.s, id, began, beganId, "sweep_lost"));
    open = false;
  };
  octdrift::AbReader to;
  to.sweep = [&](const abtest::Sweep &w) {
    open = ended = false;
    if (!here()) return;
    if (cal.empty()) cal = thermal::idOf(h.setup.cal);
    for (int s = 0; s < (sum ? 1 : abtest::PLACES); s++)
      for (int o = 0; o < abtest::OSCS; o++)
        if (sum) put(abtest::summaryLine(line.s, sizeof line.s, h, w, o));
        else if (abtest::done(w.place[s])) put(abtest::rawLine(line.s, sizeof line.s, id, h.setup, cal, w.t, w.id, &w, s, w.place[s], o));
  };
  to.check = [&](const abtest::Check &c) {
    if (sum || !here()) return;
    if (cal.empty()) cal = thermal::idOf(h.setup.cal);
    for (int o = 0; o < abtest::OSCS; o++) put(abtest::rawLine(line.s, sizeof line.s, id, h.setup, cal, c.t, c.id, nullptr, 0, c.place, o));
  };
  to.mark = [&](const abtest::Mark &m) {
    if (m.kind == abtest::BEGAN) {
      lost();
      open = true, began = m.t, beganId = m.id;
      return;
    }
    lost();
    if (m.kind != abtest::RESTARTED) ended = true;
    if (sum && here())
      put(abtest::markLine(line.s, sizeof line.s, id, m.t, UINT32_MAX,
                           m.kind == abtest::RESTARTED ? "module_restarted" : m.kind == abtest::FINISHED ? "test_finished" : "test_stopped"));
  };
  octdrift::readAb(id, h, to);
  if (!sum || ended) return;
  const bool runs = octdrift::active() && octdrift::status().session == id;
  if (!runs) lost();
  put(abtest::markLine(line.s, sizeof line.s, id, time(nullptr), UINT32_MAX, runs ? "test_running" : "test_interrupted"));
}
static void octCsv() {
  const bool sum = srv->arg("summary") == "1", allSix = srv->arg("session") == "all", allAb = srv->arg("session") == "allab",
             allKeys = srv->arg("session") == "allkeys" || allAb;
  const auto list = octdrift::sessions();
  const uint32_t want = srv->hasArg("session") ? strtoul(srv->arg("session").c_str(), nullptr, 10) : list.empty() ? 0 : list.back().id;
  bool found = false, keys = allKeys, ab = allAb;
  auto wanted = [&](const octdrift::Session &x) { return allSix || allKeys ? x.keys == allKeys && x.ab == allAb : x.id == want; };
  for (const octdrift::Session &x : list)
    if (wanted(x)) found = true, keys = x.keys, ab = x.ab;
  if (!found) return srv->send(404, "text/plain", "no such drift test");
  char name[96], when[20] = "all";
  if (!allSix && !allKeys) {  // the local time it began
    const time_t t = want;
    struct tm g;
    localtime_r(&t, &g);
    strftime(when, sizeof when, "%Y%m%d_%H%M", &g);
  }
  if (ab) snprintf(name, sizeof name, "attachment; filename=\"thermal_validation_%s%s.csv\"", sum ? "summary_" : "", when);
  else snprintf(name, sizeof name, "attachment; filename=\"%s_%s_%s.csv\"", keys ? "full_keyboard" : "multioctave", sum ? "summary" : "drift", when);
  srv->sendHeader("Content-Disposition", name);
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "text/csv", "");
  String chunk;
  chunk.reserve(4096);
  if (ab) chunk = sum ? abtest::SUMMARY_HEAD : abtest::RAW_HEAD;
  else chunk = keys ? (sum ? keydrift::SUMMARY_HEAD : keydrift::RAW_HEAD) : sum ? octdrift::SUMMARY_HEAD : octdrift::RAW_HEAD;
  char line[400];
  auto put = [&](int n) {
    chunk.concat(line, n);
    if (chunk.length() > 3600) srv->sendContent(chunk), chunk = "";
  };
  static octdrift::Baseline &base = inPsram<octdrift::Baseline>();
  static keydrift::Baseline &keyBase = inPsram<keydrift::Baseline>();
  octdrift::FileHead h;
  for (const octdrift::Session &x : list) {
    if (!wanted(x)) continue;
    if (ab) {
      abCsv(x.id, sum, chunk);
      continue;
    }
    if (keys) {
      keyBase = keydrift::Baseline();
      uint32_t why;
      octdrift::readKeys(x.id, h, why, [&](const keydrift::Sweep &w) {
        if (!srv->client().connected()) return;  // the download was cancelled
        if (!sum) keyBase.add(w);
        for (int s = 0; s < (sum ? 1 : keydrift::STEPS); s++)
          for (int o = 0; o < keydrift::OSCS; o++)
            put(sum ? keydrift::summaryLine(line, sizeof line, x.id, w, o) : keydrift::rawLine(line, sizeof line, x.id, w, keyBase, s, o));
      });
      // Finished or cut off? As the last line of the summary, so a program can tell the difference
      if (sum) {
        const bool runs = octdrift::active() && octdrift::status().session == x.id;
        put(snprintf(line, sizeof line, "%lu,,,,,,,,,,,,,,,,,,,%s\n", (unsigned long)x.id,
                     why == 1 ? "test_finished" : why == 2 ? "test_stopped" : runs ? "test_running" : "test_interrupted"));
      }
      continue;
    }
    base = octdrift::Baseline();
    octdrift::read(x.id, h, [&](const octdrift::Sweep &w) {
      base.add(w);
      for (int s = 0; s < (sum ? 1 : octdrift::STEPS); s++)
        for (int o = 0; o < octdrift::OSCS; o++)
          put(sum ? octdrift::summaryLine(line, sizeof line, x.id, w, base, o) : octdrift::rawLine(line, sizeof line, x.id, w, base, s, o));
    });
  }
  if (chunk.length()) srv->sendContent(chunk);
  srv->sendContent("");
}

// The numbers behind the graphs (keydrift::graphLine). First line: 1 = all 88 keys, 0 = six notes.
// from = a sweep: only the newer ones, so a page that stays open gets little.
// A thermal validation has two sets: way=0 the raw notes, way=1 the compensated ones.
static void octGraph() {
  const uint32_t want = strtoul(srv->arg("session").c_str(), nullptr, 10);
  const int64_t from = srv->hasArg("from") ? srv->arg("from").toInt() : 0;
  bool found = false, keys = false, ab = false;
  for (const octdrift::Session &x : octdrift::sessions())
    if (x.id == want) found = true, keys = x.keys, ab = x.ab;
  if (!found) return srv->send(404, "text/plain", "no such drift test");
  srv->setContentLength(CONTENT_LENGTH_UNKNOWN);
  srv->send(200, "text/plain", "");
  struct Line {
    char s[keydrift::GRAPH_LINE];
  };
  static Line &line = inPsram<Line>();
  String chunk = keys ? "1\n" : "0\n";
  chunk.reserve(4096);
  auto put = [&](int n) {
    chunk.concat(line.s, n);
    if (chunk.length() > 3000) srv->sendContent(chunk), chunk = "";
  };
  auto sweep = [&](const auto &w) {
    if ((int64_t)w.id < from || !srv->client().connected()) return;
    for (int o = 0; o < keydrift::OSCS; o++) put(keydrift::graphLine(line.s, sizeof line.s, w, o));
  };
  octdrift::FileHead h;
  uint32_t why;
  if (ab) {
    static abtest::Head &head = inPsram<abtest::Head>();
    const int way = srv->arg("way") == "1" ? abtest::COMP : abtest::RAW;
    octdrift::AbReader to;
    to.sweep = [&](const abtest::Sweep &w) {
      if ((int64_t)w.id < from || w.flags & abtest::CUT || !srv->client().connected()) return;
      for (int o = 0; o < abtest::OSCS; o++) put(abtest::graphLine(line.s, sizeof line.s, w, o, way));
    };
    octdrift::readAb(want, head, to);
  } else if (keys) octdrift::readKeys(want, h, why, sweep);
  else octdrift::read(want, h, sweep);
  if (chunk.length()) srv->sendContent(chunk);
  srv->sendContent("");
}

static void presetLoad() {
  int i = srv->arg("i").toInt();
  if (i < 0 || i >= presets::COUNT) {
    srv->send(400, "text/plain", "no such preset");
    return;
  }
  applyPatchText(presets::LIST[i].text);
  active = presets::LIST[i].name;
  modified = true;  // a preset is not one of your saved patches until you save it
  remember();
  handleList();
}

static void handleLoad() {
  String name;
  if (!nameArg(name)) return;
  String text;
  if (!storage::read(pathOf(name), text)) {
    srv->send(404, "text/plain", "no patch called " + name);
    return;
  }
  applyPatchText(text);
  active = name;
  modified = false;
  remember();
  handleList();
}

static void handleNew() {
  patch::Settings &s = editCopy();
  resetPatchPart(s);
  templates::clear(s);  // v3.55: a new patch is empty, the default voice is a template now
  modengine::drumRecordCancel();
  ui_task::requestPatch(s);
  active = "";
  modified = true;
  remember();
  handleList();
}

// v3.55 [{"name":..,"about":..},...] the empty patch and the ready starts
static void templateList() {
  String j = "[";
  for (int i = 0; i < templates::COUNT; i++)
    j += String(i ? "," : "") + "{\"name\":\"" + templates::LIST[i].name + "\",\"about\":\"" + templates::LIST[i].about + "\"}";
  srv->send(200, "application/json", j + "]");
}

// ?t=<template>: take everything out of the live patch and start with that. The patch keeps its name.
static void startTemplate() {
  patch::Settings &s = editCopy();
  const std::string name = srv->arg("t").c_str();
  if (!templates::start(s, name)) return srv->send(404, "text/plain", "There is no template with that name");
  modengine::drumRecordCancel();
  ui_task::requestPatch(s);
  modified = true;
  if (srv->hasArg("brief")) return srv->send(200, "text/plain", "ok");  // the phone app reads the patch itself
  sendPatch();
}

static void handleDelete() {
  String name;
  if (!nameArg(name)) return;
  storage::remove(pathOf(name));
  stylesOld = true;
  if (name == active) {
    active = "";
    remember();
  }
  handleList();
}

// Download a file (patch or song) as text
static void sendFile(const String &path, const String &name) {
  String text;
  if (!storage::read(path, text)) {
    srv->send(404, "text/plain", "not found: " + name);
    return;
  }
  srv->sendHeader("Content-Disposition", "attachment; filename=\"" + name + ".txt\"");
  srv->send(200, "text/plain", text);
}

static void handleFile() {
  String name;
  if (nameArg(name)) sendFile(pathOf(name), name);
}

static void handleUpload() {
  String name;
  if (!nameArg(name)) return;
  String body = srv->arg("plain");
  static patch::Settings &test = inPsram<patch::Settings>();  // 2 KB: not on the stack
  if (patchio::fromText(test, body.c_str()) == 0) {  // not a single known setting: not a patch
    srv->send(400, "text/plain", "that doesn't look like a patch file");
    return;
  }
  if (!storage::write(pathOf(name), body)) {
    srv->send(500, "text/plain", "could not write the file");
    return;
  }
  stylesOld = true;
  handleList();
}

// ---- songs
static void songList() {
  const Song *cur = modengine::songs().current();
  String j = "{\"loaded\":\"" + songName + "\",\"steps\":" + String(cur ? cur->steps : 0) +
             ",\"voices\":" + String(cur ? cur->voices : 0) + ",\"sd\":" + (storage::onSd() ? "true" : "false") +
             ",\"list\":[";
  bool first = true;
  for (const auto &e : storage::list("/songs")) {
    j += String(first ? "" : ",") + "{\"name\":\"" + e.name + "\",\"bytes\":" + String(e.bytes) + "}";
    first = false;
  }
  srv->send(200, "application/json", j + "]}");
}

static void songUpload() {  // body = song text (the page converts the .mid file to it)
  String name;
  if (!nameArg(name)) return;
  String body = srv->arg("plain");
  static Song &test = inPsram<Song>();  // 4 KB: not on the web task's stack
  if (!test.fromText(body.c_str())) {
    srv->send(400, "text/plain", "that doesn't look like a song");
    return;
  }
  if (!storage::write(songPath(name), body)) {
    srv->send(500, "text/plain", "could not write the song (card or flash full?)");
    return;
  }
  if (srv->arg("load") == "1") loadSong(name);
  modified = true;  // the patch now plays another song
  songList();
}

static void songLoad() {
  String name;
  if (!nameArg(name)) return;
  if (!loadSong(name)) {
    srv->send(404, "text/plain", "no song called " + name);
    return;
  }
  modified = true;
  songList();
}

static void songDelete() {
  String name;
  if (!nameArg(name)) return;
  storage::remove(songPath(name));
  songList();  // a loaded song keeps playing from RAM
}

// The song in RAM, as text (the page draws it)
static void songNow() {
  const Song *cur = modengine::songs().current();
  srv->send(200, "text/plain", cur ? String(cur->toText().c_str()) : String(""));
}

using patchpage::PAGE;  // the page itself: include/patchpage.h

// ---------------------------------------------------------------- v3.20 patches from the panel
// The module's own Patches page and the Next / Previous patch buttons ask for a load here; the
// web task does it in loop(), the same way the page's Load button does (file read + apply).
static SemaphoreHandle_t qMtx;  // guards the request below and `active`
static int qKind = 0;           // 0 = nothing asked, 1 = preset, 2 = saved patch
static int qIndex = 0;
static int qStep = 0;           // Next / Previous asked for from the web page
static char qName[48] = "";
static char qSave[48] = "";    // v3.43: save under this name, "" = nothing asked
static volatile SaveState qSaveState = SaveState::None;

struct QLock {
  QLock() { xSemaphoreTake(qMtx, portMAX_DELAY); }
  ~QLock() { xSemaphoreGive(qMtx); }
};

// ---- the patch list (v3.22). As text it is one patch per line: "S:name" = a saved patch,
// "P:name" = a preset. Presets are remembered by name, so new presets in a later firmware
// don't shift the list. Guarded by qMtx: the ui task reads it, the web task changes it.
struct Slot {
  bool preset;
  String name;
};
static std::vector<Slot> setlist;
constexpr size_t SETLIST_MAX = 32;

static String setlistText() {  // call with the lock held
  String t;
  for (const auto &s : setlist) t += String(s.preset ? "P:" : "S:") + s.name + "\n";
  return t;
}

static void parseSetlist(const String &text) {  // call with the lock held
  setlist.clear();
  int at = 0;
  while (at < (int)text.length() && setlist.size() < SETLIST_MAX) {
    int nl = text.indexOf('\n', at);
    if (nl < 0) nl = text.length();
    String line = text.substring(at, nl);
    at = nl + 1;
    line.trim();
    if (line.length() < 3 || line[1] != ':' || (line[0] != 'S' && line[0] != 'P')) continue;
    Slot s{line[0] == 'P', line.substring(2)};
    bool twice = false;
    for (const auto &o : setlist) twice |= o.preset == s.preset && o.name == s.name;
    if (!twice) setlist.push_back(s);
  }
}

static void keepSetlist(const String &text) {  // to flash; without the lock (writing is slow)
  Preferences p;
  if (p.begin("app", false)) {
    p.putString("setlist", text);
    p.end();
  }
}

// v3.52 change one place of the list, for the phone app (it can't send the whole list in one line).
// remove = 1, or preset + name: this patch goes there. When it is in the list already the two change places.
static void editSetlist() {
  const int at = srv->arg("at").toInt();
  const Slot s{srv->arg("preset") == "1", srv->arg("name")};
  String text;
  bool bad = false;
  {
    QLock lk;
    const int n = setlist.size();
    int has = -1;
    for (int i = 0; i < n; i++)
      if (setlist[i].preset == s.preset && setlist[i].name == s.name) has = i;
    if (srv->arg("remove") == "1") {
      if (at >= 0 && at < n) setlist.erase(setlist.begin() + at);
    } else if (at < 0 || at > n || at >= (int)SETLIST_MAX || !s.name.length() || s.name.length() > 40 || s.name.indexOf('\n') >= 0) {
      bad = true;
    } else if (has >= 0) {
      if (at < n) std::swap(setlist[at], setlist[has]);
    } else if (at == n) {
      setlist.push_back(s);
    } else {
      setlist[at] = s;
    }
    text = setlistText();
  }
  if (bad) return srv->send(400, "text/plain", "That place doesn't exist");
  keepSetlist(text);
  srv->send(200, "text/plain", text);
}

// ---- v3.52 the rules that switch patches and banks (switcher.h). One line per rule; kept in flash
// (NVS "app"/"rules"), apart from the patches. Only the web task touches them.
static switcher::Rule rules[switcher::RULES];
static String rulesText() {
  String t;
  for (const auto &r : rules) t += String(switcher::toText(r).c_str()) + "\n";
  return t;
}
static void loadRules(const String &text) {
  int at = 0;
  for (auto &r : rules) {
    int nl = text.indexOf('\n', at);
    if (nl < 0) break;
    switcher::fromText(text.substring(at, nl).c_str(), r);
    at = nl + 1;
  }
  modengine::setRules(rules);
}
static void setRule() {  // i = 1..8, v = the rule as text
  const int i = srv->arg("i").toInt();
  if (i < 1 || i > switcher::RULES || !switcher::fromText(srv->arg("v").c_str(), rules[i - 1]))
    return srv->send(400, "text/plain", "That rule is not possible");
  modengine::setRules(rules);
  Preferences p;
  if (p.begin("app", false)) {
    p.putString("rules", rulesText());
    p.end();
  }
  srv->send(200, "text/plain", rulesText());
}

void toggleInList(bool preset, const std::string &name) {
  if (!qMtx) return;
  String text;
  {
    QLock lk;
    bool found = false;
    for (size_t i = 0; i < setlist.size(); i++)
      if (setlist[i].preset == preset && setlist[i].name == name.c_str()) {
        setlist.erase(setlist.begin() + i);
        found = true;
        break;
      }
    if (!found && setlist.size() < SETLIST_MAX) setlist.push_back({preset, name.c_str()});
    text = setlistText();
  }
  keepSetlist(text);
}

static void sendSetlist() {
  String text;
  {
    QLock lk;  // not while sending: the screen waits for this lock too, and WiFi can be slow
    text = setlistText();
  }
  srv->send(200, "text/plain", text);
}

static void handleSetlist() {  // body = the whole list, in the new order
  String text;
  {
    QLock lk;
    parseSetlist(srv->arg("plain"));
    text = setlistText();
  }
  keepSetlist(text);
  srv->send(200, "text/plain", text);
}

std::vector<Entry> entries() {
  std::vector<Entry> out;
  static std::vector<std::pair<std::string, std::string>> styles;  // name -> style, only the ones that have one
  const auto files = storage::list("/patches");
  if (stylesOld) {
    stylesOld = false;  // first: a save while we read makes it old again
    std::vector<std::pair<std::string, std::string>> now;
    for (const auto &e : files) {
      String text;
      if (!storage::read(pathOf(e.name), text)) continue;
      const String st = metaOf(text, "meta.style=");
      if (knownStyle(st)) now.push_back({e.name.c_str(), st.c_str()});
    }
    if (qMtx) {
      QLock lk;
      styles.swap(now);
    }
  }
  for (const auto &e : files) out.push_back({e.name.c_str(), "Saved", "", false, -1});
  for (int i = 0; i < presets::COUNT; i++)
    out.push_back({presets::LIST[i].name, presets::LIST[i].category, presets::LIST[i].style, true, i});
  if (qMtx) {
    QLock lk;
    for (auto &e : out)
      for (const auto &s : styles)
        if (!e.preset && s.first == e.name) e.style = s.second;
    for (auto &e : out)
      for (size_t k = 0; k < setlist.size(); k++)
        if (setlist[k].preset == e.preset && setlist[k].name == e.name.c_str()) e.slot = (int)k;
  }
  return out;
}

void requestLoad(bool preset, int index, const std::string &name) {
  if (!qMtx) return;
  QLock lk;
  qKind = preset ? 1 : 2;
  qIndex = index;
  strlcpy(qName, name.c_str(), sizeof(qName));
}

void requestSave(const std::string &name) {
  if (!qMtx) return;
  QLock lk;
  strlcpy(qSave, name.c_str(), sizeof(qSave));
  qSaveState = SaveState::Busy;
}
SaveState saveState() { return qSaveState; }

// Save asked for on the module. The category and style come from the patch that is playing.
static bool saveNow(const String &name) {
  String from, cat, style, old;
  {
    QLock lk;
    from = active;
  }
  if (storage::read(pathOf(from), old)) {
    cat = metaOf(old, "meta.category=");
    style = metaOf(old, "meta.style=");
  } else {
    for (const auto &p : presets::LIST)
      if (from == p.name) cat = p.category, style = p.style;
  }
  if (!store(name, cat, style)) {
    qSaveState = SaveState::Failed;
    return false;
  }
  {
    QLock lk;
    active = name;
    modified = false;
  }
  remember();
  qSaveState = SaveState::Done;
  return true;
}

std::string activeName() {
  if (!qMtx) return "";
  QLock lk;
  return std::string(active.c_str()) + (modified ? " *" : "");
}

static void loadEntry(bool preset, int index, const String &name) {
  if (preset) {
    if (index < 0 || index >= presets::COUNT) return;
    applyPatchText(presets::LIST[index].text);
    QLock lk;
    active = presets::LIST[index].name;
    modified = true;
  } else {
    String text;
    if (!storage::read(pathOf(name), text)) return;
    applyPatchText(text);
    QLock lk;
    active = name;
    modified = false;
  }
  remember();
}

void loop() {
  if (!qMtx) return;
  if (rememberMs && millis() - rememberMs > (voct::flashQuiet() ? 5000u : 3600000u)) rememberNow();  // not during a sample
  int kind, index;
  String name, saveAs;
  {
    QLock lk;
    kind = qKind;
    index = qIndex;
    name = qName;
    qKind = 0;
    saveAs = qSave;
    qSave[0] = 0;
  }
  if (saveAs.length()) saveNow(saveAs);  // before a load: save the patch you hear, not the next one
  if (kind) loadEntry(kind == 1, index, name);
  int step = modengine::takePatchStep();
  {
    QLock lk;
    step += qStep;
    qStep = 0;
  }
  const int go = modengine::takePatchGoto();
  if (!step && go < 0) return;
  std::vector<Entry> all = entries();
  // A patch list: only its patches, in its order (a deleted patch is simply not in `all`)
  std::vector<Entry> listed;
  int place = go;  // of patch `go` in listed. Not the same when a patch before it was deleted from the card
  for (size_t k = 0; k < SETLIST_MAX; k++)
    for (const auto &e : all)
      if (e.slot == (int)k) {
        if ((int)k == go) place = (int)listed.size();
        listed.push_back(e);
      }
  if (!listed.empty()) {
    if (go >= 0 && (place >= (int)listed.size() || listed[place].slot != go)) return;  // that place is empty
    all = listed;
  }
  int n = (int)all.size();
  if (!n) return;
  if (go >= 0) {  // v3.38 a MIDI program change or (v3.52) a rule: patch 1 of the list is program 1
    if (place < n) loadEntry(all[place].preset, all[place].index, all[place].name.c_str());
    return;
  }
  String cur;
  {
    QLock lk;
    cur = active;
  }
  int at = -1;
  for (int i = 0; i < n; i++)
    if (cur == all[i].name.c_str()) at = i;
  if (at < 0) at = step > 0 ? -1 : 0;
  int i = ((at + step) % n + n) % n;
  if (n == 1 && at == 0) return;  // the only one, and it already plays
  loadEntry(all[i].preset, all[i].index, all[i].name.c_str());
}

void begin(WebServer &server) {
  if (!qMtx) qMtx = xSemaphoreCreateMutex();
  srv = &server;
  Preferences p;
  if (p.begin("app", true)) {
    active = p.getString("pname", "");
    modified = p.getBool("pmod", false);
    parseSetlist(p.getString("setlist", ""));
    loadRules(p.getString("rules", ""));
    p.end();
  }
  server.on("/patch", [] { srv->send_P(200, "text/html", PAGE); });
  server.on("/api/patch", HTTP_GET, sendPatch);
  server.on("/api/patch", HTTP_POST, handleSet);
  server.on("/api/patch/choices", [] { srv->send(200, "application/json", patchio::choicesJson().c_str()); });
  server.on("/api/patches", handleList);
  server.on("/api/patches/save", HTTP_POST, handleSave);
  server.on("/api/patches/load", HTTP_POST, handleLoad);
  server.on("/api/patches/new", HTTP_POST, handleNew);
  server.on("/api/templates", HTTP_GET, templateList);
  server.on("/api/patch/start", HTTP_POST, startTemplate);
  server.on("/api/patches/delete", HTTP_POST, handleDelete);
  server.on("/api/patches/file", handleFile);
  server.on("/api/patches/upload", HTTP_POST, handleUpload);
  server.on("/api/presets", presetList);
  server.on("/api/styles", styleList);
  server.on("/api/monitor", HTTP_GET, sendMonitor);
  server.on("/api/monitor", HTTP_POST, setMonitor);
  server.on("/api/tuner", HTTP_GET, sendTuner);
  server.on("/api/tuner", HTTP_POST, setTuner);
  server.on("/api/octdrift", HTTP_GET, sendOct);
  server.on("/api/octdrift", HTTP_POST, setOct);
  server.on("/multioctave.csv", octCsv);
  server.on("/api/thermal", HTTP_GET, sendThermal);
  server.on("/api/thermal", HTTP_POST, setThermal);
  server.on("/api/warmup", HTTP_GET, sendWarm);
  server.on("/api/prepare", HTTP_POST, prepareOff);
  server.on("/api/warmup", HTTP_POST, setWarm);
  server.on("/warmup.csv", warmCsv);
  server.on("/temperature.csv", temperatureCsv);
  server.on("/api/models", HTTP_GET, sendModels);
  server.on("/api/models", HTTP_POST, setModels);
  server.on("/models.csv", modelsCsv);
  server.on("/api/capture", HTTP_GET, sendCapture);
  server.on("/capture.csv", captureCsv);
  server.on("/api/predict", HTTP_GET, sendPredict);
  server.on("/api/predict", HTTP_POST, setPredict);
  server.on("/predict.csv", predictCsv);
  server.on("/api/adaptive", HTTP_GET, sendAdaptive);
  server.on("/api/adaptive", HTTP_POST, setAdaptive);
  server.on("/adaptive.csv", adaptiveCsv);
  server.on("/adaptive_models.csv", plansCsv);
  server.on("/profile.txt", profileFile);
  server.on("/api/warm", HTTP_GET, sendWarmModels);
  server.on("/api/warm", HTTP_POST, setWarmModels);
  server.on("/warm.txt", warmFile);
  server.on("/thermal.csv", thermalCsv);
  server.on("/thermal_log.csv", thermalLog);
  server.on("/api/octdrift/graph", HTTP_GET, octGraph);
  server.on("/api/setlist", HTTP_GET, sendSetlist);
  server.on("/api/setlist", HTTP_POST, handleSetlist);
  server.on("/api/setlist/edit", HTTP_POST, editSetlist);
  server.on("/api/rules", HTTP_GET, [] { srv->send(200, "text/plain", rulesText()); });
  server.on("/api/rules", HTTP_POST, setRule);
  // v3.52 the tuning tools on the phone: open=1..5 (as requestTool), close=1, or line=<name> with d=-1/1 (nothing = push)
  server.on("/api/tool", HTTP_GET, [] { srv->send(200, "application/json", ui_task::toolJson().c_str()); });
  server.on("/api/tool", HTTP_POST, [] {
    const int open = srv->arg("open").toInt();
    if (open == 1 || open == 2)
      if (octdrift::active()) return srv->send(409, "text/plain", "The drift test has the V/oct jacks. Stop it first");
    if (open < 0 || open > 5) return srv->send(400, "text/plain", "open = 1..5");
    if (open) ui_task::requestTool(open);
    else if (srv->arg("close") == "1") ui_task::closeTool();
    else if (srv->hasArg("line")) ui_task::useTool(srv->arg("line").c_str(), srv->arg("d").toInt());
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/setlist/step", HTTP_POST, [] {  // the same as a Next (d=1) / Previous (d=-1) button
    int d = srv->arg("d").toInt();
    {
      QLock lk;
      qStep += d < 0 ? -1 : 1;
    }
    srv->send(200, "text/plain", "ok");  // loaded a moment later, by loop()
  });
  // v3.25 drum recording. POST = the Record button. GET = "state beat takes": state 0 = no, 1 = waits
  // for the downbeat, 2 = records; takes counts up when a new pattern is ready. Tiny on purpose.
  server.on("/api/calibrate", HTTP_POST, [] {  // v3.29: opens the page on the module's own screen
    if (octdrift::active() && srv->arg("monitor") != "1" && !srv->arg("octdrift").toInt())
      return srv->send(409, "text/plain", "The multi-octave drift test has the V/oct jacks");
    ui_task::requestTool(srv->arg("octdrift") == "6" ? 9 : srv->arg("octdrift") == "5" ? 8 : srv->arg("octdrift") == "4" ? 7 : srv->arg("octdrift") == "3" ? 6 : srv->arg("octdrift") == "2" ? 5 : srv->arg("octdrift") == "1" ? 4 : srv->arg("monitor") == "1" ? 3 : srv->arg("sweep") == "1" ? 2 : 1);
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/vco", HTTP_GET, [] {  // v3.30: the logfile of the last piano sweep, osc = 1 or 2. check=1: the one with correction
    const String n = String(srv->arg("osc") == "2" ? "2" : "1") + (srv->arg("check") == "1" ? "_check" : "");
    String text;
    if (!storage::read("/vco/osc" + n + ".csv", text))
      return srv->send(404, "text/plain", "no piano sweep of oscillator " + n + " yet");
    srv->sendHeader("Content-Disposition", "attachment; filename=\"vco" + n + "-sweep.csv\"");
    srv->send(200, "text/csv", text);
  });
  server.on("/api/run", HTTP_POST, [] {  // v3.29: on=0 stops the clock, on=1 starts it
    const uint8_t g = editCopy().gatein.run;
    if (g) return srv->send(409, "text/plain", "GATE " + String(g) + " is the Run input, so that gate decides");
    modengine::run(srv->arg("on") == "1");
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/drumrec", HTTP_POST, [] {
    modengine::drumRecord();
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/drumrec", HTTP_GET, [] {
    modengine::Live l = modengine::live();
    srv->send(200, "text/plain", String(l.rec) + " " + String(l.recBeat) + " " + String(modengine::drumTakes()) +
                                      " " + String(l.drumPat));
  });
  server.on("/api/drumpat", HTTP_POST, [] {  // v3.26: play pattern p = 1..8, from the next bar
    int p = srv->arg("p").toInt();
    if (p < 1 || p > patch::DRUM_PATTERNS) return srv->send(400, "text/plain", "p = 1..8");
    modengine::drumPattern(p - 1);
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/seqbank", HTTP_POST, [] {  // v3.28: sequencer s = 1, 2 plays bank b = 1..8, from the next bar
    int q = srv->arg("s").toInt(), b = srv->arg("b").toInt();
    if (q < 1 || q > 2 || b < 1 || b > patch::SEQ_BANKS) return srv->send(400, "text/plain", "s = 1..2, b = 1..8");
    modengine::sequencerBank(q - 1, b - 1);
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/mute", HTTP_POST, [] {  // the same as pressing that mute button
    int i = srv->arg("i").toInt();
    if (i < 1 || i > patch::NUM_OUT) return srv->send(400, "text/plain", "i = 1..8");
    modengine::toggleMute(i - 1);
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/presets/load", HTTP_POST, presetLoad);
  server.on("/api/songs", songList);
  server.on("/api/songs/upload", HTTP_POST, songUpload);
  server.on("/api/songs/load", HTTP_POST, songLoad);
  server.on("/api/songs/delete", HTTP_POST, songDelete);
  server.on("/api/songs/file", [] {
    String name;
    if (nameArg(name)) sendFile(songPath(name), name);
  });
  server.on("/api/song", songNow);
  // The song of the last session goes back into RAM
  Preferences q;
  String last;
  if (q.begin("app", true)) {
    last = q.getString("song", "");
    q.end();
  }
  if (last.length()) loadSong(last);
}

// ---------------------------------------------------------------- the page: include/patchpage.h

}  // namespace webpatch
