#include "web.h"

#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>

#include "datalog.h"
#include "freq.h"
#include "tuner.h"
#include "voct.h"

namespace web {

static WebServer server(80);
static SemaphoreHandle_t mtx;
static Env env{};

// ---- live ring: last 600 one-second readings
static constexpr int LIVE = 600;
struct Live {
  uint32_t t;
  float hz, err, corr;
};
static Live live[LIVE];
static int liveHead = 0, liveCount = 0;

void pushLive(uint32_t t, float hz, float err, float corr) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  live[liveHead] = {t, hz, err, corr};
  liveHead = (liveHead + 1) % LIVE;
  if (liveCount < LIVE) liveCount++;
  xSemaphoreGive(mtx);
}

void setEnv(const Env &e) {
  xSemaphoreTake(mtx, portMAX_DELAY);
  env = e;
  xSemaphoreGive(mtx);
}

static String num(float v, int dec) { return isfinite(v) ? String(v, dec) : String("null"); }

// ---------------------------------------------------------------- page
static const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SynthPatch drift log</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;background:#111;color:#ddd}
header{padding:10px 16px;background:#1b1b1b;border-bottom:1px solid #333}
h1{font-size:18px;margin:0}h2{font-size:15px;margin:18px 0 6px}
main{padding:0 16px 30px;max-width:1100px}
.cards{display:flex;flex-wrap:wrap;gap:8px;margin-top:12px}
.card{background:#1d1d1d;border:1px solid #333;border-radius:6px;padding:6px 10px;min-width:120px}
.card b{display:block;font-size:20px;color:#fff;font-weight:600}.card span{font-size:12px;color:#999}
.row{display:flex;flex-wrap:wrap;gap:6px;align-items:center;margin:6px 0}
button,select,input{background:#222;color:#eee;border:1px solid #444;border-radius:4px;padding:5px 9px;font:inherit}
button:hover{background:#333}button.on{background:#2d5d2d;border-color:#4a4}
input{width:90px}a{color:#8cf}
canvas{width:100%;height:190px;background:#0b0b0b;border:1px solid #2a2a2a;border-radius:4px;display:block;margin-bottom:8px}
.hint{color:#888;font-size:12px}
.ok{color:#6c6}.bad{color:#e66}
</style></head><body>
<header><h1>SynthPatch drift log <span id="clock" class="hint"></span></h1></header>
<main>
<div class="cards" id="cards"></div>

<h2>Control</h2>
<div class="row">
 <button id="mHold" onclick="set('mode=hold')">Hold (correct)</button>
 <button id="mFree" onclick="set('mode=free')">Free (just log drift)</button>
 <button onclick="set('lock=1')">Lock target to current frequency</button>
 <button onclick="if(confirm('Set correction back to 0 V?'))set('resetcorr=1')">Reset correction</button>
</div>
<div class="row">
 Target <input id="iTarget" type="number" step="0.001"> Hz <button onclick="set('target='+iTarget.value)">Set</button>
 &nbsp; Base <input id="iBase" type="number" step="0.001"> V <button onclick="set('base='+iBase.value)">Set</button>
 &nbsp; Gain <input id="iGain" type="number" step="0.05"> <button onclick="set('gain='+iGain.value)">Set</button>
 &nbsp; Max corr <input id="iMax" type="number" step="0.05"> V <button onclick="set('maxcorr='+iMax.value)">Set</button>
</div>
<div class="row">
 SW3 <select id="iBi" onchange="set('bipolar='+this.value)"><option value="0">0..10 V</option><option value="1">-5..+5 V</option></select>
 Input <select id="iCh" onchange="set('chan='+this.value)"><option value="0">J26 (L)</option><option value="1">J28 (R)</option></select>
 <span class="hint">Patch: oscillator out &rarr; J26, J23 &rarr; oscillator V/oct in.</span>
</div>

<h2>Live, last 10 minutes</h2>
<canvas id="cLive"></canvas>

<h2>History</h2>
<div class="row" id="ranges"></div>
<canvas id="cHz"></canvas>
<canvas id="cCorr"></canvas>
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
let st={},range=24*3600,hist=null;
const fmtT=t=>new Date(t*1000).toLocaleString([], {month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit'});
async function set(q){await fetch('/api/set?'+q,{method:'POST'});status();}
function card(label,val,cls){return `<div class="card"><span>${label}</span><b class="${cls||''}">${val}</b></div>`}
async function status(){
 st=await (await fetch('/api/status')).json();
 const f=(v,d)=>v==null?'-':v.toFixed(d);
 $('cards').innerHTML=
  card('Frequency',st.signal?f(st.hz,3)+' Hz':'no signal',st.signal?'':'bad')+
  card('Target',st.target>0?f(st.target,3)+' Hz':'not set')+
  card('Error',st.target>0&&st.signal?f(st.err,2)+' ct':'-',Math.abs(st.err)<1?'ok':'')+
  card('Correction',f(st.corr*1000,1)+' mV / '+f(st.corr*1200,1)+' ct',st.clamped?'bad':'')+
  card('J23 out',f(st.out,4)+' V')+
  card('Mode',st.mode+(st.outofrange?' (paused: >300 ct)':''),st.mode=='hold'?'ok':'')+
  card('Temperature',st.sht?f(st.temp,2)+' &deg;C':'no SHT45',st.sht?'':'bad')+
  card('Humidity',st.sht?f(st.rh,1)+' %':'-')+
  card('Signal',f(st.vpp,2)+' Vpp')+
  card('Flash log',(st.fs_used/1048576).toFixed(2)+' / '+(st.fs_total/1048576).toFixed(2)+' MB')+
  card('Logging since',st.oldest?fmtT(st.oldest):'-')+
  card('SD copy',st.sd?'yes':'no card');
 $('clock').textContent=st.time_ok?new Date(st.time*1000).toLocaleString():'(no NTP time yet: not logging)';
 $('mHold').className=st.mode=='hold'?'on':'';$('mFree').className=st.mode=='free'?'on':'';
 for(const[k,v]of[['iTarget',st.target],['iBase',st.base],['iGain',st.gain],['iMax',st.maxcorr]])
  if(document.activeElement!==$(k))$(k).value=v;
 $('iBi').value=st.bipolar?1:0;$('iCh').value=st.chan;
}
// Minimal line chart: series=[{v:[...],c:'#color',l:'label'}], x = unix seconds, null = gap
function chart(cv,x,series,unit,opt={}){
 const W=cv.clientWidth,H=cv.clientHeight,dpr=devicePixelRatio||1;cv.width=W*dpr;cv.height=H*dpr;
 const g=cv.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);
 const L=58,R=10,T=18,B=22;let lo=Infinity,hi=-Infinity;
 for(const s of series)for(const v of s.v)if(v!=null){lo=Math.min(lo,v);hi=Math.max(hi,v);}
 if(!isFinite(lo)||!x.length){g.fillStyle='#666';g.fillText('no data',L,H/2);return;}
 if(hi-lo<(opt.minSpan||1e-6)){const m=(hi+lo)/2,h=(opt.minSpan||1e-6)/2;lo=m-h;hi=m+h;}
 const pad=(hi-lo)*0.08;lo-=pad;hi+=pad;
 const x0=opt.xmin??x[0],x1=opt.xmax??x[x.length-1];
 const X=t=>L+(t-x0)/((x1-x0)||1)*(W-L-R),Y=v=>T+(hi-v)/(hi-lo)*(H-T-B);
 g.font='11px system-ui';g.strokeStyle='#262626';g.fillStyle='#888';g.lineWidth=1;
 for(let i=0;i<=4;i++){const v=lo+(hi-lo)*i/4,y=Y(v);g.beginPath();g.moveTo(L,y);g.lineTo(W-R,y);g.stroke();
  g.fillText(v.toPrecision(Math.abs(v)>=100?6:4),2,y+4);}
 for(let i=0;i<=4;i++){const t=x0+(x1-x0)*i/4,xx=X(t);const s=opt.timeFmt?opt.timeFmt(t):fmtT(t);
  g.fillText(s,Math.min(Math.max(xx-g.measureText(s).width/2,L),W-R-g.measureText(s).width),H-6);}
 let lx=L+4;
 for(const s of series){g.strokeStyle=s.c;g.fillStyle=s.c;g.lineWidth=1.5;g.beginPath();let pen=false;
  s.v.forEach((v,i)=>{if(v==null){pen=false;return;}const px=X(x[i]),py=Y(v);pen?g.lineTo(px,py):g.moveTo(px,py);pen=true;});
  g.stroke();g.fillText(s.l+(unit?' ('+unit+')':''),lx,12);lx+=g.measureText(s.l+' ('+unit+')').width+16;}
}
function scatter(cv,xs,ys,xl,yl){
 const W=cv.clientWidth,H=cv.clientHeight,dpr=devicePixelRatio||1;cv.width=W*dpr;cv.height=H*dpr;
 const g=cv.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);
 const p=xs.map((v,i)=>[v,ys[i]]).filter(a=>a[0]!=null&&a[1]!=null);
 g.font='11px system-ui';g.fillStyle='#888';
 if(p.length<2){g.fillText('drift vs temperature: not enough data yet',58,H/2);return;}
 const L=58,R=10,T=18,B=22;let [a,b]=[Math.min(...p.map(q=>q[0])),Math.max(...p.map(q=>q[0]))],[c,d]=[Math.min(...p.map(q=>q[1])),Math.max(...p.map(q=>q[1]))];
 if(b-a<0.1){a-=0.05;b+=0.05;}if(d-c<0.1){c-=0.05;d+=0.05;}
 const X=v=>L+(v-a)/(b-a)*(W-L-R),Y=v=>T+(d-v)/(d-c)*(H-T-B);
 for(let i=0;i<=4;i++){g.fillText((c+(d-c)*i/4).toFixed(1),2,Y(c+(d-c)*i/4)+4);g.fillText((a+(b-a)*i/4).toFixed(2),X(a+(b-a)*i/4)-12,H-6);}
 g.fillStyle='rgba(120,200,255,.5)';for(const[q,r]of p)g.fillRect(X(q)-1.5,Y(r)-1.5,3,3);
 // least squares fit: cents per degree
 const n=p.length,mx=p.reduce((s,q)=>s+q[0],0)/n,my=p.reduce((s,q)=>s+q[1],0)/n;
 const sxx=p.reduce((s,q)=>s+(q[0]-mx)**2,0),sxy=p.reduce((s,q)=>s+(q[0]-mx)*(q[1]-my),0),k=sxx?sxy/sxx:0;
 g.strokeStyle='#fc6';g.beginPath();g.moveTo(X(a),Y(my+k*(a-mx)));g.lineTo(X(b),Y(my+k*(b-mx)));g.stroke();
 g.fillStyle='#fc6';g.fillText(`${yl} vs ${xl}: slope ${k.toFixed(2)} cents/°C`,L+4,12);
}
async function liveTick(){
 const d=await (await fetch('/api/live')).json();
 chart($('cLive'),d.t,[{v:d.err,c:'#6cf',l:'error'},{v:d.corr.map(v=>v==null?null:v*1200),c:'#fc6',l:'correction'}],'cents',
  {minSpan:2,timeFmt:t=>new Date(t*1000).toLocaleTimeString()});
}
async function histLoad(){
 const now=st.time||Math.floor(Date.now()/1000),from=range?now-range:0;
 hist=await (await fetch(`/api/hist?from=${from}&to=${now}&n=500`)).json();
 const h=hist,o={xmin:h.from,xmax:h.to};
 chart($('cHz'),h.t,[{v:h.hz,c:'#6cf',l:'frequency'}],'Hz',{...o,minSpan:0.01});
 chart($('cCorr'),h.t,[{v:h.corr.map(v=>v==null?null:v*1200),c:'#fc6',l:'correction'},{v:h.err,c:'#6cf',l:'remaining error'}],'cents',{...o,minSpan:2});
 chart($('cTemp'),h.t,[{v:h.temp,c:'#f86',l:'temperature'}],'°C',{...o,minSpan:0.5});
 chart($('cRh'),h.t,[{v:h.rh,c:'#8d8',l:'humidity'}],'%RH',{...o,minSpan:2});
 scatter($('cScatter'),h.temp,h.corr.map(v=>v==null?null:-v*1200),'temperature','drift');
 $('histInfo').textContent=`${h.records} records in range, ${h.t.length} points shown. Drift = minus the correction, so a positive value means the oscillator went sharp.`;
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
static void handleStatus() {
  auto s = tuner::state();
  auto r = freq::latest();
  xSemaphoreTake(mtx, portMAX_DELAY);
  Env e = env;
  xSemaphoreGive(mtx);
  time_t now = time(nullptr);
  String j;
  j.reserve(700);
  j = "{\"hz\":" + num(s.lastHz, 4);
  j += ",\"signal\":" + String(s.signal ? "true" : "false");
  j += ",\"target\":" + num(s.targetHz, 4);
  j += ",\"err\":" + num(s.errCents, 3);
  j += ",\"corr\":" + num(s.corrV, 5);
  j += ",\"out\":" + num(s.outV, 5);
  j += ",\"base\":" + num(s.baseV, 4);
  j += ",\"gain\":" + num(s.gain, 3);
  j += ",\"maxcorr\":" + num(s.maxCorrV, 3);
  j += ",\"mode\":\"" + String(s.mode == tuner::Mode::Hold ? "hold" : "free") + "\"";
  j += ",\"clamped\":" + String(s.clamped ? "true" : "false");
  j += ",\"outofrange\":" + String(s.outOfRange ? "true" : "false");
  j += ",\"bipolar\":" + String(voct::bipolar() ? "true" : "false");
  j += ",\"chan\":" + String(freq::channel());
  j += ",\"vpp\":" + num(r.vpp, 3);
  j += ",\"dbfs\":" + num(r.dbfs, 1);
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
  j += "}";
  server.send(200, "application/json", j);
}

static void handleLive() {
  static Live copy[LIVE];
  xSemaphoreTake(mtx, portMAX_DELAY);
  int n = liveCount, start = (liveHead - liveCount + LIVE) % LIVE;
  for (int i = 0; i < n; i++) copy[i] = live[(start + i) % LIVE];
  xSemaphoreGive(mtx);
  String t = "[", hz = "[", err = "[", corr = "[";
  t.reserve(n * 11);
  hz.reserve(n * 10);
  err.reserve(n * 8);
  corr.reserve(n * 9);
  for (int i = 0; i < n; i++) {
    const char *sep = i ? "," : "";
    bool ok = copy[i].hz > 0;
    t += sep + String(copy[i].t);
    hz += sep + (ok ? String(copy[i].hz, 3) : String("null"));
    err += sep + (ok ? String(copy[i].err, 3) : String("null"));
    corr += sep + String(copy[i].corr, 5);
  }
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent("{\"t\":" + t + "],\"hz\":" + hz + "],\"err\":" + err + "],\"corr\":" + corr + "]}");
  server.sendContent("");
}

static void handleHist() {
  uint32_t now = time(nullptr);
  uint32_t to = server.hasArg("to") ? server.arg("to").toInt() : now;
  uint32_t from = server.hasArg("from") ? server.arg("from").toInt() : 0;
  int n = constrain(server.hasArg("n") ? server.arg("n").toInt() : 500, 10, 1000);
  if (from < datalog::oldestTime()) from = datalog::oldestTime();
  if (to <= from) to = from + 1;
  struct Bin {
    uint32_t cnt, cntHz, cntT;
    double hz, err, corr, temp, rh;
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
    b.corr += r.corr10k / 10000.0;
    if (r.hz > 0) {
      b.cntHz++;
      b.hz += r.hz;
      b.err += r.errC100 / 100.0;
    }
    if (r.tempC100 != INT16_MIN) {
      b.cntT++;
      b.temp += r.tempC100 / 100.0;
      b.rh += r.rhC100 / 100.0;
    }
  });
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  server.sendContent("{\"from\":" + String(from) + ",\"to\":" + String(to) + ",\"records\":" + String(records));
  // One array per field; only bins that have data become points.
  const char *names[] = {"t", "hz", "err", "corr", "temp", "rh"};
  for (int f = 0; f < 6; f++) {
    String out = ",\"" + String(names[f]) + "\":[";
    bool first = true;
    for (int i = 0; i < n; i++) {
      const Bin &b = bins[i];
      if (!b.cnt) continue;
      if (!first) out += ",";
      first = false;
      switch (f) {
        case 0: out += String((uint32_t)(from + (i + 0.5) * span / n)); break;
        case 1: out += b.cntHz ? String(b.hz / b.cntHz, 4) : "null"; break;
        case 2: out += b.cntHz ? String(b.err / b.cntHz, 3) : "null"; break;
        case 3: out += String(b.corr / b.cnt, 5); break;
        case 4: out += b.cntT ? String(b.temp / b.cntT, 2) : "null"; break;
        case 5: out += b.cntT ? String(b.rh / b.cntT, 2) : "null"; break;
      }
      if (out.length() > 1400) {
        server.sendContent(out);
        out = "";
      }
    }
    server.sendContent(out + "]");
  }
  server.sendContent("}");
  server.sendContent("");
  free(bins);
}

static void handleCsv() {
  uint32_t from = server.hasArg("from") ? server.arg("from").toInt() : 0;
  uint32_t to = server.hasArg("to") ? server.arg("to").toInt() : 0xFFFFFFFF;
  char fname[48];
  time_t t = time(nullptr);
  struct tm tm;
  gmtime_r(&t, &tm);
  strftime(fname, sizeof fname, "attachment; filename=\"driftlog_%Y%m%d_%H%M.csv\"", &tm);
  server.sendHeader("Content-Disposition", fname);
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/csv", "");
  server.sendContent(
      "unix_time,utc,freq_hz,error_cents,jitter_cents,correction_v,correction_cents,temp_c,rh_pct,vpp,"
      "hold,signal,changed,clamped,boot,out_of_range\n");
  String chunk;
  chunk.reserve(4096);
  datalog::forEach(from, to, [&](const datalog::Record &r) {
    char line[200], ts[24];
    time_t tt = r.t;
    struct tm g;
    gmtime_r(&tt, &g);
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &g);
    char temp[12] = "", rh[12] = "";
    if (r.tempC100 != INT16_MIN) {
      snprintf(temp, sizeof temp, "%.2f", r.tempC100 / 100.0);
      snprintf(rh, sizeof rh, "%.2f", r.rhC100 / 100.0);
    }
    float corr = r.corr10k / 10000.0f;
    snprintf(line, sizeof line, "%u,%s,%.4f,%.2f,%.2f,%.4f,%.2f,%s,%s,%.2f,%d,%d,%d,%d,%d,%d\n", (unsigned)r.t, ts,
             r.hz, r.errC100 / 100.0, r.jitC100 / 100.0, corr, corr * 1200, temp, rh, r.vpp20 / 20.0,
             !!(r.flags & datalog::flag::HOLD), !!(r.flags & datalog::flag::SIGNAL),
             !!(r.flags & datalog::flag::CHANGED), !!(r.flags & datalog::flag::CLAMPED),
             !!(r.flags & datalog::flag::BOOT), !!(r.flags & datalog::flag::OUTRANGE));
    chunk += line;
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
  if (has("mode")) tuner::setMode(server.arg("mode") == "free" ? tuner::Mode::Free : tuner::Mode::Hold);
  if (has("target")) tuner::setTarget(f("target"));
  if (has("base")) tuner::setBase(f("base"));
  if (has("gain")) tuner::setGain(f("gain"));
  if (has("maxcorr")) tuner::setMaxCorr(f("maxcorr"));
  if (has("bipolar")) tuner::setBipolar(server.arg("bipolar") == "1");
  if (has("chan")) freq::setChannel(server.arg("chan").toInt());
  if (has("resetcorr")) tuner::resetCorrection();
  if (has("lock") && !tuner::lockNow()) {
    server.send(409, "text/plain", "no valid signal to lock to");
    return;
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
  server.begin();
}

void loop() { server.handleClient(); }

}  // namespace web
