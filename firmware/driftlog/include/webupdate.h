// webupdate.h - firmware upload in the browser: http://<module>/update (v3.15.4)
//
// A failsafe next to OTA: pick firmware.bin (C:\pio-build\driftlog\<env>\firmware.bin) on the page
// and it goes over plain HTTP, so the Windows firewall can't block it the way it can block
// espota's connection back to the PC. Used by the normal web server and by rescue mode.
//
// C++ lesson: an "inline" function in a header. The body lives here, and "inline" tells the
// linker that every .cpp that includes this header shares one copy, instead of complaining
// about the same function being defined twice.
#pragma once
#include <Update.h>
#include <WebServer.h>

namespace webupdate {

static const char UPDATE_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Firmware update</title>
<style>body{font:15px system-ui,sans-serif;margin:24px;max-width:560px;color:#17150f;background:#f4f1ea}
h1{font:600 22px Georgia,serif}button{font:inherit;padding:6px 14px;border:1px solid #17150f;background:#fff;border-radius:3px}
#bar{height:8px;border:1px solid #17150f;margin:14px 0}#fill{height:100%;width:0;background:#c0392b}</style></head><body>
<h1>Firmware update</h1>
<p>Pick <b>firmware.bin</b> from <code>C:\pio-build\driftlog\ota\</code> (made by any PlatformIO build) and press Upload.
The module restarts when it is done.</p>
<input type="file" id="f" accept=".bin"> <button id="go">Upload</button>
<div id="bar"><div id="fill"></div></div><p id="msg"></p>
<script>
document.getElementById('go').addEventListener('click',()=>{
 const f=document.getElementById('f').files[0];if(!f)return;
 const x=new XMLHttpRequest(),d=new FormData();d.append('firmware',f,f.name);
 x.upload.onprogress=e=>{document.getElementById('fill').style.width=(100*e.loaded/e.total)+'%';};
 x.onload=()=>{document.getElementById('msg').textContent=x.responseText;};
 x.onerror=()=>{document.getElementById('msg').textContent='Upload failed (connection lost)';};
 x.open('POST','/update');x.send(d);});
</script></body></html>)HTML";

// before: called right before writing starts (e.g. stop the control task, flush the log)
inline void addRoutes(WebServer &server, void (*before)() = nullptr) {
  static WebServer *srv = &server;
  static void (*hook)() = before;
  server.on("/update", HTTP_GET, [] { srv->send_P(200, "text/html", UPDATE_PAGE); });
  server.on(
      "/update", HTTP_POST,
      [] {  // after the whole file came in
        bool ok = !Update.hasError();
        srv->send(200, "text/plain", ok ? "OK - restarting with the new firmware" : "FAILED - the old firmware stays");
        delay(500);
        ESP.restart();  // also on failure: the module was stopped for the update
      },
      [] {  // called for every piece of the file
        HTTPUpload &u = srv->upload();
        if (u.status == UPLOAD_FILE_START) {
          if (hook) hook();
          Serial.printf("web update: %s\n", u.filename.c_str());
          Update.begin(UPDATE_SIZE_UNKNOWN);
        } else if (u.status == UPLOAD_FILE_WRITE) {
          Update.write(u.buf, u.currentSize);
        } else if (u.status == UPLOAD_FILE_END) {
          Update.end(true);  // true = size is what came in
          Serial.printf("web update: %u bytes, %s\n", (unsigned)u.totalSize, Update.hasError() ? "error" : "ok");
        }
      });
}

}  // namespace webupdate
