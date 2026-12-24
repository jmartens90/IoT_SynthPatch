// webpatch.cpp - the "Sequencer" and "Patches" tabs of the web page, and their REST API.
//
//   GET  /patch                        the page (tabs: Sequencer, Song, Outputs, Patches)
//   GET  /api/patch                    the live patch: {"name":..,"modified":..,"values":{"out1.mode":3,...}}
//   GET  /api/patch/choices            names for the drop-downs ({"out.mode":["Off","LFO",...],...})
//   POST /api/patch?out1.mode=3&seq.notes=36,48,...   change live settings (any number at once)
//   GET  /api/patches                  {"active":..,"modified":..,"list":[{"name":..,"bytes":..}]}
//   POST /api/patches/save?name=       store the live patch as /patches/<name>.txt
//   POST /api/patches/load?name=       load a stored patch (missing settings = defaults)
//   GET  /api/presets  POST /api/presets/load?i=   built-in patches with wiring tips (presets.h)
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

#include <Preferences.h>

#include "modengine.h"
#include "patchio.h"
#include "patchpage.h"
#include "presets.h"
#include "storage.h"
#include "tuner.h"
#include "ui_task.h"
#include "voct.h"

namespace webpatch {

static WebServer *srv;
static String active;          // name of the patch that was loaded / saved last ("" = none)
static bool modified = false;  // changed since then

static String pathOf(const String &name) { return "/patches/" + name + ".txt"; }
static String songPath(const String &name) { return "/songs/" + name + ".txt"; }
static void remember();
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
  j += patchio::toJson(s).c_str();
  srv->send(200, "application/json", j + "}");
}

static void handleSet() {
  patch::Settings &s = editCopy();  // includes an edit that isn't applied yet
  String bad;
  for (int i = 0; i < srv->args(); i++) {
    if (srv->argName(i) == "plain" || srv->argName(i) == "brief") continue;  // the (empty) body, see below
    if (!patchio::set(s, srv->argName(i).c_str(), srv->arg(i).c_str())) bad += " " + srv->argName(i);
  }
  patch::mergeLfo(s);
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
    s.out[i].trigger = (uint8_t)i;  // a file that names no trigger means the gate jack above it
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
  modengine::drumRecordCancel();
  ui_task::requestPatch(s);
  active = "";
  modified = true;
  remember();
  handleList();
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
static void saveNow(const String &name) {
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
    return;
  }
  {
    QLock lk;
    active = name;
    modified = false;
  }
  remember();
  qSaveState = SaveState::Done;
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
  for (size_t k = 0; k < SETLIST_MAX; k++)
    for (const auto &e : all)
      if (e.slot == (int)k) listed.push_back(e);
  if (!listed.empty()) all = listed;
  int n = (int)all.size();
  if (!n) return;
  if (go >= 0) {  // v3.38 a MIDI program change: patch 1 of the list is program 1
    if (go < n) loadEntry(all[go].preset, all[go].index, all[go].name.c_str());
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
  server.on("/api/patches/delete", HTTP_POST, handleDelete);
  server.on("/api/patches/file", handleFile);
  server.on("/api/patches/upload", HTTP_POST, handleUpload);
  server.on("/api/presets", presetList);
  server.on("/api/styles", styleList);
  server.on("/api/monitor", HTTP_GET, sendMonitor);
  server.on("/api/monitor", HTTP_POST, setMonitor);
  server.on("/api/setlist", HTTP_GET, sendSetlist);
  server.on("/api/setlist", HTTP_POST, handleSetlist);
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
    ui_task::requestTool(srv->arg("monitor") == "1" ? 3 : srv->arg("sweep") == "1" ? 2 : 1);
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
