// All DAC outputs. Also parks the other DACs and LEDs at a safe state.
// V/oct outputs: the firmware talks about channel 0 (paired with audio in L, J26) and
// channel 1 (paired with in R, J28). Which jack each one is depends on the pairing below:
//   swapped (default since v3.1): ch 0 -> J22 (DAC8562 B), ch 1 -> J23 (DAC8562 A)
//   straight:                     ch 0 -> J23 (DAC8562 A), ch 1 -> J22 (DAC8562 B)
#pragma once
#include <Arduino.h>
#include "stall.h"
#include "voctcode.h"

namespace voct {

void begin();                  // init bus, DAC8562 (int. ref, gain 2), all CV outs 0 V, LEDs off
void setVolts(int ch, float volts);  // volts at the jack, uses the SW3 setting below
float volts(int ch);                 // last value written
voctcode::Code codeFor(int ch, float volts);  // v3.32: the DAC code for a voltage, and if it clips
voctcode::Code lastCodeOf(int ch);            // the same for the last setVolts(), as it was asked
float margin();                      // v3.33: volts at both ends that measurements leave out (saved)
void setMargin(float volts);
float reachable(int ch, bool top);   // the lowest / highest voltage the codes 0..65535 can give
void setBipolar(bool b);       // must match toggle switch SW3 (both outputs): true = -5..+5 V, false = 0..10 V
bool bipolar();
void setSwapped(bool s);       // V/oct pairing, saved in NVS
bool swapped();
const char *jack(int ch);      // "J22" or "J23" for V/oct channel 0/1
float minVolts();
float maxVolts();

// The 8 CV outputs, index 0..7 = CV1..CV8 on the panel. CV1, 2, 5, 6 are 0..10 V, the others -5..+5 V.
constexpr bool CV_BIPOLAR[8] = {false, false, true, true, false, false, true, true};
void setCv(int i, float volts);  // clamped to the output's range; only sent if the code changed
float cvMin(int i);
float cvMax(int i);
// Audio on a V/oct channel (and on one CV jack, v3.39), for a Noise module. v3.24: hardware (DMA) plays the whole DAC bus
// while a channel is for audio; a task refills a ring of 8.8 ms with what the render function gives.
constexpr uint32_t AUDIO_RATE = 20000;
using AudioRender = bool (*)(float *a, float *b, float *cv, int n);  // fills n samples (-1..+1) per output; false = silence
void audioBegin(AudioRender fn);   // once, at start-up
void audioOn(int ch, bool on);     // true: the jack is for audio; false: back to setVolts()
bool audioIsOn(int ch);
void audioCv(int i);               // CV output i (0..7) plays noise too, -1 = none
bool audioAny();                   // some jack plays noise
uint32_t audioQuietMs();           // how long ago the last sound was (very large = no sound in use)
// Writing the flash stops both processor cores for up to ~45 ms at a time: the CVs stand still and you hear that.
// So only do it when nothing has played for 2 s. v3.65: the engine calls music() while it plays something. Before,
// only samples counted, and the log could interrupt any other patch, once a minute.
void music();
uint32_t musicQuietMs();           // how long ago that was (very large = not since the start)
inline bool flashQuiet() { return audioQuietMs() > 2000 && musicQuietMs() > 2000; }
// Reading the flash pauses the cores too, only shorter. A long read (a day of the log) calls this
// after every KB, so that the sound can be refilled in between.
inline void breathe() {
  // v3.69: on core 0 always a real pause. yield() only lets tasks of the same priority in, never the idle task, and when
  // that one gets no turn for 5 s the watchdog restarts the module. Reading a long drift test did exactly that.
  if (flashQuiet() && xPortGetCoreID() == 1) yield();
  else delay(1);
}
// To find who is to blame: put a Busy on the stack around slow work. When a refill comes too
// late, the name of the work that was going on is kept for /api/status ("smp_why").
extern const char *volatile busyWith;
extern const char *volatile wasBusyWith;  // v3.72.4 the last one that finished, and when
extern volatile uint32_t wasBusyMs;
inline const char *blame() { return *busyWith ? busyWith : millis() - wasBusyMs < 100 ? wasBusyWith : ""; }
struct Busy {
  explicit Busy(const char *what) : what(what), t0(millis()) { busyWith = what; }
  ~Busy() {
    if (millis() - t0 > 400) stall::note(what, millis() - t0, false);  // v3.28.3
    wasBusyWith = what, wasBusyMs = millis();
    if (busyWith == what) busyWith = "";  // another task may have started something since
  }
  const char *what;
  uint32_t t0;
};
const char *audioWhy();
int audioLoad();                   // v3.28: how much of core 0 the sound takes, in % (the last 50 ms)
int audioLoadPeak();               // the highest of the last second
uint32_t audioUnderruns();         // times the task was too late, since boot (should stay 0)
uint32_t audioIdleLate();          // the same, but during silence
uint32_t audioWorstGapMs();        // the longest time between two refills (over ~8 is too late)
uint32_t audioRate();              // samples per second that really go out: 20000, or 0 = off
bool audioFailed();                // the hardware did not start
void audioHalt();                  // off until the restart: used before a firmware update
// Mute LEDs DS4..DS11 (bit 0 = above CV1 ... bit 7 = above CV8)
void setLeds(uint8_t mask);

}  // namespace voct
