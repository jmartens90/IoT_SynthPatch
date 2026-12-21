// Web page + REST API on port 80 (http://synthpatch.local/ or the IP).
//   GET  /                  page: live values, controls, history graphs, download buttons
//   GET  /api/status        current values (JSON)
//   GET  /api/live          last 10 min of 1 s readings (JSON)
//   GET  /api/hist?from=&to=&n=   log binned into n points for the graphs (JSON)
//   GET  /api/days          day files on flash
//   GET  /log.csv?from=&to= the log as CSV (default: everything)
//   POST /api/set?...       mode=hold|free, lock=1, target=Hz, base=V, gain=, maxcorr=V,
//                           bipolar=0|1, chan=0|1, resetcorr=1
//   POST /api/erase?confirm=yes   delete the flash log (SD copy is kept)
#pragma once
#include <Arduino.h>

namespace web {

struct Env {          // latest sensor values, filled in by the control task
  bool shtOk;
  float tempC, rh;
  float vpp, dbfs;
};

void begin();
void loop();
void pushLive(uint32_t t, float hz, float errCents, float corrV);
void setEnv(const Env &e);

}  // namespace web
