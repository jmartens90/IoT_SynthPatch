// wifinet.h - which WiFi network to join, and a setup hotspot when none of them is there.
//
// The module remembers up to 8 networks (name + password, in the flash, NVS namespace "wifi").
// At boot it scans, joins the strongest one it knows, and if none is in range (or none works)
// it opens its own network:
//     SynthPatch-Setup   password  synthpatch     ->  http://192.168.4.1/wifi
// There you pick a network and type its password; the module joins it and closes the hotspot.
// While the hotspot is open it keeps looking (every minute) for a known network, so after a
// power cut at home it finds the home WiFi again by itself.
//
// Networks can be added on the web page (/wifi) or on the module (Menu -> System -> WiFi -> Add network).
// The network from secrets.h is put in the list the first time, so nothing changes for you.
//
// Threads: loop() runs in the Arduino loop (core 1). The screen task (core 0) and the web server
// only read copies (saved(), scanResults()) or leave requests (add(), scan(), connect()) that
// loop() carries out, so WiFi itself is only touched from one place.
#pragma once
#include <Arduino.h>
#include <WebServer.h>

#include <string>
#include <utility>
#include <vector>

namespace wifinet {

constexpr int MAX_NETS = 8;
extern const char *const AP_SSID;  // "SynthPatch-Setup"
extern const char *const AP_PASS;  // "synthpatch" (WPA2 needs at least 8 characters)

void begin();  // in setup(): scan, join the best known network, or open the hotspot (blocks <= ~30 s)
void loop();   // in loop(): reconnect, look for known networks, hotspot, captive DNS
void radioOn();   // WiFi switched on again from the menu
void radioOff();  // WiFi switched off from the menu (hotspot too)

// State, for the screen and the web page
enum class State : uint8_t { Off, Connecting, Connected, Hotspot };
State state();
bool hotspot();          // the setup hotspot is open (maybe while also connected)
std::string ssid();      // the network it is on ("" = none)
std::string apIp();      // "192.168.4.1"
// Diagnostics for the WiFi page (v3.15.4): how often the station dropped, the last reason code
// (esp_wifi: 2 auth expired, 8 left, 15 4-way handshake timeout, 200 beacon timeout, 201 no AP
// found, ...) and how many times WiFi.begin() was called since boot.
std::string diag();

// Saved networks
std::vector<std::string> saved();
void add(const std::string &ssid, const std::string &pass);  // save, then try it at once
void forget(const std::string &ssid);
void connect(const std::string &ssid);  // try this saved network now

// Scanning: scan() starts one in the background; scanResults() fills `out` with
// (name, dBm) sorted strongest first and returns false while the scan still runs.
void scan();
bool scanResults(std::vector<std::pair<std::string, int>> &out);

void addRoutes(WebServer &server);  // /wifi page + /api/wifi/...

}  // namespace wifinet
