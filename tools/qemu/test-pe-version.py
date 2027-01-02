#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot version PE et version.dll 0.1.964.

Boote l'ISO, signe en, ouvre le terminal du bureau et lance HelloVersion.exe
(ressource RT_VERSION + imports version.dll). Verifie sur le journal serie :

  1. nom, version et editeur lus par le chargeur dans RT_VERSION ;
  2. GetFileVersionInfoSizeW/GetFileVersionInfoW puis VerQueryValueW :
     VS_FIXEDFILEINFO (3.7.42.9), VarFileInfo/Translation (0409/04B0),
     ProductName, FileVersion, CompanyName, FileDescription ;
  3. les variantes A et Ex ;
  4. le refus propre d'un exe sans version et d'un chemin absent.

Usage : python3 tools/qemu/test-pe-version.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "tools", "tests"))
import _wc_harness as h  # noqa: E402

ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = os.environ.get("WC_VERSION_LOG", "/tmp/wc-pe-version.log")
MON = os.environ.get("WC_VERSION_MON", "/tmp/wc-pe-version-mon")
QMP = os.environ.get("WC_VERSION_QMP", "/tmp/wc-pe-version-qmp")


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
    raise SystemExit("test-pe-version: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1600:]))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-version: missing ISO %s (run make first)" % ISO)
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    args = ["qemu-system-x86_64", "-m", "768", "-display", "none",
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

        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=240.0,
                    what="desktop up")
        W, H = int(m.group(1)), int(m.group(2))
        if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
            mon.key("ret")
            require(r"wm: oobe complete", timeout=90.0, what="OOBE skipped")
        if "wm: login ready" in log_text():
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            for _ in range(4):
                mon.click(lx + 455, ly + 175)
                time.sleep(0.4)
                if "wm: login layout qwerty" in log_text():
                    break
            mon.key("ret")
            require(r"wm: login session", timeout=90.0, what="desktop session")
        require(r"boot: startup demo complete", timeout=120.0, what="boot complete")
        time.sleep(0.8)

        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)

        print("[1] perun /apps/HelloVersion.exe (RT_VERSION + version.dll)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloVersion.exe\n")

        require(r"pe: app name=HelloVersion version=3\.7\.42\.9 publisher=Atelier Test",
                start=mark, timeout=60.0,
                what="nom, version et editeur lus dans RT_VERSION par le chargeur")
        require(r"pe-version: start", start=mark,
                what="HelloVersion.exe demarre")
        require(r"pe-version: module=/apps/HelloVersion\.exe n=\d+", start=mark,
                what="GetModuleFileNameW/A rend le chemin de l'exe")
        require(r"pe-version: sizeW=\d+ handle=0", start=mark,
                what="GetFileVersionInfoSizeW rend la taille et handle 0")
        require(r"pe-version: sizeW ok", start=mark, what="taille de version W")
        require(r"pe-version: infoW ok", start=mark,
                what="GetFileVersionInfoW copie le bloc RT_VERSION")
        require(r"pe-version: fixed len=52 sig=4277077181 ver=3\.7\.42\.9",
                start=mark, what="VerQueryValueW \\ : VS_FIXEDFILEINFO 3.7.42.9")
        require(r"pe-version: fixed ok", start=mark, what="fixed ok")
        require(r"pe-version: translation len=4 lang=1033 cp=1200", start=mark,
                what="VerQueryValueW VarFileInfo/Translation 0409/04B0")
        require(r"pe-version: translation ok", start=mark, what="translation ok")
        require(r"pe-version: ProductName=HelloVersion chars=\d+", start=mark,
                what="VerQueryValueW ProductName")
        require(r"pe-version: ProductName ok", start=mark, what="ProductName ok")
        require(r"pe-version: FileVersion=3\.7\.42\.9 ok", start=mark,
                what="FileVersion ok")
        require(r"pe-version: CompanyName=Atelier Test ok", start=mark,
                what="CompanyName ok")
        require(r"pe-version: FileDescription=Validateur de version PE ok",
                start=mark, what="FileDescription ok")
        require(r"pe-version: missing ok", start=mark,
                what="cle absente refusee")
        require(r"pe-version: sizeA=\d+ infoA ok", start=mark,
                what="GetFileVersionInfoSizeA/GetFileVersionInfoA")
        require(r"pe-version: fixedA ok", start=mark, what="VerQueryValueA \\")
        require(r"pe-version: ProductNameA=HelloVersion", start=mark,
                what="VerQueryValueA chaine ANSI")
        require(r"pe-version: ProductNameA ok", start=mark, what="ProductNameA ok")
        require(r"pe-version: infoExW ok", start=mark,
                what="GetFileVersionInfoSizeExW/GetFileVersionInfoExW")
        require(r"pe-version: ProductVersionEx ok", start=mark,
                what="VerQueryValueW ProductVersion via bloc Ex")
        require(r"pe-version: noversion size=0 ok", start=mark,
                what="exe sans RT_VERSION refuse")
        require(r"pe-version: badpath size=0 ok", start=mark,
                what="chemin absent refuse")
        require(r"pe-version: all ok", start=mark,
                what="toutes les verifications du programme")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (HelloVersion)")

        print("  ok  version PE et version.dll verifies sur le journal serie")
        print("TEST-PE-VERSION OK")
        print("TEST_EXIT=0")
        return 0
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    sys.exit(main())
