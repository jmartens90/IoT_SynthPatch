// wifinet.cpp - see wifinet.h.
//
// C++ lesson: the state machine. loop() is called thousands of times a second and must never
// wait, so instead of "connect, wait 15 s, try the next one" the code remembers WHERE it is
// (st, tryIdx, since) and on every call only checks whether it is time for the next step.
#include "logo_svg.h"
#include "wifinet.h"

#include <DNSServer.h>
#include <Preferences.h>
#include <WiFi.h>

#include <algorithm>

#include <esp_heap_caps.h>

#include "blelink.h"
#include "secrets.h"

namespace wifinet {

const char *const AP_SSID = "SynthPatch-Setup";
const char *const AP_PASS = "synthpatch";

struct Net {
  std::string ssid, pass;
};

static SemaphoreHandle_t mtx;  // guards nets, scanList and the requests below
struct Lock {
  Lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mtx); }
};
static std::vector<Net> nets;                                 // saved networks
static std::vector<std::pair<std::string, int>> scanList;    // last scan, strongest first
static bool scanBusy = false, scanWanted = false;
static std::string wantConnect;                               // a request from the UI / web
static volatile State st = State::Off;
static volatile bool apOn = false;
static std::string curSsid;
static DNSServer dns;
static volatile uint32_t nDrops = 0, nBegins = 0;  // diagnostics, see diag()
static volatile uint8_t lastReason = 0;

// The networks to try, in order, and where we are
static std::vector<Net> tryList;
static size_t tryIdx = 0;
static uint32_t since = 0;      // when the current step started (millis)
static uint32_t lostAt = 0;     // when the connection dropped (0 = not lost)
static uint32_t lastLook = 0;   // hotspot: last look for a known network
static uint32_t apCloseAt = 0;  // connected while the hotspot is open: close it at this time

static constexpr uint32_t TRY_MS = 20000;      // per network (a weak signal needs longer)
static constexpr uint32_t LOST_MS = 30000;     // connection gone this long -> look again
static constexpr uint32_t LOOK_MS = 60000;     // hotspot: look for known networks this often

// ---------------------------------------------------------------- saved networks (flash)
static void saveNets() {
  Preferences p;
  if (!p.begin("wifi", false)) return;
  p.putUChar("n", (uint8_t)nets.size());
  for (size_t i = 0; i < nets.size(); i++) {
    p.putString(("s" + std::to_string(i)).c_str(), nets[i].ssid.c_str());
    p.putString(("p" + std::to_string(i)).c_str(), nets[i].pass.c_str());
  }
  p.end();
}

static void loadNets() {
  Preferences p;
  bool have = false;
  if (p.begin("wifi", true)) {
    int n = p.getUChar("n", 0xFF);
    if (n != 0xFF) {
      have = true;
      for (int i = 0; i < n && i < MAX_NETS; i++) {
        String s = p.getString(("s" + std::to_string(i)).c_str(), "");
        String pw = p.getString(("p" + std::to_string(i)).c_str(), "");
        if (s.length()) nets.push_back({s.c_str(), pw.c_str()});
      }
    }
    p.end();
  }
  // First boot with this firmware: start with the network from secrets.h
  if (!have && strcmp(WIFI_SSID, "your-ssid") != 0) {
    nets.push_back({WIFI_SSID, WIFI_PASS});
    saveNets();
  }
}

// ---------------------------------------------------------------- hotspot
static void apStart() {
  if (apOn) return;
  WiFi.mode(WIFI_AP_STA);  // the hotspot, and still able to scan / join
  WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());  // every name -> this module, so phones show the setup page
  apOn = true;
  lastLook = millis();
  Serial.printf("wifi: hotspot %s (password %s), http://%s/wifi\n", AP_SSID, AP_PASS,
                WiFi.softAPIP().toString().c_str());
}

static void apStop() {
  if (!apOn) return;
  dns.stop();
  // softAPdisconnect(true) already switches the AP part off and leaves the station connected.
  // (3.10-3.15 also called WiFi.mode(WIFI_STA) here: changing the mode again can leave the
  // station "connected" without a working network, so that's gone.)
  WiFi.softAPdisconnect(true);
  apOn = false;
  Serial.println("wifi: hotspot closed");
}

// ---------------------------------------------------------------- connecting
// Builds the list to try from a scan: the saved networks that are in range, strongest first.
static void buildTryList(int found) {
  tryList.clear();
  std::vector<std::pair<int, Net>> c;
  {
    Lock lk;
    for (const auto &n : nets) {
      int best = -1000;
      for (int i = 0; i < found; i++)
        if (WiFi.SSID(i) == n.ssid.c_str()) best = std::max(best, (int)WiFi.RSSI(i));
      if (best > -1000) c.push_back({best, n});
    }
  }
  std::sort(c.begin(), c.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
  for (auto &x : c) tryList.push_back(x.second);
  // Then the saved networks the scan did NOT see (v3.14.1): a hidden network, or one the scan
  // simply missed, is still tried before the hotspot opens. 3.10-3.14 skipped those, so a module
  // that joined fine with WiFi.begin before could end up in the hotspot instead.
  {
    Lock lk;
    for (const auto &n : nets) {
      bool seen = std::any_of(tryList.begin(), tryList.end(), [&](const Net &t) { return t.ssid == n.ssid; });
      if (!seen) tryList.push_back(n);
    }
  }
  tryIdx = 0;
}

// Keeps the last scan for the screen and the web page.
static void keepScan(int found) {
  std::vector<std::pair<std::string, int>> l;
  for (int i = 0; i < found; i++) {
    std::string s = WiFi.SSID(i).c_str();
    if (s.empty()) continue;  // hidden network
    auto it = std::find_if(l.begin(), l.end(), [&](const auto &x) { return x.first == s; });
    if (it == l.end()) l.push_back({s, WiFi.RSSI(i)});
    else it->second = std::max(it->second, (int)WiFi.RSSI(i));  // same name, several routers
  }
  std::sort(l.begin(), l.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
  Lock lk;
  scanList = l;
  scanBusy = false;
}

static void tryNext() {
  if (tryIdx >= tryList.size()) {  // nothing (more) to try
    st = State::Hotspot;
    apStart();
    return;
  }
  const Net &n = tryList[tryIdx++];
  Serial.printf("wifi: trying %s\n", n.ssid.c_str());
  nBegins++;
  WiFi.begin(n.ssid.c_str(), n.pass.c_str());  // the same call as 3.9 (3.15.2's extras removed)
  st = State::Connecting;
  since = millis();
}

void begin() {
  mtx = xSemaphoreCreateMutex();
  // Count every drop of the station, with its reason, for the WiFi page
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    nDrops++;
    lastReason = info.wifi_sta_disconnected.reason;
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  loadNets();
  // v3.15.4: start EXACTLY like 3.9 did (that version never lost the network): station mode,
  // no power save, then join the first saved network straight away - no scan first. Only
  // when that fails within 20 s does the scan / next network / hotspot logic start.
  WiFi.mode(WIFI_STA);
  // Power save makes OTA stall. But with Bluetooth on it must be on: they take turns on one radio,
  // and the WiFi driver stops the whole module without it.
  WiFi.setSleep(blelink::enabled());
  WiFi.setHostname("synthpatch");
  WiFi.setAutoReconnect(true);
  tryList.clear();
  {
    Lock lk;
    tryList = nets;  // saved order: the network from secrets.h is first
  }
  tryIdx = 0;
  tryNext();
  uint32_t t0 = millis();
  while (!WiFi.isConnected() && millis() - t0 < TRY_MS) delay(200);
  loop();  // connected -> Connected; not -> the state machine tries the next one / hotspot
}

void radioOn() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("synthpatch");
  tryList.clear();
  {
    Lock lk;
    tryList = nets;
  }
  tryIdx = 0;
  tryNext();
}

void radioOff() {
  apStop();
  st = State::Off;
}

void loop() {
  if (st == State::Off) return;
  if (apOn) dns.processNextRequest();
  uint32_t now = millis();

  // 0. v3.15.3: the station can come up on its own (the ESP keeps retrying the last network in
  //    the background), also while this state machine thinks it is in the hotspot or still
  //    trying. Before, it then stayed "Hotspot": every minute it scanned and called WiFi.begin()
  //    again, which dropped the working connection each time. That was the bug where the module
  //    worked for a short while after a restart and then became unreachable.
  bool up = WiFi.isConnected();
  if (up && st != State::Connected) {
    st = State::Connected;
    curSsid = WiFi.SSID().c_str();
    lostAt = 0;
    Serial.printf("wifi: on %s, http://%s/\n", curSsid.c_str(), WiFi.localIP().toString().c_str());
    if (apOn) apCloseAt = now + 30000;  // leave the hotspot open a moment: the phone sees "connected"
  }

  // 1. A finished background scan
  int sc = WiFi.scanComplete();
  if (sc >= 0) {
    keepScan(sc);
    if (!up) {  // only when not connected: looking for a known network
      buildTryList(sc);
      WiFi.scanDelete();
      if (!tryList.empty()) tryNext();
      else if (!apOn) {
        st = State::Hotspot;
        apStart();
      }
    } else {
      WiFi.scanDelete();
    }
  } else if (sc == WIFI_SCAN_FAILED) {
    bool want;
    {
      Lock lk;
      want = scanWanted;
      scanWanted = false;
    }
    if (want) {
      WiFi.scanNetworks(true);  // async: the result comes in a later loop()
      Lock lk;
      scanBusy = true;
    }
  } else if (sc == WIFI_SCAN_RUNNING) {
    // still scanning
  }

  // 2. A request to join a network (added on the web or the module)
  std::string req;
  {
    Lock lk;
    req.swap(wantConnect);
  }
  if (!req.empty()) {
    tryList.clear();
    {
      Lock lk;
      for (auto &n : nets)
        if (n.ssid == req) tryList.push_back(n);
    }
    tryIdx = 0;
    if (!tryList.empty()) {
      WiFi.disconnect();
      tryNext();
    }
  }

  // 3. The state machine (Connected is set in step 0)
  switch (st) {
    case State::Connecting:
      if (now - since > TRY_MS) {
        bool scanning;
        {
          Lock lk;
          scanning = scanBusy || scanWanted;
        }
        if (tryIdx < tryList.size()) tryNext();
        else if (scanning) since = now;  // a scan decides what to try next: wait for it
        else if (!apOn) {
          st = State::Hotspot;
          apStart();
        } else {
          st = State::Hotspot;
        }
      }
      break;
    case State::Connected:
      if (up) {
        lostAt = 0;
        if (apOn && apCloseAt && (int32_t)(now - apCloseAt) > 0) {
          apCloseAt = 0;
          apStop();
        }
      } else {
        if (!lostAt) lostAt = now;
        if (now - lostAt > LOST_MS) {  // gone for good? look for any known network
          Serial.println("wifi: connection lost, looking again");
          curSsid.clear();
          st = State::Connecting;
          since = now;
          tryList.clear();
          tryIdx = 0;
          Lock lk;
          scanWanted = true;
        }
      }
      break;
    case State::Hotspot:
      // Nobody on the hotspot: every minute look whether a known network has come back
      if (!up && now - lastLook > LOOK_MS && WiFi.softAPgetStationNum() == 0) {
        lastLook = now;
        Lock lk;
        scanWanted = true;
      }
      break;
    default:
      break;
  }
}

// ---------------------------------------------------------------- for the screen and the web
State state() { return st; }
bool hotspot() { return apOn; }
std::string ssid() { return st == State::Connected ? curSsid : std::string(); }
std::string apIp() { return WiFi.softAPIP().toString().c_str(); }

std::string diag() {
  // + free internal RAM (kB) and the lowest it has been: a steady fall means a memory leak
  char b[64];
  // ram now / lowest / largest single block (k): fragmentation shows as a small last number
  snprintf(b, sizeof(b), "dr %u r%u ram %u/%u/%uk", (unsigned)nDrops, (unsigned)lastReason,
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  return b;
}

std::vector<std::string> saved() {
  Lock lk;
  std::vector<std::string> l;
  for (auto &n : nets) l.push_back(n.ssid);
  return l;
}

void add(const std::string &ssid, const std::string &pass) {
  if (ssid.empty()) return;
  {
    Lock lk;
    auto it = std::find_if(nets.begin(), nets.end(), [&](const Net &n) { return n.ssid == ssid; });
    if (it != nets.end()) it->pass = pass;  // new password for a known network
    else {
      if ((int)nets.size() >= MAX_NETS) nets.erase(nets.begin());  // full: drop the oldest
      nets.push_back({ssid, pass});
    }
    saveNets();
    wantConnect = ssid;
  }
}

void forget(const std::string &ssid) {
  Lock lk;
  nets.erase(std::remove_if(nets.begin(), nets.end(), [&](const Net &n) { return n.ssid == ssid; }), nets.end());
  saveNets();
}

void connect(const std::string &ssid) {
  Lock lk;
  wantConnect = ssid;
}

void scan() {
  Lock lk;
  if (!scanBusy) scanWanted = true;
  scanBusy = true;
}

bool scanResults(std::vector<std::pair<std::string, int>> &out) {
  Lock lk;
  out = scanList;
  return !scanBusy;
}

// ---------------------------------------------------------------- web: /wifi
static WebServer *srv = nullptr;

static String jsonStr(const std::string &s) {
  String o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c < 0x20) continue;
    o += c;
  }
  return o + "\"";
}

static void apiStatus() {
  const char *names[] = {"off", "connecting", "connected", "hotspot"};
  String j = "{\"state\":\"" + String(names[(int)st]) + "\",\"ssid\":" + jsonStr(ssid()) +
             ",\"ip\":\"" + (WiFi.isConnected() ? WiFi.localIP().toString() : String("")) + "\",\"hotspot\":" +
             (apOn ? "true" : "false") + ",\"ap_ssid\":\"" + AP_SSID + "\",\"ap_ip\":\"" + WiFi.softAPIP().toString() +
             "\",\"saved\":[";
  auto s = saved();
  for (size_t i = 0; i < s.size(); i++) j += (i ? "," : "") + jsonStr(s[i]);
  j += "],\"scan\":[";
  std::vector<std::pair<std::string, int>> l;
  bool done = scanResults(l);
  for (size_t i = 0; i < l.size(); i++) j += String(i ? "," : "") + "{\"ssid\":" + jsonStr(l[i].first) + ",\"rssi\":" + l[i].second + "}";
  j += "],\"scanning\":" + String(done ? "false" : "true") + "}";
  srv->send(200, "application/json", j);
}

static const char WIFI_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>)HTML" BRAND_REST R"HTML( - WiFi</title><style>
:root{color-scheme:light dark;--bg:#f4f1ea;--panel:#fbfaf6;--line:#cfc8ba;--text:#17150f;--dim:#6d685e;--band:#ebe7de}
@media(prefers-color-scheme:dark){:root{--bg:#141311;--panel:#1c1b18;--line:#34312b;--text:#f1ede4;--dim:#9a948a;--band:#121110}}
body{font:15px system-ui,sans-serif;margin:0;background:var(--bg);color:var(--text)}
header{padding:12px 16px;background:var(--band);border-bottom:1px solid var(--line)}
h1{margin:0;white-space:nowrap;line-height:1})HTML" BRAND_CSS R"HTML(
main{padding:12px 16px;max-width:560px}h2{font:600 18px Georgia,serif;margin:22px 0 8px}
.net{display:flex;align-items:center;gap:10px;background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:10px 12px;margin:6px 0;cursor:pointer}
.net:hover{border-color:var(--text)}.net b{flex:1}.bars{font-size:12px;color:var(--dim)}
button,input{background:var(--panel);color:var(--text);border:1px solid var(--line);border-radius:3px;padding:8px 12px;font:inherit}
button.pri{background:var(--text);color:var(--bg);border-color:var(--text)}input{width:100%;margin:6px 0;box-sizing:border-box}
.st{background:var(--panel);border:1px solid var(--line);border-radius:3px;padding:12px}.hint{color:var(--dim);font-size:13px}
a{color:inherit}
</style></head><body><header><h1>)HTML" BRAND_SVG R"HTML(</h1></header><main>
<h2>WiFi</h2>
<div class="st" id="st">&hellip;</div>
<h2>Saved networks</h2><div id="saved"></div>
<h2>Networks in range <button onclick="scan()" style="padding:3px 10px;font-size:12px">scan again</button></h2><div id="scan"></div>
<div id="add" style="display:none"><h2>Join <span id="an"></span></h2>
 <input id="ssid" placeholder="network name"><input id="pass" type="password" placeholder="password">
 <label class="hint"><input type="checkbox" style="width:auto" onchange="pass.type=this.checked?'text':'password'"> show password</label><br><br>
 <button class="pri" onclick="add()">Save and connect</button></div>
<p><button onclick="other()">Add a network that isn't listed</button></p>
<p class="hint">The module remembers up to 8 networks and joins the strongest one in range. If none is there it opens the hotspot <b>SynthPatch-Setup</b> (password <b>synthpatch</b>) and this page is at <b>http://192.168.4.1/wifi</b>.</p>
<p><a href="/patch">&larr; patch editor</a> &middot; <a href="/">drift log</a></p>
</main><script>
const $=id=>document.getElementById(id),esc=s=>s.replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';');
const bars=r=>r>-55?'&#9601;&#9603;&#9605;&#9607;':r>-67?'&#9601;&#9603;&#9605;':r>-78?'&#9601;&#9603;':'&#9601;';
let S={};
async function load(){S=await (await fetch('/api/wifi')).json();
 $('st').innerHTML=S.state=='connected'?`Connected to <b>${esc(S.ssid)}</b><br><span class="hint">open <a href="http://${S.ip}/patch">http://${S.ip}/patch</a></span>`:
  S.state=='connecting'?'Connecting&hellip;':S.state=='hotspot'?`No known network: hotspot <b>${S.ap_ssid}</b> is open (${S.ap_ip})`:'WiFi is off';
 if(S.hotspot&&S.state=='connected')$('st').innerHTML+='<br><span class="hint">The hotspot closes in a moment. Join the same network on this phone/PC to keep using the module.</span>';
 $('saved').innerHTML=S.saved.length?S.saved.map(s=>`<div class="net"><b>${esc(s)}</b><button onclick="con(event,this)" data-s="${esc(s)}">connect</button><button onclick="del(event,this)" data-s="${esc(s)}">forget</button></div>`).join(''):'<p class="hint">none yet</p>';
 $('scan').innerHTML=S.scanning&&!S.scan.length?'<p class="hint">scanning&hellip;</p>':S.scan.map(n=>`<div class="net" onclick="pick(this)" data-s="${esc(n.ssid)}"><b>${esc(n.ssid)}</b><span class="bars">${bars(n.rssi)} ${n.rssi} dBm</span>${S.saved.includes(n.ssid)?'<span class="hint">saved</span>':''}</div>`).join('');}
function pick(e){$('add').style.display='';$('ssid').value=e.dataset.s;$('an').textContent=e.dataset.s;$('pass').focus();}
function other(){$('add').style.display='';$('ssid').value='';$('an').textContent='a network';$('ssid').focus();}
const post=u=>fetch(u,{method:'POST'});
async function add(){const s=$('ssid').value.trim();if(!s)return;await post(`/api/wifi/add?ssid=${encodeURIComponent(s)}&pass=${encodeURIComponent($('pass').value)}`);$('add').style.display='none';$('pass').value='';
 $('st').innerHTML='Saved. Connecting to <b>'+esc(s)+'</b>&hellip; If this device was on the hotspot, join that network too and open the module again.';setTimeout(load,4000);}
async function del(ev,b){ev.stopPropagation();if(confirm('Forget '+b.dataset.s+'?')){await post('/api/wifi/forget?ssid='+encodeURIComponent(b.dataset.s));load();}}
async function con(ev,b){ev.stopPropagation();await post('/api/wifi/connect?ssid='+encodeURIComponent(b.dataset.s));setTimeout(load,3000);}
async function scan(){await post('/api/wifi/scan');setTimeout(load,300);setTimeout(load,4000);}
load();scan();setInterval(load,5000);
</script></body></html>)HTML";

void addRoutes(WebServer &server) {
  srv = &server;
  server.on("/wifi", [] { srv->send_P(200, "text/html", WIFI_PAGE); });
  server.on("/api/wifi", apiStatus);
  server.on("/api/wifi/scan", HTTP_POST, [] {
    scan();
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/wifi/add", HTTP_POST, [] {
    std::string s = srv->arg("ssid").c_str(), p = srv->arg("pass").c_str();
    if (s.empty() || s.size() > 32 || p.size() > 63) return srv->send(400, "text/plain", "name 1..32, password up to 63 characters");
    add(s, p);
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/wifi/forget", HTTP_POST, [] {
    forget(srv->arg("ssid").c_str());
    srv->send(200, "text/plain", "ok");
  });
  server.on("/api/wifi/connect", HTTP_POST, [] {
    connect(srv->arg("ssid").c_str());
    srv->send(200, "text/plain", "ok");
  });
  // Phones check these addresses when they join a network; answering with the setup page makes
  // them open it by themselves ("sign in to network").
  for (const char *u : {"/generate_204", "/gen_204", "/hotspot-detect.html", "/connecttest.txt", "/ncsi.txt", "/fwlink"}) {
    server.on(u, [] {
      if (!apOn) return srv->send(404, "text/plain", "");
      srv->sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/wifi");
      srv->send(302, "text/plain", "");
    });
  }
}

}  // namespace wifinet
