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
//   GET  /api/presets, POST /api/presets/load?i=   built-in patches with wiring tips (presets.h)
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
#include "webpatch.h"

#include <Preferences.h>

#include "modengine.h"
#include "patchio.h"
#include "patchpage.h"
#include "presets.h"
#include "storage.h"
#include "ui_task.h"

namespace webpatch {

static WebServer *srv;
static String active;          // name of the patch that was loaded / saved last ("" = none)
static bool modified = false;  // changed since then

static String pathOf(const String &name) { return "/patches/" + name + ".txt"; }
static String songPath(const String &name) { return "/songs/" + name + ".txt"; }
static String songName;  // the song in RAM (sequencer source "Song"), "" = none

// Song file -> the spare buffer -> swap: the engine switches at its next tick (song.h).
static bool loadSong(const String &name) {
  String text;
  if (!storage::read(songPath(name), text)) return false;
  Song &sp = modengine::songs().spare();
  if (!sp.fromText(text.c_str())) return false;
  modengine::songs().publish();
  songName = name;
  Preferences p;
  if (p.begin("app", false)) {
    p.putString("song", songName);
    p.end();
  }
  return true;
}

static void remember() {  // the active name survives a reboot
  Preferences p;
  if (p.begin("app", false)) {
    p.putString("pname", active);
    p.putBool("pmod", modified);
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

static void sendPatch() {
  patch::Settings s = ui_task::settingsForEdit();
  String j = "{\"name\":\"" + active + "\",\"modified\":" + (modified ? "true" : "false") + ",\"values\":";
  j += patchio::toJson(s).c_str();
  srv->send(200, "application/json", j + "}");
}

static void handleSet() {
  patch::Settings s = ui_task::settingsForEdit();  // includes an edit that isn't applied yet
  String bad;
  for (int i = 0; i < srv->args(); i++) {
    if (srv->argName(i) == "plain") continue;  // the (empty) body
    if (!patchio::set(s, srv->argName(i).c_str(), srv->arg(i).c_str())) bad += " " + srv->argName(i);
  }
  ui_task::requestPatch(s);
  modified = true;
  if (bad.length()) {
    srv->send(400, "text/plain", "unknown setting or not a number:" + bad);
    return;
  }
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

static void handleSave() {
  String name;
  if (!nameArg(name)) return;
  patch::Settings s = ui_task::settingsForEdit();
  // The category: from the request, else the one the file already has (an "Overwrite")
  String cat = patchio::cleanName(srv->arg("cat").c_str()).c_str();
  if (!cat.length()) {
    String old;
    if (storage::read(pathOf(name), old)) {
      int at = old.indexOf("meta.category=");
      if (at >= 0) {
        int nl = old.indexOf('\n', at);
        cat = old.substring(at + 14, nl < 0 ? old.length() : nl);
        cat.trim();
      }
    }
  }
  String text = "# SynthPatch patch - one setting per line, name=value. Missing lines = default.\n";
  if (cat.length()) text += "meta.category=" + cat + "\n";  // only for the Patches tab, not a setting
  text += patchio::toText(s).c_str();
  if (songName.length()) text += "seq.song=" + songName + "\n";  // the song this patch plays
  if (!storage::write(pathOf(name), text)) {
    srv->send(500, "text/plain", "could not write the file (card or flash full?)");
    return;
  }
  active = name;
  modified = false;
  remember();
  handleList();
}

// A patch text -> the live settings (patch part from defaults first), + its song if it names one.
static void applyPatchText(const String &text) {
  patch::Settings s = ui_task::settingsForEdit();  // keeps screen / WiFi / calibration
  patch::Settings d;                               // the patch part starts from defaults
  memcpy(s.out, d.out, sizeof(s.out));
  s.voct[0] = d.voct[0];
  s.voct[1] = d.voct[1];
  s.midi = d.midi;
  s.clock = d.clock;
  s.seq = d.seq;
  s.play = d.play;
  memcpy(s.mods, d.mods, sizeof(s.mods));
  s.scale = d.scale;
  memcpy(s.port, d.port, sizeof(s.port));
  // A patch file (or preset) lists what it uses; everything else is OFF, not the default voice.
  for (auto &o : s.out) o.mode = patch::OutMode::Off;
  patchio::fromText(s, text.c_str());
  ui_task::requestPatch(s);
  int at = text.indexOf("seq.song=");  // the patch's song, if it has one
  if (at >= 0) {
    int nl = text.indexOf('\n', at);
    String sn = text.substring(at + 9, nl < 0 ? text.length() : nl);
    sn.trim();
    if (sn.length() && !loadSong(sn)) Serial.printf("patch: song %s not found\n", sn.c_str());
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
         "\",\"text\":\"" + esc(p.text) + "\",\"cat\":\"" + esc(presets::CATEGORY[i]) + "\"}";
  }
  srv->send(200, "application/json", j + "]");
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
  patch::Settings s = ui_task::settingsForEdit(), d;
  memcpy(s.out, d.out, sizeof(s.out));
  s.voct[0] = d.voct[0];
  s.voct[1] = d.voct[1];
  s.midi = d.midi;
  s.clock = d.clock;
  s.seq = d.seq;
  s.play = d.play;
  memcpy(s.mods, d.mods, sizeof(s.mods));
  s.scale = d.scale;
  memcpy(s.port, d.port, sizeof(s.port));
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
  patch::Settings test;
  if (patchio::fromText(test, body.c_str()) == 0) {  // not a single known setting: not a patch
    srv->send(400, "text/plain", "that doesn't look like a patch file");
    return;
  }
  if (!storage::write(pathOf(name), body)) {
    srv->send(500, "text/plain", "could not write the file");
    return;
  }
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
  static Song test;  // 4 KB: not on the web task's stack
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

void begin(WebServer &server) {
  srv = &server;
  Preferences p;
  if (p.begin("app", true)) {
    active = p.getString("pname", "");
    modified = p.getBool("pmod", false);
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
