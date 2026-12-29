#!/usr/bin/env python3
"""WindClone - vrais programmes Windows graphiques (lot 0.1.782).

    python3 tools/tests/gui-test.py [iso]

Boote l'ISO, ouvre un terminal et lance les applications graphiques libres
installees dans /apps :
  - TinyCalc.exe : calculatrice Win32/UCRT (STATIC + 24 BUTTON), saisie
    clavier 2+3= puis clic sur le bouton C, capture docs/screenshots/gui-tinycalc.png ;
  - TinyNotebook.exe : bloc-notes Win32 (EDIT, onglets SysTabControl32,
    barre d'etat), creation d'une note et capture docs/screenshots/gui-notebook.png ;
  - Shiyin.exe : lecteur audio Win32/GDI + waveOut, capture
    docs/screenshots/gui-shiyin.png et verification du flux PCM.
Le test se termine par « GUI TEST OK » et le journal est /tmp/wc-gui.log.
"""
import importlib.util
import os
import re
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
LOG = "/tmp/wc-gui.log"
MON = "/tmp/wc-gui-mon"
QMP = "/tmp/wc-gui-qmp"
QOUT = "/tmp/wc-gui-qemu.out"
SHOTS = os.path.join(ROOT, "docs", "screenshots")

spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

fails = []


def fail(msg):
    print("FAIL:", msg)
    fails.append(msg)


def log_text():
    try:
        with open(LOG, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pattern, timeout=20.0, start=0):
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        txt = log_text()[start:]
        m = rx.search(txt)
        if m:
            return m
        time.sleep(0.15)
    raise RuntimeError("timeout waiting for %r (last log: %r)" % (
        pattern, log_text()[-500:]))


def check(pattern, msg, timeout=15.0, start=0):
    try:
        wait_for(pattern, timeout, start)
        print("PASS:", msg)
        return True
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return False


def stop_qemu():
    if os.path.exists(MON):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.settimeout(2)
            s.connect(MON)
            s.sendall(b"quit\n")
            time.sleep(0.4)
            s.close()
        except OSError:
            pass
    time.sleep(1.0)


def run():
    msize = wait_for(r"gfx: desktop composited (\d+)x(\d+)", 90)
    W, H = int(msize.group(1)), int(msize.group(2))
    if ("wm: oobe activated" in log_text() and
            "wm: oobe complete" not in log_text()):
        m0 = qd.Monitor(MON, LOG)
        m0.key("ret")
        wait_for(r"wm: oobe complete", 60)
        m0.close()
        time.sleep(1.0)
    if "wm: login ready" in log_text():
        m0 = qd.Monitor(MON, LOG)
        m0.qmp = qd.Qmp(QMP)
        wait_for(r"wm: login session", 15)
        m0.close()
        time.sleep(1.0)
    try:
        wait_for(r"boot: startup demo complete", 45)
    except RuntimeError:
        pass
    wait_for(r"wm: oobe session|wm: login session|wm: oobe complete", 30)
    time.sleep(2.0)

    mon = qd.Monitor(MON, LOG)
    mon.qmp = qd.Qmp(QMP)
    tw = min(qd.TERM_W, W - 40)
    tx = W - tw - 48
    ty = H - qd.TASKBAR_H - qd.TERM_H - 60
    mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
    time.sleep(0.4)

    # --- TinyCalc : calculatrice Win32/UCRT --------------------------------
    mark = len(log_text())
    mon.type_text("perun /apps/TinyCalc.exe\n")
    ok = check(r"win32: CreateWindow\w* hwnd 0x[0-9a-f]+ 260x340 title 'Calc'",
               "TinyCalc.exe cree sa fenetre Calc 260x340", 40, mark)
    if ok:
        check(r"win32: child hwnd 0x[0-9a-f]+ ctrl 2",
              "TinyCalc.exe cree l'affichage STATIC", 15, mark)
        check(r"win32: child hwnd 0x[0-9a-f]+ ctrl 1",
              "TinyCalc.exe cree ses boutons BUTTON", 15, mark)
        check(r"win32: WM_PAINT hwnd 0x1", "TinyCalc.exe peint sa fenetre", 15, mark)
        time.sleep(1.5)
        # clavier : 2 + 3 Entree -> 5
        mon.type_text("2+3")
        time.sleep(0.2)
        mon.key("ret")
        okdisp = check(r"win32: SetWindowText child hwnd 0x[0-9a-f]+ '5'",
                       "TinyCalc.exe calcule 2+3=5 au clavier", 15, mark)
        # clic sur le bouton C (ligne 4, colonne 0) : x=164+29, y=98+40+3*60+28
        # (fenetre 540x360 a 150,56 ; contenu a +14,+TITLE_H+12)
        time.sleep(0.6)
        cx = 150 + 14 + 6 + 23
        cy = 56 + qd.TITLE_H + 12 + 40 + 4 * 60 + 28
        mon.click(cx, cy)
        time.sleep(0.4)
        if okdisp:
            check(r"win32: SetWindowText child hwnd 0x[0-9a-f]+ '0'",
                  "TinyCalc.exe remet 0 apres clic sur C", 10, len(log_text()) - 4000)
        os.makedirs(SHOTS, exist_ok=True)
        qd._shot_png(mon, os.path.join(SHOTS, "gui-tinycalc.png"))
        # fermer TinyCalc (Alt+F4 via le bureau) pour liberer la fenetre
        mon.key("alt-f4")
        time.sleep(0.8)
    else:
        qd._shot_png(mon, "/tmp/wc-gui-tinycalc-fail.png")

    # --- Shiyin : lecteur audio Win32/GDI + waveOut -----------------------
    mark = len(log_text())
    mon.type_text("perun /apps/Shiyin.exe /apps/Shiyin-demo.wav\n")
    ok = check(r"win32: CreateWindow\w* hwnd 0x[0-9a-f]+ .*title 'Shiyin'",
               "Shiyin.exe cree sa fenetre Shiyin", 40, mark)
    if ok:
        check(r"win32: WM_PAINT hwnd 0x[0-9a-f]+", "Shiyin.exe peint sa fenetre", 15, mark)
        check(r"win32: waveOutWrite \d+ bytes",
              "Shiyin.exe envoie du PCM a waveOutWrite", 20, mark)
        time.sleep(1.0)
        os.makedirs(SHOTS, exist_ok=True)
        qd._shot_png(mon, os.path.join(SHOTS, "gui-shiyin.png"))
        mon.key("alt-f4")
        time.sleep(1.0)
        check(r"win32: ExitProcess code 0", "Shiyin.exe se ferme proprement", 10, mark)
    else:
        qd._shot_png(mon, "/tmp/wc-gui-shiyin-fail.png")

    # --- TinyNotebook : bloc-notes a onglets (EDIT + TAB + STATUS) ---------
    mark = len(log_text())
    mon.type_text("perun /apps/TinyNotebook.exe\n")
    ok = check(r"win32: CreateWindow\w* hwnd 0x[0-9a-f]+ .*title 'Tiny Notebook'",
               "TinyNotebook.exe cree sa fenetre Tiny Notebook", 40, mark)
    if ok:
        check(r"win32: child hwnd 0x[0-9a-f]+ ctrl 3",
              "TinyNotebook.exe cree le controle EDIT", 15, mark)
        check(r"win32: child hwnd 0x[0-9a-f]+ ctrl 4",
              "TinyNotebook.exe cree la barre d'onglets TAB", 15, mark)
        check(r"win32: child hwnd 0x[0-9a-f]+ ctrl 5",
              "TinyNotebook.exe cree la barre d'etat STATUS", 15, mark)
        time.sleep(1.5)
        mon.type_text("Bonjour WindClone\n")
        time.sleep(0.5)
        check(r"win32: EDIT insert hwnd 0x[0-9a-f]+ len 19",
              "TinyNotebook.exe recoit le texte saisi dans l'EDIT", 15, mark)
        os.makedirs(SHOTS, exist_ok=True)
        qd._shot_png(mon, os.path.join(SHOTS, "gui-notebook.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-gui-notebook-fail.png")

    mon.close()


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    stop_qemu()
    for f in (LOG, MON, QMP, QOUT):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso, "-m", "512", "-display", "none",
           "-no-reboot", "-accel", "tcg,thread=multi",
           "-rtc", "base=2026-08-21T05:37:13,clock=vm",
           "-serial", "file:" + LOG,
           "-monitor", "unix:" + MON + ",server,nowait",
           "-qmp", "unix:" + QMP + ",server,nowait"]
    qdd = os.environ.get("QEMU_DATA_DIR", "")
    if qdd:
        cmd[1:1] = ["-L", qdd]
    qout = open(QOUT, "wb")
    proc = subprocess.Popen(cmd, stdout=qout, stderr=subprocess.STDOUT)
    try:
        run()
    except Exception as exc:
        fail("exception: %s" % exc)
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()
    if fails:
        print("GUI TEST FAILED (%d)" % len(fails))
        sys.exit(1)
    print("GUI TEST OK")


if __name__ == "__main__":
    main()
