#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot messages de fenetre 0.1.953.

Boote l'ISO, signe en, ouvre le terminal du bureau et lance HelloMsg.exe,
qui cree deux fenetres et prouve sur le journal serie :

  1. WM_PAINT initial puis InvalidateRect(10,20,60,70) + UpdateWindow :
     BeginPaint remplit rcPaint/fErase et rend un HDC reel, EndPaint presente,
     et une fenetre validee ne se repeint plus ;
  2. WM_COMMAND depuis un bouton (BM_CLICK) : id 101, code 0, lParam = bouton ;
  3. WM_NOTIFY depuis un LISTVIEW : NMHDR hwndFrom/idFrom 102/code -101 ;
  4. SendMessage synchrone vers l'autre fenetre (retour 0x1234) et
     PostMessage vers cette fenetre ;
  5. SetTimer/KillTimer : WM_TIMER id 7 dans la procedure de fenetre et
     TIMERPROC appele par DispatchMessage, arret reel apres KillTimer.

Usage : python3 tools/qemu/test-pe-msg.py [windclone.iso]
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
LOG = os.environ.get("WC_MSG_LOG", "/tmp/wc-pe-msg.log")
MON = os.environ.get("WC_MSG_MON", "/tmp/wc-pe-msg-mon")
QMP = os.environ.get("WC_MSG_QMP", "/tmp/wc-pe-msg-qmp")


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
    raise SystemExit("test-pe-msg: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1600:]))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-msg: missing ISO %s (run make first)" % ISO)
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

        print("[1] perun /apps/HelloMsg.exe (WM_PAINT, WM_COMMAND, WM_NOTIFY, Send/PostMessage, timers)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloMsg.exe\n")

        require(r"pe-msg: start", start=mark, timeout=60.0,
                what="HelloMsg.exe demarre")
        require(r"win32: BeginPaint hwnd 0x1 rect 0,0,360,260 erase 1",
                start=mark, timeout=30.0,
                what="BeginPaint initial fenetre A (rcPaint complet, fErase)")
        require(r"pe-msg: paintA count=1 rect=0,0,360,260 erase=1 hdc=ok",
                start=mark, what="WM_PAINT A initial avec HDC reel")
        require(r"pe-msg: paintB count=1 hdc=ok", start=mark,
                what="WM_PAINT B initial avec HDC reel")
        require(r"win32: InvalidateRect hwnd 0x1 rect 10,20,60,70 erase=1",
                start=mark, what="InvalidateRect suit le rectangle invalide")
        require(r"win32: BeginPaint hwnd 0x1 rect 10,20,60,70 erase 1",
                start=mark, what="BeginPaint rend la zone invalide exacte")
        require(r"pe-msg: paintA count=2 rect=10,20,60,70 erase=1 hdc=ok",
                start=mark, what="second WM_PAINT avec rcPaint exact")
        require(r"win32: EndPaint hwnd 0x1", start=mark,
                what="EndPaint presente la fenetre")
        require(r"pe-msg: paint initial A=1 B=1 ok", start=mark,
                what="peinture initiale des deux fenetres")
        require(r"pe-msg: paint invalidate ok", start=mark,
                what="InvalidateRect + UpdateWindow repeint")
        require(r"pe-msg: paint validate ok", start=mark,
                what="aucune peinture sans nouvelle invalidation")

        require(r"win32: SendMessage hwnd 0x[0-9a-f]+ BM_CLICK", start=mark,
                what="SendMessage BM_CLICK au bouton")
        require(r"win32: button click id 101", start=mark,
                what="le bouton poste WM_COMMAND id 101")
        require(r"win32: DispatchMessage WM_COMMAND id 101 hwnd 0x1",
                start=mark, what="DispatchMessage livre WM_COMMAND a la fenetre A")
        require(r"pe-msg: WM_COMMAND id=101 code=0 lparam=ok", start=mark,
                what="WM_COMMAND id, code BN_CLICKED et hwnd du bouton")
        require(r"pe-msg: WM_COMMAND ok", start=mark, what="WM_COMMAND ok")

        require(r"win32: WM_NOTIFY parent 0x1 from 0x[0-9a-f]+ id 102 code -101 sel 0",
                start=mark, timeout=20.0,
                what="le LISTVIEW poste WM_NOTIFY (NMHDR) au parent")
        require(r"win32: DispatchMessage WM_NOTIFY id 102 lparam 0x[0-9a-f]+",
                start=mark, what="DispatchMessage livre WM_NOTIFY")
        require(r"pe-msg: WM_NOTIFY id=102 code=-101 hwnd=ok", start=mark,
                what="NMHDR hwndFrom, idFrom 102, code -101")
        require(r"pe-msg: WM_NOTIFY ok", start=mark, what="WM_NOTIFY ok")

        require(r"win32: SendMessage hwnd 0x2 msg 32769 w 17 l 34", start=mark,
                what="SendMessage vers la fenetre B")
        require(r"pe-msg: B got WM_APP\+1 w=17 l=34", start=mark,
                what="la procedure de B traite WM_APP+1")
        require(r"pe-msg: SendMessage B ret=4660 ok", start=mark,
                what="SendMessage synchrone rend 0x1234")
        require(r"win32: PostMessage hwnd 0x2 msg 32770 w 51 l 68", start=mark,
                what="PostMessage vers la fenetre B")
        require(r"pe-msg: B got WM_APP\+2 w=51 l=68", start=mark,
                what="la procedure de B traite WM_APP+2")
        require(r"pe-msg: PostMessage B ok", start=mark, what="PostMessage ok")

        require(r"win32: SetTimer hwnd 0x1 id 7 every 100 ms proc 0x0",
                start=mark, what="SetTimer id 7 sur la fenetre A")
        require(r"pe-msg: WM_TIMER id=7 count=1", start=mark,
                what="WM_TIMER id 7 recu dans la procedure A")
        require(r"pe-msg: WM_TIMER id=7 count=2", start=mark,
                what="second WM_TIMER id 7")
        require(r"win32: KillTimer hwnd 0x1 id 7", start=mark,
                what="KillTimer id 7")
        require(r"pe-msg: timer id=7 count=[2-9] killed=ok stopped=ok",
                start=mark, timeout=20.0,
                what="timer id 7 arrete apres KillTimer")

        require(r"win32: SetTimer hwnd 0x0 id \d+ every 100 ms proc 0x[0-9a-f]+",
                start=mark, timeout=20.0,
                what="SetTimer avec TIMERPROC")
        require(r"win32: DispatchMessage WM_TIMER proc 0x[0-9a-f]+ id \d+",
                start=mark, what="DispatchMessage appelle TIMERPROC")
        require(r"pe-msg: timerproc count=1", start=mark,
                what="TIMERPROC appele une fois")
        require(r"pe-msg: timerproc count=2", start=mark,
                what="TIMERPROC appele deux fois")
        require(r"win32: KillTimer hwnd 0x0 id \d+", start=mark,
                what="KillTimer du TIMERPROC")
        require(r"pe-msg: timerproc count=[2-9] killed=ok stopped=ok",
                start=mark, timeout=20.0,
                what="TIMERPROC arrete apres KillTimer")

        require(r"pe-msg: all ok", start=mark, timeout=30.0,
                what="toutes les verifications du programme")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (HelloMsg)")

        print("  ok  messages de fenetre verifies sur le journal serie")
        print("TEST-PE-MSG OK")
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
