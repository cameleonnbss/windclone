#!/usr/bin/env python3
"""WindClone lot 0.1.873 : modules DLL, SEH dans une DLL, TLS/FLS par thread,
sections critiques, imports entre DLL, ordinaux et ressources de DLL.

Boots the live ISO in QEMU, opens the terminal and runs:
  * /apps/picol.exe /tmp/picol-test.tcl  (vrai programme libre, temoin)
  * /apps/HelloModules.exe              (nouvelles preuves pe-mod: ... ok)
Screenshots: captures/pe-modules-01.png.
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
LOG = os.environ.get("WC_PEM_LOG", "/tmp/wc-pe-modules.log")
MON = os.environ.get("WC_PEM_MON", "/tmp/wc-pe-modules-mon")
QMP = os.environ.get("WC_PEM_QMP", "/tmp/wc-pe-modules-qmp")


def log_text():
    try:
        with open(LOG, "r", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def require(pat, start=0, timeout=40.0, what=None):
    rx = re.compile(pat)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(log_text(), start)
        if m:
            print("  ok  %s" % (what or pat))
            return m
        time.sleep(0.1)
    raise SystemExit("test-pe-modules: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1500:]))


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-modules: missing ISO %s" % ISO)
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
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)

        # Vrai programme libre picol (temoignage)
        mark = len(log_text())
        mon.type_text("perun /apps/picol.exe /tmp/picol-test.tcl\n")
        require(r"hello windclone", start=mark, what="picol hello windclone")
        require(r"n=6", start=mark, what="picol n=6")
        require(r"pe: exit=0", start=mark, what="picol exit 0")

        # HelloModules.exe
        mark = len(log_text())
        mon.type_text("perun /apps/HelloModules.exe\n")
        require(r"pe-mod: done", start=mark, timeout=60.0, what="HelloModules done")
        require(r"pe: exit=0", start=mark, what="HelloModules exit 0")
        txt = log_text()[mark:]
        for line in ["pe-mod: exe string ok", "pe-mod: dll B load ok",
                     "pe-mod: module handle ok", "pe-mod: module path ok",
                     "pe-mod: dll B exports ok", "pe-mod: dll B ordinal ok",
                     "pe-mod: dll B string ok", "pe-mod: dll B rcdata ok",
                     "pe-mod: dll A load+import ok", "pe-mod: dll A string ok",
                     "pe-mod: seh dll ok", "pe-mod: dll refs/free ok",
                     "pe-mod: tls per thread ok", "pe-mod: threads exitcode/id ok",
                     "pe-mod: cs spin/try ok", "pe-mod: cs try cross-thread ok",
                     "pe-mod: cs blocking wait ok"]:
            if line not in txt:
                raise SystemExit("test-pe-modules: missing %r" % line)
            print("  ok  %s" % line)
        if "FAIL" in "\n".join(l for l in txt.splitlines() if l.startswith("pe-mod:")):
            raise SystemExit("test-pe-modules: a pe-mod check FAILED")
        require(r"pe: dll already loaded /apps/HelloModB\.dll refs 2", start=mark,
                what="LoadLibrary twice returns same module")
        require(r"pe: resolved \d+ imports for /apps/HelloModA\.dll from HelloModB\.dll at 0x",
                start=mark, what="DLL A imports bound to DLL B")
        require(r"win32: seh pdata hit rip=0x52", start=mark,
                what="SEH .pdata found in the DLL")
        require(r"win32: seh except rip=0x52", start=mark,
                what="SEH except target in the DLL")
        require(r"win32: OutputDebugString modseh: filter divide", start=mark,
                what="DLL SEH filter (divide) ran in ring 3")
        require(r"win32: OutputDebugString modseh: filter access violation",
                start=mark, what="DLL SEH filter (access violation) ran in ring 3")
        if txt.count("win32: OutputDebugString modb: DllMain attach") != 1:
            raise SystemExit("test-pe-modules: DllMain attach must run once")
        require(r"win32: OutputDebugString modb: DllMain detach", start=mark,
                what="DllMain detach when last reference drops")
        require(r"win32: OutputDebugString moda: DllMain detach", start=mark,
                what="DLL A detach")
        require(r"win32: FreeLibrary 0x5[0-9a-f]+ refs left 1", start=mark,
                what="FreeLibrary keeps module while referenced")
        require(r"win32: GetProcAddress ordinal 7 -> 0x", start=mark,
                what="GetProcAddress by ordinal on home DLL")
        time.sleep(0.4)
        ppm = "/tmp/wc-pe-modules.ppm"
        png = os.path.join(ROOT, "captures", "pe-modules-01.png")
        try:
            mon.shot(ppm)
            h._ppm_to_png(ppm, png)
            print("  capture %s" % png)
        except Exception as exc:  # capture is evidence, not a hard failure
            print("  (capture skipped: %s)" % exc)
        print("PE MODULES TEST OK")
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    main()
