#!/usr/bin/env python3
"""WindClone PE32+ / Win32 integration test (v0.1.508).

Boots the live ISO in QEMU, drives the real PS/2 keyboard through the QEMU
monitor (the same path the other scenarios use) and runs the two example PE
programs built by `make test-pe`:

  * build/apps/HelloConsole.exe — console PE32+ with imports, base relocations
    and a TLS callback, launched from the terminal with `perun`;
  * build/apps/HelloWindow.exe  — GUI PE32+ that registers a window class,
    creates and paints a window through kernel WM_PAINT upcalls, then quits;
  * HelloConsole.exe launched again through the Explorer file-open path
    (`explorer <file>`, the same handler a double-click uses).

The assertions read the kernel's serial log, not a screenshot: every marker
below is written by the PE loader, the Win32 runtime or the program's own
WriteConsoleA output, so the test proves the image really ran in ring 3.

Usage: python3 tests/test-pe.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as h  # noqa: E402

ROOT = h.ROOT
ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = "/tmp/wc-pe-test.log"
MON = "/tmp/wc-pe-mon"
QMP = "/tmp/wc-pe-qmp"


def log_text():
    try:
        with open(LOG, "r", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pat, start=0, timeout=30.0):
    rx = re.compile(pat)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(log_text(), start)
        if m:
            return m
        time.sleep(0.1)
    tail = log_text()[-1200:]
    raise SystemExit("test-pe: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, tail))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe: missing ISO %s (run make first)" % ISO)

    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    args = ["qemu-system-x86_64", "-m", "512", "-display", "none",
            "-no-reboot", "-accel", "tcg,thread=multi",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-cdrom", ISO,
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
            "-serial", "file:%s" % LOG,
            "-monitor", "unix:%s,server,nowait" % MON,
            "-qmp", "unix:%s,server,nowait" % QMP]
    qd_data = os.environ.get("QEMU_DATA_DIR", "")
    if qd_data:
        args[1:1] = ["-L", qd_data]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 10.0
        while time.time() < deadline and not os.path.exists(MON):
            time.sleep(0.05)
        qd = h.load_qd()
        mon = qd.Monitor(MON, LOG)
        mon.qmp = qd.Qmp(QMP)

        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=180.0,
                    what="desktop up")
        W, H = int(m.group(1)), int(m.group(2))
        if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
            mon.key("ret")
            require(r"wm: oobe complete", timeout=60.0, what="OOBE skipped")
        if "wm: login ready" in log_text():
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            for _ in range(4):
                mon.click(lx + 455, ly + 175)
                time.sleep(0.4)
                if "wm: login layout qwerty" in log_text():
                    break
            mon.key("ret")
            require(r"wm: login session", timeout=60.0, what="desktop session")
        require(r"boot: startup demo complete", timeout=90.0, what="boot complete")
        time.sleep(0.8)

        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)  # raise the terminal
        time.sleep(0.3)

        # ---- 1. console PE from the terminal: perun -----------------------
        print("[1] perun /apps/HelloConsole.exe arg1")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloConsole.exe arg1\n")
        require(r"pe: exit=7", start=mark, timeout=40.0, what="pe: exit=7")
        seg = log_text()[mark:]
        m = re.search(r"pe: /apps/HelloConsole\.exe PE32\+ console image (\d+) bytes, (\d+) sections, base 0x([0-9a-f]+), relocations (\d+)", seg)
        if not m:
            raise SystemExit("test-pe: loader summary line missing:\n" + seg[-1500:])
        if int(m.group(3), 16) != 0x40000000:
            raise SystemExit("test-pe: image base is 0x%s, expected 0x40000000" % m.group(3))
        if int(m.group(4)) <= 0:
            raise SystemExit("test-pe: image was not relocated")
        print("  ok  loader mapped %s sections at 0x40000000, %s relocations"
              % (m.group(2), m.group(4)))
        require(r"pe: resolved (\d+) imports from win32\.dll at 0x([0-9a-f]+)", start=mark,
                what="imports bound to win32.dll")
        require(r"pe: tls template 5 bytes, callbacks 1", start=mark,
                what="TLS directory parsed")
        require(r"user: /apps/HelloConsole\.exe pe32\+, entry 0x[0-9a-f]+, entering ring 3 with its own pages",
                start=mark, what="entry in ring 3 with its own pages")
        require(r"pe-console: tls callback attach, template ok", start=mark,
                what="TLS callback ran before entry")
        require(r"pe-console: hello from a PE32\+ program", start=mark,
                what="WriteConsoleA output")
        require(r"pe-console: cmdline=/apps/HelloConsole\.exe arg1", start=mark,
                what="GetCommandLineA")
        require(r"pe-console: relocated pointer ok", start=mark,
                what="DIR64 relocation applied")
        require(r"pe-console: heap ok", start=mark, what="HeapAlloc/HeapFree")
        require(r"pe-console: file write ok", start=mark, what="CreateFileA/WriteFile")
        require(r"pe-console: file read: PE file write", start=mark,
                what="CreateFileA/ReadFile")
        mt = require(r"pe-console: ticks (\d+) ms after Sleep\(30\)", start=mark,
                     what="GetTickCount/Sleep")
        if int(mt.group(1)) < 20:
            raise SystemExit("test-pe: Sleep(30) elapsed only %s ms" % mt.group(1))
        require(r"pe-console: ExitProcess\(7\)", start=mark, what="ExitProcess(7)")
        require(r"win32: ExitProcess code 7", start=mark, what="kernel ExitProcess code 7")

        # ---- 2. GUI PE from the terminal: run -----------------------------
        print("[2] run /apps/HelloWindow.exe")
        mark = len(log_text())
        mon.type_text("run /apps/HelloWindow.exe\n")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="pe: exit=0")
        seg = log_text()[mark:]
        if not re.search(r"pe: /apps/HelloWindow\.exe PE32\+ GUI image", seg):
            raise SystemExit("test-pe: GUI image summary missing:\n" + seg[-1500:])
        print("  ok  loader mapped GUI PE32+ image")
        require(r"win32: RegisterClassA WindClass", start=mark,
                what="RegisterClassA")
        require(r"win32: MessageBoxA 'PE window runtime ready' caption 'WindClone Win32'",
                start=mark, what="MessageBoxA")
        mw = require(r"win32: CreateWindowExA hwnd 0x[0-9a-f]+ (\d+)x(\d+) title 'Hello PE Window'",
                     start=mark, what="CreateWindowExA")
        if int(mw.group(1)) != 320 or int(mw.group(2)) != 200:
            raise SystemExit("test-pe: window is %sx%s, expected 320x200"
                             % (mw.group(1), mw.group(2)))
        require(r"win32: ShowWindow hwnd 0x[0-9a-f]+", start=mark, what="ShowWindow")
        require(r"win32: WM_PAINT hwnd 0x[0-9a-f]+", start=mark,
                what="WM_PAINT callback into ring 3 (BeginPaint/FillRect/TextOutA/EndPaint)")
        if "wm: explorer exe unsupported" in log_text()[mark:]:
            raise SystemExit("test-pe: GUI program reported as unsupported")

        # ---- 3. console PE through the Explorer file-open path ------------
        print("[3] explorer /apps/HelloConsole.exe")
        mark = len(log_text())
        mon.type_text("explorer /apps/HelloConsole.exe\n")
        require(r"wm: explorer pe (?:/)?apps/HelloConsole\.exe", start=mark,
                timeout=40.0, what="Explorer hands MZ file to PE loader")
        require(r"pe-console: ExitProcess\(7\)", start=mark, timeout=40.0,
                what="console ran from Explorer path")
        require(r"pe: exit=7", start=mark, what="Explorer-launched exit=7")

        print("TEST-PE OK: console at 0x40000000 with relocs/TLS/imports, "
              "GUI window painted, Explorer launch, all through WIN32.DLL")
    finally:
        try:
            mon.shot  # noqa: B018 - touch nothing; shutdown via monitor below
        except Exception:
            pass
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    main()
