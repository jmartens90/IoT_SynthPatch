#include "modengine.h"

#include <memory>

#include "Envelope.h"  // from firmware/synthpatch/lib/engine (Jokke's C++ lesson classes)
#include "Lfo.h"
#include "pins.h"
#include "tuner.h"
#include "voct.h"

namespace modengine {

using patch::OutMode;

// ---------------------------------------------------------------- one CV output
// Each output owns one LFO and one envelope object and uses the one its mode asks for.
// Owning both (instead of creating a new object when the mode changes) means switching modes
// never allocates memory inside the 1 kHz task.
class Output {
 public:
  explicit Output(int index)
      : index_(index), lfo_("lfo" + std::to_string(index)), env_("env" + std::to_string(index)) {}

  // Copy the menu settings into the synth objects. Called only when something changed.
  void configure(const patch::OutCfg &c) {
    // A new mode starts clean: no envelope left hanging in "sustain" from before.
    if (c.mode != cfg_.mode) {
      env_.gate(false);
      lfo_.resetPhase();
    }
    cfg_ = c;
    lfo_.setParam("shape", c.shape);  // setParam is the name-based setter of Modulator
    lfo_.setParam("rate", c.rate);
    lfo_.setParam("depth", c.depth);
    lfo_.setParam("offset", c.offset);
    env_.setParam("attack", c.attack);
    env_.setParam("decay", c.decay);
    env_.setParam("sustain", c.sustain);
    env_.setParam("release", c.release);
    env_.setParam("peak", c.peak);
  }

  // trig = trigger level now, retrig = a new note arrived (restart even if trig stayed high),
  // vel = 0..1 velocity of the trigger, mod = 0..1 mod wheel. Returns the jack voltage.
  float tick(float dt, bool trig, bool retrig, float vel, float mod) {
    bool rising = (trig && !lastTrig_) || (trig && retrig);
    bool falling = !trig && lastTrig_;
    lastTrig_ = trig;
    const float lo = patch::outMin(index_), hi = patch::outMax(index_);
    float v = 0;
    switch (cfg_.mode) {
      case OutMode::Off:
        v = 0;
        break;
      case OutMode::Lfo:
        v = patch::outCentre(index_) + lfo_.tick(dt);
        break;
      case OutMode::LfoGated:
        if (rising) lfo_.resetPhase();  // every trigger starts the wave from the beginning
        // While the trigger is low the LFO stands still at its offset.
        v = patch::outCentre(index_) + (trig ? lfo_.tick(dt) : cfg_.offset);
        break;
      case OutMode::Envelope:
        if (rising) env_.gate(true);
        if (falling) env_.gate(false);
        v = env_.tick(dt);
        break;
      case OutMode::Gate:
        v = trig ? hi : 0;
        break;
      case OutMode::Velocity:
        v = trig ? vel * hi : 0;  // 0..10 V, or 0..+5 V on a bipolar jack
        break;
      case OutMode::ModWheel:
        v = mod * hi;
        break;
      case OutMode::Fixed:
        v = cfg_.fixedV;
        break;
      default:
        break;
    }
    return v < lo ? lo : (v > hi ? hi : v);
  }

 private:
  int index_;
  patch::OutCfg cfg_{};
  synth::Lfo lfo_;
  synth::Envelope env_;
  bool lastTrig_ = false;
};

// ---------------------------------------------------------------- shared state
static SemaphoreHandle_t mtx;  // guards `pending`, `live` and the small flags below
static patch::Settings pending;
static uint32_t pendingVersion = 0;
static Live liveData{};
static uint8_t mutes = 0;
static int ledOverride = -1;
static float voctCorr[2] = {0, 0};  // drift correction to add to the MIDI pitch, per V/oct

struct Lock {  // RAII lock, as in tuner.cpp
  Lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mtx); }
};

// ---------------------------------------------------------------- MIDI input
// A tiny MIDI parser: collects status + data bytes, handles "running status"
// (a sender may leave out the status byte when it repeats).
class MidiParser {
 public:
  // Returns true when a complete channel message is in st/d1/d2.
  bool feed(uint8_t b, uint8_t &st, uint8_t &d1, uint8_t &d2) {
    if (b >= 0xF8) return false;  // real-time bytes (clock...) may come anywhere: ignore
    if (b & 0x80) {               // status byte
      running_ = (b < 0xF0) ? b : 0;  // system messages cancel running status
      n_ = 0;
      return false;
    }
    if (!running_) return false;
    data_[n_++] = b;
    uint8_t type = running_ & 0xF0;
    int need = (type == 0xC0 || type == 0xD0) ? 1 : 2;
    if (n_ < need) return false;
    st = running_;
    d1 = data_[0];
    d2 = need > 1 ? data_[1] : 0;
    n_ = 0;
    return true;
  }

 private:
  uint8_t running_ = 0, data_[2] = {0, 0}, n_ = 0;
};

// ---------------------------------------------------------------- the 1 kHz task
static void task(void *) {
  // These objects live as long as the task (forever). std::unique_ptr would also work;
  // a plain array of objects is enough because the number of outputs never changes.
  static Output outputs[patch::NUM_OUT] = {Output(0), Output(1), Output(2), Output(3),
                                           Output(4), Output(5), Output(6), Output(7)};
  static patch::Settings cfg;
  static VoiceAllocator voices;
  static MidiParser parser;
  uint32_t seenVersion = 0;
  uint32_t lastTrigCount[3] = {0, 0, 0};  // voice 1, voice 2, any
  uint8_t prevMutesPressed = 0, ledsShown = 0xFF;
  bool ledsValid = false;
  uint8_t modWheel = 0;
  float bend = 0;
  uint32_t midiCount = 0, worstUs = 0, worstReset = millis();
  float lastVoct[2] = {NAN, NAN};

  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, 1);  // exactly every 1 ms (FreeRTOS tick = 1 kHz on the ESP32)
    uint32_t t0 = micros();

    // 1. new settings from the menu?
    if (pendingVersion != seenVersion) {
      Lock lk;
      cfg = pending;
      seenVersion = pendingVersion;
      for (int i = 0; i < patch::NUM_OUT; i++) outputs[i].configure(cfg.out[i]);
      voices.setVoices(cfg.midi.voices);
      lastVoct[0] = lastVoct[1] = NAN;  // rewrite the V/oct DACs
    }

    // 2. panel
    panel::State ps = panel::read();
    uint8_t pressed = ps.mutes & ~prevMutesPressed;  // buttons that went down just now
    prevMutesPressed = ps.mutes;

    // 3. MIDI
    while (Serial1.available()) {
      uint8_t st, d1, d2;
      if (!parser.feed(Serial1.read(), st, d1, d2)) continue;
      uint8_t ch = (st & 0x0F) + 1, type = st & 0xF0;
      if (cfg.midi.channel && ch != cfg.midi.channel) continue;  // not our channel
      midiCount++;
      if (type == 0x90 && d2 > 0) voices.noteOn(d1, d2);
      else if (type == 0x80 || type == 0x90) voices.noteOff(d1);  // note on with velocity 0 = off
      else if (type == 0xE0) bend = (((d2 << 7) | d1) - 8192) / 8192.0f;
      else if (type == 0xB0 && d1 == 1) modWheel = d2;
      else if (type == 0xB0 && (d1 == 123 || d1 == 120)) voices.allOff();  // all notes / sound off
    }

    // 4. triggers per source: 8 gate jacks, voice 1, voice 2, any voice
    const auto &v1 = voices.voice(0), &v2 = voices.voice(1);
    bool two = voices.voices() > 1;
    bool srcTrig[patch::TRIG_COUNT];
    bool srcRetrig[patch::TRIG_COUNT] = {};
    float srcVel[patch::TRIG_COUNT];
    for (int g = 0; g < 8; g++) {
      srcTrig[g] = ps.gates & (1 << g);
      srcVel[g] = 1.0f;
    }
    uint32_t tc[3] = {v1.trigCount, two ? v2.trigCount : 0, v1.trigCount + (two ? v2.trigCount : 0)};
    srcTrig[patch::TRIG_MIDI1] = v1.gate;
    srcTrig[patch::TRIG_MIDI2] = two && v2.gate;
    srcTrig[patch::TRIG_MIDI_ANY] = voices.anyGate();
    srcVel[patch::TRIG_MIDI1] = v1.velocity / 127.0f;
    srcVel[patch::TRIG_MIDI2] = v2.velocity / 127.0f;
    // "any": velocity of the voice that started last
    srcVel[patch::TRIG_MIDI_ANY] = (two && v2.startedAt > v1.startedAt ? v2.velocity : v1.velocity) / 127.0f;
    for (int k = 0; k < 3; k++) {
      srcRetrig[patch::TRIG_MIDI1 + k] = tc[k] != lastTrigCount[k];
      lastTrigCount[k] = tc[k];
    }

    // 5. outputs
    uint8_t muted;
    {
      Lock lk;
      mutes ^= pressed;  // a mute button press toggles that output
      muted = mutes;
    }
    Live l{};
    for (int i = 0; i < patch::NUM_OUT; i++) {
      uint8_t src = cfg.out[i].trigger < patch::TRIG_COUNT ? cfg.out[i].trigger : i;
      float v = outputs[i].tick(0.001f, srcTrig[src], srcRetrig[src], srcVel[src], modWheel / 127.0f);
      if (muted & (1 << i)) v = 0;  // the modulator keeps running, the jack stays at 0 V
      voct::setCv(i, v);
      l.cv[i] = v;
      if (srcTrig[src]) l.trig |= 1 << i;
    }

    // 6. V/oct outputs that follow a MIDI voice
    for (int o = 0; o < 2; o++) {
      patch::VoctFunc f = cfg.voct[o];
      if (f == patch::VoctFunc::Drift) continue;  // the drift loop (tuner.cpp) owns this one
      const auto &vc = voices.voice(f == patch::VoctFunc::Voice1 ? 0 : 1);
      float volts = (vc.note - (int)cfg.midi.zeroNote) / 12.0f  // 1 V per octave
                    + bend * cfg.midi.bendRange / 12.0f + (cfg.midi.driftCorr ? voctCorr[o] : 0.0f);
      if (volts != lastVoct[o]) {
        voct::setVolts(o, volts);
        lastVoct[o] = volts;
      }
      l.voctV[o] = voct::volts(o);
    }

    // 7. LEDs: mute state, or the tuner meter
    int ov;
    {
      Lock lk;
      ov = ledOverride;
    }
    uint8_t leds = ov >= 0 ? (uint8_t)ov : muted;
    if (!ledsValid || leds != ledsShown) {
      voct::setLeds(leds);
      ledsShown = leds;
      ledsValid = true;
    }

    // 8. publish for the UI
    uint32_t us = micros() - t0;
    if (us > worstUs) worstUs = us;
    if (millis() - worstReset > 1000) {
      worstReset = millis();
      l.tickUs = worstUs;
      worstUs = 0;
    } else {
      l.tickUs = liveData.tickUs;
    }
    l.gates = ps.gates;
    l.mutes = muted;
    l.voice[0] = v1;
    l.voice[1] = v2;
    l.voices = voices.voices();
    l.modWheel = modWheel;
    l.bend = bend;
    l.midiMessages = midiCount;
    l.panel = ps;
    Lock lk;
    liveData = l;
  }
}

void begin(const patch::Settings &s) {
  mtx = xSemaphoreCreateMutex();
  panel::begin();
  Serial1.begin(31250, SERIAL_8N1, PIN_MIDI_RX, -1);  // MIDI: 31250 baud, receive only
  apply(s);
  // Core 1, priority 4: above the drift control task (3) and the UI (2), so a busy screen
  // or a web download never makes an LFO stutter.
  xTaskCreatePinnedToCore(task, "mod", 6144, nullptr, 4, nullptr, 1);
}

void apply(const patch::Settings &s) {
  // Which V/oct outputs does MIDI take over / give back? Tell the drift loops.
  for (int o = 0; o < 2; o++) {
    bool midi = s.voct[o] != patch::VoctFunc::Drift;
    if (midi) {
      tuner::tuners[o].setExternal(true);  // first stop the loop writing ...
      voctCorr[o] = tuner::tuners[o].state().corrV;  // ... and remember its correction
    }
  }
  {
    Lock lk;
    pending = s;
    pendingVersion++;  // ... then the engine starts writing at its next tick
  }
  for (int o = 0; o < 2; o++) {
    if (s.voct[o] == patch::VoctFunc::Drift && tuner::tuners[o].state().external) {
      vTaskDelay(pdMS_TO_TICKS(5));          // let the engine see the new settings first
      tuner::tuners[o].setExternal(false);   // the loop's voltage goes back on the jack
    }
  }
}

Live live() {
  Lock lk;
  return liveData;
}

void toggleMute(int out) {
  Lock lk;
  mutes ^= 1 << (out & 7);
}

void setLedOverride(int mask) {
  Lock lk;
  ledOverride = mask;
}

}  // namespace modengine
