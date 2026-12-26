#!/usr/bin/env python3
"""WindClone — end-to-end tests for the native cmd.exe / batch interpreter.

Boots the real ISO in QEMU, opens a Command Prompt from Win+R and runs the
`rootfs/tmp/lot*.bat` scripts that ship in the ISO. Every assertion is a line
of the serial log written by the kernel or by the shell.

    tools/cmd-test.py <iso> [scenario ...]

Scenarios: lot1 (batch language), lot2 (base commands), lot3 (system
commands), lot4 (realistic scripts). With no scenario, all four run.
"""
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)


def read_log(log):
    try:
        with open(log, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(log, pattern, timeout=40, start=0):
    rx = re.compile(pattern)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(read_log(log), start)
        if m:
            return m
        time.sleep(0.2)
    tail = "\n".join(read_log(log).splitlines()[-25:])
    raise SystemExit("cmd-test: serial never matched %r (timeout %ds)\n--- tail ---\n%s"
                     % (pattern, timeout, tail))


def open_cmd(iso, tag):
    disk = qd._fresh_disk("cmdtest-" + tag)
    log, monp, qmpp = ("/tmp/wc-cmd-%s.log" % tag,
                       "/tmp/wc-cmd-%s-mon" % tag,
                       "/tmp/wc-cmd-%s-qmp" % tag)
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp)
    qd._wc_clean_desktop(mon, W, H)
    qd._ui_run_open(mon, log, "cmd", r"shell: running 'cmd' from the prompt", 25)
    time.sleep(0.4)
    tw = min(qd.TERM_W, W - 40)
    tx = W - tw - 48
    ty = H - qd.TASKBAR_H - qd.TERM_H - 60
    mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
    time.sleep(0.2)
    return proc, mon, W, H, log


def run_lot1(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot1")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot1\n")
        wait_for(log, r"shell: batch file /tmp/lot1\.bat \(\d+ bytes\)", 30, mark)
        wait_for(log, r"shell: batch comment skipped", 20, mark)
        wait_for(log, r"shell: batch remark skipped", 20, mark)
        wait_for(log, r"shell: batch exec 'echo VAR=bonjour'", 20, mark)
        wait_for(log, r"shell: batch set N=14", 20, mark)
        wait_for(log, r"shell: batch exec 'echo CALC=14'", 20, mark)
        wait_for(log, r"shell: batch set B=9", 20, mark)
        wait_for(log, r"shell: batch set B=18", 20, mark)
        wait_for(log, r"shell: input '<' <- /tmp/input\.txt", 20, mark)
        wait_for(log, r"shell: batch set /p NOM=Alice", 20, mark)
        wait_for(log, r"shell: batch exec 'echo NOM=Alice'", 20, mark)
        wait_for(log, r"shell: batch if true 'echo DEFINED-OK'", 20, mark)
        wait_for(log, r"shell: batch if true 'echo EXIST-OK'", 20, mark)
        wait_for(log, r"shell: batch block lines 1, else 1 -> then", 20, mark)
        wait_for(log, r"shell: batch exec 'echo IF-TRUE'", 20, mark)
        wait_for(log, r"shell: batch if true 'echo IFNEQ-OK'", 20, mark)
        wait_for(log, r"shell: findstr exited with 1", 20, mark)
        wait_for(log, r"shell: batch if true 'echo ERR-OK'", 20, mark)
        wait_for(log, r"shell: batch exec 'echo FOR-FILE=lot1\.bat'", 20, mark)
        wait_for(log, r"shell: batch exec 'echo FOR-DIR=rep1'", 20, mark)
        wait_for(log, r"shell: batch goto 'SECTION' -> line \d+", 20, mark)
        wait_for(log, r"shell: batch call :SUB -> line \d+", 20, mark)
        wait_for(log, r"shell: batch exec 'echo SUB A B A B'", 20, mark)
        wait_for(log, r"shell: batch exec 'echo DP0=C:\\tmp\\'", 20, mark)
        wait_for(log, r"shell: batch exec 'echo NX0=lot1\.bat'", 20, mark)
        wait_for(log, r"shell: redirect '>' -> /tmp/out1\.txt", 20, mark)
        wait_for(log, r"shell: batch exec 'echo pipeword \| findstr pipeword'", 20, mark)
        wait_for(log, r"shell: findstr source=pipe matches=1", 20, mark)
        wait_for(log, r"shell: findstr exited with 0", 20, mark)
        wait_for(log, r"shell: batch set /p prompt=Entrez votre nom", 20, mark)
        # The script is now blocked in `set /p`: feed the answer from real keys.
        time.sleep(0.4)
        # Use the QMP send-key path here: the guest is inside a kernel wait
        # loop, and HMP sendkey waits for a monitor prompt that can trail.
        for ch in "bob":
            mon.qmp.chord(ch)
            time.sleep(0.12)
        mon.qmp.chord("ret")
        wait_for(log, r"shell: batch set /p REP=bob", 20, mark)
        wait_for(log, r"shell: batch exec 'echo REP=bob'", 20, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot1\.bat", 30, mark)
        text = read_log(log)[mark:]
        if "GOTO-SKIPPED" in text:
            raise SystemExit("cmd-test lot1: goto did not skip the line after the jump")
        if "echo IF-FALSE" in text:
            raise SystemExit("cmd-test lot1: else branch ran on a true condition")
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot1.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot1 -> %VAR%, set, set /a, set /p (redirection + clavier), if/else exist/defined/errorlevel/==, "
          "for fichiers et /d dossiers, goto, call :label, %~dp0, %~nx0, redirections, tube, @echo off, rem et ::")


def run_lot2(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot2")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot2\n")
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot2\.bat", 60, mark)
        wait_for(log, r"LOT2-TERMINE", 20, mark)
        text = read_log(log)[mark:]
        cmds = ["dir", "copy", "move", "del", "ren", "mkdir", "rd", "type", "echo",
                "cls", "title", "start", "find", "sort", "more", "xcopy",
                "attrib", "fc", "time", "date", "ver", "cd", "pushd", "popd", "path"]
        for c in cmds:
            if not re.search(r"shell: batch exec '" + c + r"[ '\n]", text, re.I):
                raise SystemExit("cmd-test lot2: no batch exec proof for %r" % c)
        for pat in (r"shell: pushd depth=1", r"shell: popd C:\\tmp\\lot2dir depth=0",
                    r"shell: xcopy tmp/lot2dir/d\.txt -> tmp/lot2dir/sub/d2\.txt files=1",
                    r"shell: find exited with 0", r"shell: sort exited with 0",
                    r"shell: fc exited with 0", r"shell: rd tmp/lot2dir/sub",
                    r"shell: path C:\\Windows;C:\\WindClone\\bin", r"shell: cls",
                    r"shell: xcopy", r"shell: attrib \+h", r"shell: findstr source=pipe matches=1",
                    r"shell: batch exec 'ver'", r"shell: title Lot2"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot2: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot2.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot2 -> dir, copy, move, del, ren, mkdir, rd, type, echo, cls, title, start, "
          "find, findstr, sort, more, xcopy, attrib, fc, time, date, ver, cd, pushd/popd, path")


def run_lot3(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot3")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot3\n")
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot3\.bat", 60, mark)
        wait_for(log, r"LOT3-TERMINE", 20, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: tasklist \d+ processes",
                r"shell: reg add HKLM\\Software\\WindClone /v Version value=0\.1\.579",
                r"shell: reg query HKLM\\Software\\WindClone /v Version value=0\.1\.579",
                r"shell: reg delete HKLM\\Software\\WindClone /v Version",
                r"shell: sc query AudioSrv state=RUNNING simulated=1",
                r"shell: schtasks create task=Backup cmd=echo simulate=1",
                r"shell: schtasks query task=Backup",
                r"shell: schtasks delete task=Backup",
                r"shell: net user simulate local-accounts",
                r"shell: ping simulate loopback host=127\.0\.0\.1 icmp-real=0",
                r"shell: ping simulate no-network host=example\.com icmp-real=0",
                r"shell: ipconfig ip ",
                r"shell: chkdsk readonly vfs-root=ok disk-blocks=not-checked",
                r"shell: taskkill refused - no such process"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot3: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot3.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot3 -> tasklist, taskkill, reg (add/query/delete), sc query, schtasks, net, "
          "ping simule, ipconfig reel, chkdsk lecture seule")


def run_lot4(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot4")
    def keys(s):
        for ch in s:
            mon.qmp.chord(ch)
            time.sleep(0.1)
        mon.qmp.chord("ret")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat menu\n")
        wait_for(log, r"shell: batch set /p prompt=Votre choix", 40, mark)
        keys("1")
        wait_for(log, r"INSTALL-OK", 40, mark)
        wait_for(log, r"shell: batch set /p prompt=Votre choix", 20, mark)
        keys("2")
        wait_for(log, r"BACKUP-OK", 40, mark)
        wait_for(log, r"BACKUP-VERIF-OK", 20, mark)
        wait_for(log, r"shell: batch set /p prompt=Votre choix", 20, mark)
        keys("3")
        wait_for(log, r"ADDITION 12\+30=42", 40, mark)
        wait_for(log, r"BONJOUR WindClone", 20, mark)
        wait_for(log, r"SOUS-PROGRAMMES-OK", 20, mark)
        wait_for(log, r"shell: batch set /p prompt=Votre choix", 20, mark)
        keys("q")
        wait_for(log, r"MENU-TERMINE", 20, mark)
        text = read_log(log)[mark:]
        for pat in (r"shell: batch call :ADDITION -> line \d+", r"shell: batch call :SALUTATION -> line \d+",
                    r"shell: batch call /tmp/install\.bat", r"shell: batch call /tmp/backup\.bat",
                    r"shell: batch call /tmp/subparams\.bat", r"xcopy tmp/windapp/version\.txt -> tmp/backup/version\.txt"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot4: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot4.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot4 -> installation simulee, sauvegarde, menu en boucle avec set /p, "
          "sous-programmes call :label avec parametres")


SCENARIOS = {
    "lot1": run_lot1,
    "lot2": run_lot2,
    "lot3": run_lot3,
    "lot4": run_lot4,
}


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    iso = sys.argv[1]
    names = sys.argv[2:] or list(SCENARIOS)
    for n in names:
        if n not in SCENARIOS:
            raise SystemExit("unknown scenario: %s" % n)
        SCENARIOS[n](iso, None)


if __name__ == "__main__":
    main()
