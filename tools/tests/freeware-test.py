#!/usr/bin/env python3
"""Vrais executables Windows dans WindClone (lot 0.1.605).

    python3 tools/tests/freeware-test.py [iso]

Boote l'ISO, ouvre un terminal et lance :
  - perun /apps/fzf.exe --version : fzf 0.60.3 (Go, MIT) doit afficher sa
    version et sortir avec le code 0 ;
  - perun /apps/shfmt.exe --version : shfmt v3.7.0 (Go, BSD-3-Clause) doit
    afficher sa version et sortir avec le code 0 ;
  - perun /apps/jq.exe --version : jq 1.7.1 (C, MIT) doit afficher
    jq-1.7.1 et sortir avec le code 0 (UCRT maison, docs/system/WIN32.md) ;
  - perun /apps/jq.exe -n 41+1 : jq evalue un filtre autonome (41+1 -> 42)
    et sort avec le code 0 ;
  - type /tmp/jqtest.json | perun /apps/jq.exe . : stdin d'un tube du shell
    (pipe relié à fd 0, fread/fgets UCRT) ;
  - type /tmp/obj.json | perun /apps/jq.exe . : l'objet vide {} recu par
    le tube, equivalent de echo '{}' | jq . ;
  - perun /apps/jq.exe . /tmp/jqtest.json : lecture d'un vrai fichier JSON
    par _wfopen/_open.
Les captures vont dans captures/freeware-{fzf,shfmt,jq}-01.png,
captures/freeware-jq-02..05.png ; le journal serie est /tmp/wc-freeware.log.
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
LOG = "/tmp/wc-freeware.log"
MON = "/tmp/wc-freeware-mon"
QMP = "/tmp/wc-freeware-qmp"
QOUT = "/tmp/wc-freeware-qemu.out"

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
        pattern, log_text()[-400:]))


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
        wait_for(r"boot: startup demo complete", 3)
    except RuntimeError:
        pass
    wait_for(r"wm: oobe session|wm: login session|wm: oobe complete", 30)
    time.sleep(1.5)

    mon = qd.Monitor(MON, LOG)
    mon.qmp = qd.Qmp(QMP)
    tw = min(qd.TERM_W, W - 40)
    tx = W - tw - 48
    ty = H - qd.TASKBAR_H - qd.TERM_H - 60
    mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
    time.sleep(0.4)

    # --- fzf : vrai binaire Go, doit afficher sa version et sortir 0 --------
    mark = len(log_text())
    mon.type_text("perun /apps/fzf.exe --version\n")
    if check(r"0\.60\.3 \(", "fzf.exe --version affiche sa version reelle", 40, mark):
        check(r"pe: exit=0", "fzf.exe sort avec le code 0", 10, mark)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-fzf-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-fzf-fail.png")

    time.sleep(0.8)
    # --- shfmt : troisieme vrai binaire Go, BSD-3-Clause --------------------
    mark = len(log_text())
    mon.type_text("perun /apps/shfmt.exe --version\n")
    if check(r"v3\.7\.0", "shfmt.exe --version affiche sa version reelle", 40, mark):
        check(r"pe: exit=0", "shfmt.exe sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-shfmt-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-shfmt-fail.png")

    time.sleep(0.8)
    # --- jq : vrai binaire C (UCRT), doit afficher sa version et sortir 0 ----
    mark = len(log_text())
    mon.type_text("perun /apps/jq.exe --version\n")
    if check(r"jq-1\.7\.1", "jq.exe --version affiche sa version reelle", 40, mark):
        check(r"pe: exit=0", "jq.exe sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-jq-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-jq-fail.png")

    time.sleep(0.8)
    # --- jq : filtre autonome (pas de fichier ni de stdin), sortie 0 ------
    mark = len(log_text())
    mon.type_text("perun /apps/jq.exe -n 41+1\n")
    if check(r"\n42\n", "jq.exe evalue un filtre (41+1 = 42)", 40, mark):
        check(r"pe: exit=0", "jq.exe filtre sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-jq-02.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-jq2-fail.png")

    time.sleep(0.8)
    # --- jq : flux stdin d'un tube du shell (type fichier | jq .) ---------
    mark = len(log_text())
    mon.type_text("type /tmp/jqtest.json | perun /apps/jq.exe .\n")
    if check(r'"windclone": "ok"', "jq.exe lit le stdin du tube (type fichier | jq .)", 40, mark):
        check(r'"n": 7', "jq.exe sort l'objet JSON recu par le tube", 10, mark)
        check(r"pe: exit=0", "jq.exe stdin sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-jq-03.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-jq3-fail.png")

    time.sleep(0.8)
    # --- jq : objet vide {} par le tube (echo '{}' | jq .) -----------------
    mark = len(log_text())
    mon.type_text("type /tmp/obj.json | perun /apps/jq.exe .\n")
    if check(r"\n\{\}\n", "jq.exe affiche {} recu par le tube (echo '{}' | jq .)", 40, mark):
        check(r"pe: exit=0", "jq.exe objet vide sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-jq-05.png"))

    time.sleep(0.8)
    # --- jq : lecture d'un vrai fichier (jq . /tmp/jqtest.json) -----------
    mark = len(log_text())
    mon.type_text("perun /apps/jq.exe . /tmp/jqtest.json\n")
    if check(r'"windclone": "ok"', "jq.exe lit un vrai fichier JSON (_wfopen/fgets)", 40, mark):
        check(r'"n": 7', "jq.exe affiche tout le contenu du fichier", 10, mark)
        check(r"pe: exit=0", "jq.exe fichier sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-jq-04.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-jq4-fail.png")

    time.sleep(0.8)
    # --- goawk : vrai binaire Go, interpreteur AWK (MIT) --------------------
    mark = len(log_text())
    mon.type_text("perun /apps/goawk.exe -f /apps/goawk-test.awk\n")
    if check(r"(?m)^42\r?$", "goawk.exe BEGIN{print 6*7} affiche 42", 40, mark):
        check(r"pe: exit=0", "goawk.exe sort avec le code 0", 10, mark)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-goawk-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-goawk-fail.png")

    time.sleep(0.8)
    # --- gron : vrai binaire Go, aplatit JSON (MIT, Tom Hudson) ------------
    mark = len(log_text())
    mon.type_text("perun /apps/gron.exe --version\n")
    if check(r"gron version \S+", "gron.exe --version affiche sa version reelle", 40, mark):
        check(r"pe: exit=0", "gron.exe sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-gron-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-gron-fail.png")

    time.sleep(0.8)
    mark = len(log_text())
    mon.type_text("perun /apps/gron.exe /tmp/jqtest.json\n")
    if check(r'json\.windclone = "ok"', "gron.exe aplatit le fichier JSON /tmp/jqtest.json", 40, mark):
        check(r'json\.n = 7', "gron.exe aplatit aussi la cle numerique", 10, mark)
        check(r"pe: exit=0", "gron.exe fichier sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-gron-02.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-gron2-fail.png")
    time.sleep(0.8)
    # --- sqlite3 : vrai binaire C (SQLite 3.55.0, domaine public) ----------
    def check_sqlite(pattern, msg, timeout=40.0, start=0):
        deadline = time.time() + timeout
        rx = re.compile(pattern)
        while time.time() < deadline:
            txt = re.sub(r"\r?win32: LeaveCriticalSection wakes waiters\r?\n", "",
                         log_text()[start:])
            if rx.search(txt):
                print("PASS:", msg)
                return True
            time.sleep(0.15)
        fail(msg + " (missing %r)" % pattern)
        return False

    mark = len(log_text())
    mon.type_text("perun /apps/sqlite3.exe --version\n")
    if check_sqlite(r"3\.55\.0", "sqlite3.exe --version affiche sa version reelle", 40, mark):
        check_sqlite(r"pe: exit=0", "sqlite3.exe --version sort avec le code 0", 10, mark)
        time.sleep(0.6)
        os.makedirs(os.path.join(ROOT, "captures"), exist_ok=True)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-sqlite-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-sqlite-fail.png")

    time.sleep(0.8)
    mark = len(log_text())
    mon.type_text('perun /apps/sqlite3.exe :memory: "select 40+2 as answer;"\n')
    if check_sqlite(r"answer[\s\S]*42", "sqlite3.exe evalue une requete SQL (40+2 = 42)", 40, mark):
        check_sqlite(r"pe: exit=0", "sqlite3.exe requete sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-sqlite-02.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-sqlite2-fail.png")

    time.sleep(0.8)
    mark = len(log_text())
    mon.type_text("type /tmp/sqlq.sql | perun /apps/sqlite3.exe /tmp/sq.db\n")
    if check_sqlite(r"\u2502\s*1\s*\u2502\s*sqlite-ok\s*\u2502", "sqlite3.exe cree une base et insere une ligne par stdin", 40, mark):
        check_sqlite(r"pe: exit=0", "sqlite3.exe base fichier sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-sqlite-03.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-sqlite3-fail.png")

    time.sleep(0.8)
    mark = len(log_text())
    mon.type_text("type /tmp/sqlr.sql | perun /apps/sqlite3.exe /tmp/sq.db\n")
    if check_sqlite(r"\u2502\s*1\s*\u2502\s*sqlite-ok\s*\u2502", "sqlite3.exe relit la base persistee /tmp/sq.db", 40, mark):
        check_sqlite(r"pe: exit=0", "sqlite3.exe relecture sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-sqlite-04.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-sqlite4-fail.png")
    # --- nasm : vrai assembleur x86-64 (NASM 2.16.03, BSD-2-Clause) -----
    mark = len(log_text())
    mon.type_text("perun /apps/nasm.exe -v\n")
    if check(r"NASM version 2\.16\.03", "nasm.exe -v affiche sa version reelle", 40, mark):
        check(r"pe: exit=0", "nasm.exe -v sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-nasm-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-nasm-fail.png")
    mark = len(log_text())
    mon.type_text("perun /apps/nasm.exe -f bin /tmp/nasm-test.asm -o /tmp/nasm-test.bin\n")
    if check(r"pe: exit=0", "nasm.exe assemble /tmp/nasm-test.asm en binaire", 40, mark):
        print("PASS: nasm.exe production reelle")
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-nasm2-fail.png")
    # --- picol : interpreteur Tcl en C (picol 2, BSD-3-Clause, antirez) ---
    mark = len(log_text())
    mon.type_text("perun /apps/picol.exe /tmp/picol-test.tcl\n")
    if check(r"hello windclone", "picol.exe execute une procedure Tcl et affiche son resultat", 40, mark):
        check(r"n=6", "picol.exe evalue une variable et l'interpole dans puts", 10, mark)
        check(r"pe: exit=0", "picol.exe sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-picol-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-picol-fail.png")
    # --- c4 : compilateur C minimal (C in four functions, GPL-2.0) --------
    mark = len(log_text())
    mon.type_text("perun /apps/c4.exe /tmp/c4-test.c\n")
    if check(r"c4 sum=10", "c4.exe compile et execute la boucle C de /tmp/c4-test.c", 40, mark):
        check(r"exit\(0\) cycle = \d+", "c4.exe execute le programme compile et sort a 0", 10, mark)
        check(r"pe: exit=0", "c4.exe sort avec le code 0", 10, mark)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(ROOT, "captures", "freeware-c4-01.png"))
    else:
        qd._shot_png(mon, "/tmp/wc-freeware-c4-fail.png")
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
    finally:
        stop_qemu()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()
    if fails:
        print("freeware-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("FREEWARE TEST OK")


if __name__ == "__main__":
    main()
