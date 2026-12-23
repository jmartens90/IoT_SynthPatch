// presets.h - ready-made patches, built into the firmware (web page → Patches → Presets).
//
// Each one is a patch text (patchio.h names; anything left out = default, so "everything off")
// plus a short description and a suggested way to patch it into the rest of the rack.
// Load one, then "Save current as" to keep your own version of it.
//
// v3.41: a fresh start. The 30 patches of before are gone (they are in git, version 3.40); new ones are
// added one at a time, each made for a patching style: a fixed way to plug the cables in, so you can
// change patches without touching a cable.
//
// Index cheat sheet (see patch.h):
//   out mode: 0 Off, 1 LFO, 2 LFO gated, 3 Envelope, 4 Gate, 5 Velocity, 6 Mod wheel, 7 Fixed, 8 Clock, 9 Seq pitch,
//             15 MIDI pitch (its gate = the voice)
//   gate:     0..7 GATE 1..8, 8 MIDI voice 1, 9 MIDI voice 2, 10 MIDI any, 11 Clock, 12 Sequencer 1, 13 Sequencer 2,
//             14 V/oct A, 15 V/oct B (= whatever plays that jack), 72 / 73 MIDI voice 3 / 4
//   div:      2 1/1, 5 1/2, 8 1/4, 11 1/8, 13 1/8T, 14 1/16, 15 1/16T, 16 1/32 (0 = 4 bars, 1 = 2 bars)
//   voct:     0 Drift hold, 1 MIDI voice 1, 2 MIDI voice 2, 3 Sequencer, 4 Samples
//   btn/gate func: 10 Select its CV, 11 Trigger only (all: BTN_FUNC_NAMES)   pad trig: like gate, 42..49 = CV 1..8 high
//   shape:    0 Sine, 1 Triangle, 2 Saw, 3 Square
// CV1, CV2, CV5, CV6 are 0..10 V; CV3, CV4, CV7, CV8 are -5..+5 V.
#pragma once

namespace presets {

struct Preset {
  const char *name;
  const char *category;  // one of CATEGORIES: what it sounds like
  const char *style;     // one of STYLES: which cables it needs. "" = no fixed cables
  const char *about;     // what it does
  const char *wiring;    // how to patch it
  const char *text;      // the patch
};

constexpr Preset LIST[] = {
    {"Round Bass", "Bass", "Two oscillators",
     "A mono bass from MIDI: the last key wins and both oscillators play it. CV1 holds the body of the note (VCA 1), CV2 "
     "dies away sooner, so oscillator 2 only adds to the start (VCA 2). CV5 opens the filter with a short pluck, further when "
     "you play harder. CV4 moves the FM of oscillator 2 very slowly, for a bit of life.",
     "Oscillator 1: saw or square. Oscillator 2: the same note or one octave higher, a little softer. Low-pass filter nearly "
     "closed, some resonance, its CV attenuator about halfway. FM attenuator of oscillator 2 almost closed.",
     "voct.a=1\nvoct.b=1\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=3\nout1.decay_ms=500\nout1.sustain=0.7\nout1.release_ms=120\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=8\nout2.attack_ms=2\nout2.decay_ms=280\nout2.sustain=0.25\nout2.release_ms=100\nout2.peak=5\n"
     "out4.mode=1\nout4.shape=0\nout4.rate=0.15\nout4.depth=0.2\nout4.offset=0\n"
     "out5.mode=3\nout5.gate=8\nout5.attack_ms=1\nout5.decay_ms=220\nout5.sustain=0.15\nout5.release_ms=120\nout5.peak=2\n"
     "mod1.src=11\nmod1.to=4\nmod1.param=7\nmod1.amount=4\n"},
    {"Clock Hub", "Utilities", "",
     "The module as a clock source: CV1 = 1/4, CV2 = 1/8, CV5 = 1/16, CV6 = one pulse per bar, CV7 = an LFO "
     "locked to 1 bar, CV8 = an LFO locked to 2 bars. Follows MIDI clock, else 120 BPM.",
     "CV1/CV2/CV5 -> clock inputs of drum modules or sequencers. CV6 -> reset input. CV7, CV8 -> anything "
     "that should move in time: filter cutoff, panning, wavefolder.",
     "clock.source=1\nclock.bpm=120\n"
     "out1.mode=8\nout1.div=8\nout2.mode=8\nout2.div=11\nout5.mode=8\nout5.div=14\nout6.mode=8\nout6.div=2\n"
     "out7.mode=1\nout7.shape=0\nout7.sync=1\nout7.div=2\nout7.depth=4\nout7.offset=0\n"
     "out8.mode=1\nout8.shape=1\nout8.sync=1\nout8.div=1\nout8.depth=4\nout8.offset=0\n"},
    {"Clock Divider", "Utilities", "",
     "GATE 1 is the clock in (one pulse = a 1/16), GATE 2 resets. CV 1-5 give 1/16, 1/8, 1/4, 1/2 and whole "
     "notes, CV6 a 5-in-8 Euclid rhythm and CV7 a drum hat pattern, all locked to your external clock.",
     "Your master clock -> GATE 1, its reset -> GATE 2. CV1-CV7 -> whatever needs a clock.",
     "gatein.clock=1\ngatein.div=14\ngatein.reset=2\n"
     "out1.mode=8\nout1.div=14\nout2.mode=8\nout2.div=11\nout3.mode=8\nout3.div=8\nout4.mode=8\nout4.div=5\n"
     "out5.mode=8\nout5.div=2\n"
     "out6.mode=11\nout6.div=14\nout6.steps=8\nout6.hits=5\n"
     "out7.mode=12\nout7.voice=2\nout7.div=14\nout7.fill=0.5\n"},
};
constexpr int COUNT = sizeof(LIST) / sizeof(LIST[0]);

// "Generative" = plays by itself (a sequencer or song); the other pitched ones are played from MIDI.
// Saved patches carry theirs in the file: the lines "meta.category=Bass" and "meta.style=Two oscillators".
constexpr const char *CATEGORIES[] = {"Bass", "Lead", "Pad", "Rhythmic", "Drone", "Experimental", "Drums", "Generative", "Utilities"};

// ---------------------------------------------------------------- patching styles (v3.41)
// A style is a set of cables that stay plugged in. Every patch of that style works with them.
struct Cable {
  const char *jack, *to;
};
struct Style {
  const char *name, *about;
  Cable cables[9];  // unused ones at the end stay empty
};
constexpr Style STYLES[] = {
    {"Two oscillators", "Two voices or one fat one, through VCAs and a filter.",
     {{"V/oct A", "oscillator 1, 1V/oct"},
      {"V/oct B", "oscillator 2, 1V/oct"},
      {"CV 1", "VCA 1"},
      {"CV 2", "VCA 2"},
      {"CV 3", "oscillator 1, FM in"},
      {"CV 4", "oscillator 2, FM in"},
      {"CV 5", "filter cutoff"},
      {"CV 6, 7, 8", "open"},
      {"Gates, buttons", "open"}}},
    {"Mono + drums", "One oscillator for the notes, and the drum samples next to it.",
     {{"V/oct A", "oscillator, 1V/oct"},
      {"V/oct B", "mixer (the samples)"},
      {"CV 1", "VCA (envelope)"},
      {"Gates 1-8", "triggers for drums 1-8"},
      {"CV 2 - 8", "open"},
      {"Buttons", "open"},
      {"SW3", "at -5..+5 V"}}},
    {"Tuning", "For the calibration, piano sweep and monitor.",
     {{"V/oct A", "oscillator 1, 1V/oct"},
      {"V/oct B", "oscillator 2, 1V/oct"},
      {"IN L", "sound of oscillator 1"},
      {"IN R", "sound of oscillator 2"},
      {"FM inputs", "nothing"}}},
};

constexpr bool same(const char *a, const char *b) {
  for (; *a && *a == *b; a++, b++) {}
  return *a == *b;
}
// Checked while compiling: a typing mistake in a category or style would hide the patch.
constexpr bool allKnown() {
  for (const auto &p : LIST) {
    bool cat = false, style = !*p.style;
    for (const char *c : CATEGORIES) cat |= same(c, p.category);
    for (const auto &st : STYLES) style |= same(st.name, p.style);
    if (!cat || !style) return false;
  }
  return true;
}
static_assert(allKnown(), "a preset has an unknown category or style");

}  // namespace presets
