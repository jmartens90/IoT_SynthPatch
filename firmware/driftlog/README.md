# driftlog: two-week oscillator stability test (+ front panel since v3)

v3 adds the whole front panel on top of the drift log: a TFT menu, LFOs / envelopes / MIDI on
the 8 CV outputs, a tuner, and screen + WiFi sleep. The drift loops and the log keep running
underneath all of it, also with the screen or WiFi off. See [Front panel (v3)](#front-panel-v3).

Counts the frequency of two oscillators (one per audio input), keeps each on pitch with a
correction voltage on its own V/oct output, and logs both plus temperature and humidity
every 15 s. Web page with live values, graphs and a CSV download button.

## Patch

| From | To |
|---|---|
| oscillator 1 audio out (sine/triangle is best, saw/square work) | **J26** (audio in L) |
| **J22** (V/oct A) | oscillator 1 V/oct (pitch) input |
| oscillator 2 audio out | **J28** (audio in R) |
| **J23** (V/oct B) | oscillator 2 V/oct (pitch) input |

That is the default pairing since v3.1 (L with J22, R with J23). Menu → Drift hold → Pairing switches it back to L>J23 R>J22. A crossed patch makes the hold loop stop with NO RESP.

The two loops are independent (own target, mode, base voltage, gain), so the oscillators can be
on any two frequencies. With only one oscillator, just leave the other input empty.

SHT45 on J21 as before. Set **SW3** (it switches both V/oct outputs) and tell the firmware which way it is
(web page "SW3" or `bipolar 0|1`). With SW3 on 0..10 V the default base voltage is 2 V; set it to whatever
puts the oscillator where you want it.

The input front end clips above ~3 Vpp with jumper J25 on x1. That doesn't hurt the
frequency count (only zero crossings are used), but for a clean Vpp reading use the x0.27
jumper and type `fegain 0.27`.

## Use

1. `include/secrets.example.h` -> copy to `include/secrets.h`, fill in WiFi (git-ignored).
2. Flash: `platformio run -e ota -t upload` (same partition table as maintest, so OTA is fine),
   or `-e usb`. Use the full path to platformio.exe if it isn't on PATH.
3. Open `http://192.168.129.57/` (or `http://synthpatch.local/`).
4. Let the oscillators warm up, then press **Lock target to current frequency** for each and
   leave them in **Hold**. From then on the correction graph is the drift.

**Hold** = correct the pitch. **Free** = no correction, just log how far it wanders on its own.
Doing a few days of each gives you the "before/after" for the report.

## What the log holds (one row per 15 s)

`unix_time, utc, temp_c, rh_pct`, then for osc1 and osc2: `freq_hz, error_cents, jitter_cents,
correction_v, correction_cents, vpp, flags`. Flags are bits: 1 hold, 2 signal, 4 setting changed,
8 correction clamped, 16 first row after boot, 32 out of range, 64 moving (the pitch was played or
retuned in this row: not drift; the drift-vs-temperature chart leaves these rows out).

- `correction_cents` with the opposite sign is the oscillator's drift (in Hold).
- `error_cents` is what is left after correction (in Free: the drift itself).
- `jitter_cents` is the spread of the 1 s readings in that row.
- `out_of_range` = error over 100 cents (a semitone), the loop pauses (you retuned or repatched).

The last graph plots drift against temperature with a straight-line fit, so it gives you
each oscillator's temperature coefficient in cents per degree.

## Where the log is stored, and OTA

- **ESP flash, LittleFS** (the 3.4 MB data partition of `default_16MB.csv`): one file per
  UTC day, about 184 KB per day, so ~16 days fit. When full the oldest day is deleted.
- **SD card** on the display module, as a copy, if a card is in at boot. Never trimmed.

Flashing new firmware over OTA or USB only rewrites the app partition, so the log stays.
What would wipe it: "Upload Filesystem Image", "Erase Flash", or changing the partition table.
The tuning settings and the last correction live in NVS and survive too.

Records are written once a minute, so a power cut loses at most a minute. Back up now and
then with the download button or `python tools/backup.py 192.168.129.57`.

## Serial commands (115200)

Per oscillator (ch 0 = J26 in L, ch 1 = J28 in R): `hold <ch>, free <ch>, lock <ch>,
resetcorr <ch>, target <ch> <Hz>, base <ch> <V>, gain <ch> <0..1>, maxcorr <ch> <V>`.
Global: `status, bipolar 0|1, fegain <1|0.27>, flush, days, reboot`.

## How it works

- `freq.cpp`: I2S at 48 kHz, both channels, DC blocker, 6 kHz low-pass, rising zero crossings with
  hysteresis (35 % of the peak) and sub-sample interpolation. v3: the periods are checked against their
  median, so clicks are left out and sine / triangle / saw work as well as square; waves that cross
  zero 2 or 3 times per cycle are recognised too.
  The time reference is the ESP's crystal (+-10..20 ppm = about 0.03 cent).
- `tuner.cpp`: class `Tuner`, one object per oscillator, integral controller, `correction -= gain * error / 1200` once a second
  (1 V = 1200 cents). v3: gain 0.05 (5 %/s, settles in about a minute, "speed" in the Drift hold menu),
  at most 1 cent of change per second, 0.3 cent dead band, median of the last 3 readings.
  v3.4 settle gate: a reading more than 6 cents from the one before = the pitch is being played or
  retuned, so the loop stops correcting (the learned correction stays on the jack; the screen shows
  HOLD WAIT). After 5 s of a still pitch it corrects again. Settled on another note (>50 cents from
  the target)? The target moves by whole semitones, so it holds the new note and only removes drift.
  Quantize is not affected.
- `datalog.cpp`: 32-byte records, RAM buffer of 4, per-day files.
- `web.cpp`: page + REST API (`/api/status`, `/api/live`, `/api/hist`, `/log.csv`, `/api/set`).
- `main.cpp`: a control task (measure, correct, log) separate from the web/OTA loop, so a long
  CSV download never stops the correction.

## Front panel (v3)

### Get it onto the board

This version uses the LFO/envelope classes in `firmware/synthpatch/lib/engine`, so check out both folders:

```
git fetch origin
git checkout origin/main -- firmware/driftlog firmware/synthpatch
platformio run -d firmware/driftlog -e ota -t upload
```

No new libraries are needed: the screen driver (`st7789.cpp`) and the fonts (`fonts.h`) are in this folder.
The log, the drift settings and the WiFi stay as they were.

### Controls

| Control | Does |
|---|---|
| encoder turn | home: next output; menus: move the cursor, or change the value being edited (turn fast = 4x steps) |
| encoder push | select: open the output / item, or start / stop editing a value (the value turns blue while editing) |
| SW12 (top) | menu (press again = close it); **hold 1 s = screen off / on** |
| SW13 (bottom) | back (stops editing first) |
| mute buttons | toggle mute of the CV output below them (LED on = muted, the jack holds 0 V); remembered after a reboot |

With the screen off, the first turn or push only wakes it, so nothing changes blind.

### Pages

- **Home**: one output at a time, big: CV1..CV8 (left to right on the panel: J10 J14 J12 J16 J11 J15 J13 J17), then V/oct A and B. CV outputs show their mode,
  a ~7 s scope, their gate (lit while high) and the voltage now; V/oct shows the note and HOLD/FREE.
  Turn = next output, push = its settings.
- **Oscillator monitor**: see v3.41 below.
- **Menu** (v3.36, 7 lines): Start / Stop, Patches, and five folders:
  *Sequencers* (sequencer 1 and 2, drum sequencer), *MIDI and clock* (MIDI, clock, key / scale),
  *Controls* (buttons, gate inputs), *Tuning* (tuner, VCO calibration, piano sweep, pitch hold, and
  *V/oct setup*: SW3 switch, 0 V notes, octaves) and *System* (screen, WiFi, QR code, info).
- **CVn** (push on home): mode and its settings, the gate first:
  - *LFO*: shape (sine, triangle, saw, square), rate 0.01..50 Hz, depth (peak volts), offset
  - *LFO gated*: the same, but it restarts at every trigger and only runs while the trigger is high
  - *Envelope*: attack, decay, sustain, release, peak volts, started by the trigger
  - *Gate*, *Velocity*, *Mod wheel*, *Fixed V*, *Off*
  - *Gate*: the gate jack above the output by default (GATE n -> CVn); it can be any gate, MIDI voice 1, voice 2, or "any note".
  - Unipolar outputs (CV1, 2, 5, 6) swing an LFO around 5 V, bipolar ones (CV3, 4, 7, 8) around 0 V.
- **Clock**: source *Internal* or *MIDI, else int.* (follows MIDI clock 0xF8 and Start/Stop/Continue; with no
  clock for 0.5 s it carries on internally at the last tempo), tempo 20..300 BPM. Note lengths everywhere:
  4 bars .. 1/32, with dotted (.) and triplet (T) values. CV modes *Clock* (pulses) and *Seq pitch*;
  the Gate of an output can be *Clock* (at its note length) or *Sequencer*; LFOs have *Sync to clock*.
- **Sequencer**: 1..16 steps, step length, gate length, a note or rest per step. V/oct A or B plays it when set
  to *Sequencer* (MIDI page); envelopes on CV outs fire on every step with Gate = *Sequencer*.
- **VCO calibration**: for the oscillator's own trimmers, before any digital correction. While open: that
  input's pitch loop is off (correction 0 V), and all CV outputs are held at 0 V ("Mute CV outs", so an LFO on
  FM can't spoil it).
  - *Scale*: step 1, tune the VCO to "Low note" with the jack at exactly 0 V; step 2, "Start measuring": the V/oct steps 0..5 V up (always upwards, settling after each step, median of 4-10 readings).
    A point with too few readings is *no signal*, one that spreads more than *Max jitter* is *unstable*; neither
    is ever used. Per octave: its error (width - 1200 ct) with ok / wide / narrow, and the cumulative error.
    *MAIN SCALE* = slope of a straight line through the lower octaves - 1200 (ct/oct); *HF* = how far the top
    point is off that line. Advice: SCALE TOO WIDE/NARROW (with CW/CCW once "SCALE CW makes" is set),
    TOP SHARP/FLAT -> HF trim (R50 on the Erica VCO3), NONLINEAR, UNSTABLE (results flip between sweeps),
    INVALID (which octave and why), TRACKING OK (+ TUNE offset vs "Low note"). A new verdict needs two sweeps in a
    row (hysteresis). Run continuously, or one sweep + "Measure again".
  - *Octave switch*: holds the V/oct still; flip the VCO's octave switch and it shows each jump's error from a
    whole number of octaves -> OCTAVE trimmer.
  - Maths: include/vcocal.h, tested by tools/test_vcocal.cpp.
- **Pitch hold / quantize**: per oscillator *Free*, *Hold* (slow drift hold) or *Quantize*: 20 times a second
  the pitch is pulled to the nearest semitone; *speed* = how much of the way per 50 ms, *amount* = how close
  (100 % = on the note). Also works while MIDI or the sequencer plays the V/oct.
- **MIDI**: channel (All or 1..16), 1 or 2 voices, what V/oct A (with in L) and B (with in R) do (drift hold, MIDI voice 1, voice 2),
  which note is 0 V (default C2 = 36), pitch-bend range, and whether to add the learned drift correction to the MIDI pitch.
  Two voices: a new note takes the free voice, or steals the older one; release a key and the voice goes back to a key you still hold.
- **Tuner**: listens to IN L (J26) or IN R (J28) and shows how far the pitch is from a note (C .. B, or Auto). It changes
  nothing. Within 3 cents for 3 readings in a row (~0.75 s) the box turns green **IN TUNE** and the middle two mute LEDs light
  (left LEDs = flat, right = sharp). Since v3.68 it can also give V/oct A, B or both an exact voltage to tune at, see v3.68 below.
- **Drift hold**: Hold/Free, hold nearest note (snaps the target to the closest C, C#, ...), hold this exact Hz,
  speed (default 5 %/s), reset correction, SW3 range.
  Workflow: tune the oscillator with the Tuner (or by ear) close to a note, then "hold nearest note" and leave it in Hold.
- **Screen**: brightness, turn off after 1/5/15/60 min (never while the tuner is open), rotate 180, turn off now.
- **WiFi**: On, Power save (radio sleeps between beacons: less current, slower, OTA may stall), Off (no web, no OTA).
  **The log keeps recording in every mode.** At boot WiFi always connects first to get the time (NTP), then goes off.
  With WiFi off the clock runs on the ESP's crystal (a second or two per day).
- **Info**: firmware, uptime, log size, SD, sensor, engine load.

All settings are saved in flash 3 s after the last change (NVS "app").

### How it is built

| File | What |
|---|---|
| `modengine.cpp` | 1 kHz task: reads gates/buttons, MIDI, runs `synth::Lfo` / `synth::Envelope` per output, writes the DACs |
| `voices.h` | MIDI note -> 2 voices (test: `g++ -std=c++17 -Iinclude tools/test_voices.cpp && ./a.out`) |
| `patch.h` | all settings in one struct |
| `ui.h / ui.cpp` | the menu: Composite pattern (pages hold items, a Link item opens a page), UiHost interface |
| `ui_task.cpp` | encoder/buttons -> menu, screen on/off, saving settings; implements UiHost |
| `canvas.cpp`, `st7789.cpp`, `fonts.h` | draw in RAM (PSRAM), send only the strips that changed |
| `panel.cpp` | 74HC165 chain, encoder interrupt, debouncing |
| `tools/preview.cpp` | renders the pages on a PC (same ui.cpp), to check layouts without the board |

The screen and the SD card share one SPI bus (`tftbus.cpp` lock); the DACs and LEDs share the other (lock in `voct.cpp`).
Not tested on the board yet: the screen on V2 (headers), MIDI on V2, the mute LED order (DS4 assumed above CV1).

## Web: Sequencer, Outputs, Patches (v3.5)

`http://<ip>/patch` (links at the top of the drift log page) has three tabs:

- **Sequencer**: steps, step length, gate %, clock source + BPM, V/oct A/B function, a note per step,
  shift / transpose / random / clear. The step that plays now is highlighted.
- **Outputs**: every CV output (mode, gate, LFO, envelope in ms, ...) and the MIDI settings.
- **Patches**: save the current setup under a name, load, overwrite, delete, start a new one,
  download all patches to your PC and upload patch files again.

Every change on these pages is sent to the module at once. A patch = CV outputs + gates, V/oct
functions, MIDI, clock and sequencer (not screen, WiFi or the VCO calibration). Patch files are
text (`/patches/<name>.txt` on the flash, `name=value` per line, see `include/patchio.h`), so old
patches still load after an update that adds settings. REST API: see the top of `src/webpatch.cpp`.
Envelope times are in ms (screen and web), sustain is a %.

## More than one cable into an input (v3.58)

Every trigger input (trigger, restart and A/B of a module, the inputs of the sequencers and of the
clock) takes more than one cable. Each of them fires it, also when another one is still on, so you don't need an OR
module for that. There is room for 12 extra cables in a patch. V/oct and CV jacks still take one cable. See
`include/joins.h`.

## Clips from and to Ableton Live (v3.57)

Web page `/patch` → open a sequencer → **Clips from Ableton**, or drop the file anywhere on the page:

- `.mid`: in Live, right-click a MIDI clip and choose *Export MIDI Clip*.
- `.als`: a whole Live Set. The page lists all its MIDI clips. `.alc`, a clip from Live's library, works too.
- For every clip you choose a bank of sequencer 1 or 2, or a drum pattern (C1 to G1 in Live = drum 1 to 8).
- A bank plays one note at a time and has at most 64 steps: 4 bars of 1/16 or 8 bars of 1/8. Of a chord you choose
  the highest, lowest or newest note. All banks of a sequencer share one step length. Longer pieces: use a song.
- Back to Live: *Save as MIDI clip* at a sequencer bank or a drum pattern, then drag that `.mid` file into Live.

The browser does all of it (`include/patchpage.h`, "clips from and to Ableton Live"); the module only gets the steps.

## Songs: long sequences from MIDI files (v3.6)

Web page `/patch` → **Song** tab. Pick a `.mid` file; the browser reads it (nothing is sent until
you press the button) and shows a piano roll of the result:

- **Track / channel**: which part of the file. "all tracks" merges them.
- **Polyphony**: chords can't all play on one V/oct. *mono: highest / lowest / last played* keeps one
  note, *2 voices* puts the highest (or lowest) on V/oct A and the next one on V/oct B.
- **Grid** 1/32 ... 1/8 (triplets too), **start bar**, **length** (up to 2048 steps: 256 beats = 64 bars
  at 1/32, 128 bars at 1/16), **transpose**.
- Held notes become ties (the gate stays high, no retrigger), repeated notes retrigger.

"Send to module and play" stores the song on the SD card (`/songs/<name>.txt`, text, see `include/song.h`)
and loads it into RAM; set the V/oct jack(s) to *Sequencer* and the sequencer to *Song*
(menu → Sequencer → Plays, or the tab). Gate "Sequencer" = voice 1, "Seq voice 2" = voice 2.
Without an SD card songs and patches go to the flash. A saved patch remembers its song.
Patches are on the SD card too since v3.6 (older ones on the flash are copied over at boot).

Engine timing: `/api/status` → `engine` shows the longest gap between two 1 ms engine ticks
(`gap_us`) and how many came >3 ms late. Since 3.6 the clock, sequencer and LFOs use the real time,
so a pause (the ESP32 halts both cores for a moment while writing the flash) no longer makes them late.

## Playing it live (v3.7)

- **Recenter (one-shot tuning)**: on the home screen, scroll to V/OCT A or B and push the encoder. It
  measures the note that sounds now (0.25 s) and shifts that jack so it sits exactly on the nearest
  semitone, then keeps that offset; it is added to Drift hold, MIDI and the sequencer alike. Unlike
  Quantize it doesn't keep correcting, so you don't hear adjustments. Push again later to catch new
  drift. Pitch hold menu: "recenter now" / "offset to 0". Settings of a V/oct are in the menu now.
- **Sequencer envelopes**: switching V/oct A (B) to Sequencer puts a VCA envelope on CV1 (CV2),
  gate Sequencer (Seq voice 2), but only if that CV was Off.
- **Live sequence controls** (Sequencer page / web tab): transpose -24..+24, direction (forward,
  backward, ping-pong, random), MIDI key transposes (C4 = as written). The stored notes don't change.
- **Presets** (web → Patches): Acid Run, Two-Voice Song, Ping-Pong Arp, Slow Drone, MIDI Duo,
  Clock Hub, each with a suggested wiring (include/presets.h).

## v3.8

- **Default voice** (a fresh start, or Patches -> "New (default voice)"): CV1 = envelope of V/oct A,
  CV2 = envelope of V/oct B (gate "V/oct A/B" = whatever plays that jack: sequencer voice, MIDI voice,
  or GATE 1/2 on Drift hold), CV3 = 1 Hz sine LFO, CV4 = 0.25 Hz triangle LFO. Envelopes peak at 5 V.
- **Home CV view**: a still picture of the output (one LFO cycle / the ADSR shape) with a dot where
  it is now, plus the rate in Hz (LFO) or what triggers it (envelope).
- **V/oct on the home screen**: short push = its settings, hold 0.6 s = recenter.
- 12 presets (6 new: Wobble Bass, Random Pentatonic, Octave Bounce, Pad Swell, Drum Triggers, Tape Wow).
  A loaded patch file or preset starts from all outputs off.

## v3.9

- The moving dot on the CV picture is gone (it didn't follow the line well).
- **Edit the picture** (home screen, CV in Envelope or LFO mode): push = start editing. The part being
  changed lights up and its value is shown big; turn to change it, push for the next part, back = cancel
  (everything returns to how it was before the first push).
  - Envelope: attack -> decay -> sustain -> release -> done. Times step 12 % per detent (1..10000 ms),
    sustain 2 % per detent.
  - LFO: rate (note length when synced) -> depth -> shape -> done.
- Hold the encoder on a CV (0.6 s) = all its settings (mode, gate, ...). Other modes open the settings
  on a short push, as before.

## v3.10

- **New /patch page**, made to look like a rack instead of a spreadsheet:
  - **Rack**: one module panel per CV jack, colour = mode, knobs (drag up/down, Shift = fine, wheel,
    double-click = type), shape buttons, a scope of the shape with the live level, LEDs and a meter
    for the jack. MIDI IN and CLOCK panels.
  - **Patch cables**: blocks for GATE IN, MIDI IN, CLOCK, SEQUENCER, PITCH HOLD and the V/oct note
    gates on the left, the modules in the middle, the jacks on the right. Drag from an output to an
    input: yellow = trigger (sets the module's gate source, and switches Off/LFO/... to a mode that
    uses a trigger), blue = pitch (what a V/oct jack plays), purple = modulation. Click a cable to
    edit or remove it, click a module to turn its knobs.
  - **Sequencer**: piano roll (click = note, click again = rest, drag = pitch / paint), knobs for tempo,
    length, gate and transpose.
  - **Patches** and presets as cards with a mini picture of the modules.
- **Internal cables** (engine): up to 8. Source = a MIDI CC (with "learn"), another CV output, mod
  wheel, velocity or pitch bend. Target = rate, depth, offset, attack, decay, sustain, release, peak or
  fixed V of one module. value = knob + amount x source. Saved in patches as mod1..mod8.*.
- /api/status adds cv[] (volts per jack), trig, gates and midi.cc / cc_val.
- **WiFi networks** (wifinet.h): up to 8 saved networks; at boot the module scans and joins the
  strongest one it knows. None in range: it opens the hotspot **SynthPatch-Setup** (password
  `synthpatch`), web page http://192.168.4.1/wifi (phones usually open it by themselves). While the
  hotspot is open it looks for a known network every minute. Add/forget networks on /wifi or on the
  module: Menu -> System -> WiFi -> Add network (scan, then type the password with the encoder: turn = pick,
  push = type, hold = done, back = delete). The network from secrets.h is saved the first time.
- **QR code** page (Menu -> System -> QR code): scan it with a phone to open http://<ip>/patch. With the
  hotspot open, push for a code that joins the hotspot.

## v3.11

- /patch restyled: flat greys like a DAW, colour only for the module type, sliders instead of knobs
  (click or drag, Shift = fine, wheel, double-click the value to type).
- Sequencer: a cell grid like a DAW piano roll, with key (C..B) and scale (chromatic, major, minor,
  dorian, phrygian, lydian, mixolydian, locrian, minor pentatonic) choosing the rows; the tempo slider
  on top; random notes stay in the chosen key.
- Patch categories: Bass, Lead, Pad, Rhythmic, Drone, Experimental, Drums, Utilities. Chosen when
  saving (or on a card later), stored as "meta.category=..." in the patch file; cards are grouped and
  can be filtered. Presets have one too.

## v3.12: hardware panels in the rack

The Rack tab now also shows the module's own jacks and buttons:

- **GATE IN**: a live LED per gate input and which CV it triggers.
- **MUTE**: the 8 mute buttons; click = the same as pressing the button (`POST /api/mute?i=1..8`). `/api/status` has `"mutes"` (bit n = output n+1 muted).
- **V/OCT A / B**: what plays the jack (Hold, MIDI 1, MIDI 2, Seq), the live output voltage and the note its VCO plays.
- **AUDIO IN L / R**: measured frequency, note + cents and input level. The input is AC-coupled, so it reads audio, not slow CV. `/api/status` has `"swap"` (the L/R pairing).

## v3.13: own look, light mode, key and scale

- **Web page style:** dark graphite panels with a coloured edge per module type, rounded chips,
  LED-segment sliders (lit segments in the module colour, a thin bar as the handle).
  **Light mode:** the button top right (remembered in the browser; first visit follows the OS setting).
- **Key / scale on the module** (Menu > MIDI and clock > Key / scale, also the key and scale rows on the web Sequencer tab):
  - the pitch quantizer (Pitch hold / quantize, mode Quantize) pulls the VCO to the nearest note
    **of the scale** (20 ct hysteresis), not just the nearest semitone;
  - "MIDI notes: in key" and "Sequencer: in key" move notes to the nearest scale note before they
    reach the V/oct jacks (ties go down). Chromatic = nothing changes.
  - 12 scales: chromatic, major, minor, dorian, phrygian, lydian, mixolydian, locrian, minor and
    major pentatonic, blues, harmonic minor (`include/scale.h`, test: `tools/test_scale.cpp`).
  - Saved in patches as `scale.key`, `scale.type`, `scale.midi`, `scale.seq`.

## v3.14: module ports and free jack routing (free patching, step 1)

Every module now has the ports of a function generator (modelled on Make Noise Maths and the
Doepfer A-140):

| port | what it does |
|---|---|
| **trig** in | the gate / trigger (as before) |
| **retrig** in | its rising edge restarts the module now: envelope from the current level, LFO phase to 0 (`outN.retrig`) |
| **mod** in | the internal cables (CC, mod wheel, velocity, bend, a CV jack, or **another module**) |
| **cycle** | an envelope starts again when it ends: an LFO with an ADSR shape (`outN.cycle`) |
| **level** | a VCA in the module, 0..100 %; also a modulation target (`outN.level`) |
| **out** | the main output |
| **inv** | inverted: mirrored around an LFO's centre, upside down for an envelope |
| **EOR** | end of rise: high from the top of the attack until the next rise (LFO: 2nd half of the cycle) |
| **EOC** | end of cycle: high when the envelope is back at rest (LFO: 5 ms pulse per cycle) |

EOR and EOC are also trigger sources ("CV n end of rise / end of cycle"): EOC into the next
module's trig makes a chain, into its own trig a loop.

**Jacks:** each CV jack plays one output of any module (`outN.jack` = module, `outN.jackout` =
Main / Inverted / End of rise / End of cycle). Default: jack n = module n, main. EOR/EOC on a jack
is a gate (10 V on 0..10 V jacks, +5 V on ±5 V jacks). Mute buttons work per jack.
On the module: CV page > Retrigger, Cycle, Level, Jack plays, Jack output. On the web: drag
cables on the Patch cables tab, or use the selects in each rack panel. `/api/status` has `eor` and
`eoc` bit masks.

## v3.15: calmer web style

Warm off-white "paper" with black ink by default (dark mode = warm near-black), one accent colour
(cable red) for what is active, muted colours only for the module types, 1 px borders and 3 px
corners, no glows or shadows, a serif for headings. The Rack tab puts the 8 modules in the main
workspace and the module's own hardware (clock, MIDI, V/oct jacks, gates, mutes, audio in) in a
narrow sidebar. Notes in the sequencer grid are solid black blocks, the playing one red.

## v3.38: menus on the blocks

- **MIDI IN** has a menu for the channel and four CC outputs, each with a menu for the CC. The block
  **MIDI CC** adds eight more. **MIDI keys + program** turns four single keys and two program changes into
  triggers; "program loads patch" lets a program change choose the patch.
- **CLOCK** has four outputs with a menu for the note length. The fixed list of before is only drawn while
  an older patch uses it.
- **One output per module**, with a menu for what it gives (normal, inverted, end of rise, end of cycle).
  Inputs without a use are gone, the others have a name.
- **Noise** is white, pink, brown or blue (`include/noise.h`).
- **Quantizer**: the voltage in its input goes to the nearest note of a scale. Its output also fits a V/oct jack.
- A CC, gate, clock or pitch can go **straight to a CV jack**, without using a module. In the
  rack a CV jack can also copy a V/oct jack.
- The modules are in four groups: Sources, Modulation, Rhythm, Utilities.

## v3.40: Wobble

- **Wobble** (group Utilities, `include/wobble.h`): the voltage patched into it comes out moving a little up and
  down at random. Depth in cents (1 V = 1200 cents), speed in Hz, and three types: Random, Vinyl (one slow wave
  per turn of the record) and Tape (random plus a fast shake). It has inputs for the signal and the depth.
- Patch **Vinyl Pad**: two MIDI voices, each through its own Wobble to V/oct; the mod wheel makes it deeper.
- A module that passes on a pitch (Quantizer, Wobble) can go below 0 V in every slot, not only in 3, 4, 7 and 8.

## v3.41: a clean patch bank, patching styles, a new oscillator monitor

- The built-in patches are gone, except **Clock Hub** and **Clock Divider** (the old ones are in git: 3.40,
  `include/presets.h`). New ones are added one at a time. The first is **Round Bass**. Your own saved patches stay.
- **Patching styles** (`STYLES` in `include/presets.h`): a fixed way to plug the cables in, so you can change
  patches without touching a cable. Patches can be sorted by type or by style, on the web page and on the module
  (Patch bank > Sorted by); "Which cables" shows the list. A saved patch has its style in the file: `meta.style=`.

  | | Two oscillators | Mono + drums | Tuning |
  |---|---|---|---|
  | V/oct A | oscillator 1 | oscillator | oscillator 1 |
  | V/oct B | oscillator 2 | | oscillator 2 |
  | CV 1, 2 | VCA 1, 2 | CV 1: VCA | |
  | CV 3, 4 | FM of oscillator 1, 2 | | |
  | CV 5 | filter cutoff | | |
  | Gates | open | drums 1-8 | |
  | IN L, R | | | sound of oscillator 1, 2 |

- VCO calibration, piano sweep and oscillator monitor are functions, not patches: Menu > Tuning, or the **Tools** tab.
- **Oscillator monitor** (`include/oscmon.h`): on or off, for both oscillators. It only listens. When a pitch has been
  stable for 5 s it shows the closest note, how far off it is, and the drift from then on. "Warn above" gives a
  message on the module's screen and the web page when a note is further off than that many cents.
  REST: `GET /api/monitor`, `POST /api/monitor?on=1&limit=10`.

## v3.42: Flute, and glide

- Patch **Flute** (Lead, Two oscillators): vibrato that comes in on held notes, breath noise on the filter, tied notes glide.
- **Vinyl Pad** is back, now for the cables of Two oscillators: its slow filter movement is on CV5.
- **Glide** (`include/glide.h`) for MIDI voices on the V/oct jacks: 0 to 2000 ms, between tied notes only or between all
  notes. Module: MIDI and clock > MIDI. Web page: Rack > two sequencers, clock and MIDI.

**v3.42.1:** an envelope can start every new trigger at 0 V ("New trigger: starts at 0", on the web page "from 0"). Vinyl Pad
uses it on CV5: every new key starts with the filter closed, then it opens in 7 seconds.

**v3.43:** save a patch on the module (Menu > Save patch, or hold the encoder on the PATCHES page). Opening a patch goes
straight to CV1. Back on a CV or V/oct page opens its settings, back again returns. New patch "Soft Piano", envelopes with a
natural decay ("Decay curve") and the MIDI sustain pedal (CC 64) for every patch that plays MIDI notes.

**v3.44:** record a MIDI melody into a sequencer (`include/noterec.h`). Menu > Sequencers > Record MIDI opens the Record page: choose the
sequencer, bank, bars, beats per bar and quantize, press Record, it counts one bar and records by itself, then plays it
back. A bank now holds up to 64 steps, with held notes and how hard each was played. When no jack follows the sequencer, it
plays through the MIDI voices, so any MIDI patch plays the recording. New patch "Key Runner"; Soft Piano opens the VCA and
the filter less when played hard.

**v3.44.1:** web page: a sequence longer than 16 steps fits in its block in the patch cables, and steps 17-64 are drawn there,
in the rack and in the patch details. Recording: the first note may be up to an eighth note early and still lands on step 1.

**v3.45:** while you record the screen shows a big dot per beat, the panel LEDs show the beat, and a click comes out of a CV
jack (CV 8 when the patch leaves it free, see Record > Click): patch it to your mixer. New patch "Cello and Bells".

**v3.45.1:** fewer clicks: an envelope's voltage no longer jumps when a harder or softer note comes while the last one still
sounds, and the VCA attacks of the built-in patches are 4 to 6 ms (they were 1 to 3 ms: two or three big steps).

**v3.45.2:** while the Tuner page is open, a Wobble module on that oscillator's V/oct (Vinyl Pad) stops wobbling, so the pitch
stands still while you turn the knob. Notes still come through.

**v3.45.3:** "Cello and Bells" is now two patches, "Cello" and "Bells". Bells uses both oscillators for one bell: the note, and
the metal tone of the strike 17.55 semitones higher (V/oct B plays the note plus 1.46 V).

**v3.45.4:** "Key Runner" plays only while you hold a key (Run input = any MIDI key), always from step 1.

**v3.45.5:** a sequencer with "MIDI any" on Run in follows the keys you really hold: the sustain pedal no longer keeps it going,
and every new key starts it again. `/api/status` shows run_in, keys and pedal under seq.

**v3.45.6:** web page: the "plays" and trigger lists show only what the patch uses. "more..." at the end shows everything, in groups.

**v3.45.7:** one LFO instead of "LFO" and "LFO gated". Trigger None = it always runs, with a trigger it runs while that is high.
Old patches keep their sound: a free LFO gets trigger None when it is loaded.

**v3.46:** a Noise module on a V/oct or CV jack now plays at 20 kHz (sound up to 10 kHz) instead of 1000 values per second.
One CV jack at a time. Into another module it is still a random voltage.

**v3.47:** multi-octave drift test (Menu > Tuning, or the Tools tab of the web page). Every 5 minutes both oscillators play
C4 C2 C3 C4 C5 C6 C7 C4 with raw voltages (C4 = 0 V, SW3 at -5..+5 V), to see if temperature also changes the octave width.
  - Maths and state machine: include/octdrift.h, tested by tools/test_octdrift.cpp. Jacks, schedule and files: src/octdrift.cpp.
  - Every sweep goes to the flash at once (/multi, 83 KB per day). After a power cut or an update the test goes on by itself.
  - `/multioctave.csv` (all measurements) and `/multioctave.csv?summary=1`; `session=` picks a test, `session=all` gives all.
  - relative_error_cents has the C4 of that moment taken off: the line between the first and the last C4 of the sweep.
  - In /log.csv the records during a sweep have flag 128; the drift graph leaves them out.

**v3.47.1:** V/oct set to Drift hold while the drift page held the jacks was not noticed, and calibration then stayed blocked. Tuner,
calibration and piano sweep stay visible during the test. `/api/status` engine.parts = the slowest time of each part of a tick (us).

**v3.47.2:** VCO calibration measures C2..C7 (-2..+3 V) when 0 V = C4. One bad note keeps the rest, and the screen names
the note and the reason. A wave that is too low to measure is no longer called "no signal".

**v3.47.3:** new defaults: calibration Speed slow and Max jitter 10 ct, drift test Settle 2000 ms and "unstable" from 10 ct.

**v3.48:** the multi-octave drift test can also play **all 88 keys** (Notes = all 88 keys). Every 10 minutes one sweep from A0 to C8
(-3.25..+4 V), the next one back down, both oscillators at once, with C4 as a reference at the start, after every 12 keys and at the end.
A sweep takes 3 to 5 minutes. Each note is measured with a tone meter (include/tonemeter.h): it follows the phase of the expected note,
until the result is sure to 0.3 ct, so low notes get more time. Nothing is corrected. The results go to `/multi/<start>.key` on the SD
card (0.7 MB per day), or to the flash without a card. It goes on after a power cut. CSV: `/multioctave.csv?session=..` (add
`&summary=1` for one line per sweep), `session=allkeys` for every 88-key test. Tests with six notes stay readable.

**v3.49:** graphs for the drift tests (web page, Tools > choose a test > Graphs), for six notes and for 88 keys: error per key, octave
and semitone widths, up against down, ct per degree per key, a heatmap of key and temperature, drift over time with and without C4,
C2..C7 against temperature, and a table with numbers per key. The module only sends the measurements
(`/api/octdrift/graph?session=..&from=<sweep>`), the browser does the calculations. Open graphs follow a running test.

**v3.49.1:** the test with 88 keys has its own line, Menu > Tuning > 88-key drift. On the web page the Start button says which test it starts.

**v3.52:** more for the phone app. Rules that go to another patch or sequencer bank by themselves (`include/switcher.h`: source, condition,
only while, target; 8 of them, kept in flash and not in a patch): `GET /api/rules`, `POST /api/rules?i=1..8&v=..`. One place of the patch
bay: `POST /api/setlist/edit?at=..&preset=0|1&name=..` (or `&remove=1`). The tuning tools of the screen as data (`include/toolview.h`):
`POST /api/tool?open=1..5`, `?line=<name>&d=-1|1`, `?close=1`, `GET /api/tool`. The sequencers with their notes: `GET /api/patch?part=seq`.
A MIDI program change or a rule to place n of the patch bay now goes to the real place n when a patch before it was deleted.

**v3.53:** the module is called **The Old Voltage Shack** now. The name is in one file, `include/brand.h`; the screen, the web pages and the
app take it from there. The addresses did not change: `synthpatch.local`, the hotspot `SynthPatch-Setup` and the Bluetooth name. New: a loading
screen (`include/splash.h`) until the module has started, 8 seconds at most, and any button skips it. `/api/status` has `test`: how far the
24-hour test is.

**v3.54:** a new logo in black and white, a shack that is blown apart by lightning, and the name in one font. Both are lines in
`include/logo.h`: the loading screen draws them (`include/splash.h`), and `tools/make_logo.cpp` writes them as SVG paths for the web pages and
the app (`include/logo_svg.h`, run it again after a change). Bluetooth: `GET /api/wifi` and `POST /api/wifi/scan` are allowed now, and a new
network goes over a characteristic of its own that only works after pairing with the six-digit code, so its password is encrypted.

**v3.55:** the name is **The Voltage Shack**. The screen has a light and a dark version (*System > Screen > Colours*, light at first).
Patch cables: MIDI in, the clock, pitch hold and the V/oct note gates are modules like all others, so an empty patch is really empty. New
buttons *Undo* (also Ctrl+Z) and *Clear*, and templates to start from (`include/templates.h`, `GET /api/templates`,
`POST /api/patch/start?t=<name>`). `/api/status` tells how the sequencers walk (`seq.walk`: count, part of the step, ms per step, steps,
direction), so the app can count along by itself between two answers.

**v3.56:** the log for the phone app: `GET /api/log?from=<unix time>` gives one line per minute, at most 6 hours per answer, and the time
where the next question starts (`include/logpart.h`). It is allowed over Bluetooth.

**v3.56.1:** the wave and the envelope on the CV pages are 3 pixels thick instead of 1.

**v3.58:** more than one cable into a trigger input, on the module, the web page and in the app (2.7).

**v3.57:** clips from Ableton Live into the banks and drum patterns, and back as a `.mid` file. Patch cables run behind the modules; point at a
module, a dot or a cable to see only its own cables. *Tidy up* places the modules by itself (short cables, few crossings), and the
browser remembers the layout of every patch.

**v3.59:** thermal A/B validation (Menu > Tuning > Thermal A/B test, or web page Tools > Thermal A/B validation). Every one of the 88
keys is played twice: raw, and then with the voltage the compensation asks for. Both are really measured.
  - Correction = -(error of the key + scale x octaves from C4 x (T - 23.5 C)) / 1200, plus the last raw C4 that was measured *before*
    the note. The table is frozen: the test never changes it. The built-in one is docs/calibration/Scale_AB_20261229.csv (3.59 and 3.60: VCO_thermal_fit_20261228.csv).
  - The corrected jack gets another voltage than the key's own, and there the VCO has a slightly different error. "Calculation" chooses
    the plain formula, "exact" (looks the error up at the voltage that is really sent) or "in turns" (4 sweeps with each).
  - Maths and state machine: include/thermal.h and include/abtest.h (tools/test_thermal.cpp, tools/test_abtest.cpp).
    Table and settings on the module: src/thermalcal.cpp. Jacks, schedule and files: src/octdrift.cpp.
  - CSV: `/multioctave.csv?session=..` (`&summary=1`), `session=allab` for every A/B test. Table: `GET/POST /api/thermal`, `/thermal.csv`.
  - "Correct while playing" uses the same table for normal notes, with interpolation in between. It is off by default.

**v3.59.1:** the screen asked for the size of the flash on every frame, and the file system then counts all its blocks with both cores
standing still. That made the CV engine late (3 to 5 ms per round of 1 ms). The size is now asked once. 32 KB of buffers of the
frequency counter moved to the PSRAM, so WiFi, Bluetooth and samples fit together again.

**v3.60:** 16 modules instead of 8, and 24 cables between them instead of 8. The old number came from the 8 CV jacks: every jack
had its own module. Modules 9 to 16 have no jack of their own, they work inside (or on any CV or V/oct jack you connect them to).
On the web page, on the module and in the app (2.8). Old patches keep working; a patch with more than 8 modules loses the extra
ones on an older firmware. The real limit is time: the module works out all CVs 1000 times a second. The web page (Patch cables)
and the app (Advanced) show how full that is, and warn from 85 %. Over 100 % nothing stops, the CVs move in bigger steps.
To make room, the sample mixer, the LFOs and the envelopes now run from the fast internal memory (`HOT`, Hot.h), and the values
for the screen are copied 250 times a second instead of 1000.

**v3.60.1:** the CV engine again. On the module 3.60 showed a load of 130 %. Three things took time for nothing: the ESP32 has no
hardware for `double`, and more than 20 questions a millisecond to the clock ("where are we in this note?") were worked out that way;
reading the buttons and gates waited 50 times a microsecond or more; and the V/oct jacks took a lock for every number they read.
The answers are the same as before (test_clock.cpp compares them). `/api/status` now also has `engine.avg`, the average time (us) of the
10 parts of a round, and `engine.rate`, rounds per second.

**v3.60.2:** every patch showed about the same load, so it was not the modules. The ESP32-S3 runs its program from the flash through a cache of
16 KB, shared by both processors. One round of the engine touched about 15 KB of program, and in the millisecond between two rounds the
screen, WiFi and samples had pushed it out again. Now (1) a round skips what the patch doesn't use: `plan()` in modengine.cpp works that out when
the settings change; (2) what seldom runs is in functions of its own (`SELDOM`); (3) what is left is small enough for the internal RAM (`HOT`).
To make room there, the modules, the screen's settings and its strip buffer moved to the PSRAM. A random test on the PC (notes, gates, buttons,
patch changes) gave the same voltages as 3.60.1.

**v3.61:** Quick Cal and scale trim (Menu > Tuning > Quick Cal / scale trim, or web page Tools). For when the SCALE screw of an
oscillator was turned after the 88-key table was made.
  - Measure: C4, C2 .. C7, C4, three times, on both oscillators at once, with the correction that is in use (45 seconds). The best
    straight line through what is still wrong gives the new trim. "Use the suggestion" sets it and measures again, so you see what
    it really did. Not a straight line? Then it says that a new 88-key test is needed.
  - The layers: pitch offset, table (88 numbers), thermal scale, scale trim. The imported table never changes. Every table has its own
    trims; a new table starts at 0. By hand: coarse and fine with the encoder, or type a number on the web page. It glides to the jack.
  - Saved 5 seconds after the last change. Undo the last change, reset each part, list of changes in `/thermal_log.csv`,
    `/thermal.csv?baked=1` = the table with the trims worked into it.
  - An A/B test copies table and trims when it begins and never changes them. New CSV columns at the end: the trim and the four layers.
  - Built-in table: Scale_AB_20261229.csv, after the screws were turned.
  - Code: include/quickcal.h (tools/test_quickcal.cpp), thermal::Adjust in include/thermal.h, src/thermalcal.cpp, src/octdrift.cpp.
  - Fixed: a V/oct page on the module that shows one of the modules 9 to 16 read outside its list (since 3.60).

**v3.62:** the first step towards a correction that also knows how an oscillator warms up. Nothing changes in what you play.
  - Warm-up test (Menu > Tuning > Warm-up test, or web page Tools). Arm it, switch the power off, and at the next power on it begins by
    itself, before the WiFi and the clock are there. Rounds of C4, C1 .. C8, C4 on both oscillators, every note raw and compensated, for an hour.
    A round takes about 40 seconds, and two rounds never overlap. `/warmup.csv?session=<number>`: with the time since power on of every note.
  - A restart of the firmware is no power on: an armed test stays armed, and one that runs goes on. A drift test that was running when the power
    went off waits until the warm-up test is finished.
  - How it started: power on or only a restart, how long without power, the temperature then and before. States: UNKNOWN, COLD_START,
    WARM_RESTART, WARMING_UP, STABLE, HEATING, COOLING. Not known stays UNKNOWN. The last temperature is saved every 5 minutes.
  - The temperature of every second goes to the SD card, 0.2 MB per day: `/temperature.csv?session=`, `?boot=` or `?from=&to=` (unix time), `&step=10`.
  - Code: include/warmup.h and include/startup.h (tools/test_warmup.cpp), src/thermstate.cpp, src/octdrift.cpp.

**v3.63:** would it stay in tune when nobody measures while you play? Tools > Model comparison and thermal profiles. Playing itself does not change.
  - It takes the notes of an A/B test or a warm-up test, and calculates what other corrections would have done with them: raw, only the table, the
    current one, one that follows the temperature slowly, the same with the warm-up, **playback** (one C4 at the start, then never a measurement
    again), and playback with a new C4 every 5, 15, 30 or 60 minutes. A model never sees a measurement that came later.
  - Raw and "Current, measured" are real measurements. The current one is also calculated: the difference shows how far the others can be trusted.
  - Per oscillator: RMS, 95 % of the notes, the largest error, and how many notes are within 5 cents. For the whole test, the first 20 minutes,
    after the warm-up, getting warmer, getting colder, and a stable temperature.
  - Thermal profile per oscillator: cents per degree, cents per octave per degree, how slowly it follows the sensor (warmer and colder apart), and
    the warm-up. It learns from up to 8 tests and is checked on another one. Three kinds, from simple to complicated: the simplest one that is
    good enough wins, and one that makes the outliers larger never does. A new profile waits until you choose "Use the new one".
  - Files: `/profile/vco1.prf` (in use), `.bak` (before that), `.new`, on the SD card, with a checksum. A profile belongs to one calibration table,
    scale trim and jack: change one of those and it no longer counts. Turned the SCALE screw without a new table or trim? The module can't
    see that, so learn again. Download and import as text.
  - `/models.csv?session=<number>` (&fresh=1 = with the new profiles) = `thermal_models_<date>.csv`, one line per note per oscillator.
  - When the power came on is known for the warm-up test, and for A/B tests since 3.62 with an SD card. For older ones the first 20 minutes and
    the warm-up are not filled in.
  - Not yet: Relative tuning (keep the tuning you chose yourself), and real delays instead of a slow response (the maths is there, not on the page).
  - Code: include/thermalmodels.h (tools/test_thermalmodels.cpp), src/models.cpp.

**v3.64:** three-point compensation, really measured. Menu > Tuning > Adaptive VCO test, or web page Tools > Adaptive VCO. Playing itself does not change.
  - C4 says how far the oscillator is off. C2 and C6 say what is still wrong with the octaves: scale = (error of C6 - error of C2) / 4, and every
    note gets -scale x octaves from C4 on top of the current correction. The errors are those of the current correction, never of the adaptive
    one, so a new scale takes the place of the old one and nothing adds up. A bad C2 or C6: the last good scale stays, marked `stale_scale`.
    No scale yet: the current correction.
  - One round: C4 C2 C6 C4 C1 C3 C5 C7 C8 C4, about 50 s, one after the other. Every note raw, current and adaptive (the last two in turns
    first). At C4 current and adaptive are the same voltage, so that is measured once. A round uses the scale of the round before it.
    Only C1, C3, C5, C7 and C8 count for the score.
  - More settings: a new scale only every so many minutes, and "bracketed": C4 moves between C2 and C6, that is then taken off. Both scales are
    always in the file (`residual_scale_ct_oct`, `residual_scale_bracketed_ct_oct`), `scale_method` says which one was played.
  - Arm it, switch the power off for a few hours, and it begins by itself at power on. 90 minutes, and then all 88 keys with a scale that stands
    still (6 min). Only one test can be armed: this one or the warm-up test. A restart of the firmware: it goes on.
  - Calculated from the same notes (Tools > Adaptive VCO > Calculate): what if the measuring stops after 0, 5, 10, 15, 30, 45 or 60 minutes, what
    if the scale or C4 is measured only every 2 to 30 minutes. A plan never sees a measurement that came later. After its last measurement it
    adds what changed since: the temperature (with a thermal profile), and for "+ warm-up" what that profile learned about warming up.
    The current and the adaptive correction are calculated too: the difference with the measured ones shows how far to trust the rest.
  - Learning: Model comparison and thermal profiles takes these tests too. A profile now remembers which tests it learned from. It isn't used for
    "+ warm-up" on one of those, and a warm-up learned from a single cold start can't be taken in use: two at least, the check counts.
    Profiles of 3.63 still work.
  - Files: `/multi/<start>.adp`, 2 KB per round. `/adaptive.csv?session=` = `adaptive_warmup_<date>.csv`, `/adaptive_models.csv?session=` =
    `adaptive_models_<date>.csv` (everything that ends in `_sim_ct` is calculated), `/temperature.csv?session=`.
  - Code: include/adaptive.h (tools/test_adaptive.cpp), include/adaptsim.h (tools/test_adaptsim.cpp), src/octdrift.cpp, src/models.cpp.

**v3.65:** simpler. The samples, the sample players and their distortion are gone; the drum sequencer stays and gives gates.
  - Drums: a grid of 8 drums, 16 steps per screen (since 3.67 Menu > Sequencers > Drum grid). Turn = step, push = hit on or off, hold = next
    drum. The CV jack per drum and the recording: the line below it, *Drums: jacks, record*. On the web page: Drum sequencer, a jack under the
    name of each drum, or *Drums 1-8 to CV 1-8*. A drum is a gate, so it can also trigger a module.
  - Live: the page left of CV 1. It shows the 8 CVs, GATE 1-8 and the 8 buttons with what they do, lit while they are on, and in words what the
    last one you pressed did. On the CV pages two rows of small lights show the same.
  - While you play, nothing is written to the flash: writing stops both cores for 20 to 45 ms, which you can hear. The log waits in memory (at most
    an hour) until the outputs are still. Before, it only waited for samples.
  - A patch with samples from an older version still loads; those jacks are silent. The files on the SD card are not touched.
  - Code: `drumJack()` and `upgrade()` in include/patch.h, `music()` in src/voct.cpp, src/noiseout.cpp (the sound of a Noise module).

**v3.66, v3.67:** Back on the home screen shows what the gate and the button of that CV do. On CV 3: GATE 3 and button 3, nothing else. On V/oct: what
that jack plays.
  - Turn = the other one, push = change it. The new function only starts when you push again; back = cancel. A Transpose asks how far next.
    Pressing another panel button that is set to *Select its CV* goes to the page of that CV.
  - The whole panel at once: push on Live, or Menu > Controls > All jacks and buttons.
  - The home screen goes from Live (left) over CV 1-8 and V/oct A and B to the patches (right), and stops at both ends.
  - Recording: Menu > Sequencers > Record MIDI, for the drums *Drums: jacks, record*, or a button with *Record drums*. While something records,
    Back still stops the drums or shows the count.
  - Code: `PanelPage` and `DrumGridPage` in src/ui.cpp.

**v3.68:** the tuner can give a reference voltage. Menu > Tuning > Tuner, or Tools > Tuner on the web page.
  - It starts with only listening: the patch plays on, and nothing is changed or saved.
  - *V/oct* = A, B or A + B: that jack gives exactly 0 V, or a whole number of octaves from it (-3 .. +4 V, at the 0..10 V setting of SW3
    0 .. +4 V). Nothing else reaches it: no patch, MIDI, sequencer, modulation, offset or oscillator correction. The calibration of the
    DAC itself stays. The CV outs are at 0 V meanwhile, because an LFO on an FM input would spoil the reading.
  - It shows the voltage, the expected pitch (the note at 0 V + 12 semitones per volt), the measured pitch and the cents between them.
  - It lets go when you choose Listen, leave the page, close the web page (at the latest after 15 seconds), change SW3, or after an hour.
    Then the patch has its jacks back as they were.
  - A drift test, Quick Cal, warm-up test, calibration or piano sweep goes first: the reference lets go, and is refused as long as that runs.
  - The tuner no longer pauses Drift hold, and leaving it IN TUNE no longer sets the note that is held. To turn the knob without the
    loop pulling against you, use the reference.
  - Code: include/vref.h (the rules, tested by tools/test_vref.cpp), src/vref.cpp (the jacks), `TunerPage` in src/ui.cpp,
    `/api/tuner` in src/webpatch.cpp.

**v3.72:** a seventh kind of warm-up, Equilibrium, and a dark screen during tests (what you play does not change).
  - Equilibrium asks how far the oscillators still have to go, not how cold they were: the last C4 and octaves, minus what those are when
    it is warm. What part of that distance is left after some time is a learned line, one for every moment at which measuring may stop.
    On the five tests of 1 January, each predicted by the other four, measuring for 10 minutes gives 99.9 / 99.6 % of the notes within 5 ct.
  - It knows one tuning. Turn a tuning knob by more than about 10 ct (6 ct from 15 minutes) and it sees that (the octaves don't move, C4
    does), before 10 minutes only from 40 ct. Small turns it can't see: learn again after tuning. It also needs an A/B test, for the ct per degree.
  - Tools > Predict the warm-up has a choice: always one kind, or let it choose per test. The choice now also looks at stopping after
    5 minutes, where the exponential kinds are bad.
  - The jump of about 4 ct after 5 minutes in the recordings is the screen of the module going off. During a drift, A/B, warm-up or
    three-point test it is now dark from the start, and 30 s after you touched something. The CSVs say screen_on for a note measured with light.
  - Warm-up models of v3.71 are refused (they miss these lines): cross-validate once more.
  - v3.72.1: "Also learn from other tests" says which ones are A/B tests.
  - v3.72.2: the cross-validation no longer restarts the module when it saves the models (its stack was too small for
    them). The end of a predictive test had the same risk. `/api/predict` shows the free stack of the last calculation.
  - v3.72.3: **3.72 to 3.72.2 lost audio samples**, so their recordings can't be used. The control task asked about 200
    times a second if the screen was on, and that answer also counted the whole PSRAM with the interrupts blocked. The
    interrupt of the audio input then came too late and one block in six was gone. The CV engine ran at half speed too.
    New: a check of the audio input (include/rxhealth.h): Tools > Oscillator monitor, Menu > System > Info, `/api/capture`.
  - v3.72.4: what the first real predictive test showed.
    - The log went to the flash every minute, also during a test. That stops both cores for some 20 to 60 ms and a few blocks of samples
      got lost. During a test it now waits (the SD card still gets everything). Any lost block now restarts the tone meter, so that note
      is measured again; before, only a pause over 38 ms did. The CSVs say samples_lost for such a note.
    - `/capture.csv` (Tools > Oscillator monitor > Details): every loss with its time, note, sweep and what the module was writing, and
      the totals once a minute during a test. "Never reported" counts blocks of 256 samples = 5.3 ms.
    - An experiment for Adaptive VCO > Third way: measure for 10 minutes, and then one more C4 after 15 or 20 minutes. Only the pitch
      moves with it. It gives no score to the model itself. The prediction, the profiles and what you play are unchanged.
    - predictive_playback_*.csv also has the manual scale trim; adaptive_models_*.csv says which model the test played (profile_id there
      is the older thermal profile, another thing).
    - Code: include/rxhealth.h, src/caplog.cpp, `againS()` in include/adaptive.h.
  - Code: `equilibrium()`, `knob()` and `Anchor::back()` in include/predict.h, `longTest()` in src/octdrift.cpp.

**v3.71:** keeping what was learned about the warm-up, and really playing it (only in a test: what you play does not change).
  - Tools > Thermal profiles, step by step: Create (what must be right, the first tests), Improve (what is still missing), Validate (the
    new profile beside the one in use, and the real test) and Manage (use, go back, name, import, export). A cross-validation now also
    saves a model per oscillator, learned from all its tests. It waits as "new": nothing replaces the one in use by itself.
  - Adaptive VCO > Third way: instead of the adaptive correction it can play a prediction. You choose when measuring stops (after the
    first C2, C4 and C6, or after 5 to 30 minutes). After that the prediction only gets the temperature and the time, and the notes are
    only measured to give it a score. Its CSV is predictive_playback_*.csv, and the model itself is saved inside the test.
  - Confidence (None, Low, Medium, High) only comes from facts: cold starts, short breaks, temperatures, the cross-validation, the test
    that really played it. It goes down outside the temperatures it knows, with another table, trim or jack, or when that test was bad.
  - The correction of a prediction counts with the voltage that is really played. A cold oscillator gets about 200 ct extra, and with
    22 ct per octave of error that alone is almost 4 ct.
  - Learning a thermal profile (v3.63) no longer counts a restart after a few seconds as a cold start.
  - Code: include/warmmodel.h (tested by tools/test_warmmodel.cpp), `Prophet` in include/adaptive.h, `/api/warm`, `/warm.txt`.

**v3.70:** predicting the warm-up, and an honest check of that (calculated only: what you play does not change).
  - An oscillator that was without power is cold inside: too low, and its octaves are too wide. How cold? The first C2, C4 and C6 tell it: the error per
    octave is the thermometer. Not C4 alone, because that also moves with the tuning knob. Nothing about your oscillators is built in, it is all learned.
  - Kinds of warm-up: none, one exponential, two (fast and slow), two that also depend on how cold it was, a learned curve with 15 points, and two with a
    slow reaction to the temperature. The simplest one that is almost as good as the best one wins.
  - *Cross-validate* (Tools > Predict the warm-up): every test is once kept apart. The others choose the kind and teach it, then it predicts the one that it
    never saw, when measuring stops after the first notes, 5, 10, 15, 30, 45, 60 minutes or never. "Current" may use a thermal profile that did see the test, so
    that one can look a bit too good, never the prediction.
  - Choose an A/B test with it: that teaches how the pitch follows the room. During a warm-up the sensor gets warmer too, and then nobody can tell them apart.
    An A/B test with another table is fine for this. After a watchdog restart a test goes on as one start; after a power cut in the middle only the first part counts.
  - The five three-point tests of 1 January and three A/B tests, every test predicted by the others (VCO 1 / VCO 2, notes within 5 ct): only the first three notes 77 / 73 %,
    after 10 minutes 96 / 96 %, after 15 minutes 98 / 99 %, after 30 minutes 100 / 100 %. The correction of now, frozen after 10 minutes: 36 / 36 %.
  - Code: include/predict.h (tested by tools/test_predict.cpp), `doCross` in src/models.cpp, `/api/predict`, `/predict.csv`. tools/crossval.cpp does the same on the PC
    with the files you downloaded.

**v3.69:** no more restarts while it calculates, and a better idea of how long the power was off.
  - The restart of 1 January: the watchdog stopped the *models* task, which calculates on core 0 next to the WiFi. Most likely cause: while it read a long drift
    test it only used `yield()`. That never lets the idle task run, and without that one for 5 seconds the watchdog restarts the module. Now
    it really rests after every 10 ms of work, also while it reads, and it reads only as much as it needs. The watchdog itself is unchanged.
  - Calculating and measuring no longer go together: *Calculate* and *Learn* are refused while a test runs, and a test that begins stops them.
  - `/api/boots`: the last 24 to 48 starts with their reason, how long the run before it lasted, what it was calculating, and after a crash
    the task and the addresses (include/bootlog.h). `/api/crash` no longer shows pauses of 4294967295 ms: two beats within one millisecond
    were subtracted the wrong way round.
  - Time without power: the last second on the SD card now counts too, so the estimate is at most a minute wide instead of five. The page shows
    it with its limits. *Prepare for shutdown* (Menu > System > Shutdown, or the Adaptive VCO card) saves everything at once and then writes
    nothing for 30 seconds. And for a test that is done already you can fill in the real time; the measurements and the CSV do not change.
  - After a restart of the firmware (also by the watchdog) the temperature of the power on is still known, and it never counts as a cold start.
  - Code: `rest()` in src/models.cpp, `breathe()` in include/voct.h, src/thermstate.cpp, include/startup.h.
