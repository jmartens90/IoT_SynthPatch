// sampler.h - drum samples on the V/oct jacks (v3.23).
//
// 8 pads (patch::SampleCfg), each with a WAV file, a trigger, a level and a tuning. The files are
// in /samples on the SD card. The ones the current patch uses are copied to PSRAM, because the
// card is much too slow (and too busy with the log and the screen's bus) to play from directly.
//
//   who does what:   engine (1 kHz)  -> trigger()     a gate went up
//                    synth task      -> render()      mixes the playing pads (samplemix.h)
//                    web task        -> loop()        reads files from the card when the patch changes
//
//   GET  /api/samples                 {"sd":..,"free_kb":..,"files":[{"name":..,"bytes":..}],"pads":["ok",...]}
//   POST /api/samples/upload?name=    a WAV file (multipart form, any rate, 8..32 bit)
//   POST /api/samples/delete?name=
//   POST /api/samples/play?pad=1..8   the same as its trigger
#pragma once
#include <WebServer.h>

#include <string>
#include <vector>

#include "patch.h"

namespace sampler {

void begin();                       // before modengine::begin()
void addRoutes(WebServer &server);  // before server.begin()
void loop();                    // from web::loop(): loads what the patch needs
void configure(const patch::SampleCfg *pads, const patch::PadFxCfg *fx, const patch::DistCfg &dist);  // from the current settings
void modulate(int pad, const float *in);       // v3.27: the 4 inputs of a pad (PadIn), source x amount
void modulateDrive(float v);                    // v3.39: the input of the distortion block
// v3.46: noise on an audio jack. out 0 / 1 = V/oct A / B, 2 = the CV jack; level and offset -1..+1.
// Level 0 = no noise there.
void hiss(int out, noise::Type type, float level, float offset);
void trigger(int pad, float velocity);         // 0..1
bool render(float *a, float *b, float *cv, int n);      // for voct::audioBegin
uint8_t playing();                             // bit n = pad n sounds now
int limit();        // v3.28: how many pads may sound together now (8, less when the processor is busy)
std::vector<std::string> files();              // names on the card, without .wav, sorted

}  // namespace sampler
