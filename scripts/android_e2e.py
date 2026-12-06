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


# ---------------- a11y-driven drive ---------------------------------------
#
# The first drive attempt typed blind: TAB/ENTER choreography with fixed
# sleeps - and the login dialog took longer than 4s to open on the cold
# emulator, so every `input text` landed on the launcher and the final
# ENTER submitted empty fields (the failure screenshot showed the
# validation message + untouched fields).  The Qt a11y bridge on Android
# exposes the whole widget tree to `uiautomator dump` (launcher buttons,
# dialog fields, checkboxes all appear as View$VirtualChild nodes with
# content-desc), so the drive now reads the real UI state before every
# tap and verifies every effect.  No blind key events, no fixed sleeps.

import re
import xml.etree.ElementTree as ET


def dump_ui(art_dir=None, name=None, tries=3):
    """Return the a11y XML as text; uiautomator occasionally fails on a
    busy UI, so retry.  Optionally archive the dump as evidence."""
    last = ""
    for _ in range(tries):
        adb("shell", "uiautomator", "dump", "/sdcard/ui.xml", check=False)
        last = adb("shell", "cat", "/sdcard/ui.xml", check=False)
        if "hierarchy" in last:
            break
        time.sleep(2)
    if art_dir and name:
        with open(os.path.join(art_dir, name), "w") as f:
            f.write(last)
    return last


def parse_nodes(xml):
    out = []
    try:
        for n in ET.fromstring(xml).iter("node"):
            out.append({
                "cls": n.get("class") or "",
                "text": n.get("text") or "",
                "desc": n.get("content-desc") or "",
                "bounds": n.get("bounds") or "",
                "clickable": n.get("clickable") == "true",
                "focusable": n.get("focusable") == "true",
                "focused": n.get("focused") == "true",
                "checkable": n.get("checkable") == "true",
                "checked": n.get("checked") == "true",
            })
    except ET.ParseError:
        pass  # a partial dump is worse than an empty one
    return out


def center(bounds):
    m = re.findall(r"\[(\d+),(\d+)\]", bounds)
    if len(m) != 2:
        return None
    (x1, y1), (x2, y2) = (int(v) for v in m[0]), (int(v) for v in m[1])
    return (x1 + x2) // 2, (y1 + y2) // 2


def find_field(nodes, needle):
    """The widest focusable node whose desc/text carries the placeholder."""
    cand = [n for n in nodes
            if n["focusable"] and needle in (n["desc"] + " " + n["text"])]
    if not cand:
        return None
    return max(cand, key=lambda n: len(n["bounds"]))


def wait_ui(step, pred, what, deadline_s=60, art_dir=None):
    t0 = time.time()
    xml = ""
    while time.time() - t0 < deadline_s:
        xml = dump_ui(art_dir, f"dump_{what.replace(' ', '_')}.xml")
        if pred(parse_nodes(xml), xml):
            step.ok(f"ui:{what}", f"{round(time.time() - t0, 1)}s")
            return True
        time.sleep(3)
    if art_dir:
        # Capture the actual screen before Step.fail raises and aborts the drive.
        screencap(step, art_dir, f"failure_{what.replace(' ', '_')}.png")
    step.fail(f"ui:{what}", f"condition not met within {deadline_s}s")
    return False


def tap_node(step, nodes, pred, what, verify_pred=None, tries=3):
    """Tap the first node matching pred; optionally verify the effect by
    re-dumping and applying verify_pred to the fresh node list."""
    for attempt in range(1, tries + 1):
        hits = [n for n in nodes if pred(n)]
        if not hits:
            time.sleep(2)
            nodes = parse_nodes(dump_ui())
            continue
        c = center(hits[0]["bounds"])
        if not c:
            time.sleep(2)
            nodes = parse_nodes(dump_ui())
            continue
        adb("shell", "input", "tap", str(c[0]), str(c[1]))
        log(f"tapped {what} at {c} (attempt {attempt})")
        time.sleep(2.5)
        fresh = parse_nodes(dump_ui())
        if verify_pred is None or verify_pred(fresh):
            step.ok(f"tap:{what}", f"at {c}")
            return True
    step.fail(f"tap:{what}", "never verified")
    return False


# ---------------- device-side ground truth ---------------------------------

def probe_reverse_path(art_dir):
    """Prove the adb reverse mapping end to end: a real ping typed into
    nc ON the device, through the reverse, against the host server.
    Returns True on pong, False when there is no nc or no pong."""
    has_nc = subprocess.run([ADB, "shell", "command", "-v", "nc"],
                            capture_output=True, text=True, timeout=15)
    if not has_nc.stdout.strip():
        log("SKIP device-side reverse probe: nc is not installed on this emulator")
        with open(os.path.join(art_dir, "reverse_probe.txt"), "w") as f:
            f.write("SKIP: nc is not available on this Android image; "
                    "the app login audit remains the end-to-end network proof.\n")
        return None
    cmd = 'printf \'%s\\n\' \'{"command":"ping"}\' | nc 127.0.0.1 1234'
    r = subprocess.run([ADB, "shell", cmd], capture_output=True, text=True,
                       timeout=25)
    out = (r.stdout or r.stderr).strip()
    log(f"device-side ping probe through adb reverse: {out[:140]!r}")
    with open(os.path.join(art_dir, "reverse_probe.txt"), "w") as f:
        f.write(out)
    return '"pong"' in out


def server_evidence(art_dir):
    """Both ends' logs when the session dies between them: the server
    container's own log (connections? login attempts?) and the APK's
    declared permissions (a missing INTERNET kills QtNetwork silently)."""
    try:
        r = subprocess.run(["docker", "logs", "--tail", "80", "iut-e2e-server"],
                           capture_output=True, text=True, timeout=30)
        with open(os.path.join(art_dir, "server_logs.txt"), "w") as f:
            f.write((r.stdout or "") + (r.stderr or ""))
        log("server log tail: " + ((r.stdout or r.stderr).strip()[-500:]))
    except Exception as exc:
        log(f"docker logs unavailable: {exc}")
    home = os.environ.get("ANDROID_HOME")
    if home:
        bt = os.path.join(home, "build-tools")
        if os.path.isdir(bt):
            newest = sorted(os.listdir(bt))[-1]
            aapt = os.path.join(bt, newest, "aapt")
            apk = os.path.join(art_dir, "..", "client-e2e-signed.apk")
            r = subprocess.run([aapt, "dump", "permissions", apk],
                               capture_output=True, text=True, timeout=30)
            log(f"apk permissions: {(r.stdout or r.stderr).strip()[:400]}")
            with open(os.path.join(art_dir, "apk_permissions.txt"), "w") as f:
                f.write((r.stdout or "") + (r.stderr or ""))

def audit_ok(path=None):
    """The server's own verdict: a login_ok for admin in the audit trail,
    or None when it has not landed (yet)."""
    if not path or not os.path.exists(path):
        return None
    with open(path, "r", errors="replace") as f:
        for line in f:
            if '"login_ok"' in line and '"admin"' in line:
                return line.strip()
    return None


def pull_device_db(package, art_dir):
    """Pull the app's own sqlite database and dump its users table.

    The APK is a release-mode build (not debuggable, so run-as refuses)
    - but the google_apis emulator image lets adb become root.  Returns
    the users rows, or None when the database could not be reached.
    """
    adb("root", check=False, timeout=60)
    time.sleep(3)
    adb("wait-for-device", timeout=60)
    ls = adb("shell", "ls", "-la", f"/data/user/0/{package}/files/", check=False)
    log(f"app files dir: {ls.strip()[:600]}")
    # all three pieces: sqlite keeps fresh commits in the -wal sidecar,
    # so the main file alone reads as an empty shell ("no such table")
    for suffix in ("", "-wal", "-shm"):
        adb("shell", "cp", f"/data/user/0/{package}/files/iut_food.db{suffix}",
            f"/sdcard/iut_e2e.db{suffix}", check=False)
        adb("pull", f"/sdcard/iut_e2e.db{suffix}",
            os.path.join(art_dir, f"iut_food_e2e.db{suffix}"), check=False)
    dbp = os.path.join(art_dir, "iut_food_e2e.db")
    if os.path.exists(dbp) and os.path.getsize(dbp) > 0:
        import sqlite3
        try:
            con = sqlite3.connect(dbp)
            users = con.execute(
                "SELECT username, role, is_active, is_approved FROM users"
            ).fetchall()
            log(f"on-device users table: {users}")
            con.close()
            return users
        except sqlite3.Error as exc:
            log(f"could not read the pulled db: {exc}")
    else:
        log("the on-device database could not be pulled")
    return None


def drive(step, art_dir, package, audit_path, audit_deadline_s=120):
    screencap(step, art_dir, "01_launcher.png")

    # launcher -> admin entry: tap the third button, verified by its desc
    def admin_btn(nodes, _xml=None):
        # "پنل مدیریت" is the adjacent descriptive QLabel, not the button.
        # The actual clickable control is labelled "ورود مدیر" in mainwindow.ui.
        return any("ورود مدیر" in (n["desc"] + n["text"]) and n["clickable"]
                   for n in nodes)

    # the dialog may take a while on the cold emulator - wait for the field
    def dialog_open(nodes, xml):
        return any("نام کاربری" in (n["desc"] + n["text"]) for n in nodes)

    def open_admin_dialog(tag=""):
        """Launcher -> admin entry -> login dialog.  Used for the first
        attempt AND after the recovery relaunch: a relaunched app starts
        on the launcher, and the recovery used to start TAB-walking for
        the password field right there - it could never find it ("never
        focused within 14 TABs"), so the recovery path itself always
        failed the first time it was actually needed."""
        if not wait_ui(step, admin_btn, f"launcher ready{tag}", 90):
            screencap(step, art_dir, f"02_no_launcher{tag}.png")
            return False
        xml = dump_ui(art_dir, f"dump_launcher{tag}.xml")
        tap_node(step, parse_nodes(xml),
                 lambda n: "ورود مدیر" in (n["desc"] + n["text"]) and n["clickable"],
                 f"admin entry{tag}")
        # Keep evidence immediately after the tap, even if the dialog never opens.
        screencap(step, art_dir, f"02_after_admin_tap{tag}.png")
        if not wait_ui(step, dialog_open, f"login dialog{tag}", 90):
            screencap(step, art_dir, f"02_no_dialog{tag}.png")
            return False
        screencap(step, art_dir, f"02_login{tag}.png")
        return True

    if not open_admin_dialog():
        return ""

    # Gboard stays ACTIVE, and the fields are reached by TAB navigation,
    # never by tapping.  Fifteen runs of evidence: with TAB focus (run 11)
    # the injected text landed verbatim three times in a row, while every
    # tap-then-type variant lost exactly the first keystroke ("dmina") -
    # the touch-focus transition eats one event, with or without the IME,
    # with or without a sacrificial char.  So the drive reads the a11y
    # tree, TAB-walks until the target widget reports focused=true, and
    # only then types or presses SPACE.

    def tab_to(needle, what, max_tabs=14, want_checked=None):
        """Walk the focus chain with TAB until the widget matching needle
        is focused.  want_checked filters checkboxes by their state."""
        for i in range(max_tabs + 1):
            nodes = parse_nodes(dump_ui(art_dir, f"dump_walk_{what}_{i}.xml"))
            hits = [n for n in nodes
                    if n["focusable"] and needle in (n["desc"] + " " + n["text"])
                    and (want_checked is None or n["checkable"])]
            if hits and hits[0]["focused"] \
                    and (want_checked is None or hits[0]["checked"] == want_checked):
                step.ok(f"focus:{what}", f"focused after {i} TABs")
                return True
            adb("shell", "input", "keyevent", "61")  # TAB
            time.sleep(1)
        step.fail(f"focus:{what}", f"never focused within {max_tabs} TABs")
        return False

    def type_field(needle, text, what):
        tab_to(needle, what)
        # one character per adb command, pipeline drains between them -
        # run 18 proved that separate multi-char commands can interleave
        # their async injections ("nadmmi"), so we serialize at the char
        # level
        for ch in text:
            adb("shell", "input", "text", ch)
            time.sleep(0.45)
        time.sleep(1.2)
        fresh = dump_ui(art_dir, f"dump_after_{what}.xml")
        # honest check: the FIELD node's own text - the hint label carries
        # the same words (account sample: admin / admin123) and must not
        # count as proof; the bridge may simply not mirror field text
        fnodes = [n for n in parse_nodes(fresh)
                  if n["focusable"] and needle in (n["desc"] + " " + n["text"])]
        if fnodes and text in fnodes[0]["text"]:
            step.ok(f"type:{what}", f"field node holds '{text}'")
        else:
            log(f"type:{what}: a11y does not mirror field text - the typed "
                f"content is confirmed by the dialog's verdict later")

    # The one known quirk: the first typing after the dialog open loses a
    # character when a uiautomator dump sits between the open and the
    # typing (Gboard's composing handshake resets) - so the username is
    # typed IMMEDIATELY, before any dump.  The password and TLS flows TAB
    # in afterwards and have been loss-free in every run.  The verdict
    # listener + a second full attempt remain as the safety net.
    def audit_ok():
        return globals()['audit_ok'](audit_path)

    def fill_and_submit(fill_username=True, fill_password=True):
        """Walk, type, uncheck TLS, submit, read the dialog's verdict.
        Returns 'accepted', 'empty', 'rejected' or 'unknown'."""
        if fill_username:
            # the dialog's initial focus IS the username field (0 TABs in
            # every run) and the typing must precede any a11y dump - see
            # the block comment above fill_and_submit
            time.sleep(2)
            adb("shell", "input", "text", "admin")
            time.sleep(1.5)
        tab_to("رمز عبور", "password")
        if fill_password:
            for ch in "admin123":
                adb("shell", "input", "text", ch)
                time.sleep(0.4)
        # TLS checkbox: the demo server is plain TCP.  TAB-walk to the
        # CHECKED checkbox and press SPACE on it, verified by the flip.
        def checked_cb(nodes):
            return [n for n in nodes if n["checkable"] and n["checked"]]
        if checked_cb(parse_nodes(dump_ui())):
            tab_to("رمزگذاری", "TLS checkbox", want_checked=True)
            adb("shell", "input", "keyevent", "62")  # SPACE toggles
            time.sleep(1.5)
            if checked_cb(parse_nodes(dump_ui())):
                adb("shell", "input", "keyevent", "62")
                time.sleep(1.5)
            if checked_cb(parse_nodes(dump_ui())):
                step.fail("TLS uncheck", "checkbox never went unchecked")
            step.ok("TLS uncheck", "checkbox is off")
        else:
            step.ok("TLS uncheck", "already off")
        dump_ui(art_dir, "dump_before_login.xml")
        adb("shell", "input", "keyevent", "66")  # ENTER = default button
        time.sleep(1.5)
        step.ok("login submit", "ENTER on the default button")
        # the dialog says exactly what went wrong - listen to its verdict
        v_t0 = time.time()
        while time.time() - v_t0 < 25:
            # the audit outranks the pixels: a server-side login_ok is the
            # success proof, even mid-dialog-closing dump churn
            ok = audit_ok()
            if ok:
                step.ok("dialog accepted", "audit already carries the login")
                return "accepted"
            xml = dump_ui()
            if "ورود ناموفق بود" in xml:
                return "rejected"
            if "وارد کنید" in xml:
                return "empty"
            if "نام کاربری" not in xml:
                # the dialog is gone - accepted; the server session opens
                step.ok("dialog accepted", "local login passed, session opening")
                return "accepted"
            time.sleep(3)
        # 25s of ambiguous pixels: the audit decides (the dialog may have
        # closed while the dumps were churning)
        ok = audit_ok()
        if ok:
            step.ok("dialog accepted", "audit carries the login despite the "
                    "ambiguous screen state")
            return "accepted"
        return "unknown"

    def clear_field(needle, what):
        """TAB-focus selects the content (Qt desktop semantics) - DEL it
        away with single, spaced backspaces (no storm: separate commands
        arrive in order when given drain gaps)."""
        tab_to(needle, what)
        for _ in range(12):
            adb("shell", "input", "keyevent", "67")
            time.sleep(0.3)

    verdict = fill_and_submit()
    if verdict != "accepted":
        # the audit outranks everything: if the server already logged the
        # admin session, the first attempt DID succeed (the screen state
        # was just ambiguous) - jump straight to the success path
        ok = audit_ok()
        if ok:
            screencap(step, art_dir, "03_admin_panel.png")
            log("first attempt had actually succeeded - the audit proves it")
            return ok

        # recovery: restart the app with a pre-seeded settings file.  The
        # dialog remembers the last successful username (logindialog.cpp
        # reads login/last_username) - with the ini in place the username
        # field prefills itself and the driver only types the password,
        # whose TAB-focused injection has been clean in every run.  Two
        # candidate ini paths, because Qt's Android QSettings location is
        # version-dependent.
        log(f"first attempt verdict: {verdict} - restarting the app with a "
            f"pre-seeded login/last_username ini")
        screencap(step, art_dir, "03_first_attempt.png")
        adb("shell", "am", "force-stop", package, check=False)
        time.sleep(2)
        ini = "[connection]\nhost=127.0.0.1\nport=1234\ntls=false\n" \
              "tlsTrust=false\n\n[login]\nlast_username=admin\n"
        for base in ("files/settings", "files"):
            adb("shell", "mkdir", "-p", f"/data/user/0/{package}/{base}/IUT",
                check=False)
            r = adb("shell", f"printf '{ini}' > "
                    f"'/data/user/0/{package}/{base}/IUT/IUT-Food.ini'",
                    check=False)
            log(f"ini write {base}: {(r or '').strip()[:80]}")
        found = adb("shell", "find", f"/data/user/0/{package}", "-name",
                    "*.ini", check=False)
        log(f"ini files on device now: {found.strip()[:300]}")
        adb("shell", "monkey", "-p", package, "1", check=False)
        time.sleep(20)
        pid = adb("shell", "pidof", package, check=False).strip()
        if not pid:
            screencap(step, art_dir, "03_relaunch_crash.png")
            step.fail("app relaunch", "process died after the restart")
        step.ok("app relaunched", f"pid {pid}")

        # the relaunched app is back on the launcher: open the admin
        # dialog again before touching any field
        if not open_admin_dialog(" (relaunch)"):
            step.fail("relaunch dialog", "the admin login dialog never reopened")

        # attempt 2: username comes from the prefill - only the password
        verdict = fill_and_submit(fill_username=False, fill_password=True)
        if verdict == "empty":
            # the ini path was wrong and the username field is empty -
            # fall back to typing it at the initial focus, leaving the
            # already-correct password untouched
            log("prefill did not take - typing the username at initial focus")
            verdict = fill_and_submit(fill_username=True, fill_password=False)
    if verdict != "accepted":
        screencap(step, art_dir, "03_failure_state.png")
        dump_ui(art_dir, "dump_failure.xml")
        users = pull_device_db(package, art_dir)
        # the decisive fork: an empty users table means the on-device demo
        # seeding failed - a product bug.  A populated table points at the
        # injected text being transformed en route.
        if users is not None and not users:
            step.fail("local login",
                      "the on-device users table is EMPTY - demo seeding "
                      "failed on Android; the injected text never got a "
                      "chance to be right")
        step.fail("local login",
                  f"both attempts rejected locally (final verdict: {verdict}) "
                  f"- see the failure screenshot for the exact field contents")

    # the honest proof: the server saw an admin session open
    t0 = time.time()
    reached_server = False
    while time.time() - t0 < audit_deadline_s:
        if os.path.exists(audit_path):
            with open(audit_path, "r", errors="replace") as f:
                for line in f:
                    if '"login_ok"' in line and '"admin"' in line:
                        step.ok("audit login_ok(admin)", line.strip()[:160])
                        screencap(step, art_dir, "03_admin_panel.png")
                        return line.strip()
                    if '"login_' in line:
                        reached_server = True  # the request DID arrive
        time.sleep(3)
    screencap(step, art_dir, "03_failure_state.png")
    dump_ui(art_dir, "dump_failure.xml")
    # when the dialog accepted but the audit stayed silent, the question is
    # WHERE the session died - collect both ends' evidence
    server_evidence(art_dir)
    if not reached_server:
        step.fail("audit login_ok(admin)",
                  "the dialog accepted the local login but the server's audit "
                  "trail shows NO login attempt at all - the client's TCP "
                  "session never reached the server (see server_logs.txt, "
                  "apk permissions and the reverse-path probe)")
    step.fail("audit login_ok(admin)",
              f"the server saw login attempts but no successful admin session "
              f"in {audit_path} within {audit_deadline_s}s")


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

        # go root FIRST: adb root restarts adbd, and an adbd restart wipes
        # every adb reverse mapping - the run 21 server log showed the app
        # never reaching the server because the relay had been dropped by
        # the root call that came after the reverse.  Root now, then map.
        pull_device_db(args.package, args.artifacts)

        # the device's 127.0.0.1:1234 becomes the host's 1234 - the client's
        # pre-filled default host then points at the real server
        adb("reverse", "tcp:1234", "tcp:1234")
        step.ok("adb reverse tcp:1234")

        # pre-flight: prove the reverse path from the DEVICE side, exactly
        # the route the app is about to take
        reverse_probe = probe_reverse_path(args.artifacts)
        if reverse_probe is True:
            step.ok("reverse-path probe", "device ping reached the server")
        elif reverse_probe is False:
            log("WARNING: device-side ping did not receive a pong; "
                "the app login audit will determine whether the route works")
        else:
            log("device-side reverse probe skipped; app login audit will "
                "provide the end-to-end network proof")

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

        # seeding ground truth before any typing happens: if the on-device
        # users table is empty, the injected credentials can never be right
        # (the pull itself already happened above - this is the verdict)
        users = None
        dbp = os.path.join(args.artifacts, "iut_food_e2e.db")
        if os.path.exists(dbp) and os.path.getsize(dbp) > 0:
            import sqlite3
            try:
                con = sqlite3.connect(dbp)
                users = con.execute(
                    "SELECT username, role, is_active, is_approved FROM users"
                ).fetchall()
                con.close()
            except sqlite3.Error:
                pass
        if users is not None and not users:
            screencap(step, args.artifacts, "00_empty_users.png")
            step.fail("demo seeding", "the on-device users table is EMPTY - "
                      "seedDemoData produced no admin on Android")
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
