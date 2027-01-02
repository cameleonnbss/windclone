#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot presse-papiers Win32 0.1.952.

Boote l'ISO, signe en, ouvre le terminal du bureau et pilote clavier/souris
reels via QEMU pour prouver le presse-papiers Win32 partage avec le bureau :

  1. HelloClip.exe dib : CF_DIB 2x2 32 bits + CF_TEXT dans le meme
     presse-papiers, EnumClipboardFormats 1, 8, 13, lecture des deux formats
     et relecture sans perte ;
  2. Bloc-notes copie "bonjour du bureau" (Ctrl+A, Ctrl+C), puis
     HelloClip.exe read relit ce texte ;
  3. HelloClip.exe settext depose CF_TEXT + CF_UNICODETEXT "bonjour du PE",
     puis Bloc-notes colle 13 octets (Ctrl+V), recopie, et HelloClip.exe read
     relit le texte du bureau.

Usage : python3 tools/qemu/test-pe-clip.py [windclone.iso]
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
LOG = os.environ.get("WC_CLIP_LOG", "/tmp/wc-pe-clip.log")
MON = os.environ.get("WC_CLIP_MON", "/tmp/wc-pe-clip-mon")
QMP = os.environ.get("WC_CLIP_QMP", "/tmp/wc-pe-clip-qmp")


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
    raise SystemExit("test-pe-clip: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1600:]))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-clip: missing ISO %s (run make first)" % ISO)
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
        # Le Bloc-notes (120,60,700,500) recouvre le terminal (376,280,600,380) :
        # on bascule par Alt+Tab jusqu'a la fenetre voulue, en verifiant la
        # ligne de journal du bureau qui nomme la fenetre active.
        def switch_to(needle):
            for _ in range(4):
                m0 = len(log_text())
                mon.key("alt-tab")
                m = wait_for(r"wm: switched to '([^']*)'", start=m0,
                             timeout=15.0)
                if needle.lower() in m.group(1).lower():
                    time.sleep(0.4)
                    return
            raise SystemExit("test-pe-clip: focus %s impossible" % needle)

        def focus_terminal():
            switch_to("cmd.exe")

        def focus_notepad():
            switch_to("Bloc-notes")

        focus_terminal()

        # ---- 1. CF_DIB + CF_TEXT : multi-formats sans perte ---------------
        print("[1] HelloClip.exe dib (CF_DIB 2x2 + CF_TEXT, EnumClipboardFormats)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloClip.exe dib\n")
        require(r"win32: OpenClipboard", start=mark, timeout=60.0,
                what="OpenClipboard reel")
        require(r"win32: EmptyClipboard", start=mark,
                what="EmptyClipboard vide le presse-papiers")
        require(r"win32: SetClipboardData fmt 8 bytes 64", start=mark,
                what="SetClipboardData CF_DIB (bloc de 64 octets)")
        require(r"win32: SetClipboardData fmt 1 bytes 16", start=mark,
                what="SetClipboardData CF_TEXT (16 octets)")
        require(r"win32: EnumClipboardFormats after 0 -> 1", start=mark,
                what="enumeration 0 -> CF_TEXT")
        require(r"win32: EnumClipboardFormats after 1 -> 8", start=mark,
                what="enumeration CF_TEXT -> CF_DIB")
        require(r"win32: EnumClipboardFormats after 8 -> 13", start=mark,
                what="enumeration CF_DIB -> CF_UNICODETEXT")
        require(r"win32: EnumClipboardFormats after 13 -> 0", start=mark,
                what="enumeration fin 0")
        require(r"win32: IsClipboardFormatAvailable fmt 8 -> 1", start=mark,
                what="IsClipboardFormatAvailable(CF_DIB)")
        require(r"win32: GetClipboardData fmt 8 bytes 64", start=mark,
                what="GetClipboardData CF_DIB")
        require(r"win32: GetClipboardData fmt 1 bytes 15", start=mark,
                what="GetClipboardData CF_TEXT")
        require(r"pe-clip: dib 2x2 header=ok pixels=ok text=ok formats=3 enum=ok keep=ok",
                start=mark, timeout=20.0,
                what="DIB 2x2, pixels, texte et enumeration ok")
        require(r"pe-clip: dib ok", start=mark, what="dib ok")
        require(r"pe-clip: ok", start=mark, what="pe-clip ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (dib)")

        # ---- 2. Bureau -> Win32 : Bloc-notes copie, HelloClip lit ---------
        print("[2] Bloc-notes copie puis HelloClip.exe read")
        mark = len(log_text())
        mon.qmp.chord("meta_l-r")
        require(r"wm: run dialog opened", start=mark, timeout=30.0,
                what="boite Executer ouverte")
        mark = len(log_text())
        mon.type_text("notepad\n")
        require(r"wm: note opened via shell", start=mark, timeout=30.0,
                what="Bloc-notes ouvert")
        time.sleep(0.4)
        mark = len(log_text())
        mon.type_text("bonjour du bureau")
        require(r"notewin: stats lines=1 words=3 chars=17", start=mark,
                timeout=20.0, what="les 17 caracteres sont saisis")
        mark = len(log_text())
        mon.key("ctrl-a")
        require(r"notewin: selected all 17", start=mark, timeout=20.0,
                what="selection des 17 caracteres")
        mark = len(log_text())
        mon.key("ctrl-c")
        require(r"notewin: copied 17", start=mark, timeout=20.0,
                what="copie bureau de 17 octets")

        focus_terminal()
        mark = len(log_text())
        mon.type_text("perun /apps/HelloClip.exe read\n")
        require(r"win32: OpenClipboard", start=mark, timeout=60.0,
                what="OpenClipboard pour la lecture")
        require(r"win32: GetClipboardData fmt 1 bytes 18", start=mark,
                what="lecture du texte copie par le bureau")
        require(r"win32: GetClipboardData fmt 13 bytes 36", start=mark,
                what="lecture Unicode convertie depuis le bureau")
        require(r"pe-clip: read 'bonjour du bureau' wide=ok", start=mark,
                timeout=20.0, what="HelloClip relit le texte du bureau")
        require(r"pe-clip: read ok", start=mark, what="read ok")
        require(r"pe-clip: ok", start=mark, what="pe-clip ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (read)")

        # ---- 3. Win32 -> Bureau : HelloClip depose, Bloc-notes colle ------
        print("[3] HelloClip.exe settext puis collage Bloc-notes")
        focus_terminal()
        mark = len(log_text())
        mon.type_text("perun /apps/HelloClip.exe settext\n")
        require(r"win32: SetClipboardData fmt 1 bytes 16", start=mark,
                timeout=60.0, what="SetClipboardData CF_TEXT (16 octets)")
        require(r"win32: SetClipboardData fmt 13 bytes 32", start=mark,
                what="SetClipboardData CF_UNICODETEXT (32 octets)")
        require(r"win32: EnumClipboardFormats after 0 -> 1", start=mark,
                what="enumeration CF_TEXT puis Unicode")
        require(r"win32: EnumClipboardFormats after 1 -> 13", start=mark,
                what="enumeration 1 -> 13")
        require(r"win32: EnumClipboardFormats after 13 -> 0", start=mark,
                what="enumeration fin 0")
        require(r"win32: IsClipboardFormatAvailable fmt 8 -> 0", start=mark,
                what="pas de CF_DIB dans ce contenu")
        require(r"win32: GetClipboardData fmt 13 bytes 28", start=mark,
                what="relecture Unicode")
        require(r"pe-clip: settext ansi=ok wide=ok conv=ok formats=2 enum=ok",
                start=mark, timeout=20.0,
                what="texte ANSI, Unicode, conversion et enumeration ok")
        require(r"pe-clip: settext ok", start=mark, what="settext ok")
        require(r"pe-clip: ok", start=mark, what="pe-clip ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (settext)")

        focus_notepad()
        mark = len(log_text())
        mon.key("ctrl-v")
        require(r"notewin: pasted 13", start=mark, timeout=20.0,
                what="Bloc-notes colle les 13 octets du PE")

        # Le bureau recopie le texte colle et le PE le relit : aller-retour
        # complet sans perte.
        require(r"notewin: stats lines=1 words=3 chars=13", start=mark,
                timeout=20.0, what="les 13 caracteres colles sont affiches")
        mark = len(log_text())
        mon.key("ctrl-a")
        require(r"notewin: selected all 13", start=mark, timeout=20.0,
                what="selection des 13 caracteres colles")
        mark = len(log_text())
        mon.key("ctrl-c")
        require(r"notewin: copied 13", start=mark, timeout=20.0,
                what="recopie bureau de 13 octets")

        focus_terminal()
        mark = len(log_text())
        mon.type_text("perun /apps/HelloClip.exe read\n")
        require(r"pe-clip: read 'bonjour du PE' wide=ok", start=mark,
                timeout=60.0, what="HelloClip relit le texte revenu du bureau")
        require(r"pe-clip: read ok", start=mark, what="read ok (retour)")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (read retour)")

        print("  ok  presse-papiers Win32 et bureau partages dans les deux sens")
        print("TEST-PE-CLIP OK")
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
