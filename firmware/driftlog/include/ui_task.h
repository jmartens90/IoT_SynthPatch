// The screen task: reads the encoder and the menu buttons, runs the menu (ui.h), draws it,
// switches the screen off and on, and keeps the settings in flash.
//
//   encoder turn  = move / change a value      SW12 (upper) = back
//   encoder push  = open / start-stop editing  SW13 (lower) = home, hold 1 s = screen off/on
//   screen off: any turn or button wakes it (that first touch only wakes, it does nothing else)
#pragma once
#include "patch.h"

namespace ui_task {

const patch::Settings &begin();  // loads the settings from flash, starts the screen
void start();                    // starts the task (after modengine::begin)
patch::Settings settings();      // a copy of the current settings

// The WiFi mode chosen in the menu; main.cpp's loop applies it (WiFi calls belong there).
patch::WifiMode wifiRequest();

}  // namespace ui_task
