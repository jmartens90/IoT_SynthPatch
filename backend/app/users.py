"""users.py - who may do what.

Two users, with their passwords in .env:
    viewer  may look
    admin   may also change the alarm limits and send commands to the module
"""
import functools
import hmac
import os
import secrets
import time

from flask import jsonify, redirect, request, session

MIN_LENGTH = 10
TRIES, PER_SECONDS = 5, 60


class Users:
    def __init__(self, passwords):
        for name, password in passwords.items():
            if len(password or "") < MIN_LENGTH:
                raise SystemExit(f"Set {name.upper()}_PASSWORD in .env, at least {MIN_LENGTH} characters")
        self.passwords = passwords
        self.failed = {}  # address -> times of the wrong passwords

    def login(self, name, password, address):
        """True, False, or None = too many wrong passwords, wait a minute."""
        now = time.time()
        recent = [t for t in self.failed.get(address, []) if now - t < PER_SECONDS]
        self.failed[address] = recent
        if len(recent) >= TRIES:
            return None
        # compare_digest always takes as long: the time it takes doesn't tell how much was right
        ok = hmac.compare_digest(self.passwords.get(name, "").encode(), password.encode()) and name in self.passwords
        if not ok:
            recent.append(now)
        return ok


def need(role):
    """Put @need("viewer") or @need("admin") above a page: only those users get in."""
    def wrap(page):
        @functools.wraps(page)
        def check(*args, **kwargs):
            user = session.get("user")
            if not user:
                return (jsonify(error="log in first"), 401) if request.path.startswith("/api/") else redirect("/login")
            if role == "admin" and user != "admin":
                return jsonify(error="only admin may do this"), 403
            return page(*args, **kwargs)
        return check
    return wrap


def secret_key(path):
    """The key that signs the login cookies. Made once, kept next to the database."""
    if not os.path.exists(path):
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)  # only we may read it
        with os.fdopen(fd, "w") as f:
            f.write(secrets.token_hex(32))
    with open(path) as f:
        return f.read()
