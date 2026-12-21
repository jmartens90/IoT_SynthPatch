# driftlog: two-week oscillator stability test

Counts the frequency of two oscillators (one per audio input), keeps each on pitch with a
correction voltage on its own V/oct output, and logs both plus temperature and humidity
every 15 s. Web page with live values, graphs and a CSV download button.

## Patch

| From | To |
|---|---|
| oscillator 1 audio out (sine/triangle is best, saw/square work) | **J26** (audio in L) |
| **J23** (V/oct A) | oscillator 1 V/oct (pitch) input |
| oscillator 2 audio out | **J28** (audio in R) |
| **J22** (V/oct B) | oscillator 2 V/oct (pitch) input |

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
8 correction clamped, 16 first row after boot, 32 out of range.

- `correction_cents` with the opposite sign is the oscillator's drift (in Hold).
- `error_cents` is what is left after correction (in Free: the drift itself).
- `jitter_cents` is the spread of the 1 s readings in that row.
- `out_of_range` = error over 300 cents, the loop pauses (you retuned or repatched).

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

Per oscillator (ch 0 = J26 -> J23, ch 1 = J28 -> J22): `hold <ch>, free <ch>, lock <ch>,
resetcorr <ch>, target <ch> <Hz>, base <ch> <V>, gain <ch> <0..1>, maxcorr <ch> <V>`.
Global: `status, bipolar 0|1, fegain <1|0.27>, flush, days, reboot`.

## How it works

- `freq.cpp`: I2S at 48 kHz, both channels, DC blocker, rising zero crossings with hysteresis and
  sub-sample interpolation, counted over 1 s gates with no gaps between gates.
  The time reference is the ESP's crystal (+-10..20 ppm = about 0.03 cent).
- `tuner.cpp`: class `Tuner`, one object per oscillator, integral controller, `correction -= gain * error / 1200` once a second
  (1 V = 1200 cents). Gain 0.3 settles in ~10 s and is stable even if the oscillator's
  V/oct scaling is far off.
- `datalog.cpp`: 32-byte records, RAM buffer of 4, per-day files.
- `web.cpp`: page + REST API (`/api/status`, `/api/live`, `/api/hist`, `/log.csv`, `/api/set`).
- `main.cpp`: a control task (measure, correct, log) separate from the web/OTA loop, so a long
  CSV download never stops the correction.
