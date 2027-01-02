// The screen task: reads the encoder and the menu buttons, runs the menu (ui.h), draws it,
// switches the screen off and on, and keeps the settings in flash.
//
//   encoder turn  = move / change a value      SW12 (upper) = back
//   encoder push  = open / start-stop editing  SW13 (lower) = home, hold 1 s = screen off/on
//   screen off: any turn or button wakes it (that first touch only wakes, it does nothing else)
#pragma once
#include <string>

#include "patch.h"

namespace ui_task {

const patch::Settings &begin();  // loads the settings from flash, starts the screen
void recover();                  // v3.28: settings that were saved on the SD card (after storage::begin)
void start();                    // starts the task (after modengine::begin)
void booting(float part, const char *busy);  // for the loading screen: 0..1, 1 = started. `busy` must be a fixed text
patch::Settings settings();      // a copy of the current settings
// From the web page (another task): replace the patch part of the settings (outputs, V/oct,
// MIDI, clock, sequencer). The ui task applies it at its next frame; screen/WiFi stay as they are.
void requestPatch(const patch::Settings &s);
void requestTool(int tool);  // open a tool on the screen: 1 VCO calibration, 2 piano sweep, 3 oscillator monitor, 4 drift test, 5 the same with 88 keys, 6 thermal validation
// v3.52, for the phone app: the open tool as JSON (toolview.h), and using it
std::string toolJson();
void useTool(const std::string &label, int d);  // d = 0: push that line, else turn its value
void closeTool();
// The settings to edit from the web: a patch sent but not applied yet, else the current ones.
void settingsForEdit(patch::Settings &out);  // the same, into a place of your own (it is 2 KB)

// The WiFi mode chosen in the menu; main.cpp's loop applies it (WiFi calls belong there).
patch::WifiMode wifiRequest();

// Diagnostics (web /api/status "screen", serial "tft")
struct Info {
  bool started;      // task running
  bool canvasOk;     // got the 150 KB for the picture
  bool on;           // screen on (not sleeping)
  uint32_t frames;   // pictures drawn
  uint32_t strips;   // 8-row strips sent to the display
  uint32_t psramKB;  // PSRAM size found at boot (0 = none)
};
Info info();
// v3.72.3 only: is the screen on? Cheap, so the control task may ask it 200 times a second. v3.72 asked info() for it, and
// that one counted the whole PSRAM every time, with the interrupts blocked: the audio input lost one block in six
bool isOn();
void testPattern();  // red, green, blue, white, black for 0.6 s each, sent straight to the display

}  // namespace ui_task
