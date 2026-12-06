#!/usr/bin/env python3
"""v2.18 command-line contract of iut-food-server (registered with ctest).

Everything here lives in src/server/main.cpp, outside the libraries the
Qt Test suites link, so it is exercised against the real binary:

  - --port / --metrics-port must be 1..65535 (they used to fall back to
    port 1 or wrap around silently)
  - --no-demo-data keeps a fresh database empty - documented since v2.6,
    but never implemented before v2.18 (the documented production command
    failed with "Unknown option")
  - IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD creates the first admin of such a
    database, refuses a weak password, and is ignored once an admin exists
  - a database that still accepts admin/admin123 is reported at startup

Usage:  server_cli_test.py --server /path/to/iut-food-server
"""
import argparse
import json
import os
import socket
import subprocess
import sys
import tempfile
import time

failures = []


def check(label, cond, extra=""):
    print(f"[{'PASS' if cond else 'FAIL'}] {label} {extra}".rstrip())
    if not cond:
        failures.append(label)


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def start(server, db, port, env_extra=None, args=()):
    """Starts the server and waits until it accepts connections (or exits)."""
    env = dict(os.environ)
    env.pop("IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD", None)
    env.pop("IUT_FOOD_BOOTSTRAP_ADMIN_USER", None)
    env.update(env_extra or {})
    proc = subprocess.Popen([server, "--port", str(port), "--db", db, *args],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=env, text=True, encoding="utf-8", errors="replace")
    deadline = time.time() + 15
    while time.time() < deadline:
        if proc.poll() is not None:
            return proc
        try:
            socket.create_connection(("127.0.0.1", port), timeout=0.3).close()
            return proc
        except OSError:
            time.sleep(0.1)
    return proc


def stop(proc):
    """Stops the server and returns everything it printed."""
    if proc.poll() is None:
        proc.terminate()
    try:
        out, _ = proc.communicate(timeout=15)
    except subprocess.TimeoutExpired:
        proc.kill()
        out, _ = proc.communicate()
    return out or ""


def login(port, user, password):
    with socket.create_connection(("127.0.0.1", port), timeout=10) as s:
        s.sendall((json.dumps({"command": "login", "username": user,
                               "password": password}) + "\n").encode())
        buf = b""
        while b"\n" not in buf:
            chunk = s.recv(65536)
            if not chunk:
                break
            buf += chunk
    return json.loads(buf.split(b"\n", 1)[0] or b"{}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--server", required=True)
    server = parser.parse_args().server

    with tempfile.TemporaryDirectory() as tmp:
        db = lambda name: os.path.join(tmp, name)

        # ---- port validation --------------------------------------------
        for bad in ("abc", "0", "70000", "65536"):
            r = subprocess.run([server, "--port", bad, "--db", db("never.db")],
                               capture_output=True, text=True, timeout=30)
            check(f"--port {bad} is rejected", r.returncode == 2,
                  f"exit={r.returncode} {r.stderr.strip()[:80]}")
        check("a rejected port never creates the database", not os.path.exists(db("never.db")))

        # ---- --no-demo-data ------------------------------------------------
        port = free_port()
        proc = start(server, db("empty.db"), port, args=("--no-demo-data",))
        check("--no-demo-data is accepted", proc.poll() is None)
        if proc.poll() is None:
            check("no demo admin in a --no-demo-data database",
                  login(port, "admin", "admin123").get("success") is False)
            check("no demo customer either",
                  login(port, "demo_customer", "123456").get("success") is False)
        stop(proc)

        # ---- first-admin bootstrap -----------------------------------------
        port = free_port()
        proc = start(server, db("weak.db"), port,
                     {"IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD": "short"}, ("--no-demo-data",))
        try:
            proc.wait(timeout=20)
        except subprocess.TimeoutExpired:
            pass
        out = stop(proc)
        check("a weak bootstrap password stops the server", proc.returncode == 1,
              f"exit={proc.returncode}")
        check("the refusal is explained", "refusing to create the first admin" in out)

        port = free_port()
        env = {"IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD": "saffron-rice-42",
               "IUT_FOOD_BOOTSTRAP_ADMIN_USER": "ops"}
        proc = start(server, db("prod.db"), port, env, ("--no-demo-data",))
        r = login(port, "ops", "saffron-rice-42") if proc.poll() is None else {}
        check("bootstrap creates the first admin",
              r.get("success") is True and r.get("role") == "admin", str(r)[:100])
        out = stop(proc)
        check("bootstrap is logged", "created the first admin account 'ops'" in out)
        check("no demo-credential warning on a clean database", "admin/admin123" not in out)

        port = free_port()
        env = {"IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD": "another-strong-pass",
               "IUT_FOOD_BOOTSTRAP_ADMIN_USER": "ops2"}
        proc = start(server, db("prod.db"), port, env, ("--no-demo-data",))
        r = login(port, "ops2", "another-strong-pass") if proc.poll() is None else {}
        check("bootstrap is ignored once an admin exists", r.get("success") is False, str(r)[:80])
        stop(proc)

        # ---- demo database warns ---------------------------------------------
        port = free_port()
        proc = start(server, db("demo.db"), port)
        time.sleep(0.5)
        out = stop(proc)
        check("the demo credential is reported at startup",
              "admin/admin123 is ACTIVE" in out, out.strip().splitlines()[-1][:100] if out else "")

    print(f"\n{'OK' if not failures else 'FAILED'}: {len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
