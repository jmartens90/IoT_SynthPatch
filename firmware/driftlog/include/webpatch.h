// The Sequencer / Outputs / Patches web page and its REST API (see webpatch.cpp for the list).
#pragma once
#include <WebServer.h>

#include <string>
#include <vector>

namespace webpatch {
void begin(WebServer &server);  // adds the routes; call before server.begin()
void loop();                    // v3.20: does loads asked for from the panel; call from web::loop()

// v3.20: the patch list for the module's own Patches page: saved patches first, then presets
struct Entry {
  std::string name, cat;
  bool preset;
  int index;  // preset number (-1 for a saved patch)
};
std::vector<Entry> entries();
void requestLoad(bool preset, int index, const std::string &name);
std::string activeName();  // "" = none, " *" at the end = changed since
}
