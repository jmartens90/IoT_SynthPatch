#include "web.h"

#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>

#include "datalog.h"
#include "freq.h"
#include "modengine.h"
#include "tuner.h"
#include "ui_task.h"
#include "voct.h"
#include "webpatch.h"
#include <esp_heap_caps.h>
#include <string>
extern std::string bootHeap;  // main.cpp: free RAM per start-up step

#include "webupdate.h"
#include "wifinet.h"

extern const char *FW_VERSION;  // main.cpp

namespace web {

static WebServer server(80);
static SemaphoreHandle_t mtx = nullptr;  // made in begin(), before the control task starts
static Env env{};

// ---- live ring: last 600 one-second readings
static constexpr int LIVE = 600;
struct Live {
  uint32_t t;
  float hz, err, corr;
};
static Live live[2][LIVE];
static int liveHead[2] = {0, 0}, liveCount[2] = {0, 0};

void pushLive(int ch, uint32_t t, float hz, float err, float corr) {
  if (!mtx) return;
  ch &= 1;
  xSemaphoreTake(mtx, portMAX_DELAY);
  live[ch][liveHead[ch]] = {t, hz, err, corr};
  liveHead[ch] = (liveHead[ch] + 1) % LIVE;
  if (liveCount[ch] < LIVE) liveCount[ch]++;
  xSemaphoreGive(mtx);
}

void setEnv(const Env &e) {
  if (!mtx) return;
  xSemaphoreTake(mtx, portMAX_DELAY);
  env = e;
  xSemaphoreGive(mtx);
}

Env getEnv() {
  if (!mtx) return Env{};
  xSemaphoreTake(mtx, portMAX_DELAY);
  Env e = env;
  xSemaphoreGive(mtx);
  return e;
}

static String num(float v, int dec) { return isfinite(v) ? String(v, dec) : String("null"); }

// ---------------------------------------------------------------- page
static const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SynthPatch drift log</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;background:#111;color:#ddd}
header{padding:10px 16px;background:#1b1b1b;border-bottom:1px solid #333}
h1{font-size:18px;margin:0}h2{font-size:15px;margin:18px 0 6px}h3{font-size:14px;margin:0 0 6px}
main{padding:0 16px 30px;max-width:1100px}
.cards{display:flex;flex-wrap:wrap;gap:8px;margin-top:8px}
.card{background:#1d1d1d;border:1px solid #333;border-radius:6px;padding:6px 10px;min-width:110px}
.card b{display:block;font-size:19px;color:#fff;font-weight:600}.card span{font-size:12px;color:#999}
.osc{border-left:4px solid var(--c);padding:8px 0 8px 12px;margin-top:14px}
.row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin:6px 0}
button,select,input{background:#222;color:#eee;border:1px solid #444;border-radius:4px;padding:5px 9px;font:inherit}
button:hover{background:#333}button.on{background:#2d5d2d;border-color:#4a4}
input{width:90px}a{color:#8cf}
canvas{width:100%;height:190px;background:#0b0b0b;border:1px solid #2a2a2a;border-radius:4px;display:block;margin-bottom:8px}
.hint{color:#888;font-size:12px}
.ok{color:#6c6}.bad{color:#e66}
</style></head><body>
<header><h1>SynthPatch drift log <span id="clock" class="hint"></span></h1>
<nav class="row"><a href="/patch#seq">Sequencer</a> &middot; <a href="/patch#outs">Outputs</a> &middot; <a href="/patch#patches">Patches</a></nav></header>
<main>
<div class="cards" id="common"></div>
<div id="oscs"></div>
<div class="row" style="margin-top:12px">
 SW3 (both V/oct outs) <select id="iBi" onchange="set('bipolar='+this.value)"><option value="0">0..10 V</option><option value="1">-5..+5 V</option></select>
</div>

<h2>Live, last 10 minutes</h2>
<canvas id="cLive"></canvas>

<h2>History</h2>
<div class="row" id="ranges"></div>
<canvas id="cHz0"></canvas>
<canvas id="cHz1"></canvas>
<canvas id="cCorr"></canvas>
<canvas id="cErr"></canvas>
<canvas id="cTemp"></canvas>
<canvas id="cRh"></canvas>
<canvas id="cScatter"></canvas>
<div class="hint" id="histInfo"></div>

<h2>Download / backup</h2>
<div class="row">
 <a href="/log.csv" download><button>Download everything (CSV)</button></a>
 <button onclick="dlRange()">Download shown range (CSV)</button>
</div>
<div class="row" id="days"></div>
<p class="hint">The log is in the ESP's flash (LittleFS) and survives firmware updates over USB or OTA.
Don't use "Upload Filesystem Image" or "Erase Flash", those wipe it. Download a backup now and then anyway.</p>
<div class="row"><button onclick="erase()" class="bad">Erase flash log</button></div>
</main>
<script>
const $=id=>document.getElementById(id);
const COL=['#6cf','#f8c'],NAME=['Osc 1: in L (J26)','Osc 2: in R (J28)'],SHORT=['osc 1','osc 2'];
let st={ch:[{},{}]},range=24*3600,hist=null;
const fmtT=t=>new Date(t*1000).toLocaleString([], {month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit'});
async function set(q){const r=await fetch('/api/set?'+q,{method:'POST'});if(!r.ok)alert(await r.text());status();}
function card(label,val,cls){return `<div class="card"><span>${label}</span><b class="${cls||''}">${val}</b></div>`}
$('oscs').innerHTML=[0,1].map(c=>`<div class="osc" style="--c:${COL[c]}"><h3 style="color:${COL[c]}">${NAME[c]}</h3>
<div class="cards" id="cards${c}"></div>
<div class="row">
 <button id="mHold${c}" onclick="set('ch=${c}&mode=hold')">Hold (correct)</button>
 <button id="mFree${c}" onclick="set('ch=${c}&mode=free')">Free (just log drift)</button>
 <button onclick="set('ch=${c}&lock=1')">Lock target to current frequency</button>
 <button onclick="if(confirm('Set correction back to 0 V?'))set('ch=${c}&resetcorr=1')">Reset correction</button>
</div><div class="row">
 Target <input id="iTarget${c}" type="number" step="0.001"> Hz <button onclick="set('ch=${c}&target='+iTarget${c}.value)">Set</button>
 &nbsp; Base <input id="iBase${c}" type="number" step="0.001"> V <button onclick="set('ch=${c}&base='+iBase${c}.value)">Set</button>
 &nbsp; Gain <input id="iGain${c}" type="number" step="0.05"> <button onclick="set('ch=${c}&gain='+iGain${c}.value)">Set</button>
 &nbsp; Max corr <input id="iMax${c}" type="number" step="0.05"> V <button onclick="set('ch=${c}&maxcorr='+iMax${c}.value)">Set</button>
</div></div>`).join('');
async function status(){
 st=await (await fetch('/api/status')).json();
 const f=(v,d)=>v==null?'-':v.toFixed(d);
 $('common').innerHTML=
  card('Temperature',st.sht?f(st.temp,2)+' &deg;C':'no SHT45',st.sht?'':'bad')+
  card('Humidity',st.sht?f(st.rh,1)+' %':'-')+
  card('Flash log',(st.fs_used/1048576).toFixed(2)+' / '+(st.fs_total/1048576).toFixed(2)+' MB')+
  card('Logging since',st.oldest?fmtT(st.oldest):'-')+
  card('SD copy',st.sd?'yes':'no card');
 st.ch.forEach((c,i)=>{
  $('cards'+i).innerHTML=
   card('Frequency',c.signal?f(c.hz,3)+' Hz':'no signal',c.signal?'':'bad')+
   card('Target',c.target>0?f(c.target,3)+' Hz':'not set')+
   card('Error',c.target>0&&c.signal?f(c.err,2)+' ct':'-',Math.abs(c.err)<1?'ok':'')+
   card('Correction',f(c.corr*1000,1)+' mV / '+f(c.corr*1200,1)+' ct',c.clamped?'bad':'')+
   card('V/oct out',f(c.out,4)+' V')+
   card('Mode',c.mode+(c.noresponse?' (stopped: pitch did not follow)':c.outofrange?' (paused: >100 ct)':''),c.mode=='hold'?'ok':'')+
   card('Signal',f(c.vpp,2)+' Vpp');
  $('mHold'+i).className=c.mode=='hold'?'on':'';$('mFree'+i).className=c.mode=='free'?'on':'';
  for(const[k,v]of[['iTarget',c.target],['iBase',c.base],['iGain',c.gain],['iMax',c.maxcorr]])
   if(document.activeElement!==$(k+i))$(k+i).value=v;
 });
 $('clock').textContent=st.time_ok?new Date(st.time*1000).toLocaleString():'(no NTP time yet: not logging)';
 $('iBi').value=st.bipolar?1:0;
}
// Minimal line chart: series=[{x:[...],v:[...],c:'#color',l:'label'}], x = unix seconds, null = gap
function chart(cv,series,unit,opt={}){
 const W=cv.clientWidth,H=cv.clientHeight,dpr=devicePixelRatio||1;cv.width=W*dpr;cv.height=H*dpr;
 const g=cv.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);
 const L=58,R=10,T=18,B=22;let lo=Infinity,hi=-Infinity,x0=Infinity,x1=-Infinity;
 for(const s of series){s.v.forEach((v,i)=>{if(v!=null){lo=Math.min(lo,v);hi=Math.max(hi,v);}});
  if(s.x.length){x0=Math.min(x0,s.x[0]);x1=Math.max(x1,s.x[s.x.length-1]);}}
 if(!isFinite(lo)){g.fillStyle='#666';g.font='12px system-ui';g.fillText('no data',L,H/2);return;}
 if(hi-lo<(opt.minSpan||1e-6)){const m=(hi+lo)/2,h=(opt.minSpan||1e-6)/2;lo=m-h;hi=m+h;}
 const pad=(hi-lo)*0.08;lo-=pad;hi+=pad;
 if(opt.xmin!=null)x0=opt.xmin;if(opt.xmax!=null)x1=opt.xmax;
 const X=t=>L+(t-x0)/((x1-x0)||1)*(W-L-R),Y=v=>T+(hi-v)/(hi-lo)*(H-T-B);
 g.font='11px system-ui';g.strokeStyle='#262626';g.fillStyle='#888';g.lineWidth=1;
 for(let i=0;i<=4;i++){const v=lo+(hi-lo)*i/4,y=Y(v);g.beginPath();g.moveTo(L,y);g.lineTo(W-R,y);g.stroke();
  g.fillText(v.toPrecision(Math.abs(v)>=100?6:4),2,y+4);}
 for(let i=0;i<=4;i++){const t=x0+(x1-x0)*i/4,xx=X(t);const s=opt.timeFmt?opt.timeFmt(t):fmtT(t);
  g.fillText(s,Math.min(Math.max(xx-g.measureText(s).width/2,L),W-R-g.measureText(s).width),H-6);}
 let lx=L+4;
 for(const s of series){g.strokeStyle=s.c;g.fillStyle=s.c;g.lineWidth=1.5;g.beginPath();let pen=false;
  s.v.forEach((v,i)=>{if(v==null){pen=false;return;}const px=X(s.x[i]),py=Y(v);pen?g.lineTo(px,py):g.moveTo(px,py);pen=true;});
  g.stroke();const lab=s.l+(unit?' ('+unit+')':'');g.fillText(lab,lx,12);lx+=g.measureText(lab).width+16;}
}
// drift vs temperature, one cloud + least-squares line per oscillator
function scatter(cv,sets){
 const W=cv.clientWidth,H=cv.clientHeight,dpr=devicePixelRatio||1;cv.width=W*dpr;cv.height=H*dpr;
 const g=cv.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);g.font='11px system-ui';
 const all=sets.flatMap(s=>s.p);
 if(all.length<2){g.fillStyle='#888';g.fillText('drift vs temperature: not enough data yet',58,H/2);return;}
 const L=58,R=10,T=18,B=22;
 let a=Math.min(...all.map(q=>q[0])),b=Math.max(...all.map(q=>q[0])),c=Math.min(...all.map(q=>q[1])),d=Math.max(...all.map(q=>q[1]));
 if(b-a<0.1){a-=0.05;b+=0.05;}if(d-c<0.1){c-=0.05;d+=0.05;}
 const X=v=>L+(v-a)/(b-a)*(W-L-R),Y=v=>T+(d-v)/(d-c)*(H-T-B);
 g.fillStyle='#888';
 for(let i=0;i<=4;i++){g.fillText((c+(d-c)*i/4).toFixed(1),2,Y(c+(d-c)*i/4)+4);g.fillText((a+(b-a)*i/4).toFixed(2)+'°',X(a+(b-a)*i/4)-12,H-6);}
 let lx=L+4;
 for(const s of sets){if(s.p.length<2)continue;
  g.fillStyle=s.c+'88';for(const[q,r]of s.p)g.fillRect(X(q)-1.5,Y(r)-1.5,3,3);
  const n=s.p.length,mx=s.p.reduce((t,q)=>t+q[0],0)/n,my=s.p.reduce((t,q)=>t+q[1],0)/n;
  const sxx=s.p.reduce((t,q)=>t+(q[0]-mx)**2,0),sxy=s.p.reduce((t,q)=>t+(q[0]-mx)*(q[1]-my),0),k=sxx?sxy/sxx:0;
  g.strokeStyle=s.c;g.lineWidth=1.5;g.beginPath();g.moveTo(X(a),Y(my+k*(a-mx)));g.lineTo(X(b),Y(my+k*(b-mx)));g.stroke();
  g.fillStyle=s.c;const lab=`${s.l} drift vs temperature: ${k.toFixed(2)} cents/°C`;g.fillText(lab,lx,12);lx+=g.measureText(lab).width+16;}
}
const cents=a=>a.map(v=>v==null?null:v*1200);
async function liveTick(){
 const d=await (await fetch('/api/live')).json(),o={minSpan:2,timeFmt:t=>new Date(t*1000).toLocaleTimeString()};
 chart($('cLive'),[0,1].flatMap(c=>[{x:d.ch[c].t,v:d.ch[c].err,c:COL[c],l:SHORT[c]+' error'},
  {x:d.ch[c].t,v:cents(d.ch[c].corr),c:COL[c]+'99',l:SHORT[c]+' correction'}]),'cents',o);
}
async function histLoad(){
 const now=st.time||Math.floor(Date.now()/1000),from=range?now-range:0;
 const h=hist=await (await fetch(`/api/hist?from=${from}&to=${now}&n=500`)).json(),o={xmin:h.from,xmax:h.to};
 [0,1].forEach(c=>chart($('cHz'+c),[{x:h.t,v:h.ch[c].hz,c:COL[c],l:SHORT[c]+' frequency'}],'Hz',{...o,minSpan:0.01}));
 chart($('cCorr'),[0,1].map(c=>({x:h.t,v:cents(h.ch[c].corr),c:COL[c],l:SHORT[c]+' correction'})),'cents',{...o,minSpan:2});
 chart($('cErr'),[0,1].map(c=>({x:h.t,v:h.ch[c].err,c:COL[c],l:SHORT[c]+' remaining error'})),'cents',{...o,minSpan:1});
 chart($('cTemp'),[{x:h.t,v:h.temp,c:'#f86',l:'temperature'}],'°C',{...o,minSpan:0.5});
 chart($('cRh'),[{x:h.t,v:h.rh,c:'#8d8',l:'humidity'}],'%RH',{...o,minSpan:2});
 // Drift = error minus correction, only from records where the oscillator sat still
 // (the ESP leaves out MOVING / out-of-range records, so playing doesn't count as drift).
 scatter($('cScatter'),[0,1].map(c=>({c:COL[c],l:SHORT[c],p:h.t.map((_,i)=>{const t=h.temp[i],d=h.ch[c].drift[i];
  if(t==null||d==null)return null;return [t,d];}).filter(Boolean)})));
 $('histInfo').textContent=`${h.records} records in range, ${h.t.length} points shown. Drift = error minus correction (in cents), so a positive value means the oscillator went sharp.`;
}
function dlRange(){const now=st.time||Math.floor(Date.now()/1000);location.href=`/log.csv?from=${range?now-range:0}&to=${now}`;}
async function days(){
 const d=await (await fetch('/api/days')).json();
 $('days').innerHTML='Per day: '+d.map(x=>{const s=String(x.day),t0=Date.UTC(+s.slice(0,4),+s.slice(4,6)-1,+s.slice(6))/1000;
  return `<a href="/log.csv?from=${t0}&to=${t0+86399}" download="drift_${s}.csv">${s}</a> <span class="hint">(${(x.bytes/1024).toFixed(0)} KB)</span>`}).join(' &middot; ');
}
async function erase(){if(!confirm('Delete the whole log on the ESP flash? Download a backup first.'))return;
 if(prompt('Type ERASE to confirm')!=='ERASE')return;await fetch('/api/erase?confirm=yes',{method:'POST'});days();histLoad();}
$('ranges').innerHTML=[['6 h',6*3600],['24 h',86400],['3 days',3*86400],['7 days',7*86400],['14 days',14*86400],['all',0]]
 .map(([l,s])=>`<button onclick="range=${s};histLoad()">${l}</button>`).join('');
(async()=>{await status();liveTick();histLoad();days();})();
setInterval(status,2000);setInterval(liveTick,2000);setInterval(histLoad,60000);setInterval(days,600000);
</script></body></html>)HTML";

// ---------------------------------------------------------------- handlers
static String chStatus(int ch, const Env &e) {
  auto s = tuner::tuners[ch].state();
  String j;
  j.reserve(320);
  j = "{\"hz\":" + num(s.lastHz, 4);
  j += ",\"signal\":" + String(s.signal ? "true" : "false");
  j += ",\"target\":" + num(s.targetHz, 4);
  j += ",\"err\":" + num(s.errCents, 3);
  j += ",\"corr\":" + num(s.mode == tuner::Mode::Hold ? s.corrV : 0.0f, 5);
  j += ",\"out\":" + num(s.outV, 5);
  j += ",\"base\":" + num(s.baseV, 4);
  j += ",\"gain\":" + num(s.gain, 3);
  j += ",\"maxcorr\":" + num(s.maxCorrV, 3);
  j += ",\"mode\":\"" + String(s.mode == tuner::Mode::Hold ? "hold" : s.mode == tuner::Mode::Quantize ? "quant" : "free") + "\"";
  j += ",\"clamped\":" + String(s.clamped ? "true" : "false");
  j += ",\"outofrange\":" + String(s.outOfRange ? "true" : "false");
  j += ",\"settled\":" + String(s.settled ? "true" : "false");
  j += ",\"offset_cents\":" + num(s.offsetV * 1200.0f, 2);
  j += ",\"stillfor\":" + String(s.stillFor);
  j += ",\"noresponse\":" + String(s.noResponse ? "true" : "false");
  j += ",\"response\":" + String(s.response, 2);
  j += ",\"vpp\":" + num(e.vpp[ch], 3);
  return j + "}";
}

static void handleStatus() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  Env e = env;
  xSemaphoreGive(mtx);
  time_t now = time(nullptr);
  String j;
  j.reserve(1100);
  j = "{\"ch\":[" + chStatus(0, e) + "," + chStatus(1, e) + "]";
  j += ",\"bipolar\":" + String(voct::bipolar() ? "true" : "false");
  j += ",\"swap\":" + String(voct::swapped() ? "true" : "false");  // true: input L pairs with V/oct B
  j += ",\"sht\":" + String(e.shtOk ? "true" : "false");
  j += ",\"temp\":" + num(e.shtOk ? e.tempC : NAN, 2);
  j += ",\"rh\":" + num(e.shtOk ? e.rh : NAN, 1);
  j += ",\"time\":" + String((uint32_t)now);
  j += ",\"time_ok\":" + String(now > 1700000000 ? "true" : "false");
  j += ",\"uptime\":" + String(millis() / 1000);
  j += ",\"fs_used\":" + String((uint32_t)datalog::fsUsed());
  j += ",\"fs_total\":" + String((uint32_t)datalog::fsTotal());
  j += ",\"oldest\":" + String(datalog::oldestTime());
  j += ",\"records\":" + String(datalog::recordCount());
  j += ",\"sd\":" + String(datalog::sdPresent() ? "true" : "false");
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"heap\":" + String((unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) + ",\"heap_min\":" + String((unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)) + ",\"wifi\":\"" + String(wifinet::diag().c_str()) + "\"" + ",\"boot_heap\":\"" + String(bootHeap.c_str()) + "\"";
  ui_task::Info si = ui_task::info();
  j += ",\"fw\":\"" + String(FW_VERSION) + "\"";
  {  // MIDI input check: bytes = anything at all, msgs = notes etc. on our channel
    modengine::Live ml = modengine::live();
    j += ",\"midi\":{\"bytes\":" + String(ml.midiBytes) + ",\"msgs\":" + String(ml.midiMessages) +
         ",\"last_ch\":" + String(ml.midiLastCh) + ",\"cc\":" + String(ml.lastCc) +
         ",\"cc_val\":" + String(ml.lastCcVal) +
         ",\"age_ms\":" + (ml.midiBytes ? String(ml.midiAgeMs) : String("null")) + "}";
    // Engine timing: is anything holding up the 1 kHz engine (sequencer "hangs")?
    j += ",\"engine\":{\"tick_us\":" + String(ml.tickUs) + ",\"gap_us\":" + String(ml.gapUs) +
         ",\"late\":" + String(ml.lateTicks) + "}";
    // Sequencer / clock, for the step highlight on the Sequencer tab
    j += ",\"seq\":{\"running\":" + String(ml.clockRunning ? "true" : "false") + ",\"step\":" + String(ml.seqStep) +
         ",\"note\":" + String(ml.seqNote) + ",\"bpm\":" + String(ml.bpm, 2) +
         ",\"ext\":" + String(ml.clockExt ? "true" : "false") + "}";
    // Every CV jack's voltage and trigger now: the LEDs and meters on the /patch page
    j += ",\"cv\":[";
    for (int i = 0; i < patch::NUM_OUT; i++) j += (i ? "," : "") + String(ml.cv[i], 2);
    j += "],\"trig\":" + String(ml.trig) + ",\"gates\":" + String(ml.panel.gates) + ",\"mutes\":" + String(ml.mutes) + ",\"eor\":" + String(ml.eor) + ",\"eoc\":" + String(ml.eoc);
  }
  j += ",\"screen\":{\"task\":" + String(si.started ? "true" : "false") + ",\"canvas\":" +
       String(si.canvasOk ? "true" : "false") + ",\"on\":" + String(si.on ? "true" : "false") +
       ",\"frames\":" + String(si.frames) + ",\"strips\":" + String(si.strips) +
       ",\"psram_kb\":" + String(si.psramKB) + "}";
  j += "}";
  server.send(200, "application/json", j);
}

// v3.15.9: streamed in small pieces. Before, each channel was built as three ~17 KB Strings and
// then joined into one more (~35 KB of internal RAM at once, the same RAM WiFi uses). On a module
// with less RAM free since 3.10 that left the WiFi driver without receive buffers: one request
// to /api/live made the module unreachable until a restart. Now at most ~1.5 KB is in use.
static void handleLive() {
  static Live copy[LIVE];  // 600 x 16 bytes, static: not on the stack, never allocated
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  char buf[1400];
  size_t len = 0;
  auto flush = [&] {
    if (len) server.sendContent(buf, len);
    len = 0;
  };
  auto put = [&](const char *txt) {
    size_t l = strlen(txt);
    if (len + l > sizeof(buf)) flush();
    memcpy(buf + len, txt, l);
    len += l;
  };
  put("{\"ch\":[");
  for (int ch = 0; ch < 2; ch++) {
    xSemaphoreTake(mtx, portMAX_DELAY);
    int n = liveCount[ch], start = (liveHead[ch] - liveCount[ch] + LIVE) % LIVE;
    for (int i = 0; i < n; i++) copy[i] = live[ch][(start + i) % LIVE];
    xSemaphoreGive(mtx);
    put(ch ? ",{\"t\":[" : "{\"t\":[");
    char v[24];
    for (int i = 0; i < n; i++) {  // the three arrays one after the other, same order as before
      snprintf(v, sizeof(v), "%s%lu", i ? "," : "", (unsigned long)copy[i].t);
      put(v);
    }
    put("],\"err\":[");
    for (int i = 0; i < n; i++) {
      if (copy[i].hz > 0) snprintf(v, sizeof(v), "%s%.3f", i ? "," : "", copy[i].err);
      else snprintf(v, sizeof(v), "%snull", i ? "," : "");
      put(v);
    }
    put("],\"corr\":[");
    for (int i = 0; i < n; i++) {
      snprintf(v, sizeof(v), "%s%.5f", i ? "," : "", copy[i].corr);
      put(v);
    }
    put("]}");
  }
  put("]}");
  flush();
  server.sendContent("");  // end of the chunked answer
}

static void handleHist() {
  uint32_t now = time(nullptr);
  uint32_t to = server.hasArg("to") ? server.arg("to").toInt() : now;
  uint32_t from = server.hasArg("from") ? server.arg("from").toInt() : 0;
  int n = constrain(server.hasArg("n") ? server.arg("n").toInt() : 500, 10, 1000);
  if (from < datalog::oldestTime()) from = datalog::oldestTime();
  if (to <= from) to = from + 1;
  struct Bin {
    uint32_t cnt, cntT, cntHz[2];
    double hz[2];  // ~260 Hz x 2000 records: float would lose the last digits
    float err[2], corr[2];
    float temp, rh;
    // Drift for the drift-vs-temperature chart: only records where the oscillator sat
    // still (not MOVING, not OUTRANGE), so playing or retuning doesn't count as drift.
    uint32_t cntDrift[2];
    float drift[2];
  };
  Bin *bins = (Bin *)calloc(n, sizeof(Bin));
  if (!bins) {
    server.send(500, "text/plain", "out of memory");
    return;
  }
  uint32_t records = 0;
  double span = (double)(to - from);
  datalog::forEach(from, to, [&](const datalog::Record &r) {
    int i = min(n - 1, (int)((r.t - from) / span * n));
    Bin &b = bins[i];
    b.cnt++;
    records++;
    for (int c = 0; c < 2; c++) {
      b.corr[c] += r.ch[c].corr10k / 10000.0f;
      if (r.ch[c].hz > 0) {
        b.cntHz[c]++;
        b.hz[c] += r.ch[c].hz;
        b.err[c] += r.ch[c].errC100 / 100.0f;
        if (!(r.ch[c].flags & (datalog::flag::MOVING | datalog::flag::OUTRANGE))) {
          b.cntDrift[c]++;
          b.drift[c] += r.ch[c].errC100 / 100.0f - r.ch[c].corr10k / 10000.0f * 1200.0f;
        }
      }
    }
    if (r.tempC100 != INT16_MIN) {
      b.cntT++;
      b.temp += r.tempC100 / 100.0f;
      b.rh += r.rhC100 / 100.0f;
    }
  });
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent("{\"from\":" + String(from) + ",\"to\":" + String(to) + ",\"records\":" + String(records));
  // Field f: 0 t, 1 temp, 2 rh, then per channel c: 3+4c hz, 4+4c err, 5+4c corr, 6+4c drift
  auto field = [&](int f, const char *name) {
    String out = String(name) + "[";
    bool first = true;
    for (int i = 0; i < n; i++) {
      const Bin &b = bins[i];
      if (!b.cnt) continue;
      if (!first) out += ",";
      first = false;
      int c = f >= 3 ? (f - 3) / 4 : 0;
      switch (f >= 3 ? 3 + (f - 3) % 4 : f) {
        case 0: out += String((uint32_t)(from + (i + 0.5) * span / n)); break;
        case 1: out += b.cntT ? String(b.temp / b.cntT, 2) : "null"; break;
        case 2: out += b.cntT ? String(b.rh / b.cntT, 2) : "null"; break;
        case 3: out += b.cntHz[c] ? String(b.hz[c] / b.cntHz[c], 4) : "null"; break;
        case 4: out += b.cntHz[c] ? String(b.err[c] / b.cntHz[c], 3) : "null"; break;
        case 5: out += String(b.corr[c] / b.cnt, 5); break;
        case 6: out += b.cntDrift[c] ? String(b.drift[c] / b.cntDrift[c], 3) : "null"; break;
      }
      if (out.length() > 1400) {
        server.sendContent(out);
        out = "";
      }
    }
    server.sendContent(out + "]");
  };
  field(0, ",\"t\":");
  field(1, ",\"temp\":");
  field(2, ",\"rh\":");
  for (int c = 0; c < 2; c++) {
    server.sendContent(c ? "},{" : ",\"ch\":[{");
    field(3 + 4 * c, "\"hz\":");
    field(4 + 4 * c, ",\"err\":");
    field(5 + 4 * c, ",\"corr\":");
    field(6 + 4 * c, ",\"drift\":");
  }
  server.sendContent("}]}");
  server.sendContent("");
  free(bins);
}

static void handleCsv() {
  uint32_t from = server.hasArg("from") ? server.arg("from").toInt() : 0;
  uint32_t to = server.hasArg("to") ? server.arg("to").toInt() : 0xFFFFFFFF;
  char fname[64];
  time_t t = time(nullptr);
  struct tm tm;
  gmtime_r(&t, &tm);
  strftime(fname, sizeof fname, "attachment; filename=\"driftlog_%Y%m%d_%H%M.csv\"", &tm);
  server.sendHeader("Content-Disposition", fname);
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/csv", "");
  String head = "unix_time,utc,temp_c,rh_pct";
  for (int c = 1; c <= 2; c++) {
    String p = ",osc" + String(c) + "_";
    for (const char *k : {"freq_hz", "error_cents", "jitter_cents", "correction_v", "correction_cents", "vpp", "flags"})
      head += p + k;
  }
  server.sendContent(head + "\n");
  String chunk;
  chunk.reserve(4096);
  datalog::forEach(from, to, [&](const datalog::Record &r) {
    char line[320], ts[24];
    time_t tt = r.t;
    struct tm g;
    gmtime_r(&tt, &g);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &g);
    char temp[12] = "", rh[12] = "";
    if (r.tempC100 != INT16_MIN) {
      snprintf(temp, sizeof temp, "%.2f", r.tempC100 / 100.0);
      snprintf(rh, sizeof rh, "%.2f", r.rhC100 / 100.0);
    }
    int len = snprintf(line, sizeof line, "%u,%s,%s,%s", (unsigned)r.t, ts, temp, rh);
    for (int c = 0; c < 2; c++) {
      const datalog::Channel &k = r.ch[c];
      float corr = k.corr10k / 10000.0f;
      len += snprintf(line + len, sizeof line - len, ",%.4f,%.2f,%.2f,%.4f,%.2f,%.2f,%u", k.hz, k.errC100 / 100.0,
                      k.jitC100 / 100.0, corr, corr * 1200, k.vpp20 / 20.0, k.flags);
    }
    chunk += line;
    chunk += '\n';
    if (chunk.length() > 3800) {
      server.sendContent(chunk);
      chunk = "";
    }
  });
  if (chunk.length()) server.sendContent(chunk);
  server.sendContent("");
}

static void handleDays() {
  String j = "[";
  datalog::listDays([&](uint32_t day, size_t bytes) {
    if (j.length() > 1) j += ",";
    j += "{\"day\":" + String(day) + ",\"bytes\":" + String((uint32_t)bytes) + "}";
  });
  server.send(200, "application/json", j + "]");
}

static void handleSet() {
  auto has = [](const char *k) { return server.hasArg(k); };
  auto f = [](const char *k) { return server.arg(k).toFloat(); };
  if (has("bipolar")) tuner::setBipolar(server.arg("bipolar") == "1");
  if (has("ch")) {
    int ch = server.arg("ch").toInt();
    if (ch < 0 || ch > 1) {
      server.send(400, "text/plain", "ch must be 0 or 1");
      return;
    }
    tuner::Tuner &t = tuner::tuners[ch];
    if (has("mode")) {
      String m = server.arg("mode");
      t.setMode(m == "free" ? tuner::Mode::Free : m == "quant" ? tuner::Mode::Quantize : tuner::Mode::Hold);
    }
    if (has("target")) t.setTarget(f("target"));
    if (has("base")) t.setBase(f("base"));
    if (has("gain")) t.setGain(f("gain"));
    if (has("maxcorr")) t.setMaxCorr(f("maxcorr"));
    if (has("resetcorr")) t.resetCorrection();
    if (has("lock") && !t.lockNow()) {
      server.send(409, "text/plain", "no valid signal on that input to lock to");
      return;
    }
  }
  server.send(200, "text/plain", "ok");
}

static void handleErase() {
  if (server.arg("confirm") != "yes") {
    server.send(400, "text/plain", "add confirm=yes");
    return;
  }
  datalog::eraseAll();
  server.send(200, "text/plain", "erased");
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  MDNS.begin("synthpatch");
  MDNS.addService("http", "tcp", 80);
  server.on("/", [] { server.send_P(200, "text/html", PAGE); });
  server.on("/api/status", handleStatus);
  server.on("/api/live", handleLive);
  server.on("/api/hist", handleHist);
  server.on("/api/days", handleDays);
  server.on("/log.csv", handleCsv);
  server.on("/api/set", HTTP_POST, handleSet);
  server.on("/api/erase", HTTP_POST, handleErase);
  webpatch::begin(server);
  wifinet::addRoutes(server);  // /wifi: saved networks, scan, add
  // Screen wiring test: open http://<ip>/api/screentest in a browser, the screen flashes R/G/B/W
  server.on("/api/screentest", [] {
    ui_task::testPattern();
    server.send(200, "text/plain", "screen test started: red, green, blue, white, black");
  });
  webupdate::addRoutes(server, [] { datalog::flush(); });  // /update: firmware in the browser
  server.begin();
}

// v3.15.8 diagnostics: how long one handleClient() took at most (one request = one call), and
// which address that was, plus the last address asked for. Shown on Menu > WiFi.
static volatile uint32_t maxHandlerMs = 0;
static char maxUri[24] = "-", lastUri[24] = "-";
void loop() {
  uint32_t t = millis();
  server.handleClient();
  uint32_t d = millis() - t;
  if (d >= 2) {  // a request was handled (an idle call takes ~0 ms)
    strlcpy(lastUri, server.uri().c_str(), sizeof(lastUri));
    if (d > maxHandlerMs) {
      maxHandlerMs = d;
      strlcpy(maxUri, lastUri, sizeof(maxUri));
    }
  }
}
std::string handlerInfo() {
  char b[72];
  snprintf(b, sizeof(b), "web max %ums %s last %s", (unsigned)maxHandlerMs, maxUri, lastUri);
  return b;
}

void restartMdns() {
  MDNS.end();
  MDNS.begin("synthpatch");
  MDNS.addService("http", "tcp", 80);
}

}  // namespace web
