#include "psram_alloc.h"
#include "modengine.h"

#include "joins.h"
#include "rhythm.h"

#include <cmath>
#include <memory>

#include "Envelope.h"  // from firmware/synthpatch/lib/engine (Jokke's C++ lesson classes)
#include "Lfo.h"
#include "noterec.h"
#include "drumseq.h"
#include "freq.h"
#include "glide.h"
#include "pins.h"
#include "sequencer.h"
#include "sampler.h"
#include "scale.h"
#include "song.h"
#include "tempoclock.h"
#include "tuner.h"
#include "voct.h"

// v3.60.2 Parts of the engine that seldom run. They stay in the flash, apart from the rest: the part that runs a
// thousand times a second (HOT) is then small enough for the internal RAM. Every round used to fetch about 15 KB
// of program from the flash again, whatever the patch did, and that took most of the millisecond.
#define SELDOM __attribute__((noinline, cold))

namespace modengine {

// The loaded song (sequencer source "Song"), filled by the web/patch code, read by the engine.
SongBank &songs() {  // 8 KB: in the PSRAM (v3.28.1)
  static SongBank &b = inPsram<SongBank>();
  return b;
}


using patch::OutMode;

// ---------------------------------------------------------------- one CV output
// Each output owns one LFO and one envelope object and uses the one its mode asks for.
// Owning both (instead of creating a new object when the mode changes) means switching modes
// never allocates memory inside the 1 kHz task.
namespace {  // only for this file. Without this HOT is not allowed in a class
class Output {
 public:
  explicit Output(int index)
      : index_(index), lfo_("lfo" + std::to_string(index)), env_("env" + std::to_string(index)) {
    rng_ += index * 0x6D2B79F5u;  // v3.40: every module its own random values
    wobble_.seed(rng_);
  }

  // Copy the menu settings into the synth objects. Called only when something changed.
  void configure(const patch::OutCfg &c) {
    // A new mode starts clean: no envelope left hanging in "sustain" from before.
    if (c.mode != cfg_.mode) {
      env_.gate(false);
      lfo_.resetPhase();
    }
    cfg_ = c;
    wobbleHz_ = c.rate;
    mod_ = c;  // what the synth objects hold now (see modulate)
    syncHz_ = 0;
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
  // vel = 0..1 velocity of the trigger, mod = 0..1 mod wheel, clk = the master clock,
  // seqNote = the sequencer's MIDI note now, zeroNote = the note that is 0 V,
  // rtIn = the level of the retrigger input (v3.14 ports; its rising edge restarts the module).
  // Returns the main output; inverted(), eor() and eoc() are the other three outputs.
  // v3.19: trigB = the Logic mode's input B, cmpV = the voltage the comparator looks at
  HOT float tick(float dt, bool trig, bool retrig, float vel, float mod, const TempoClock &clk, uint8_t seqNote,
             uint8_t zeroNote, bool rtIn = false, bool trigB = false, float cmpV = 0) {
    bool rising = (trig && !lastTrig_) || (trig && retrig);
    bool falling = !trig && lastTrig_;
    lastTrig_ = trig;
    bool restart = rtIn && !lastRt_;  // the retrigger input went high just now
    lastRt_ = rtIn;
    if (trig) ran_ = true;
    const float lo = patch::givesNotes(cfg_.mode) ? -5.0f : patch::outMin(index_), hi = patch::outMax(index_);
    const uint16_t div = patch::DIV_TICKS[cfg_.div < patch::DIV_COUNT ? cfg_.div : patch::DIV_DEFAULT];
    const bool freeLfo = cfg_.mode == OutMode::Lfo || (cfg_.mode == OutMode::LfoGated && cfg_.trigger == patch::TRIG_NONE);
    // Synced LFO: one cycle per `div`. The rate follows the tempo, and at the start of every
    // cycle the phase goes back to 0, so it stays locked to the beat however the tempo moves.
    if (cfg_.sync && (cfg_.mode == OutMode::Lfo || cfg_.mode == OutMode::LfoGated)) {
      float hz = clk.bpm() / 60.0f * 24.0f / div;
      if (std::fabs(hz - syncHz_) > syncHz_ * 0.001f) {  // setParam only when it really changed
        lfo_.setParam("rate", hz);
        syncHz_ = hz;
      }
      uint32_t n = clk.count(div);
      if (n != lastCount_ && freeLfo) lfo_.resetPhase();
      lastCount_ = n;
    }
    float v = 0;
    drums_ = 0;
    switch (cfg_.mode) {
      case OutMode::Off:
        v = 0;
        break;
      case OutMode::Lfo:
      case OutMode::LfoGated:
        if (rising || restart) lfo_.resetPhase();  // every trigger starts the wave from the beginning
        // With a trigger: while that is low the LFO stands still at its offset.
        v = patch::outCentre(index_) + (trig || freeLfo ? lfo_.tick(dt) : cfg_.offset);
        break;
      case OutMode::Envelope:
        if ((rising || restart) && xcfg_.fromZero) {  // v3.42.1: close first, then open again
          drop_ = lastEnv_;
          env_.toZero();
        }
        if (rising || restart) env_.gate(true);  // (again) from the current level up: no click
        if (falling && !cycle_) env_.gate(false);
        if (cycle_) {
          // Cycle (like Maths): rise, fall, and start again by itself. Sustain is skipped:
          // the moment decay reaches the sustain level the release starts.
          if (env_.stage() == synth::Envelope::Stage::Idle) env_.gate(true);
          else if (env_.stage() == synth::Envelope::Stage::Sustain) env_.gate(false);
        }
        v = env_.tick(dt);
        // Falling to 0 takes 20 ms (from the peak): a sudden jump would click in the filter
        drop_ -= mod_.peak * dt / 0.02f;
        if (v < drop_) v = drop_;
        else drop_ = 0;
        lastEnv_ = v;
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
      case OutMode::Clock:
        v = clk.pulse(div) ? hi : 0;
        break;
      case OutMode::SeqPitch:
        v = (seqNote - (int)zeroNote) / 12.0f;  // 1 V per octave
        break;
      case OutMode::MidiPitch:  // v3.35: a MIDI voice, for a 3rd and 4th oscillator
        v = pitchV_;
        break;
      case OutMode::SampleHold:
        // Sample & hold of noise: every trigger picks a new voltage between offset - depth and
        // offset + depth around the jack's centre, and holds it until the next trigger.
        if (rising || restart) sh_ = cfg_.offset + mod_.depth * (2.0f * random01() - 1.0f);
        v = patch::outCentre(index_) + sh_;
        break;
      case OutMode::Noise:  // a new value every tick (1 ms), in the colour you chose (noise.h)
        v = patch::outCentre(index_) + cfg_.offset +
            mod_.depth * noise_.tick((noise::Type)xcfg_.noise, 2.0f * random01() - 1.0f);
        break;
      case OutMode::Quantizer:
        // The signal patched in (it arrives as the offset) -> semitones -> the nearest note of the
        // scale. Without a trigger it follows all the time, with one it only looks when that comes.
        if (cfg_.trigger == patch::TRIG_NONE || rising || restart)
          qNote_ = scale::nearestHyst(cfg_.offset * 12.0f + zeroNote, qNote_, qKey_, qScale_, 0.15f);
        v = (qNote_ - (int)zeroNote) / 12.0f;
        break;
      case OutMode::Wobble:  // v3.40: the signal patched in (it arrives as the offset) plus the wobble
        v = cfg_.offset;
        if (!still_) v += mod_.depth * wobble_.tick(dt, (wobble::Type)xcfg_.wobble, wobbleHz_);
        break;
      case OutMode::Euclid:
      case OutMode::Drums:
      case OutMode::Logic:
        v = rhythmTick(trig, restart, trigB, cmpV, clk, div) ? hi : 0;
        break;
      default:
        break;
    }
    // Level (a VCA in the module): an LFO shrinks towards its centre, everything else towards 0 V.
    bool lfo = cfg_.mode == OutMode::Lfo || cfg_.mode == OutMode::LfoGated;
    bool centred = patch::swings(cfg_.mode);  // swings around a centre
    float centre = centred ? patch::outCentre(index_) + cfg_.offset : 0.0f;
    // Sample & hold: a cable on the offset moves it all the time (that is the signal it samples),
    // but the held voltage must stand still, so its level scales around the middle of the range.
    if (cfg_.mode == OutMode::SampleHold) centre = patch::outCentre(index_);
    v = centre + (v - centre) * level_;
    v = v < lo ? lo : (v > hi ? hi : v);
    // The other outputs (v3.14):
    //   inverted: mirrored around the LFO's centre, or upside down inside the envelope / gate range
    //   EOR (end of rise): high from the top of the attack until the next rise starts
    //   EOC (end of cycle): high once the envelope is back at rest (after it ran once)
    // For an LFO: EOR = the second half of every cycle, EOC = a 5 ms pulse at the start of a cycle.
    // For gate-like modes: EOR = the trigger, EOC = the trigger is low again.
    if (lfo) {
      inv_ = 2 * centre - v;
      float ph = lfo_.phase();
      if (ph < lastPhase_) pulseMs_ = 5;  // the phase wrapped: a new cycle
      lastPhase_ = ph;
      eor_ = ph >= 0.5f;
      eoc_ = pulseMs_ > 0;
      if (pulseMs_ > 0) pulseMs_ -= dt * 1000.0f;
    } else if (cfg_.mode == OutMode::Envelope) {
      inv_ = mod_.peak * level_ - v;
      auto st = env_.stage();
      if (st == synth::Envelope::Stage::Attack) {
        eor_ = false;
        ranEnv_ = true;
      } else if (lastStage_ == synth::Envelope::Stage::Attack) {
        eor_ = true;  // the attack just ended
      }
      lastStage_ = st;
      eoc_ = ranEnv_ && st == synth::Envelope::Stage::Idle;
    } else {
      inv_ = centred ? 2 * centre - v
             : (cfg_.mode == OutMode::Fixed || patch::givesNotes(cfg_.mode)) ? -v : hi * level_ - v;
      eor_ = trig;
      eoc_ = ran_ && !trig;
      if (cfg_.mode == OutMode::Euclid || cfg_.mode == OutMode::Drums || cfg_.mode == OutMode::Logic) {
        // v3.19: EOR = the gate (Drums: only the accented hits), EOC = the gate is low
        eor_ = cfg_.mode == OutMode::Drums ? gate_ && accent_ : gate_;
        eoc_ = !gate_;
      }
    }
    inv_ = inv_ < lo ? lo : (inv_ > hi ? hi : inv_);
    return v;
  }

  // The modules of the group Rhythm. Gives the gate
  SELDOM bool rhythmTick(bool trig, bool restart, bool trigB, float cmpV, const TempoClock &clk, uint16_t div) {
    const patch::RhythmCfg &r = rcfg_;
    if (cfg_.mode == OutMode::Logic) return gate_ = logic_.tick((rhythm::Op)r.op, trig, trigB, r.chance, cmpV > r.level, random01());
    // the step = the clock counted in the output's note length; the retrigger input
    // starts the pattern from its first step
    uint32_t st = clk.count(div);
    if (restart) base_ = st;
    uint32_t step = st - base_;
    bool hit = cfg_.mode == OutMode::Euclid ? rhythm::euclid(r.steps, r.hits, r.rotate, step)
                                             : rhythm::drumHit(r.voice, r.map, r.fill, step);
    gate_ = clk.running() && player_.tick(st, clk.phase(div), hit, r.chance, r.ratchet, random01());
    // v3.24: the other parts of the drum map too, for the "Drums ..." trigger sources. Our own
    // part is copied, so that a hit that CHANCE left out is left out everywhere.
    for (int p = 0; cfg_.mode == OutMode::Drums && p < rhythm::VOICES; p++) {
      bool on = p == r.voice ? gate_
                             : clk.running() && kit_[p].tick(st, clk.phase(div), rhythm::drumHit(p, r.map, r.fill, step),
                                                             r.chance, r.ratchet, random01());
      if (on) drums_ |= 1 << p;
    }
    accent_ = cfg_.mode == OutMode::Drums && player_.fired() && rhythm::drumAccent(r.voice, r.map, step);
    return gate_;
  }

  // The v3.14 port settings of this module
  void setPorts(const patch::PortCfg &p) {
    cycle_ = p.cycle;
    level_ = p.level;
  }
  void setStill(bool on) { still_ = on; }  // v3.45.2 Wobble: let the signal through without the wobble
  void setNatural(bool on) { env_.setNatural(on); }  // v3.43
  void setRhythm(const patch::RhythmCfg &r) { rcfg_ = r; }  // v3.19
  void setExtra(const patch::ExtraCfg &x, const patch::ScaleCfg &sc) {  // v3.38
    xcfg_ = x;
    qKey_ = x.qscale ? x.qkey : sc.key;
    qScale_ = x.qscale ? x.qscale - 1 : sc.type;
  }
  void setPitch(float v) { pitchV_ = v; }  // v3.35: volts for MIDI pitch
  void setLevel(float l) { level_ = l < 0 ? 0 : l > 1 ? 1 : l; }
  // v3.46 a Noise module on a jack plays there at the speed of sound (sampler.cpp). 5 V = 1
  void hiss(int out) const { sampler::hiss(out, (noise::Type)xcfg_.noise, mod_.depth / 5, cfg_.offset / 5); }
  float inverted() const { return inv_; }
  bool eor() const { return eor_; }
  bool eoc() const { return eoc_; }
  uint8_t drums() const { return drums_; }  // Drums: bit per part

  // Internal cables: the engine hands over the values after modulation (knob + amount x source).
  // setParam goes through a name lookup, so it is only called when a value really moved.
  void modulate(const patch::OutCfg &m) {
    auto upd = [](float &have, float want, synth::Modulator &obj, const char *name) {
      if (std::fabs(want - have) > 1e-4f * (std::fabs(have) + 1e-3f)) {
        obj.setParam(name, want);
        have = want;
      }
    };
    if (!cfg_.sync) upd(mod_.rate, m.rate, lfo_, "rate");  // synced: the clock sets the rate
    upd(mod_.depth, m.depth, lfo_, "depth");
    upd(mod_.offset, m.offset, lfo_, "offset");
    upd(mod_.attack, m.attack, env_, "attack");
    upd(mod_.decay, m.decay, env_, "decay");
    upd(mod_.sustain, m.sustain, env_, "sustain");
    upd(mod_.release, m.release, env_, "release");
    upd(mod_.peak, m.peak, env_, "peak");
    cfg_.fixedV = m.fixedV;
    wobbleHz_ = m.rate;
    cfg_.offset = m.offset;  // a gated LFO rests at its offset
  }

  // For the screen
  float phase() const { return lfo_.phase(); }
  uint8_t stage() const { return (uint8_t)env_.stage(); }  // 0 idle, 1 attack, 2 decay, 3 sustain, 4 release
  float rateHz() const { return cfg_.sync && syncHz_ > 0 ? syncHz_ : cfg_.rate; }

 private:
  int index_;
  patch::OutCfg cfg_{};
  patch::OutCfg mod_{};  // the values last given to lfo_/env_ (knob + cables)
  synth::Lfo lfo_;
  synth::Envelope env_;
  bool lastTrig_ = false, lastRt_ = false;
  bool cycle_ = false;
  float pitchV_ = 0;
  // v3.38
  patch::ExtraCfg xcfg_{};
  float drop_ = 0, lastEnv_ = 0;  // envelope that starts from 0: the way down
  noise::Noise noise_;
  wobble::Wobble wobble_;
  bool still_ = false;  // see setStill()
  float wobbleHz_ = 1;
  int qNote_ = 60, qKey_ = 0, qScale_ = 0;
  float level_ = 1.0f;
  // the other outputs, worked out in tick()
  float inv_ = 0, lastPhase_ = 0, pulseMs_ = 0;
  bool eor_ = false, eoc_ = false, ran_ = false, ranEnv_ = false;
  // Sample & hold: the held voltage and a small random number generator (xorshift32:
  // three shifts and XORs give a new, well-mixed 32-bit number every call)
  float sh_ = 0;
  // v3.19 rhythm / logic
  patch::RhythmCfg rcfg_{};
  rhythm::StepPlayer player_;
  rhythm::StepPlayer kit_[rhythm::VOICES];  // Drums: one per part
  uint8_t drums_ = 0;                       // Drums: which parts are high now (bit = part)
  rhythm::Logic logic_;
  uint32_t base_ = 0;
  bool gate_ = false, accent_ = false;
  uint32_t rng_ = 0x9E3779B9u;
  float random01() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return (rng_ >> 8) * (1.0f / 16777216.0f);  // 0..1
  }
  synth::Envelope::Stage lastStage_ = synth::Envelope::Stage::Idle;
  float syncHz_ = 0;
  uint32_t lastCount_ = 0;
};
}  // namespace

// ---------------------------------------------------------------- shared state
static SemaphoreHandle_t mtx;  // guards `pending`, `live` and the small flags below
// In the PSRAM (v3.44): the settings are almost 4 KB now, and WiFi needs the internal RAM
static patch::Settings &pendingRef() {
  static patch::Settings &t = inPsram<patch::Settings>();
  return t;
}
static uint32_t pendingVersion = 0;
static Live liveData{};
static uint8_t mutes = 0;
static int ledOverride = -1;
static int selectReq = -1;  // v3.23: a "Select its CV" press the screen has not handled yet, 0-7
static bool selectByButton = false;
static bool rewindReq = false;  // v3.31: back to the first step
static int8_t runReq = -1;  // v3.29: 0 = Stop, 1 = Start was pressed (web page, menu), -1 = nothing
static uint8_t recReq = 0;  // v3.25: 1 = Record was pressed (web page, menu), 2 = cancel
static patch::DrumSeqCfg recorded;  // a finished recording, until takeDrums()
static bool recordedNew = false;
static int recordedPat = 0;  // the pattern it was recorded into
static int patReq = -1;      // v3.26: pattern asked for by the web page, -1 = none
static int seqReq[2] = {-1, -1};  // v3.28: a bank for each sequencer, asked for by the web page
static volatile uint32_t drumTakeCount = 0;
static int noteReq = -1;     // v3.44: record / stop on sequencer 0 or 1 was pressed, -2 = cancel, -1 = nothing
static patch::SeqTake take;  // a finished note recording, until takeNotes()
static bool takeNew = false;
static int takeSeq = 0, takeBank = 0;
static switcher::Rule rulesNew[switcher::RULES];  // v3.52, see setRules()
static uint32_t rulesVersion = 0;
static int patchGoto = -1;  // v3.38: a MIDI program change asks for this patch, -1 = none
static int patchStep = 0;  // v3.20: Next / Previous patch presses not yet handled by the web task
static volatile bool calMute = false;  // VCO calibration: all CV outs at 0 V
static volatile bool testHold = false;  // v3.47 the drift test: the same, and it has both V/oct jacks
static bool cvQuiet() { return calMute || testHold; }
static Glide glides[2];              // v3.42, per V/oct jack
static uint32_t glideTrig[2];        // the note count of its voice, and if its key was down: tied or not?
static bool glideGate[2];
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
  // Real-time bytes (0xF8 clock, 0xFA start, 0xFB continue, 0xFC stop) may come anywhere,
  // even between the data bytes of a note: they go to `rt` and don't disturb the parsing.
  bool feed(uint8_t b, uint8_t &st, uint8_t &d1, uint8_t &d2, uint8_t &rt) {
    rt = 0;
    if (b >= 0xF8) {
      rt = b;
      return false;
    }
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
// v3.15.7 diagnostics: time per part of the tick (max of the last second), to find what makes
// a tick take milliseconds. secMark(k) = "part k starts now".
static uint32_t statSumUs = 0, statTicks = 0, statMissed = 0;
static volatile uint32_t engAvgUs = 0, engTicksPerSec = 0, engMissedPerSec = 0;
static uint32_t secT0 = 0, secMax[10] = {}, secShow[10] = {}, secSum[10] = {}, secAvg[10] = {};  // avg: v3.60.1
static int secPrev = -1;
static void HOT secMark(int k) {
  uint32_t t = micros();
  if (secPrev >= 0) {
    if (t - secT0 > secMax[secPrev]) secMax[secPrev] = t - secT0;
    secSum[secPrev] += t - secT0;
  }
  secPrev = k;
  secT0 = t;
}

// Everything the engine remembers between two rounds. Outside the task (v3.60.2): the parts of the task that are
// functions of their own can then use it without being handed a list of where everything is.
namespace {
namespace eng {
Output *outputs[patch::NUM_MODULES];
patch::Settings cfg;
VoiceAllocator voices;
MidiParser parser;
TempoClock clk;
DrumSeq drums;        // v3.25
patch::DrumSeqCfg dcfg;  // v3.26: the drum settings with the pattern that plays in them
int drumPat = 0, nextPat = -1;  // the pattern that plays, and the one that waits for the next bar
int lastPatSetting = -1;
patch::SeqCfg scfg[2];   // v3.28: the sequencers' settings with the bank that plays in them
int seqBank[2] = {0, 0}, nextSeq[2] = {-1, -1}, lastSeqSetting[2] = {-1, -1};
int allBank = 0;                // where the Next bank button is
bool seqPortWas[2][2] = {};
uint8_t trigMutes = 0;          // lanes muted by their mute input
bool portWas[2 + patch::NUM_PADS] = {};  // the drum inputs at the last tick, for their edges
uint32_t lastBar = 0;
int lastBarLen = 0;
bool prevTrig[patch::TRIG_COUNT] = {};  // all trigger sources at the last tick, for the
                                               // inputs of the sequencers (they run before the sources)
uint8_t prevDrumOut = 0;
joins::Inputs joined;  // v3.58: the inputs with more than one cable
switcher::Watch watch[switcher::RULES];  // v3.52: the rules that switch patches and banks
uint32_t rulesSeen = 0;
bool recWas = false;  // it was armed or recording at the last tick
Sequencer seq, seqB;  // sequencer 1 (or the song) and sequencer 2 (v3.22)
patch::SeqMoreNow smore[2];  // v3.44: steps 17..64 and the velocities of the bank that plays
NoteRec noteRec;
uint32_t clickTick = 0;
int recSeq = 0, recBank = 0;        // where it records into
uint8_t liveKey = 60;               // the newest MIDI key
bool liveOn = false, liveHit = false;
int seqKey[2] = {-1, -1};           // the key each sequencer holds down on the MIDI voices
float lastBpmSetting = -1;
uint32_t seenVersion = 0;
uint32_t lastTrigCount[VoiceAllocator::MAX_VOICES + 1] = {};  // voice 1..4, any
uint8_t prevMutesPressed = 0, ledsShown = 0xFF;
bool padWas[patch::NUM_PADS] = {};  // v3.23: the sample pads' triggers at the last tick
uint8_t prevGates = 0;          // v3.16: for the edges of the gate inputs
float audioLvl[2] = {0, 0};     // v3.16: audio in L / R level, 0..1 (10 Vpp = 1)
bool audioGate[2] = {false, false};
uint32_t audioReadMs = 0;
bool ledsValid = false;
uint8_t modWheel = 0;
float bend = 0;
uint32_t midiCount = 0, worstUs = 0, worstReset = 0;
uint32_t midiBytes = 0, midiLastMs = 0;  // input check: any byte at all, and when
uint8_t midiLastCh = 0;
float lastVoct[2] = {NAN, NAN};
uint8_t ccVal[128] = {};  // last value of every MIDI CC, for the internal cables
uint32_t keyDown[4] = {};  // v3.38: a bit per MIDI key that is down now
uint8_t noteVel[patch::NUM_NOTE_OUT] = {};
bool noteHit[patch::NUM_NOTE_OUT] = {};   // pressed since the last tick
uint32_t pcMs[patch::NUM_PC_OUT] = {};    // when that program change came, 0 = never
int lastCc = -1;          // the CC that moved last ("learn" on the web page)
float prevCv[patch::NUM_OUT] = {};
float prevMod[patch::NUM_MODULES] = {};               // last tick's main output per module
uint8_t prevDrums = 0;  // the parts of the first Drums module
bool prevEor[patch::NUM_MODULES] = {}, prevEoc[patch::NUM_MODULES] = {};
bool padsNew = false;
int keyT = 0;  // last MIDI key - C4, transposes the sequencer when that is switched on

// v3.60.2 What this patch uses. Worked out when the settings change, so that a round does nothing for the rest
uint8_t act[patch::NUM_MODULES], numAct = 0;   // the modules that are on
uint8_t cable[patch::NUM_MODS], numCables = 0;  // the cables that go to one of those
bool bankIns = false, rulesOn = false, joinsOn = false, scanOnce = true, noises = false, soundJack = false, soundWas = true;
int drumsMod = -1;       // the first Drums module
uint8_t padMask = 0;     // the pads that have a sample
uint16_t lastHeld = 0;   // the buttons and gates that were down when they were last looked at
bool lastRun = false, look = true;  // look: look at them, also when nothing moved
DrumSeq::Rec lastRec = DrumSeq::Rec::Idle;
uint8_t muteMask = 0;    // buttons that mute
uint16_t on16 = 0;
int btnTranspose = 0;    // semitones added by the Transpose controls that are on now
uint8_t midiLate = 1;    // the MIDI keys and program changes: this many rounds more
bool noteWas = false, driveWas = true, hissing[3] = {true, true, true};
float linAt[2] = {NAN, NAN}, linV[2] = {0, 0};
uint32_t rounds = 0;
patch::PlayCfg play2;
bool srcTrig[patch::TRIG_COUNT] = {};    // on now?
bool srcRetrig[patch::TRIG_COUNT] = {};  // fired again without going low
float srcVel[patch::TRIG_COUNT];         // how hard, 0..1

SELDOM void plan() {
  // Pads were not looked at without samples: a trigger that is on already is not a hit
  if (!padMask && rounds)
    for (bool &w : padWas) w = true;
  numAct = numCables = padMask = 0;
  drumsMod = -1;
  joinsOn = noises = false;
  for (int i = 0; i < patch::NUM_MODULES; i++) {
    const auto mode = cfg.module(i).mode;
    if (mode == patch::OutMode::Off) {
      prevMod[i] = 0;
      prevEor[i] = prevEoc[i] = false;
      continue;
    }
    act[numAct++] = i;
    noises |= mode == patch::OutMode::Noise;
    if (mode == patch::OutMode::Drums && drumsMod < 0) drumsMod = i;
  }
  if (drumsMod < 0) prevDrums = 0;
  for (int k = 0; k < patch::NUM_MODS; k++) {
    const patch::ModRoute &m = cfg.route(k);
    if (m.src != patch::ModSrc::Off && m.dst < patch::NUM_MODULES && cfg.module(m.dst).mode != patch::OutMode::Off)
      cable[numCables++] = k;
  }
  for (const patch::JoinCfg &j : cfg.join) joinsOn |= j.to != 0;
  scanOnce = true;
  const uint8_t none = patch::TRIG_NONE;
  bankIns = joinsOn || cfg.bank.next != none || cfg.bank.prev != none;
  for (int q = 0; q < 2; q++) bankIns |= cfg.seqBank[q].next != none || cfg.seqBank[q].prev != none;
  for (int p = 0; p < patch::NUM_PADS; p++) {
    bankIns |= cfg.bank.mute[p] != none;
    if (cfg.pads[p].file[0]) padMask |= 1 << p;
  }
  soundJack = noises || patch::audioJack(cfg) >= 0;
  drums.setBar(cfg.bar.beats);
  play2 = patch::PlayCfg();
  play2.transpose = cfg.seq2.transpose;
  play2.direction = cfg.seq2.direction;
  // The sources that are gone stay off; the others are filled in again this round
  for (int k = 0; k < patch::TRIG_COUNT; k++) srcTrig[k] = srcRetrig[k] = false, srcVel[k] = 1.0f;
  audioReadMs = 0;
  midiLate = 30;
  look = true;
}
}  // namespace eng
}  // namespace

static void HOT task(void *) {
  using namespace eng;
  // In the PSRAM (v3.60.2, all of them): the internal RAM is almost full, and a module that is off costs nothing
  for (int i = 0; i < patch::NUM_MODULES; i++) outputs[i] = new (PsramAllocator<Output>().allocate(1)) Output(i);
  TickType_t wake = xTaskGetTickCount();
  stall::Heart heart("engine", 100);
  uint32_t prevUs = micros(), gapWorstUs = 0, lateTicks = 0;
  for (;;) {
    // Every 1 ms (FreeRTOS tick = 1 kHz on the ESP32). v3.28.2: when a tick took longer than that,
    // vTaskDelayUntil() does not wait at all, to catch up. With a heavy patch it never would, and the
    // web page and OTA (same core, lower priority) got no time at all. Now we always step aside for a
    // moment and count on from there; the clock stays right, because it uses the real time (dt).
    if (xTaskGetTickCount() - wake >= 1) {
      vTaskDelay(1);
      wake = xTaskGetTickCount();
    } else {
      vTaskDelayUntil(&wake, 1);
    }
    uint32_t t0 = micros();
    const uint32_t nowMs = millis();  // once: it divides a 64-bit number
    secPrev = -1;
    // Real time since the last tick. Normally 1 ms, but while the flash is being written
    // (settings saved, log written) the ESP32 pauses code running from flash on BOTH cores
    // for a few ms. With the real time the clock, sequencer and LFOs catch up afterwards
    // instead of falling behind (they used to assume 1 ms, so every pause made them late).
    uint32_t gapUs = t0 - prevUs;
    prevUs = t0;
    if (gapUs > gapWorstUs) gapWorstUs = gapUs;
    heart.beat();
    if (gapUs > 3000) lateTicks++;
    float dt = gapUs > 50000 ? 0.05f : gapUs / 1e6f;  // never jump more than 50 ms at once

    // 1. new settings from the menu?
    if (pendingVersion != seenVersion) [&]() SELDOM {
      Lock lk;
      cfg = pendingRef();
      if (takeNew) patch::putTake(cfg, takeSeq, takeBank, take);  // the ui task has not fetched it yet
      if (cfg.bank.pattern != lastPatSetting) {  // another start pattern was chosen (or a patch loaded)
        nextPat = lastPatSetting = cfg.bank.pattern;
      } else if (nextPat < 0 && patch::patEmpty(cfg, drumPat)) {
        nextPat = cfg.bank.pattern;  // the pattern that played is gone
      }
      for (int q = 0; q < 2; q++) {  // v3.28 the same for the sequencers' banks
        if (cfg.seqBank[q].bank != lastSeqSetting[q]) nextSeq[q] = allBank = lastSeqSetting[q] = cfg.seqBank[q].bank;
        else if (nextSeq[q] < 0 && patch::bankEmpty(cfg, q, seqBank[q]) && !patch::bankEmpty(cfg, q, cfg.seqBank[q].bank))
          nextSeq[q] = cfg.seqBank[q].bank;  // the bank that played was cleared
        scfg[q] = patch::seqWith(cfg, q, seqBank[q]);
        smore[q] = patch::seqMoreOf(cfg, q, seqBank[q]);
      }
      // While it records (or the ui task has not fetched the result yet) the engine has the newest pattern
      if (drums.state() != DrumSeq::Rec::Recording && !recordedNew) dcfg = patch::drumWith(cfg, drumPat);
      padsNew = true;
      seenVersion = pendingVersion;
      for (int i = 0; i < patch::NUM_MODULES; i++) {
        outputs[i]->configure(cfg.module(i));
        outputs[i]->setPorts(cfg.ports(i));
        outputs[i]->setExtra(cfg.extraOf(i), cfg.scale);
        outputs[i]->setNatural(cfg.curveOf(i));
        outputs[i]->setRhythm(cfg.rhythmOf(i));
      }
      voices.setMode(cfg.midi.voices);
      if (cfg.clock.bpm != lastBpmSetting) {
        clk.setBpm(cfg.clock.bpm);
        lastBpmSetting = cfg.clock.bpm;
      }
      lastVoct[0] = lastVoct[1] = NAN;  // rewrite the V/oct DACs
      plan();
    }();

    if (padsNew) {
      sampler::configure(cfg.pads, cfg.padFx, cfg.dist);
      padsNew = false;
    }

    secMark(0);
    // 2. panel
    panel::State ps = panel::read();
    uint8_t pressed = ps.mutes & ~prevMutesPressed;  // buttons that went down just now
    prevMutesPressed = ps.mutes;
    // v3.20: what each button does (patch::BtnFunc). btnOn = the button's own on/off, which is
    // also the trigger source "Button n" and the cable source "Button n" (0 or 1).
    static uint32_t tapMs = 0;    // last "Tap tempo" press
    // v3.23: the 8 gate inputs run through the same code: a rising gate = a press, a high gate =
    // held. So there are 16 "controls": 0-7 the buttons, 8-15 the gates.
    static uint16_t latch = 0;       // "Latch" and "Transpose (on / off)" controls that are on
    static uint8_t gateMutes = 0;    // CVs muted by a gate. Apart from `mutes`, which is saved to
                                     // the flash: a gate can switch many times a second
    const uint16_t held16 = ps.mutes | ps.gates << 8;
    const uint16_t down16 = pressed | (ps.gates & ~prevGates) << 8;
    uint8_t padHits = 0;   // v3.25: sample pads played by a "Drum pad" button or gate
    bool recPress = false;
    int bankPress = 0;     // v3.28: Next / Previous bank
    // v3.60.2 only when one of them moved, or the clock or the recorder that some of them show did
    if (look || held16 != lastHeld || clk.running() != lastRun || drums.state() != lastRec) [&]() SELDOM {
    lastHeld = held16;
    lastRun = clk.running();
    lastRec = drums.state();
    look = down16;  // after a press once more: another control may show what it changed
    muteMask = 0;
    on16 = 0;
    btnTranspose = 0;
    for (int k = 0; k < 16; k++) {
      using F = patch::BtnFunc;
      const uint16_t bit = 1 << k;
      const int cv = k & 7;
      const bool isGate = k >= 8, down = down16 & bit, held = held16 & bit;
      const patch::ButtonCfg &c = isGate ? cfg.gateFn[cv] : cfg.button[cv];
      if (c.func != F::Latch && c.func != F::TransposeLatch)
        latch &= ~bit;  // so a control that gets a latching function later starts "off"
      bool on = held;   // what the trigger "Button n" / "Gate n" and the cables see
      switch (c.func) {
        case F::Mute:
          if (isGate) {
            if (down) gateMutes ^= 1 << cv;
          } else {
            muteMask |= 1 << cv;
          }
          break;
        case F::Latch:
          if (down) latch ^= bit;
          on = latch & bit;
          break;
        case F::SeqReset:
          if (down) clk.resetPos();
          break;
        case F::SeqRun:
          if (down) clk.setRunning(!clk.running());
          if (!isGate) on = clk.running();  // the LED shows "running"
          break;
        case F::TapTempo:
          if (down) {
            uint32_t now = nowMs, d = now - tapMs;
            tapMs = now;
            // two taps 0.2..3 s apart = one quarter note (300..20 BPM)
            if (d >= 200 && d <= 3000) clk.setBpm(60000.0f / d);
          }
          break;
        case F::Transpose:       // while held
        case F::TransposeLatch:  // push = on, push again = off
          if (down && c.func == F::TransposeLatch) latch ^= bit;
          if (c.func == F::TransposeLatch) on = latch & bit;
          if (on) btnTranspose += c.semis;  // several of them add up
          break;
        case F::NextPatch:
        case F::PrevPatch:
          if (down) {
            Lock lk;
            patchStep += c.func == F::NextPatch ? 1 : -1;
          }
          break;
        case F::Select:  // the screen jumps to this CV (ui_task.cpp picks it up)
          if (down) {
            Lock lk;
            selectReq = cv;
            selectByButton = !isGate;
          }
          break;
        case F::DrumPad:
          if (down) padHits |= 1 << cv;
          break;
        case F::Record:
          if (down) recPress = true;
          on = drums.state() != DrumSeq::Rec::Idle;
          break;
        case F::NextBank:
        case F::PrevBank:
          if (down) bankPress += c.func == F::NextBank ? 1 : -1;
          break;
        default: break;  // Gate, None: only the trigger
      }
      if (on) on16 |= bit;
      if (isGate && c.func != F::Mute) gateMutes &= ~(1 << cv);
    }
    for (int g = 0; g < 8; g++) {  // the triggers "Gate n" and "Button n"
      srcTrig[g] = on16 >> (8 + g) & 1;  // the jack itself, or on / off for a Latch gate
      srcTrig[patch::TRIG_BTN1 + g] = on16 >> g & 1;
    }
    }();
    const uint8_t btnOn = on16 & 0xFF, gateOnMask = on16 >> 8;

    secMark(1);
    // 3. MIDI
    if (Serial1.available()) [&]() SELDOM {
    midiLate = 30;
    while (Serial1.available()) {
      uint8_t st, d1, d2, rt;
      uint8_t b = Serial1.read();
      midiBytes++;
      midiLastMs = nowMs;
      bool msg = parser.feed(b, st, d1, d2, rt);
      if (rt == 0xF8) clk.midiTick(nowMs);
      else if (rt == 0xFA) clk.midiStart();
      else if (rt == 0xFB) clk.midiContinue();
      else if (rt == 0xFC) clk.midiStop();
      if (!msg) continue;
      uint8_t ch = (st & 0x0F) + 1, type = st & 0xF0;
      midiLastCh = ch;  // remembered before the channel filter: shows a wrong channel setting
      if (cfg.midi.channel && ch != cfg.midi.channel) continue;  // not our channel
      midiCount++;
      if (type == 0x90 && d2 > 0) {
        voices.noteOn(d1, d2);
        // for "MIDI key transposes": C4 = no change. Not while you record: those keys are the melody.
        if (noteRec.state() == NoteRec::State::Idle) keyT = d1 - 60;
        noteRec.noteOn(d1, d2, clk.pos());
        liveKey = d1;
        liveOn = liveHit = true;
        keyDown[(d1 & 127) >> 5] |= 1u << (d1 & 31);
        for (int k = 0; k < patch::NUM_NOTE_OUT; k++)
          if (cfg.io.note[k] == d1) noteHit[k] = true, noteVel[k] = d2;
      }
      else if (type == 0x80 || type == 0x90) {  // note on with velocity 0 = off
        voices.noteOff(d1, nowMs);
        noteRec.noteOff(d1, clk.pos());
        if (d1 == liveKey) liveOn = false;
        keyDown[(d1 & 127) >> 5] &= ~(1u << (d1 & 31));
      }
      else if (type == 0xC0) {  // program change
        for (int k = 0; k < patch::NUM_PC_OUT; k++)
          if (cfg.io.pc[k] == d1) pcMs[k] = nowMs | 1;
        if (cfg.io.pcLoad) {
          Lock lk;
          patchGoto = d1;
        }
      }
      else if (type == 0xE0) bend = (((d2 << 7) | d1) - 8192) / 8192.0f;
      if (type == 0xB0) {
        ccVal[d1 & 127] = d2;
        lastCc = d1;
      }
      if (type == 0xB0 && d1 == 64) voices.pedal(d2 >= 64, nowMs);  // v3.43 the sustain pedal
      if (type == 0xB0 && d1 == 1) modWheel = d2;
      else if (type == 0xB0 && (d1 == 123 || d1 == 120)) {  // all notes / sound off
        voices.allOff();
        liveOn = false;
        for (auto &k : keyDown) k = 0;
      }
    }
    }();
    voices.tick(nowMs);

    secMark(2);
    // 3b. clock and sequencer
    // v3.16 gate inputs: clock pulses, reset and run (see GateInCfg in patch.h)
    {
      const auto &gi = cfg.gatein;
      // Which gate jacks are patched into this input, one bit each
      auto jacks = [&](uint8_t sel, int in) SELDOM {
        int m = sel >= 1 && sel <= 8 ? 1 << (sel - 1) : 0;
        for (const patch::JoinCfg &j : cfg.join)
          if (j.to == in + 1 && j.src < 8) m |= 1 << j.src;
        return m;
      };
      const bool used = gi.reset || gi.clock || gi.run || joinsOn;
      if (used && ps.gates != prevGates) [&]() SELDOM {
        const int up = ps.gates & ~prevGates;  // the gates that went on just now
        if (up & jacks(gi.reset, joins::IN_CLOCK + 1)) clk.resetPos();
        if (up & jacks(gi.clock, joins::IN_CLOCK)) clk.gateTick(nowMs, patch::DIV_TICKS[gi.div < patch::DIV_COUNT ? gi.div : 14]);
      }();
      if (runReq >= 0 || rewindReq) [&]() SELDOM {
        Lock lk;
        if (runReq >= 0) clk.setRunning(runReq);
        runReq = -1;
        if (rewindReq) clk.resetPos();
        rewindReq = false;
      }();
      if (gi.run) clk.setRunning(ps.gates & jacks(gi.run, joins::IN_CLOCK + 2));  // a patched Run input has the last word
      prevGates = ps.gates;
    }
    clk.tick(dt, nowMs, cfg.clock.source == patch::ClockSrc::Midi || cfg.gatein.clock);
    // v3.25 drum sequencer: Record, then one step of the pattern
    {
      uint8_t req = 0;
      int pr = -1;
      if (recReq || patReq >= 0 || seqReq[0] >= 0 || seqReq[1] >= 0) [&]() SELDOM {
        Lock lk;
        req = recReq;
        recReq = 0;
        pr = patReq;
        patReq = -1;
        for (int q = 0; q < 2; q++) {
          if (seqReq[q] >= 0) nextSeq[q] = allBank = seqReq[q];
          seqReq[q] = -1;
        }
      }();
      if (pr >= 0) nextPat = allBank = pr;
      const int bar = (cfg.bar.beats < 1 ? 1 : cfg.bar.beats) * 24;
      const uint32_t barNow = clk.count((uint16_t)bar);
      const bool newBar = barNow != lastBar && bar == lastBarLen;  // not because the bars got another length
      lastBar = barNow;
      lastBarLen = bar;
      if (pr >= 0 || req || recPress || bankPress || nextPat >= 0 || nextSeq[0] >= 0 || nextSeq[1] >= 0 || bankIns || rulesOn ||
          rulesSeen != rulesVersion) [&]() SELDOM {
      // v3.26 inputs: next / previous pattern, and a mute per lane
      auto rose = [&](int k, uint8_t src) {  // k = 0, 1: next, previous. 2..: the mutes (joins.h has the same order)
        const bool own = src < patch::TRIG_COUNT && prevTrig[src];
        const int in = joins::IN_DRUM + k;
        const bool now = k < 2 || cfg.bank.muteMode ? joined.edges(in, own) : joined.high(in, own), up = now && !portWas[k];
        portWas[k] = now;
        return up;
      };
      const int from = nextPat >= 0 ? nextPat : drumPat;  // two presses in one bar = two patterns on
      if (rose(0, cfg.bank.next)) nextPat = patch::patStep(cfg, from, 1);
      if (rose(1, cfg.bank.prev)) nextPat = patch::patStep(cfg, from, -1);
      // v3.28 banks of the sequencers: their own inputs, or the button that moves everything
      for (int q = 0; q < 2; q++) {
        const uint8_t src[2] = {cfg.seqBank[q].next, cfg.seqBank[q].prev};
        for (int k = 0; k < 2; k++) {
          const bool now = joined.edges(joins::IN_SEQ + q * 5 + 3 + k, src[k] < patch::TRIG_COUNT && prevTrig[src[k]]);
          const bool up = now && !seqPortWas[q][k];
          seqPortWas[q][k] = now;
          if (up) nextSeq[q] = allBank = patch::bankStep(cfg, q, nextSeq[q] >= 0 ? nextSeq[q] : seqBank[q], k ? -1 : 1);
        }
      }
      // v3.52 the rules (switcher.h). They look at the triggers and voltages of the last tick, like the
      // inputs above. Not during the drift test: that has to stay on its own patch.
      if (rulesSeen != rulesVersion) {
        Lock lk;
        rulesOn = false;
        for (int k = 0; k < switcher::RULES; k++) {
          watch[k].set(rulesNew[k]);
          rulesOn |= rulesNew[k].source != switcher::Source::None;
        }
        rulesSeen = rulesVersion;
      }
      for (auto &w : watch) {
        using namespace switcher;
        const Rule &r = w.rule();
        if (r.source == Source::None || testHold) continue;
        const float value = r.source == Source::Trigger ? prevTrig[r.which]
                            : r.source == Source::CvOut ? prevCv[r.which]
                            : r.source == Source::Key   ? keyDown[r.which >> 5] >> (r.which & 31) & 1
                                                        : ccVal[r.which];
        if (!w.tick(nowMs, value, r.only == patch::TRIG_NONE || prevTrig[r.only])) continue;
        const int dir = r.to == TO_NEXT ? 1 : r.to == TO_PREV ? -1 : 0, to = r.to - TO_FIRST;
        if (r.target == Target::Patch) {
          Lock lk;
          if (dir) patchStep += dir;
          else patchGoto = to;
        } else if (r.target == Target::AllBanks) {
          if (dir) {
            bankPress += dir;
          } else {
            allBank = to;
            for (int q = 0; q < 2; q++)
              if (!patch::bankEmpty(cfg, q, to)) nextSeq[q] = to;
            if (!patch::patEmpty(cfg, to)) nextPat = to;
          }
        } else {
          const int q = r.target == Target::Seq2;
          nextSeq[q] = allBank = dir ? patch::bankStep(cfg, q, nextSeq[q] >= 0 ? nextSeq[q] : seqBank[q], dir) : to;
        }
      }
      if (bankPress) {
        allBank = patch::allStep(cfg, allBank, bankPress > 0 ? 1 : -1);
        for (int q = 0; q < 2; q++)
          if (!patch::bankEmpty(cfg, q, allBank)) nextSeq[q] = allBank;
        if (!patch::patEmpty(cfg, allBank)) nextPat = allBank;
      }
      for (int p = 0; p < patch::NUM_PADS; p++) {
        const bool up = rose(2 + p, cfg.bank.mute[p]);
        if (!cfg.bank.muteMode || cfg.bank.mute[p] == patch::TRIG_NONE) {
          trigMutes = (trigMutes & ~(1 << p)) | portWas[2 + p] << p;
        } else if (up) {
          trigMutes ^= 1 << p;
        }
      }
      // Change pattern on the bar (at once when nothing plays), and never during a recording
      for (int q = 0; q < 2; q++)
        if (nextSeq[q] >= 0 && (newBar || !clk.running())) {
          seqBank[q] = nextSeq[q];
          nextSeq[q] = -1;
          scfg[q] = patch::seqWith(cfg, q, seqBank[q]);
          smore[q] = patch::seqMoreOf(cfg, q, seqBank[q]);
        }
      if (nextPat >= 0 && drums.state() == DrumSeq::Rec::Idle && !recordedNew) {
        const bool still = !clk.running() || !dcfg.on;
        if (nextPat == drumPat) {
          nextPat = -1;
        } else if (newBar || still) {
          drumPat = nextPat;
          nextPat = -1;
          dcfg = patch::drumWith(cfg, drumPat);
          drums.startAt(barNow * bar);
        }
      }
      if (req == 2) {
        drums.cancel();
      } else if (req == 1 || recPress) {
        if (!clk.running() && !clk.external() && !cfg.gatein.run) {  // a stopped clock: start it, bar 1 is the downbeat
          clk.resetPos();
          clk.setRunning(true);
        }
        drums.toggleRecord(clk, dcfg);
      }
      }();
    }
    const DrumSeq::Rec recBefore = drums.state();
    const uint8_t drumMuted = cfg.bank.mutes ^ trigMutes;
    const uint8_t drumOut = drums.tick(clk, dcfg) & ~drumMuted;
    if (recWas || recBefore != DrumSeq::Rec::Idle || drums.state() != DrumSeq::Rec::Idle) [&]() SELDOM {
    if (recBefore != DrumSeq::Rec::Idle) recWas = true;
    const bool recDone = drums.takeDone();
    if (recWas && drums.state() == DrumSeq::Rec::Idle) {
      recWas = false;
      // Nothing was recorded: read the settings again, a change made meanwhile was held back
      if (!recDone) seenVersion--;
    }
    if (recDone) {
      Lock lk;
      recorded = dcfg;
      recordedPat = drumPat;
      recordedNew = true;
    }
    }();
    // v3.44 recording notes (noterec.h)
    if (noteReq != -1 || noteWas || noteRec.state() != NoteRec::State::Idle) [&]() SELDOM {
      int req;
      {
        Lock lk;
        req = noteReq;
        noteReq = -1;
      }
      if (req == -2) {
        noteRec.cancel();
      } else if (req >= 0 && noteRec.state() != NoteRec::State::Idle) {
        noteRec.stop(clk);
      } else if (req >= 0) {
        if (!clk.running() && !clk.external() && !cfg.gatein.run) {
          clk.resetPos();
          clk.setRunning(true);
        }
        recSeq = req & 1;
        recBank = cfg.seqBank[recSeq].bank & 7;
        noteRec.arm(clk, cfg.bar.beats, cfg.seqMore[recSeq].recBars, cfg.seqMore[recSeq].recDiv);
      }
      noteRec.tick(clk);
      patch::SeqTake t;
      if (noteRec.takeDone(t)) {
        t.toMidi = !patch::seqUsed(cfg, recSeq);  // no jack follows this sequencer: play the MIDI voices
        patch::putTake(cfg, recSeq, recBank, t);
        // From here on it plays, without waiting for the ui task to save it
        seqBank[recSeq] = lastSeqSetting[recSeq] = recBank;
        nextSeq[recSeq] = -1;
        scfg[recSeq] = patch::seqWith(cfg, recSeq, recBank);
        smore[recSeq] = patch::seqMoreOf(cfg, recSeq, recBank);
        (recSeq ? seqB : seq).startAt(clk, noteRec.startTicks(), patch::DIV_TICKS[t.div]);
        keyT = 0;  // it starts as you played it; the next key can transpose it
        Lock lk;
        take = t;
        takeSeq = recSeq;
        takeBank = recBank;
        takeNew = true;
        plan();
      }
      noteWas = noteRec.state() != NoteRec::State::Idle;
    }();
    // The Transpose buttons move both sequencers and the MIDI voices (below). int8_t is wide
    // enough for the setting, not for the sum of 8 buttons, so they go in through keyT.
    const int moveT = btnTranspose + (cfg.play.keyTranspose ? keyT : 0);
    // v3.26 the sequencers' inputs. "Clock" has no note length of its own here: a quarter note.
    // "MIDI any" on the run input = the keys under your fingers, not the voices: a voice also goes on
    // with the sustain pedal down, and then the sequencer would never stop.
    const bool keyHeld = keyDown[0] | keyDown[1] | keyDown[2] | keyDown[3];
    auto seqInputs = [&](int q) {
      const patch::SeqPortCfg &p = cfg.seqPort[q];
      const int in0 = joins::IN_SEQ + q * 5;
      auto on = [&](uint8_t src) {
        return src == patch::TRIG_CLOCK ? clk.pulse(24) : src < patch::TRIG_COUNT && prevTrig[src];
      };
      Sequencer::Inputs in;
      in.patched = p.run != patch::TRIG_NONE || p.dir != patch::TRIG_NONE || p.reset != patch::TRIG_NONE;
      in.run = p.run == patch::TRIG_NONE ||
               joined.high(in0, p.run == patch::TRIG_MIDI_ANY ? Sequencer::keyRun(keyHeld, liveHit, p.cont) : on(p.run));
      in.reverse = joined.high(in0 + 1, on(p.dir));
      in.reset = joined.edges(in0 + 2, on(p.reset));
      in.cont = p.cont;
      return in;
    };
    seq.tick(clk, scfg[0], songs().current(), cfg.play, moveT, seqInputs(0), &smore[0]);
    // v3.22 second sequencer: its own steps, length, speed and direction on the same clock
    const bool two2 = cfg.seq2.on;
    if (two2 || noteRec.state() != NoteRec::State::Idle)  // off: nobody listens
      seqB.tick(clk, scfg[1], nullptr, play2, moveT, seqInputs(1), &smore[1]);
    // While you record into a sequencer it is silent, and its jacks play your keys: you hear the
    // same sound as when it plays back
    const bool recNow = noteRec.state() >= NoteRec::State::Count;
    if (recNow) (recSeq ? seqB : seq).live(liveKey, liveOn, liveHit);
    liveHit = false;
    // v3.44 a sequencer can press the keys of the MIDI voices, so any MIDI patch plays the recording
    if (cfg.seqMore[0].toMidi || cfg.seqMore[1].toMidi || seqKey[0] >= 0 || seqKey[1] >= 0) [&]() SELDOM {
    for (int q = 0; q < 2; q++) {
      const Sequencer &sq = q ? seqB : seq;
      const bool on = cfg.seqMore[q].toMidi && (q == 0 || two2) && !(recNow && recSeq == q) && sq.gate();
      if (seqKey[q] >= 0 && (!on || sq.retrig())) {
        voices.noteOff((uint8_t)seqKey[q], nowMs);
        seqKey[q] = -1;
      }
      if (on && seqKey[q] < 0) {
        const int n = sq.note() - btnTranspose;  // the MIDI voices add the Transpose buttons themselves
        seqKey[q] = n < 0 ? 0 : n > 127 ? 127 : n;
        voices.noteOn((uint8_t)seqKey[q], sq.vel() ? sq.vel() : 100);
      }
    }
    }();
    // Voice 1 = sequencer 1. Voice 2 = sequencer 2 when it is on, else voice 2 of sequencer 1.
    auto seqNote = [&](int k) { return k == 1 && two2 ? seqB.note(0) : seq.note(k); };
    auto midiNote = [&](uint8_t n) {  // MIDI note + the Transpose buttons, then into the key
      int t = n + btnTranspose;
      uint8_t m = (uint8_t)(t < 0 ? 0 : t > 127 ? 127 : t);
      return cfg.scale.snapMidi ? scale::snap(m, cfg.scale.key, cfg.scale.type) : m;
    };

    // Sequencer notes in key (when that is on): a rest (0) stays a rest
    auto seqIn = [&](uint8_t n) { return cfg.scale.snapSeq ? scale::snap(n, cfg.scale.key, cfg.scale.type) : n; };

    secMark(3);
    // 4. triggers per source: 8 gate jacks, the MIDI voices, any voice, clock, sequencer
    constexpr int ANY = VoiceAllocator::MAX_VOICES;  // index of "any voice" in lastTrigCount
    uint32_t allCount = 0;
    for (int k = 0; k < VoiceAllocator::MAX_VOICES; k++) {
      const auto &vc = voices.voice(k);
      const uint8_t t = patch::trigOfVoice(k);
      const uint32_t count = k < voices.voices() ? vc.trigCount : 0;
      srcTrig[t] = k < voices.voices() && vc.gate;
      srcVel[t] = vc.velocity / 127.0f;
      srcRetrig[t] = count != lastTrigCount[k];
      lastTrigCount[k] = count;
      allCount += count;
    }
    srcTrig[patch::TRIG_MIDI_ANY] = voices.anyGate();
    srcVel[patch::TRIG_MIDI_ANY] = voices.newest().velocity / 127.0f;
    srcRetrig[patch::TRIG_MIDI_ANY] = allCount != lastTrigCount[ANY];
    lastTrigCount[ANY] = allCount;
    srcTrig[patch::TRIG_SEQ] = seq.gate(0);
    srcRetrig[patch::TRIG_SEQ] = seq.retrig(0);
    auto seqVel = [](uint8_t v) { return v ? v / 127.0f : 1.0f; };  // a drawn note is always full
    srcVel[patch::TRIG_SEQ] = seqVel(seq.vel());
    srcTrig[patch::TRIG_SEQ2] = two2 ? seqB.gate(0) : seq.gate(1);
    srcRetrig[patch::TRIG_SEQ2] = two2 ? seqB.retrig(0) : seq.retrig(1);
    srcVel[patch::TRIG_SEQ2] = seqVel(two2 ? seqB.vel() : seq.vel(1));
    // "V/oct A / B": follow whatever plays that jack
    for (int o = 0; o < 2; o++) {
      patch::VoctFunc f = cfg.voct[o];
      const int sq = patch::voctSeq(f, o);
      int from = sq                              ? (sq == 2 ? patch::TRIG_SEQ2 : patch::TRIG_SEQ)
                 : patch::voctVoice(f) >= 0     ? patch::trigOfVoice(patch::voctVoice(f))
                                                : o;  // Drift hold: GATE 1 / GATE 2
      srcTrig[patch::TRIG_VOCTA + o] = srcTrig[from];
      srcRetrig[patch::TRIG_VOCTA + o] = srcRetrig[from];
      srcVel[patch::TRIG_VOCTA + o] = srcVel[from];
    }
    // v3.16 audio inputs: level (an envelope follower) and a threshold gate with hysteresis.
    // The pitch counter measures the peak-to-peak level every 50 ms; read it every 10 ms.
    if (nowMs - audioReadMs >= 10) [&]() SELDOM {
      audioReadMs = nowMs;
      for (int c = 0; c < 2; c++) {
        freq::Reading r = freq::latestQuick(c);
        float lv = r.vpp / 10.0f;
        audioLvl[c] = lv < 0 ? 0 : lv > 1 ? 1 : lv;
        float thr = cfg.gatein.audioThr;
        if (!audioGate[c] && r.vpp > thr) audioGate[c] = true;
        else if (audioGate[c] && r.vpp < thr * 0.5f) audioGate[c] = false;
      }
      for (int c = 0; c < 2; c++) {
        srcTrig[patch::TRIG_AUDIO_L + c] = audioGate[c];
        srcVel[patch::TRIG_AUDIO_L + c] = audioLvl[c];
      }
    }();
    // v3.26 the clock's own outputs
    srcTrig[patch::TRIG_DOWNBEAT] = clk.mark((cfg.bar.beats < 1 ? 1 : cfg.bar.beats) * 24);
    for (int k = patch::TRIG_CLKDIV1; k < patch::TRIG_MIDI3; k++) srcTrig[k] = clk.mark(patch::CLKDIV_TICKS[k - patch::TRIG_CLKDIV1]);
    // v3.38 the outputs with a menu: single keys, program changes, clock outputs
    if (midiLate) [&]() SELDOM {  // v3.60.2 for 30 ms after the last MIDI byte: a program change is a pulse of 20 ms
      midiLate--;
    for (int k = 0; k < patch::NUM_NOTE_OUT; k++) {
      const uint8_t n = cfg.io.note[k] & 127;
      srcTrig[patch::TRIG_NOTE1 + k] = keyDown[n >> 5] >> (n & 31) & 1;
      srcRetrig[patch::TRIG_NOTE1 + k] = noteHit[k];
      srcVel[patch::TRIG_NOTE1 + k] = noteVel[k] / 127.0f;
      noteHit[k] = false;
    }
    for (int k = 0; k < patch::NUM_PC_OUT; k++) {
      srcTrig[patch::TRIG_PC1 + k] = pcMs[k] && nowMs - pcMs[k] < 20;  // a pulse of 20 ms
    }
    }();
    for (int k = 0; k < patch::NUM_CLK_OUT; k++) {
      srcTrig[patch::TRIG_CLKOUT1 + k] = clk.mark(patch::DIV_TICKS[cfg.io.clk[k] < patch::DIV_COUNT ? cfg.io.clk[k] : patch::DIV_DEFAULT]);
    }
    // srcTrig[TRIG_CLOCK] stays off: that one is per output (its own note length), see below
    // The EOR / EOC gates of the modules (from the last tick: 1 ms later, nobody hears that,
    // and it means the order of the modules doesn't matter, even when one triggers itself)
    for (int a = 0; a < numAct; a++) {
      const int k = act[a];
      srcTrig[patch::trigEor(k)] = prevEor[k];
      srcTrig[patch::trigEoc(k)] = prevEoc[k];
      srcTrig[patch::trigHigh(k)] = prevMod[k] > 1.0f;
    }

    // v3.24 the four parts of the first Drums module (also from the last tick)
    for (int p = 0; drumsMod >= 0 && p < rhythm::VOICES; p++) srcTrig[patch::TRIG_DRUM1 + p] = prevDrums >> p & 1;

    if (drumOut != prevDrumOut || drumOut)  // v3.25 the drum sequencer's lanes
      for (int p = 0; p < patch::NUM_PADS; p++) srcTrig[patch::TRIG_DSEQ1 + p] = drumOut >> p & 1;

    memcpy(prevTrig, srcTrig, sizeof(prevTrig));
    prevTrig[patch::TRIG_CLOCK] = clk.pulse(24);
    // v3.58 "Clock" as an extra cable: at a module it has the note length of that module, elsewhere quarter notes
    if (joinsOn || scanOnce) [&]() SELDOM {
      scanOnce = false;
    joined.scan(cfg, [&](uint8_t src, int in) {
      if (src != patch::TRIG_CLOCK) return srcTrig[src];
      const int m = joins::moduleOf(in);
      const uint8_t d = m >= 0 ? cfg.module(m).div : 8;  // 8 = 1/4
      return clk.pulse(patch::DIV_TICKS[d < patch::DIV_COUNT ? d : patch::DIV_DEFAULT]);
    }, srcRetrig);
    }();

    // 5. outputs
    if (pressed & muteMask) {
      Lock lk;
      mutes ^= pressed & muteMask;  // a Mute button press toggles that output
    }
    const uint8_t muted = mutes ^ gateMutes;
    secMark(4);
    // What the source of an internal cable gives now: 0..1 or -1..+1
    auto srcVal = [&](patch::ModSrc src, uint8_t cc) HOT {
      float s = 0;
      const int ms = (int)src;
      if (src == patch::ModSrc::Cc) s = ccVal[cc & 127] / 127.0f;
      else if (ms >= (int)patch::ModSrc::CcOut1 && ms <= (int)patch::ModSrc::CcOut12)
        s = ccVal[cfg.io.cc[ms - (int)patch::ModSrc::CcOut1] & 127] / 127.0f;
      else if (ms >= (int)patch::ModSrc::Cv1 && ms <= (int)patch::ModSrc::Cv8) s = prevCv[ms - (int)patch::ModSrc::Cv1] / 5.0f;
      else if (src == patch::ModSrc::ModWheel) s = modWheel / 127.0f;
      else if (src == patch::ModSrc::Vel1) s = srcVel[patch::TRIG_MIDI1];
      else if (src == patch::ModSrc::Vel2) s = srcVel[patch::TRIG_MIDI2];
      else if (src == patch::ModSrc::Vel3) s = srcVel[patch::TRIG_MIDI3];
      else if (src == patch::ModSrc::Vel4) s = srcVel[patch::TRIG_MIDI4];
      else if (src == patch::ModSrc::Bend) s = bend;
      else if (const int m = patch::moduleOfSrc(src); m >= 0) s = prevMod[m] / 5.0f;
      else if (src == patch::ModSrc::AudioL) s = audioLvl[0];
      else if (src == patch::ModSrc::AudioR) s = audioLvl[1];
      else if (ms >= (int)patch::ModSrc::Btn1 && ms <= (int)patch::ModSrc::Btn8)
        s = (btnOn >> (ms - (int)patch::ModSrc::Btn1)) & 1;  // a macro: 0, or 1 while on
      else if (ms >= (int)patch::ModSrc::Gate1 && ms <= (int)patch::ModSrc::Gate8)
        s = (gateOnMask >> (ms - (int)patch::ModSrc::Gate1)) & 1;  // v3.21: a gate switches a value
      else if (src == patch::ModSrc::PitchSeq1 || src == patch::ModSrc::PitchSeq2)
        s = (seqIn(seqNote(src == patch::ModSrc::PitchSeq2)) - patch::PITCH_ZERO) / 60.0f;
      else if (src == patch::ModSrc::PitchMidi1 || src == patch::ModSrc::PitchMidi2 ||
               src == patch::ModSrc::PitchMidi3 || src == patch::ModSrc::PitchMidi4)
        s = (midiNote(voices.voice(src >= patch::ModSrc::PitchMidi3 ? ms - (int)patch::ModSrc::PitchMidi3 + 2
                                                                    : ms - (int)patch::ModSrc::PitchMidi1).note) - patch::PITCH_ZERO + bend * cfg.midi.bendRange) / 60.0f;
      return s;
    };
    // 4b. internal cables: knob + amount x source, per module that has a cable plugged in
    if (numCables) {
      bool any[patch::NUM_MODULES] = {};
      static patch::OutCfg eff[patch::NUM_MODULES];  // static: 700 bytes, and the stack is small
      float lvl[patch::NUM_MODULES];
      for (int a = 0; a < numAct; a++) lvl[act[a]] = cfg.ports(act[a]).level;
      for (int k = 0; k < numCables; k++) {
        const patch::ModRoute &m = cfg.route(cable[k]);
        const float s = srcVal(m.src, m.cc);
        if (!any[m.dst]) eff[m.dst] = cfg.module(m.dst);
        any[m.dst] = true;
        patch::OutCfg &e = eff[m.dst];
        float a = m.amount * s;
        // v3.26: every cable into an S&H is the signal it holds, except those to its range or level
        patch::ModParam param = m.param;
        if (e.mode == patch::OutMode::SampleHold && param != patch::ModParam::Depth && param != patch::ModParam::Level)
          param = patch::ModParam::Offset;
        // v3.38 the same for a quantizer. Its 0 V is the 0 V note of the patch, a pitch source is
        // 0 at C3: move it, so that a note comes out as the same note
        // v3.40 and for a wobble, which also has inputs for its depth and its speed
        const bool knob = param == patch::ModParam::Level ||
                          (e.mode == patch::OutMode::Wobble && (param == patch::ModParam::Depth || param == patch::ModParam::Rate));
        if (patch::followsInput(e.mode) && !knob) {
          param = patch::ModParam::Offset;
          if (patch::isPitch(m.src)) a += m.amount / 5.0f * (patch::PITCH_ZERO - (int)cfg.midi.zeroNote) / 12.0f;
        }
        switch (param) {
          case patch::ModParam::Rate: e.rate += a; break;
          case patch::ModParam::Depth: e.depth += a; break;
          case patch::ModParam::Offset: e.offset += a; break;
          case patch::ModParam::Attack: e.attack += a / 1000; break;  // amount in ms
          case patch::ModParam::Decay: e.decay += a / 1000; break;
          case patch::ModParam::Sustain: e.sustain += a / 100; break;  // amount in %
          case patch::ModParam::Release: e.release += a / 1000; break;
          case patch::ModParam::Peak: e.peak += a; break;
          case patch::ModParam::Fixed: e.fixedV += a; break;
          case patch::ModParam::Level: lvl[m.dst] += a / 100; break;  // amount in %
          default: break;
        }
      }
      for (int k = 0; k < numAct; k++) {
        const int i = act[k];
        if (!any[i]) continue;  // the knob values, since configure()
        outputs[i]->setLevel(lvl[i]);
        patch::OutCfg &e = eff[i];
        auto lim = [](float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; };
        e.rate = lim(e.rate, 0.01f, 50.0f);
        e.depth = lim(e.depth, 0.0f, 10.0f);
        e.offset = lim(e.offset, -5.0f, e.mode == patch::OutMode::Wobble ? 10.0f : 5.0f);
        e.attack = lim(e.attack, 0.001f, 10.0f);
        e.decay = lim(e.decay, 0.001f, 10.0f);
        e.sustain = lim(e.sustain, 0.0f, 1.0f);
        e.release = lim(e.release, 0.001f, 10.0f);
        e.peak = lim(e.peak, -5.0f, 10.0f);
        e.fixedV = lim(e.fixedV, -5.0f, 10.0f);
        outputs[i]->modulate(e);
      }
    }

    secMark(5);
    float modV[patch::NUM_MODULES];  // each module's main output this tick
    uint16_t trigNow = 0;
    for (int a = 0; a < numAct; a++) {  // v3.60: not those that are off
      const int i = act[a];
      uint8_t src = cfg.module(i).trigger < patch::TRIG_COUNT ? cfg.module(i).trigger : patch::TRIG_NONE;
      bool trig = srcTrig[src];
      if (src == patch::TRIG_CLOCK) {
        uint8_t d = cfg.module(i).div < patch::DIV_COUNT ? cfg.module(i).div : patch::DIV_DEFAULT;
        trig = clk.pulse(patch::DIV_TICKS[d]);
      }
      bool again = srcRetrig[src];
      uint8_t velOf = src;
      trig = joined.module(joins::inTrig(i), trig, again, velOf);
      uint8_t rt = cfg.ports(i).retrig;  // 0 = no retrigger input, else trigger source rt - 1
      bool rtIn = rt > 0 && rt <= patch::TRIG_COUNT && srcTrig[rt - 1];
      if (rt - 1 == patch::TRIG_CLOCK) rtIn = clk.pulse(patch::DIV_TICKS[cfg.module(i).div < patch::DIV_COUNT ? cfg.module(i).div : patch::DIV_DEFAULT]);
      rtIn = joined.edges(joins::inRetrig(i), rtIn);
      // v3.19 Logic: input B (a trigger source, the clock at this output's note length), and
      // for the comparator the voltage of module B (last tick)
      const patch::RhythmCfg &rc = cfg.rhythmOf(i);
      bool trigB = rc.inB < patch::TRIG_COUNT && srcTrig[rc.inB];
      if (rc.inB == patch::TRIG_CLOCK) {
        uint8_t d = cfg.module(i).div < patch::DIV_COUNT ? cfg.module(i).div : patch::DIV_DEFAULT;
        trigB = clk.pulse(patch::DIV_TICKS[d]);
      }
      trigB = joined.high(joins::inB(i), trigB);
      float cmpV = prevMod[rc.inB % patch::NUM_MODULES];
      if (cfg.module(i).mode == patch::OutMode::MidiPitch) {  // v3.35, with the pitch wheel like the V/oct jacks
        const auto &vc = voices.voice(patch::voiceOfTrig(src));  // not a MIDI voice: voice 1
        outputs[i]->setPitch((midiNote(vc.note) - (int)cfg.midi.zeroNote + bend * cfg.midi.bendRange) / 12.0f);
      }
      // v3.45.2  Is somebody tuning an oscillator that this module plays (Tuner page)? Then no wobble, or
      // you would turn the knob after a pitch that moves by itself. The notes still come through
      bool still = false;
      for (int o = 0; o < 2 && cfg.module(i).mode == patch::OutMode::Wobble; o++) still |= patch::voctModule(cfg.voct[o]) == i && tuner::tuners[o].paused();
      outputs[i]->setStill(still);
      modV[i] = outputs[i]->tick(dt, trig, again, srcVel[velOf], modWheel / 127.0f, clk, seqIn(seq.note()),
                                cfg.midi.zeroNote, rtIn, trigB, cmpV);
      // v3.38 the module's one output gives the signal you chose for it
      const uint8_t pick = cfg.extraOf(i).output;
      if (pick && patch::outputChoices(cfg.module(i).mode) >> pick & 1)
        modV[i] = pick == (uint8_t)patch::JackOut::Inverted ? outputs[i]->inverted()
                  : (pick == (uint8_t)patch::JackOut::Eor ? outputs[i]->eor() : outputs[i]->eoc()) ? patch::outMax(i) : 0;
      if (trig) trigNow |= 1 << i;
    }
    secMark(6);
    // 5b. jacks: each CV jack plays one output of one module (normally jack n = module n, main)
    clickTick++;
    const bool fresh = !(rounds++ & 63);  // now and then all jacks are written again, whatever they had
    const int clickCv = recNow && clk.running() && !cvQuiet() ? patch::clickJack(cfg) : -1;
    auto silent = [&](int o) {  // no noise on this output (any more)
      if (hissing[o]) sampler::hiss(o, noise::Type::White, 0, 0);
      hissing[o] = false;
    };
    if (soundJack || soundWas || fresh) [&]() SELDOM {
    soundWas = soundJack;
    int audioCv = patch::audioJack(cfg);  // v3.39 this one gets sound from sampler.cpp, not a voltage
    int hissCv = -1;  // v3.46 or noise at the speed of sound, when no jack plays samples
    for (int n = 0; noises && audioCv < 0 && hissCv < 0 && n < patch::NUM_OUT; n++) {
      const int from = patch::jackModule(cfg.port[n].jackMod);
      if (cfg.extra[n].jackKind == (uint8_t)patch::JackKind::Module && from >= 0 &&
          cfg.module(from).mode == patch::OutMode::Noise && !(muted >> n & 1))
        hissCv = n;
    }
    if (hissCv >= 0) audioCv = hissCv;
    if (audioCv >= 0 && ((muted >> audioCv & 1) || cvQuiet())) audioCv = -1;
    if (clickCv >= 0 && clickCv == audioCv) audioCv = -1;
    voct::audioCv(audioCv);
    if (hissCv >= 0 && hissCv == audioCv) outputs[patch::jackModule(cfg.port[hissCv].jackMod)]->hiss(2), hissing[2] = true;
    else silent(2);
    }();
    for (int n = 0; n < patch::NUM_OUT; n++) {
      const int m = patch::jackModule(cfg.port[n].jackMod);
      float v = 0;
      const patch::ExtraCfg &x = cfg.extra[n];
      const bool direct = x.jackKind != (uint8_t)patch::JackKind::Module;
      if (direct) {  // v3.38 a source straight to the jack
        if (x.jackKind == (uint8_t)patch::JackKind::Gate) {
          const bool high = x.jackSrc == patch::TRIG_CLOCK ? clk.pulse(24) : x.jackSrc < patch::TRIG_COUNT && srcTrig[x.jackSrc];
          v = high ? patch::outMax(n) : 0;
        } else if (x.jackKind == (uint8_t)patch::JackKind::VoctCopy) {
          v = voct::volts(x.jackSrc & 1);
        } else if (x.jackKind == (uint8_t)patch::JackKind::Value && x.jackSrc < (uint8_t)patch::ModSrc::COUNT) {
          const auto from = (patch::ModSrc)x.jackSrc;
          const float s = srcVal(from, 1);
          v = patch::isPitch(from)     ? s * 5.0f + (patch::PITCH_ZERO - (int)cfg.midi.zeroNote) / 12.0f  // 1 V/oct
              : patch::isBipolar(from) ? patch::outCentre(n) + s * 5.0f
                                       : s * patch::outMax(n);
        }
      } else if (m >= 0) switch ((patch::JackOut)cfg.port[n].jackOut) {
        case patch::JackOut::Inverted: v = outputs[m]->inverted(); break;
        case patch::JackOut::Eor: v = outputs[m]->eor() ? patch::outMax(n) : 0; break;  // a gate: 10 V or +5 V
        case patch::JackOut::Eoc: v = outputs[m]->eoc() ? patch::outMax(n) : 0; break;
        default: v = cfg.module(m).mode == patch::OutMode::Off ? 0 : modV[m]; break;
      }
      // v3.25.1 An LFO or S&H swings around the middle of its own slot's range (0 V or 5 V). On a jack
      // with the other range it is moved to that jack's middle, or half of the swing would be cut off.
      const bool wave = m >= 0 && (cfg.extraOf(m).output <= (uint8_t)patch::JackOut::Inverted ||
                                               cfg.port[n].jackOut == (uint8_t)patch::JackOut::Inverted);
      if (!direct && wave && cfg.port[n].jackOut <= (uint8_t)patch::JackOut::Inverted &&
          patch::swings(cfg.module(m).mode))
        v += patch::outCentre(n) - patch::outCentre(m);
      v = v < patch::outMin(n) ? patch::outMin(n) : v > patch::outMax(n) ? patch::outMax(n) : v;  // the jack's range
      if ((muted & (1 << n)) || cvQuiet()) v = 0;  // the module keeps running, the jack stays at 0 V
      if (n == clickCv) [&]() SELDOM {
        // v3.45 the click: a short beep, high and loud on beat 1. A square wave that turns around every
        // tick is 500 Hz, every second tick 250 Hz
        const bool one = noteRec.beat(clk) == 1, up = one ? clickTick & 1 : clickTick >> 1 & 1;
        const float beatMs = noteRec.inBeat(clk) * 60000.0f / 24 / (clk.bpm() < 20 ? 20 : clk.bpm());
        const float size = beatMs > (one ? 40 : 25) ? 0 : one ? 4.0f : 2.0f;
        v = patch::outMin(n) < 0 ? (up ? size : -size) : (up ? 2 * size : 0);
      }();
      if (v != prevCv[n] || fresh) voct::setCv(n, v);
      prevCv[n] = v;
    }
    if (drumsMod >= 0) prevDrums = outputs[drumsMod]->drums();
    for (int a = 0; a < numAct; a++) {
      const int k = act[a];
      prevMod[k] = modV[k];
      prevEor[k] = outputs[k]->eor();
      prevEoc[k] = outputs[k]->eoc();
    }

    secMark(7);
    // 6. V/oct outputs played by a MIDI voice or the sequencer
    for (int o = 0; o < 2; o++) {
      patch::VoctFunc f = cfg.voct[o];
      const int hissMod = patch::voctModule(f);  // v3.46: a Noise module here is sound too
      const bool hiss = hissMod >= 0 && cfg.module(hissMod).mode == patch::OutMode::Noise && !cvQuiet() && !voct::audioFailed();
      if (hiss) outputs[hissMod]->hiss(o), hissing[o] = true;
      else silent(o);
      if ((f == patch::VoctFunc::Samples || hiss) && !testHold) {  // v3.23: sampler.cpp writes this jack
        if (!voct::audioIsOn(o)) voct::audioOn(o, true);
        continue;
      }
      if (voct::audioIsOn(o)) {  // it played samples: give the jack back
        voct::audioOn(o, false);
        voct::setVolts(o, voct::volts(o));  // the last voltage the drift loop / MIDI asked for
        lastVoct[o] = NAN;
      }
      if (testHold) {  // octdrift.cpp owns both
        lastVoct[o] = NAN;  // write again afterwards
        continue;
      }
      if (f == patch::VoctFunc::Drift) continue;  // the drift loop (tuner.cpp) owns this one
      // v3.33  jack = pitch + tuning corrections + correction table, each exactly once
      const int zero = tuner::tuners[o].zeroNote();
      float volts;
      if (const int sq = patch::voctSeq(f, o)) {
        volts = (seqIn(seqNote(sq - 1)) - zero) / 12.0f;  // voice 1 on A, voice 2 on B
      } else if (const int m = patch::voctModule(f); m >= 0) {
        volts = cfg.module(m).mode == patch::OutMode::Off ? 0 : modV[m];  // v3.38 the module's own volts
        // A module that gives notes counts from midi.zeroNote, this jack may have another 0 V note
        const auto mode = cfg.module(m).mode;
        if (patch::givesNotes(mode))
          volts += ((int)cfg.midi.zeroNote - zero) / 12.0f;
        if (mode == patch::OutMode::Wobble) tuner::tuners[o].bending();  // or the tuner pulls it back to the note
      } else {
        const auto &vc = voices.voice(patch::voctVoice(f));
        int n = midiNote(vc.note);
        volts = (n - zero) / 12.0f;
        const bool jump = !cfg.glide.always && vc.trigCount != glideTrig[o] && !glideGate[o];
        glideTrig[o] = vc.trigCount;
        glideGate[o] = vc.gate;
        const float note = volts;
        volts = glides[o].tick(note, jump, dt, cfg.glide.ms / 1000.0f);
        if (glides[o].moving(note)) tuner::tuners[o].bending();  // the quantizer must not pull it back
      }
      if (patch::voctVoice(f) < 0) glides[o].reset();
      const bool bends = patch::voctModule(f) < 0;
      if (bends) volts += bend * cfg.midi.bendRange / 12.0f;  // v3.34 the pitch wheel, also on a sequencer
      if (bends && fabsf(bend) > 0.01f) tuner::tuners[o].bending();
      volts += tuner::tuners[o].octave();         // v3.28.4 whole octaves, 1 V each
      // looked up at the pitch voltage, before the rest. v3.60.2: only for another pitch, and every 16 ms for the
      // temperature
      if (volts != linAt[o] || !(rounds & 15)) linV[o] = tuner::tuners[o].linVolts(volts);
      linAt[o] = volts;
      volts += linV[o];
      // + the learned drift correction, + the quantizer's correction when it is on
      volts += (cfg.midi.driftCorr ? voctCorr[o] : 0.0f) + tuner::tuners[o].quantCorr();
      volts += tuner::tuners[o].offsetVolts();  // the recenter offset (encoder push on its home page)
      if (volts != lastVoct[o]) {
        voct::setVolts(o, volts);
        lastVoct[o] = volts;
      }
    }

    secMark(8);
    if (padMask || padHits || driveWas || (cfg.dist.on && cfg.dist.src)) [&]() SELDOM {
    const bool drive = cfg.dist.on && cfg.dist.src;
    if (drive || driveWas) sampler::modulateDrive(cfg.dist.on && cfg.dist.src ? cfg.dist.amt * srcVal((patch::ModSrc)cfg.dist.src, 0) : 0);  // v3.39
    // 6b. v3.23 sample pads: a pad starts when its trigger goes up (or fires again while high)
    driveWas = drive;
    for (int p = 0; p < patch::NUM_PADS; p++) {
      if (cfg.pads[p].file[0]) {  // v3.27 the inputs, before the trigger: a note comes with its pitch
        const patch::PadFxCfg &x = cfg.padFx[p];
        float in[patch::PAD_INS] = {};
        for (int k = 0; k < patch::PAD_INS; k++)
          if (x.src[k]) in[k] = x.amt[k] * srcVal((patch::ModSrc)x.src[k], 0);
        sampler::modulate(p, in);
      }
      uint8_t t = cfg.pads[p].trigger < patch::TRIG_COUNT ? cfg.pads[p].trigger : p;
      bool high = t == patch::TRIG_CLOCK ? clk.pulse(patch::DIV_TICKS[8]) : srcTrig[t];  // 8 = 1/4
      bool own = (high && !padWas[p]) || srcRetrig[t];
      padWas[p] = high;
      if (!own && joined.fired(joins::IN_PAD + p)) own = true, t = joined.last(joins::IN_PAD + p);  // v3.58 another cable
      const bool btn = padHits >> p & 1;                                              // a "Drum pad" button
      const bool seqHit = cfg.drum.pads && ((drumOut & ~prevDrumOut) >> p & 1);  // v3.25, the pattern
      if (cfg.pads[p].file[0] && (own || btn || seqHit)) sampler::trigger(p, own ? srcVel[t] : 1.0f);
      // Record what a person plays: gates, MIDI, buttons and audio, not other rhythm modules
      const bool live = t <= patch::TRIG_MIDI_ANY || patch::voiceOfTrig(t) >= 0 || (t >= patch::TRIG_AUDIO_L && t < patch::TRIG_HIGH1) ||
                        (t >= patch::TRIG_NOTE1 && t < patch::TRIG_PC1);
      if (btn || (own && live && cfg.pads[p].file[0])) drums.hit(p, clk, dcfg);
    }
    }();
    prevDrumOut = drumOut;

    // 7. LEDs: mute state, or the tuner meter
    const int ov = ledOverride;
    // a Mute button lights when its CV is muted, any other button when it is on
    uint8_t leds = ov >= 0 ? (uint8_t)ov : (uint8_t)((muted & muteMask) | (btnOn & ~muteMask));
    if (recNow && ov < 0) leds = 1 << ((noteRec.beat(clk) - 1) & 7);  // v3.45 the beat: LED 1, 2, 3, 4
    if (!ledsValid || leds != ledsShown) {
      voct::setLeds(leds);
      ledsShown = leds;
      ledsValid = true;
    }

    secMark(9);
    // 8. publish for the UI
    uint32_t us = micros() - t0;
    if (us > worstUs) worstUs = us;
    statSumUs += us;  // v3.15.8: average tick time, ticks per second, late ticks per second
    statTicks++;
    if (gapUs > 1500) statMissed++;
    // v3.60: four times less copying. The screen and the web page look 25 times a second at most.
    static uint8_t skipped = 0;
    if (++skipped < 4) {
      secMark(9);
      continue;
    }
    skipped = 0;
    [&]() SELDOM {
    Live l{};
    l.trig = trigNow;
    for (int n = 0; n < patch::NUM_OUT; n++) l.cv[n] = prevCv[n];
    for (int a = 0; a < numAct; a++) {
      const int k = act[a];
      l.phase[k] = outputs[k]->phase();  // for the screen: where the dot is on the shape
      l.stage[k] = outputs[k]->stage();
      l.hz[k] = outputs[k]->rateHz();
      if (prevEor[k]) l.eor |= 1 << k;
      if (prevEoc[k]) l.eoc |= 1 << k;
    }
    for (int o = 0; o < 2; o++) {
      const bool own = cfg.voct[o] == patch::VoctFunc::Drift && !testHold;  // tuner.cpp has that one
      l.voctV[o] = own || voct::audioIsOn(o) ? 0 : voct::volts(o);
    }
    if (nowMs - worstReset > 1000) {
      worstReset = nowMs;
      l.tickUs = worstUs;
      engAvgUs = statTicks ? statSumUs / statTicks : 0;
      engTicksPerSec = statTicks;
      engMissedPerSec = statMissed;
      for (int k = 0; k < 10; k++) {
        secShow[k] = secMax[k];
        secMax[k] = 0;
        secAvg[k] = statTicks ? secSum[k] / statTicks : 0;
        secSum[k] = 0;
      }
      statSumUs = statTicks = statMissed = 0;
      // v3.60 how full the engine is: 100 % = a round takes the whole millisecond it has
      l.load = (uint8_t)(engAvgUs / 10 > 200 ? 200 : engAvgUs / 10);
      l.gapUs = gapWorstUs;  // longest time between two ticks in the last second
      worstUs = gapWorstUs = 0;
    } else {
      l.tickUs = liveData.tickUs;
      l.gapUs = liveData.gapUs;
      l.load = liveData.load;
    }
    l.lateTicks = lateTicks;
    l.gates = ps.gates;
    l.mutes = muted;
    l.savedMutes = muted ^ gateMutes;
    l.buttons = btnOn;
    for (int k = 0; k < VoiceAllocator::MAX_VOICES; k++) l.voice[k] = voices.voice(k);
    l.voices = voices.voices();
    l.modWheel = modWheel;
    l.bend = bend;
    l.midiMessages = midiCount;
    l.midiBytes = midiBytes;
    l.midiLastCh = midiLastCh;
    l.lastCc = (int16_t)lastCc;
    l.lastCcVal = lastCc >= 0 ? ccVal[lastCc & 127] : 0;
    l.midiAgeMs = midiBytes ? nowMs - midiLastMs : UINT32_MAX;
    l.panel = ps;
    l.bpm = clk.bpm();
    l.clockExt = clk.external();
    l.clockRunning = clk.running();
    l.beat = clk.pulse(24);
    l.seqStep = seq.step();
    l.seqStep2 = two2 ? seqB.step() : -1;
    l.walk[0] = seq.walk(clk);
    l.walk[1] = two2 ? seqB.walk(clk) : Sequencer::Walk();
    l.drumStep = drums.step();
    l.drumPat = (uint8_t)drumPat;
    l.seqBank[0] = (uint8_t)seqBank[0];
    l.seqBank[1] = (uint8_t)seqBank[1];
    l.drumMuted = drumMuted;
    l.rec = (uint8_t)drums.state();
    l.recBeat = drums.beats(clk);
    l.noteRec = (uint8_t)noteRec.state();
    l.noteBeat = (uint8_t)noteRec.beat(clk);
    l.noteTick = (uint8_t)noteRec.inBeat(clk);
    l.noteBar = (uint8_t)noteRec.barNow(clk);
    l.noteBars = (uint8_t)noteRec.bars();
    l.noteSeq = (uint8_t)recSeq;
    l.seqNote = seq.note();
    l.keysDown = 0;
    for (uint32_t k : keyDown) l.keysDown += __builtin_popcount(k);
    l.pedal = voices.pedalDown();
    l.seqRunIn = cfg.seqPort[0].run;
    l.seqGate = seq.gate();
    {
      Lock lk;
      liveData = l;
    }
    }();
    secMark(9);  // closes part 9 (publish)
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
  tuner::Tuner::setPatchZero(s.midi.zeroNote);
  tuner::Tuner::setScale(s.scale.key, s.scale.type);  // the quantizer follows the key too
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
    pendingRef() = s;
    pendingVersion++;  // ... then the engine starts writing at its next tick
  }
  for (int o = 0; o < 2; o++) {
    // (also during the drift test: the loop then takes over when the test lets go)
    if (s.voct[o] == patch::VoctFunc::Drift && tuner::tuners[o].state().external) {
      vTaskDelay(pdMS_TO_TICKS(5));          // let the engine see the new settings first
      tuner::tuners[o].setExternal(false);   // the loop's voltage goes back on the jack
    }
  }
}

void run(bool on) {
  Lock lk;
  runReq = on;
}

void rewind() {
  Lock lk;
  rewindReq = true;
}

void drumRecord() {
  Lock lk;
  recReq = 1;
}

void drumRecordCancel() {
  Lock lk;
  recReq = 2;
  noteReq = -2;
  recordedNew = takeNew = false;  // it belonged to the patch that is leaving
}

bool takeDrums(patch::DrumSeqCfg &out, int &pattern) {
  Lock lk;
  if (!recordedNew) return false;
  out = recorded;
  pattern = recordedPat;
  recordedNew = false;
  drumTakeCount++;
  return true;
}

void noteRecord(int q) {
  Lock lk;
  noteReq = q & 1;
}

bool takeNotes(patch::SeqTake &out, int &q, int &bank) {
  Lock lk;
  if (!takeNew) return false;
  out = take;
  q = takeSeq;
  bank = takeBank;
  takeNew = false;
  return true;
}

void drumPattern(int p) {
  Lock lk;
  patReq = p;
}

void sequencerBank(int q, int b) {
  Lock lk;
  seqReq[q & 1] = b;
}

uint32_t drumTakes() { return drumTakeCount; }

Live live() {
  Lock lk;
  return liveData;
}

void engineStats(uint32_t &avgUs, uint32_t &ticksPerSec, uint32_t &missedPerSec) {
  avgUs = engAvgUs;
  ticksPerSec = engTicksPerSec;
  missedPerSec = engMissedPerSec;
}

void sectionUs(uint32_t out[10], bool average) {
  for (int k = 0; k < 10; k++) out[k] = average ? secAvg[k] : secShow[k];
}

void setMutes(uint8_t mask) {
  Lock lk;
  mutes = mask;
}

void keepMutes(uint8_t mask) {
  Lock lk;
  mutes &= mask;
}

void toggleMute(int out) {
  Lock lk;
  mutes ^= 1 << (out & 7);
}

void setCalMute(bool on) { calMute = on; }
void setTestHold(bool on) { testHold = on; }

void setRules(const switcher::Rule *rules) {
  Lock lk;
  for (int k = 0; k < switcher::RULES; k++) rulesNew[k] = rules[k];
  rulesVersion++;
}

int takeSelect(bool &byButton) {
  Lock lk;
  int cv = selectReq;
  byButton = selectByButton;
  selectReq = -1;
  return cv;
}

int takePatchGoto() {
  Lock lk;
  int d = patchGoto;
  patchGoto = -1;
  return d;
}

int takePatchStep() {
  Lock lk;
  int d = patchStep;
  patchStep = 0;
  return d;
}

void setLedOverride(int mask) {
  Lock lk;
  ledOverride = mask;
}

}  // namespace modengine
