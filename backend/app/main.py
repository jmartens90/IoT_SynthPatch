"""main.py - starts the collector and the web server.

    GET  /                        dashboard
    GET  /api/live                live values, online or not, alarms
    GET  /api/history?hours=24    points for the graphs, and statistics
    GET  /api/export.csv?hours=24 the raw rows
    GET  /api/events              what happened
    POST /api/limits              alarm limits                 (admin)
    POST /api/command             a command for the module     (admin)
    GET  /health                  for Docker: does the server still answer?
"""
import csv
import io
import os
import time
import urllib.error

from flask import Flask, Response, jsonify, redirect, request, send_from_directory, session

from collector import DEFAULT_LIMITS, Collector
from db import FIELDS, Database
from users import Users, need, secret_key

# What the dashboard may ask the module to do. Nothing else gets through.
COMMANDS = {
    "hold": lambda ch: ("/api/set", {"ch": ch, "mode": "hold"}),
    "free": lambda ch: ("/api/set", {"ch": ch, "mode": "free"}),
    "lock": lambda ch: ("/api/set", {"ch": ch, "lock": 1}),
    "start": lambda ch: ("/api/run", {"on": 1}),
    "stop": lambda ch: ("/api/run", {"on": 0}),
}


def create_app(db, collector, users, key, secure=True):
    app = Flask(__name__)
    app.secret_key = key
    app.config.update(
        SESSION_COOKIE_SECURE=secure,        # the login cookie only travels over HTTPS
        SESSION_COOKIE_HTTPONLY=True,        # scripts in the page can't read it
        SESSION_COOKIE_SAMESITE="Strict",    # other websites can't use it
        MAX_CONTENT_LENGTH=10_000)

    def time_range():
        """?hours=..: the last hours, 0 = everything"""
        now = int(time.time())
        hours = request.args.get("hours", 24, type=float)
        first = db.summary()["first"] or now
        return (max(first, now - int(hours * 3600)) if hours > 0 else first), now

    @app.get("/health")
    def health():
        return jsonify(ok=True)

    @app.get("/login")
    def login_page():
        return send_from_directory(app.static_folder, "login.html")

    @app.post("/login")
    def login():
        name = request.form.get("name", "")
        address = request.headers.get("X-Forwarded-For", request.remote_addr or "").split(",")[-1].strip()
        ok = users.login(name, request.form.get("password", ""), address)
        if not ok:
            db.add_event("login", "too many wrong passwords" if ok is None else "wrong name or password")
            return redirect("/login?wait" if ok is None else "/login?wrong")
        session.clear()
        session["user"] = name
        db.add_event("login", name)
        return redirect("/")

    @app.post("/logout")
    def logout():
        session.clear()
        return redirect("/login")

    @app.get("/")
    @need("viewer")
    def index():
        return send_from_directory(app.static_folder, "index.html")

    @app.get("/api/live")
    @need("viewer")
    def live():
        s = collector.live or {}
        return jsonify(
            user=session["user"], online=bool(collector.online), syncing=collector.syncing,
            age=round(time.time() - collector.live_at) if collector.live else None,
            temp=s.get("temp") if s.get("sht") else None, rh=s.get("rh") if s.get("sht") else None,
            osc=[{k: c.get(k) for k in ("hz", "signal", "target", "err", "mode", "corr", "settled")} for c in s.get("ch", [])],
            firmware=s.get("fw"), uptime=s.get("uptime"), rssi=s.get("rssi"), heap=s.get("heap"),
            alarms=list(collector.alarms.values()), limits={**DEFAULT_LIMITS, **db.get("limits", {})}, log=db.summary())

    @app.get("/api/history")
    @need("viewer")
    def history():
        since, until = time_range()
        return jsonify(points=db.history(since, until), statistics=db.statistics(since, until))

    @app.get("/api/events")
    @need("viewer")
    def events():
        return jsonify(db.events())

    @app.get("/api/export.csv")
    @need("viewer")
    def export():
        since, until = time_range()

        def lines():
            out = io.StringIO()
            w = csv.writer(out)
            w.writerow(["unix_time"] + FIELDS)
            for row in db.rows(since, until):
                w.writerow(row.values())
                if out.tell() > 60_000:  # send it in pieces
                    yield out.getvalue()
                    out.seek(0), out.truncate()
            yield out.getvalue()
        return Response(lines(), mimetype="text/csv",
                        headers={"Content-Disposition": "attachment; filename=synthpatch.csv"})

    @app.post("/api/limits")
    @need("admin")
    def limits():
        data = request.get_json()
        new = {}
        for k in DEFAULT_LIMITS:
            v = data.get(k)
            if v is not None and (isinstance(v, bool) or not isinstance(v, (int, float)) or not -100 <= v <= 1000):
                return jsonify(error=f"{k} must be a number, or empty"), 400
            new[k] = v
        db.set("limits", new)
        db.add_event("settings", "alarm limits: " + ", ".join(f"{k} {'off' if v is None else v}" for k, v in new.items()))
        return jsonify(ok=True)

    @app.post("/api/command")
    @need("admin")
    def command():
        data = request.get_json()
        name, ch = data.get("name"), data.get("ch", 0)
        if name not in COMMANDS or ch not in (0, 1):
            return jsonify(error="unknown command"), 400
        path, args = COMMANDS[name](ch)
        try:
            collector.command(path, **args)
        except urllib.error.HTTPError as e:  # the module says no, and why
            return jsonify(error=e.read().decode("utf-8", "replace")[:200]), 409
        except OSError:
            return jsonify(error="the module doesn't answer"), 502
        db.add_event("command", name if name in ("start", "stop") else f"{name}, oscillator {ch + 1}")
        return jsonify(ok=True)

    return app


def main():
    from waitress import serve
    path = os.environ.get("DB_PATH", "synthpatch.db")
    users = Users({"admin": os.environ.get("ADMIN_PASSWORD"), "viewer": os.environ.get("VIEWER_PASSWORD")})
    db = Database(path)
    collector = Collector(db, os.environ.get("MODULE_URL", "http://synthpatch.local"))
    # INSECURE_HTTP=1: only to try it on your own computer without Docker and HTTPS
    insecure = os.environ.get("INSECURE_HTTP") == "1"
    app = create_app(db, collector, users, secret_key(os.path.join(os.path.dirname(path), "secret.key")), not insecure)
    collector.start()
    db.add_event("backend", f"started, module at {collector.url}")
    serve(app, host="127.0.0.1" if insecure else "0.0.0.0", port=8000, threads=8)


if __name__ == "__main__":
    main()
