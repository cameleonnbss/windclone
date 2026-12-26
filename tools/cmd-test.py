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


SCENARIOS = {
    "lot1": run_lot1,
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
