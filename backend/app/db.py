"""db.py - everything that touches the database.

SQLite is a whole SQL database in one file. No server to install, and Python has it built in.

    samples  one row per log record of the module (every 15 s). The time is the primary key, so
             fetching the same record twice can't make a double row.
    events   what happened: module online/offline, alarms, commands, logins
    meta     single values: how far the log was fetched, the alarm limits
"""
import json
import sqlite3
import threading
import time

# Same order as the columns of the module's /log.csv, after unix_time and utc
FIELDS = ["temp_c", "rh_pct"] + [
    f"osc{o}_{name}"
    for o in (1, 2)
    for name in ("freq_hz", "error_cents", "jitter_cents", "correction_v", "correction_cents", "vpp", "flags")
]

SCHEMA = f"""
CREATE TABLE IF NOT EXISTS samples (t INTEGER PRIMARY KEY, {", ".join(f + " REAL" for f in FIELDS)});
CREATE TABLE IF NOT EXISTS events  (t INTEGER, kind TEXT, text TEXT);
CREATE INDEX IF NOT EXISTS events_by_time ON events (t);
CREATE TABLE IF NOT EXISTS meta    (key TEXT PRIMARY KEY, value TEXT);
"""

# Flags of a log record (see firmware/driftlog/README.md)
SIGNAL, OUT_OF_RANGE, MOVING, SWEEP = 2, 32, 64, 128


def drift_sql(o):
    """The drift of oscillator o: what is left as error, minus what the module already corrected.
    NULL when there was no signal, or when the pitch was played or swept: that is not drift."""
    return (f"CASE WHEN (CAST(osc{o}_flags AS INTEGER) & {SIGNAL}) != 0 "
            f"AND (CAST(osc{o}_flags AS INTEGER) & {OUT_OF_RANGE | MOVING | SWEEP}) = 0 "
            f"THEN osc{o}_error_cents - osc{o}_correction_cents END")


class Database:
    def __init__(self, path):
        # One connection, used by the collector and the web threads. The lock makes them take turns.
        self.conn = sqlite3.connect(path, check_same_thread=False)
        self.conn.row_factory = sqlite3.Row  # rows behave like dicts: row["temp_c"]
        self.lock = threading.Lock()
        with self.lock, self.conn:
            self.conn.executescript(SCHEMA)

    def _read(self, sql, args=()):
        with self.lock:
            return [dict(r) for r in self.conn.execute(sql, args)]

    # ---------- samples ----------
    def add_samples(self, rows):
        """rows = lists of (t, field, field, ...). Returns how many were new."""
        marks = ",".join("?" * (len(FIELDS) + 1))
        with self.lock, self.conn:  # "with conn" = one transaction: all rows or none
            before = self.conn.total_changes
            self.conn.executemany(f"INSERT OR IGNORE INTO samples VALUES ({marks})", rows)
            return self.conn.total_changes - before

    def summary(self):
        return self._read("SELECT COUNT(*) AS rows, MIN(t) AS first, MAX(t) AS last FROM samples")[0]

    def history(self, since, until, points=800):
        """At most `points` points: each one is the average of a piece of the time range."""
        step = max(15, (until - since) // points)
        return self._read(
            f"""SELECT (t / ?) * ? AS t, AVG(temp_c) AS temp, AVG(rh_pct) AS rh,
                       AVG(osc1_freq_hz) AS hz1, AVG(osc2_freq_hz) AS hz2,
                       AVG({drift_sql(1)}) AS drift1, AVG({drift_sql(2)}) AS drift2
                FROM samples WHERE t BETWEEN ? AND ? GROUP BY t / ? ORDER BY t""",
            (step, step, since, until, step))

    def statistics(self, since, until):
        """Per oscillator: lowest, highest and the change per degree (straight line through all points)."""
        out = []
        for o in (1, 2):
            r = self._read(
                f"""SELECT COUNT(*) AS n, MIN(d) AS low, MAX(d) AS high,
                           AVG(d * x) - AVG(d) * AVG(x) AS xy, AVG(x * x) - AVG(x) * AVG(x) AS xx
                    FROM (SELECT {drift_sql(o)} AS d, temp_c AS x FROM samples WHERE t BETWEEN ? AND ?)
                    WHERE d IS NOT NULL AND x IS NOT NULL""", (since, until))[0]
            # Under about 0.1 degree of spread the slope is only noise
            slope = r["xy"] / r["xx"] if r["n"] > 20 and r["xx"] > 0.01 else None
            out.append({"osc": o, "n": r["n"], "low": r["low"], "high": r["high"], "cents_per_degree": slope})
        return out

    def rows(self, since, until):
        """Raw rows for the CSV, a thousand at a time so a long range doesn't fill the memory."""
        while True:
            part = self._read("SELECT * FROM samples WHERE t BETWEEN ? AND ? ORDER BY t LIMIT 1000", (since, until))
            if not part:
                return
            yield from part
            since = part[-1]["t"] + 1

    # ---------- events ----------
    def add_event(self, kind, text):
        print(f"{kind}: {text}", flush=True)  # also in "docker compose logs"
        with self.lock, self.conn:
            self.conn.execute("INSERT INTO events VALUES (?, ?, ?)", (int(time.time()), kind, text))

    def events(self, limit=50):
        return self._read("SELECT * FROM events ORDER BY t DESC, rowid DESC LIMIT ?", (limit,))

    # ---------- single values ----------
    def get(self, key, default=None):
        r = self._read("SELECT value FROM meta WHERE key = ?", (key,))
        return json.loads(r[0]["value"]) if r else default

    def set(self, key, value):
        with self.lock, self.conn:
            self.conn.execute("INSERT OR REPLACE INTO meta VALUES (?, ?)", (key, json.dumps(value)))
