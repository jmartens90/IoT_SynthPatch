"""collector.py - fetches the module's data over HTTP and puts it in the database.

Every 10 seconds   GET /api/status     the live values, and: is the module there?
Every minute       GET /log.csv        everything that was logged since the last time

Offline? The module goes on logging in its own flash memory. The collector remembers how far it got
(the "cursor"), so when the connection is back it fetches exactly what is missing.
"""
import csv
import http.client
import io
import json
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

from db import FIELDS

STATUS_EVERY = 10
LOG_EVERY = 60
PIECE = 6 * 3600     # fetch at most 6 hours of log at once: the module's own web page has to stay quick
FRESH = 300          # rows of the last minutes may still arrive: don't move the cursor past them
FAILS_FOR_OFFLINE = 3
DEFAULT_LIMITS = {"temp_low": None, "temp_high": 35, "drift": None}


class Collector:
    def __init__(self, db, module_url, pause=1.0):
        self.db = db
        self.url = module_url.rstrip("/")
        self.pause = pause
        self.live = None        # the last answer of /api/status
        self.live_at = 0
        self.fails = 0
        self.online = None      # None = not known yet
        self.syncing = False
        self.alarms = {}        # name -> text, only the ones that are on now

    # ---------- talking to the module ----------
    def _request(self, path, method="GET", timeout=8):
        req = urllib.request.Request(self.url + path, method=method, data=b"" if method == "POST" else None)
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.read().decode("utf-8", "replace")

    def command(self, path, **args):
        """Sends a command to the module. Raises an exception when it doesn't work."""
        return self._request(path + "?" + urllib.parse.urlencode(args), "POST")

    # ---------- live values ----------
    def poll_status(self):
        try:
            self.live = json.loads(self._request("/api/status"))
            self.live_at = time.time()
            self.fails = 0
            if self.online is not True:
                self.db.add_event("module", f"online, firmware {self.live.get('fw', '?')}")
            self.online = True
            self.check_alarms()
        except (OSError, ValueError, http.client.HTTPException) as e:  # no answer, or not a whole one
            self.fails += 1
            if self.fails >= FAILS_FOR_OFFLINE and self.online is not False:
                self.online = False
                self.db.add_event("module", f"offline ({e})")
        return self.online is True and self.fails == 0

    def check_alarms(self):
        limits = {**DEFAULT_LIMITS, **self.db.get("limits", {})}
        now = {}
        if not self.live.get("sht"):
            now["sensor"] = "The temperature sensor doesn't answer"
        else:
            t = self.live["temp"]
            if limits["temp_high"] is not None and t > limits["temp_high"]:
                now["temp"] = f"Temperature {t:.1f} °C is above {limits['temp_high']} °C"
            if limits["temp_low"] is not None and t < limits["temp_low"]:
                now["temp"] = f"Temperature {t:.1f} °C is below {limits['temp_low']} °C"
        for o, ch in enumerate(self.live.get("ch", []), 1):
            # settled = the pitch stands still, so this is not somebody who plays
            if limits["drift"] and ch.get("signal") and ch.get("settled") and not ch.get("outofrange"):
                if abs(ch["err"]) > limits["drift"]:
                    now[f"osc{o}"] = f"Oscillator {o} is {ch['err']:+.1f} ct off"
        for name in now.keys() - self.alarms.keys():
            self.db.add_event("alarm", now[name])
        for name in self.alarms.keys() - now.keys():
            self.db.add_event("alarm", "over: " + self.alarms[name])
        self.alarms = now

    # ---------- the log ----------
    def fetch_piece(self, start, end):
        """Fetches the log between two times. Returns (new rows, time of the last row or None)."""
        text = self._request(f"/log.csv?from={start}&to={end}", timeout=60)
        text = text[:text.rfind("\n") + 1]  # without a last line that was cut off
        rows = []
        for line in csv.DictReader(io.StringIO(text)):
            if None in line.values():
                continue  # too few columns: a damaged line. It must not get in as a half record
            try:
                # An empty cell means "not measured": None in Python, NULL in the database. Never 0.
                rows.append([int(line["unix_time"])] + [float(line[f]) if line[f] else None for f in FIELDS])
            except (KeyError, TypeError, ValueError):
                continue  # not a number: damaged
        return self.db.add_samples(rows), max((r[0] for r in rows), default=None)

    def sync_log(self):
        """Fetches everything that is missing. Returns the number of new rows."""
        if not self.live or not self.live.get("time_ok"):
            return 0  # the module doesn't know the time yet
        now = int(self.live["time"])
        cursor = max(self.db.get("cursor", 0), int(self.live.get("oldest") or 0))
        if not cursor:
            return 0  # nothing logged yet
        behind = now - cursor > PIECE
        total = 0
        self.syncing = True
        try:
            while cursor < now:
                end = min(cursor + PIECE, now)
                new, last = self.fetch_piece(cursor, end)
                total += new
                if end < now - FRESH:
                    cursor = end  # an old piece: nothing will be added to it any more
                else:
                    if last:
                        cursor = max(cursor, last)
                    break
                self.db.set("cursor", cursor)
                time.sleep(self.pause)
            self.db.set("cursor", cursor)
        finally:
            self.syncing = False
        if behind and total:
            self.db.add_event("sync", f"caught up: {total} records")
        return total

    # ---------- the loop ----------
    def run(self):
        next_log = 0
        while True:
            try:
                if self.poll_status() and time.time() >= next_log:
                    next_log = time.time() + LOG_EVERY
                    self.sync_log()
            except (OSError, http.client.HTTPException) as e:
                print(f"log: {e}, trying again later", flush=True)
            except Exception as e:  # a mistake in here must never stop the collecting
                self.db.add_event("error", f"collector: {type(e).__name__}: {e}")
            time.sleep(STATUS_EVERY)

    def start(self):
        threading.Thread(target=self.run, daemon=True, name="collector").start()
