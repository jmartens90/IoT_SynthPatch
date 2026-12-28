"""A pretend SynthPatch module, to test the backend without hardware.

    python tests/fake_module.py          runs on http://localhost:8099 with two days of log
"""
import math
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json

HEAD = "unix_time,utc,temp_c,rh_pct" + "".join(
    f",osc{o}_{k}" for o in (1, 2)
    for k in ("freq_hz", "error_cents", "jitter_cents", "correction_v", "correction_cents", "vpp", "flags"))


class FakeModule:
    def __init__(self, port=0, hours=48, step=15, host="127.0.0.1"):
        self.now = lambda: int(time.time())
        self.first = self.now() - int(hours * 3600)
        self.step = step
        self.temp, self.sensor, self.err, self.commands, self.log_requests = 23.5, True, 1.2, [], []
        me = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def answer(self, text, code=200):
                self.send_response(code)
                self.end_headers()
                self.wfile.write(text.encode())

            def do_GET(self):
                u = urllib.parse.urlparse(self.path)
                q = dict(urllib.parse.parse_qsl(u.query))
                if u.path == "/api/status":
                    return self.answer(json.dumps(me.status()))
                me.log_requests.append((int(q["from"]), int(q["to"])))
                self.answer(HEAD + "\n" + "".join(me.row(t) for t in me.times(int(q["from"]), int(q["to"]))))

            def do_POST(self):
                me.commands.append(self.path)
                if "lock" in self.path and "ch=1" in self.path:
                    return self.answer("no valid signal on that input to lock to", 409)
                self.answer("ok")

        self.server = ThreadingHTTPServer((host, port), Handler)
        self.url = f"http://127.0.0.1:{self.server.server_port}"
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()

    def times(self, a, b):
        t = max(a, self.first)
        t += -(t - self.first) % self.step
        return range(t, min(b, self.now()) + 1, self.step)

    def row(self, t):
        temp = 23.5 + 1.9 * math.sin((t - self.first) / 86400 * 6.28)
        flags = 2 | (64 if t % 7200 < 60 else 0)  # every two hours somebody plays for a minute
        osc = [f"261.6256,{k * (temp - 23.5) + (900 if flags & 64 else 0):.2f},0.30,0.0000,0.00,3.01,{flags}" for k in (8.9, 8.3)]
        return f"{t},x,{temp:.2f},44.50,{','.join(osc)}\n"

    def status(self):
        ch = {"hz": 261.8, "signal": True, "target": 261.6256, "err": self.err, "corr": 0, "mode": "free", "settled": True, "outofrange": False}
        return {"ch": [ch, dict(ch, hz=0, signal=False)], "sht": self.sensor, "temp": self.temp, "rh": 44.5, "time": self.now(), "time_ok": True,
                "oldest": self.first, "uptime": 5466, "rssi": -53, "heap": 139000, "fw": "driftlog-test"}


if __name__ == "__main__":
    FakeModule(8099, host="0.0.0.0")
    print("http://localhost:8099", flush=True)
    threading.Event().wait()
