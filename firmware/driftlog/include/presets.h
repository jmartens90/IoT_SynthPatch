// presets.h - ready-made patches, built into the firmware (web page → Patches → Presets).
//
// Each one is a patch text (patchio.h names; anything left out = default, so "everything off")
// plus a short description and a suggested way to patch it into the rest of the rack.
// Load one, then "Save current as" to keep your own version of it.
//
// Index cheat sheet (see patch.h):
//   out mode: 0 Off, 1 LFO, 2 LFO gated, 3 Envelope, 4 Gate, 5 Velocity, 6 Mod wheel, 7 Fixed, 8 Clock, 9 Seq pitch
//   gate:     0..7 GATE 1..8, 8 MIDI voice 1, 9 MIDI voice 2, 10 MIDI any, 11 Clock, 12 Sequencer, 13 Seq voice 2
//   div:      2 1/1, 5 1/2, 8 1/4, 11 1/8, 13 1/8T, 14 1/16, 15 1/16T, 16 1/32 (0 = 4 bars, 1 = 2 bars)
//   voct:     0 Drift hold, 1 MIDI voice 1, 2 MIDI voice 2, 3 Sequencer
//   shape:    0 Sine, 1 Triangle, 2 Saw, 3 Square
// CV1, CV2, CV5, CV6 are 0..10 V; CV3, CV4, CV7, CV8 are -5..+5 V.
#pragma once

namespace presets {

struct Preset {
  const char *name;
  const char *about;   // what it does
  const char *wiring;  // how to patch it
  const char *text;    // the patch
};

constexpr Preset LIST[] = {
    {"Acid Run",
     "16-step bass line at 124 BPM, 1/16. CV1 = snappy VCA envelope, CV2 = shorter filter envelope "
     "(both fire on every step), CV3 = slow triangle LFO for a moving cutoff.",
     "V/oct A -> VCO 1 1V/oct. VCO 1 saw -> filter -> VCA -> out. CV1 -> VCA CV. CV2 -> filter cutoff CV "
     "(attenuator about halfway). CV3 -> filter resonance or a second cutoff input, small amount. "
     "Optional: VCO 1 (a mult) -> IN L so recenter/hold can see its pitch.",
     "voct.a=3\nclock.source=1\nclock.bpm=124\nseq.steps=16\nseq.div=14\nseq.gate=45\nseq.source=0\n"
     "seq.notes=36,36,48,36,39,36,46,36,36,43,36,48,34,36,46,41\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=2\nout1.decay_ms=180\nout1.sustain=0.35\nout1.release_ms=60\nout1.peak=8\n"
     "out2.mode=3\nout2.gate=12\nout2.attack_ms=1\nout2.decay_ms=120\nout2.sustain=0\nout2.release_ms=80\nout2.peak=6\n"
     "out3.mode=1\nout3.shape=1\nout3.sync=1\nout3.div=0\nout3.depth=2\nout3.offset=0\n"},
    {"Two-Voice Song",
     "Plays the loaded song (Song tab: import a .mid with \"2 voices\"). Voice 1 on V/oct A with its "
     "envelope on CV1, voice 2 on V/oct B with its envelope on CV2. Follows MIDI clock if there is one.",
     "V/oct A -> VCO 1 1V/oct, V/oct B -> VCO 2 1V/oct. VCO 1 -> VCA 1, VCO 2 -> VCA 2 (or both into one "
     "filter first). CV1 -> VCA 1 CV, CV2 -> VCA 2 CV. Mix the two VCAs.",
     "voct.a=3\nvoct.b=3\nclock.source=1\nclock.bpm=110\nseq.source=1\nseq.gate=90\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=8\nout1.decay_ms=300\nout1.sustain=0.7\nout1.release_ms=250\nout1.peak=8\n"
     "out2.mode=3\nout2.gate=13\nout2.attack_ms=8\nout2.decay_ms=300\nout2.sustain=0.7\nout2.release_ms=250\nout2.peak=8\n"},
    {"Ping-Pong Arp",
     "A minor-9 arpeggio going up and down (ping-pong) in 1/16 triplets. Play a key on a MIDI keyboard "
     "to transpose it (C4 = as written). CV1 = plucky envelope, CV5 = quarter-note clock for other modules.",
     "V/oct A -> VCO 1 1V/oct. VCO 1 -> filter -> VCA. CV1 -> VCA CV (and a little into the filter). "
     "CV5 -> clock input of a drum module or another sequencer. MIDI keyboard -> MIDI in.",
     "voct.a=3\nclock.source=0\nclock.bpm=96\nseq.steps=8\nseq.div=15\nseq.gate=40\nseq.direction=2\nseq.keytranspose=1\n"
     "seq.notes=57,60,64,67,71,72,76,79\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=1\nout1.decay_ms=140\nout1.sustain=0\nout1.release_ms=120\nout1.peak=8\n"
     "out5.mode=8\nout5.div=8\n"},
    {"Slow Drone",
     "Both oscillators held in tune by the drift loop, three slow free LFOs breathing through the patch. "
     "Nothing is triggered: tune the VCOs to a fifth and let it run.",
     "VCO 1 -> IN L and VCO 2 -> IN R (for the pitch hold), V/oct A -> VCO 1, V/oct B -> VCO 2 (check the "
     "pairing in Pitch hold). Both VCOs -> filter -> VCA. CV1 -> VCA CV (sets the level, 3..7 V), "
     "CV2 -> filter cutoff, CV3 -> VCO 2 FM (small amount: slow detune).",
     "voct.a=0\nvoct.b=0\n"
     "out1.mode=1\nout1.shape=0\nout1.rate=0.05\nout1.depth=2\nout1.offset=0\n"
     "out2.mode=1\nout2.shape=1\nout2.rate=0.07\nout2.depth=3\nout2.offset=0\n"
     "out3.mode=1\nout3.shape=0\nout3.rate=0.11\nout3.depth=0.4\nout3.offset=0\n"},
    {"MIDI Duo",
     "Two-voice MIDI: V/oct A and B follow your keyboard, each with its own envelope (CV1, CV2). "
     "CV3 = mod wheel, CV5 = velocity of voice 1.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2. VCO 1 -> VCA 1, VCO 2 -> VCA 2. "
     "CV1 -> VCA 1 CV, CV2 -> VCA 2 CV. CV3 -> filter cutoff or vibrato depth. CV5 -> filter or VCA level.",
     "voct.a=1\nvoct.b=2\nmidi.channel=0\nmidi.voices=2\nmidi.zeronote=36\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=10\nout1.decay_ms=400\nout1.sustain=0.6\nout1.release_ms=500\nout1.peak=8\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=10\nout2.decay_ms=400\nout2.sustain=0.6\nout2.release_ms=500\nout2.peak=8\n"
     "out3.mode=6\nout5.mode=5\nout5.gate=8\n"},
    {"Clock Hub",
     "The module as a clock source: CV1 = 1/4, CV2 = 1/8, CV5 = 1/16, CV6 = one pulse per bar, CV7 = an LFO "
     "locked to 1 bar, CV8 = an LFO locked to 2 bars. Follows MIDI clock, else 120 BPM.",
     "CV1/CV2/CV5 -> clock inputs of drum modules or sequencers. CV6 -> reset input. CV7, CV8 -> anything "
     "that should move in time: filter cutoff, panning, wavefolder.",
     "clock.source=1\nclock.bpm=120\n"
     "out1.mode=8\nout1.div=8\nout2.mode=8\nout2.div=11\nout5.mode=8\nout5.div=14\nout6.mode=8\nout6.div=2\n"
     "out7.mode=1\nout7.shape=0\nout7.sync=1\nout7.div=2\nout7.depth=4\nout7.offset=0\n"
     "out8.mode=1\nout8.shape=1\nout8.sync=1\nout8.div=1\nout8.depth=4\nout8.offset=0\n"},
};
constexpr int COUNT = sizeof(LIST) / sizeof(LIST[0]);

}  // namespace presets
