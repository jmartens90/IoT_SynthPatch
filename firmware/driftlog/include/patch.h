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

namespace patch {

constexpr int NUM_OUT = 8;  // CV1..CV8 = J10..J17, GATE n is the jack above CV n

// What a CV output does.
enum class OutMode : uint8_t {
  Off,       // 0 V
  Lfo,       // free running LFO
  LfoGated,  // LFO restarts at the trigger and only runs while the trigger is high
  Envelope,  // ADSR, started by the trigger
  Gate,      // copies the trigger: high (10 V, or 5 V on a bipolar output) while it is on
  Velocity,  // MIDI velocity of the trigger's voice, scaled to the output range
  ModWheel,  // MIDI CC1 (mod wheel), scaled to the output range
  Fixed,     // a fixed voltage
  COUNT
};
constexpr const char *OUT_MODE_NAMES[] = {"Off", "LFO", "LFO gated", "Envelope", "Gate", "Velocity", "Mod wheel", "Fixed V"};
constexpr const char *OUT_MODE_SHORT[] = {"off", "LFO", "LFO+G", "ENV", "GATE", "VEL", "MOD", "FIX"};

// Where the trigger (gate) of an output comes from.
// 0..7 = gate jack GATE 1..8 (J2..J9), then the MIDI voices.
constexpr uint8_t TRIG_MIDI1 = 8, TRIG_MIDI2 = 9, TRIG_MIDI_ANY = 10, TRIG_COUNT = 11;
constexpr const char *TRIG_NAMES[] = {"Gate 1", "Gate 2", "Gate 3", "Gate 4", "Gate 5", "Gate 6",
                                      "Gate 7", "Gate 8", "MIDI voice 1", "MIDI voice 2", "MIDI any"};

constexpr const char *SHAPE_NAMES[] = {"Sine", "Triangle", "Saw", "Square"};  // same order as Lfo.cpp

struct OutCfg {
  OutMode mode;
  uint8_t trigger;  // TRIG_...
  uint8_t shape;    // index into SHAPE_NAMES
  uint8_t spare;    // keeps the floats 4-byte aligned
  float rate;       // LFO Hz
  float depth;      // LFO amplitude, volts (peak, so 2.5 = 5 Vpp)
  float offset;     // LFO offset from the output's centre, volts
  float attack, decay, sustain, release;  // seconds, sustain 0..1
  float peak;       // envelope top, volts
  float fixedV;
};

// What a V/oct output (J23 = A, J22 = B) does.
enum class VoctFunc : uint8_t { Drift, Voice1, Voice2, COUNT };
constexpr const char *VOCT_FUNC_NAMES[] = {"Drift hold", "MIDI voice 1", "MIDI voice 2"};

struct MidiCfg {
  uint8_t channel;    // 0 = all channels (omni), 1..16
  uint8_t voices;     // 1 = mono (last note wins), 2 = two voices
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

struct Settings {
  static constexpr uint16_t VERSION = 1;
  uint16_t version = VERSION;
  OutCfg out[NUM_OUT];
  VoctFunc voct[2];  // [0] = J23 (V/oct A), [1] = J22 (V/oct B)
  MidiCfg midi;
  ScreenCfg screen;
  WifiMode wifi;

  Settings() { defaults(); }
  void defaults() {
    for (int i = 0; i < NUM_OUT; i++) {
      // Everything off at first, so the outputs stay at 0 V like the driftlog firmware did.
      out[i] = OutCfg{OutMode::Off, (uint8_t)i, 0, 0, 1.0f, 2.5f, 0.0f, 0.01f, 0.2f, 0.6f, 0.5f, 5.0f, 0.0f};
    }
    voct[0] = voct[1] = VoctFunc::Drift;  // keep the drift experiment running
    midi = MidiCfg{0, 2, 36, 2, 1};
    screen = ScreenCfg{80, 2, 0};
    wifi = WifiMode::On;
  }
};

// Outputs J10, J11, J14, J15 are 0..10 V; J12, J13, J16, J17 are -5..+5 V (see pins / schematic).
constexpr bool OUT_BIPOLAR[NUM_OUT] = {false, false, true, true, false, false, true, true};
inline float outMin(int i) { return OUT_BIPOLAR[i] ? -5.0f : 0.0f; }
inline float outMax(int i) { return OUT_BIPOLAR[i] ? 5.0f : 10.0f; }
inline float outCentre(int i) { return OUT_BIPOLAR[i] ? 0.0f : 5.0f; }  // where an LFO swings around
constexpr const char *OUT_JACK[NUM_OUT] = {"J10", "J11", "J12", "J13", "J14", "J15", "J16", "J17"};

// Does this mode listen to a trigger?
inline bool usesTrigger(OutMode m) {
  return m == OutMode::LfoGated || m == OutMode::Envelope || m == OutMode::Gate || m == OutMode::Velocity;
}

}  // namespace patch
