// presets.h - ready-made patches, built into the firmware (web page → Patches → Presets).
//
// Each one is a patch text (patchio.h names; anything left out = default, so "everything off")
// plus a short description and a suggested way to patch it into the rest of the rack.
// Load one, then "Save current as" to keep your own version of it.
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
  const char *about;   // what it does
  const char *wiring;  // how to patch it
  const char *text;    // the patch
};

constexpr Preset LIST[] = {
    {"Acid Run",
     "A mono bass for your MIDI keyboard or DAW: the last key you press wins, and both V/oct jacks play it. CV1 = snappy "
     "VCA envelope, CV2 = shorter filter envelope that opens further when you play harder, CV3 = slow triangle LFO.",
     "MIDI -> MIDI in. V/oct A -> VCO 1 1V/oct (V/oct B -> VCO 2 for a fatter sound). VCO saw -> filter -> VCA -> out. "
     "CV1 -> VCA CV. CV2 -> filter cutoff CV (attenuator about halfway). CV3 -> filter resonance, small amount.",
     "voct.a=1\nvoct.b=1\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\nclock.source=1\nclock.bpm=124\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=2\nout1.decay_ms=180\nout1.sustain=0.35\nout1.release_ms=60\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=8\nout2.attack_ms=1\nout2.decay_ms=120\nout2.sustain=0\nout2.release_ms=80\nout2.peak=3\n"
     "mod1.src=11\nmod1.to=1\nmod1.param=7\nmod1.amount=5\n"
     "out3.mode=1\nout3.shape=1\nout3.sync=1\nout3.div=0\nout3.depth=2\nout3.offset=0\n"},
    {"Mono Lead",
     "A solo sound for MIDI: both oscillators play the last key you press. CV1 = VCA envelope, CV2 = filter envelope, "
     "CV3 = vibrato that comes in with the mod wheel, CV4 = brightness from how hard you play.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2 (tune it a few cents or an octave off). Both -> filter -> "
     "VCA. CV1 -> VCA CV, CV2 -> filter cutoff, CV3 -> FM of both VCOs (attenuators almost closed), CV4 -> a second cutoff input.",
     "voct.a=1\nvoct.b=1\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=300\nout1.sustain=0.75\nout1.release_ms=200\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=8\nout2.attack_ms=3\nout2.decay_ms=450\nout2.sustain=0.3\nout2.release_ms=250\nout2.peak=5\n"
     "out3.mode=1\nout3.shape=0\nout3.rate=5.5\nout3.depth=0\nout3.offset=0\n"
     "mod1.src=10\nmod1.to=2\nmod1.param=1\nmod1.amount=1\n"
     "out4.mode=5\nout4.gate=8\n"},
    {"Two-Voice Song",
     "Plays the loaded song (Song tab: import a .mid with \"2 voices\"). Voice 1 on V/oct A with its "
     "envelope on CV1, voice 2 on V/oct B with its envelope on CV2. Follows MIDI clock if there is one.",
     "V/oct A -> VCO 1 1V/oct, V/oct B -> VCO 2 1V/oct. VCO 1 -> VCA 1, VCO 2 -> VCA 2 (or both into one "
     "filter first). CV1 -> VCA 1 CV, CV2 -> VCA 2 CV. Mix the two VCAs.",
     "voct.a=3\nvoct.b=3\nclock.source=1\nclock.bpm=110\nseq.source=1\nseq.gate=90\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=8\nout1.decay_ms=300\nout1.sustain=0.7\nout1.release_ms=250\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=13\nout2.attack_ms=8\nout2.decay_ms=300\nout2.sustain=0.7\nout2.release_ms=250\nout2.peak=5\n"},
    {"Bach",
     "The complete two-part Invention no. 1 in C major (BWV 772), without the trills. The right hand plays on "
     "V/oct A with its envelopes on CV1 and CV2, the left hand on V/oct B with CV5 and CV6. It starts at bar 1 "
     "when you load it, takes about a minute and then repeats.",
     "Tune both VCOs to the 0 V note (C4 with SW3 at -5..+5 V, C2 at 0..10 V). V/oct A -> VCO 1, V/oct B -> VCO 2. VCO 1 -> VCA 1 with CV1, VCO 2 -> VCA 2 "
     "with CV5, then mix them. Optional: a filter per voice, with CV2 and CV6 on its cutoff.",
     "voct.a=3\nvoct.b=3\nclock.source=1\nclock.bpm=80\nseq.source=1\nseq.gate=50\nseq.song=Bach Invention 1\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=3\nout1.decay_ms=350\nout1.sustain=0.55\nout1.release_ms=120\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=12\nout2.attack_ms=2\nout2.decay_ms=180\nout2.sustain=0.2\nout2.release_ms=120\nout2.peak=5\n"
     "out5.mode=3\nout5.gate=13\nout5.attack_ms=3\nout5.decay_ms=400\nout5.sustain=0.6\nout5.release_ms=140\nout5.peak=5\n"
     "out6.mode=3\nout6.gate=13\nout6.attack_ms=2\nout6.decay_ms=200\nout6.sustain=0.2\nout6.release_ms=140\nout6.peak=5\n"},
    {"Ping-Pong Arp",
     "A minor-9 arpeggio going up and down (ping-pong) in 1/16 triplets. Play a key on a MIDI keyboard "
     "to transpose it (C4 = as written). CV1 = plucky envelope, CV5 = quarter-note clock for other modules.",
     "V/oct A -> VCO 1 1V/oct. VCO 1 -> filter -> VCA. CV1 -> VCA CV (and a little into the filter). "
     "CV5 -> clock input of a drum module or another sequencer. MIDI keyboard -> MIDI in.",
     "voct.a=3\nclock.source=0\nclock.bpm=96\nseq.steps=8\nseq.div=15\nseq.gate=40\nseq.direction=2\nseq.keytranspose=1\n"
     "seq.notes=57,60,64,67,71,72,76,79\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=1\nout1.decay_ms=140\nout1.sustain=0\nout1.release_ms=120\nout1.peak=5\n"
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
     "Two-voice MIDI: V/oct A plays the lowest key you hold and V/oct B the highest, each with its own envelope (CV1, CV2). "
     "CV3 = mod wheel, CV5 = velocity of voice 1.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2. VCO 1 -> VCA 1, VCO 2 -> VCA 2. "
     "CV1 -> VCA 1 CV, CV2 -> VCA 2 CV. CV3 -> filter cutoff or vibrato depth. CV5 -> filter or VCA level.",
     "voct.a=1\nvoct.b=2\nmidi.channel=0\nmidi.voices=2\nmidi.zeronote=36\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=10\nout1.decay_ms=400\nout1.sustain=0.6\nout1.release_ms=500\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=10\nout2.decay_ms=400\nout2.sustain=0.6\nout2.release_ms=500\nout2.peak=5\n"
     "out3.mode=6\nout5.mode=5\nout5.gate=8\n"},
    {"MIDI Quad",
     "Four-voice MIDI. Pitch: V/oct A and B = voices 1 and 2, CV3 and CV4 = voices 3 and 4 (12-bit, about 3 cents a step). "
     "Envelopes: CV1, CV2, CV5, CV6 = voices 1, 2, 3, 4. Free for modulation: CV7 = slow LFO, CV8 = mod wheel. "
     "Tune all four VCOs to C4 at 0 V, with SW3 at -5..+5 V.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2, CV3 -> VCO 3 1V/oct, CV4 -> VCO 4 1V/oct. Each VCO "
     "into its own VCA, CV1 -> VCA 1, CV2 -> VCA 2, CV5 -> VCA 3, CV6 -> VCA 4. CV7 -> filter cutoff, CV8 -> vibrato or brightness.",
     "voct.a=1\nvoct.b=2\nmidi.channel=0\nmidi.voices=4\nmidi.zeronote=60\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out3.mode=15\nout3.gate=72\nout4.mode=15\nout4.gate=73\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=10\nout1.decay_ms=400\nout1.sustain=0.6\nout1.release_ms=500\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=10\nout2.decay_ms=400\nout2.sustain=0.6\nout2.release_ms=500\nout2.peak=5\n"
     "out5.mode=3\nout5.gate=72\nout5.attack_ms=10\nout5.decay_ms=400\nout5.sustain=0.6\nout5.release_ms=500\nout5.peak=5\n"
     "out6.mode=3\nout6.gate=73\nout6.attack_ms=10\nout6.decay_ms=400\nout6.sustain=0.6\nout6.release_ms=500\nout6.peak=5\n"
     "out7.mode=1\nout7.shape=0\nout7.rate=0.2\nout7.depth=2\nout7.offset=0\nout8.mode=6\n"},
    {"Clock Hub",
     "The module as a clock source: CV1 = 1/4, CV2 = 1/8, CV5 = 1/16, CV6 = one pulse per bar, CV7 = an LFO "
     "locked to 1 bar, CV8 = an LFO locked to 2 bars. Follows MIDI clock, else 120 BPM.",
     "CV1/CV2/CV5 -> clock inputs of drum modules or sequencers. CV6 -> reset input. CV7, CV8 -> anything "
     "that should move in time: filter cutoff, panning, wavefolder.",
     "clock.source=1\nclock.bpm=120\n"
     "out1.mode=8\nout1.div=8\nout2.mode=8\nout2.div=11\nout5.mode=8\nout5.div=14\nout6.mode=8\nout6.div=2\n"
     "out7.mode=1\nout7.shape=0\nout7.sync=1\nout7.div=2\nout7.depth=4\nout7.offset=0\n"
     "out8.mode=1\nout8.shape=1\nout8.sync=1\nout8.div=1\nout8.depth=4\nout8.offset=0\n"},
    {"Wobble Bass",
     "Play a bass line from MIDI, one note at a time, with a 1/8-triplet LFO on the filter (CV3) for the wobble and "
     "a slower 1-bar LFO (CV4). The mod wheel makes the wobble deeper. Follows MIDI clock, else 140 BPM.",
     "MIDI -> MIDI in. V/oct A -> VCO 1 (V/oct B plays the same note, for a second VCO). VCO (saw or square) -> low-pass "
     "filter -> VCA. CV1 -> VCA CV. CV3 -> filter cutoff (open the attenuator wide). CV4 -> resonance.",
     "voct.a=1\nvoct.b=1\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\nclock.source=1\nclock.bpm=140\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=400\nout1.sustain=0.8\nout1.release_ms=80\nout1.peak=5\n"
     "out3.mode=1\nout3.shape=0\nout3.sync=1\nout3.div=13\nout3.depth=2\nout3.offset=0\n"
     "mod1.src=10\nmod1.to=2\nmod1.param=1\nmod1.amount=3\n"
     "out4.mode=1\nout4.shape=1\nout4.sync=1\nout4.div=2\nout4.depth=2\nout4.offset=0\n"},
    {"Random Pentatonic",
     "8 notes of a minor pentatonic scale, played in random order at 1/16: an endless melody that never "
     "leaves the key. A key on your MIDI keyboard transposes it (C4 = as written).",
     "V/oct A -> VCO 1. VCO 1 -> filter -> VCA. CV1 -> VCA CV. CV3 (slow sine) -> filter cutoff for some "
     "movement. Add a delay or reverb after the VCA.",
     "voct.a=3\nclock.source=1\nclock.bpm=100\nseq.steps=8\nseq.div=14\nseq.gate=50\nseq.direction=3\nseq.keytranspose=1\n"
     "seq.notes=48,51,53,55,58,60,63,65\n"
     "out1.mode=3\nout1.gate=14\nout1.attack_ms=3\nout1.decay_ms=220\nout1.sustain=0.2\nout1.release_ms=300\nout1.peak=5\n"
     "out3.mode=1\nout3.shape=0\nout3.rate=0.08\nout3.depth=2\nout3.offset=0\n"},
    {"Octave Bounce",
     "A two-note pattern jumping octaves (ping-pong) on V/oct A, while V/oct B holds VCO 2 a fifth up in tune "
     "with the drift loop. CV1 = short pluck, CV5 = 1/8 clock for drums. A MIDI key transposes the pattern (C4 = as written).",
     "V/oct A -> VCO 1, V/oct B -> VCO 2, VCO 2 -> IN R (for the hold). VCO 1 + VCO 2 -> mixer -> filter -> VCA. "
     "CV1 -> VCA CV. CV5 -> a drum module's clock or trigger input.",
     "voct.a=3\nvoct.b=0\nclock.source=1\nclock.bpm=118\nseq.steps=6\nseq.div=14\nseq.gate=40\nseq.direction=2\nseq.keytranspose=1\n"
     "seq.notes=36,48,60,43,55,67\n"
     "out1.mode=3\nout1.gate=14\nout1.attack_ms=1\nout1.decay_ms=150\nout1.sustain=0\nout1.release_ms=100\nout1.peak=5\n"
     "out5.mode=8\nout5.div=11\n"},
    {"Pad Swell",
     "Two MIDI voices with slow envelopes (0.8 s attack, 2 s release) for pads, a slow triangle LFO on CV3 and "
     "the mod wheel on CV4 for vibrato or brightness.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2. Both -> filter -> VCA (or a VCA each). "
     "CV1 -> VCA 1, CV2 -> VCA 2. CV3 -> filter cutoff (small). CV4 -> VCO FM for vibrato, or cutoff.",
     "voct.a=1\nvoct.b=2\nmidi.voices=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=14\nout1.attack_ms=800\nout1.decay_ms=1000\nout1.sustain=0.8\nout1.release_ms=2000\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=15\nout2.attack_ms=800\nout2.decay_ms=1000\nout2.sustain=0.8\nout2.release_ms=2000\nout2.peak=5\n"
     "out3.mode=1\nout3.shape=1\nout3.rate=0.15\nout3.depth=1.5\nout3.offset=0\nout4.mode=6\n"},
    {"Drum Triggers",
     "Clock-based drum triggers at the full 10 V (good for drum modules that want a strong trigger): "
     "CV1 = kick on quarters, CV2 = hats on 1/16, CV5 = 1/8 triplets, CV6 = a pulse every 2 bars "
     "(crash or reset). Follows MIDI clock, else 120 BPM.",
     "CV1 -> kick trigger in. CV2 -> hi-hat trigger in. CV5 -> percussion or snare roll. CV6 -> crash, or the "
     "reset input of another sequencer. Gate lengths are half a step.",
     "clock.source=1\nclock.bpm=120\n"
     "out1.mode=8\nout1.div=8\nout2.mode=8\nout2.div=14\nout5.mode=8\nout5.div=13\nout6.mode=8\nout6.div=1\n"},
    {"Tape Wow",
     "Two MIDI voices (lowest and highest key) with a tiny, slow LFO each into the FM inputs, for a warm, slightly "
     "detuned tape feel.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2, each into its own VCA. CV1 -> VCA 1, CV2 -> VCA 2. "
     "CV3 -> VCO 1 FM, CV4 -> VCO 2 FM, attenuators almost closed (a few cents of wobble is enough).",
     "voct.a=1\nvoct.b=2\nmidi.voices=2\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=20\nout1.decay_ms=500\nout1.sustain=0.8\nout1.release_ms=600\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=20\nout2.decay_ms=500\nout2.sustain=0.8\nout2.release_ms=600\nout2.peak=5\n"
     "out3.mode=1\nout3.shape=0\nout3.rate=0.6\nout3.depth=0.15\nout3.offset=0\n"
     "out4.mode=1\nout4.shape=1\nout4.rate=0.43\nout4.depth=0.15\nout4.offset=0\n"},
    {"Sample Pads",
     "Eight drum samples, one per gate input, mixed onto V/oct A. The buttons play them too: every "
     "button is a trigger for a short envelope on the CV above it. Uses the starter kit "
     "(Samples on the Rack tab: \"Make a starter kit\").",
     "GATE 1-8 <- drum triggers (kick, snare, closed hat, open hat, clap, tom, rim, cowbell). V/oct A -> mixer. "
     "Set SW3 to -5..+5 V.",
     "voct.a=4\n"
     "pad1.file=Kick\npad1.trig=0\npad2.file=Snare\npad2.trig=1\npad3.file=Hat closed\npad3.trig=2\npad3.level=0.6\n"
     "pad4.file=Hat open\npad4.trig=3\npad4.level=0.6\npad5.file=Clap\npad5.trig=4\npad6.file=Tom\npad6.trig=5\n"
     "pad7.file=Rim\npad7.trig=6\npad8.file=Cowbell\npad8.trig=7\npad8.level=0.6\n"
     "out1.mode=3\nout1.gate=34\nout1.attack_ms=1\nout1.decay_ms=200\nout1.sustain=0\nout1.release_ms=80\n"
     "out2.mode=3\nout2.gate=35\nout2.attack_ms=1\nout2.decay_ms=200\nout2.sustain=0\nout2.release_ms=80\n"},
    {"Sample Groove",
     "A drum computer in the module: the drum map plays kick, snare and hats from the SD card on V/oct A, "
     "and you play the bass over it from MIDI: V/oct B, with its envelope on CV 5. CV 1-4 also carry the "
     "triggers. Uses the starter kit (Samples on the Rack tab).",
     "V/oct A -> mixer. V/oct B -> VCO 1V/oct, CV5 -> its VCA. Set SW3 to -5..+5 V. MIDI "
     "keyboard -> MIDI in; the drums play by themselves.",
     "voct.a=4\nvoct.b=1\nmidi.voices=1\nmidi.driftcorr=1\nclock.source=1\nclock.bpm=112\n"
     "out1.mode=12\nout1.voice=0\nout1.div=14\nout1.map=0.25\nout1.fill=0.5\n"
     "out2.mode=12\nout2.voice=1\nout2.div=14\nout2.map=0.25\nout2.fill=0.5\n"
     "out3.mode=12\nout3.voice=2\nout3.div=14\nout3.map=0.25\nout3.fill=0.6\n"
     "out4.mode=12\nout4.voice=3\nout4.div=14\nout4.map=0.25\nout4.fill=0.4\n"
     "out5.mode=3\nout5.gate=8\nout5.attack_ms=3\nout5.decay_ms=180\nout5.sustain=0.3\nout5.release_ms=100\n"
     "pad1.file=Kick\npad1.trig=42\npad2.file=Snare\npad2.trig=43\npad3.file=Hat closed\npad3.trig=44\npad3.level=0.5\n"
     "pad4.file=Hat open\npad4.trig=45\npad4.level=0.5\n"},
    {"Drum Recorder",
     "Play your own beat and record it. Buttons 1-7 play the drums (GATE 1-7 do the same), button 8 = "
     "record: it waits for the next downbeat, records 8 beats and then loops them. Press record again to "
     "add more. The kick is there already as a count. Uses the starter kit (Samples on the Rack tab).",
     "V/oct A -> mixer. Set SW3 to -5..+5 V. Nothing else is needed.",
     "voct.a=4\nclock.source=1\nclock.bpm=100\n"
     "btn1.func=12\nbtn2.func=12\nbtn3.func=12\nbtn4.func=12\nbtn5.func=12\nbtn6.func=12\nbtn7.func=12\nbtn8.func=13\n"
     "drum.on=1\ndrum.steps=32\ndrum.div=14\ndrum.recbeats=8\n"
     "drum.1=x---x---x---x---x---x---x---x---\n"
     "pad1.file=Kick\npad1.trig=0\npad2.file=Snare\npad2.trig=1\npad3.file=Hat closed\npad3.trig=2\npad3.level=0.5\n"
     "pad4.file=Hat open\npad4.trig=3\npad4.level=0.5\npad5.file=Clap\npad5.trig=4\npad6.file=Tom\npad6.trig=5\n"
     "pad7.file=Rim\npad7.trig=6\npad7.level=0.5\npad8.file=Cowbell\npad8.trig=7\npad8.level=0.35\n"},
    {"Three Banks",
     "One button for a whole song part. Banks 1, 2 and 3 each hold a bass line and a drum pattern. Button 8 = "
     "next bank: at the next bar the bass and the drums change together. Button 7 = back one bank. "
     "Uses the starter kit (Samples on the Rack tab).",
     "V/oct A -> mixer (drums, SW3 at -5..+5 V). V/oct B -> VCO 1V/oct, CV1 -> VCA CV.",
     "voct.a=4\nvoct.b=5\nclock.source=1\nclock.bpm=112\nbtn7.func=15\nbtn8.func=14\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=3\nout1.decay_ms=180\nout1.sustain=0.3\nout1.release_ms=80\n"
     "seq.steps=16\nseq.div=14\nseq.notes=36,0,0,36,0,0,48,0,36,0,39,0,41,0,36,0\n"
     "seq.b2=41,0,0,41,0,0,53,0,41,0,44,0,46,0,41,0\nseq.b2steps=16\n"
     "seq.b3=43,43,0,43,0,43,55,0,39,39,0,39,0,51,41,0\nseq.b3steps=16\n"
     "drum.on=1\ndrum.steps=16\ndrum.div=14\ndrum.1=x---x---x---x---\ndrum.3=--x---x---x---x-\n"
     "pat2.steps=16\npat2.1=x---x---x---x---\npat2.2=----x-------x---\npat2.3=x-x-x-x-x-x-x-x-\n"
     "pat3.steps=16\npat3.1=x--x--x-x--x--x-\npat3.2=----x-------x-xx\npat3.4=--x---x---x---x-\n"
     "pad1.file=Kick\npad1.trig=0\npad2.file=Snare\npad2.trig=1\npad3.file=Hat closed\npad3.trig=2\npad3.level=0.5\n"
     "pad4.file=Hat open\npad4.trig=3\npad4.level=0.5\n"},
    {"Drum Kit Player",
     "A complete drum kit from the SD card, played inside the module: ONE drum map module plays kick, snare and "
     "both hats, two Euclidean rhythms play rim and cowbell. No CV jack is used, so all eight stay free. "
     "Button 1 = start / stop, button 2 = tap the tempo, button 8 = next patch. Turn FILL and MAP of module 1 "
     "for other beats. Uses the starter kit (Samples on the Rack tab).",
     "V/oct A -> mixer. Set SW3 to -5..+5 V. Nothing else is needed. GATE 5 and 6 add a clap and a tom.",
     "voct.a=4\nclock.source=1\nclock.bpm=116\n"
     "btn1.func=4\nbtn2.func=5\nbtn8.func=7\n"
     "out1.mode=12\nout1.jack=8\nout1.voice=0\nout1.div=14\nout1.map=0.25\nout1.fill=0.55\n"
     "out2.mode=11\nout2.jack=8\nout2.div=14\nout2.steps=16\nout2.hits=5\nout2.rotate=2\n"
     "out3.mode=11\nout3.jack=8\nout3.div=14\nout3.steps=12\nout3.hits=3\nout3.rotate=1\nout3.chance=0.7\n"
     "pad1.file=Kick\npad1.trig=50\npad2.file=Snare\npad2.trig=51\npad3.file=Hat closed\npad3.trig=52\npad3.level=0.5\n"
     "pad4.file=Hat open\npad4.trig=53\npad4.level=0.5\npad5.file=Clap\npad5.trig=4\npad6.file=Tom\npad6.trig=5\n"
     "pad7.file=Rim\npad7.trig=43\npad7.level=0.5\npad8.file=Cowbell\npad8.trig=44\npad8.level=0.35\n"},
    {"Drum Machine",
     "Four drum triggers from the built-in drum map on CV 1-4: kick, snare, closed hat and open hat. "
     "MAP moves between five styles (four on the floor, breakbeat, half-time, electro, broken), FILL adds "
     "or removes hits. The end-of-rise output of each module is its accent.",
     "CV1 -> kick drum trigger, CV2 -> snare, CV3 -> hat, CV4 -> open hat / percussion. Any drum module "
     "that takes a gate or trigger works.",
     "clock.source=1\nclock.bpm=118\n"
     "out1.mode=12\nout1.voice=0\nout1.div=14\nout1.map=0\nout1.fill=0.5\n"
     "out2.mode=12\nout2.voice=1\nout2.div=14\nout2.map=0\nout2.fill=0.5\n"
     "out3.mode=12\nout3.voice=2\nout3.div=14\nout3.map=0\nout3.fill=0.6\n"
     "out4.mode=12\nout4.voice=3\nout4.div=14\nout4.map=0\nout4.fill=0.4\n"},
    {"Euclid Polyrhythm",
     "Four Euclidean rhythms of different lengths on CV 1-4 (5 in 16, 7 in 12, 3 in 8, 4 in 9): they "
     "drift against each other and only line up every few bars.",
     "CV1-CV4 -> drum triggers, or into envelopes of different voices. Try CV2 into a sample-and-hold.",
     "clock.source=1\nclock.bpm=110\n"
     "out1.mode=11\nout1.div=14\nout1.steps=16\nout1.hits=5\n"
     "out2.mode=11\nout2.div=14\nout2.steps=12\nout2.hits=7\n"
     "out3.mode=11\nout3.div=14\nout3.steps=8\nout3.hits=3\n"
     "out4.mode=11\nout4.div=14\nout4.steps=9\nout4.hits=4\nout4.rotate=2\n"},
    {"Logic Playground",
     "Two Euclid rhythms (CV1, CV2) combined with logic: CV3 = CV1 xor CV2, CV4 = a flip-flop on CV1 "
     "(half-speed square), CV5 = the clock passed on with 50% chance.",
     "Listen to each of CV1-CV5 on a drum or envelope to hear what the logic does. CV4 also makes a nice "
     "slow gate for a VCA.",
     "clock.source=1\nclock.bpm=120\n"
     "out1.mode=11\nout1.div=14\nout1.steps=8\nout1.hits=3\n"
     "out2.mode=11\nout2.div=14\nout2.steps=8\nout2.hits=5\nout2.rotate=1\n"
     "out3.mode=13\nout3.op=2\nout3.gate=16\nout3.inb=17\n"
     "out4.mode=13\nout4.op=6\nout4.gate=16\n"
     "out5.mode=13\nout5.op=7\nout5.gate=11\nout5.chance=0.5\n"},
    {"Finger Drums",
     "Buttons 1-4 are drum pads: each press fires a short trigger on CV 1-4 (and an envelope on CV 5 "
     "for button 1, for a kick-drum pitch sweep). Buttons 7 and 8 step to the previous / next patch.",
     "CV1-CV4 -> drum triggers. CV5 -> pitch or decay CV of the kick (a 0..5 V sweep).",
     "btn1.func=1\nbtn2.func=1\nbtn3.func=1\nbtn4.func=1\nbtn5.func=10\nbtn6.func=10\nbtn7.func=8\nbtn8.func=7\n"
     "out1.mode=4\nout1.gate=34\nout2.mode=4\nout2.gate=35\nout3.mode=4\nout3.gate=36\nout4.mode=4\nout4.gate=37\n"
     "out5.mode=3\nout5.gate=34\nout5.attack_ms=1\nout5.decay_ms=120\nout5.sustain=0\nout5.release_ms=60\nout5.peak=5\n"},
    {"Live Performer",
     "The sequencer plays V/oct A with an envelope on CV1, an LFO on CV3. The buttons become transport: "
     "5 = run / stop, 6 = back to step 1, 7 = octave up while held, 8 = tap tempo (two taps = one beat). "
     "Buttons 1-4 select CV 1-4 on the screen. A MIDI key transposes it (C4 = as written).",
     "V/oct A -> VCO 1V/oct, CV1 -> VCA, CV3 -> filter cutoff.",
     "btn1.func=10\nbtn2.func=10\nbtn3.func=10\nbtn4.func=10\nbtn5.func=4\nbtn6.func=3\nbtn7.func=6\nbtn8.func=5\n"
     "voct.a=3\nclock.source=1\nclock.bpm=112\nseq.steps=16\nseq.div=14\nseq.gate=55\nseq.source=0\nseq.keytranspose=1\n"
     "seq.notes=48,0,55,48,60,0,58,55,48,0,63,48,60,55,0,51\n"
     "out1.mode=3\nout1.gate=12\nout1.attack_ms=3\nout1.decay_ms=180\nout1.sustain=0.4\nout1.release_ms=150\nout1.peak=5\n"
     "out3.mode=1\nout3.shape=1\nout3.rate=0.3\nout3.depth=2.5\n"},
    {"Macro Swell",
     "Button 5 is a macro (latch): press once and the envelope on CV1 gets a long attack and release "
     "and the LFO on CV3 speeds up, press again to go back. A pad that turns into a pluck with one button.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1 (V/oct B plays the same note, for a second VCO). CV1 -> VCA, CV3 -> filter cutoff.",
     "voct.a=1\nvoct.b=1\nmidi.voices=1\nmidi.bend=2\nmidi.driftcorr=1\nbtn5.func=2\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=5\nout1.decay_ms=300\nout1.sustain=0.6\nout1.release_ms=200\nout1.peak=5\n"
     "out3.mode=1\nout3.shape=0\nout3.rate=0.4\nout3.depth=2\n"
     "mod1.src=24\nmod1.to=0\nmod1.param=3\nmod1.amount=1500\n"
     "mod2.src=24\nmod2.to=0\nmod2.param=6\nmod2.amount=2500\n"
     "mod3.src=24\nmod3.to=2\nmod3.param=0\nmod3.amount=3\n"},
    {"Gate Logic",
     "Two drum or clock patterns into GATE 1 and GATE 2 make new ones: CV1 = both (and), CV2 = one of "
     "them (xor), CV3 = every second GATE 1 (flip-flop), CV4 = GATE 1 with 30% chance, CV5 = a random "
     "voltage on every GATE 2 (sample and hold), CV6 = an envelope on GATE 3.",
     "GATE 1 / 2 <- two rhythms (another sequencer, a drum module's outputs, a clock divider). CV1-CV4 -> "
     "drums or envelopes, CV5 -> a VCO or filter, CV6 -> a VCA.",
     "out1.mode=13\nout1.op=0\nout1.gate=0\nout1.inb=1\n"
     "out2.mode=13\nout2.op=2\nout2.gate=0\nout2.inb=1\n"
     "out3.mode=13\nout3.op=6\nout3.gate=0\n"
     "out4.mode=13\nout4.op=7\nout4.gate=0\nout4.chance=0.3\n"
     "out5.mode=10\nout5.gate=1\nout5.depth=2\nout5.offset=0\n"
     "out6.mode=3\nout6.gate=2\nout6.attack_ms=2\nout6.decay_ms=250\nout6.sustain=0\nout6.release_ms=100\nout6.peak=5\n"},
    {"Clock Divider",
     "GATE 1 is the clock in (one pulse = a 1/16), GATE 2 resets. CV 1-5 give 1/16, 1/8, 1/4, 1/2 and whole "
     "notes, CV6 a 5-in-8 Euclid rhythm and CV7 a drum hat pattern, all locked to your external clock.",
     "Your master clock -> GATE 1, its reset -> GATE 2. CV1-CV7 -> whatever needs a clock.",
     "gatein.clock=1\ngatein.div=14\ngatein.reset=2\n"
     "out1.mode=8\nout1.div=14\nout2.mode=8\nout2.div=11\nout3.mode=8\nout3.div=8\nout4.mode=8\nout4.div=5\n"
     "out5.mode=8\nout5.div=2\n"
     "out6.mode=11\nout6.div=14\nout6.steps=8\nout6.hits=5\n"
     "out7.mode=12\nout7.voice=2\nout7.div=14\nout7.fill=0.5\n"},
    {"Speed Switch",
     "An LFO on CV3 that a gate or a button speeds up: 0.5 Hz normally, 4.5 Hz while GATE 3 is high. "
     "Button 6 (latch) makes it deeper. Shows how a gate or button goes into a module's mod input.",
     "CV3 -> filter cutoff or a VCO's FM. GATE 3 <- any gate (a sequencer gate, a slow clock, a switch).",
     "btn6.func=2\n"
     "out3.mode=1\nout3.shape=1\nout3.rate=0.5\nout3.depth=1.5\n"
     "mod1.src=34\nmod1.to=2\nmod1.param=0\nmod1.amount=4\n"
     "mod2.src=29\nmod2.to=2\nmod2.param=1\nmod2.amount=2\n"},
    {"Vinyl Pad",
     "A lofi pad from MIDI, two voices (lowest and highest key). The pitch of each voice goes through its own Wobble "
     "module (3 and 4) before it reaches V/oct, so both move a few cents up and down like an old record, and "
     "a bit against each other. The mod wheel makes the wobble deeper.",
     "MIDI keyboard -> MIDI in. V/oct A -> VCO 1, V/oct B -> VCO 2, both (triangle or a soft saw) -> mixer -> low-pass filter, "
     "quite closed -> VCA. CV1 -> VCA 1, CV2 -> VCA 2 (or CV1 only, with one VCA). CV7 (slow LFO) -> filter cutoff, a little.",
     "voct.a=11\nvoct.b=12\nmidi.voices=2\nmidi.bend=2\nmidi.driftcorr=1\n"
     "out1.mode=3\nout1.gate=8\nout1.attack_ms=350\nout1.decay_ms=1200\nout1.sustain=0.7\nout1.release_ms=1800\nout1.peak=5\n"
     "out2.mode=3\nout2.gate=9\nout2.attack_ms=350\nout2.decay_ms=1200\nout2.sustain=0.7\nout2.release_ms=1800\nout2.peak=5\n"
     "out3.mode=17\nout3.jack=8\nout3.wobble=1\nout3.depth=0.01\nout3.rate=0.56\nout3.offset=0\n"
     "out4.mode=17\nout4.jack=8\nout4.wobble=2\nout4.depth=0.008\nout4.rate=0.7\nout4.offset=0\n"
     "mod1.src=42\nmod1.to=2\nmod1.param=2\nmod1.amount=5\nmod2.src=43\nmod2.to=3\nmod2.param=2\nmod2.amount=5\n"
     "mod3.src=10\nmod3.to=2\nmod3.param=1\nmod3.amount=0.03\nmod4.src=10\nmod4.to=3\nmod4.param=1\nmod4.amount=0.03\n"
     "out7.mode=1\nout7.shape=0\nout7.rate=0.07\nout7.depth=1\nout7.offset=0\n"},
};
constexpr int COUNT = sizeof(LIST) / sizeof(LIST[0]);

// "Generative" = plays by itself (a sequencer or song); the other pitched ones are played from MIDI.
// The category of each preset (same order as LIST), for the cards on the Patches tab.
// Saved patches carry theirs in the file: a line "meta.category=Bass".
constexpr const char *CATEGORIES[] = {"Bass", "Lead", "Pad", "Rhythmic", "Drone", "Experimental", "Drums", "Generative", "Utilities"};
constexpr const char *CATEGORY[] = {
    "Bass",          // Acid Run
    "Lead",          // Mono Lead
    "Generative",    // Two-Voice Song
    "Generative",    // Bach
    "Generative",    // Ping-Pong Arp
    "Drone",         // Slow Drone
    "Lead",          // MIDI Duo
    "Lead",          // MIDI Quad
    "Utilities",     // Clock Hub
    "Bass",          // Wobble Bass
    "Generative",    // Random Pentatonic
    "Generative",    // Octave Bounce
    "Pad",           // Pad Swell
    "Drums",         // Drum Triggers
    "Pad",           // Tape Wow
    "Drums",         // Sample Pads
    "Drums",         // Sample Groove
    "Drums",         // Drum Recorder
    "Generative",    // Three Banks
    "Drums",         // Drum Kit Player
    "Drums",         // Drum Machine
    "Rhythmic",      // Euclid Polyrhythm
    "Experimental",  // Logic Playground
    "Drums",         // Finger Drums
    "Generative",    // Live Performer
    "Pad",           // Macro Swell
    "Experimental",  // Gate Logic
    "Utilities",     // Clock Divider
    "Experimental",  // Speed Switch
    "Pad",           // Vinyl Pad
};
static_assert(sizeof(CATEGORY) / sizeof(CATEGORY[0]) == COUNT, "one category per preset");

}  // namespace presets
