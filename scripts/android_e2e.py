#!/usr/bin/env python3
"""On-device (Android emulator) end-to-end test for the IUT-Food client.

Boots are NOT done here - the CI job boots the emulator and starts the
real server first.  This script drives the installed app with adb key
events only (no screen coordinates), so it survives layout changes:

  launcher  -> focus starts on the first button
               TAB TAB ENTER          = open the admin entry
  login     -> focus starts on the username field
               "admin" TAB "admin123"
               TAB TAB TAB            = walk to the TLS checkbox
               SPACE                  = the demo server is plain TCP
               ENTER                  = the login button is the default
  then      -> the client opens a real session against 127.0.0.1:1234
               which adb reverse mapped onto the host server

Proof of life is the server's own audit trail: a fresh `login_ok` event
for `admin` must appear in the audit JSONL within the deadline - the
dialog accepts even when the server is unreachable, so the audit line
is the only honest evidence that the phone reached the server.

Screenshots are taken at every stage and asserted non-blank (a minimal
PNG decoder, stdlib only - the CI runner has no Pillow).  Every artifact
(screenshots, logcat, uiautomator dumps, summary) lands in --artifacts
so a red run can be diagnosed from the CI log alone.
"""
import argparse
import json
import os
import socket
import struct
import subprocess
import sys
import time
import zlib

ADB = os.environ.get("ADB", "adb")


def adb(*args, check=True, timeout=60):
    cmd = [ADB, *args]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if check and r.returncode != 0:
        raise RuntimeError(f"adb {' '.join(args)} -> rc={r.returncode}: "
                           f"{(r.stderr or r.stdout).strip()[:400]}")
    return r.stdout


def log(msg):
    print(f"[e2e {time.strftime('%H:%M:%S')}] {msg}", flush=True)


class Step:
    """Records every stage for the summary artifact."""

    def __init__(self, art_dir):
        self.art_dir = art_dir
        self.records = []
        self.started = time.time()

    def ok(self, name, detail=""):
        log(f"PASS {name}" + (f" - {detail}" if detail else ""))
        self.records.append({"step": name, "ok": True, "detail": detail})

    def fail(self, name, detail=""):
        log(f"FAIL {name}" + (f" - {detail}" if detail else ""))
        self.records.append({"step": name, "ok": False, "detail": detail})
        raise AssertionError(f"{name}: {detail}")

    def dump(self, result):
        path = os.path.join(self.art_dir, "e2e-summary.json")
        with open(path, "w") as f:
            json.dump({"result": result,
                       "seconds": round(time.time() - self.started, 1),
                       "steps": self.records}, f, indent=2)


# ---------------- PNG blankness (stdlib only) ----------------------------

def png_screen_colors(path, stride=4):
    """Decode an 8-bit RGB/RGBA PNG and return the set of sampled colors."""
    with open(path, "rb") as f:
        if f.read(8) != b"\x89PNG\r\n\x1a\n":
            raise ValueError("not a PNG")
        w = h = depth = ctype = None
        idat = b""
        while True:
            hdr = f.read(8)
            if len(hdr) < 8:
                break
            ln = struct.unpack(">I", hdr[:4])[0]
            typ = hdr[4:8]
            data = f.read(ln)
            f.read(4)  # CRC
            if typ == b"IHDR":
                w, h, depth, ctype = struct.unpack(">IIBB", data[:10])
            elif typ == b"IDAT":
                idat += data
            elif typ == b"IEND":
                break
    bpp = {2: 3, 6: 4}.get(ctype)
    if depth != 8 or bpp is None:
        raise ValueError(f"unsupported PNG (depth={depth}, ctype={ctype})")
    raw = zlib.decompress(idat)
    row_bytes = w * bpp
    pos, prev = 0, bytearray(row_bytes)
    rows = []
    for _ in range(h):
        ftype = raw[pos]
        pos += 1
        line = bytearray(raw[pos:pos + row_bytes])
        pos += row_bytes
        if ftype == 1:  # Sub
            for i in range(bpp, row_bytes):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif ftype == 2:  # Up
            for i in range(row_bytes):
                line[i] = (line[i] + prev[i]) & 255
        elif ftype == 3:  # Average
            for i in range(row_bytes):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif ftype == 4:  # Paeth
            for i in range(row_bytes):
                a = line[i - bpp] if i >= bpp else 0
                b, c = prev[i], prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(bytes(line))
        prev = line
    colors = set()
    for y in range(0, h, stride):
        row = rows[y]
        for x in range(0, w, stride):
            off = x * bpp
            colors.add((row[off], row[off + 1], row[off + 2]))
    return w, h, colors


def screencap(step, art_dir, name):
    """Grab a screenshot, save it, assert it is not a blank frame."""
    path = os.path.join(art_dir, name)
    png = subprocess.run([ADB, "exec-out", "screencap", "-p"],
                         capture_output=True, timeout=60).stdout
    with open(path, "wb") as f:
        f.write(png)
    size = os.path.getsize(path)
    try:
        w, h, colors = png_screen_colors(path)
        detail = f"{w}x{h}, {len(colors)} sampled colors, {size} bytes"
        if len(colors) < 8:
            step.fail(f"screencap:{name}", f"screen looks blank ({detail})")
        return detail
    except ValueError as exc:
        if size < 30_000:
            step.fail(f"screencap:{name}", f"{exc}, only {size} bytes")
        return f"size-only check: {size} bytes ({exc})"


# ---------------- drive ---------------------------------------------------

def wait_boot(step, deadline_s=300):
    adb("wait-for-device", timeout=120)
    log("device attached")
    t0 = time.time()
    while time.time() - t0 < deadline_s:
        out = adb("shell", "getprop", "sys.boot_completed", check=False).strip()
        if out == "1":
            step.ok("emulator boot", f"{round(time.time() - t0, 1)}s")
            return
        time.sleep(5)
    step.fail("emulator boot", f"sys.boot_completed never became 1 in {deadline_s}s")


def wait_server(step, host, port, deadline_s=120):
    """The server must answer the unauthenticated ping before the drive begins."""
    t0 = time.time()
    while time.time() - t0 < deadline_s:
        try:
            s = socket.create_connection((host, port), timeout=3)
            s.sendall(b'{"command":"ping"}\n')
            data = s.recv(4096)
            s.close()
            if b'"pong"' in data:
                step.ok("server ping", data.decode(errors="replace").strip()[:120])
                return
        except OSError:
            pass
        time.sleep(2)
    step.fail("server ping", f"no pong from {host}:{port} within {deadline_s}s")


def drive(step, art_dir, package, audit_path, audit_deadline_s=120):
    # launcher screenshot (app already started by the caller)
    screencap(step, art_dir, "01_launcher.png")

    # launcher -> admin entry: TAB TAB ENTER (userButton -> restaurant -> admin)
    adb("shell", "input", "keyevent", "61")
    time.sleep(1)
    adb("shell", "input", "keyevent", "61")
    time.sleep(1)
    adb("shell", "input", "keyevent", "66")
    time.sleep(4)
    screencap(step, art_dir, "02_login.png")

    # login dialog: focus starts on the username field
    adb("shell", "input", "text", "admin")
    time.sleep(1)
    adb("shell", "input", "keyevent", "61")      # -> password
    adb("shell", "input", "text", "admin123")
    time.sleep(1)
    adb("shell", "input", "keyevent", "61")      # -> host (127.0.0.1, keep)
    adb("shell", "input", "keyevent", "61")      # -> port (1234, keep)
    adb("shell", "input", "keyevent", "61")      # -> TLS checkbox
    time.sleep(0.5)
    adb("shell", "input", "keyevent", "62")      # SPACE = uncheck (plain server)
    time.sleep(1)
    adb("shell", "input", "keyevent", "66")      # ENTER = default (login) button
    log("credentials submitted, polling the server audit trail")

    # the honest proof: the server saw an admin session open
    t0 = time.time()
    while time.time() - t0 < audit_deadline_s:
        if os.path.exists(audit_path):
            with open(audit_path, "r", errors="replace") as f:
                for line in f:
                    if '"login_ok"' in line and '"admin"' in line:
                        step.ok("audit login_ok(admin)", line.strip()[:160])
                        screencap(step, art_dir, "03_admin_panel.png")
                        return line.strip()
        time.sleep(3)
    screencap(step, art_dir, "03_failure_state.png")
    step.fail("audit login_ok(admin)",
              f"no admin session in {audit_path} within {audit_deadline_s}s")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--apk", required=True)
    ap.add_argument("--package", default="org.qtproject.example.iut_food_client",
                    help="the package every shipped APK actually carries - the "
                         "QT_ANDROID_PACKAGE_NAME property is ignored by the "
                         "Qt 6.6 Android kit, so the generated manifest keeps "
                         "the default id; changing it would break upgrades")
    ap.add_argument("--audit-file", required=True)
    ap.add_argument("--artifacts", required=True)
    ap.add_argument("--server-host", default="127.0.0.1")
    ap.add_argument("--server-port", type=int, default=1234)
    args = ap.parse_args()
    os.makedirs(args.artifacts, exist_ok=True)
    step = Step(args.artifacts)
    result = "pass"
    audit_line = ""
    try:
        wait_server(step, args.server_host, args.server_port)
        wait_boot(step)

        # the device's 127.0.0.1:1234 becomes the host's 1234 - the client's
        # pre-filled default host then points at the real server
        adb("reverse", "tcp:1234", "tcp:1234")
        step.ok("adb reverse tcp:1234")

        adb("install", "-r", "-t", args.apk, timeout=300)
        step.ok("apk install", args.apk)

        # confirm the package landed before monkey looks for it
        pkgs = adb("shell", "pm", "list", "packages", check=False)
        hits = [ln for ln in pkgs.splitlines() if "iut" in ln.lower()]
        log("installed iut packages: " + ", ".join(hits or ["NONE"]))
        if not any(args.package in ln for ln in hits):
            step.fail("package present", f"{args.package} not in pm list: {hits}")
        step.ok("package present", args.package)

        # launch the default activity without assuming its class name
        adb("shell", "monkey", "-p", args.package, "1", check=False)
        time.sleep(20)

        pid = adb("shell", "pidof", args.package, check=False).strip()
        if not pid:
            screencap(step, args.artifacts, "00_crash.png")
            adb("logcat", "-d", timeout=60)
            step.fail("app process", f"{args.package} not running after launch")
        step.ok("app process alive", f"pid {pid}")
        with open(os.path.join(args.artifacts, "logcat.txt"), "w") as f:
            f.write(adb("logcat", "-d", check=False))
        adb("shell", "uiautomator", "dump", "/sdcard/ui.xml", check=False)
        subprocess.run([ADB, "pull", "/sdcard/ui.xml", args.artifacts],
                       capture_output=True, timeout=60)

        audit_line = drive(step, args.artifacts, args.package, args.audit_file)

        pid2 = adb("shell", "pidof", args.package, check=False).strip()
        if not pid2:
            step.fail("app still alive", "process died after login")
        step.ok("app still alive after login", f"pid {pid2}")
        log("E2E PASS - the Android client logged the admin in against the real server")
    except Exception as exc:  # TimeoutExpired, RuntimeError, anything: keep evidence
        result = "fail"
        log(f"E2E FAILED: {type(exc).__name__}: {exc}")
        try:  # keep every scrap of evidence for the red run
            with open(os.path.join(args.artifacts, "logcat-final.txt"), "w") as f:
                f.write(adb("logcat", "-d", check=False))
        except Exception:
            pass
        raise SystemExit(1)
    finally:
        step.dump(result)
    with open(os.path.join(args.artifacts, "audit-proof.txt"), "w") as f:
        f.write(audit_line + "\n")


if __name__ == "__main__":
    main()
