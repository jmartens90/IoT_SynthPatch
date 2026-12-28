# The Old Voltage Shack (IoT SynthPatch)

A Eurorack module that measures how the oscillators next to it drift with the temperature, keeps them in tune, and makes the control voltages for the rest of the rack. Built around an ESP32-S3 on my own boards.

- **Measures** the pitch of two oscillators, the temperature and the humidity.
- **Corrects** the pitch through the V/oct outputs, but only when nobody is playing.
- **Remembers** a record every 15 seconds: about two weeks on the module, and everything in the backend.
- **Plays** LFOs, envelopes, MIDI, sequencers and drum samples on 8 CV and 2 V/oct outputs.
- **Shows** it all on its own screen, its own web page, and a dashboard with graphs and alarms.

![Which part is on which pin](docs/img/wiring.svg)

## Where to find what

| Folder | What is in it |
|---|---|
| [`firmware/driftlog`](firmware/driftlog) | The firmware of the module |
| [`firmware/synthpatch`](firmware/synthpatch) | The LFO and envelope classes it uses, with a PC demo |
| [`firmware/bringup`](firmware/bringup) | Test program for a board you just built |
| [`app`](app) | Phone app over Bluetooth or WiFi (Qt) |
| [`backend`](backend) | Database, dashboard and login, in Docker |
| [`hardware`](hardware) | Schematics and boards (Altium), front panel (KiCad and OpenSCAD) |
| [`docs`](docs) | [The project: problem, design, choices](docs/project.md) · [Tour of the code](docs/code-tour.md) · [Testing a new board](docs/bringup-test-plan.md) |

## Installing

### 1. The module

1. New board? Go through the [test plan](docs/bringup-test-plan.md) first.
2. Install [PlatformIO](https://platformio.org/), and clone this repository.
3. Copy `firmware/driftlog/include/secrets.example.h` to `secrets.h` in the same folder, and fill in your WiFi and a password for updates.
4. The first time, over USB:

   ```
   pio run -d firmware/driftlog -e usb -t upload
   ```
   After that it goes over WiFi with `-e ota`. Put the address of your module and PC in `platformio.ini`, or upload `firmware.bin` on the page `/update`.
5. The address of the module is on its screen, under Menu > System. Open it in a browser.

No known WiFi around? The module opens its own network, `SynthPatch-Setup`, where you can pick one.

### 2. The cables

| From | To |
|---|---|
| Oscillator 1, audio out | IN L (J26) |
| V/oct, left jack (J22) | Oscillator 1, V/oct in |
| Oscillator 2, audio out | IN R (J28) |
| V/oct, right jack (J23) | Oscillator 2, V/oct in |

Use the square output for measuring, it gives the steadiest reading. Set switch SW3 to -5..+5 V, and the same in Menu > Tuning > V/oct setup.

### 3. The backend

```
cd backend
copy .env.example .env
docker compose up -d --build
```

Fill in `.env` before the last line. All the steps, also without Docker, are in the [backend README](backend/README.md).

### 4. The phone app

Switch Bluetooth on in the module (*Menu > System > Bluetooth*) and build the app with Qt Creator: [app/README.md](app/README.md).

## The hardware

| What | Part |
|---|---|
| Processor | ESP32-S3-WROOM-1-N16R2 |
| Temperature and humidity | SHT45 |
| Audio in, 2x | PCM1808, 24 bit, 48 kHz |
| V/oct out, 2x | DAC8562, 16 bit |
| CV out, 8x | 2x DAC124S085, 12 bit |
| Gates in, 8x, and 10 buttons | 3x 74HC165 |
| MIDI in | HCPL-0700 |
| Screen and SD card | DFR0664, 2.0" |

Two boards on top of each other: the ESP32 and power on one, the op-amps and jacks on the other. The full schematics are in [`hardware`](hardware).

## Tests

GitHub builds the firmware and the backend at every push and runs their tests. On your own PC:

```
sh firmware/driftlog/tools/run_tests.sh
python -m unittest discover -s backend/tests
```
