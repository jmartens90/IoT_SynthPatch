"""python -m unittest discover -s backend/tests"""
import os
import sys
import tempfile
import time
import unittest

sys.path[:0] = [os.path.join(os.path.dirname(__file__), "..", "app"), os.path.dirname(__file__)]
from collector import FAILS_FOR_OFFLINE, Collector  # noqa: E402
from db import Database  # noqa: E402
from fake_module import FakeModule  # noqa: E402
from main import create_app  # noqa: E402
from users import Users, secret_key  # noqa: E402

PASS = {"admin": "admin-pass-1", "viewer": "viewer-pass-1"}


class BackendTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.module = FakeModule(hours=20)
        self.db = Database(os.path.join(self.dir.name, "test.db"))
        self.col = Collector(self.db, self.module.url, pause=0)
        self.app = create_app(self.db, self.col, Users(PASS), "k", secure=False)

    def tearDown(self):
        self.module.close()
        self.db.conn.close()
        self.dir.cleanup()

    def login(self, name):
        c = self.app.test_client()
        c.post("/login", data={"name": name, "password": PASS[name]})
        return c

    def events(self, kind):
        return [e["text"] for e in self.db.events(500) if e["kind"] == kind]

    def everything(self):
        return len(self.module.times(0, self.module.now()))

    def test_fetches_the_whole_log_in_pieces_and_then_only_the_new_part(self):
        self.assertTrue(self.col.poll_status())
        self.assertEqual(self.col.sync_log(), self.db.summary()["rows"])
        self.assertAlmostEqual(self.db.summary()["rows"], self.everything(), delta=1)
        self.assertGreater(len(self.module.log_requests), 3)
        self.module.log_requests.clear()
        self.db.set("cursor", self.db.get("cursor") - 15)  # as if 15 seconds went by
        self.assertLessEqual(self.col.sync_log(), 1)
        self.assertEqual(len(self.module.log_requests), 1)
        self.assertLess(self.module.log_requests[0][1] - self.module.log_requests[0][0], 60)

    def test_catches_up_after_being_offline(self):
        self.col.poll_status()
        real = self.module.now
        self.module.now = lambda: real() - 10 * 3600  # ten hours ago: the first half
        self.col.poll_status(), self.col.sync_log()
        half = self.db.summary()["rows"]
        self.module.close()  # offline
        for _ in range(FAILS_FOR_OFFLINE):
            self.assertFalse(self.col.poll_status())
        self.assertFalse(self.col.online)
        first = self.module.first
        self.module = FakeModule(hours=20)  # back, with all it logged meanwhile
        self.module.first, self.col.url = first, self.module.url
        self.assertTrue(self.col.poll_status())
        self.assertGreater(self.col.sync_log(), half * 0.9)
        self.assertAlmostEqual(self.db.summary()["rows"], self.everything(), delta=1)
        self.assertTrue(any("offline" in e for e in self.events("module")))
        self.assertTrue(any("caught up" in e for e in self.events("sync")))

    def test_a_gap_in_the_log_does_not_stop_it(self):
        self.module.times = lambda a, b, was=self.module.times: [t for t in was(a, b) if not 5 * 3600 < t - self.module.first < 18 * 3600]
        self.col.poll_status(), self.col.sync_log()
        self.assertGreater(self.db.summary()["last"], self.module.now() - 60)

    def test_missing_values_stay_empty_and_broken_lines_are_skipped(self):
        t = self.module.now() - 30
        self.module.times = lambda a, b: [t]
        self.module.row = lambda t: f"{t},x,,,{',' * 13}\n{t + 1},x,2\n{t + 2},x,23.5"
        self.col.poll_status(), self.col.sync_log()
        rows = list(self.db.rows(0, t + 99))
        self.assertEqual((len(rows), rows[0]["temp_c"]), (1, None))

    def test_statistics_leave_out_played_notes(self):
        self.col.poll_status(), self.col.sync_log()
        a, b = self.db.statistics(0, self.module.now())
        self.assertAlmostEqual(a["cents_per_degree"], 8.9, delta=0.05)
        self.assertAlmostEqual(b["cents_per_degree"], 8.3, delta=0.05)
        self.assertLess(a["high"], 20)
        self.assertLessEqual(len(self.db.history(self.module.first, self.module.now())), 802)

    def test_alarm_comes_once_and_goes(self):
        self.db.set("limits", {"temp_high": 30, "drift": 5})
        self.module.temp, self.module.err = 31, -7
        self.col.poll_status(), self.col.poll_status()
        self.assertEqual(len(self.col.alarms), 2)
        self.assertEqual(len(self.events("alarm")), 2)
        self.module.temp, self.module.err = 22, 0
        self.col.poll_status()
        self.assertEqual((len(self.col.alarms), len(self.events("alarm"))), (0, 4))
        self.module.sensor = False
        self.col.poll_status()
        self.assertIn("sensor", self.col.alarms)

    def test_login_and_roles(self):
        c = self.app.test_client()
        self.assertEqual(c.get("/").status_code, 302)
        for url in ("/api/live", "/api/history", "/api/events", "/api/export.csv"):
            self.assertEqual(c.get(url).status_code, 401)
        self.assertEqual(c.post("/api/command", json={"name": "stop"}).status_code, 401)
        viewer, admin = self.login("viewer"), self.login("admin")
        self.assertEqual(viewer.get("/api/live").json["user"], "viewer")
        self.assertEqual(viewer.post("/api/command", json={"name": "stop"}).status_code, 403)
        self.assertEqual(viewer.post("/api/limits", json={}).status_code, 403)
        self.assertEqual(self.module.commands, [])
        self.assertEqual(admin.post("/api/command", json={"name": "hold", "ch": 1}).status_code, 200)
        self.assertEqual(self.module.commands, ["/api/set?ch=1&mode=hold"])
        self.assertIn("no valid signal", admin.post("/api/command", json={"name": "lock", "ch": 1}).json["error"])
        self.assertEqual(admin.post("/api/command", json={"name": "erase"}).status_code, 400)
        self.assertEqual(admin.post("/api/limits", json={"drift": "x"}).status_code, 400)
        self.assertEqual(admin.post("/api/limits", json={"drift": 5}).status_code, 200)

    def test_wrong_passwords_are_slowed_down(self):
        c = self.app.test_client()
        for _ in range(5):
            self.assertIn("wrong", c.post("/login", data={"name": "admin", "password": "no"}).location)
        self.assertIn("wait", c.post("/login", data={"name": "admin", "password": PASS["admin"]}).location)

    def test_short_or_missing_passwords_are_refused(self):
        for bad in (None, "", "short"):
            with self.assertRaises(SystemExit):
                Users({"admin": bad})

    def test_key_is_made_once(self):
        path = os.path.join(self.dir.name, "secret.key")
        self.assertEqual(secret_key(path), secret_key(path))
        self.assertGreater(len(secret_key(path)), 60)

    def test_export(self):
        self.col.poll_status(), self.col.sync_log()
        lines = self.login("viewer").get("/api/export.csv?hours=1").text.strip().splitlines()
        self.assertAlmostEqual(len(lines), 241, delta=2)
        self.assertTrue(lines[0].startswith("unix_time,temp_c"))


if __name__ == "__main__":
    unittest.main()
