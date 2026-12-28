# Tour of the code

Where to find what, and in which order to read it. The files themselves start with a comment that explains their idea.

There are three programs:

| Program | Language | Runs on |
|---|---|---|
| [`firmware/driftlog`](../firmware/driftlog) | C++17, Arduino and FreeRTOS | The module |
| [`firmware/synthpatch`](../firmware/synthpatch) | C++17, nothing else | Used by driftlog, and on a PC to test it |
| [`backend`](../backend) | Python and one web page | A PC or Raspberry Pi |

## The firmware in one picture

An ESP32-S3 has two cores. FreeRTOS divides the work into tasks, and the one with the highest priority goes first.

```mermaid
flowchart TB
  subgraph C0["Core 0"]
    F["freq, priority 5<br>takes in sound at 48 kHz, works out the pitch"]
    S["synth, priority 19<br>sends samples to the DAC, only when there are any"]
    U["ui, priority 2<br>screen, encoder, buttons"]
  end
  subgraph C1["Core 1"]
    M["mod, priority 4<br>1000 times a second: LFOs, envelopes, MIDI, sequencers"]
    C["control, priority 3<br>pitch correction, sensor, log, drift test"]
    L["loop, priority 1<br>WiFi, web page, updates"]
  end
  F -- pitch --> C
  C -- pitch voltage --> D["DACs"]
  M -- voltages --> D
  U -- settings --> M
  L -- settings --> U
```

The order matters: a slow web page may never make the sound stop, so the web page has the lowest priority. That also explains a lot of the code: the big jobs of the web page are cut into small pieces.

## From sound to correction

This is the heart of the project. Read these in order.

1. **`freq.cpp`** takes blocks of audio, removes the DC part, filters above 6 kHz and looks for upward zero crossings. Between two samples it draws a straight line to find the exact moment. Periods that differ too much from the middle one are thrown away.
2. **`main.cpp`**, `controlTask()`, gets a new pitch every second and hands it to the right oscillator. It also reads the sensor and writes the log.
3. **`tuner.cpp`** has a class `Tuner`, one object per oscillator. `update()` decides if the pitch stands still, then moves the correction a little: at most 1 cent per second, so you never hear it.
4. **`voct.cpp`** and **`voctcode.h`** turn volts into the number for the DAC and send it. They notice when a voltage doesn't fit in the range.
5. **`datalog.cpp`** keeps a record of 32 bytes per 15 seconds, one file per day, and removes the oldest day when the flash is full.

## Making voltages

- **`modengine.cpp`** runs every millisecond. It reads the clock, the MIDI notes and the sequencers, works out the value of each output and sends it.
- **`Lfo` and `Envelope`** come from `firmware/synthpatch/lib/engine`. Both inherit from `Modulator`, so what they share is written once.
- **Small modules, one file each:** `sequencer.h`, `drumseq.h`, `voices.h` (MIDI notes to 1, 2 or 4 voices), `noterec.h` (recording what you play), `rhythm.h` (logic and Euclidean rhythms), `scale.h`, `noise.h`, `wobble.h`, `glide.h`, `tempoclock.h`.
- **Samples:** `sampler.cpp` reads WAV files from the SD card, `samplemix.h` mixes them, `dacstream.h` builds the stream for the DAC.

## Settings and patches

- **`patch.h`** has every setting in one struct, `Settings`. That struct is saved as one block, so new settings only go at the end.
- **`patchio.h`** gives every setting a name, like `out3.rate`. The web page, the patch files and the built-in patches in `presets.h` all use those names.
- **`storage.cpp`** puts patch files on the SD card, or in the flash when there is no card.

## The screen

- **`st7789.cpp`** talks to the display. **`canvas.cpp`** draws in memory first, so only the parts that changed are sent.
- **`ui.cpp`** has all the pages. Each page is a class that inherits from `Page`, with its own `draw()` and its own reaction to the encoder. The menu is a stack: open a page and it goes on top, press back and it goes off.
- **`ui_task.cpp`** reads the buttons, calls the page and saves the settings.

## The network

- **`wifinet.cpp`** remembers 8 networks, picks the strongest, and opens its own hotspot when none is there.
- **`web.cpp`** has the main page, the log and `/api/status`. **`webpatch.cpp`** and **`patchpage.h`** have the patch page.
- **`webupdate.h`** and ArduinoOTA install new firmware. Holding the encoder at power-on starts a rescue mode that does nothing else.

The addresses you need most:

| Address | Gives |
|---|---|
| `GET /api/status` | Everything about this moment, as JSON |
| `GET /log.csv?from=..&to=..` | The log between two times |
| `POST /api/set?ch=0&mode=hold` | Changes the correction of an oscillator |
| `POST /api/run?on=1` | Starts the sequencers |
| `GET /multioctave.csv?session=all` | The results of the drift tests |

**Bluetooth.** `blelink.cpp` receives a line like `7 GET /api/status` from the phone app, checks the code and the list of allowed addresses, and asks the module's own web server on `127.0.0.1`. So every button exists once. `bleproto.h` holds the rules, without Arduino code. Bluetooth is off until you switch it on, because it takes memory and makes WiFi slower. If the module crashes in the first 20 seconds with it on, it stays off at the next start.

## Measuring oscillators

| File | What it does |
|---|---|
| `vcocal.h` | Helps you turn the trimmers of an oscillator |
| `vcosweep.h`, `vcotable.h` | Measures every piano key and makes a correction table |
| `octdrift.h`, `keydrift.h`, `octdrift.cpp` | Repeats a test of 6 or 88 notes for days |
| `tonemeter.h` | Measures one known note very precisely, also a low one |
| `oscmon.h` | Listens along and warns, without changing anything |

## When something goes wrong

- **`crash.h`** reads the report the ESP32 leaves in its flash after a crash. See it at `/api/crash`.
- **`stall.h`** remembers every long pause and what the module was doing.
- **`psram_alloc.h`** moves big things to the extra memory. The internal memory is small, and WiFi stops when it runs out.

## The backend

`collector.py` asks the module for new data, `db.py` stores it, `main.py` answers the browser and `users.py` checks who you are. See [backend/README.md](../backend/README.md).

## The phone app

[`app/`](../app) is Qt: C++ for Bluetooth, WiFi and the questions, QML for the pages. `Module` has one function per button, and doesn't know whether a real or a pretend module is on the other side (`Link`, with `BleLink`, `WifiLink` and `DemoLink`). `rig.cpp` turns the patch into tiles you can tap, `rig_seq.cpp` does that for the sequencer and `rig_curve.cpp` draws the voltages. It includes `patch.h` and `patchio.h` of the firmware, so both sides always use the same names and limits.

## Tests

The files with only calculations have no Arduino code in them. That makes it possible to test them on a PC, without a module:

```
sh firmware/driftlog/tools/run_tests.sh
python -m unittest discover -s backend/tests
```

GitHub runs both at every push, and also builds the firmware.

## If you only read five files

1. `firmware/synthpatch/lib/engine/Lfo.cpp`: small, and shows classes and inheritance.
2. `firmware/driftlog/src/tuner.cpp`: the control loop.
3. `firmware/driftlog/src/freq.cpp`: from sound to a number.
4. `firmware/driftlog/src/main.cpp`: how it all starts, and who does what.
5. `backend/app/collector.py`: the way to the server.
