// blelink.h - Bluetooth for the phone app (v3.50). What is said over it: bleproto.h.
//
// Off by default: Bluetooth takes about 50 KB of the internal RAM, and shares one radio with WiFi. The
// choice counts from the next start, because the ESP32 gives that memory away at power-on when it is off.
#pragma once
#include <string>

namespace blelink {

enum class State { Off, NoMemory, Crashed, Waiting, Connected };

bool enabled();         // is it on since this start? WiFi must then use its power save (see wifinet.cpp)
void begin();           // after WiFi and the web page
void loop();            // from loop(): small jobs
bool wanted();          // the setting, for the next start
void setWanted(bool on);
std::string code();     // the 6 digits the app asks for
State state();
const char *stateName();

}  // namespace blelink
