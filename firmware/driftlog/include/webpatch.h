// The Sequencer / Outputs / Patches web page and its REST API (see webpatch.cpp for the list).
#pragma once
#include <WebServer.h>

namespace webpatch {
void begin(WebServer &server);  // adds the routes; call before server.begin()
}
