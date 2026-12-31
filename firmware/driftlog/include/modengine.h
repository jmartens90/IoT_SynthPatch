// The modulation engine: runs 1000 times a second and makes the CV outputs move.
//
// Every millisecond it
//   1. reads the gate jacks and buttons (74HC165 chain)
//   2. reads MIDI bytes and updates the two voices (voices.h)
//   3. advances each output's LFO or envelope by 1 ms - these are the synth::Lfo and
//      synth::Envelope classes from firmware/synthpatch/lib/engine, the ones with the C++ lessons
//   4. writes the 8 CV DACs and, for V/oct outputs set to a MIDI voice, the V/oct DAC.
//
// The menu changes settings by calling apply() with a new Settings struct. The engine copies
// it and picks it up at its next tick, so the UI never touches the engine's objects directly
// (that would be a data race between two tasks).
#pragma once
#include "song.h"
#include <Arduino.h>

#include "panel.h"
#include "patch.h"
#include "sequencer.h"
#include "switcher.h"
#include "voices.h"

namespace modengine {

struct Live {
  float cv[patch::NUM_OUT];   // volts on each CV jack right now
  uint16_t trig;              // bit n = trigger of module n is high
  uint8_t gates;              // bit n = gate jack n is high
  uint8_t mutes;              // bit n = output n muted
  uint8_t savedMutes;         // the same without what the gate inputs muted (v3.23)
  uint8_t buttons;            // bit n = button n is on (held, latched, ...; v3.20)
  uint16_t eor, eoc;          // bit n = module n's end-of-rise / end-of-cycle gate is high (v3.14)
  VoiceAllocator::Voice voice[VoiceAllocator::MAX_VOICES];
  uint8_t voices;
  uint8_t modWheel;           // 0..127
  float bend;                 // -1..+1
  float voctV[2];             // V/oct volts while MIDI plays them
  float phase[patch::NUM_MODULES];    // LFO phase 0..1 per module (for the screen)
  uint8_t stage[patch::NUM_MODULES];  // envelope stage per module
  float hz[patch::NUM_MODULES];                // LFO rate now (a synced one follows the tempo)
  uint32_t midiMessages;      // counts up with every MIDI message on our channel (activity)
  uint32_t midiBytes;         // every byte on the MIDI input, any channel (is anything coming in?)
  int16_t lastCc;              // the MIDI CC that moved last (-1 = none yet), for "learn"
  uint8_t lastCcVal;
  uint8_t midiLastCh;         // channel (1..16) of the last note/CC/bend message, 0 = none yet
  uint32_t midiAgeMs;         // ms since the last MIDI byte (UINT32_MAX = never)
  uint8_t load;               // v3.60 how full the engine is, in %: 100 = no time left (average of the last second)
  uint32_t tickUs;            // how long one engine tick took (max of the last second)
  uint32_t gapUs;             // longest gap between two ticks in the last second (1000 = on time)
  uint32_t lateTicks;         // ticks that came more than 3 ms late since boot (flash writes ...)
  panel::State panel;         // latest debounced buttons, for the UI
  float bpm;                  // master clock tempo now
  bool clockExt;              // following MIDI clock
  bool clockRunning;
  bool beat;                  // high for the first half of every quarter note
  int seqStep;                // sequencer step now (0..15)
  uint8_t keysDown;           // v3.45.5 MIDI keys held now, and the sustain pedal
  bool pedal;
  uint8_t seqRunIn;           // what the engine has on Run in of sequencer 1 (TRIG_...)
  int seqStep2;               // sequencer 2, -1 = it is off
  Sequencer::Walk walk[2];    // v3.55 how both sequencers walk, for the phone app
  int drumStep;               // drum sequencer step, -1 = not playing
  uint8_t seqBank[2];         // v3.28: the bank that sequencer 1 / 2 plays, 0..7
  uint8_t drumPat;            // v3.26: the pattern that plays, 0..7
  uint8_t drumMuted;          // lanes that are muted now (bits)
  uint8_t drumOut;            // v3.65 drums that are high now (bits)
  uint8_t rec;                // drum recording: 0 = no, 1 = waits for the downbeat, 2 = records
  int recBeat;                // beats until it starts, or beats recorded
  uint8_t noteRec;            // v3.44 note recording: 0 = no, 1 = waits for the bar, 2 = counts, 3 = records
  uint8_t noteBeat, noteBar, noteBars, noteSeq, noteTick;  // beat and bar now, how many bars, sequencer 0 / 1
  uint8_t seqNote;
  bool seqGate;
};

void begin(const patch::Settings &s);  // starts the 1 kHz task
void apply(const patch::Settings &s);  // new settings (thread-safe)
Live live();
// v3.15.7 diagnostics: the slowest time (us) of each of the 10 parts of a tick, last second
void sectionUs(uint32_t out[10], bool average = false);
// v3.15.8: average tick (us), ticks done and ticks more than 0.5 ms late, all in the last second
void engineStats(uint32_t &avgUs, uint32_t &ticksPerSec, uint32_t &missedPerSec);
SongBank &songs();  // the song the sequencer plays in "Song" mode (double-buffered)
void toggleMute(int out);
void setMutes(uint8_t mask);  // at boot: the saved mutes
void keepMutes(uint8_t mask); // a new patch: unmute every output that is not in the mask
// The tuner screen uses the 8 mute LEDs as a meter: -1 = normal (mute LEDs), else a bit mask.
void setLedOverride(int mask);
// VCO calibration: hold all CV outputs at 0 V (the modulators keep running silently).
void setCalMute(bool on);
void setTestHold(bool on);  // v3.47 the multi-octave drift test: CV outs at 0 V, and the V/oct jacks are its own
void setRefHold(int mask);  // v3.68 the tuner's reference has these V/oct jacks (bit 0 = A, 1 = B). CV outs at 0 V too
// v3.23: the CV (0-7) whose "Select its CV" button or gate was pressed since the last call, else -1
int takeSelect(bool &byButton);
// v3.25 drum recording. The pattern is recorded inside the engine; when it is done, the ui task
// takes it from here into the settings (true = there was one).
void run(bool on);       // v3.29: start / stop the clock, so both sequencers, the drums and synced modules
void rewind();           // v3.31: back to the first step, like the Reset input
void drumRecord();        // the same as the Record button
void drumRecordCancel();  // another patch is coming
// v3.44: record MIDI notes into sequencer q (0 / 1), into its chosen bank. Again = stop.
void noteRecord(int q);
bool takeNotes(patch::SeqTake &out, int &q, int &bank);
bool takeDrums(patch::DrumSeqCfg &out, int &pattern);  // pattern = 0..7, the one that was recorded into
void drumPattern(int p);  // v3.26: go to pattern p (0..7) at the next bar
void sequencerBank(int q, int b);  // v3.28: sequencer q (0, 1) goes to bank b (0..7) at the next bar
uint32_t drumTakes();     // counts recordings, so the web page knows when to fetch the new pattern
void setRules(const switcher::Rule *rules);  // v3.52: all switcher::RULES of them
int takePatchGoto();  // v3.38: the patch (0..127) a MIDI program change or a rule asked for, -1 = none
int takePatchStep();  // v3.20: +n / -n Next / Previous patch presses since the last call (then 0)

}  // namespace modengine
