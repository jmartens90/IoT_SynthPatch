#include "logo_svg.h"
#include "octdrift_task.h"
#include "crash.h"
#include "blelink.h"
#include "psram_alloc.h"
#include "web.h"

#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <time.h>

#include "datalog.h"
#include "logpart.h"
#include "logday.h"
#include "freq.h"
#include "modengine.h"
#include "tuner.h"
#include "ui_task.h"
#include "voct.h"
#include "sampler.h"
#include "webpatch.h"
#include <esp_heap_caps.h>
#include <string>
extern std::string bootHeap;  // main.cpp: free RAM per start-up step

#include "webupdate.h"
#include "wifinet.h"

extern const char *FW_VERSION;  // main.cpp

void freezeForUpdate();  // main.cpp
void restartToRescue();  // main.cpp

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
struct LiveRing {
  Live v[2][LIVE], copy[LIVE];  // copy = for handleLive(), so it does not hold the ring while sending
};
static LiveRing &ring() {  // 29 KB: in the PSRAM (v3.28.1)
  static LiveRing &r = inPsram<LiveRing>();
  return r;
}
static int liveHead[2] = {0, 0}, liveCount[2] = {0, 0};

void pushLive(int ch, uint32_t t, float hz, float err, float corr) {
  if (!mtx) return;
  ch &= 1;
  xSemaphoreTake(mtx, portMAX_DELAY);
  ring().v[ch][liveHead[ch]] = {t, hz, err, corr};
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
<title>)HTML" BRAND_REST R"HTML( - drift log</title>
<style>
/* Same look as /patch (v3.15): paper + ink, one accent, 1px borders, serif headings, dark mode.
   v3.16 layout borrows from a DAW's arrangement view: a transport bar on top, one "device"
   per oscillator, and every history graph is a track on one shared time ruler, with the
   track's name and current value in a header on the left. */
:root{--bg:#f4f1ea;--panel:#fbfaf6;--panel2:#ebe7de;--raise:#e6e1d6;--raise2:#d8d2c5;--line:#cfc8ba;--txt:#17150f;--dim:#6d685e;
 --hi:#c0392b;--o1:#3f5f86;--o2:#6e5a73;--temp:#7a6a3c;--rh:#5d7a4a;--grid:#e2ddd2;--bad:#b03a2e;--good:#3f7a3a;--seg:#ddd7cb;
 --serif:Georgia,"Iowan Old Style","Palatino Linotype","Times New Roman",serif;--mono:ui-monospace,"Cascadia Mono",Consolas,monospace}
:root[data-theme=dark]{--bg:#141311;--panel:#1c1b18;--panel2:#121110;--raise:#26241f;--raise2:#302d27;--line:#34312b;--txt:#f1ede4;--dim:#9a948a;
 --hi:#e0533f;--o1:#8aa6c9;--o2:#b49cb8;--temp:#c4b07a;--rh:#9dbb86;--grid:#26241f;--bad:#ff8a7a;--good:#9dbb86;--seg:#2e2b26}
*{box-sizing:border-box}
body{font:13px "Segoe UI",ui-sans-serif,system-ui,sans-serif;margin:0;background:var(--bg);color:var(--txt)}
header{padding:0 18px;background:var(--panel2);border-bottom:1px solid var(--line);display:flex;gap:18px;align-items:stretch;flex-wrap:wrap;min-height:48px}
h1{margin:0;align-self:center;white-space:nowrap;line-height:1})HTML" BRAND_CSS R"HTML(
h2{font:italic 400 17px var(--serif);margin:22px 0 10px}
nav{display:flex;gap:4px;align-items:center}nav a{color:var(--dim);text-decoration:none;padding:6px 12px;border-radius:3px}
nav a.on{color:var(--txt);box-shadow:inset 0 -2px 0 var(--hi)}nav a:hover:not(.on){color:var(--txt)}
#themeBtn{margin-left:auto;align-self:center}
button,select,input{background:var(--raise);color:var(--txt);border:1px solid var(--line);border-radius:3px;padding:5px 9px;font:inherit}
button{cursor:pointer}button:hover{background:var(--raise2)}button.bad{color:var(--bad)}
a{color:var(--txt)}
main{padding:0 18px 40px}
.hint{color:var(--dim);font-size:12px}
/* transport bar: compact read-outs in boxes, range switch, downloads */
.transport{position:sticky;top:0;z-index:10;display:flex;flex-wrap:wrap;gap:0;align-items:stretch;background:var(--panel);border:1px solid var(--line);border-top:0;margin:0 -18px 0;padding:0 18px}
.ro{padding:6px 14px 6px 0;margin-right:14px;border-right:1px solid var(--line);display:flex;flex-direction:column;justify-content:center}
.ro span{font-size:10px;letter-spacing:.06em;text-transform:uppercase;color:var(--dim)}.ro b{font:600 14px var(--mono)}
.seg{display:inline-flex;border:1px solid var(--line);border-radius:3px;overflow:hidden;align-self:center}
.seg span{padding:5px 10px;cursor:pointer;color:var(--dim);border-right:1px solid var(--line);background:var(--raise)}
.seg span:last-child{border-right:0}.seg span.on{background:var(--txt);color:var(--bg)}
.tr-end{margin-left:auto;display:flex;gap:6px;align-items:center;padding:6px 0}
/* devices: one per oscillator */
.devs{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin-top:14px}
@media(max-width:900px){.devs{grid-template-columns:1fr}}
.dev{background:var(--panel);border:1px solid var(--line);border-left:4px solid var(--c);padding:10px 12px}
.dev .top{display:flex;align-items:baseline;gap:10px}
.dev .name{font:700 13px var(--serif)}.dev .jack{color:var(--dim);font-size:11px}
.big{font:600 28px var(--mono);margin:6px 0 2px;letter-spacing:-.02em}
.meter{position:relative;height:10px;background:var(--seg);margin:8px 0 2px}
.meter i{position:absolute;top:0;bottom:0;background:var(--c)}.meter b{position:absolute;left:50%;top:-3px;bottom:-3px;width:1px;background:var(--txt)}
.scale{display:flex;justify-content:space-between;font:10px var(--mono);color:var(--dim)}
.vals{display:grid;grid-template-columns:repeat(4,1fr);gap:0;margin:10px 0;border:1px solid var(--line)}
.vals div{padding:5px 8px;border-right:1px solid var(--line)}.vals div:last-child{border-right:0}
.vals span{display:block;font-size:10px;letter-spacing:.06em;text-transform:uppercase;color:var(--dim)}.vals b{font:600 13px var(--mono)}
.vals b.bad{color:var(--bad)}.vals b.ok{color:var(--good)}
.ctl{display:flex;flex-wrap:wrap;gap:6px;align-items:center}
.fld{display:grid;grid-template-columns:repeat(4,1fr);gap:6px;margin-top:8px}
.fld label{font-size:10px;letter-spacing:.06em;text-transform:uppercase;color:var(--dim)}
.fld input{width:100%;font-family:var(--mono)}
/* arrangement: track header on the left, graph on the right, one time ruler */
.arr{border:1px solid var(--line);background:var(--panel)}
.trk{display:grid;grid-template-columns:170px 1fr;border-bottom:1px solid var(--line)}
.trk:last-child{border-bottom:0}
.th{border-right:1px solid var(--line);border-left:4px solid var(--c);padding:8px 10px;background:var(--panel2)}
.th .n{font-weight:700}.th .v{font:600 15px var(--mono);margin-top:4px}.th .u{color:var(--dim);font-size:11px}
canvas{width:100%;height:120px;display:block}
.trk.tall canvas{height:170px}.ruler canvas{height:26px}
.ruler .th{border-left-color:transparent;padding:4px 10px;color:var(--dim);font-size:11px}
.days a{margin-right:10px}
</style></head><body>
<header><h1>)HTML" BRAND_SVG R"HTML(</h1>
<nav><a href="/patch#rack">Rack</a><a href="/patch#cables">Patch cables</a><a href="/patch#patches">Patches</a><a href="/patch#tools">Tools</a><a href="/" class="on">Drift log</a></nav>
<button id="themeBtn" onclick="setTheme(document.documentElement.dataset.theme=='light'?'dark':'light')"></button></header>
<main>
<div class="transport">
 <div class="ro"><span>time</span><b id="clock">&ndash;</b></div>
 <div class="ro"><span>temperature</span><b id="tTemp">&ndash;</b></div>
 <div class="ro"><span>humidity</span><b id="tRh">&ndash;</b></div>
 <div class="ro"><span>flash log</span><b id="tFs">&ndash;</b></div>
 <div class="ro"><span>since</span><b id="tSince">&ndash;</b></div>
 <div class="ro"><span>SD copy</span><b id="tSd">&ndash;</b></div>
 <div class="seg" id="ranges"></div>
 <div class="tr-end"><a href="/log.csv" download><button>CSV: everything</button></a><button onclick="dlRange()">CSV: this range</button></div>
</div>

<div class="devs" id="oscs"></div>
<p class="hint">SW3 (both V/oct outs) is set to <select id="iBi" onchange="set('bipolar='+this.value)"><option value="0">0..10 V</option><option value="1">-5..+5 V</option></select>. It must match the switch on the panel.</p>

<h2>Live, last 10 minutes</h2>
<div class="arr"><div class="trk tall"><div class="th" style="--c:var(--hi)"><div class="n">Error &amp; correction</div><div class="u">cents, both oscillators. Solid = error, faint = correction</div></div><canvas id="cLive"></canvas></div></div>

<h2>History</h2>
<div class="arr" id="arr">
 <div class="trk ruler"><div class="th">time</div><canvas id="cRuler"></canvas></div>
 <div class="trk"><div class="th" style="--c:var(--o1)"><div class="n">Osc 1 frequency</div><div class="v" id="hv0">&ndash;</div><div class="u">Hz</div></div><canvas id="cHz0"></canvas></div>
 <div class="trk"><div class="th" style="--c:var(--o2)"><div class="n">Osc 2 frequency</div><div class="v" id="hv1">&ndash;</div><div class="u">Hz</div></div><canvas id="cHz1"></canvas></div>
 <div class="trk"><div class="th" style="--c:var(--hi)"><div class="n">Correction</div><div class="v" id="hvc">&ndash;</div><div class="u">cents, osc 1 / osc 2</div></div><canvas id="cCorr"></canvas></div>
 <div class="trk"><div class="th" style="--c:var(--hi)"><div class="n">Remaining error</div><div class="v" id="hve">&ndash;</div><div class="u">cents, osc 1 / osc 2</div></div><canvas id="cErr"></canvas></div>
 <div class="trk"><div class="th" style="--c:var(--temp)"><div class="n">Temperature</div><div class="v" id="hvt">&ndash;</div><div class="u">&deg;C</div></div><canvas id="cTemp"></canvas></div>
 <div class="trk"><div class="th" style="--c:var(--rh)"><div class="n">Humidity</div><div class="v" id="hvh">&ndash;</div><div class="u">% RH</div></div><canvas id="cRh"></canvas></div>
 <div class="trk tall"><div class="th" style="--c:var(--temp)"><div class="n">Drift vs temperature</div><div class="u">cents per &deg;C, only while the oscillator sat still</div></div><canvas id="cScatter"></canvas></div>
</div>
<p class="hint" id="histInfo"></p>

<h2>Data</h2>
<div class="days" id="days"></div>
<p class="hint">The log lives in the ESP's flash (LittleFS) and survives firmware updates over USB or OTA.
"Upload Filesystem Image" or "Erase Flash" wipe it. Download a backup now and then anyway.</p>
<p><button onclick="erase()" class="bad">Erase flash log</button></p>
</main>
<script>
const $=id=>document.getElementById(id);
const NAME=['Osc 1','Osc 2'],JACK=['in L, J26','in R, J28'],SHORT=['osc 1','osc 2'];
const cssv=n=>getComputedStyle(document.documentElement).getPropertyValue(n).trim();
let COL=[],CT,CH,GRID,DIM,TXT,HI;
function themeCols(){COL=[cssv('--o1'),cssv('--o2')];CT=cssv('--temp');CH=cssv('--rh');GRID=cssv('--grid');DIM=cssv('--dim');TXT=cssv('--txt');HI=cssv('--hi');}
function setTheme(t){document.documentElement.dataset.theme=t;localStorage.theme=t;themeCols();$('themeBtn').textContent=t=='light'?'\u263E dark':'\u2600 light';if(hist)drawHist();if(live)drawLive();}
let st={ch:[{},{}]},range=24*3600,hist=null,live=null;
const fmtT=t=>new Date(t*1000).toLocaleString([], {month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit'});
const f=(v,d)=>v==null||isNaN(v)?'\u2013':v.toFixed(d);
async function set(q){const r=await fetch('/api/set?'+q,{method:'POST'});if(!r.ok)alert(await r.text());status();}
// ---- one device per oscillator
$('oscs').innerHTML=[0,1].map(c=>`<div class="dev" style="--c:var(--o${c+1})">
 <div class="top"><span class="name">${NAME[c]}</span><span class="jack">${JACK[c]}</span><span style="margin-left:auto" class="seg"><span id="mHold${c}" onclick="set('ch=${c}&mode=hold')">Hold</span><span id="mFree${c}" onclick="set('ch=${c}&mode=free')">Free</span></span></div>
 <div class="big" id="hz${c}">&ndash;</div><div class="hint" id="state${c}"></div>
 <div class="meter"><i id="mt${c}"></i><b></b></div><div class="scale"><span>-50 ct</span><span>0</span><span>+50 ct</span></div>
 <div class="vals" id="vals${c}"></div>
 <div class="ctl"><button onclick="set('ch=${c}&lock=1')">Lock target here</button>
  <button onclick="if(confirm('Set the correction back to 0 V?'))set('ch=${c}&resetcorr=1')">Reset correction</button></div>
 <div class="fld">${[['iTarget','target Hz','target',0.001],['iBase','base V','base',0.001],['iGain','gain','gain',0.05],['iMax','max corr V','maxcorr',0.05]]
  .map(([id,l,k,s])=>`<div><label>${l}</label><input id="${id}${c}" type="number" step="${s}" onchange="set('ch=${c}&${k}='+this.value)"></div>`).join('')}</div>
</div>`).join('');
let stBusy=false;
async function status(){
 if(stBusy)return;stBusy=true;
 try{st=await (await fetch('/api/status',{signal:AbortSignal.timeout(4000)})).json();}catch(e){stBusy=false;return;}
 stBusy=false;
 $('tTemp').textContent=st.sht?f(st.temp,2)+' \u00b0C':'no SHT45';$('tRh').textContent=st.sht?f(st.rh,1)+' %':'\u2013';
 $('tFs').textContent=(st.fs_used/1048576).toFixed(2)+' / '+(st.fs_total/1048576).toFixed(1)+' MB';
 $('tSince').textContent=st.oldest?fmtT(st.oldest):'\u2013';$('tSd').textContent=st.sd?'yes':'no card';
 $('clock').textContent=st.time_ok?new Date(st.time*1000).toLocaleTimeString():'no NTP: not logging';
 st.ch.forEach((c,i)=>{
  $('hz'+i).textContent=c.signal?f(c.hz,3)+' Hz':'no signal';
  $('state'+i).textContent=c.noresponse?'stopped: the pitch did not follow the correction':c.outofrange?'paused: more than 100 ct away':c.settled?'settled':'';
  const e=c.target>0&&c.signal?c.err:null,m=$('mt'+i);
  if(e==null)m.style.cssText='left:50%;width:0';else{const x=Math.max(-50,Math.min(50,e));m.style.cssText=x>=0?`left:50%;width:${x}%`:`left:${50+x}%;width:${-x}%`;}
  const v=(l,val,cls)=>`<div><span>${l}</span><b class="${cls||''}">${val}</b></div>`;
  $('vals'+i).innerHTML=v('target',c.target>0?f(c.target,3):'not set')+v('error',e==null?'\u2013':f(e,2)+' ct',e!=null&&Math.abs(e)<1?'ok':'')+
   v('correction',f(c.corr*1200,1)+' ct',c.clamped?'bad':'')+v('V/oct out',f(c.out,4)+' V');
  $('mHold'+i).className=c.mode=='hold'?'on':'';$('mFree'+i).className=c.mode=='free'?'on':'';
  for(const[k,val]of[['iTarget',c.target],['iBase',c.base],['iGain',c.gain],['iMax',c.maxcorr]])if(document.activeElement!==$(k+i))$(k+i).value=val;
 });
 $('iBi').value=st.bipolar?1:0;
}
// ---- graphs. series=[{x:[...],v:[...],c:'#color',a:alpha}], x = unix seconds, null = gap
const L=8,R=56;  // value labels on the right, like a DAW's track
function prep(cv){const W=cv.clientWidth,H=cv.clientHeight,dpr=devicePixelRatio||1;cv.width=W*dpr;cv.height=H*dpr;
 const g=cv.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);g.font='10px '+cssv('--mono');return [g,W,H];}
function chart(cv,series,opt={}){
 const [g,W,H]=prep(cv),T=8,B=8;let lo=Infinity,hi=-Infinity;
 for(const s of series)s.v.forEach(v=>{if(v!=null){lo=Math.min(lo,v);hi=Math.max(hi,v);}});
 if(!isFinite(lo)){g.fillStyle=DIM;g.fillText('no data',L+4,H/2);return;}
 if(hi-lo<(opt.minSpan||1e-6)){const m=(hi+lo)/2,h=(opt.minSpan||1e-6)/2;lo=m-h;hi=m+h;}
 const pad=(hi-lo)*0.08;lo-=pad;hi+=pad;const x0=opt.xmin,x1=opt.xmax;
 const X=t=>L+(t-x0)/((x1-x0)||1)*(W-L-R),Y=v=>T+(hi-v)/(hi-lo)*(H-T-B);
 g.strokeStyle=GRID;g.lineWidth=1;g.fillStyle=DIM;
 const dec=Math.max(0,Math.min(4,Math.ceil(-Math.log10((hi-lo)/4))+1));  // enough decimals to tell the labels apart
 for(let i=0;i<=8;i++){const xx=Math.round(X(x0+(x1-x0)*i/8))+.5;g.beginPath();g.moveTo(xx,0);g.lineTo(xx,H);g.stroke();}
 for(let i=0;i<=2;i++){const v=lo+(hi-lo)*(0.1+0.4*i),y=Math.round(Y(v))+.5;g.beginPath();g.moveTo(L,y);g.lineTo(W-R,y);g.stroke();
  g.fillText(v.toFixed(dec),W-R+6,y+3);}
 if(opt.zero&&lo<0&&hi>0){g.strokeStyle=DIM;g.setLineDash([3,3]);g.beginPath();g.moveTo(L,Y(0));g.lineTo(W-R,Y(0));g.stroke();g.setLineDash([]);}
 for(const s of series){g.strokeStyle=s.c;g.globalAlpha=s.a||1;g.lineWidth=1.5;g.beginPath();let pen=false;
  s.v.forEach((v,i)=>{if(v==null){pen=false;return;}const px=X(s.x[i]),py=Y(v);pen?g.lineTo(px,py):g.moveTo(px,py);pen=true;});
  g.stroke();
  if(s.fill){g.lineTo(X(s.x[s.x.length-1]),H);g.lineTo(X(s.x[0]),H);g.closePath();g.globalAlpha=0.08;g.fillStyle=s.c;g.fill();}
  g.globalAlpha=1;}
}
function ruler(cv,x0,x1,fmt){const [g,W,H]=prep(cv);g.fillStyle=DIM;g.strokeStyle=GRID;
 for(let i=0;i<=8;i++){const t=x0+(x1-x0)*i/8,xx=Math.round(L+(t-x0)/((x1-x0)||1)*(W-L-R))+.5;g.beginPath();g.moveTo(xx,H-6);g.lineTo(xx,H);g.stroke();
  if(i%2==0){const s=fmt(t),w=g.measureText(s).width;g.fillText(s,Math.min(Math.max(xx-w/2,L),W-R-w),H-10);}}}
function scatter(cv,sets){
 const [g,W,H]=prep(cv);const all=sets.flatMap(s=>s.p);
 if(all.length<2){g.fillStyle=DIM;g.fillText('not enough still readings yet',L+4,H/2);return;}
 const T=16,B=18,LL=40;
 let a=Math.min(...all.map(q=>q[0])),b=Math.max(...all.map(q=>q[0])),c=Math.min(...all.map(q=>q[1])),d=Math.max(...all.map(q=>q[1]));
 if(b-a<0.1){a-=0.05;b+=0.05;}if(d-c<0.1){c-=0.05;d+=0.05;}
 const X=v=>LL+(v-a)/(b-a)*(W-LL-R),Y=v=>T+(d-v)/(d-c)*(H-T-B);
 g.fillStyle=DIM;for(let i=0;i<=4;i++){g.fillText((c+(d-c)*i/4).toFixed(1),4,Y(c+(d-c)*i/4)+3);g.fillText((a+(b-a)*i/4).toFixed(2)+'\u00b0',X(a+(b-a)*i/4)-12,H-4);}
 let lx=LL;
 for(const s of sets){if(s.p.length<2)continue;
  g.fillStyle=s.c;g.globalAlpha=.45;for(const[q,r]of s.p)g.fillRect(X(q)-1.5,Y(r)-1.5,3,3);g.globalAlpha=1;
  const n=s.p.length,mx=s.p.reduce((t,q)=>t+q[0],0)/n,my=s.p.reduce((t,q)=>t+q[1],0)/n;
  const sxx=s.p.reduce((t,q)=>t+(q[0]-mx)**2,0),sxy=s.p.reduce((t,q)=>t+(q[0]-mx)*(q[1]-my),0),k=sxx?sxy/sxx:0;
  g.strokeStyle=s.c;g.lineWidth=1.5;g.beginPath();g.moveTo(X(a),Y(my+k*(a-mx)));g.lineTo(X(b),Y(my+k*(b-mx)));g.stroke();
  g.fillStyle=s.c;const lab=`${s.l}: ${k.toFixed(2)} ct/\u00b0C`;g.fillText(lab,lx,11);lx+=g.measureText(lab).width+16;}
}
const cents=a=>a.map(v=>v==null?null:v*1200);
const last=a=>{for(let i=a.length-1;i>=0;i--)if(a[i]!=null)return a[i];return null;};
async function liveTick(){
 try{live=await (await fetch('/api/live',{signal:AbortSignal.timeout(8000)})).json();}catch(e){return;}
 drawLive();
}
function drawLive(){const d=live,t=d.ch[0].t.length?d.ch[0].t:d.ch[1].t;if(!t.length)return chart($('cLive'),[]);
 chart($('cLive'),[0,1].flatMap(c=>[{x:d.ch[c].t,v:cents(d.ch[c].corr),c:COL[c],a:.35},{x:d.ch[c].t,v:d.ch[c].err,c:COL[c]}]),{minSpan:2,zero:1,xmin:t[0],xmax:t[t.length-1]});}
async function histLoad(){
 const now=st.time||Math.floor(Date.now()/1000),from=range?now-range:0;
 try{hist=await (await fetch(`/api/hist?from=${from}&to=${now}&n=500`,{signal:AbortSignal.timeout(15000)})).json();}catch(e){return;}
 drawHist();
}
function drawHist(){const h=hist,o={xmin:h.from,xmax:h.to};
 ruler($('cRuler'),h.from,h.to,range&&range<=86400?t=>new Date(t*1000).toLocaleTimeString([], {hour:'2-digit',minute:'2-digit'}):fmtT);
 [0,1].forEach(c=>{chart($('cHz'+c),[{x:h.t,v:h.ch[c].hz,c:COL[c],fill:1}],{...o,minSpan:0.01});$('hv'+c).textContent=f(last(h.ch[c].hz),3);});
 chart($('cCorr'),[0,1].map(c=>({x:h.t,v:cents(h.ch[c].corr),c:COL[c]})),{...o,minSpan:2,zero:1});
 chart($('cErr'),[0,1].map(c=>({x:h.t,v:h.ch[c].err,c:COL[c]})),{...o,minSpan:1,zero:1});
 $('hvc').textContent=[0,1].map(c=>f(last(cents(h.ch[c].corr)),1)).join(' / ');$('hve').textContent=[0,1].map(c=>f(last(h.ch[c].err),2)).join(' / ');
 chart($('cTemp'),[{x:h.t,v:h.temp,c:CT,fill:1}],{...o,minSpan:0.5});$('hvt').textContent=f(last(h.temp),2);
 chart($('cRh'),[{x:h.t,v:h.rh,c:CH,fill:1}],{...o,minSpan:2});$('hvh').textContent=f(last(h.rh),1);
 // Drift = error minus correction, only from records where the oscillator sat still
 // (the ESP leaves out MOVING / out-of-range records, so playing doesn't count as drift).
 scatter($('cScatter'),[0,1].map(c=>({c:COL[c],l:SHORT[c],p:h.t.map((_,i)=>{const t=h.temp[i],d=h.ch[c].drift[i];
  if(t==null||d==null)return null;return [t,d];}).filter(Boolean)})));
 $('histInfo').textContent=`${h.records} records in range, ${h.t.length} points shown. Drift = error minus correction (cents): positive = the oscillator went sharp.`;
}
function dlRange(){const now=st.time||Math.floor(Date.now()/1000);location.href=`/log.csv?from=${range?now-range:0}&to=${now}`;}
async function days(){
 let d;try{d=await (await fetch('/api/days')).json();}catch(e){return;}
 $('days').innerHTML='CSV of one day (UTC): '+d.map(x=>{const s=String(x.day),t0=Date.UTC(+s.slice(0,4),+s.slice(4,6)-1,+s.slice(6))/1000;
  return `<a href="/log.csv?from=${t0}&to=${t0+86399}" download="drift_${s}.csv">${s.slice(0,4)}-${s.slice(4,6)}-${s.slice(6)}</a><span class="hint">${(x.bytes/1024).toFixed(0)} KB</span>`}).join(' ');
}
async function erase(){if(!confirm('Delete the whole log on the ESP flash? Download a backup first.'))return;
 if(prompt('Type ERASE to confirm')!=='ERASE')return;await fetch('/api/erase?confirm=yes',{method:'POST'});days();histLoad();}
const RANGES=[['6 h',6*3600],['24 h',86400],['3 d',3*86400],['7 d',7*86400],['14 d',14*86400],['all',0]];
function drawRanges(){$('ranges').innerHTML=RANGES.map(([l,s])=>`<span class="${s==range?'on':''}" onclick="range=${s};drawRanges();histLoad()">${l}</span>`).join('');}
setTheme(localStorage.theme||'light');drawRanges();
// One request at a time: the ESP's web server handles one client at once, so the page
// loads its parts one after the other and then keeps polling slowly.
(async()=>{await status();await liveTick();await histLoad();await days();
 // v3.19.1: slower on purpose. Every answer makes the WiFi radio send, and those bursts can be
 // heard on the V/oct oscillator. The module keeps all readings in its own buffer anyway, so
 // nothing is lost: the page just fetches them less often.
 setInterval(()=>{if(!document.hidden)status();},10000);setInterval(()=>{if(!document.hidden)liveTick();},60000);setInterval(()=>{if(!document.hidden)histLoad();},300000);})();
addEventListener('resize',()=>{if(hist)drawHist();if(live)drawLive();});
</script></body></html>
)HTML";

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
  j += ",\"voct_octave\":[" + String(tuner::tuners[0].octave()) + "," + String(tuner::tuners[1].octave()) + "]";
  j += ",\"voct_zero\":[" + String(tuner::tuners[0].zeroNote()) + "," + String(tuner::tuners[1].zeroNote()) + "]";
  for (int c = 0; c < 2; c++) {  // v3.41 the oscillator monitor: [warns, note, cents off]
    const OscMon m = tuner::tuners[c].monitor();
    j += String(c ? ",[" : ",\"mon\":[[") + String((int)m.warning()) + "," + String(m.note()) + "," + String(m.deviation(), 1) + "]";
  }
  j += "]";
  // v3.33 the correction table: 0 = none, 1 = does not fit this 0 V note / SW3 / jack, 2 = off, 3 = on
  j += ",\"voct_lin\":[" + String((int)tuner::tuners[0].linState()) + "," + String((int)tuner::tuners[1].linState()) + "]";
  // v3.32 per V/oct channel: the code sent, the code that was needed, and the volts it can reach
  for (int c = 0; c < 2; c++) {
    const auto d = voct::lastCodeOf(c);
    j += (c ? ",[" : ",\"voct_dac\":[[") + String(d.code()) + "," + String(d.wanted) + "," +
         String(voct::reachable(c, false), 4) + "," + String(voct::reachable(c, true), 4) + "]";
  }
  j += "]";
  j += ",\"swap\":" + String(voct::swapped() ? "true" : "false");
  j += ",\"smp\":" + String(sampler::playing()) + ",\"smp_under\":" + String(voct::audioUnderruns()) +
       ",\"smp_why\":\"" + String(voct::audioWhy()) + "\",\"smp_idle\":" + String(voct::audioIdleLate()) + ",\"smp_gap_ms\":" + String(voct::audioWorstGapMs()) +
       ",\"smp_load\":" + String(voct::audioLoadPeak()) + ",\"smp_max\":" + String(sampler::limit()) +
       ",\"smp_rate\":" + String(voct::audioRate()) + ",\"smp_fail\":" + String(voct::audioFailed() ? 1 : 0);  // v3.23, bit n = pad n sounds
  j += ",\"rec\":" + String(modengine::live().rec) + ",\"drum_takes\":" + String(modengine::drumTakes()) +
       ",\"drum_pat\":" + String(modengine::live().drumPat + 1);  // v3.25, v3.26
  j += ",\"sht\":" + String(e.shtOk ? "true" : "false");
  j += ",\"temp\":" + num(e.shtOk ? e.tempC : NAN, 2);
  j += ",\"rh\":" + num(e.shtOk ? e.rh : NAN, 1);
  j += ",\"time\":" + String((uint32_t)now);
  j += ",\"time_ok\":" + String(now > 1700000000 ? "true" : "false");
  {  // v3.53: the 24-hour test, short, for the phone app
    const octdrift::Status t = octdrift::status();
    j += ",\"test\":{\"on\":" + String(t.state == octdrift::State::Running ? 1 : 0) + ",\"keys\":" + String((int)t.cfg.keys) +
         ",\"elapsed\":" + String(t.elapsedS) + ",\"duration\":" + String(t.cfg.durationS) + ",\"done\":" + String(t.done) +
         ",\"planned\":" + String(octdrift::planned(t.cfg)) + ",\"failed\":" + String(t.failed) + "}";
  }
  j += ",\"uptime\":" + String(millis() / 1000);
  j += ",\"fs_used\":" + String((uint32_t)datalog::fsUsed());
  j += ",\"fs_total\":" + String((uint32_t)datalog::fsTotal());
  j += ",\"oldest\":" + String(datalog::oldestTime());
  j += ",\"records\":" + String(datalog::recordCount());
  j += ",\"sd\":" + String(datalog::sdPresent() ? "true" : "false");
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"heap\":" + String((unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) + ",\"heap_min\":" + String((unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)) + ",\"wifi\":\"" + String(wifinet::diag().c_str()) + "\"" + ",\"boot_heap\":\"" + String(bootHeap.c_str()) + "\"";
  ui_task::Info si = ui_task::info();
  j += ",\"bt\":\"" + String(blelink::stateName()) + "\"";
  j += ",\"fw\":\"" + String(FW_VERSION) + "\",\"last_start\":\"" + crash::resetReason() + "\"";
  {  // MIDI input check: bytes = anything at all, msgs = notes etc. on our channel
    modengine::Live ml = modengine::live();
    j += ",\"midi\":{\"bend\":" + String(ml.bend, 3) + ",\"bytes\":" + String(ml.midiBytes) + ",\"msgs\":" + String(ml.midiMessages) +
         ",\"last_ch\":" + String(ml.midiLastCh) + ",\"cc\":" + String(ml.lastCc) +
         ",\"cc_val\":" + String(ml.lastCcVal) +
         ",\"age_ms\":" + (ml.midiBytes ? String(ml.midiAgeMs) : String("null")) + "}";
    // Engine timing: is anything holding up the 1 kHz engine (sequencer "hangs")?
    j += ",\"engine\":{\"load\":" + String(ml.load) + ",\"tick_us\":" + String(ml.tickUs) + ",\"gap_us\":" + String(ml.gapUs) +
         ",\"late\":" + String(ml.lateTicks) + ",\"parts\":[";
    uint32_t parts[10];  // the slowest time of each part of a tick in the last second (secMark)
    modengine::sectionUs(parts);
    for (int k = 0; k < 10; k++) j += String(k ? "," : "") + String(parts[k]);
    j += "],\"avg\":[";  // v3.60.1 the average of each part, and how many rounds a second it really does
    modengine::sectionUs(parts, true);
    for (int k = 0; k < 10; k++) j += String(k ? "," : "") + String(parts[k]);
    uint32_t avgUs, rate, missed;
    modengine::engineStats(avgUs, rate, missed);
    j += "],\"rate\":" + String(rate) + "}";
    // Sequencer / clock, for the step highlight on the Sequencer tab
    j += ",\"seq\":{\"running\":" + String(ml.clockRunning ? "true" : "false") + ",\"step\":" + String(ml.seqStep) +
         ",\"step2\":" + String(ml.seqStep2) + ",\"bank\":" + String(ml.seqBank[0] + 1) +
         ",\"bank2\":" + String(ml.seqBank[1] + 1) +
         ",\"run_in\":" + String(ml.seqRunIn) + ",\"keys\":" + String(ml.keysDown) +
         ",\"pedal\":" + String(ml.pedal ? "true" : "false") +
         ",\"note\":" + String(ml.seqNote) + ",\"bpm\":" + String(ml.bpm, 2) +
         ",\"ext\":" + String(ml.clockExt ? "true" : "false") + ",\"walk\":[";
    // v3.55 [count, how far into it, ms per count, steps, direction]: the app counts along between two answers
    for (int q = 0; q < 2; q++) {
      const Sequencer::Walk &w = ml.walk[q];
      j += String(q ? ",[" : "[") + String((long)w.n) + "," + String(w.phase, 2) + "," + String(w.ms, 2) + "," + String(w.steps) + "," + String(w.dir) + "]";
    }
    j += "]}";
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
  Live *copy = ring().copy;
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
    for (int i = 0; i < n; i++) copy[i] = ring().v[ch][(start + i) % LIVE];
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
  voct::Busy busy("history");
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
      if (r.ch[c].hz > 0 && !(r.ch[c].flags & datalog::flag::SWEEP)) {  // not the notes of the multi-octave test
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
  // Named after the days that are IN it (UTC). Until v3.37.3 it had the time of the download, so a
  // file with only 21 December was called ..._20261223.
  const uint32_t first = logDayOf(max(from, datalog::oldestTime())), last = logDayOf(min(to, (uint32_t)time(nullptr)));
  char fname[80];
  if (first >= last) snprintf(fname, sizeof fname, "attachment; filename=\"driftlog_%u.csv\"", (unsigned)first);
  else snprintf(fname, sizeof fname, "attachment; filename=\"driftlog_%u_to_%u.csv\"", (unsigned)first, (unsigned)last);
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

// v3.56 the log for the phone app, one line per minute: see logpart.h
static void handleLog() {
  voct::Busy busy("log for the app");
  const uint32_t from = strtoul(server.arg("from").c_str(), nullptr, 10);
  const logpart::Range r = logpart::range(from, datalog::oldestTime(), time(nullptr));
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/plain", "");
  std::string chunk;
  chunk.reserve(1600);
  logpart::Minutes m;
  if (r.to > r.from)
    datalog::forEach(r.from + 1, r.to, [&](const datalog::Record &x) {
      m.add(x, datalog::flag::MOVING | datalog::flag::OUTRANGE | datalog::flag::SWEEP, chunk);
      if (chunk.size() < 1400) return;
      server.sendContent(chunk.data(), chunk.size());
      chunk.clear();
    });
  m.finish(chunk);
  chunk += logpart::lastLine(r);
  server.sendContent(chunk.data(), chunk.size());
  server.sendContent("");
}

static void handleDays() {
  voct::Busy busy("day list");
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
  if (has("margin_mv")) voct::setMargin(f("margin_mv") / 1000);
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
    if (has("octave")) t.setOctave(server.arg("octave").toInt());
    if (has("zeronote")) {
      if (!voct::bipolar()) {
        server.send(409, "text/plain", "at 0..10 V the 0 V note belongs to the patch (MIDI)");
        return;
      }
      t.setZeroNote(server.arg("zeronote").toInt());
    }
    if (has("lin")) t.setLin(server.arg("lin") == "1");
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
  crash::addRoutes(server);
  server.on("/api/live", handleLive);
  server.on("/api/hist", handleHist);
  server.on("/api/days", handleDays);
  server.on("/api/log", HTTP_GET, handleLog);
  server.on("/log.csv", handleCsv);
  server.on("/api/set", HTTP_POST, handleSet);
  server.on("/api/erase", HTTP_POST, handleErase);
  webpatch::begin(server);
  sampler::addRoutes(server);  // /api/samples: drum samples on the card
  wifinet::addRoutes(server);  // /wifi: saved networks, scan, add
  // Screen wiring test: open http://<ip>/api/screentest in a browser, the screen flashes R/G/B/W
  server.on("/api/screentest", [] {
    ui_task::testPattern();
    server.send(200, "text/plain", "screen test started: red, green, blue, white, black");
  });
  // v3.35.1: restart into rescue mode, for a firmware upload (POST only, so that no browser does it by accident)
  server.on("/api/rescue", HTTP_POST, [] {
    server.send(200, "text/plain", "restarting");
    server.client().flush();
    delay(300);  // let the answer leave first
    restartToRescue();
  });
  webupdate::addRoutes(server, freezeForUpdate);  // stops everything while it writes  // /update: firmware in the browser
  server.begin();
}

// v3.15.8 diagnostics: how long one handleClient() took at most (one request = one call), and
// which address that was, plus the last address asked for. Shown on Menu > System > WiFi.
static volatile uint32_t maxHandlerMs = 0;
static char maxUri[24] = "-", lastUri[24] = "-";
void loop() {
  uint32_t t = millis();
  server.handleClient();
  sampler::loop();   // v3.23 reads the samples a new patch needs
  webpatch::loop();  // v3.20 patch loads asked for from the panel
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
