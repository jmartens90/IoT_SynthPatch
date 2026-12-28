# SynthPatch backend

A small server on a PC or Raspberry Pi that collects the data of the SynthPatch module, keeps it, and shows it in the browser. The module works without it: this is the long memory next to it.

```mermaid
flowchart LR
  S["SHT45 sensor<br>2 oscillators"] --> M["SynthPatch module<br>ESP32-S3, keeps about 2 weeks"]
  M -- "HTTP: log.csv, status" --> C
  subgraph PC["PC or Raspberry Pi, Docker Compose"]
    C["Collector<br>Python"] --> D[("SQLite<br>database")]
    D --> W["Web server<br>Flask"]
    W --> T["Caddy<br>HTTPS"]
  end
  T --> B["Browser<br>viewer or admin"]
  W -- "HTTP: commands" --> M
```

## What it does

- **Collects**: every 10 seconds the live values, every minute the new part of the log (one record per 15 s).
- **Catches up**: the module goes on logging when the server or the WiFi is off. The collector remembers how far it got and fetches what is missing afterwards. The time of a record is the primary key, so nothing gets in twice.
- **Shows**: live values, graphs of temperature and drift, lowest, highest and cents per degree, CSV download.
- **Warns**: when the temperature or the pitch passes a limit, when the sensor doesn't answer and when the module is offline.
- **Controls**: the admin can keep an oscillator in tune, let it drift, set the target, and start or stop the sequencers.

## Installing with Docker

You need [Docker Desktop](https://www.docker.com/products/docker-desktop/) (Windows, Mac) or Docker Engine (Linux, Raspberry Pi), on the same network as the module.

1. Copy `.env.example` to `.env`.
2. Fill in the address of the module and two passwords of at least 10 characters. To open the page from another device, set `SITE_HOST` to the IP address of this computer.
3. Start it from this folder:

   ```
   docker compose up -d --build
   ```
4. Open `https://localhost` (or `https://` and your `SITE_HOST`) and log in as `admin` or `viewer`.

The browser warns about the certificate the first time. The connection is encrypted, but the certificate is made by Caddy itself and not by an authority the browser knows. Let it through, or install Caddy's root certificate.

After a crash or a restart of the computer everything starts by itself, as long as Docker starts (Docker Desktop: Settings > General > Start Docker Desktop when you sign in).

## From outside your home

With [Tailscale](https://tailscale.com/download), a private network between your own devices. Nothing in the router changes and nobody else can reach the login page.

1. Install Tailscale on this computer and on the phone, with the same account.
2. In the [admin page](https://login.tailscale.com/admin/dns), under DNS, switch on *MagicDNS* and *HTTPS Certificates*. The name of the computer then appears in a public list of certificates, so rename it first if you don't want that.
3. On this computer:

   ```
   tailscale serve --bg --https=8443 http://127.0.0.1:8000
   ```
   It answers with the address, such as `https://my-pc.my-network.ts.net:8443`. This one has a real certificate, so the browser doesn't warn. It stays on after a restart. To switch it off: the same command with `off` behind it.
4. To reach the module's own page and the app too: `tailscale set --advertise-routes=192.168.129.57/32` (the address of the module), and allow that route in the admin page: this computer, *Subnets*, *Review*.

Use `serve` and not `funnel`: funnel would put the page on the public internet.

## Trying it without Docker

Needs Python 3.10 or newer. This is without HTTPS, so it only listens on this computer. In PowerShell, from this folder:

```
python -m venv venv
venv\Scripts\pip install -r app\requirements.txt
$env:MODULE_URL="http://192.168.129.57"; $env:INSECURE_HTTP="1"
$env:ADMIN_PASSWORD="choose-one-yourself"; $env:VIEWER_PASSWORD="choose-another-one"
venv\Scripts\python app\main.py
```

Then open `http://localhost:8000`. No module at hand? `python tests/fake_module.py` pretends to be one on `http://localhost:8099`.

## Files

| File | What it does |
|---|---|
| `app/main.py` | Starts everything, the web addresses |
| `app/collector.py` | Talks to the module, catches up, checks the limits |
| `app/db.py` | Everything that touches the database |
| `app/users.py` | Login, roles, the key of the cookies |
| `app/static/` | The web page |
| `docker-compose.yml`, `Caddyfile` | The two containers, HTTPS |
| `tests/` | Tests, with a pretend module |
| `data/` | The database and the cookie key. Made at the first start, not on GitHub |

## Choices

- **HTTP and not MQTT**: the module already has a web server, and there is one module and one collector. A broker would be an extra part without a use. The collector asks, so it can also ask for older data.
- **SQLite and not a database server**: one program writes one row every 15 seconds. A year is about 2 million rows, in one file that is easy to copy.
- **Own login**: the module itself has no login, so keep it on your own network. Only this server, with HTTPS and passwords, is meant to be opened from other devices.

## Testing

```
python -m unittest discover -s backend/tests
```

From the root of the repository. The tests fetch a log in pieces, go offline and catch up, damage lines, pass alarm limits, and try what a viewer may not do.
