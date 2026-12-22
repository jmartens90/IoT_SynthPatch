// Web page + REST API on port 80 (http://synthpatch.local/ or the IP).
//   GET  /                  page: live values, controls, history graphs, download buttons
//   GET  /api/status        current values (JSON)
//   GET  /api/live          last 10 min of 1 s readings (JSON)
//   GET  /api/hist?from=&to=&n=   log binned into n points for the graphs (JSON)
//   GET  /api/days          day files on flash
//   GET  /log.csv?from=&to= the log as CSV (default: everything)
//   POST /api/set?ch=0|1&...  mode=hold|free, lock=1, target=Hz, base=V, gain=, maxcorr=V,
//                             resetcorr=1      (ch 0 = J26 -> J23, ch 1 = J28 -> J22)
//   POST /api/set?bipolar=0|1 SW3 position (both outputs)
//   POST /api/erase?confirm=yes   delete the flash log (SD copy is kept)
#pragma once
#include <string>
#include <Arduino.h>

namespace web {

struct Env {          // latest sensor values, filled in by the control task
  bool shtOk;
  float tempC, rh;
  float vpp[2];
};

void begin();
void loop();
// v3.15.8 diagnostics: "web max <ms> <uri> last <uri>"
std::string handlerInfo();
void restartMdns();   // after WiFi was off
void pushLive(int ch, uint32_t t, float hz, float errCents, float corrV);
void setEnv(const Env &e);
Env getEnv();         // for the screen

}  // namespace web
