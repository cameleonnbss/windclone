#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot user32 0.1.950 (HelloUser32.exe).

Demarre l'ISO reelle dans QEMU, se connecte au bureau, lance
`run /apps/HelloUser32.exe` depuis le terminal et verifie le journal serie
produit par le runtime user32 et par le programme lui-meme.

Usage: python3 tools/tests/test-pe-user32.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as h  # noqa: E402

ROOT = h.ROOT
ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = os.environ.get("WC_PE_U32_LOG", "/tmp/wc-pe-user32.log")
MON = os.environ.get("WC_PE_U32_MON", "/tmp/wc-pe-user32-mon")
QMP = os.environ.get("WC_PE_U32_QMP", "/tmp/wc-pe-user32-qmp")


def log_text():
    try:
        with open(LOG, "r", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def require(pat, start=0, timeout=30.0, what=None):
    rx = re.compile(pat)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(log_text(), start)
        if m:
            print("  ok  %s" % (what or pat))
            return m
        time.sleep(0.1)
    raise SystemExit("test-pe-user32: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1500:]))


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-user32: missing ISO %s (run make first)" % ISO)
    proc, mon = h.launch_vm(h.load_qd(), ISO, None, LOG, MON, QMP, mem=512)
    try:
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

        tw = min(h.load_qd().TERM_W, W - 40)
        tx, ty = W - tw - 48, H - h.load_qd().TASKBAR_H - h.load_qd().TERM_H - 60
        mon.click(tx + tw // 2, ty + h.load_qd().TITLE_H // 2)
        time.sleep(0.3)

        print("[1] run /apps/HelloUser32.exe (lot user32)")
        mark = len(log_text())
        mon.type_text("run /apps/HelloUser32.exe\n")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="pe: exit=0")
        seg = log_text()[mark:]
        checks = [
            (r"win32: user32 GetClassName=HelloUser32Class",
             "GetClassNameW classe enregistree"),
            (r"win32: user32 GetClassName=STATIC", "GetClassNameA controle STATIC"),
            (r"win32: user32 GetDlgCtrlID=101", "GetDlgCtrlID"),
            (r"win32: user32 IsWindow hwnd 0x[0-9a-f]+ -> true", "IsWindow valide"),
            (r"win32: user32 IsWindow hwnd 0x1234 -> false", "IsWindow invalide"),
            (r"win32: user32 GetWindow cmd=5 -> 0x[0-9a-f]+", "GetWindow(GW_CHILD)"),
            (r"win32: user32 GetMenuItemCount=1", "GetMenuItemCount menu principal"),
            (r"win32: user32 GetMenuItemCount=4", "GetMenuItemCount sous-menu"),
            (r"win32: user32 GetMenuString=About", "GetMenuStringW"),
            (r"win32: user32 GetMenuString=Open", "GetMenuStringA"),
            (r"win32: user32 CheckMenuItem index=0 checked", "CheckMenuItem"),
            (r"win32: user32 GetMenuState flags=8", "GetMenuState MF_CHECKED"),
            (r"win32: user32 MapWindowPoints count=1", "MapWindowPoints"),
            (r"pe-user32: classW=HelloUser32Class classA=STATIC", "classe du programme"),
            (r"pe-user32: ctrlid=101", "id controle"),
            (r"pe-user32: iswindow=ok", "IsWindow"),
            (r"pe-user32: child=ok", "GetWindow"),
            (r"pe-user32: menucount=1,4 ids=101,103 sep=-1", "menu comptes et ids"),
            (r"pe-user32: menustr=About,Open", "libelles de menu"),
            (r"pe-user32: state=checked", "etat coche"),
            (r"pe-user32: map=\(10,20\)", "coordonnees"),
            (r"pe-user32: done", "fin du programme"),
        ]
        for pat, what in checks:
            if not re.search(pat, seg):
                raise SystemExit("test-pe-user32: missing %s (%s)" % (what, pat))
            print("  ok  %s" % what)
        print("TEST-PE-USER32 OK: 11 fonctions user32 etendues, HelloUser32.exe exit=0")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    main()
