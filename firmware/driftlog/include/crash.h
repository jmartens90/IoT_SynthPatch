// crash.h - what happened at the last crash? (v3.28.2)
//
// When the firmware crashes, the ESP32 writes a "core dump" to its own flash partition before it
// restarts: which task crashed, where, and the stacks of all tasks. That survives a power cut, and
// until now nobody looked at it. The module has no USB port, so it has to come out over WiFi:
//   /api/crash      a short report in text
//   /api/crash.bin  the whole dump (for espcoredump.py)
//   /api/boots      every start and its reason (bootlog.h, v3.69)
// The addresses only mean something together with the firmware.elf of the build that crashed:
//   xtensa-esp32s3-elf-addr2line -pfiaC -e firmware.elf <addresses>
#pragma once
#include <WebServer.h>
#include <esp_core_dump.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>

#include <memory>

#include "stall.h"
#include "thermstate.h"

namespace crash {

// Why did the module start this time?
inline const char *resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart by the firmware";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "watchdog (interrupts blocked)";
    case ESP_RST_TASK_WDT: return "watchdog (a task kept core 0 busy)";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "supply voltage too low";
    default: return "other";
  }
}

inline void addRoutes(WebServer &server) {
  static WebServer *srv = &server;
  server.on("/api/crash", HTTP_GET, [] {
    char b[160];
    char sha[17] = "";
    esp_ota_get_app_elf_sha256(sha, sizeof(sha));
    snprintf(b, sizeof(b), "last start: %s\nrunning build: %s\n", resetReason(), sha);
    String t = b;
    // on the heap: 200+ bytes, and only needed here
    std::unique_ptr<esp_core_dump_summary_t> s(new esp_core_dump_summary_t());
    if (esp_core_dump_image_check() != ESP_OK || esp_core_dump_get_summary(s.get()) != ESP_OK)
      return srv->send(200, "text/plain", t + "no crash report stored\n" + stall::text());
    snprintf(b, sizeof(b), "\ncrashed build: %.16s\ntask: %.16s\ncause: %u  address: 0x%08x\npc: 0x%08x\n",
             (const char *)s->app_elf_sha256, s->exc_task, (unsigned)s->ex_info.exc_cause,
             (unsigned)s->ex_info.exc_vaddr, (unsigned)s->exc_pc);
    t += b;
    t += "backtrace:";
    for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++) {
      snprintf(b, sizeof(b), " 0x%08x", (unsigned)s->exc_bt_info.bt[i]);
      t += b;
    }
    if (s->exc_bt_info.corrupted) t += " (corrupted)";
    srv->send(200, "text/plain", t + "\n" + stall::text());
  });
  server.on("/api/boots", HTTP_GET, [] { srv->send(200, "text/plain", thermstate::starts().c_str()); });  // v3.69 bootlog.h
  server.on("/api/crash.bin", HTTP_GET, [] {
    size_t addr = 0, size = 0;
    const esp_partition_t *p =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
    if (!p || esp_core_dump_image_get(&addr, &size) != ESP_OK || addr < p->address || size > p->size)
      return srv->send(404, "text/plain", "no crash report stored");
    srv->sendHeader("Content-Disposition", "attachment; filename=crash.bin");
    srv->setContentLength(size);
    srv->send(200, "application/octet-stream", "");
    uint8_t buf[512];
    for (size_t at = 0; at < size; at += sizeof(buf)) {
      const size_t n = size - at < sizeof(buf) ? size - at : sizeof(buf);
      if (esp_partition_read(p, addr - p->address + at, buf, n) != ESP_OK) break;
      srv->client().write(buf, n);
    }
  });
}

}  // namespace crash
