# The Voltage Shack, the app

The module on your phone, over Bluetooth or over WiFi. The button at the top right shows which one it is, and changes it.

| | Bluetooth | WiFi |
|---|---|---|
| Needs | Bluetooth on in the module, and its six-digit code | Phone and module on the same network |
| Speed | Slower | Faster |

| Page | What it does |
|---|---|
| Patches | Load a saved or a built-in patch |
| Patch bay | The patches you want at hand, in your order, and the rules that go to another one by themselves |
| Build | Drag modules onto the board and connect them with cables. Then save it as a patch in the module |
| Sequencer | The notes of both step sequencers, 8 banks each. Tap a step to change it, or open the bank as a piano roll |
| Tune | Both oscillators, VCO calibration, piano sweep, monitor, the two 24-hour tests, and how far a running test is (firmware 3.53) |

| History | Drift of both oscillators, temperature and humidity over an hour, a day, a week or everything. Hold your finger on a graph to read a moment |

"Keep this pitch" works when that V/oct jack is set to Drift hold. While a patch plays the jack from MIDI or a sequencer, that decides the pitch.

## Build a patch

The jacks are along the edges, as on the panel, and the middle starts empty (firmware 3.55 for the templates and *Clear*):

- **Add**: drag a module from the list onto the board, or tap it.
- **Connect**: drag from the dot under a module to another module or a jack. Or tap the dot, and then where the cable goes.
- **Change**: tap a module for the few settings you use most, or a cable to pull it out. Drag a module to move it; the phone remembers where it was.
- **Undo** goes back up to 50 steps, **Clear** empties the board, **Templates** gives a ready start such as a MIDI voice.
- **Advanced** shows more modules, the buttons of the panel, and the lists below with every setting there is.
- With *Advanced* on, a module also has **Inputs and outputs**: one line per cable, and there you choose what it does. A gate into the sequencer can be Run, Reset, Reverse, Next bank or Previous bank; the sequencer gives its Gate or its Pitch to a jack. Without it the app picks the usual thing (`src/rig_ports.cpp`).

Which cable does what is in `src/rig_board.cpp`: the module only has settings, that file reads them as cables and back.

In the lists everything is a tile: tap it to open it, *Back* goes one step up. Nothing scrolls.

- **Jacks**: what the ten outputs give. Tap *CV 3*, choose *Envelope*, and its trigger, attack, decay and so on appear as tiles.
  - The voltage is drawn at the top. Tap a part of the drawing (the attack, the decay) to change it. The drawing comes from the settings and its time isn't to scale; the small mark at the left is the real voltage of now.
  - *Add a cable* lets something else move a setting: the mod wheel, a gate, another jack, or a new LFO. That new one shows up as an *Extra* tile after CV 8.
- **Gates** and **Buttons**: their function, and *Starts*: which envelopes and other functions they start.
- **Settings**: tempo, clock, key and scale, MIDI, glide.

You hear every change right away. *Save* writes it as a patch in the module, so it is also in the patch bank on its screen and on the web page. The least common settings are on the web page.

## Sounds

Add *Samples* to the board (*Advanced* shows it in the list), tap it, and then *Sounds*: eight places, each with a sound of the SD card, what starts it and where it plays. *Play* lets you hear it.

*Add from phone* takes a sound file of the phone: WAV, or anything else the phone can play itself, such as a voice memo or an mp3. The app makes it mono, 20 kHz and at most 4 seconds, cuts the silence at the start and makes a quiet one louder. It goes to the card over WiFi, also when the app is connected over Bluetooth, so the phone and the module have to be on the same network for that.

## The log on the phone

The app copies the log of the module into a database of its own (`src/History.cpp`, SQLite), one line per minute. The module keeps about two weeks itself, so the phone doesn't have to stay connected: when you open the app, it asks for everything it doesn't have yet (`GET /api/log?from=`, firmware 3.56). What is copied stays on the phone, and the graphs also work when the module is off. If you remove the app, its database goes too.

## Switch patches and banks by itself

*Patch bay > Switch by itself > Add a rule*, or for the sequencer *Sequencer > Settings > Add a rule*. A rule has:

- **When**: a gate, a button, a MIDI key or control, the clock, or the voltage of a CV output
- **What it does**: goes on, goes off, twice quickly, is held, or every so many times
- **Only while** something else is on (or always)
- **Go to**: the next or previous one, or a fixed place in the patch bay / a fixed bank

So "Downbeat, every 8 times, next bank" walks through the banks every 8 bars. There are 8 rules. They are kept in the module, not in a patch, because a rule must still work after it loaded another patch.

## Try it without the module

On a PC: `SynthPatchApp --demo`, code `123456`. In Qt Creator, put `--demo` in *Projects > Run > Command line arguments*. `--page 1` starts on another page, `--size 360x640` tries a small phone, `--dark` the dark colours.

## Put it on an Android phone

GitHub makes the app at every change: *Actions > app*, open the newest run and download *SynthPatch-apk* at the bottom. It has a different test key than an app you built yourself, so remove that one from the phone first.

Or build it yourself:

1. Install Qt 6.5 or newer with the Qt Online Installer. Tick *Android*, *Qt Connectivity* (that is Bluetooth) and *Qt Multimedia* (to read sound files).
2. Qt Creator: *Preferences > SDKs > Android*, and let it install what it asks for.
3. Phone: switch on *Developer options > USB debugging* and connect it to the PC.
4. Open `app/CMakeLists.txt`, pick the kit *Android Qt 6.x arm64-v8a* and your phone, and press Run.
5. Allow *Nearby devices* when the app asks. On Android 11 and older it is *Location*.

It uses the same package name as the app of the old prototype, so it replaces that one.

## Connect

Over **Bluetooth**:

1. Module (firmware 3.52 or newer; with 3.51 the rules, the changes to the patch bay and the tuning tools are missing): *Menu > System > Bluetooth*, choose On, then *Restart to use it*.
2. Open the app. It finds the module by itself.
3. Type the six digits from that same page on the module. The app remembers them.

Over **WiFi**: choose *WiFi*. The app looks for `synthpatch.local` by itself. If your router blocks that, type the address of the module (*Menu > System > WiFi* on its screen). There is no code: just like on the web page, everybody on your network can use it.

## Put the module on your network

Tap the button at the top right, choose a network, and type its password (firmware 3.54). This also works over Bluetooth, so you don't need the hotspot of the module. The first time the phone then asks to pair: type the six digits of the module. The module keeps up to 8 networks and takes the strongest one it finds.

## How it works

```
 qml/*.qml      what you see and touch
     |  synth.run(true)
 Module         one function per button, one question at a time
     |  \__ History  the log, in a database on the phone
     |  \__ Rig  the patch as tiles, with the names, limits and rules of the firmware's own patch.h
     |  12 POST /api/run?on=1
 Connection     Bluetooth or WiFi?
     |  \__ WifiLink   the question as a web request, straight to the web server of the module
 BleLink        Bluetooth: find, connect, send, receive     (DemoLink: a pretend module)
     |
 blelink.cpp    in the module: checks the code, asks the module's own web server
```

The questions are addresses of the module's web page, so a button does the same in both places. `firmware/driftlog/include/bleproto.h` describes the messages and lists the few addresses that are allowed. That connection isn't encrypted, so erasing and updating are not possible over it. The password of a WiFi network goes over a second, encrypted way that only opens after pairing. After five wrong codes the module waits a minute.

## Tests

```
cmake -S app -B build
cmake --build build
ctest --test-dir build
```

`test_answers` checks the app's reader against the module's `bleproto.h`. `test_module` presses the buttons on the pretend module, sends it a sound and copies its log. `test_wifi` does the same over WiFi, with a small web server that plays the module. `test_rig` opens every tile of every built-in patch and taps around at random; the module must always end up with what the app shows.

`tests/phone/reopen.sh` leaves the app and opens it again on a virtual phone, in the ways Android can treat an app you left: keep it, throw its screen away, or throw all of it away. GitHub runs it with every change and keeps the pictures ("phone-pictures").

Leaving the app once gave an empty white screen after coming back (until 2.8). Qt starts only once per process, and Android can keep the process while the screen is gone. `android/src/be/jokke/synthpatch/ShackActivity.java` sees that and starts the app again. The back button now puts the app in the background instead of closing it.
