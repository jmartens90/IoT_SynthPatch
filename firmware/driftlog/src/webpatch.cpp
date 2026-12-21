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
  String text = "# SynthPatch patch - one setting per line, name=value. Missing lines = default.\n";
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
      for (; *t; t++) o += *t == '"' ? String("\\\"") : String(*t);
      return o;
    };
    const auto &p = presets::LIST[i];
    j += String(i ? "," : "") + "{\"name\":\"" + esc(p.name) + "\",\"about\":\"" + esc(p.about) +
         "\",\"wiring\":\"" + esc(p.wiring) + "\"}";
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

extern const char PAGE[];  // below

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

// ---------------------------------------------------------------- the page
// One page, three tabs. Every change is sent at once (POST /api/patch), so the module always
// plays what you see; "Save" then stores it under a name.
const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SynthPatch patches</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;background:#111;color:#ddd}
header{padding:10px 16px;background:#1b1b1b;border-bottom:1px solid #333;display:flex;gap:14px;align-items:center;flex-wrap:wrap}
h1{font-size:18px;margin:0}h2{font-size:15px;margin:18px 0 6px}
nav a{color:#aaa;text-decoration:none;padding:6px 10px;border-radius:4px}nav a.on{background:#2a2a2a;color:#fff}
main{padding:0 16px 30px;max-width:1100px}
.row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin:6px 0}
button,select,input{background:#222;color:#eee;border:1px solid #444;border-radius:4px;padding:5px 8px;font:inherit}
button:hover{background:#333}input{width:80px}
.steps{display:grid;grid-template-columns:repeat(8,1fr);gap:6px;margin:10px 0}
.step{background:#1d1d1d;border:1px solid #333;border-radius:6px;padding:6px;text-align:center}
.step.now{border-color:#6cf;box-shadow:0 0 0 1px #6cf}.step.off{opacity:.35}
.step select{width:100%}.step span{font-size:11px;color:#888}
.outs{display:grid;grid-template-columns:repeat(auto-fill,minmax(250px,1fr));gap:10px}
.out{background:#1a1a1a;border:1px solid #333;border-radius:6px;padding:8px 10px}
.out label{display:flex;justify-content:space-between;align-items:center;margin:3px 0;gap:6px}
.out h3{margin:0 0 6px;font-size:14px}
table{border-collapse:collapse}td{padding:4px 10px 4px 0}
.hint{color:#888;font-size:12px}
canvas{width:100%;background:#0b0b0b;border:1px solid #2a2a2a;border-radius:4px}.bad{color:#e66}.ok{color:#6c6}
</style></head><body>
<header><h1>SynthPatch</h1>
<nav><a href="/">Drift log</a><a href="#seq" id="tseq">Sequencer</a><a href="#song" id="tsong">Song</a><a href="#outs" id="touts">Outputs</a><a href="#patches" id="tpatches">Patches</a></nav>
<span class="hint" id="pname"></span></header>
<main>
<section id="seq">
 <h2>Sequencer</h2>
 <div class="row">Steps <select id="sSteps"></select> Step length <select id="sDiv"></select>
  Gate <input id="sGate" type="number" min="5" max="100">%
  &nbsp; Clock <select id="cSrc"></select> <input id="cBpm" type="number" min="20" max="300" step="0.5"> BPM</div>
 <div class="row">Play: <button onclick="tp(-12)">-oct</button><button onclick="tp(-1)">-1</button>
  <b id="tpNow" style="min-width:52px;text-align:center"></b><button onclick="tp(1)">+1</button><button onclick="tp(12)">+oct</button>
  <button onclick="setv('seq.transpose',0).then(drawSeq)">0</button>
  Direction <select id="sDir"></select> MIDI key transposes <select id="sKey"><option value="0">Off</option><option value="1">On (C4 = 0)</option></select>
  <span class="hint">live: changes the running sequence, the stored notes stay as they are</span></div>
 <div class="row">V/oct A <select id="vA"></select> V/oct B <select id="vB"></select>
  <span class="hint">Set one to "Sequencer" to hear it. An envelope with Gate = "Sequencer" fires on every step.</span></div>
 <div class="steps" id="steps"></div>
 <div class="row"><button onclick="shift(-1)">&#8592; shift</button><button onclick="shift(1)">shift &#8594;</button>
  <button onclick="transpose(-12)">-oct</button><button onclick="transpose(-1)">-1</button>
  <button onclick="transpose(1)">+1</button><button onclick="transpose(12)">+oct</button>
  <button onclick="randomize()">random (C minor)</button><button onclick="clearSeq()">all rests</button></div>
 <p class="hint" id="seqInfo"></p>
</section>
<section id="song">
 <h2>Song (long sequence)</h2>
 <div class="row">Sequencer plays <select id="sSrc"></select> Gate <input id="sGate2" type="number" min="5" max="100">%
  V/oct A <select id="vA2"></select> V/oct B <select id="vB2"></select></div>
 <p class="hint" id="songInfo"></p>
 <canvas id="roll" width="1060" height="220"></canvas>
 <h2>Import a MIDI file (.mid)</h2>
 <div class="row"><input type="file" id="midFile" accept=".mid,.midi" style="width:auto"></div>
 <div id="imp" style="display:none">
  <div class="row">Track <select id="iTrack"></select> Channel <select id="iCh"></select></div>
  <div class="row">Polyphony <select id="iPoly">
    <option value="high">mono: highest note</option><option value="low">mono: lowest note</option>
    <option value="last">mono: last played</option><option value="split">2 voices: highest on A, next on B</option>
    <option value="splitlow">2 voices: lowest on A, next on B</option></select>
   Grid <select id="iGrid"><option value="16">1/32</option><option value="14" selected>1/16</option><option value="15">1/16T</option>
    <option value="11">1/8</option><option value="13">1/8T</option></select>
   Start bar <input id="iStart" type="number" min="1" value="1"> Length <input id="iBars" type="number" min="1" max="128" value="64"> bars (4/4)
   Transpose <input id="iTr" type="number" value="0"> st</div>
  <div class="row">Name <input id="iName" style="width:180px"> <button onclick="sendSong()">Send to module and play</button>
   <span class="hint" id="impInfo"></span></div>
 </div>
 <h2>Songs on the module</h2>
 <table id="slist"></table>
</section>
<section id="outs">
 <h2>CV outputs</h2>
 <div class="outs" id="outList"></div>
 <h2>MIDI</h2>
 <div class="row">Channel <select id="mCh"></select> Voices <select id="mVoices"><option value="1">1 (mono)</option><option value="2">2 (poly)</option></select>
  0 V note <select id="mZero"></select> Bend <input id="mBend" type="number" min="0" max="24"> semitones
  Add drift corr. <select id="mDrift"><option value="0">No</option><option value="1">Yes</option></select></div>
</section>
<section id="patches">
 <h2>Patches on the module</h2>
 <p class="hint">A patch = all CV outputs and gates, V/oct functions, MIDI, clock and sequencer. Screen, WiFi and the VCO calibration are not part of it.</p>
 <table id="plist"></table>
 <div class="row" style="margin-top:12px"><input id="newName" placeholder="name" style="width:180px">
  <button onclick="save($('newName').value)">Save current as</button>
  <button onclick="newPatch()">New (default voice)</button></div>
 <h2>Presets</h2>
 <p class="hint">Ready-made patches, with a suggestion how to patch them. Load one, try it, then "Save current as" to keep your version.</p>
 <div id="presets"></div>
 <h2>Sync with this computer</h2>
 <div class="row"><button onclick="dlAll()">Download all patches</button>
  <label>Upload patch files <input type="file" id="up" multiple accept=".txt" style="width:auto"></label></div>
 <p class="hint">Patch files are plain text (one "name=value" per line), so you can edit them in any editor and upload them again.</p>
</section>
</main>
<script>
const $=id=>document.getElementById(id);
const NN=['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'],note=n=>NN[n%12]+(Math.floor(n/12)-1);
let V={},C={},P={},live={};
const opts=(list,start=0)=>list.map((t,i)=>`<option value="${i+start}">${t}</option>`).join('');
const noteOpts='<option value="0">rest</option>'+Array.from({length:96},(_,i)=>i+24).map(n=>`<option value="${n}">${note(n)}</option>`).join('');
async function send(q){const r=await fetch('/api/patch?'+q,{method:'POST'});if(!r.ok){alert(await r.text());return}P=await r.json();V=P.values;head();}
const setv=(k,v)=>send(encodeURIComponent(k)+'='+encodeURIComponent(v));
function head(){$('pname').innerHTML=P.name?`patch: <b>${P.name}</b>${P.modified?' <span class="bad">(changed, not saved)</span>':''}`:(P.modified?'<span class="bad">unsaved patch</span>':'');}
function bind(id,key){const e=$(id);e.value=V[key];e.onchange=()=>setv(key,e.value);}
// ---- sequencer
function drawSeq(){
 $('sSteps').innerHTML=opts(Array.from({length:16},(_,i)=>i+1),1);bind('sSteps','seq.steps');
 $('sDiv').innerHTML=opts(C['seq.div']);bind('sDiv','seq.div');bind('sGate','seq.gate');
 $('sDir').innerHTML=opts(C['seq.direction']);bind('sDir','seq.direction');bind('sKey','seq.keytranspose');
 const t=+V['seq.transpose'];$('tpNow').textContent=(t>0?'+':'')+t+' st';
 $('cSrc').innerHTML=opts(C['clock.source']);bind('cSrc','clock.source');bind('cBpm','clock.bpm');
 $('vA').innerHTML=$('vB').innerHTML=opts(C['voct.a']);bind('vA','voct.a');bind('vB','voct.b');
 $('steps').innerHTML=V['seq.notes'].map((n,i)=>`<div class="step${i>=V['seq.steps']?' off':''}" id="st${i}"><span>${i+1}</span>
  <select onchange="setNote(${i},this.value)">${noteOpts}</select></div>`).join('');
 V['seq.notes'].forEach((n,i)=>$('st'+i).querySelector('select').value=n);
}
const sendNotes=ns=>setv('seq.notes',ns.join(',')).then(drawSeq);
function setNote(i,n){const ns=[...V['seq.notes']];ns[i]=+n;sendNotes(ns);}
const tp=d=>setv('seq.transpose',Math.max(-24,Math.min(24,+V['seq.transpose']+d))).then(drawSeq);
function shift(d){const k=V['seq.steps'],ns=[...V['seq.notes']],a=ns.slice(0,k);for(let i=0;i<k;i++)ns[i]=a[(i-d+k)%k];sendNotes(ns);}
function transpose(d){sendNotes(V['seq.notes'].map(n=>n?Math.min(119,Math.max(24,n+d)):0));}
function randomize(){const sc=[0,2,3,5,7,8,10];sendNotes(V['seq.notes'].map(()=>Math.random()<.15?0:36+sc[Math.floor(Math.random()*7)]+12*Math.floor(Math.random()*2)));}
function clearSeq(){sendNotes(V['seq.notes'].map(()=>0));}
async function tick(){try{const s=await (await fetch('/api/status')).json();live=s.seq||{};
 document.querySelectorAll('.step').forEach((e,i)=>e.classList.toggle('now',live.running&&i==live.step));
 $('seqInfo').textContent=s.seq?`${s.seq.running?'running':'stopped'} - ${s.seq.bpm.toFixed(1)} BPM${s.seq.ext?' (MIDI clock)':''} - step ${s.seq.step+1}: ${s.seq.note?note(s.seq.note):'rest'}`:'';}catch(e){}}
// ---- outputs
const ENV=3,LFO=[1,2],TRIG=[2,3,4,5];
function drawOuts(){
 let h='';for(let i=1;i<=8;i++){const k=f=>`out${i}.${f}`,m=+V[k('mode')],row=(lab,f,inner)=>`<label>${lab}${inner}</label>`;
  const num=(lab,f,step,unit)=>row(lab,f,`<span><input type="number" step="${step}" value="${V[k(f)]}" onchange="setv('${k(f)}',this.value).then(drawOuts)"> ${unit}</span>`);
  const sel=(lab,f,list)=>row(lab,f,`<select onchange="setv('${k(f)}',this.value).then(drawOuts)">${opts(list).replace(`value="${V[k(f)]}"`,`value="${V[k(f)]}" selected`)}</select>`);
  h+=`<div class="out"><h3>CV ${i}</h3>`+sel('Mode','mode',C['out.mode']);
  if(TRIG.includes(m))h+=sel('Gate','gate',C['out.gate']);
  if(LFO.includes(m)){h+=sel('Shape','shape',C['out.shape'])+sel('Sync to clock','sync',['No','Yes']);
   h+=+V[k('sync')]?sel('Note length','div',C['out.div']):num('Rate','rate',0.01,'Hz');
   h+=num('Depth','depth',0.1,'V')+num('Offset','offset',0.1,'V');}
  if(m==ENV)h+=num('Attack','attack_ms',1,'ms')+num('Decay','decay_ms',1,'ms')+row('Sustain','sustain',`<span><input type="number" step="1" min="0" max="100" value="${Math.round(V[k('sustain')]*100)}" onchange="setv('${k('sustain')}',this.value/100)"> %</span>`)+num('Release','release_ms',1,'ms')+num('Peak','peak',0.1,'V');
  if(m==7)h+=num('Voltage','fixed',0.01,'V');
  if(m==8||(+V[k('gate')]==11&&TRIG.includes(m)))h+=sel('Note length','div',C['out.div']);
  h+='</div>';}
 $('outList').innerHTML=h;
 $('mCh').innerHTML='<option value="0">All</option>'+opts(Array.from({length:16},(_,i)=>i+1),1);bind('mCh','midi.channel');
 bind('mVoices','midi.voices');$('mZero').innerHTML=Array.from({length:128},(_,n)=>`<option value="${n}">${note(n)}</option>`).join('');
 bind('mZero','midi.zeronote');bind('mBend','midi.bend');bind('mDrift','midi.driftcorr');
}
// ---- patches
async function list(){const l=await (await fetch('/api/patches')).json();
 $('plist').innerHTML=l.list.length?l.list.map(p=>`<tr><td>${p.name===l.active?'<b>'+p.name+'</b>':p.name}</td>
  <td><button onclick="load('${p.name}')">Load</button></td><td><button onclick="save('${p.name}')">Overwrite</button></td>
  <td><a href="/api/patches/file?name=${encodeURIComponent(p.name)}"><button>Download</button></a></td>
  <td><button onclick="del('${p.name}')" class="bad">Delete</button></td></tr>`).join(''):'<tr><td class="hint">No patches yet: set things up, then "Save current as".</td></tr>';return l;}
const post=async u=>{const r=await fetch(u,{method:'POST'});if(!r.ok)alert(await r.text());}
async function presets(){const l=await (await fetch('/api/presets')).json();
 $('presets').innerHTML=l.map((p,i)=>`<div class="out" style="margin:8px 0"><h3>${p.name} <button onclick="preset(${i})">Load</button></h3><div>${p.about}</div><div class="hint" style="margin-top:4px"><b>Patch it:</b> ${p.wiring}</div></div>`).join('');}
async function preset(i){await post('/api/presets/load?i='+i);await reload();}
async function load(n){await post('/api/patches/load?name='+encodeURIComponent(n));await reload();}
async function save(n){if(!n.trim())return alert('Give the patch a name');await post('/api/patches/save?name='+encodeURIComponent(n));await reload();}
async function del(n){if(confirm('Delete patch '+n+'?')){await post('/api/patches/delete?name='+encodeURIComponent(n));await reload();}}
async function newPatch(){if(confirm('Start a new patch from the default voice (CV1/CV2 = envelopes of V/oct A/B, CV3/CV4 = LFOs)? Save the current one first if you want to keep it.')){await post('/api/patches/new');await reload();}}
async function dlAll(){const l=await list();for(const p of l.list){const a=document.createElement('a');a.href='/api/patches/file?name='+encodeURIComponent(p.name);a.download=p.name+'.txt';a.click();await new Promise(r=>setTimeout(r,400));}}
$('up').onchange=async e=>{for(const f of e.target.files){const n=f.name.replace(/\.txt$/,'');const r=await fetch('/api/patches/upload?name='+encodeURIComponent(n),{method:'POST',headers:{'Content-Type':'text/plain'},body:await f.text()});if(!r.ok)alert(f.name+': '+await r.text());}e.target.value='';list();};
// ---- song: MIDI file import (all done here in the browser, the module only gets the steps)
// A Standard MIDI File = a header (ticks per quarter note) + tracks of events with delta times.
function parseMidi(buf){const d=new DataView(buf);let p=0;
 const str=n=>{let s='';for(let i=0;i<n;i++)s+=String.fromCharCode(d.getUint8(p+i));p+=n;return s};
 if(str(4)!=='MThd')throw 'not a MIDI file';const hl=d.getUint32(p);p+=4;const nt=d.getUint16(p+2),ppq=d.getUint16(p+4);p+=hl;
 if(ppq&0x8000)throw 'SMPTE timing is not supported';
 const tracks=[];
 for(let t=0;t<nt&&p+8<=d.byteLength;t++){const id=str(4),len=d.getUint32(p);p+=4;const end=Math.min(p+len,d.byteLength);
  if(id!=='MTrk'){p=end;continue}
  let tick=0,rs=0,name='',notes=[],open={};
  const vlq=()=>{let v=0,b;do{b=d.getUint8(p++);v=v*128+(b&127)}while(b&128&&p<end);return v};
  while(p<end){tick+=vlq();let st=d.getUint8(p);
   if(st<0x80)st=rs;else{p++;if(st<0xF0)rs=st;}
   if(st===0xFF){const ty=d.getUint8(p++),l=vlq();if(ty===3)for(let i=0;i<l;i++)name+=String.fromCharCode(d.getUint8(p+i));p+=l;continue}
   if(st===0xF0||st===0xF7){p+=vlq();continue}
   const ty=st&0xF0,ch=st&15,a=d.getUint8(p++),b=(ty===0xC0||ty===0xD0)?0:d.getUint8(p++);
   if(ty===0x90&&b>0){(open[ch*128+a]=open[ch*128+a]||[]).push(notes.length);notes.push({n:a,ch,s:tick,e:-1})}
   else if(ty===0x80||(ty===0x90&&b===0)){const q=open[ch*128+a];if(q&&q.length)notes[q.shift()].e=tick}}
  notes.forEach(x=>{if(x.e<0)x.e=tick});tracks.push({name:name||('Track '+(t+1)),notes});p=end;}
 return {ppq,tracks};}
const SPB={16:8,14:4,15:6,11:2,13:3};  // steps per quarter note for each grid
let MID=null;
// Notes -> 1 or 2 voices of steps: 0 rest, n new note, 128+n held (tie)
function convert(){
 const t=+$('iTrack').value,ch=$('iCh').value,poly=$('iPoly').value,grid=+$('iGrid').value,spb=SPB[grid];
 const tps=MID.ppq/spb,start=(Math.max(1,+$('iStart').value)-1)*4*MID.ppq,tr=+$('iTr').value;
 let src=t<0?MID.tracks.flatMap(x=>x.notes):MID.tracks[t].notes;if(ch!=='all')src=src.filter(x=>x.ch==+ch);
 const maxSteps=Math.min(2048,Math.max(1,+$('iBars').value)*4*spb);
 const ev=[];let last=0;
 src.forEach((x,id)=>{const s=Math.round((x.s-start)/tps),e=Math.max(s+1,Math.round((x.e-start)/tps));
  if(e<=0||s>=maxSteps)return;const n=Math.min(127,Math.max(1,x.n+tr));ev.push({id,n,s:Math.max(0,s),e:Math.min(e,maxSteps),t:x.s});last=Math.max(last,Math.min(e,maxSteps));});
 const bar=4*spb,steps=Math.max(bar,Math.min(maxSteps,Math.ceil(last/bar)*bar));
 const two=poly.startsWith('split'),A=new Array(steps).fill(0),B=new Array(steps).fill(0),prev=[-1,-1];
 let poly2=0;
 for(let i=0;i<steps;i++){let act=ev.filter(x=>x.s<=i&&i<x.e);if(act.length>1)poly2++;
  if(poly==='high'||poly==='split')act.sort((a,b)=>b.n-a.n);else if(poly==='low'||poly==='splitlow')act.sort((a,b)=>a.n-b.n);else act.sort((a,b)=>b.t-a.t);
  [A,B].forEach((V,k)=>{const x=act[k];if(!x||(k&&!two)){V[i]=0;prev[k]=-1;return}
   V[i]=x.id===prev[k]?128+x.n:x.n;prev[k]=x.id;});}
 const txt='# SynthPatch song (from '+$('midFile').files[0].name+')\nsteps='+steps+'\ndiv='+grid+'\na='+A.join(',')+'\n'+(two?'b='+B.join(',')+'\n':'');
 $('impInfo').textContent=`${ev.length} notes, ${steps} steps (${steps/bar} bars), chords on ${poly2} steps`+(two?'':poly2?' (only one note of each chord kept)':'');
 drawRoll(steps,[A].concat(two?[B]:[]));return txt;}
function drawRoll(steps,voices){const c=$('roll'),g=c.getContext('2d');g.fillStyle='#0b0b0b';g.fillRect(0,0,c.width,c.height);
 const all=voices.flat().filter(x=>x).map(x=>x&127);if(!all.length)return;const lo=Math.min(...all)-1,hi=Math.max(...all)+1,w=c.width/steps,h=c.height/(hi-lo+1);
 const col=['#6cf','#f8c'];voices.forEach((V,k)=>{g.fillStyle=col[k];V.forEach((x,i)=>{if(!x)return;g.fillRect(i*w,(hi-(x&127))*h,Math.max(1,V[i+1]>128?w+0.5:w-1),Math.max(2,h-1));});});
 g.strokeStyle='#333';for(let i=0;i<steps;i+=16){g.beginPath();g.moveTo(i*w,0);g.lineTo(i*w,c.height);g.stroke();}}
function songFromText(t){const o={};t.split('\n').forEach(l=>{const i=l.indexOf('=');if(i>0&&l[0]!='#')o[l.slice(0,i)]=l.slice(i+1)});
 return {steps:+o.steps||0,voices:[o.a,o.b].filter(Boolean).map(s=>s.split(',').map(Number))};}
async function showSong(){const t=await (await fetch('/api/song')).text(),s=songFromText(t);if(s.steps)drawRoll(s.steps,s.voices);else drawRoll(1,[[0]]);}
$('midFile').onchange=async e=>{const f=e.target.files[0];if(!f)return;try{MID=parseMidi(await f.arrayBuffer());}catch(err){alert(err);return}
 $('iTrack').innerHTML='<option value="-1">all tracks</option>'+MID.tracks.map((t,i)=>`<option value="${i}">${t.name} (${t.notes.length} notes)</option>`).join('');
 const best=MID.tracks.reduce((b,t,i)=>t.notes.length>(b<0?0:MID.tracks[b].notes.length)?i:b,-1);$('iTrack').value=best;
 $('iCh').innerHTML='<option value="all">all</option>'+Array.from({length:16},(_,i)=>`<option value="${i}">${i+1}</option>`).join('');
 $('iName').value=f.name.replace(/\.midi?$/i,'').replace(/[^A-Za-z0-9 _-]/g,'').slice(0,24);$('imp').style.display='';convert();};
['iTrack','iCh','iPoly','iGrid','iStart','iBars','iTr'].forEach(id=>$(id).addEventListener('change',()=>MID&&convert()));
async function sendSong(){const n=$('iName').value.trim();if(!n)return alert('Give the song a name');const txt=convert();
 const r=await fetch('/api/songs/upload?load=1&name='+encodeURIComponent(n),{method:'POST',headers:{'Content-Type':'text/plain'},body:txt});
 if(!r.ok)return alert(await r.text());await setv('seq.source',1);songs();}
async function songs(){const l=await (await fetch('/api/songs')).json();
 $('songInfo').textContent=(l.loaded?`Loaded: ${l.loaded}, ${l.steps} steps, ${l.voices} voice${l.voices>1?'s':''}.`:'No song loaded.')+` Songs are stored on the ${l.sd?'SD card':'flash (no SD card found)'}.`;
 $('slist').innerHTML=l.list.length?l.list.map(s=>`<tr><td>${s.name===l.loaded?'<b>'+s.name+'</b>':s.name}</td><td class="hint">${(s.bytes/1024).toFixed(1)} KB</td>
  <td><button onclick="songLoad('${s.name}')">Load</button></td><td><a href="/api/songs/file?name=${encodeURIComponent(s.name)}"><button>Download</button></a></td>
  <td><button class="bad" onclick="songDel('${s.name}')">Delete</button></td></tr>`).join(''):'<tr><td class="hint">No songs yet: import a .mid file above.</td></tr>';showSong();}
async function songLoad(n){await post('/api/songs/load?name='+encodeURIComponent(n));await setv('seq.source',1);songs();}
async function songDel(n){if(confirm('Delete song '+n+'?')){await post('/api/songs/delete?name='+encodeURIComponent(n));songs();}}
function drawSongCtl(){$('sSrc').innerHTML=opts(C['seq.source']);bind('sSrc','seq.source');bind('sGate2','seq.gate');
 $('vA2').innerHTML=$('vB2').innerHTML=opts(C['voct.a']);bind('vA2','voct.a');bind('vB2','voct.b');}
// ---- tabs
function tab(){const t=(location.hash||'#seq').slice(1);['seq','song','outs','patches'].forEach(s=>{$(s).style.display=s==t?'':'none';$('t'+s).classList.toggle('on',s==t);});}
async function reload(){await new Promise(r=>setTimeout(r,150));P=await (await fetch('/api/patch')).json();V=P.values;head();drawSeq();drawSongCtl();drawOuts();list();songs();presets();}
window.onhashchange=tab;
(async()=>{C=await (await fetch('/api/patch/choices')).json();tab();await reload();tick();setInterval(tick,500);})();
</script></body></html>)HTML";

}  // namespace webpatch
