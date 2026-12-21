// webpatch.cpp - the "Sequencer" and "Patches" tabs of the web page, and their REST API.
//
//   GET  /patch                        the page (tabs: Sequencer, Outputs, Patches)
//   GET  /api/patch                    the live patch: {"name":..,"modified":..,"values":{"out1.mode":3,...}}
//   GET  /api/patch/choices            names for the drop-downs ({"out.mode":["Off","LFO",...],...})
//   POST /api/patch?out1.mode=3&seq.notes=36,48,...   change live settings (any number at once)
//   GET  /api/patches                  {"active":..,"modified":..,"list":[{"name":..,"bytes":..}]}
//   POST /api/patches/save?name=       store the live patch as /patches/<name>.txt
//   POST /api/patches/load?name=       load a stored patch (missing settings = defaults)
//   POST /api/patches/new              defaults (everything off), not stored until you save
//   POST /api/patches/delete?name=
//   GET  /api/patches/file?name=       the patch file (text, "name=value" per line) - download
//   POST /api/patches/upload?name=     body = a patch file - store it (e.g. from your PC)
//
// The files are plain text, so you can also keep and edit patches on your PC and send them back.
// The patch names live in the same LittleFS as the drift log, in their own folder: the log's
// clean-up only ever deletes files in /log.
#include "webpatch.h"

#include <LittleFS.h>
#include <Preferences.h>

#include "modengine.h"
#include "patchio.h"
#include "ui_task.h"

namespace webpatch {

static WebServer *srv;
static String active;          // name of the patch that was loaded / saved last ("" = none)
static bool modified = false;  // changed since then

static String pathOf(const String &name) { return "/patches/" + name + ".txt"; }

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
  String j = "{\"active\":\"" + active + "\",\"modified\":" + (modified ? "true" : "false") + ",\"list\":[";
  File dir = LittleFS.open("/patches");
  bool first = true;
  if (dir && dir.isDirectory()) {
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String n = f.name();  // "name.txt" (the folder is not part of it on ESP32 2.x)
      if (!n.endsWith(".txt")) continue;
      n = n.substring(0, n.length() - 4);
      j += String(first ? "" : ",") + "{\"name\":\"" + n + "\",\"bytes\":" + String((uint32_t)f.size()) + "}";
      first = false;
    }
  }
  srv->send(200, "application/json", j + "]}");
}

static void handleSave() {
  String name;
  if (!nameArg(name)) return;
  patch::Settings s = ui_task::settingsForEdit();
  LittleFS.mkdir("/patches");
  File f = LittleFS.open(pathOf(name), FILE_WRITE);
  if (!f) {
    srv->send(500, "text/plain", "could not write the file (flash full?)");
    return;
  }
  f.print("# SynthPatch patch - one setting per line, name=value. Missing lines = default.\n");
  f.print(patchio::toText(s).c_str());
  f.close();
  active = name;
  modified = false;
  remember();
  handleList();
}

static void handleLoad() {
  String name;
  if (!nameArg(name)) return;
  File f = LittleFS.open(pathOf(name), FILE_READ);
  if (!f) {
    srv->send(404, "text/plain", "no patch called " + name);
    return;
  }
  String text = f.readString();
  f.close();
  patch::Settings s = ui_task::settingsForEdit();  // keeps screen / WiFi / calibration
  patch::Settings d;                               // the patch part starts from defaults
  memcpy(s.out, d.out, sizeof(s.out));
  s.voct[0] = d.voct[0];
  s.voct[1] = d.voct[1];
  s.midi = d.midi;
  s.clock = d.clock;
  s.seq = d.seq;
  patchio::fromText(s, text.c_str());
  ui_task::requestPatch(s);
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
  ui_task::requestPatch(s);
  active = "";
  modified = true;
  remember();
  handleList();
}

static void handleDelete() {
  String name;
  if (!nameArg(name)) return;
  LittleFS.remove(pathOf(name));
  if (name == active) {
    active = "";
    remember();
  }
  handleList();
}

static void handleFile() {
  String name;
  if (!nameArg(name)) return;
  File f = LittleFS.open(pathOf(name), FILE_READ);
  if (!f) {
    srv->send(404, "text/plain", "no patch called " + name);
    return;
  }
  srv->sendHeader("Content-Disposition", "attachment; filename=\"" + name + ".txt\"");
  srv->streamFile(f, "text/plain");
  f.close();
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
  LittleFS.mkdir("/patches");
  File f = LittleFS.open(pathOf(name), FILE_WRITE);
  if (!f) {
    srv->send(500, "text/plain", "could not write the file");
    return;
  }
  f.print(body);
  f.close();
  handleList();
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
.hint{color:#888;font-size:12px}.bad{color:#e66}.ok{color:#6c6}
</style></head><body>
<header><h1>SynthPatch</h1>
<nav><a href="/">Drift log</a><a href="#seq" id="tseq">Sequencer</a><a href="#outs" id="touts">Outputs</a><a href="#patches" id="tpatches">Patches</a></nav>
<span class="hint" id="pname"></span></header>
<main>
<section id="seq">
 <h2>Sequencer</h2>
 <div class="row">Steps <select id="sSteps"></select> Step length <select id="sDiv"></select>
  Gate <input id="sGate" type="number" min="5" max="100">%
  &nbsp; Clock <select id="cSrc"></select> <input id="cBpm" type="number" min="20" max="300" step="0.5"> BPM</div>
 <div class="row">V/oct A <select id="vA"></select> V/oct B <select id="vB"></select>
  <span class="hint">Set one to "Sequencer" to hear it. An envelope with Gate = "Sequencer" fires on every step.</span></div>
 <div class="steps" id="steps"></div>
 <div class="row"><button onclick="shift(-1)">&#8592; shift</button><button onclick="shift(1)">shift &#8594;</button>
  <button onclick="transpose(-12)">-oct</button><button onclick="transpose(-1)">-1</button>
  <button onclick="transpose(1)">+1</button><button onclick="transpose(12)">+oct</button>
  <button onclick="randomize()">random (C minor)</button><button onclick="clearSeq()">all rests</button></div>
 <p class="hint" id="seqInfo"></p>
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
  <button onclick="newPatch()">New (all off)</button></div>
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
 $('cSrc').innerHTML=opts(C['clock.source']);bind('cSrc','clock.source');bind('cBpm','clock.bpm');
 $('vA').innerHTML=$('vB').innerHTML=opts(C['voct.a']);bind('vA','voct.a');bind('vB','voct.b');
 $('steps').innerHTML=V['seq.notes'].map((n,i)=>`<div class="step${i>=V['seq.steps']?' off':''}" id="st${i}"><span>${i+1}</span>
  <select onchange="setNote(${i},this.value)">${noteOpts}</select></div>`).join('');
 V['seq.notes'].forEach((n,i)=>$('st'+i).querySelector('select').value=n);
}
const sendNotes=ns=>setv('seq.notes',ns.join(',')).then(drawSeq);
function setNote(i,n){const ns=[...V['seq.notes']];ns[i]=+n;sendNotes(ns);}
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
async function load(n){await post('/api/patches/load?name='+encodeURIComponent(n));await reload();}
async function save(n){if(!n.trim())return alert('Give the patch a name');await post('/api/patches/save?name='+encodeURIComponent(n));await reload();}
async function del(n){if(confirm('Delete patch '+n+'?')){await post('/api/patches/delete?name='+encodeURIComponent(n));await reload();}}
async function newPatch(){if(confirm('Switch all outputs off and start a new patch? Save the current one first if you want to keep it.')){await post('/api/patches/new');await reload();}}
async function dlAll(){const l=await list();for(const p of l.list){const a=document.createElement('a');a.href='/api/patches/file?name='+encodeURIComponent(p.name);a.download=p.name+'.txt';a.click();await new Promise(r=>setTimeout(r,400));}}
$('up').onchange=async e=>{for(const f of e.target.files){const n=f.name.replace(/\.txt$/,'');const r=await fetch('/api/patches/upload?name='+encodeURIComponent(n),{method:'POST',headers:{'Content-Type':'text/plain'},body:await f.text()});if(!r.ok)alert(f.name+': '+await r.text());}e.target.value='';list();};
// ---- tabs
function tab(){const t=(location.hash||'#seq').slice(1);['seq','outs','patches'].forEach(s=>{$(s).style.display=s==t?'':'none';$('t'+s).classList.toggle('on',s==t);});}
async function reload(){await new Promise(r=>setTimeout(r,150));P=await (await fetch('/api/patch')).json();V=P.values;head();drawSeq();drawOuts();list();}
window.onhashchange=tab;
(async()=>{C=await (await fetch('/api/patch/choices')).json();tab();await reload();tick();setInterval(tick,500);})();
</script></body></html>)HTML";

}  // namespace webpatch
