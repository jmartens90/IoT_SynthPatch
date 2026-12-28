# SynthPatch app

The module on your phone, over Bluetooth. No WiFi needed.

| Page | What it does |
|---|---|
| Patches | Load a saved or a built-in patch |
| Build | Tap a jack, a module, a gate or a button and choose what it does. Then save it as a patch in the module |
| Play | Start and stop, tempo, key and scale, MIDI channel, glide, the direction of the sequence |
| Tune | Note, frequency and cents of both oscillators. "Keep this pitch" makes the pitch of now the target and holds it |
| Climate | Temperature and humidity, with a graph of the last 10 minutes |

"Keep this pitch" works when that V/oct jack is set to Drift hold. While a patch plays the jack from MIDI or a sequencer, that decides the pitch.

## Build a patch

Everything is a tile: tap it to open it, *Back* goes one step up. Nothing has to be dragged and nothing scrolls.

- **Jacks**: what the ten outputs give. Tap *CV 3*, choose *Envelope*, and its trigger, attack, decay and so on appear as tiles.
- **Modules**: the eight blocks behind the jacks. *Goes to* chooses the jacks it plays, *Add a cable* lets something else move one of its knobs (the mod wheel, another module, a gate).
- **Gates** and **Buttons**: their function, and *Starts*: which envelopes and other modules they start.

You hear every change right away. *Save* writes it as a patch in the module, so it is also in the patch bank on its screen and on the web page. Drum samples, the notes of the sequencers and the less common settings are on the web page.

## Try it without the module

On a PC: `SynthPatchApp --demo`, code `123456`. In Qt Creator, put `--demo` in *Projects > Run > Command line arguments*. `--page 1` starts on another page, `--size 360x640` tries a small phone, `--dark` the dark colours.

## Put it on an Android phone

GitHub makes the app at every change: *Actions > app*, open the newest run and download *SynthPatch-apk* at the bottom. It has a different test key than an app you built yourself, so remove that one from the phone first.

Or build it yourself:

1. Install Qt 6.5 or newer with the Qt Online Installer. Tick *Android* and *Qt Connectivity* (that is Bluetooth).
2. Qt Creator: *Preferences > SDKs > Android*, and let it install what it asks for.
3. Phone: switch on *Developer options > USB debugging* and connect it to the PC.
4. Open `app/CMakeLists.txt`, pick the kit *Android Qt 6.x arm64-v8a* and your phone, and press Run.
5. Allow *Nearby devices* when the app asks. On Android 11 and older it is *Location*.

It uses the same package name as the app of the old prototype, so it replaces that one.

## Connect

1. Module (firmware 3.51 or newer): *Menu > System > Bluetooth*, choose On, then *Restart to use it*.
2. Open the app. It finds the module by itself.
3. Type the six digits from that same page on the module. The app remembers them.

## How it works

```
 qml/*.qml      what you see and touch
     |  synth.run(true)
 Module         one function per button, one question at a time
     |  \__ Rig  the patch as tiles, with the names, limits and rules of the firmware's own patch.h
     |  12 POST /api/run?on=1
 BleLink        Bluetooth: find, connect, send, receive     (DemoLink: a pretend module)
     |
 blelink.cpp    in the module: checks the code, asks the module's own web server
```

The questions are addresses of the module's web page, so a button does the same in both places. `firmware/driftlog/include/bleproto.h` describes the messages and lists the few addresses that are allowed. The connection isn't encrypted, so nothing about WiFi passwords, erasing or updating goes over it. After five wrong codes the module waits a minute.

## Tests

```
cmake -S app -B build
cmake --build build
ctest --test-dir build
```

`test_answers` checks the app's reader against the module's `bleproto.h`. `test_module` presses the buttons on the pretend module. `test_rig` opens every tile of every built-in patch and taps around at random; the module must always end up with what the app shows.
