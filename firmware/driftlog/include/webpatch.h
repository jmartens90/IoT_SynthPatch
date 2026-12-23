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
  std::string name, cat, style;  // style: see STYLES in presets.h
  bool preset;
  int index;  // preset number (-1 for a saved patch)
  int slot = -1;  // place in the patch list (0 = first), -1 = not in it
};
std::vector<Entry> entries();
// v3.22: the patch list ("setlist"): the patches that Next / Previous patch step through, in your
// own order. Empty = they step through all patches. Kept in flash (NVS "app"/"setlist").
void toggleInList(bool preset, const std::string &name);  // add at the end, or take out
// v3.43: store the live patch from the module itself (the web task does it a moment later).
// Its category and style are those of the patch it was made from.
void requestSave(const std::string &name);
enum class SaveState : uint8_t { None, Busy, Done, Failed };
SaveState saveState();  // how the last requestSave() went
void requestLoad(bool preset, int index, const std::string &name);
void markModified();       // the patch changed outside this file (a drum recording)
std::string activeName();  // "" = none, " *" at the end = changed since
}
