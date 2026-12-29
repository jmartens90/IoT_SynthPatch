// patch.h - every setting you can change in the menu, in one struct.
//
// The whole Settings struct is saved as one block in the ESP's NVS flash ("app"/"cfg"), so a
// patch survives power cycles and OTA updates. VERSION goes up whenever the layout changes;
// an old block with another version is ignored and the defaults are used instead.
//
// Plain C++ (no Arduino code): the menu and the PC preview tool use it too.
//
// C++ lesson: `enum class` with an explicit underlying type (`: uint8_t`) keeps every choice
// one byte in the saved struct, and `constexpr` arrays of names give the text for the screen.
#pragma once
#include <stdint.h>

#include "distort.h"
#include "noise.h"
#include "wobble.h"

namespace patch {

constexpr int NUM_OUT = 8;  // CV1..CV8 from left to right, GATE n is the jack above CV n

// What a CV output does.
enum class OutMode : uint8_t {
  Off,       // 0 V
  Lfo,       // the free LFO of before v3.45.7. Only in old patches: mergeLfo() turns it into the next one
  LfoGated,  // the LFO. Trigger None = always runs, else from the start of the wave while the trigger is high
  Envelope,  // ADSR, started by the trigger
  Gate,      // copies the trigger: high (10 V, or 5 V on a bipolar output) while it is on
  Velocity,  // MIDI velocity of the trigger's voice, scaled to the output range
  ModWheel,  // MIDI CC1 (mod wheel), scaled to the output range
  Fixed,     // a fixed voltage
  Clock,     // clock pulses at the output's note length (div), 50 % duty
  SeqPitch,  // the sequencer's note at 1 V/oct (12-bit DAC: ~3 cent steps)
  SampleHold,  // v3.16: a new random voltage (offset +- depth) on every trigger, held until the next
  Euclid,      // v3.19: Euclidean rhythm on the clock (RhythmCfg: steps, hits, rotate, chance, ratchet)
  Drums,       // v3.19: a drum part from a map of styles (RhythmCfg: voice, map, fill)
  Logic,       // v3.19: two gates in, one out (RhythmCfg: op, input B, chance, level)
  Noise,       // v3.26: noise in a colour (ExtraCfg::noise) (offset +- depth, a new value every ms), e.g. into an S&H
  MidiPitch,   // v3.35: the note of a MIDI voice at 1 V/oct (the voice = the trigger setting), 12-bit
  Quantizer,   // v3.38: the voltage patched into it, moved to the nearest note of a scale (1 V/oct)
  Wobble,      // v3.40: the voltage patched into it, moving a little up and down at random (wobble.h)
  COUNT
};
constexpr const char *OUT_MODE_NAMES[] = {"Off",       "LFO",     "LFO",       "Envelope",  "Gate",
                                          "Velocity",  "Mod wheel", "Fixed V", "Clock",     "Seq pitch",
                                          "S&H random", "Euclid", "Drums",  "Logic", "Noise",
                                          "MIDI pitch", "Quantizer", "Wobble"};
constexpr float WOBBLE_DEPTH = 0.0125f, WOBBLE_RATE = 0.56f;  // a new one starts with 15 cents, at 33 rpm
constexpr const char *OUT_MODE_SHORT[] = {"off", "LFO", "LFO", "ENV", "GATE", "VEL", "MOD", "FIX", "CLK", "SEQ", "S&H", "EUC", "DRUM", "LOGIC", "NOISE", "PITCH", "QUANT", "WOBBLE"};
static_assert(sizeof(OUT_MODE_NAMES) / sizeof(OUT_MODE_NAMES[0]) == (int)OutMode::COUNT, "a name per mode");
static_assert(sizeof(OUT_MODE_SHORT) / sizeof(OUT_MODE_SHORT[0]) == (int)OutMode::COUNT, "a short name per mode");

// Note lengths, in MIDI clock ticks (24 ticks = one quarter note).
// "." = dotted (1.5x), "T" = triplet (2/3x). Longest first.
constexpr uint16_t DIV_TICKS[] = {384, 192, 96, 72, 64, 48, 36, 32, 24, 18, 16, 12, 9, 8, 6, 4, 3};
constexpr const char *DIV_NAMES[] = {"4 bars", "2 bars", "1/1",  "1/2.", "1/1T",  "1/2",  "1/4.", "1/2T", "1/4",
                                     "1/8.",   "1/4T",   "1/8",  "1/16.", "1/8T", "1/16", "1/16T", "1/32"};
constexpr uint8_t DIV_COUNT = sizeof(DIV_TICKS) / sizeof(DIV_TICKS[0]);
constexpr uint8_t DIV_DEFAULT = 8;  // 1/4
constexpr uint8_t DIV_EIGHTH = 11;  // 1/8
constexpr uint8_t DIV_16TH = 14;

// Where the trigger (gate) of an output comes from.
// 0..7 = gate jack GATE 1..8 (J2..J9), then the MIDI voices.
// "Clock" = the master clock at the output's own note length, "Sequencer" = every sequencer step.
// "V/oct A" / "V/oct B" = whatever plays that jack: the sequencer voice, the MIDI voice, or GATE 1 / GATE 2
// when it is on Drift hold. That is the default for the VCA envelopes on CV1 and CV2.
// v3.14: "CV n end of rise / end of cycle" = the EOR / EOC gate of module n (like on Make Noise
// Maths or a Doepfer A-140): an envelope can start the next one when it finishes (a chain),
// or an LFO can trigger an envelope once per cycle.
constexpr uint8_t TRIG_MIDI1 = 8, TRIG_MIDI2 = 9, TRIG_MIDI_ANY = 10, TRIG_CLOCK = 11, TRIG_SEQ = 12, TRIG_SEQ2 = 13,
                  TRIG_VOCTA = 14, TRIG_VOCTB = 15, TRIG_EOR1 = 16, TRIG_EOC1 = 24, TRIG_AUDIO_L = 32,
                  TRIG_AUDIO_R = 33, TRIG_BTN1 = 34,  // v3.20: the 8 panel buttons
                  TRIG_HIGH1 = 42,  // v3.23: "CV n high" = module n's output is above 1 V, so a
                                    // Drums, Clock or Logic module can trigger a sample or an envelope
                  TRIG_DRUM1 = 50,  // v3.24: the four parts of the first Drums module (kick, snare,
                                    // closed hat, open hat), so one module can play four pads
                  TRIG_DSEQ1 = 54,  // v3.25: the 8 lanes of the drum sequencer (drumseq.h)
                  TRIG_NONE = 62,   // v3.25.1: nothing plugged in, so a new module needs no gate jack
                  TRIG_DOWNBEAT = 63,  // v3.26: the first beat of every bar (BarCfg), then the clock at
                  TRIG_CLKDIV1 = 64,   // fixed note lengths (CLKDIV_TICKS): the outputs of the clock block
                  TRIG_MIDI3 = 72, TRIG_MIDI4 = 73,  // v3.35: 4-voice MIDI
                  TRIG_NOTE1 = 74,     // v3.38: one MIDI key each (IoCfg::note), high while it is down
                  TRIG_PC1 = 78,       // a pulse when a chosen MIDI program change arrives (IoCfg::pc)
                  TRIG_CLKOUT1 = 80,   // the clock block's outputs with a note length you choose (IoCfg::clk)
                  TRIG_MORE1 = 84,     // v3.60: end of rise, end of cycle and "high" of modules 9..16
                  TRIG_COUNT = 108;
// v3.60 A module is not tied to a CV jack any more: there are 8 jacks and 16 modules. Numbers that were
// already in saved patches stay what they are, so the sources of modules 9..16 are at the end of the list.
constexpr int NUM_MODULES = 16, FIRST_MODULES = 8;
constexpr uint8_t trigEor(int m) { return m < FIRST_MODULES ? TRIG_EOR1 + m : TRIG_MORE1 + m - FIRST_MODULES; }
constexpr uint8_t trigEoc(int m) { return m < FIRST_MODULES ? TRIG_EOC1 + m : TRIG_MORE1 + m; }
constexpr uint8_t trigHigh(int m) { return m < FIRST_MODULES ? TRIG_HIGH1 + m : TRIG_MORE1 + m + FIRST_MODULES; }
constexpr int moduleOfTrig(uint8_t t) {  // the module a trigger comes from, -1 = it is not from a module
  return t >= TRIG_EOR1 && t < TRIG_EOR1 + 16 ? (t - TRIG_EOR1) & 7
         : t >= TRIG_HIGH1 && t < TRIG_HIGH1 + 8 ? t - TRIG_HIGH1
         : t >= TRIG_MORE1 && t < TRIG_COUNT ? FIRST_MODULES + ((t - TRIG_MORE1) & 7) : -1;
}
static_assert(trigHigh(NUM_MODULES - 1) + 1 == TRIG_COUNT && moduleOfTrig(trigEoc(12)) == 12, "three sources per module");
constexpr uint16_t CLKDIV_TICKS[] = {384, 48, 24, 12, 6, 3, 8, 4};
static_assert(TRIG_CLKDIV1 + sizeof(CLKDIV_TICKS) / sizeof(CLKDIV_TICKS[0]) == TRIG_MIDI3, "a source per clock output");
// The trigger source of MIDI voice v (0..3), and back (-1 = not a MIDI voice)
constexpr uint8_t trigOfVoice(int v) { return v < 2 ? TRIG_MIDI1 + v : TRIG_MIDI3 + v - 2; }
constexpr int voiceOfTrig(uint8_t t) {
  return t == TRIG_MIDI1 || t == TRIG_MIDI2 ? t - TRIG_MIDI1 : t == TRIG_MIDI3 || t == TRIG_MIDI4 ? t - TRIG_MIDI3 + 2 : -1;
}
// v3.16: "Audio in L / R" = high while the audio on that input is louder than the threshold
// (GateInCfg::audioThr, in volts peak-to-peak). A drum loop or a plucked VCO can start envelopes.
constexpr const char *TRIG_NAMES[] = {
    "Gate 1", "Gate 2", "Gate 3", "Gate 4", "Gate 5", "Gate 6", "Gate 7", "Gate 8", "MIDI voice 1",
    "MIDI voice 2", "MIDI any", "Clock", "Sequencer 1", "Sequencer 2", "V/oct A", "V/oct B",
    "CV 1 end of rise", "CV 2 end of rise", "CV 3 end of rise", "CV 4 end of rise", "CV 5 end of rise",
    "CV 6 end of rise", "CV 7 end of rise", "CV 8 end of rise", "CV 1 end of cycle", "CV 2 end of cycle",
    "CV 3 end of cycle", "CV 4 end of cycle", "CV 5 end of cycle", "CV 6 end of cycle", "CV 7 end of cycle",
    "CV 8 end of cycle", "Audio in L", "Audio in R", "Button 1", "Button 2", "Button 3", "Button 4",
    "Button 5", "Button 6", "Button 7", "Button 8", "CV 1 high", "CV 2 high", "CV 3 high", "CV 4 high",
    "CV 5 high", "CV 6 high", "CV 7 high", "CV 8 high",
    "Drums kick", "Drums snare", "Drums closed hat", "Drums open hat",
    "Drum seq 1", "Drum seq 2", "Drum seq 3", "Drum seq 4", "Drum seq 5", "Drum seq 6",
    "Drum seq 7", "Drum seq 8", "None",
    "Downbeat", "Clock 4 bars", "Clock 1/2", "Clock 1/4", "Clock 1/8", "Clock 1/16", "Clock 1/32", "Clock 1/8T", "Clock 1/16T",
    "MIDI voice 3", "MIDI voice 4", "MIDI note 1", "MIDI note 2", "MIDI note 3", "MIDI note 4",
    "MIDI program 1", "MIDI program 2", "Clock out 1", "Clock out 2", "Clock out 3", "Clock out 4",
    "Module 9 end of rise", "Module 10 end of rise", "Module 11 end of rise", "Module 12 end of rise", "Module 13 end of rise", "Module 14 end of rise", "Module 15 end of rise", "Module 16 end of rise",
    "Module 9 end of cycle", "Module 10 end of cycle", "Module 11 end of cycle", "Module 12 end of cycle", "Module 13 end of cycle", "Module 14 end of cycle", "Module 15 end of cycle", "Module 16 end of cycle",
    "Module 9 high", "Module 10 high", "Module 11 high", "Module 12 high", "Module 13 high", "Module 14 high", "Module 15 high", "Module 16 high"};
// The retrigger input: "None", then the same sources as the trigger (stored as trigger + 1).
constexpr const char *RETRIG_NAMES[] = {
    "None", "Gate 1", "Gate 2", "Gate 3", "Gate 4", "Gate 5", "Gate 6", "Gate 7", "Gate 8", "MIDI voice 1",
    "MIDI voice 2", "MIDI any", "Clock", "Sequencer 1", "Sequencer 2", "V/oct A", "V/oct B",
    "CV 1 end of rise", "CV 2 end of rise", "CV 3 end of rise", "CV 4 end of rise", "CV 5 end of rise",
    "CV 6 end of rise", "CV 7 end of rise", "CV 8 end of rise", "CV 1 end of cycle", "CV 2 end of cycle",
    "CV 3 end of cycle", "CV 4 end of cycle", "CV 5 end of cycle", "CV 6 end of cycle", "CV 7 end of cycle",
    "CV 8 end of cycle", "Audio in L", "Audio in R", "Button 1", "Button 2", "Button 3", "Button 4",
    "Button 5", "Button 6", "Button 7", "Button 8", "CV 1 high", "CV 2 high", "CV 3 high", "CV 4 high",
    "CV 5 high", "CV 6 high", "CV 7 high", "CV 8 high",
    "Drums kick", "Drums snare", "Drums closed hat", "Drums open hat",
    "Drum seq 1", "Drum seq 2", "Drum seq 3", "Drum seq 4", "Drum seq 5", "Drum seq 6",
    "Drum seq 7", "Drum seq 8", "None",  // = trigger 62 + 1: also nothing
    "Downbeat", "Clock 4 bars", "Clock 1/2", "Clock 1/4", "Clock 1/8", "Clock 1/16", "Clock 1/32", "Clock 1/8T", "Clock 1/16T",
    "MIDI voice 3", "MIDI voice 4", "MIDI note 1", "MIDI note 2", "MIDI note 3", "MIDI note 4",
    "MIDI program 1", "MIDI program 2", "Clock out 1", "Clock out 2", "Clock out 3", "Clock out 4",
    "Module 9 end of rise", "Module 10 end of rise", "Module 11 end of rise", "Module 12 end of rise", "Module 13 end of rise", "Module 14 end of rise", "Module 15 end of rise", "Module 16 end of rise",
    "Module 9 end of cycle", "Module 10 end of cycle", "Module 11 end of cycle", "Module 12 end of cycle", "Module 13 end of cycle", "Module 14 end of cycle", "Module 15 end of cycle", "Module 16 end of cycle",
    "Module 9 high", "Module 10 high", "Module 11 high", "Module 12 high", "Module 13 high", "Module 14 high", "Module 15 high", "Module 16 high"};
static_assert(sizeof(RETRIG_NAMES) / sizeof(RETRIG_NAMES[0]) == TRIG_COUNT + 1, "None + a name per trigger source");
static_assert(sizeof(TRIG_NAMES) / sizeof(TRIG_NAMES[0]) == TRIG_COUNT, "a name per trigger source");

constexpr const char *SHAPE_NAMES[] = {"Sine", "Triangle", "Saw", "Square"};  // same order as Lfo.cpp

struct OutCfg {
  OutMode mode;
  uint8_t trigger;  // TRIG_...
  uint8_t shape;    // index into SHAPE_NAMES
  uint8_t div;      // note length for Clock mode, the Clock trigger and a synced LFO (DIV_TICKS)
  float rate;       // LFO Hz
  float depth;      // LFO amplitude, volts (peak, so 2.5 = 5 Vpp)
  float offset;     // LFO offset from the output's centre, volts
  float attack, decay, sustain, release;  // seconds, sustain 0..1
  float peak;       // envelope top, volts
  float fixedV;
  uint8_t sync;     // 1 = LFO rate follows the clock (one cycle per `div`), phase-locked
  uint8_t pad[3];
};

// What a V/oct output does. A goes with IN L, B with IN R; which jack that is depends on the
// pairing setting (default: A = J22, the left jack).
// v3.23 "Samples": the jack plays drum samples from the SD card (see SampleCfg). It took the place
// of the v3.17 oscillator, so a saved patch that used that one now gives a silent sample jack.
enum class VoctFunc : uint8_t { Drift, Voice1, Voice2, Seq, Samples,
                                Seq1, Seq2,  // v3.26: that sequencer, on either jack ("Sequencer" = 1 on A, 2 on B)
                                Voice3, Voice4,  // v3.35
                                Mod1, Mod2, Mod3, Mod4, Mod5, Mod6, Mod7, Mod8,  // v3.38: a module, e.g. a quantizer
                                Mod9, Mod10, Mod11, Mod12, Mod13, Mod14, Mod15, Mod16,  // v3.60
                                COUNT };
constexpr const char *VOCT_FUNC_NAMES[] = {"Drift hold", "MIDI voice 1", "MIDI voice 2", "Sequencer", "Samples",
                                          "Sequencer 1", "Sequencer 2", "MIDI voice 3", "MIDI voice 4",
                                          "Module 1", "Module 2", "Module 3", "Module 4",
                                          "Module 5", "Module 6", "Module 7", "Module 8",
                                          "Module 9", "Module 10", "Module 11", "Module 12", "Module 13", "Module 14", "Module 15", "Module 16"};
static_assert(sizeof(VOCT_FUNC_NAMES) / sizeof(VOCT_FUNC_NAMES[0]) == (int)VoctFunc::COUNT, "a name per function");
// Which module (0..15) a V/oct jack plays, -1 = none
inline int voctModule(VoctFunc f) {
  return f >= VoctFunc::Mod1 && f <= VoctFunc::Mod16 ? (int)f - (int)VoctFunc::Mod1 : -1;
}
// Which MIDI voice (0..3) a V/oct jack plays, -1 = none
inline int voctVoice(VoctFunc f) {
  return f == VoctFunc::Voice1 ? 0 : f == VoctFunc::Voice2 ? 1 : f == VoctFunc::Voice3 ? 2 : f == VoctFunc::Voice4 ? 3 : -1;
}
// Which sequencer voice (1 or 2) V/oct jack o (0 = A, 1 = B) plays, 0 = none
inline int voctSeq(VoctFunc f, int o) {
  return f == VoctFunc::Seq ? o + 1 : f == VoctFunc::Seq1 ? 1 : f == VoctFunc::Seq2 ? 2 : 0;
}

// v3.19: the rhythm and logic modes (rhythm.h). One per output.
//   Euclid: `hits` spread over `steps`, moved by `rotate`, each step = the output's note length
//   Drums:  `voice` (rhythm::VOICE_NAMES) of the style `map` (0..1 walks through the styles),
//           `fill` 0..1 = how busy; the EOR jack output gives the accents
//   Logic:  A = the output's trigger, B = `inB` (a trigger source), `op` = rhythm::OP_NAMES.
//           "Module > level": high while module `inB` (0..7) is above `level` volts
//   chance 0..1 = probability that a hit plays (Euclid, Drums) or a gate passes (Logic chance)
//   ratchet 1..4 = repeats inside one step (Euclid, Drums)
struct RhythmCfg {
  uint8_t steps = 16, hits = 4, rotate = 0, ratchet = 1;
  uint8_t op = 0, inB = 1, voice = 0, pad = 0;
  float chance = 1.0f, map = 0.0f, fill = 0.4f, level = 2.5f;
};

// The master clock
enum class ClockSrc : uint8_t { Internal, Midi, COUNT };
constexpr const char *CLOCK_SRC_NAMES[] = {"Internal", "MIDI, else int."};
constexpr const char *SEQ_SOURCE_NAMES[] = {"16 steps", "Song"};
constexpr const char *SEQ_DIR_NAMES[] = {"Forward", "Backward", "Ping-pong", "Random"};

// Playing the sequence live (v3.7): change these while it runs and the next step follows.
// Added at the end of Settings, so settings saved by an older firmware still load.
struct PlayCfg {
  int8_t transpose = 0;   // semitones, -24..+24, on both voices
  uint8_t direction = 0;  // SEQ_DIR_NAMES
  uint8_t keyTranspose = 0;  // 1 = a MIDI key transposes the sequence (C4 = no change)
  uint8_t pad = 0;
};
// Internal cables (v3.10): a source moves one parameter of one CV module, on top of the value
// its knob sets:  value = knob + amount x source.
// Sources: a MIDI CC (0..1), another CV output (its volts / 5, so a +-5 V LFO = -1..+1),
// the mod wheel or a voice's velocity (0..1), pitch bend (-1..+1).
// amount is in the parameter's own unit: Hz, V, ms, % (sustain).
constexpr int NUM_MODS = 24, FIRST_MODS = 8;  // v3.60: 24 cables, it was 8
// CV 1..8 = the voltage on that JACK; Module 1..8 = that module's main output (v3.14, also
// when it plays no jack or a different one).
enum class ModSrc : uint8_t { Off, Cc, Cv1, Cv2, Cv3, Cv4, Cv5, Cv6, Cv7, Cv8, ModWheel, Vel1, Vel2, Bend,
                              Mod1, Mod2, Mod3, Mod4, Mod5, Mod6, Mod7, Mod8,
                              AudioL, AudioR,  // v3.16: envelope follower of an audio input, 0..1 (10 Vpp = 1)
                              Btn1, Btn2, Btn3, Btn4, Btn5, Btn6, Btn7, Btn8,  // v3.20: 1 while held / latched
                              Gate1, Gate2, Gate3, Gate4, Gate5, Gate6, Gate7, Gate8,  // v3.21: 1 while the gate is high
                              // v3.27, notes: 0 = C3 (note 48), 1 = five octaves up. So with an amount
                              // of 60 semitones a sample plays them in tune
                              PitchSeq1, PitchSeq2, PitchMidi1, PitchMidi2,
                              Vel3, Vel4, PitchMidi3, PitchMidi4,  // v3.35
                              // v3.38: outputs with a MIDI CC you choose (IoCfg::cc). 1-4 are on the
                              // MIDI block, 5-12 on the MIDI CC block
                              CcOut1, CcOut2, CcOut3, CcOut4, CcOut5, CcOut6, CcOut7, CcOut8,
                              CcOut9, CcOut10, CcOut11, CcOut12,
                              Mod9, Mod10, Mod11, Mod12, Mod13, Mod14, Mod15, Mod16,  // v3.60
                              COUNT };
constexpr const char *MOD_SRC_NAMES[] = {"Off",  "MIDI CC", "CV 1",      "CV 2",       "CV 3",
                                         "CV 4", "CV 5",    "CV 6",      "CV 7",       "CV 8",
                                         "Mod wheel", "Velocity 1", "Velocity 2", "Pitch bend",
                                         "Module 1", "Module 2", "Module 3", "Module 4",
                                         "Module 5", "Module 6", "Module 7", "Module 8",
                                         "Audio L level", "Audio R level", "Button 1", "Button 2",
                                         "Button 3", "Button 4", "Button 5", "Button 6", "Button 7",
                                         "Button 8", "Gate 1", "Gate 2", "Gate 3", "Gate 4",
                                         "Gate 5", "Gate 6", "Gate 7", "Gate 8",
                                         "Sequencer 1 pitch", "Sequencer 2 pitch", "MIDI 1 pitch",
                                         "MIDI 2 pitch", "Velocity 3", "Velocity 4", "MIDI 3 pitch", "MIDI 4 pitch",
                                         "CC out 1", "CC out 2", "CC out 3", "CC out 4", "CC out 5", "CC out 6",
                                         "CC out 7", "CC out 8", "CC out 9", "CC out 10", "CC out 11", "CC out 12",
                                         "Module 9", "Module 10", "Module 11", "Module 12", "Module 13", "Module 14", "Module 15", "Module 16"};
constexpr ModSrc modSrcOf(int m) { return (ModSrc)(m < FIRST_MODULES ? (int)ModSrc::Mod1 + m : (int)ModSrc::Mod9 + m - FIRST_MODULES); }
constexpr int moduleOfSrc(ModSrc s) {  // -1 = not a module
  return s >= ModSrc::Mod1 && s <= ModSrc::Mod8 ? (int)s - (int)ModSrc::Mod1
         : s >= ModSrc::Mod9 && s <= ModSrc::Mod16 ? (int)s - (int)ModSrc::Mod9 + FIRST_MODULES : -1;
}
constexpr int PITCH_ZERO = 48;  // the note that is 0 on the pitch sources
inline bool isPitch(ModSrc s) {
  return (s >= ModSrc::PitchSeq1 && s <= ModSrc::PitchMidi2) || s == ModSrc::PitchMidi3 || s == ModSrc::PitchMidi4;
}
// Sources that also go below 0 (-1..+1): bend, and the voltages of jacks and modules
inline bool isBipolar(ModSrc s) {
  return s == ModSrc::Bend || (s >= ModSrc::Cv1 && s <= ModSrc::Cv8) || moduleOfSrc(s) >= 0;
}
enum class ModParam : uint8_t { Rate, Depth, Offset, Attack, Decay, Sustain, Release, Peak, Fixed, Level, COUNT };
static_assert(sizeof(MOD_SRC_NAMES) / sizeof(MOD_SRC_NAMES[0]) == (int)ModSrc::COUNT, "a name per cable source");
constexpr const char *MOD_PARAM_NAMES[] = {"Rate", "Depth", "Offset", "Attack", "Decay",
                                           "Sustain", "Release", "Peak", "Fixed V", "Level"};
constexpr const char *CV_NAMES[] = {"CV 1", "CV 2", "CV 3", "CV 4", "CV 5", "CV 6", "CV 7", "CV 8",
                                    "Module 9", "Module 10", "Module 11", "Module 12", "Module 13", "Module 14", "Module 15", "Module 16"};
struct ModRoute {
  ModSrc src = ModSrc::Off;
  uint8_t cc = 1;    // which CC, when src = MIDI CC
  uint8_t dst = 0;   // which module (0 = module 1)
  ModParam param = ModParam::Depth;
  float amount = 0;  // in the parameter's unit, may be negative
};

// Ports of a module (v3.14), modelled on function generators like Maths and the A-140:
//   inputs:  trigger (OutCfg.trigger), retrigger (restart now, also while the gate stays high),
//            cycle (an envelope loops by itself, like an LFO), level (a VCA on the output)
//   outputs: main, inverted, end of rise (EOR), end of cycle (EOC)
// and which module output each CV jack plays: jack n = module n main, unless you patch it.
// Stored per jack/module index n.
enum class JackOut : uint8_t { Main, Inverted, Eor, Eoc, COUNT };
constexpr const char *JACK_OUT_NAMES[] = {"Main", "Inverted", "End of rise", "End of cycle"};
constexpr const char *MODULE_NAMES[] = {"Module 1", "Module 2", "Module 3", "Module 4",
                                        "Module 5", "Module 6", "Module 7", "Module 8", "Nothing",
                                        "Module 9", "Module 10", "Module 11", "Module 12", "Module 13", "Module 14", "Module 15", "Module 16"};
// v3.24: "Nothing" = no cable in the jack: it stays at 0 V, and module n only works inside
constexpr uint8_t JACK_NOTHING = 8;
// v3.60 PortCfg::jackMod: 0..7 = module 1..8, 8 = nothing, 9..16 = module 9..16
constexpr int jackModule(uint8_t v) { return v < JACK_NOTHING ? v : v > JACK_NOTHING && v <= NUM_MODULES ? v - 1 : -1; }
constexpr uint8_t jackValue(int m) { return (uint8_t)(m < 0 ? JACK_NOTHING : m < FIRST_MODULES ? m : m + 1); }
struct PortCfg {
  uint8_t jackMod = 0;  // jack n plays this module (set to n in defaults)
  uint8_t jackOut = 0;  // ... this output of it (JackOut)
  uint8_t retrig = 0;   // 0 = none, k = trigger source k - 1
  uint8_t cycle = 0;    // 1 = an envelope starts again when it ends
  float level = 1.0f;   // 0..1, the output is multiplied by it (an LFO around its centre)
};

// Key and scale (v3.13). The pitch quantizer pulls the VCO to the nearest note OF THIS SCALE,
// and MIDI / sequencer notes can be snapped to it before they reach the V/oct jacks.
// Names and masks: scale.h. scale 0 = chromatic (every note, nothing changes).
struct ScaleCfg {
  uint8_t key = 0;       // 0 = C .. 11 = B
  uint8_t type = 0;      // index into scale::SCALE_NAMES
  uint8_t snapMidi = 1;  // 1 = MIDI notes are moved to the nearest scale note
  uint8_t snapSeq = 1;   // 1 = sequencer / song notes too
};

// What the gate inputs do besides triggering modules (v3.16). Each one names a gate jack:
// 0 = not used, 1..8 = GATE 1..8. A gate can do several jobs at once.
//   clock: every pulse moves the master clock on by `div` (a 1/16 by default), so a clock
//          from another module drives the sequencer, clocked LFOs and the clock outputs.
//          No pulse for 2 s: the internal clock takes over at the last tempo.
//   reset: back to step 1 (the clock position goes to 0)
//   run:   the clock (and so the sequencer) only runs while this gate is high
// audioThr: the level where the "Audio in" triggers switch on (volts peak-to-peak; off at half).
constexpr const char *GATE_SEL_NAMES[] = {"Off", "Gate 1", "Gate 2", "Gate 3", "Gate 4",
                                          "Gate 5", "Gate 6", "Gate 7", "Gate 8"};
struct GateInCfg {
  uint8_t clock = 0;
  uint8_t div = 14;  // DIV_TICKS index of one pulse: 14 = 1/16
  uint8_t reset = 0;
  uint8_t run = 0;
  float audioThr = 1.0f;
};

struct ClockCfg {
  ClockSrc source;
  uint8_t pad[3];
  float bpm;  // internal tempo
};

// The step sequencer
constexpr int SEQ_MAX = 16;
struct SeqCfg {
  uint8_t steps;    // 1..16
  uint8_t div;      // step length (DIV_TICKS index)
  uint8_t gateLen;  // % of the step the gate is high
  uint8_t source;   // 0 = the 16 steps below, 1 = the loaded song (song.h, e.g. from a MIDI file)
  uint8_t note[SEQ_MAX];  // MIDI note per step, 0 = rest
};

struct MidiCfg {
  uint8_t channel;    // 0 = all channels (omni), 1..16
  uint8_t voices;     // 1 = mono (last note wins), 2 = lowest + highest key, 3 = two voices in turn, 4 = four in turn
  uint8_t zeroNote;   // MIDI note that gives 0 V on the V/oct output (36 = C2)
  uint8_t bendRange;  // semitones for full pitch bend
  uint8_t driftCorr;  // 1 = add the drift correction learned in Hold mode to the MIDI pitch
};

enum class WifiMode : uint8_t { On, PowerSave, Off, COUNT };
constexpr const char *WIFI_MODE_NAMES[] = {"On", "Power save", "Off"};

struct ScreenCfg {
  uint8_t brightness;  // 10..100 %
  uint8_t autoOff;     // index into AUTO_OFF_MIN
  uint8_t flip;        // 1 = rotate 180 degrees
};
constexpr uint16_t AUTO_OFF_MIN[] = {0, 1, 5, 15, 60};  // 0 = never
constexpr const char *AUTO_OFF_NAMES[] = {"Never", "1 min", "5 min", "15 min", "60 min"};

// v3.20: what each of the 8 buttons under the CV jacks does. v3.23: the 8 gate inputs choose from
// the same list, where a rising gate counts as a press and a high gate as holding the button.
// Buttons start as "Select its CV" (the screen jumps to that output), gates as "Trigger only".
// Every button is also a trigger source ("Button n") and a cable source ("Button n", 0 or 1),
// so a button can start an envelope, or act as a macro that turns several knobs at once.
enum class BtnFunc : uint8_t { Mute, Gate, Latch, SeqReset, SeqRun, TapTempo, Transpose, NextPatch, PrevPatch,
                               TransposeLatch,  // v3.22
                               Select, None,    // v3.23
                               DrumPad, Record, // v3.25: plays sample pad n / the drum record button
                               NextBank, PrevBank,  // v3.28: both sequencers and the drums together
                               COUNT };
constexpr const char *BTN_FUNC_NAMES[] = {"Mute its CV",    "Gate (while held)", "Latch (on / off)",
                                          "Seq reset",      "Seq run / stop",    "Tap tempo",
                                          "Transpose (held)", "Next patch",      "Previous patch",
                                          "Transpose (on / off)", "Select its CV", "Trigger only",
                                          "Drum pad", "Record drums", "Next bank", "Previous bank"};
static_assert(sizeof(BTN_FUNC_NAMES) / sizeof(BTN_FUNC_NAMES[0]) == (int)BtnFunc::COUNT, "a name per function");
struct ButtonCfg {
  BtnFunc func = BtnFunc::Select;
  int8_t semis = 12;  // v3.22, for the Transpose functions: how far, in semitones (12 = an octave)
  uint8_t pad[2] = {0, 0};
};

// v3.23: 8 sample pads. A pad plays one WAV file (/samples/<file>.wav on the SD card) when its
// trigger goes high, on a V/oct jack that is set to "Samples". See sampler.h.
constexpr int NUM_PADS = 8;
constexpr int SAMPLE_NAME_MAX = 24;  // with the closing 0
constexpr const char *PAD_OUT_NAMES[] = {"V/oct A", "V/oct B", "Both", "None",  // the order of Mixer::outMask
                                         "CV jack", "V/oct A + CV jack", "V/oct B + CV jack", "All"};
constexpr int PAD_OUT_NONE = 3;
// Which jacks a pad plays on: bit 0 V/oct A, bit 1 V/oct B, bit 2 the CV jack
constexpr uint8_t padOutMask(int out) { return (const uint8_t[]){1, 2, 3, 0, 4, 5, 6, 7}[out & 7]; }
struct SampleCfg {
  char file[SAMPLE_NAME_MAX] = "";  // without ".wav", "" = empty pad
  uint8_t trigger = 0;  // TRIG_... (the clock = every quarter note)
  uint8_t out = 0;      // PAD_OUT_NAMES
  int8_t semis = 0;     // tuning, -24..+24
  uint8_t pad = 0;
  float level = 0.8f;   // 0..1 (1 = 5 V peak)
};

// v3.27: a pad as a sample player of its own: length, envelope and distortion, and four inputs that
// move them. Input value = source (ModSrc, 0..1 or -1..+1) x amount. See samplemix.h for the sound.
enum PadIn : uint8_t { PAD_IN_PITCH, PAD_IN_STRETCH, PAD_IN_DECAY, PAD_IN_DRIVE, PAD_INS };
constexpr const char *PAD_IN_KEYS[] = {"pitch", "stretch", "decay", "drive"};  // "pad1.pitch_in", "pad1.pitch_amt"
constexpr float PAD_IN_MAX[] = {60, 2, 5, 1};  // semitones; doublings of the length; doublings of the decay; drive
constexpr float PAD_DECAY_MAX = 4000;          // ms: the whole sample
struct PadFxCfg {
  float stretch = 1;                // length, 0.25..4
  float attack = 0;                 // ms
  float decay = PAD_DECAY_MAX;      // ms
  float drive = 0;                  // 0..1
  float amt[PAD_INS] = {12, 1, 2, 0.5f};
  uint8_t src[PAD_INS] = {0, 0, 0, 0};  // ModSrc, 0 = nothing plugged in (MIDI CC is not for these)
  uint8_t keep = 0;                 // 1 = the pitch leaves the length alone
  uint8_t solo = 0;                 // 1 = shown as a block of its own on the web page
  uint8_t unused[2] = {0, 0};
};

// v3.39: the distortion block (distort.h). The pads in `pads` go through it instead of to their own
// `out`, and it has an out of its own.
struct DistCfg {
  uint8_t on = 0;
  uint8_t type = 0;  // distort::Type
  uint8_t out = PAD_OUT_NONE;
  uint8_t pads = 0;  // bit n = pad n
  float drive = 0.4f, mix = 1, level = 0.8f;
  float amt = 0.5f;  // the input that moves the drive: source x amount
  uint8_t src = 0;   // ModSrc
  uint8_t unused[3] = {0, 0, 0};
};

// v3.42: glide between the notes of a MIDI voice on a V/oct jack (glide.h).
struct GlideCfg {
  float ms = 0;        // 0 = off
  uint8_t always = 0;  // 0 = only between tied notes (the next key before you let go of the last)
  uint8_t unused[3] = {0, 0, 0};
};

// v3.22: a second, independent 16-step sequencer. While it is on it plays voice 2 (the trigger
// "Sequencer 2", V/oct B on Seq). While it is off, voice 2 follows
// sequencer 1 (the same steps, or the second voice of a song), as before.
struct Seq2Cfg {
  uint8_t on = 0;
  uint8_t direction = 0;  // SEQ_DIR_NAMES
  int8_t transpose = 0;   // semitones
  uint8_t pad = 0;
  SeqCfg s{16, DIV_DEFAULT, 50, 0, {48, 0, 0, 51, 0, 0, 55, 0, 48, 0, 0, 58, 0, 0, 55, 0}};
};

// v3.25: the drum sequencer (drumseq.h): 8 lanes, one per sample pad, of up to 64 steps.
constexpr int DRUM_STEPS = 64;
constexpr const char *REC_MODE_NAMES[] = {"Add to the pattern", "Start a new pattern"};
struct DrumSeqCfg {
  uint8_t on = 0;
  uint8_t steps = 16;    // 1..64
  uint8_t div = 14;      // step length (DIV_TICKS index), 14 = 1/16
  uint8_t pads = 1;      // 1 = lane n plays sample pad n. 0 = the lanes are only trigger sources
  uint8_t recBeats = 8;  // how long Record records, in beats. 0 = until you press it again
  uint8_t recNew = 0;    // REC_MODE_NAMES
  uint8_t pad[2] = {0, 0};
  uint8_t hit[NUM_PADS][DRUM_STEPS / 8] = {};  // one bit per step
};

// v3.26 inputs of the two step sequencers. Each one is a trigger source (TRIG_...), TRIG_NONE = open.
//   run:   the sequencer only plays while this is high
//   dir:   while this is high it walks the other way (forward <-> backward)
//   reset: back to the first step
constexpr const char *SEQ_START_NAMES[] = {"From step 1", "Where it stopped"};
struct SeqPortCfg {
  uint8_t run = TRIG_NONE, dir = TRIG_NONE, reset = TRIG_NONE;
  uint8_t cont = 0;  // SEQ_START_NAMES: what a new start with `run` does
};

// v3.26 the drum sequencer has 8 patterns. Pattern 1 is DrumSeqCfg itself, 2..8 are here.
constexpr int DRUM_PATTERNS = 8;
constexpr const char *MUTE_MODE_NAMES[] = {"While high", "On / off"};
struct DrumBankCfg {
  uint8_t next = TRIG_NONE, prev = TRIG_NONE;  // to the next / previous pattern that has hits
  uint8_t muteMode = 0;  // MUTE_MODE_NAMES: a lane is muted while its input is high, or every trigger flips it
  uint8_t mutes = 0;     // lanes muted by hand (one bit per lane)
  uint8_t mute[NUM_PADS] = {TRIG_NONE, TRIG_NONE, TRIG_NONE, TRIG_NONE, TRIG_NONE, TRIG_NONE, TRIG_NONE, TRIG_NONE};
  uint8_t pattern = 0;   // the pattern it starts with, 0..7
  uint8_t steps[DRUM_PATTERNS - 1] = {16, 16, 16, 16, 16, 16, 16};
  uint8_t hit[DRUM_PATTERNS - 1][NUM_PADS][DRUM_STEPS / 8] = {};
};

// v3.28 the step sequencers have 8 banks too: a bank is a complete sequence (its notes and length).
// Bank 1 is SeqCfg itself, 2..8 are here. The other settings (step length, gate, direction ...)
// are shared by all banks.
constexpr int SEQ_BANKS = 8;
static_assert(SEQ_BANKS == DRUM_PATTERNS, "the Next bank button counts them together");
struct SeqBankCfg {
  uint8_t next = TRIG_NONE, prev = TRIG_NONE;  // inputs: to the next / previous bank that has notes
  uint8_t bank = 0;                            // the bank it starts with, 0..7
  uint8_t steps[SEQ_BANKS - 1] = {16, 16, 16, 16, 16, 16, 16};
  uint8_t note[SEQ_BANKS - 1][SEQ_MAX] = {};
};

// v3.44: a bank can be longer than the 16 steps it started with. Steps 17..64 are here, and for all
// 64 steps how hard the note was played: 0 = not known, 1..14 = velocity / 9, 15 = the note before
// it is held. Two steps per byte. Bank 1 is index 0 here. (NoteRec fills it.)
constexpr int SEQ_LONG = 64;
constexpr uint8_t SEQ_TIE = 15;
// The click while you record comes out of a CV jack: CV 8 when the patch leaves it free, CV 1..8, or off
constexpr uint8_t CLICK_AUTO = 0, CLICK_OFF = 9;
constexpr const char *CLICK_NAMES[] = {"CV 8 if free", "CV 1", "CV 2", "CV 3", "CV 4", "CV 5", "CV 6", "CV 7", "CV 8", "Off"};
struct SeqMoreCfg {
  uint8_t note[SEQ_BANKS][SEQ_LONG - SEQ_MAX] = {};
  uint8_t vel[SEQ_BANKS][SEQ_LONG / 2] = {};
  uint8_t toMidi = 0;           // 1 = its notes are played like MIDI keys, by the MIDI voices of the patch
  uint8_t recBars = 2;          // recording: how many bars
  uint8_t recDiv = DIV_16TH;    // and the step length ("quantize")
  uint8_t click = CLICK_AUTO;   // v3.45, only [0] is used. Not part of a patch: it is about your cables
};
struct SeqTake {  // one recording, before it is in a bank
  uint8_t steps = 16, div = DIV_16TH, toMidi = 0;
  uint8_t note[SEQ_LONG] = {}, vel[SEQ_LONG] = {};
};
constexpr int recBarsMax(int beats, int div) {  // as many bars as fit in 64 steps, 1..16
  const int n = SEQ_LONG * DIV_TICKS[div < DIV_COUNT ? div : DIV_16TH] / (beats * 24);
  return n < 1 ? 1 : n > 16 ? 16 : n;
}
struct BarCfg {
  uint8_t beats = 4;  // quarter notes in a bar: where the downbeat is
  uint8_t pad[3] = {0, 0, 0};
};

// v3.38 more settings per module and per jack.
// `output`: a module has ONE output, and this chooses which of its signals (JackOut) that is. So
// every cable from the module, to a jack or to another module, gets the same signal.
// `jackKind`: what CV jack n plays when it is not a module: a source goes straight to the jack,
// without using up a module. `jackSrc` = which one (a TRIG_... or a ModSrc).
enum class JackKind : uint8_t { Module, Gate, Value, VoctCopy, Samples, COUNT };  // Samples: v3.39, one jack at a time
constexpr const char *JACK_KIND_NAMES[] = {"Module", "Gate", "MIDI / value", "Copy of V/oct", "Samples"};
constexpr const char *QSCALE_FIRST = "Scale of the patch";  // quantizer scale 0, then scale::SCALE_NAMES
struct ExtraCfg {
  uint8_t output = 0;    // JackOut
  uint8_t noise = 0;     // noise::Type
  uint8_t qscale = 0;    // quantizer: 0 = the key and scale of the patch, n = scale n - 1 in `qkey`
  uint8_t qkey = 0;
  uint8_t jackKind = 0;  // JackKind
  uint8_t jackSrc = 0;
  uint8_t wobble = 0;    // v3.40 wobble::Type
  uint8_t fromZero = 0;  // v3.42.1 envelope: 1 = every trigger starts at 0 V, 0 = from where it is
};

// v3.38 what the outputs with a menu on the MIDI and clock blocks give
constexpr int NUM_CC_OUT = 12, NUM_NOTE_OUT = 4, NUM_PC_OUT = 2, NUM_CLK_OUT = 4;
static_assert((int)ModSrc::CcOut12 - (int)ModSrc::CcOut1 + 1 == NUM_CC_OUT, "a source per CC output");
static_assert(TRIG_NOTE1 + NUM_NOTE_OUT == TRIG_PC1 && TRIG_PC1 + NUM_PC_OUT == TRIG_CLKOUT1 &&
              TRIG_CLKOUT1 + NUM_CLK_OUT == TRIG_MORE1, "a trigger per output");
struct IoCfg {
  uint8_t cc[NUM_CC_OUT] = {74, 71, 7, 11, 20, 21, 22, 23, 24, 25, 26, 27};
  uint8_t note[NUM_NOTE_OUT] = {36, 38, 42, 46};  // kick, snare, hats on most drum pads
  uint8_t pc[NUM_PC_OUT] = {0, 1};                // 0..127, shown as 1..128
  uint8_t clk[NUM_CLK_OUT] = {5, 8, 11, 14};      // DIV_TICKS index: 1/2, 1/4, 1/8, 1/16
  uint8_t pcLoad = 0;  // 1 = program change n loads patch n (of the patch list, when there is one)
  uint8_t pad = 0;
};

// v3.58 a second, third ... cable into a trigger input (joins.h)
constexpr int NUM_JOINS = 12;
struct JoinCfg {
  uint8_t to = 0;  // 0 = no cable, else 1 + the input (joins::IN_...)
  uint8_t src = 0; // a trigger source
};

// v3.60 everything of modules 9..16. Modules 1..8 stay in out[], port[] ..., because those places are in the
// settings that are already saved. Settings::module(m) and its friends find the right one.
struct ModuleCfg {
  OutCfg out{OutMode::Off, TRIG_NONE, 0, DIV_DEFAULT, 1.0f, 2.5f, 0.0f, 0.01f, 0.2f, 0.6f, 0.5f, 5.0f, 0.0f, 0, {0, 0, 0}};
  PortCfg port;
  RhythmCfg rhythm;
  ExtraCfg extra;
  uint8_t curve = 0;
  uint8_t pad[3] = {0, 0, 0};
};

struct Settings {
  static constexpr uint16_t VERSION = 2;  // 2: clock, sequencer, LFO sync
  uint16_t version = VERSION;
  OutCfg out[NUM_OUT];
  VoctFunc voct[2];  // [0] = V/oct A, [1] = V/oct B
  MidiCfg midi;
  ScreenCfg screen;
  WifiMode wifi;
  ClockCfg clock;
  SeqCfg seq;
  uint8_t trimDir[2];  // VCO calibration, per oscillator: what a clockwise turn of the
                       // SCALE trimmer does. 1 = wider (Erica Synths VCO3), 2 = narrower
  PlayCfg play;        // v3.7 (see PlayCfg)
  ModRoute mods[FIRST_MODS];  // v3.10, internal cables
  ScaleCfg scale;           // v3.13, quantizing in key
  PortCfg port[NUM_OUT];    // v3.14, module ports + jack routing
  GateInCfg gatein;         // v3.16, gate inputs as clock / reset / run
  uint32_t unused[18] = {}; // was the v3.17 oscillator. It stays, so what comes after it keeps its
                            // place in the settings that are already saved in the flash
  RhythmCfg rhythm[NUM_OUT];  // v3.19, Euclid / Drums / Logic
  ButtonCfg button[NUM_OUT];  // v3.20, what the panel buttons do
  Seq2Cfg seq2;               // v3.22, second sequencer
  ButtonCfg gateFn[NUM_OUT];  // v3.23, what the gate inputs do besides triggering
  SampleCfg pads[NUM_PADS];   // v3.23, drum samples
  DrumSeqCfg drum;            // v3.25, drum sequencer (pattern 1)
  SeqPortCfg seqPort[2];      // v3.26, inputs of sequencer 1 and 2
  DrumBankCfg bank;           // v3.26, inputs and patterns 2..8 of the drum sequencer
  BarCfg bar;                 // v3.26, the measure
  PadFxCfg padFx[NUM_PADS];   // v3.27, what a pad does to its sample
  SeqBankCfg seqBank[2];      // v3.28, inputs and banks 2..8 of sequencer 1 and 2
  ExtraCfg extra[NUM_OUT];    // v3.38, per module and jack
  IoCfg io;                   // v3.38, the menus on the MIDI and clock blocks
  DistCfg dist;               // v3.39
  GlideCfg glide;             // v3.42
  uint8_t envCurve[NUM_OUT] = {};  // v3.43 envelope: 0 = straight lines, 1 = natural
  SeqMoreCfg seqMore[2];      // v3.44
  uint8_t light;              // v3.55 the screen: 0 = dark, 1 = light
  JoinCfg join[NUM_JOINS];    // v3.58
  ModuleCfg more[NUM_MODULES - FIRST_MODULES];  // v3.60, modules 9..16
  ModRoute mods2[NUM_MODS - FIRST_MODS];        // v3.60, cables 9..24. New settings go below, at the END.

  // Module m (0..15) and cable k (0..23), wherever they are stored
  OutCfg &module(int m) { return m < FIRST_MODULES ? out[m] : more[m - FIRST_MODULES].out; }
  PortCfg &ports(int m) { return m < FIRST_MODULES ? port[m] : more[m - FIRST_MODULES].port; }
  RhythmCfg &rhythmOf(int m) { return m < FIRST_MODULES ? rhythm[m] : more[m - FIRST_MODULES].rhythm; }
  ExtraCfg &extraOf(int m) { return m < FIRST_MODULES ? extra[m] : more[m - FIRST_MODULES].extra; }
  uint8_t &curveOf(int m) { return m < FIRST_MODULES ? envCurve[m] : more[m - FIRST_MODULES].curve; }
  ModRoute &route(int k) { return k < FIRST_MODS ? mods[k] : mods2[k - FIRST_MODS]; }
  const OutCfg &module(int m) const { return const_cast<Settings *>(this)->module(m); }
  const PortCfg &ports(int m) const { return const_cast<Settings *>(this)->ports(m); }
  const RhythmCfg &rhythmOf(int m) const { return const_cast<Settings *>(this)->rhythmOf(m); }
  const ExtraCfg &extraOf(int m) const { return const_cast<Settings *>(this)->extraOf(m); }
  const uint8_t &curveOf(int m) const { return const_cast<Settings *>(this)->curveOf(m); }
  const ModRoute &route(int k) const { return const_cast<Settings *>(this)->route(k); }

  Settings() { defaults(); }
  void defaults() {
    for (int i = 0; i < NUM_OUT; i++) {
      out[i] = OutCfg{OutMode::Off, (uint8_t)i, 0, DIV_DEFAULT, 1.0f, 2.5f, 0.0f, 0.01f, 0.2f, 0.6f, 0.5f, 5.0f, 0.0f,
                      0, {0, 0, 0}};
    }
    // The default voice (v3.8): CV1 = VCA envelope of V/oct A, CV2 = VCA envelope of V/oct B,
    // CV3 and CV4 = modulators (both -5..+5 V jacks), the rest off.
    // Envelopes go 0..5 V: plenty for most VCAs and filters. 10 V is there for modules that want
    // more (some VCAs only open fully at 8..10 V, drum and trigger inputs, wide filter sweeps).
    out[0].mode = out[1].mode = OutMode::Envelope;
    out[0].trigger = TRIG_VOCTA;
    out[1].trigger = TRIG_VOCTB;
    out[0].attack = out[1].attack = 0.005f;
    out[0].decay = out[1].decay = 0.25f;
    out[0].release = out[1].release = 0.2f;
    out[2].mode = out[3].mode = OutMode::LfoGated;  // sine, 1 Hz, +-2.5 V
    out[2].trigger = out[3].trigger = TRIG_NONE;    // free running
    out[3].shape = 1;            // triangle, slower
    out[3].rate = 0.25f;
    voct[0] = voct[1] = VoctFunc::Drift;  // keep the drift experiment running
    for (int k = 0; k < NUM_MODS; k++) route(k) = ModRoute{};  // no internal cables
    for (auto &m : more) m = ModuleCfg{};
    scale = ScaleCfg{};                    // chromatic
    gatein = GateInCfg{};                  // gates only trigger modules
    for (auto &r : rhythm) r = RhythmCfg{};
    for (auto &e : extra) e = ExtraCfg{};
    io = IoCfg{};
    dist = DistCfg{};
    for (auto &j : join) j = JoinCfg{};
    glide = GlideCfg{};
    for (auto &b : button) b = ButtonCfg{};
    seq2 = Seq2Cfg{};
    for (auto &g : gateFn) {
      g = ButtonCfg{};
      g.func = BtnFunc::None;
    }
    drum = DrumSeqCfg{};
    seqPort[0] = seqPort[1] = SeqPortCfg{};
    bank = DrumBankCfg{};
    seqBank[0] = seqBank[1] = SeqBankCfg{};
    seqMore[0] = seqMore[1] = SeqMoreCfg{};
    bar = BarCfg{};
    for (int i = 0; i < NUM_PADS; i++) {   // pad n listens to GATE n
      pads[i] = SampleCfg{};
      pads[i].trigger = (uint8_t)i;
      padFx[i] = PadFxCfg{};
    }
    for (int i = 0; i < NUM_OUT; i++) {    // jack n = module n, main output
      port[i] = PortCfg{};
      port[i].jackMod = (uint8_t)i;
    }
    midi = MidiCfg{0, 2, 36, 2, 1};
    screen = ScreenCfg{80, 2, 0};
    light = 1;
    wifi = WifiMode::On;
    clock = ClockCfg{ClockSrc::Midi, {0, 0, 0}, 120.0f};
    // A little bass line to start from: C2 C3 G2 A#2 C2 - D#2 F2 (the 0 is a rest)
    trimDir[0] = trimDir[1] = 1;  // Erica Synths: clockwise = wider octaves
    seq = SeqCfg{8, DIV_EIGHTH, 50, 0, {36, 48, 43, 46, 36, 0, 39, 41, 36, 48, 43, 46, 36, 0, 39, 41}};
  }
};

// The part of the settings that belongs to a patch (not the screen, WiFi or calibration).
// The web page, patch loads and "New patch" all use this ONE list. Add every new patch setting
// here too: until v3.22 there were two lists, and the one in ui_task.cpp missed the gate inputs,
// the rhythm modules and the buttons, so changes from the web page got lost.
// buttons = false keeps the button and gate functions of `to`.
inline void copyPatchPart(Settings &to, const Settings &from, bool buttons) {
  for (int i = 0; i < NUM_OUT; i++) {
    to.out[i] = from.out[i];
    to.port[i] = from.port[i];
    to.rhythm[i] = from.rhythm[i];
    to.extra[i] = from.extra[i];
    to.envCurve[i] = from.envCurve[i];
    if (buttons) {
      to.button[i] = from.button[i];
      to.gateFn[i] = from.gateFn[i];
    }
  }
  for (int i = 0; i < NUM_MODS; i++) to.route(i) = from.route(i);
  for (int i = 0; i < NUM_MODULES - FIRST_MODULES; i++) to.more[i] = from.more[i];
  for (int i = 0; i < NUM_PADS; i++) to.pads[i] = from.pads[i];
  for (int i = 0; i < NUM_PADS; i++) to.padFx[i] = from.padFx[i];
  for (int o = 0; o < 2; o++) to.voct[o] = from.voct[o];
  to.midi = from.midi;
  to.io = from.io;
  to.dist = from.dist;
  for (int i = 0; i < NUM_JOINS; i++) to.join[i] = from.join[i];
  to.glide = from.glide;
  to.clock = from.clock;
  to.seq = from.seq;
  to.play = from.play;
  to.seq2 = from.seq2;
  to.drum = from.drum;
  to.seqPort[0] = from.seqPort[0];
  to.seqPort[1] = from.seqPort[1];
  to.bank = from.bank;
  to.seqBank[0] = from.seqBank[0];
  to.seqBank[1] = from.seqBank[1];
  const uint8_t click = to.seqMore[0].click;
  to.seqMore[0] = from.seqMore[0];
  to.seqMore[0].click = click;
  to.seqMore[1] = from.seqMore[1];
  to.bar = from.bar;
  to.scale = from.scale;
  to.gatein = from.gatein;
}

// Pattern p (0..7) of the drum sequencer, wherever it is stored
inline uint8_t (&patHits(Settings &s, int p))[NUM_PADS][DRUM_STEPS / 8] {
  return p > 0 && p < DRUM_PATTERNS ? s.bank.hit[p - 1] : s.drum.hit;
}
inline uint8_t &patSteps(Settings &s, int p) {
  return p > 0 && p < DRUM_PATTERNS ? s.bank.steps[p - 1] : s.drum.steps;
}
// The drum sequencer's settings with pattern p in them: what the engine plays
inline DrumSeqCfg drumWith(Settings &s, int p) {
  DrumSeqCfg d = s.drum;
  auto &h = patHits(s, p);
  for (int l = 0; l < NUM_PADS; l++)
    for (int b = 0; b < DRUM_STEPS / 8; b++) d.hit[l][b] = h[l][b];
  d.steps = patSteps(s, p);
  return d;
}
inline bool patEmpty(Settings &s, int p) {
  for (auto &l : patHits(s, p))
    for (uint8_t b : l)
      if (b) return false;
  return true;
}
// From pattern p to the next one (dir 1) or the previous one (dir -1) that has hits
inline int patStep(Settings &s, int p, int dir) {
  for (int k = 1; k < DRUM_PATTERNS; k++) {
    const int q = ((p + dir * k) % DRUM_PATTERNS + DRUM_PATTERNS) % DRUM_PATTERNS;
    if (!patEmpty(s, q)) return q;
  }
  return p;
}

// v3.28 the same for the step sequencers: q = 0 or 1 (sequencer 1 / 2), b = bank 0..7
inline SeqCfg &seqOf(Settings &s, int q) { return q ? s.seq2.s : s.seq; }
inline uint8_t (&bankNotes(Settings &s, int q, int b))[SEQ_MAX] {
  return b > 0 && b < SEQ_BANKS ? s.seqBank[q].note[b - 1] : seqOf(s, q).note;
}
inline uint8_t &bankSteps(Settings &s, int q, int b) {
  return b > 0 && b < SEQ_BANKS ? s.seqBank[q].steps[b - 1] : seqOf(s, q).steps;
}
inline uint8_t &stepNote(Settings &s, int q, int b, int i) {  // step 0..63
  return i < SEQ_MAX ? bankNotes(s, q, b)[i] : s.seqMore[q].note[b & 7][i - SEQ_MAX];
}
inline uint8_t stepVel(const uint8_t *vel, int i) { return i & 1 ? vel[i >> 1] >> 4 : vel[i >> 1] & 15; }
inline void setStepVel(uint8_t *vel, int i, uint8_t v) {
  uint8_t &x = vel[i >> 1];
  x = i & 1 ? (uint8_t)((x & 0x0F) | v << 4) : (uint8_t)((x & 0xF0) | v);
}
// What the engine needs of bank b on top of its SeqCfg
struct SeqMoreNow {
  uint8_t note[SEQ_LONG - SEQ_MAX] = {}, vel[SEQ_LONG / 2] = {};
};
inline SeqMoreNow seqMoreOf(const Settings &s, int q, int b) {
  SeqMoreNow m;
  for (int i = 0; i < SEQ_LONG - SEQ_MAX; i++) m.note[i] = s.seqMore[q].note[b & 7][i];
  for (int i = 0; i < SEQ_LONG / 2; i++) m.vel[i] = s.seqMore[q].vel[b & 7][i];
  return m;
}
inline void clearBank(Settings &s, int q, int b) {
  for (int i = 0; i < SEQ_LONG; i++) stepNote(s, q, b, i) = 0;
  for (auto &v : s.seqMore[q].vel[b & 7]) v = 0;
}
// The jack the click comes out of, -1 = none
inline int clickJack(const Settings &s) {
  const uint8_t c = s.seqMore[0].click;
  if (c >= 1 && c <= NUM_OUT) return c - 1;
  const int j = NUM_OUT - 1, m = jackModule(s.port[j].jackMod);
  const bool used = s.extra[j].jackKind != 0 || (m >= 0 && s.module(m).mode != OutMode::Off);
  return c == CLICK_AUTO && !used ? j : -1;
}
// Does a jack or a module follow sequencer q (0 / 1) in this patch?
inline bool seqUsed(const Settings &s, int q) {
  for (int o = 0; o < 2; o++) {
    const int n = voctSeq(s.voct[o], o);
    if (n == q + 1 || (n == 2 && !s.seq2.on && q == 0)) return true;
  }
  for (int m = 0; m < NUM_MODULES; m++) {
    const OutCfg &o = s.module(m);
    if (o.mode != OutMode::Off && (o.trigger == TRIG_SEQ + q || o.mode == OutMode::SeqPitch)) return true;
  }
  return false;
}
// A recording goes into bank b, and the sequencer plays it as it was played
inline void putTake(Settings &s, int q, int b, const SeqTake &t) {
  for (int i = 0; i < SEQ_LONG; i++) {
    stepNote(s, q, b, i) = t.note[i];
    setStepVel(s.seqMore[q].vel[b & 7], i, t.vel[i]);
  }
  bankSteps(s, q, b) = t.steps;
  seqOf(s, q).div = t.div;
  s.seqMore[q].toMidi = t.toMidi;
  s.seqBank[q].bank = (uint8_t)b;
  if (q) {
    s.seq2.on = 1;
    s.seq2.transpose = 0;
    s.seq2.direction = 0;
  } else {
    s.seq.source = 0;
    s.play.transpose = 0;
    s.play.direction = 0;
  }
}
inline SeqCfg seqWith(Settings &s, int q, int b) {  // the sequencer's settings with bank b in them
  SeqCfg c = seqOf(s, q);
  for (int i = 0; i < SEQ_MAX; i++) c.note[i] = bankNotes(s, q, b)[i];
  c.steps = bankSteps(s, q, b);
  return c;
}
inline bool bankEmpty(Settings &s, int q, int b) {
  for (uint8_t n : bankNotes(s, q, b))
    if (n) return false;
  for (uint8_t n : s.seqMore[q].note[b & 7])
    if (n) return false;
  return true;
}
inline int bankStep(Settings &s, int q, int b, int dir) {  // the next / previous one that has notes
  for (int k = 1; k < SEQ_BANKS; k++) {
    const int to = ((b + dir * k) % SEQ_BANKS + SEQ_BANKS) % SEQ_BANKS;
    if (!bankEmpty(s, q, to)) return to;
  }
  return b;
}
// The Next bank button: the next bank in which a sequencer or the drums have something. A part
// that is empty in that bank keeps playing what it plays.
inline int allStep(Settings &s, int b, int dir) {
  for (int k = 1; k < SEQ_BANKS; k++) {
    const int to = ((b + dir * k) % SEQ_BANKS + SEQ_BANKS) % SEQ_BANKS;
    if (!bankEmpty(s, 0, to) || (s.seq2.on && !bankEmpty(s, 1, to)) || (s.drum.on && !patEmpty(s, to))) return to;
  }
  return b;
}

// CV1, 2, 5, 6 are 0..10 V; CV3, 4, 7, 8 are -5..+5 V (see the schematic).
constexpr bool OUT_BIPOLAR[NUM_OUT] = {false, false, true, true, false, false, true, true};
// i = a jack, or a module: module 9..16 work in the range of 1..8. On its way to a jack a wave is moved to
// the range of that jack.
inline float outMin(int i) { return OUT_BIPOLAR[i & 7] ? -5.0f : 0.0f; }
inline float outMax(int i) { return OUT_BIPOLAR[i & 7] ? 5.0f : 10.0f; }
inline float outCentre(int i) { return OUT_BIPOLAR[i & 7] ? 0.0f : 5.0f; }  // where an LFO swings around
constexpr const char *OUT_JACK[NUM_OUT] = {"J10", "J14", "J12", "J16", "J11", "J15", "J13", "J17"};

// A V/oct jack was just switched to the sequencer: give that voice an envelope for the VCA
// (or filter), on CV1 for voice 1 / V/oct A and CV2 for voice 2 / V/oct B. Only when that CV
// is still Off, so an output you set up yourself is never overwritten. true = changed.
inline bool autoSeqEnvelopes(Settings &s, const VoctFunc before[2]) {
  bool changed = false;
  for (int o = 0; o < 2; o++) {
    if (!voctSeq(s.voct[o], o) || voctSeq(before[o], o) || s.out[o].mode != OutMode::Off) continue;
    OutCfg &e = s.out[o];
    e.mode = OutMode::Envelope;
    e.trigger = o == 0 ? TRIG_VOCTA : TRIG_VOCTB;
    e.attack = 0.005f;  // 5 ms: a click-free but snappy start
    e.decay = 0.25f;
    e.sustain = 0.6f;
    e.release = 0.15f;
    e.peak = 5.0f;      // 0..5 V
    changed = true;
  }
  return changed;
}

// Does this mode listen to a trigger?
inline bool usesDiv(const OutCfg &o) {  // does the note length setting matter for this output?
  return o.mode == OutMode::Clock || o.mode == OutMode::Euclid || o.mode == OutMode::Drums ||
         ((o.mode == OutMode::Lfo || o.mode == OutMode::LfoGated) && o.sync) ||
         (o.trigger == TRIG_CLOCK && (o.mode == OutMode::LfoGated || o.mode == OutMode::Envelope ||
                                      o.mode == OutMode::Gate || o.mode == OutMode::Velocity ||
                                      o.mode == OutMode::SampleHold || o.mode == OutMode::Quantizer));
}
// Which signals a module's output can be (bit = JackOut): the choices of ExtraCfg::output
// The CV jack (0..7) that plays samples, -1 = none. When two ask for it, the first one gets it.
inline int audioJack(const Settings &s) {
  for (int i = 0; i < NUM_OUT; i++)
    if (s.extra[i].jackKind == (uint8_t)JackKind::Samples) return i;
  return -1;
}
inline uint8_t outputChoices(OutMode m) {
  switch (m) {
    case OutMode::Lfo: case OutMode::LfoGated: case OutMode::Envelope: case OutMode::Drums: return 0b1111;
    case OutMode::Gate: case OutMode::Velocity: case OutMode::ModWheel: case OutMode::Clock:
    case OutMode::SampleHold: case OutMode::Euclid: return 0b0011;
    default: return 0b0001;  // noise, a pitch, a fixed voltage; logic has its own NAND, NOR ...
  }
}
// v3.45.7 There is one LFO now. The free one never looked at its trigger, so an old patch may well have one
// set: that becomes None, and it keeps running like it did.
inline void mergeLfo(OutCfg &o) {
  if (o.mode != OutMode::Lfo) return;
  o.mode = OutMode::LfoGated;
  o.trigger = TRIG_NONE;
}
inline void mergeLfo(Settings &s) {
  for (int m = 0; m < NUM_MODULES; m++) mergeLfo(s.module(m));
}
// Another mode for a module. An LFO starts without a trigger; what comes after it gets its own gate jack back
inline void changeMode(OutCfg &o, int i, OutMode m) {
  if (m == o.mode) return;
  if (m == OutMode::LfoGated) o.trigger = TRIG_NONE;
  else if (o.mode == OutMode::LfoGated && o.trigger == TRIG_NONE && i < NUM_OUT) o.trigger = (uint8_t)i;
  o.mode = m;
}
inline bool swings(OutMode m) {  // goes up and down around the middle of the output's range
  return m == OutMode::Lfo || m == OutMode::LfoGated || m == OutMode::SampleHold || m == OutMode::Noise;
}
// v3.40 The mode passes on a voltage that is patched in, or a note: it may go below 0 V in any slot (a
// 0..10 V jack still stops at 0 V by itself)
inline bool followsInput(OutMode m) { return m == OutMode::Quantizer || m == OutMode::Wobble; }
inline bool givesNotes(OutMode m) { return followsInput(m) || m == OutMode::SeqPitch || m == OutMode::MidiPitch; }
inline bool usesTrigger(OutMode m) {
  return m == OutMode::LfoGated || m == OutMode::Envelope || m == OutMode::Gate || m == OutMode::Velocity ||
         m == OutMode::SampleHold || m == OutMode::Logic || m == OutMode::MidiPitch ||
         m == OutMode::Quantizer;  // without a trigger it follows its input all the time
}

}  // namespace patch
