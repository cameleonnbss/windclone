#!/usr/bin/env python3
"""End-to-end QEMU test for WindClone's desktop applications.

Boots the ISO, signs in, and drives the real applications with PS/2 keys and
mouse packets through QEMU: Photos (PNG and JPEG), the text viewer, the
calculator, Notepad (write, save, reopen, save again), Explorer (properties),
and Settings (theme, clock adjustment, volume, account rename). Captures a
screenshot of each main window in /tmp/wc-app-*.png, then reboots on the same
disk and checks that volume, clock offset and account name persisted.

Usage: apps-test.py windclone.iso [disk-image]
SPDX-License-Identifier: MIT
"""
import importlib.util
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG1, MON1, QMP1 = "/tmp/wc-apps-1.log", "/tmp/wc-apps-1-mon", "/tmp/wc-apps-1-qmp"
LOG2, MON2, QMP2 = "/tmp/wc-apps-2.log", "/tmp/wc-apps-2-mon", "/tmp/wc-apps-2-qmp"


def spawn(iso, disk, log, mon, qmp):
    for f in (log, mon, qmp):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk,
           "-m", "512", "-display", "none", "-no-reboot",
           "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
           "-serial", "file:%s" % log,
           "-monitor", "unix:%s,server,nowait" % mon,
           "-qmp", "unix:%s,server,nowait" % qmp]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def read_log(log):
    try:
        return open(log, errors="replace").read()
    except OSError:
        return ""


def wait_serial(log, pattern, timeout=90, after=0):
    for _ in range(timeout * 4):
        txt = read_log(log)
        m = re.search(pattern, txt[after:])
        if m:
            return after + m.start(), m
        time.sleep(0.25)
    raise SystemExit("serial never said %s (%s)\n--- tail ---\n%s"
                     % (pattern, log, read_log(log)[-1500:]))


def boot(iso, disk, log, mon, qmp):
    proc = spawn(iso, disk, log, mon, qmp)
    wait_serial(log, r"gfx: desktop composited (\d+)x(\d+)", 120)
    txt = read_log(log)
    mm = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(mm.group(1)), int(mm.group(2))
    m = qd.Monitor(mon)
    m.qmp = qd.Qmp(qmp)
    oobe = "wm: oobe activated" in read_log(log) and "wm: oobe complete" not in read_log(log)
    if oobe:
        m.key("ret")
        wait_serial(log, r"wm: oobe complete", 30)
    # A fresh OOBE opens the session straight away; an existing disk shows the
    # sign-in screen. Wait for either one instead of always demanding login.
    direct = False
    for _ in range(480):
        txt = read_log(log)
        if "wm: login ready" in txt:
            break
        if "wm: oobe session" in txt:
            direct = True
            break
        time.sleep(0.25)
    else:
        raise SystemExit("serial never said wm: login ready or wm: oobe session (%s)" % log)
    if not direct:
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        m.click(lx + 455, ly + 175)
        wait_serial(log, r"wm: login layout qwerty", 30)
        m.key("ret")
        wait_serial(log, r"wm: login session", 30)
    time.sleep(1.5)
    return proc, W, H, m


def shutdown(m, W, H, log):
    qd.LOG = log
    open_start(m, log)
    m.click(qd.menu_x() + 600 - 35, qd.menu_pinned_show_y(H))
    wait_serial(log, r"wm: power menu opened", 30)
    try:
        m.click(W - 117, H - 81)
    except BrokenPipeError:
        pass
    # The power menu opens a confirmation dialog; "Oui" answers it.
    time.sleep(0.6)
    m.key("y")
    wait_serial(log, r"power: shutdown requested|power: ACPI S5", 30)


def quit(proc, mon, qmp, m):
    try:
        m.close()
        if m.qmp is not None:
            m.qmp.close()
    except Exception:
        pass
    try:
        s = socket.socket(socket.AF_UNIX); s.settimeout(2)
        s.connect(mon); s.recv(4096); s.sendall(b"quit\n"); s.close()
    except OSError:
        pass
    try:
        proc.wait(timeout=8)
    except subprocess.TimeoutExpired:
        proc.kill()
    time.sleep(0.5)


def tile_xy(W, H, index):
    """Centre of pinned Start-menu tile `index` (4 columns, 3 rows)."""
    left = max(8, (W - 600) // 2)
    # Height from startmenu.c: header 52 + 26 + grid (3*88 + 2*6) + 28 + 3*32
    # + 10 + frequency 76 + 34 + footer 48 = 646.
    height = 52 + 26 + (3 * 88 + 2 * 6) + 28 + 3 * 32 + 10 + 76 + 34 + 48
    top = max(4, H - 48 - 8 - height)
    grid_x = left + (600 - (4 * 120 + 3 * 6)) // 2
    col, row = index % 4, index // 4
    return grid_x + col * 126 + 60, top + 52 + 26 + row * 94 + 44


def open_start(m, log, tries=6):
    """Click Start until the menu reports open; the previous window may still
    be finishing its close animation when the click lands."""
    mark = len(read_log(log))
    for _ in range(tries):
        mark = len(read_log(log))
        m.click(*qd.start_button())
        for _ in range(40):
            if "wm: start menu opened" in read_log(log)[mark:]:
                return mark
            time.sleep(0.1)
        time.sleep(0.4)
    wait_serial(log, r"wm: start menu opened", 30, after=mark)
    return mark


def open_pin(m, log, W, H, index, marker):
    mark = open_start(m, log)
    x, y = tile_xy(W, H, index)
    m.click(x, y)
    wait_serial(log, marker, 30, after=mark)


def main():
    if len(sys.argv) < 2:
        print("usage: apps-test.py <iso> [disk]", file=sys.stderr)
        sys.exit(2)
    iso = sys.argv[1]
    disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-apps-disk.img"
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk, LOG1, MON1, QMP1)
    qd.LOG = LOG1

    # --- Terminal: Photos (PNG + JPEG) and the text viewer ---------------
    tw = min(600, W - 40)
    tx, ty = W - tw - 48, H - 48 - 380 - 60
    m.click(tx + tw // 2, ty + 16)
    time.sleep(0.4)
    mark = len(read_log(LOG1))
    m.type_text("imgview /src/logo.png\n")
    wait_serial(LOG1, r"imgview: format png 64x48", 30, after=mark)
    wait_serial(LOG1, r"imgview: image 64x48 digest 0x909bed6d", 30, after=mark)
    wait_serial(LOG1, r"shell: imgview exited with 0", 30, after=mark)
    m.shot("/tmp/wc-app-photos.png")

    mark = len(read_log(LOG1))
    m.type_text("imgview /src/photo.jpg\n")
    wait_serial(LOG1, r"imgview: format jpeg 64x48", 30, after=mark)
    wait_serial(LOG1, r"imgview: image 64x48 digest 0x39f666df", 30, after=mark)
    wait_serial(LOG1, r"shell: imgview exited with 0", 30, after=mark)

    mark = len(read_log(LOG1))
    m.type_text("view /docs/lisez-moi.txt\n")
    wait_serial(LOG1, r"view: opened /docs/lisez-moi.txt", 30, after=mark)
    wait_serial(LOG1, r"view: highlighted", 30, after=mark)
    m.shot("/tmp/wc-app-view.png")
    m.key("ctrl-q")
    wait_serial(LOG1, r"view: quit", 30, after=mark)

    # --- Calculator: real arithmetic from the keyboard -------------------
    open_pin(m, LOG1, W, H, 0, r"shell: launched 'calc' from the start menu")
    mark = len(read_log(LOG1))
    m.type_text("12+30\n")
    wait_serial(LOG1, r"calc: 12 \+ 30 = 42", 30, after=mark)
    mark = len(read_log(LOG1))
    m.type_text("7*6\n")
    wait_serial(LOG1, r"calc: 7 \* 6 = 42", 30, after=mark)
    m.shot("/tmp/wc-app-calc.png")
    cx, cy = qd.title_button((200, 80, 360, 520), 2)
    m.click(cx, cy)
    time.sleep(0.8)

    # --- Notepad: type, save, new, reopen, edit, save again --------------
    open_pin(m, LOG1, W, H, 5, r"shell: launched 'note' from the start menu")
    time.sleep(0.4)
    m.type_text("bonjour")
    mark = len(read_log(LOG1))
    m.key("ctrl-s")
    time.sleep(0.4)
    m.type_text("/tmp/apps.txt\n")
    wait_serial(LOG1, r"wm: notewin saved /tmp/apps\.txt", 30, after=mark)
    time.sleep(0.8)
    m.shot("/tmp/wc-app-notepad.png")
    mark = len(read_log(LOG1))
    m.key("ctrl-n")
    time.sleep(0.3)
    m.key("ctrl-o")
    time.sleep(0.4)
    m.type_text("/tmp/apps.txt\n")
    wait_serial(LOG1, r"wm: notewin opened /tmp/apps\.txt 7 bytes", 30, after=mark)
    m.type_text("!")
    mark = len(read_log(LOG1))
    m.key("ctrl-s")
    wait_serial(LOG1, r"wm: notewin saved /tmp/apps\.txt", 30, after=mark)
    nx, ny = qd.title_button((120, 60, 700, 500), 2)
    m.click(nx, ny)
    time.sleep(0.4)

    # --- Explorer: properties on a real file ------------------------------
    open_pin(m, LOG1, W, H, 1, r"wm: explorer tab")
    time.sleep(0.8)
    m.shot("/tmp/wc-app-explorer.png")
    mark = len(read_log(LOG1))
    m.right_click(500, 230)
    wait_serial(LOG1, r"wm: explorer context menu", 30, after=mark)
    m.click(560, 348)
    wait_serial(LOG1, r"wm: explorer properties ", 30, after=mark)
    m.shot("/tmp/wc-app-explorer-props.png")
    m.click(530, 462)
    wait_serial(LOG1, r"wm: explorer properties closed", 30, after=mark)

    # --- Settings: theme, clock, volume, account rename -------------------
    open_pin(m, LOG1, W, H, 2, r"wm: settings page")
    time.sleep(0.5)
    mark = len(read_log(LOG1))
    m.click(850, 505)                          # theme toggle (dark)
    wait_serial(LOG1, r"settings: theme dark", 30, after=mark)
    mark = len(read_log(LOG1))
    m.click(150, 210)                          # rail: Système
    wait_serial(LOG1, r"wm: settings page 0", 30, after=mark)
    time.sleep(0.3)
    mark = len(read_log(LOG1))
    m.click(666, 436)                          # +1 h
    wait_serial(LOG1, r"settings: time adjusted", 30, after=mark)
    mark = len(read_log(LOG1))
    m.click(724, 468)                          # volume bar ~75%
    wait_serial(LOG1, r"settings: volume set", 30, after=mark)
    wait_serial(LOG1, r"wm: volume \d+", 30, after=mark)
    mark = len(read_log(LOG1))
    m.click(150, 308)                          # rail: Comptes
    wait_serial(LOG1, r"wm: settings page 3", 30, after=mark)
    time.sleep(0.3)
    mark = len(read_log(LOG1))
    m.click(470, 415)                          # account name field
    wait_serial(LOG1, r"settings: editing account name", 30, after=mark)
    m.type_text("userPC\n")
    wait_serial(LOG1, r"settings: account name userPC", 30, after=mark)
    wait_serial(LOG1, r"settings: saved", 30, after=mark)
    m.shot("/tmp/wc-app-settings.png")

    shutdown(m, W, H, LOG1)
    quit(proc, MON1, QMP1, m)

    # --- Reboot on the same disk: the settings must come back ------------
    proc2, W2, H2, m2 = boot(iso, disk, LOG2, MON2, QMP2)
    txt = read_log(LOG2)
    for need in ("settings: loaded", "settings: clock offset 3600",
                 "wm: volume ", "shell: user userPC"):
        if need not in txt:
            raise SystemExit("settings did not persist: missing %r\n%s"
                             % (need, txt[-1500:]))
    quit(proc2, MON2, QMP2, m2)
    print("    ok: apps -> photos(png/jpeg), view, calc, notepad open/save/reopen, "
          "explorer properties, settings theme/clock/volume/name + reboot")


if __name__ == "__main__":
    main()
