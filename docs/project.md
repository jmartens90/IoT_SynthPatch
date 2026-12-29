# The project: problem, design and choices

## Problem

Analog oscillators in a modular synthesizer drift out of tune when the temperature changes. You only notice when it already sounds wrong, and you can't see how far off you are or why. The settings that shape a sound also live in knob positions: you can't save them, look at them or change them from somewhere else.

**SynthPatch** is a Eurorack module that measures its own rack. It listens to two oscillators, compares their pitch with the temperature, and corrects them. It keeps every measurement, so you can see what an oscillator did last night. The same module makes the control voltages for the rest of the rack, which you set on the module or from a web page.

**For whom:** people who play a modular synthesizer live or in a studio, and builders who want to know how stable their oscillator really is.

## Block diagram

```mermaid
flowchart LR
  subgraph Rack["Eurorack"]
    VCO["2 oscillators"]
    subgraph Module["SynthPatch module, ESP32-S3"]
      SHT["SHT45<br>temperature, humidity"] -- I2C --> P["Measure, compare,<br>correct, log"]
      ADC["PCM1808<br>audio in"] -- I2S --> P
      P -- SPI --> DAC["DAC8562<br>pitch voltage"]
      P --> LOG[("Flash and SD<br>about 2 weeks")]
      P --> TFT["Screen, encoder"]
    end
    VCO -- sound --> ADC
    DAC -- "correction in volts" --> VCO
  end
  subgraph Server["PC or Raspberry Pi, Docker"]
    COL["Collector"] --> DB[("SQLite")]
    DB --> WEB["Dashboard, alarms, login"]
    WEB --> TLS["Caddy, HTTPS"]
  end
  P -- "HTTP: log, status" --> COL
  WEB -- "HTTP: commands" --> P
  TLS --> B["Browser"]
  P -- "HTTP: own web page" --> B
  subgraph Phone["Phone app, Qt"]
    APP["History, patches"] --- DB2[("SQLite")]
  end
  P -- "Bluetooth or HTTP: log" --> APP
  APP -- commands --> P
```

The control loop is completely inside the module: sound in, count the frequency, work out the error, change the voltage that goes back to the oscillator. It goes on without WiFi.

HTTP is only there to look and to operate: the server collects the log, shows it and warns, and sends commands and files to the module. If the server or the network is off, the oscillators stay in tune.

## What happens to a measurement

1. The oscillator goes into the audio converter, 48,000 samples per second.
2. The ESP32 finds the moments where the wave crosses zero, works out the time between them, and throws away periods that don't fit the others (`freq.cpp`).
3. The error is calculated in cents: 1200 · log2(measured / wanted). 100 cents is one semitone.
4. If the pitch stood still for 5 seconds, the difference is drift and gets corrected. If it moved, somebody is playing and nothing is corrected (`tuner.cpp`).
5. Every 15 seconds one record goes into the log, with the temperature and humidity (`datalog.cpp`).
6. The server fetches the new records every minute and puts them in the database (`backend/app/collector.py`).
7. The dashboard draws them, works out the cents per degree and warns when something passes a limit.

The phone app does step 6 and 7 too, without a server: it copies the log into a database of its own whenever it is connected, and draws the graphs from there (`app/src/History.cpp`).

## Choices, and why

| Choice | Why | What we didn't take |
|---|---|---|
| ESP32-S3 N16R2 | WiFi, I2S for audio, and two cores, so measuring doesn't have to wait for the web page. The R2 version leaves pins 35 to 37 free, which the audio converter needs | R8 version: uses those pins itself |
| SHT45 | Digital, ±0.1 °C, with a checksum in every answer | An NTC resistor: needs calibrating |
| PCM1808 | Samples the sound itself, so the pitch can be measured to a fraction of a cent | Counting pulses on a pin: only works with a square wave |
| DAC8562, 16 bit | One step is 0.18 cent, too small to hear | 12 bit: 2.9 cents per step over the same 10 V |
| HTTP | The module has a web server anyway. One module and one collector don't need a broker, and with HTTP the collector can ask for older data after a gap | MQTT: was in the first plan. Better with many sensors or with messages that must arrive at once |
| Bluetooth for the phone app | Works without a network, straight from phone to module. It asks the same addresses as the web page, so there is no second set of commands | A separate set of Bluetooth commands: everything would exist twice |
| Log on the module | It keeps measuring when the network or the server is off | Sending only: every interruption would be a hole |
| SQLite | One file, built into Python, one program that writes | PostgreSQL: a second server for one row per 15 seconds |
| Docker Compose | Same result on every PC, starts by itself | Installing everything by hand |
| Caddy | HTTPS in four lines of settings | Making and renewing certificates by hand |
| Own PCB in two boards | The analog part stays away from the switching power supply and the ESP32 | One board: noise in the pitch voltage |

## What we learned from the measurements

These come from the module's own recordings, in December 2026.

- Both oscillators drift the same way. Over 35 hours without correction they moved 28.9 and 27.1 cents, following the temperature (correlation 0.98 and 0.97).
- One correction for all notes isn't enough. In a test of 33 hours a low C moved about 20 cents per degree and a high C only 1 to 2. When it gets warmer the octaves themselves get narrower, by 3.9 and 3.8 cents per degree.
- In the outermost bit of its range, at +5 V, the output was 12 to 15 cents flat. That's why the reference note C4 now sits at 0 V, in the middle.
- A square wave measures much steadier than a triangle or saw.

## How each requirement is met

| Requirement | Where | Show it like this |
|---|---|---|
| Problem and design | This page | Walk through the block diagram |
| Sensor and hardware | SHT45 in °C and %, oscillators in Hz | Finger on the sensor, the value rises. Tune to 261.63 Hz next to a tuner |
| Edge device | `firmware/driftlog` | Play a note: the module says "moving" and doesn't correct |
| Communication | HTTP, `web.cpp` and `collector.py` | `/api/status` in the browser |
| Backend and storage | `backend/`, and `app/src/History.cpp` on the phone | Restart it: all the history is still there. Or the app: switch the module off, the graphs still work |
| Dashboard | `backend/app/static` and the page of the module | Live values and graphs |
| Action | Pitch correction, commands, alarms | Press "Keep in tune" and hear the pitch return |
| Full integration | All of the above | One take: warm the oscillator, graph moves, correction follows |
| Code and documentation | This repository | [README](../README.md), [wiring](img/wiring.svg) |

### Extras

| Extra | Where | Show it like this |
|---|---|---|
| Several kinds of sensors | Temperature, humidity, frequency | Dashboard tiles |
| Two-way communication | Log to the server, commands back | Start the sequencer from the dashboard |
| Closed control loop | `tuner.cpp` | Turn the tuning knob of the oscillator a little: it comes back |
| Buffering while offline | Log on the module, `sync_log()` | Stop the backend for ten minutes, start it: no hole in the graph |
| Recovering by itself | Collector, WiFi of the module | Switch the WiFi off and on |
| HTTPS | Caddy | The padlock, and `http://` that turns into `https://` |
| Safe access from outside | Tailscale, a private network between your own devices. No open port in the router ([steps](../backend/README.md#from-outside-your-home)) | Phone on 4G/5G, WiFi visibly off: the dashboard opens |
| Users with roles | `users.py` | Log in as `viewer`: no buttons |
| Firmware updates over WiFi | `-e ota` and `/update` | Flash it during the demo |
| Logging and monitoring | "What happened", `/api/crash` | Show the list after the WiFi test |
| Docker | `docker-compose.yml` | `docker compose ps` |
| Starts by itself | `restart: unless-stopped` | Restart the PC |
| Dashboard with trends and limits | Range, oscillator, alarm limits | Set the limit below the temperature: alarm |
| Data analysis | Cents per degree, 88-key test, and a correction for temperature that is measured again (A/B test) | The graph "Raw and corrected" |
| Own PCB | `hardware/` | The boards |
| CI | `.github/workflows` | The green check on GitHub |
| Historical values | Dashboard, module, app | Last 7 days |
| Several protocols | HTTP and Bluetooth (`blelink.cpp`, `app/`), MIDI in | Phone in flight mode with Bluetooth on: the app still works |

### On another network

For a demo away from home, the PC and the module both join the hotspot of a phone (2.4 GHz). Add it to the module beforehand, in the app. The module then has another address: read it at *Menu > System > WiFi*, put it in `MODULE_URL` in `backend/.env`, and run `docker compose up -d`. The Tailscale address stays the same.

An extra only counts when it's shown in the demo, so film each of these as soon as it works.
