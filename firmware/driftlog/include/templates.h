// templates.h - an empty patch, and a few ready starts to build on (v3.55).
//
// Shared by the web page (Patch cables), the phone app and the tests. "Clear" pulls out every cable and
// removes every module. A template is the same, and then a small patch on top of it.
// What stays: the notes of the sequencers, the tempo, the scale, the MIDI channel and what the buttons
// and gate inputs do. A template is only about which modules there are and how they are connected.
#pragma once
#include <memory>
#include <string>

#include "patch.h"
#include "patchio.h"

namespace templates {

struct Template {
  const char *name;
  const char *about;
  const char *text;  // patch text, see presets.h for what the numbers mean
};

constexpr Template LIST[] = {
    {"Empty", "Nothing patched. Add the modules you want.", ""},
    {"MIDI voice", "One key at a time: pitch to V/oct A, an envelope on CV 1 for your VCA.",
     "voct.a=1\nmidi.voices=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=300\nout1.sustain=0.7\nout1.release_ms=200\nout1.jack=0\n"},
    {"MIDI voice + filter", "The MIDI voice, with a second envelope on CV 5 that opens your filter.",
     "voct.a=1\nmidi.voices=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=300\nout1.sustain=0.7\nout1.release_ms=200\nout1.jack=0\n"
     "out5.mode=3\nout5.gate=8\nout5.attack_ms=2\nout5.decay_ms=250\nout5.sustain=0.2\nout5.release_ms=150\nout5.jack=4\n"},
    {"Two MIDI voices", "The lowest and the highest key each play their own oscillator and VCA.",
     "voct.a=1\nvoct.b=2\nmidi.voices=2\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=300\nout1.sustain=0.7\nout1.release_ms=250\nout1.jack=0\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=5\nout2.decay_ms=300\nout2.sustain=0.7\nout2.release_ms=250\nout2.jack=1\n"},
    {"Sequencer voice", "Sequencer 1 plays V/oct A, with an envelope on CV 1.",
     "voct.a=5\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=2\nout1.decay_ms=180\nout1.sustain=0.3\nout1.release_ms=80\nout1.jack=0\n"},
    {"Drum sequencer", "Eight drums as gates on CV 1 to 8, for your drum modules. Click the steps on or off.",
     "drum.on=1\ndrum.steps=16\n"
     "drum.1=x...x...x...x...\ndrum.2=....x.......x...\ndrum.3=x.x.x.x.x.x.x.x.\ndrum.4=..............x.\n"
     "drum.5=............x...\ndrum.6=.......x......x.\ndrum.7=...x..x....x....\ndrum.8=x...............\n"
     "out1.jackkind=1\nout1.jacksrc=54\nout2.jackkind=1\nout2.jacksrc=55\nout3.jackkind=1\nout3.jacksrc=56\nout4.jackkind=1\nout4.jacksrc=57\n"
     "out5.jackkind=1\nout5.jacksrc=58\nout6.jackkind=1\nout6.jacksrc=59\nout7.jackkind=1\nout7.jacksrc=60\nout8.jackkind=1\nout8.jacksrc=61\n"},
    {"Rhythm", "Two rhythms on CV 1 and CV 2, and the clock on CV 5. For drum modules.",
     "out1.mode=11\nout1.gate=62\nout1.div=14\nout1.steps=16\nout1.hits=4\nout1.jack=0\n"
     "out2.mode=11\nout2.gate=62\nout2.div=14\nout2.steps=16\nout2.hits=7\nout2.rotate=2\nout2.jack=1\n"
     "out5.mode=8\nout5.div=8\nout5.jack=4\n"},
    {"Movement", "A slow and a fast LFO on CV 3 and CV 4, and random steps on CV 7.",
     "out3.mode=2\nout3.gate=62\nout3.shape=1\nout3.rate=0.2\nout3.depth=2.5\nout3.jack=2\n"
     "out4.mode=2\nout4.gate=62\nout4.shape=0\nout4.rate=4\nout4.depth=1\nout4.jack=3\n"
     "out7.mode=10\nout7.gate=80\nout7.depth=2.5\nout7.jack=6\nclock.out1=8\n"},
};
constexpr int COUNT = sizeof(LIST) / sizeof(LIST[0]);

// Pull out every cable and remove every module
inline void clear(patch::Settings &s) {
  using namespace patch;
  // The defaults of a module, so a slot that is used again doesn't start with the old knobs.
  // On the heap: the settings are too big for the stack of a task.
  const auto fresh = std::make_unique<Settings>();
  for (int i = 0; i < NUM_OUT; i++) {
    s.out[i] = fresh->out[NUM_OUT - 1];  // the last one is a plain module, 1 and 2 are the default voice
    s.out[i].mode = OutMode::Off;
    s.out[i].trigger = TRIG_NONE;
    s.port[i] = fresh->port[i];
    s.port[i].jackMod = JACK_NOTHING;
    s.rhythm[i] = fresh->rhythm[i];
    s.rhythm[i].inB = TRIG_NONE;
    s.extra[i] = fresh->extra[i];
    s.envCurve[i] = 0;
  }
  for (int k = 0; k < NUM_MODS; k++) s.route(k) = ModRoute{};
  for (auto &m : s.more) m = ModuleCfg{}, m.rhythm.inB = TRIG_NONE;
  for (int i = 0; i < NUM_PADS; i++) {
    s.pads[i] = fresh->pads[i];
  }
  s.voct[0] = s.voct[1] = VoctFunc::Drift;  // = nothing patched
  s.gatein.clock = s.gatein.reset = s.gatein.run = 0;
  s.seqPort[0] = s.seqPort[1] = SeqPortCfg{};
  for (auto &b : s.seqBank) b.next = b.prev = TRIG_NONE;
  s.bank.next = s.bank.prev = TRIG_NONE;
  for (auto &m : s.bank.mute) m = TRIG_NONE;
  s.seqMore[0].toMidi = s.seqMore[1].toMidi = 0;
  s.seq2.on = 0;
  s.drum.on = 0;
  s.io.pcLoad = 0;
}

// Start with a template. false = there is no template with that name (then nothing changes)
inline bool start(patch::Settings &s, const std::string &name) {
  for (const auto &t : LIST) {
    if (name != t.name) continue;
    clear(s);
    patchio::fromText(s, t.text);
    return true;
  }
  return false;
}

}  // namespace templates
