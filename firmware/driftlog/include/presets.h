// presets.h - ready-made patches, built into the firmware (web page → Patches → Presets).
//
// Each one is a patch text (patchio.h names; anything left out = default, so "everything off")
// plus a short description and a suggested way to patch it into the rest of the rack.
// Load one, then "Save current as" to keep your own version of it.
//
// v3.41: a fresh start. Most patches of before are gone (they are in git, version 3.40); new ones are
// added one at a time, each made for a patching style: a fixed way to plug the cables in, so you can
// change patches without touching a cable.
//
// Index cheat sheet (see patch.h):
//   out mode: 0 Off, 1 LFO, 2 LFO gated, 3 Envelope, 4 Gate, 5 Velocity, 6 Mod wheel, 7 Fixed, 8 Clock, 9 Seq pitch,
//             15 MIDI pitch (its gate = the voice)
//   gate:     0..7 GATE 1..8, 8 MIDI voice 1, 9 MIDI voice 2, 10 MIDI any, 11 Clock, 12 Sequencer 1, 13 Sequencer 2,
//             14 V/oct A, 15 V/oct B (= whatever plays that jack), 72 / 73 MIDI voice 3 / 4
//   div:      2 1/1, 5 1/2, 8 1/4, 11 1/8, 13 1/8T, 14 1/16, 15 1/16T, 16 1/32 (0 = 4 bars, 1 = 2 bars)
//   voct:     0 Drift hold, 1 MIDI voice 1, 2 MIDI voice 2, 3 Sequencer, 4 Nothing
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
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=500\nout1.sustain=0.7\nout1.release_ms=120\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=8\nout2.attack_ms=6\nout2.decay_ms=280\nout2.sustain=0.25\nout2.release_ms=100\nout2.peak=5\n"
     "out4.mode=2\nout4.gate=62\nout4.shape=0\nout4.rate=0.15\nout4.depth=0.2\nout4.offset=0\n"
     "out5.mode=3\nout5.gate=8\nout5.attack_ms=1\nout5.decay_ms=220\nout5.sustain=0.15\nout5.release_ms=120\nout5.peak=2\n"
     "mod1.src=11\nmod1.to=4\nmod1.param=7\nmod1.amount=4\n"},
    {"Flute", "Lead", "Two oscillators",
     "A soft flute from MIDI, one note at a time. CV1 swells in like breath and trembles a little (VCA 1), CV2 is the short "
     "'chiff' at the start and a soft overtone (VCA 2). CV5 opens the filter a bit, more when you play harder, with some "
     "breath noise on it. Hold a note and the vibrato (CV3 and CV4) comes in by itself; the mod wheel adds more. "
     "Tied notes glide into each other.",
     "Oscillator 1: triangle. Oscillator 2: sine or triangle, one octave higher, much softer. Low-pass filter, no resonance, "
     "cutoff just above the note, CV attenuator about a third. FM attenuators almost closed: turn them up until the "
     "vibrato of a held note sounds right.",
     "voct.a=1\nvoct.b=1\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\nmidi.glide=45\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=70\nout1.decay_ms=300\nout1.sustain=0.85\nout1.release_ms=180\nout1.peak=5\nout1.level=0.9\n"
     "out2.mode=3\nout2.gate=8\nout2.attack_ms=12\nout2.decay_ms=110\nout2.sustain=0.35\nout2.release_ms=120\nout2.peak=4\n"
     "out3.mode=2\nout3.gate=62\nout3.shape=0\nout3.rate=5.2\nout3.depth=0\nout3.offset=0\nout4.jack=2\n"
     "out5.mode=3\nout5.gate=8\nout5.attack_ms=50\nout5.decay_ms=350\nout5.sustain=0.7\nout5.release_ms=200\nout5.peak=2\nout5.level=0.85\n"
     "out6.mode=3\nout6.gate=8\nout6.attack_ms=1200\nout6.decay_ms=100\nout6.sustain=1\nout6.release_ms=80\nout6.peak=5\nout6.jack=8\n"
     "out7.mode=14\nout7.noise=1\nout7.depth=5\nout7.offset=0\nout7.jack=8\n"
     "mod1.src=19\nmod1.to=2\nmod1.param=1\nmod1.amount=0.4\nmod2.src=10\nmod2.to=2\nmod2.param=1\nmod2.amount=0.6\n"
     "mod3.src=16\nmod3.to=0\nmod3.param=9\nmod3.amount=100\nmod4.src=11\nmod4.to=4\nmod4.param=7\nmod4.amount=2.5\n"
     "mod5.src=20\nmod5.to=4\nmod5.param=9\nmod5.amount=15\n"},
    {"Vinyl Pad", "Pad", "Two oscillators",
     "A lofi pad from MIDI, two voices (lowest and highest key). The pitch of each voice goes through its own Wobble "
     "module (3 and 4) before it reaches V/oct, so both move a few cents up and down like an old record, and "
     "a bit against each other. The mod wheel makes the wobble deeper.",
     "Both oscillators: triangle or a soft saw. Low-pass filter quite closed, its CV attenuator about a third: CV5 opens "
     "it slowly, and every new key starts closed again. With one VCA use CV1 only.",
     "voct.a=11\nvoct.b=12\nmidi.voices=2\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=350\nout1.decay_ms=1200\nout1.sustain=0.7\nout1.release_ms=1800\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=350\nout2.decay_ms=1200\nout2.sustain=0.7\nout2.release_ms=1800\nout2.peak=5\n"
     "out3.mode=17\nout3.jack=8\nout3.wobble=1\nout3.depth=0.01\nout3.rate=0.56\nout3.offset=0\n"
     "out4.mode=17\nout4.jack=8\nout4.wobble=2\nout4.depth=0.008\nout4.rate=0.7\nout4.offset=0\n"
     "mod1.src=42\nmod1.to=2\nmod1.param=2\nmod1.amount=5\nmod2.src=43\nmod2.to=3\nmod2.param=2\nmod2.amount=5\n"
     "mod3.src=10\nmod3.to=2\nmod3.param=1\nmod3.amount=0.03\nmod4.src=10\nmod4.to=3\nmod4.param=1\nmod4.amount=0.03\n"
     "out5.mode=3\nout5.gate=10\nout5.fromzero=1\nout5.attack_ms=7000\nout5.decay_ms=7000\nout5.sustain=0.6\nout5.release_ms=2500\nout5.peak=2.5\n"},
    {"Soft Piano", "Keys", "Two oscillators",
     "A piano-like sound from MIDI, two voices (lowest and highest key). Every note is struck and then dies away like a "
     "string: fast first, then slowly, and high notes die sooner than low ones. Play harder = louder and brighter. CV5 "
     "closes the filter while the note rings. CV3 and CV4 give a very short push to the pitch: the knock of the hammer. "
     "The sustain pedal works.",
     "Both oscillators: triangle, or a narrow pulse for more bite, tuned a hair apart. Low-pass filter nearly closed, little "
     "resonance, its CV attenuator about halfway. FM attenuators almost closed, open them until you just hear the hammer. "
     "With one key both oscillators play it.",
     "voct.a=1\nvoct.b=2\nmidi.voices=2\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.curve=1\nout1.attack_ms=6\nout1.decay_ms=7000\nout1.sustain=0\nout1.release_ms=350\nout1.peak=1.2\n"
     "out2.mode=3\nout2.gate=9\nout2.curve=1\nout2.attack_ms=6\nout2.decay_ms=6000\nout2.sustain=0\nout2.release_ms=350\nout2.peak=1.2\n"
     "out3.mode=3\nout3.gate=8\nout3.curve=1\nout3.attack_ms=1\nout3.decay_ms=30\nout3.sustain=0\nout3.release_ms=30\nout3.peak=2\n"
     "out4.mode=3\nout4.gate=9\nout4.curve=1\nout4.attack_ms=1\nout4.decay_ms=30\nout4.sustain=0\nout4.release_ms=30\nout4.peak=2\n"
     "out5.mode=3\nout5.gate=10\nout5.curve=1\nout5.attack_ms=1\nout5.decay_ms=2200\nout5.sustain=0.08\nout5.release_ms=400\nout5.peak=0.8\n"
     "mod1.src=11\nmod1.to=0\nmod1.param=7\nmod1.amount=2.6\nmod2.src=12\nmod2.to=1\nmod2.param=7\nmod2.amount=2.6\n"
     "mod3.src=42\nmod3.to=0\nmod3.param=4\nmod3.amount=-7000\nmod4.src=43\nmod4.to=1\nmod4.param=4\nmod4.amount=-6000\n"
     "mod5.src=11\nmod5.to=4\nmod5.param=7\nmod5.amount=0.9\nmod6.src=12\nmod6.to=4\nmod6.param=7\nmod6.amount=0.9\n"},
    {"Cello", "Keys", "Two oscillators",
     "A bowed string from MIDI, two voices (lowest and highest key, one key plays both). The note swells in under the bow "
     "(CV1 and CV2) and gets its vibrato when you hold it (CV3 and CV4), the mod wheel adds more. CV5 opens the filter with "
     "the bow. Play harder = louder and brighter. Low keys sound like a cello, high keys like a violin.",
     "Both oscillators: saw, tuned a hair apart. Low-pass filter about a third open, no resonance, its CV attenuator about a "
     "third. FM attenuators almost closed: open them until the vibrato is just there.",
     "voct.a=1\nvoct.b=2\nmidi.voices=2\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=130\nout1.decay_ms=500\nout1.sustain=0.8\nout1.release_ms=280\nout1.peak=2.5\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=150\nout2.decay_ms=500\nout2.sustain=0.8\nout2.release_ms=280\nout2.peak=2.5\n"
     "out3.mode=2\nout3.gate=62\nout3.shape=0\nout3.rate=5.4\nout3.depth=0\nout3.offset=0\n"
     "out4.mode=2\nout4.gate=62\nout4.shape=0\nout4.rate=5.1\nout4.depth=0\nout4.offset=0\n"
     "out5.mode=3\nout5.gate=10\nout5.attack_ms=180\nout5.decay_ms=700\nout5.sustain=0.7\nout5.release_ms=300\nout5.peak=1\n"
     "out6.mode=3\nout6.gate=10\nout6.attack_ms=900\nout6.decay_ms=100\nout6.sustain=1\nout6.release_ms=100\nout6.peak=5\nout6.jack=8\n"
     "mod1.src=19\nmod1.to=2\nmod1.param=1\nmod1.amount=0.35\nmod2.src=19\nmod2.to=3\nmod2.param=1\nmod2.amount=0.35\n"
     "mod3.src=10\nmod3.to=2\nmod3.param=1\nmod3.amount=0.6\nmod4.src=10\nmod4.to=3\nmod4.param=1\nmod4.amount=0.6\n"
     "mod5.src=11\nmod5.to=0\nmod5.param=7\nmod5.amount=1.5\nmod6.src=12\nmod6.to=1\nmod6.param=7\nmod6.amount=1.5\n"
     "mod7.src=11\nmod7.to=4\nmod7.param=7\nmod7.amount=1.2\n"},
    // A struck metal bar also gives a tone 2.76 times higher than its note, which dies away sooner: that is
    // what makes it sound like metal. 2.76 times = 17.55 semitones = 1.4627 V. Module 3 (a Wobble without any
    // wobble) adds that to the note for oscillator 2, so both oscillators can stay tuned to the same note.
    {"Bells", "Keys", "Two oscillators",
     "A glockenspiel from MIDI, one note at a time. Oscillator 1 plays your key and rings out (CV1). Oscillator 2 plays the "
     "metal tone of the strike, more than an octave higher, and dies away sooner (CV2). High notes are shorter than low ones, "
     "play harder = louder and more metal. Module 3 makes the higher pitch, so leave both oscillators tuned to the same note. "
     "Play in the high octaves of your keyboard.",
     "Both oscillators: sine (or triangle), same note, same octave switch. Low-pass filter wide open, no resonance: CV5 only "
     "opens it a bit more on the strike. FM attenuators closed. Too much metal? Turn VCA 2 or its mixer channel down.",
     "voct.a=1\nvoct.b=11\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.curve=1\nout1.attack_ms=4\nout1.decay_ms=4000\nout1.sustain=0\nout1.release_ms=1500\nout1.peak=1.5\n"
     "out2.mode=3\nout2.gate=8\nout2.curve=1\nout2.attack_ms=4\nout2.decay_ms=900\nout2.sustain=0\nout2.release_ms=500\nout2.peak=0.6\n"
     "out3.mode=17\nout3.jack=8\nout3.wobble=0\nout3.depth=0\nout3.rate=0.5\nout3.offset=1.4627\n"
     "out5.mode=3\nout5.gate=8\nout5.curve=1\nout5.attack_ms=1\nout5.decay_ms=700\nout5.sustain=0\nout5.release_ms=400\nout5.peak=1.5\n"
     "mod1.src=42\nmod1.to=2\nmod1.param=2\nmod1.amount=5\n"
     "mod2.src=11\nmod2.to=0\nmod2.param=7\nmod2.amount=3\nmod3.src=11\nmod3.to=1\nmod3.param=7\nmod3.amount=2.6\n"
     "mod4.src=42\nmod4.to=0\nmod4.param=4\nmod4.amount=-3000\nmod5.src=42\nmod5.to=1\nmod5.param=4\nmod5.amount=-600\n"},
    {"Key Runner", "Generative", "Two oscillators",
     "A rhythmic melody of one bar that plays while you hold a key, from its first step. C4 = as written, another key = the "
     "whole melody from there. Every new key starts it again. Some notes are "
     "louder: they open the filter (CV5) further, and a slow LFO makes it a bit brighter and darker over time. Should it play "
     "by itself? Set the sequencer's Run input to None.",
     "Oscillator 1: saw or pulse. Oscillator 2: the same note or one octave higher. Low-pass filter quite closed with some "
     "resonance, its CV attenuator about halfway. FM attenuators closed.",
     "voct.a=3\nvoct.b=3\nclock.bpm=112\nmidi.driftcorr=1\n"
     "seq.notes=48,0,48,60,0,55,0,58,48,0,51,0,53,55,0,46\nseq.steps=16\nseq.div=14\nseq.gate=45\nseq.keytranspose=1\nseq.run=10\nseq.start=0\n"
     "seq.v1=0eb7c0800d08ca70\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=6\nout1.decay_ms=260\nout1.sustain=0.3\nout1.release_ms=140\nout1.peak=4.5\n"
     "out2.mode=3\nout2.gate=13\nout2.attack_ms=6\nout2.decay_ms=130\nout2.sustain=0.1\nout2.release_ms=90\nout2.peak=4\n"
     "out5.mode=3\nout5.gate=12\nout5.attack_ms=1\nout5.decay_ms=170\nout5.sustain=0.1\nout5.release_ms=120\nout5.peak=0.6\n"
     "out6.mode=5\nout6.gate=12\nout6.jack=8\n"
     "out7.mode=2\nout7.gate=62\nout7.shape=0\nout7.rate=0.07\nout7.depth=5\nout7.offset=0\nout7.jack=8\n"
     "mod1.src=19\nmod1.to=4\nmod1.param=7\nmod1.amount=2\nmod2.src=20\nmod2.to=4\nmod2.param=7\nmod2.amount=0.5\n"},
    {"Clock Hub", "Utilities", "",
     "The module as a clock source: CV1 = 1/4, CV2 = 1/8, CV5 = 1/16, CV6 = one pulse per bar, CV7 = an LFO "
     "locked to 1 bar, CV8 = an LFO locked to 2 bars. Follows MIDI clock, else 120 BPM.",
     "CV1/CV2/CV5 -> clock inputs of drum modules or sequencers. CV6 -> reset input. CV7, CV8 -> anything "
     "that should move in time: filter cutoff, panning, wavefolder.",
     "clock.source=1\nclock.bpm=120\n"
     "out1.mode=8\nout1.div=8\nout2.mode=8\nout2.div=11\nout5.mode=8\nout5.div=14\nout6.mode=8\nout6.div=2\n"
     "out7.mode=2\nout7.gate=62\nout7.shape=0\nout7.sync=1\nout7.div=2\nout7.depth=4\nout7.offset=0\n"
     "out8.mode=2\nout8.gate=62\nout8.shape=1\nout8.sync=1\nout8.div=1\nout8.depth=4\nout8.offset=0\n"},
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
constexpr const char *CATEGORIES[] = {"Bass", "Lead", "Pad", "Keys", "Rhythmic", "Drone", "Experimental", "Drums", "Generative", "Utilities"};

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
    {"Mono + drums", "One oscillator for the notes, and the drum sequencer that gives gates to a drum module.",
     {{"V/oct A", "oscillator, 1V/oct"},
      {"V/oct B", "open"},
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
