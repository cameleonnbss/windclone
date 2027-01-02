#!/usr/bin/env python3
"""WindClone — end-to-end tests for the native cmd.exe / batch interpreter.

Boots the real ISO in QEMU, opens a Command Prompt from Win+R and runs the
`rootfs/tmp/lot*.bat` scripts that ship in the ISO. Every assertion is a line
of the serial log written by the kernel or by the shell.

    tools/tests/cmd-test.py <iso> [scenario ...]

Scenarios: lot1 (batch language), lot2 (base commands), lot3 (system
commands), lot4 (realistic scripts). With no scenario, all four run.
"""
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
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


def open_cmd(iso, tag, real_rtc=False):
    disk = qd._fresh_disk("cmdtest-" + tag)
    log, monp, qmpp = ("/tmp/wc-cmd-%s.log" % tag,
                       "/tmp/wc-cmd-%s-mon" % tag,
                       "/tmp/wc-cmd-%s-qmp" % tag)
    proc, mon, W, H = qd._wc_boot(iso, disk, log, monp, qmpp, real_rtc=real_rtc)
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
                r"shell: sc query AudioSrv state=(RUNNING|STOPPED) real=1",
                r"shell: schtasks create task=Backup cmd=echo hive=/schtasks\.hive",
                r"shell: schtasks query task=Backup cmd=echo hive=/schtasks\.hive",
                r"shell: schtasks delete task=Backup hive=/schtasks\.hive",
                r"shell: net user simulate local-accounts",
                r"shell: ping real host=127\.0\.0\.1 ip=127\.0\.0\.1 icmp-real=1 loopback=1",
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=4 received=4",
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
          "ping ICMP reel (loopback), refus DNS explicite, ipconfig reel, chkdsk lecture seule")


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


def _open_cmd_disk(iso, disk, tag):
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


def run_lot5(iso, shot=None):
    disk = qd._fresh_disk("cmdtest-lot5")
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot5")
    try:
        mark = len(read_log(log))
        mon.type_fast("run sleep 30\n")
        wait_for(log, r"proc: spawned /bin/sleep as pid", 25, mark)
        time.sleep(0.5)
        mark = len(read_log(log))
        mon.type_fast("bat lot5\n")
        wait_for(log, r"shell: batch file /tmp/lot5\.bat", 30, mark)
        wait_for(log, r"shell: choice prompt c=YN", 30, mark)
        mon.qmp.chord("y")
        time.sleep(0.2)
        wait_for(log, r"shell: choice c=YN picked=Y errorlevel=1", 15, mark)
        wait_for(log, r"shell: choice prompt c=AB", 15, mark)
        mon.qmp.chord("b")
        time.sleep(0.2)
        wait_for(log, r"shell: choice c=AB picked=B errorlevel=2", 15, mark)
        wait_for(log, r"shell: choice prompt c=YN", 15, mark)
        mon.qmp.chord("n")
        time.sleep(0.2)
        wait_for(log, r"shell: choice c=YN picked=N errorlevel=2", 15, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot5\.bat", 60, mark)
        wait_for(log, r"LOT5-TERMINE", 15, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch if true 'echo CHOICE-Y-OK'",
                r"shell: batch if true 'echo CHOICE-B-OK'",
                r"shell: batch if true 'echo CHOICE-N-OK'",
                r"shell: batch for /l ran 3 commands",
                r"shell: batch exec 'echo L-1'",
                r"shell: batch exec 'echo L-3'",
                r"shell: batch exec 'echo L-5'",
                r"shell: batch for /r ran 3 commands base=tmp/l5 pattern=\*\.txt",
                r"shell: batch exec 'echo REC=/tmp/l5/a\.txt'",
                r"shell: batch for /f source=command lines=1",
                r"shell: batch exec 'echo CMD=bonjour-forf'",
                r"shell: batch if true 'echo DIR-EXIST-OK'",
                r"shell: batch if true 'echo FILE-EXIST-OK'",
                r"shell: batch if true 'echo CMDEXT-OK'",
                r"shell: rd /s /q tmp/l5/gone removed=",
                r"shell: batch if true 'echo RD-SQ-OK'",
                r"shell: rd /s tmp/l5/gone2 removed=",
                r"shell: batch if true 'echo RD-S-OK'",
                r"shell: del /s tmp/l5/deltree/\*\.tmp deleted=1",
                r"shell: batch if true 'echo DEL-S-OK'",
                r"shell: batch if true 'echo DEL-S-KEEP-OK'",
                r"shell: attrib \+r /tmp/l5/a\.txt r=1 s=0 h=0",
                r"shell: attrib \+s /tmp/l5/a\.txt r=1 s=1 h=0",
                r"shell: attrib query /tmp/l5/a\.txt r=1 s=1 h=0",
                r"shell: redirect refused - cannot open '[^']*tmp/l5/a\.txt'",
                r"shell: moved /tmp/l5/m1\.txt -> /tmp/l5/m2\.txt \(replaced existing\)",
                r"shell: batch if true 'echo MOVE-Y-OK'",
                r"shell: copied /tmp/l5/b1\.txt -> /tmp/l5/b2\.txt",
                r"shell: batch if true 'echo COPY-B-OK'",
                r"shell: resolve find rel\.txt -> /tmp/l5/rel\.txt",
                r"shell: resolve sort rel\.txt -> /tmp/l5/rel\.txt",
                r"shell: resolve fc rel\.txt -> /tmp/l5/rel\.txt",
                r"shell: find exited with 0",
                r"shell: sort exited with 0",
                r"shell: fc exited with 0",
                r"shell: batch setx WCTEST=bonjour",
                r"shell: batch exec 'echo SETX=bonjour'",
                r"shell: reg add HKLM\\Software\\WindClone /v Version value=0\.1\.581 hive=/registry\.hive",
                r"shell: reg query HKLM\\Software\\WindClone /v Version value=0\.1\.581",
                r"shell: reg export HKLM\\Software\\WindClone -> tmp/reg\.reg count=2",
                r"shell: reg delete HKLM\\Software\\WindClone /v Owner",
                r"shell: reg query HKLM\\Software\\WindClone missing",
                r"shell: reg import tmp/reg\.reg count=2 hive=/registry\.hive",
                r"shell: reg query HKLM\\Software\\WindClone /v Owner value=Matt",
                r"shell: ping real host=127\.0\.0\.1 ip=127\.0\.0\.1 icmp-real=1 loopback=1 count=2 received=2",
                r"timeout_ms=100 ttl=128 size=32",
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=3 received=3",
                r"shell: taskkill /im sleep killed=1",
                r"shell: batch if true 'echo TASKKILL-IM-OK'"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot5: missing proof %r" % pat)
        if re.search(r"shell: batch if true 'echo CHOICE-Y-WRONG'", text):
            raise SystemExit("cmd-test lot5: wrong choice branch ran")
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot5.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.5)
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot5b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot5b\n")
        wait_for(log, r"shell: batch file /tmp/lot5b\.bat", 30, mark)
        wait_for(log, r"LOT5B-TERMINE", 30, mark)
        if not re.search(r"disk_load: attrs /tmp/l5/a\.txt hidden=0 readonly=1 system=1", read_log(log)):
            raise SystemExit("cmd-test lot5 reboot: disk_load did not restore +R/+S")
        text = read_log(log)[mark:]
        for pat in (
                r"shell: reg query HKLM\\Software\\WindClone /v Owner value=Matt hive=/registry\.hive",
                r"shell: batch if true 'echo REG-PERSIST-OK'",
                r"shell: attrib query /tmp/l5/a\.txt r=1 s=1 h=0",
                r"shell: batch if true 'echo REG-EXPORT-PERSIST-OK'",
                r"shell: batch setx WCTEST=bonjour",
                r"shell: batch if true 'echo SETX-PERSIST-OK'"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot5 reboot: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot5b.png")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot5 -> choice, for /l /r /f commande, if exist dossier + cmdextversion, "
          "rd /s /q, del /s, attrib +R/+S persistants, move /y, copy /b, find/sort/fc relatifs, "
          "setx, reg ruche disque export/import et redemarrage, ping -n/-w, taskkill /im")


def run_lot12(iso, shot=None):
    disk = qd._fresh_disk("cmdtest-lot12")
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot12")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot12\n")
        wait_for(log, r"LOT12-TERMINE", 60, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: ipconfig ip ",
                r"shell: ping real host=127\.0\.0\.1 ip=127\.0\.0\.1 icmp-real=1 loopback=1",
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=4 received=4",
                r"shell: net user add name=alice hive=/net\.hive",
                r"shell: net user add name=bobby hive=/net\.hive",
                r"shell: net user list count=2 hive=/net\.hive",
                r"shell: net user query name=alice hive=/net\.hive",
                r"shell: net localgroup add group=Administrators user=alice hive=/net\.hive",
                r"shell: net localgroup query group=Administrators members=1 hive=/net\.hive",
                r"shell: net localgroup query group=Users members=0 hive=/net\.hive",
                r"shell: schtasks create task=Tache12 cmd=ipconfig hive=/schtasks\.hive",
                r"shell: schtasks run task=Tache12 cmd=ipconfig real=1 hive=/schtasks\.hive",
                r"shell: schtasks query task=Tache12 cmd=ipconfig hive=/schtasks\.hive",
                r"shell: net user delete name=bobby hive=/net\.hive"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot12: missing proof %r" % pat)
        runpos = text.find("shell: schtasks run task=Tache12 cmd=ipconfig real=1")
        if runpos < 0 or not re.search(r"shell: ipconfig ip ", text[runpos:]):
            raise SystemExit("cmd-test lot12: schtasks /run did not execute the stored command")
        time.sleep(0.3)
        mon.shot("/tmp/wc-cmd-lot12.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.5)
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot12b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot12b\n")
        wait_for(log, r"LOT12B-TERMINE", 40, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: net user account name=alice hive=/net\.hive",
                r"shell: net localgroup query group=Administrators members=1 hive=/net\.hive",
                r"shell: schtasks run task=Tache12 cmd=ipconfig real=1 hive=/schtasks\.hive",
                r"shell: schtasks delete task=Tache12 hive=/schtasks\.hive",
                r"shell: net user delete name=alice hive=/net\.hive",
                r"shell: net localgroup delete group=Administrators user=alice hive=/net\.hive"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot12 reboot: missing proof %r" % pat)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot12 -> ipconfig reel, ping ICMP reel, net user/localgroup persistants, "
          "schtasks /run execute la tache reelle apres redemarrage")


def run_lot11(iso, shot=None):
    disk = qd._fresh_disk("cmdtest-lot11")
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot11")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot11\n")
        wait_for(log, r"LOT11-TERMINE", 60, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: reg add HKLM\\Software\\WCLot11 /v T1 value=bonjour hive=/registry\.hive type=REG_SZ",
                r"shell: reg add HKLM\\Software\\WCLot11 /v T2 value=C:\\outils hive=/registry\.hive type=REG_EXPAND_SZ",
                r"shell: reg add HKLM\\Software\\WCLot11 /v T3 value=255 hive=/registry\.hive type=REG_DWORD",
                r"shell: reg query HKLM\\Software\\WCLot11 /v T3 value=255 hive=/registry\.hive type=REG_DWORD",
                r"shell: reg add HKCU\\Software\\WCLot11 /v U2 value=16 hive=/registry-hkcu\.hive type=REG_DWORD",
                r"shell: reg export HKCU\\Software\\WCLot11 -> tmp/hkcu11\.reg count=2 hive=/registry-hkcu\.hive",
                r"shell: reg import tmp/hkcu11\.reg count=2 hive=/registry-hkcu\.hive",
                r"shell: reg query HKCU\\Software\\WCLot11 /v U1 value=utilisateur hive=/registry-hkcu\.hive type=REG_SZ",
                r"shell: reg query HKLM\\Software\\WCLot11 missing",
                r"shell: batch setx WCL11=user-val",
                r"shell: batch setx /m WCSYS11=sys-val",
                r"shell: batch exec 'echo U=user-val S=sys-val'"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot11: missing proof %r" % pat)
        time.sleep(0.3)
        mon.shot("/tmp/wc-cmd-lot11.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.5)
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot11b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot11b\n")
        wait_for(log, r"LOT11B-TERMINE", 40, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: reg query HKLM\\Software\\WCLot11 /v T3 value=255 hive=/registry\.hive type=REG_DWORD",
                r"shell: reg query HKCU\\Software\\WCLot11 /v U1 value=utilisateur hive=/registry-hkcu\.hive type=REG_SZ",
                r"shell: batch exec 'echo U=user-val S=sys-val'"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot11 reboot: missing proof %r" % pat)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot11 -> reg REG_SZ/REG_EXPAND_SZ/REG_DWORD (hex), ruche HKCU separee "
          "et persistante, export/import type, setx utilisateur et /m systeme persistants")


def run_lot10(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot10")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot10\n")
        wait_for(log, r"shell: batch file /tmp/lot10\.bat", 30, mark)
        wait_for(log, r"LOT10-TERMINE", 90, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot10\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: attrib query /tmp/l10/src/a\.txt r=0 s=0 h=0 a=1",
                r"shell: attrib -a /tmp/l10/src/a\.txt r=0 s=0 h=0 a=0",
                r"shell: attrib \+a /tmp/l10/src/sub/c\.txt r=0 s=0 h=0 a=1",
                r"shell: attrib \+h \+r /tmp/l10/dir1 r=1 s=0 h=1 a=0",
                r"shell: attrib query /tmp/l10/dir1 r=1 s=0 h=1 a=0",
                r"shell: xcopy tmp/l10/src -> tmp/l10/x1 files=3 bytes=8 e=1 mir=0 date=0",
                r"shell: batch if true 'echo XCOPY-E-OK'",
                r"shell: mirror removed /tmp/l10/x1/extra\.txt",
                r"shell: robocopy tmp/l10/src -> tmp/l10/x1 files=3 bytes=8 e=1 mir=1 date=0",
                r"shell: batch if true 'echo ROBOCOPY-MIR-OK'",
                r"shell: robocopy tmp/l10/src -> tmp/l10/x2 files=0 bytes=0 e=1 mir=0 date=1",
                r"shell: robocopy tmp/l10/src -> tmp/l10/x3 files=3 bytes=8 e=1 mir=0 date=1",
                r"shell: batch if true 'echo DATE-OK'",
                r"shell: batch exec 'echo REGEX-OK'",
                r"shell: batch exec 'echo REGEX-DOT-OK'",
                r"shell: type /tmp/l10/words\.txt",
                r"shell: type /tmp/l10/src/a\.txt"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot10: missing proof %r" % pat)
        for wrong in (r"DATE-WRONG",):
            if re.search(r"shell: batch exec 'echo " + wrong, text):
                raise SystemExit("cmd-test lot10: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot10.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot10 -> attrib +A/-A/+H/+R/+S /S /D, xcopy /e, robocopy /mir et filtre /d, "
          "findstr /r, type multi-fichiers, tree")


def run_lot9(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot9")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot9\n")
        wait_for(log, r"shell: batch file /tmp/lot9\.bat", 30, mark)
        wait_for(log, r"LOT9-TERMINE", 60, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot9\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: chain seg 1 run 'sort /tmp/l9\.txt > /tmp/l9s\.txt'",
                r"shell: batch exec 'echo REDIR-OK'",
                r"shell: chain seg 1 run 'findstr alpha /tmp/l9\.txt'",
                r"shell: batch exec 'echo CHAIN-AND-OK'",
                r"shell: findstr exited with 1",
                r"shell: batch exec 'echo CHAIN-OR-OK'",
                r"shell: chain seg 2 skip 'echo CHAIN-AND-WRONG'",
                r"shell: chain seg 2 skip 'echo CHAIN-OR-WRONG'",
                r"shell: pipeline 2 stages",
                r"shell: batch exec 'echo PIPE-AND-OK'",
                r"shell: batch exec 'echo PIPE-OR-OK'",
                r"shell: redirect '2>' -> /tmp/l9err\.txt",
                r"shell: batch if true 'echo REDIR2-OK'",
                r"shell: redirect '2>&1' -> stdout",
                r"shell: batch exec 'echo MERGE21-OK'",
                r"shell: redirect '>>' -> /tmp/l9\.txt"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot9: missing proof %r" % pat)
        for wrong in (r"echo CHAIN-AND-WRONG", r"echo CHAIN-OR-WRONG"):
            if re.search(r"shell: batch exec '" + wrong, text):
                raise SystemExit("cmd-test lot9: wrong chain branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot9.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot9 -> redirections >, >>, <, 2>, 2>&1, tube |, chaines && et || "
          "avec propagation d'errorlevel a chaque etape")


def run_lot8(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot8")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot8\n")
        wait_for(log, r"shell: batch file /tmp/lot8\.bat", 30, mark)
        wait_for(log, r"LOT8-TERMINE", 60, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot8\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch set SUM=11",
                r"shell: batch exec 'echo PAREN=16'",
                r"shell: batch set HEXVAR=17",
                r"shell: batch set LITHEX=26",
                r"shell: batch exec 'echo COMBO=3'",
                r"shell: batch set BIT=19",
                r"shell: batch if true 'echo DEFINED-OK'",
                r"shell: batch if true 'echo NOTDEFINED-OK'",
                r"shell: batch block lines 1, else 1 -> then",
                r"shell: batch exec 'echo IF-ELSE-TRUE'",
                r"shell: batch if true 'echo IF-NOT-OK'",
                r"shell: batch if true 'echo IF-EXIST-OK'",
                r"shell: batch goto 'CIBLE' -> line \d+",
                r"shell: batch exec 'echo GOTO-IF-OK'",
                r"shell: batch call :ADDITION -> line \d+",
                r"shell: batch set RES=42",
                r"shell: batch exec 'echo ADD=42'",
                r"shell: batch call :SALUT -> line \d+",
                r"shell: batch exec 'echo SALUT-WindClone'",
                r"shell: batch call /tmp/lot8sub\.bat",
                r"shell: batch set SUBVAR=depuis-sous",
                r"shell: batch exit /b 7",
                r"shell: batch exec 'echo ERREUR=7'",
                r"shell: batch if true 'echo CALL-RETOUR-OK'",
                r"shell: batch call :RETOUR -> line \d+",
                r"shell: batch exec 'echo DANS-SOUS'",
                r"shell: batch exit /b 3",
                r"shell: batch exec 'echo RETOUR=3'",
                r"LOT8-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot8: missing proof %r" % pat)
        if re.search(r"GOTO-IF-WRONG", text):
            raise SystemExit("cmd-test lot8: goto from if did not skip the next line")
        if re.search(r"IF-ELSE-FALSE", text):
            raise SystemExit("cmd-test lot8: else branch ran on a true if")
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot8.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot8 -> set /a (operateurs, parentheses, hex), if exist/defined/errorlevel/not/else, "
          "goto:label depuis if, call:label avec parametres, call d'un script et exit /b")


def run_lot7(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot7")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot7\n")
        wait_for(log, r"shell: batch file /tmp/lot7\.bat", 30, mark)
        wait_for(log, r"LOT7-TERMINE", 60, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot7\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: delayed expansion on",
                r"shell: batch exec 'set /a TOTAL=0\+1'",
                r"shell: batch set TOTAL=1",
                r"shell: batch set TOTAL=10",
                r"shell: batch exec 'echo TOTAL=10'",
                r"shell: batch exec 'echo ITEM=rouge'",
                r"shell: batch exec 'echo ITEM=bleu'",
                r"shell: batch exec 'echo NX=a\.txt DP=C:\\tmp\\l7\\ FS=C:\\tmp\\l7\\a\.txt'",
                r"shell: batch for /r ran 2 commands base=tmp/l7/d1 pattern=\*\.txt",
                r"shell: batch exec 'echo REC=/tmp/l7/d1/sub/y\.txt'",
                r"shell: batch for /f file=tmp/l7/f\.txt lines=3 delims=: tokens=2 usebackq=0 skip=0",
                r"shell: batch exec 'echo EOL=un,deux'",
                r"shell: batch exec 'echo EOL=trois,quatre'",
                r"shell: batch for /f file=tmp/l7/f\.txt lines=3 delims=: tokens=2 usebackq=0 skip=2",
                r"shell: batch exec 'echo SKIP=trois,quatre'",
                r"shell: batch for /f source=command lines=1 delims= tokens=1 usebackq=1 skip=0",
                r"shell: batch exec 'echo BQ=USEBQ-OK'",
                r"shell: batch endlocal depth 0"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot7: missing proof %r" % pat)
        if re.search(r"shell: batch exec 'echo EOL=commentaire'", text):
            raise SystemExit("cmd-test lot7: eol=; did not skip the comment line")
        if re.search(r"shell: batch exec 'echo SKIP=un,deux'", text):
            raise SystemExit("cmd-test lot7: skip=2 did not skip the first two lines")
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot7.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot7 -> for /f usebackq/delims/tokens/skip/eol, for /l/r/liste, "
          "%~nx/%~dp/%~fs, expansion retardee !var! dans une boucle")


def run_lot6(iso, shot=None):
    disk = qd._fresh_disk("cmdtest-lot6")
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot6")
    try:
        mark = len(read_log(log))
        mon.type_fast("run sleep 30\n")
        wait_for(log, r"proc: spawned /bin/sleep as pid", 25, mark)
        time.sleep(0.5)
        m = re.search(r"proc: spawned /bin/sleep as pid (\d+)", read_log(log)[mark:])
        spid = int(m.group(1))
        mark = len(read_log(log))
        mon.type_fast("bat lot6\n")
        wait_for(log, r"LOT6-TERMINE", 60, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: reg add HKLM\\Software\\WindClone /v Persist value=oui hive=/registry\.hive",
                r"shell: schtasks create task=Tache6 cmd=echo hive=/schtasks\.hive",
                r"shell: sc query AudioSrv state=(RUNNING|STOPPED) real=1",
                r"shell: sc query WindCloneFS state=RUNNING real=1",
                r"shell: sc query WindMgr state=RUNNING real=1",
                r"shell: sc query Dhcp state=(RUNNING|STOPPED) real=1",
                r"tasklist: windclone-shell\s+1 ",
                r"tasklist: sleep\s+%d " % spid):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot6: missing proof %r" % pat)
        mark = len(read_log(log))
        mon.type_fast("taskkill /f /pid %d\n" % spid)
        wait_for(log, r"shell: taskkill killed pid %d" % spid, 20, mark)
        time.sleep(0.4)
        mark = len(read_log(log))
        mon.type_fast("tasklist\n")
        wait_for(log, r"shell: tasklist \d+ processes", 20, mark)
        if re.search(r"tasklist: sleep\s+%d " % spid, read_log(log)[mark:]):
            raise SystemExit("cmd-test lot6: taskkill /f /pid did not remove the process")
        if not re.search(r"tasklist: windclone-shell\s+1 ", read_log(log)[mark:]):
            raise SystemExit("cmd-test lot6: tasklist lost its real columns")
        time.sleep(0.3)
        mon.shot("/tmp/wc-cmd-lot6.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.5)
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot6b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot6b\n")
        wait_for(log, r"LOT6B-TERMINE", 40, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: reg query HKLM\\Software\\WindClone /v Persist value=oui hive=/registry\.hive",
                r"shell: schtasks query task=Tache6 cmd=echo hive=/schtasks\.hive",
                r"shell: schtasks delete task=Tache6 hive=/schtasks\.hive",
                r"shell: reg delete HKLM\\Software\\WindClone /v Persist"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot6 reboot: missing proof %r" % pat)
        time.sleep(0.3)
        mon.shot("/tmp/wc-cmd-lot6b.png")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot6 -> tasklist reel, taskkill /f /pid reel, sc query etat reel, "
          "reg et schtasks persistants apres redemarrage")


def run_lot13a(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot13a")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot13a\n")
        wait_for(log, r"shell: batch file /tmp/lot13a\.bat", 30, mark)
        wait_for(log, r"LOT13A-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot13a\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch set MAX=2147483647",
                r"shell: batch exec 'echo MAX=2147483647'",
                r"shell: batch set POW=1024",
                r"shell: batch exec 'echo POW=1024'",
                r"shell: batch set LOW=-2147483648",
                r"shell: batch exec 'echo LOW=-2147483648'",
                r"shell: batch set BIG=2147483648",
                r"shell: batch exec 'echo BIG=2147483648'",
                r"shell: batch set WIDE=4294967297",
                r"shell: batch exec 'echo WIDE=4294967297'",
                r"shell: batch set OCT=8",
                r"shell: batch set /a refused - overflow",
                r"shell: batch set /a refused - division by zero",
                r"shell: batch if true 'echo SETA-OVERFLOW-OK'",
                r"shell: batch if true 'echo SETA-DIVZERO-OK'",
                r"shell: batch set MUL=10000000000",
                r"shell: batch exec 'echo MUL=10000000000'",
                r"shell: reg add HKLM\\Software\\WCLot13 /v Bin value=DEADBEEF hive=/registry\.hive type=REG_BINARY",
                r"shell: reg query HKLM\\Software\\WCLot13 /v Bin value=DEADBEEF hive=/registry\.hive type=REG_BINARY",
                r"shell: reg add HKLM\\Software\\WCLot13 /v Multi value=un;deux hive=/registry\.hive type=REG_MULTI_SZ",
                r"shell: reg export HKLM\\Software\\WCLot13 -> tmp/lot13\.reg count=2",
                r"shell: reg import tmp/lot13\.reg count=2 hive=/registry\.hive",
                r"shell: findstr pattern=\"\^a\{3,4\}\$\" matches=2",
                r"shell: batch if true 'echo FINDSTR-BOUNDS-OK'",
                r"shell: xcopy tmp/l13/src -> tmp/l13/dst files=1 bytes=5 e=1 mir=0 date=0 attr=1 a=0 m=0",
                r"shell: attrib query /tmp/l13/dst/f\.txt r=1 s=1 h=1 a=1",
                r"shell: xcopy tmp/l13/m\.txt -> tmp/l13/mcopy\.txt files=1 bytes=5 e=0 mir=0 date=0 attr=1 a=1 m=1",
                r"shell: attrib query /tmp/l13/m\.txt r=0 s=0 h=0 a=0",
                r"shell: attrib query /tmp/l13/mcopy\.txt r=0 s=0 h=0 a=1",
                r"shell: batch if true 'echo XCOPY-M-OK'",
                r"shell: xcopy tmp/l13/s\.txt -> tmp/l13/scopy\.txt files=0 bytes=0 e=0 mir=0 date=0 attr=1 a=1 m=0",
                r"shell: batch if true 'echo XCOPY-A-SKIP-OK'",
                r"icmp: echo reply from 10\.0\.2\.2 seq 1 ttl \d+ bytes 32 rtt_ms \d+ loopback=0",
                r"shell: ping real host=10\.0\.2\.2 ip=10\.0\.2\.2 icmp-real=1 loopback=0 count=1 received=1",
                r"icmp: echo reply from 127\.0\.0\.1 seq 1 ttl \d+ bytes 40 rtt_ms \d+ loopback=1",
                r"shell: ping real host=127\.0\.0\.1 ip=127\.0\.0\.1 icmp-real=1 loopback=1 count=1 received=1",
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=2 received=2",
                r"shell: batch if false 'echo PING6-FAIL'",
                r"LOT13A-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot13a: missing proof %r" % pat)
        for wrong in (r"PING-GW-WRONG", r"PING-LOOP-WRONG", r"PING6-FAIL", r"COMP-SAME-WRONG"):
            if re.search(r"shell: batch exec 'echo " + wrong, text):
                raise SystemExit("cmd-test lot13a: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot13a.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot13a -> set /a 64 bits (MAX+1, 4294967296+1, octal 010, depassement, division par zero), "
          "reg REG_BINARY/REG_MULTI_SZ + export/import, findstr {n,m}, "
          "xcopy attributs (r/s/h/a), ping ICMP reel 10.0.2.2 + loopback noyau")


def run_lot13b(iso, shot=None):
    disk = qd._fresh_disk("cmdtest-lot13b")
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot13b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot13b\n")
        wait_for(log, r"shell: batch file /tmp/lot13b\.bat", 30, mark)
        wait_for(log, r"LOT13B-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: comp a=tmp/l13b/a\.txt b=tmp/l13b/b\.txt identical=1 bytes=\d+",
                r"shell: comp a=tmp/l13b/a\.txt b=tmp/l13b/c\.txt identical=0 offset=1",
                r"shell: batch if true 'echo COMP-DIFF-OK'",
                r"shell: tar -cf /tmp/l13b/archive\.tar -C /tmp/l13b a\.txt b\.txt",
                r"proc: spawned /bin/tar as pid \d+",
                r"shell: batch if true 'echo TAR-EXTRACT-OK'",
                r"shell: where name=tar path=/bin/tar found=1",
                r"shell: where name=lot13b\.bat path=/tmp/lot13b\.bat found=1",
                r"shell: where name=introuvable_xyz total=0",
                r"shell: batch if true 'echo WHERE-MISS-OK'",
                r"shell: tree tmp/l13b dirs=1 files=6",
                r"shell: fc exited with 0",
                r"shell: timeout seconds=1",
                r"shell: batch exec 'echo TIMEOUT-OK'",
                r"shell: batch assoc set key=\.wind value=WindDoc",
                r"shell: batch assoc query key=\.wind value=WindDoc",
                r"shell: batch ftype set key=WindDoc value=note %1",
                r"shell: batch ftype query key=WindDoc value=note %1",
                r"shell: batch exec 'echo ASSOC-FTYPE-SET-OK'",
                r"LOT13B-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot13b: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot13b.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.5)
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot13b2")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot13b2\n")
        wait_for(log, r"LOT13B2-TERMINE", 60, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch assoc query key=\.wind value=WindDoc",
                r"shell: batch ftype query key=WindDoc value=note %1",
                r"shell: batch assoc delete key=\.wind",
                r"shell: batch if true 'echo ASSOC-DEL-OK'",
                r"shell: batch ftype delete key=WindDoc",
                r"LOT13B2-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot13b reboot: missing proof %r" % pat)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot13b -> tar reel (/bin/tar cree/liste/extrait), where, comp, tree, fc, "
          "timeout /t 1 reel, start, assoc/ftype persistants apres redemarrage")


def run_lot13c(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot13c")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot13c\n")
        wait_for(log, r"shell: batch file /tmp/lot13c\.bat", 30, mark)
        wait_for(log, r"LOT13C-TERMINE", 90, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch call :SHOW -> line \d+",
                r"shell: batch exec 'echo SHOW0=lot13c SHOW1=A1'",
                r"shell: batch exec 'echo AVANT=global ARG='",
                r"shell: batch setlocal depth 1",
                r"shell: batch exec 'echo DANS=local'",
                r"shell: batch shift args now %1=deux",
                r"shell: batch exec 'echo SUB1=un SUB2=deux'",
                r"shell: batch exec 'echo AFTER-SHIFT=deux trois'",
                r"shell: batch if true 'echo SHIFT-OK'",
                r"shell: batch endlocal depth 0",
                r"shell: batch exec 'echo HORS=global'",
                r"shell: delayed expansion on",
                r"shell: batch set N=6",
                r"shell: batch exec 'echo DELAYED=6'",
                r"shell: batch exec 'echo DELAYED-OFF='",
                r"shell: batch call :OUTER -> line \d+",
                r"shell: batch exec 'echo INNER-OK'",
                r"shell: batch exec 'echo OUTER-RETURN'",
                r"shell: batch ran \d+ commands from /tmp/lot13c\.bat",
                r"LOT13C-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot13c: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot13c.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot13c -> setlocal/endlocal (variables, delayed expansion), shift de %1..%9, "
          "call :label imbrique et retour, !var! dans une boucle")


def run_lot13d(iso, shot=None):
    import subprocess
    import tempfile
    www = "/tmp/wc-curl-www"
    os.makedirs(www, exist_ok=True)
    with open(os.path.join(www, "curl.txt"), "w") as fh:
        fh.write("bonjour-curl\n")
    srv = subprocess.Popen([sys.executable, "-m", "http.server", "8080", "--bind", "127.0.0.1", "--directory", www],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot13d")
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot13d\n")
            wait_for(log, r"shell: batch file /tmp/lot13d\.bat", 30, mark)
            wait_for(log, r"LOT13D-TERMINE", 120, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"shell: curl url=http://10\.0\.2\.2:8080/curl\.txt http=200 bytes=13 ok=1 secure=0 file=/tmp/l13curl\.txt timeout=0",
                    r"shell: batch if true 'echo CURL-FILE-OK'",
                    r"shell: findstr pattern=\"bonjour-curl\" matches=1",
                    r"shell: batch if true 'echo CURL-BODY-OK'",
                    r"shell: curl url=http://10\.0\.2\.2:8080/absent\.txt http=404 bytes=\d+ ok=0",
                    r"shell: batch if true 'echo CURL-404-OK'",
                    r"LOT13D-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot13d: missing proof %r" % pat)
            time.sleep(0.4)
            mon.shot("/tmp/wc-cmd-lot13d.png")
            if shot:
                mon.shot(shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=5)
        except Exception:
            srv.kill()
    print("    ok: lot13d -> curl HTTP reel via net_start_fetch (200 + fichier ecrit, 404 -> errorlevel 1)")


LOT14_SERVER = r'''
import http.server, socketserver
FULL = b"0123456789-resume-ok\n"
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    def log_message(self, *a):
        pass
    def send_body(self, code, data, extra=None):
        self.send_response(code)
        self.send_header("Content-Length", str(len(data)))
        if extra:
            for k, v in extra.items():
                self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(data)
    def do_HEAD(self):
        self.send_response(200)
        self.send_header("Content-Length", "123")
        self.send_header("X-Probe", "head-ok")
        self.end_headers()
    def do_GET(self):
        if self.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/final.txt")
            self.send_header("Content-Length", "0")
            self.end_headers()
        elif self.path == "/final.txt":
            self.send_body(200, b"final-redirect-ok\n")
        elif self.path == "/partial.txt":
            self.send_body(200, FULL[:5])
        elif self.path == "/resume.txt":
            rng = self.headers.get("Range")
            if rng and rng.startswith("bytes="):
                spec = rng[6:].strip()
                start = int(spec.split("-")[0]) if spec.split("-")[0] else 0
                if start < len(FULL):
                    self.send_body(206, FULL[start:],
                                   {"Content-Range": "bytes %d-%d/%d" % (start, len(FULL) - 1, len(FULL))})
                else:
                    self.send_body(416, b"")
            else:
                self.send_body(200, FULL)
        elif self.path == "/head":
            self.send_body(200, b"head-body")
        else:
            self.send_body(404, b"absent\n")
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n)
        self.send_body(200, b"POST:" + body + b"\n")
    def do_PUT(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n)
        self.send_body(200, b"PUT:" + body + b"\n")
socketserver.TCPServer.allow_reuse_address = True
http.server.ThreadingHTTPServer(("127.0.0.1", 8080), H).serve_forever()
'''


def run_lot14a(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot14a")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot14a\n")
        wait_for(log, r"shell: batch file /tmp/lot14a\.bat", 30, mark)
        wait_for(log, r"LOT14A-TERMINE", 150, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot14a\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: ping real host=10\.0\.2\.2 ip=10\.0\.2\.2 icmp-real=1 loopback=0 count=1 received=1 .*timeout_ms=1500 ttl=\d+ size=32 .* dns=0",
                r"shell: ping real host=localhost ip=127\.0\.0\.1 icmp-real=1 loopback=1 count=2 received=2 .*timeout_ms=500 ttl=\d+ size=48 .* dns=0",
                r"icmp: echo reply from 127\.0\.0\.1 seq 2 ttl \d+ bytes 48 rtt_ms \d+ loopback=1",
                r"dns: resolved example\.com -> \d+\.\d+\.\d+\.\d+",
                r"shell: ping real host=example\.com ip=\d+\.\d+\.\d+\.\d+ icmp-real=1 .* dns=1",
                r"shell: ping refused host=nom-introuvable-wc\.invalid reason=dns-failed icmp-real=0",
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=2 received=2",
                r"LOT14A-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot14a: missing proof %r" % pat)
        for wrong in (r"PING-GW-WRONG", r"PING-LOCAL-WRONG", r"PING-BAD-DNS-WRONG", r"PING-IPV6-WRONG"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot14a: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot14a.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot14a -> ping DNS reel (example.com resolu, nom invalide refuse), "
          "options -n/-l/-w, 2 reponses loopback taille 48, IPv6 refuse")


def run_lot14b(iso, shot=None):
    import subprocess
    import tempfile
    srv_path = "/tmp/wc-lot14-http.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT14_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot14b", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot14b\n")
            wait_for(log, r"shell: batch file /tmp/lot14b\.bat", 30, mark)
            wait_for(log, r"LOT14B-TERMINE", 240, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"http: redirect to /final\.txt",
                    r"net: following redirect to /final\.txt",
                    r"shell: curl url=http://10\.0\.2\.2:8080/redirect http=200 bytes=\d+ ok=1 secure=0 file=/tmp/l14redir\.txt timeout=0 method=GET resume=0",
                    r"shell: findstr pattern=\"final-redirect-ok\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/partial\.txt http=200 bytes=5 ok=1 secure=0 file=/tmp/l14resume\.txt timeout=0 method=GET resume=0",
                    r"shell: curl url=http://10\.0\.2\.2:8080/resume\.txt http=206 bytes=21 ok=1 secure=0 file=/tmp/l14resume\.txt timeout=0 method=GET resume=5",
                    r"shell: findstr pattern=\"0123456789-resume-ok\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/post http=200 bytes=\d+ ok=1 secure=0 file=/tmp/l14post\.txt timeout=0 method=POST resume=0",
                    r"shell: findstr pattern=\"POST:postdata=42\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/head http=200 bytes=0 ok=1 secure=0 file=/tmp/curl\.out timeout=0 method=HEAD resume=0",
                    r"shell: curl url=http://10\.0\.2\.2:8080/put http=200 bytes=\d+ ok=1 secure=0 file=/tmp/l14put\.txt timeout=0 method=PUT resume=0",
                    r"shell: findstr pattern=\"PUT:putdata=7\" matches=1",
                    r"shell: curl url=https://example\.com/ http=200 bytes=\d+ ok=1 secure=1 .* timeout=0 method=GET resume=0",
                    r"tls: .*CERT VALIDE",
                    r"shell: findstr pattern=\"Example Domain\" matches=1",
                    r"LOT14B-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot14b: missing proof %r" % pat)
            for wrong in (r"CURL-REDIR-FAIL", r"CURL-REDIR-BODY-FAIL", r"CURL-RESUME-FAIL",
                          r"CURL-RESUME-BODY-FAIL", r"CURL-POST-FAIL", r"CURL-PUT-FAIL",
                          r"CURL-HTTPS-FAIL", r"CURL-HTTPS-BODY-FAIL"):
                if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot14b: wrong branch ran: %s" % wrong)
            time.sleep(0.4)
            mon.shot("/tmp/wc-cmd-lot14b.png")
            if shot:
                mon.shot(shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=5)
        except Exception:
            srv.kill()
    print("    ok: lot14b -> curl redirection 302 suivie, reprise Range 206 (5 -> 21 octets), "
          "POST/PUT/HEAD, HTTPS reel example.com avec certificat valide")


def run_lot14c(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot14c")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot14c\n")
        wait_for(log, r"shell: batch file /tmp/lot14c\.bat", 30, mark)
        wait_for(log, r"LOT14C-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: tar -czf /tmp/l14t/archive\.tar\.gz -C /tmp/l14t a\.txt b\.txt",
                r"proc: spawned /bin/tar as pid \d+",
                r"shell: findstr pattern=\"a\.txt\" matches=\d+",
                r"shell: comp a=tmp/l14t/a\.txt b=tmp/l14t/out/a\.txt identical=1 bytes=\d+",
                r"proc: spawned /bin/gzip as pid \d+",
                r"LOT14C-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot14c: missing proof %r" % pat)
        for wrong in (r"TAR-GZ-CREATE-FAIL", r"TAR-GZ-LIST-FAIL", r"TAR-GZ-EXTRACT-FAIL",
                      r"TAR-GZ-COMP-FAIL", r"TAR-GZ-TEST-FAIL"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot14c: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot14c.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot14c -> tar -czf/-tzf/-xzf avec gzip reel (archive .tar.gz, liste, extraction, "
          "comp identique, gzip -t)")


def run_lot14d(iso, shot=None):
    disk = qd._fresh_disk("cmdtest-lot14d")
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot14d")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot14d\n")
        wait_for(log, r"shell: batch file /tmp/lot14d\.bat", 30, mark)
        wait_for(log, r"LOT14D-TERMINE", 150, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch assoc set key=\.a40 value=Type40",
                r"shell: batch assoc list count=40",
                r"shell: batch ftype set key=Type40 value=note %1",
                r"shell: batch ftype refused - target not found",
                r"shell: batch assoc refused - bad extension",
                r"LOT14D-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot14d: missing proof %r" % pat)
        for wrong in (r"FTYPE-INVALID-WRONG", r"ASSOC-INVALID-WRONG", r"ASSOC-40-FAIL", r"FTYPE-40-FAIL"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot14d: wrong branch ran: %s" % wrong)
    finally:
        qd._wc_close(proc, mon)
    proc, mon, W, H, log = _open_cmd_disk(iso, disk, "lot14d2")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot14d2\n")
        wait_for(log, r"shell: batch file /tmp/lot14d2\.bat", 30, mark)
        wait_for(log, r"LOT14D2-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch assoc list count=40",
                r"shell: batch assoc query key=\.a40 value=Type40",
                r"shell: batch ftype query key=Type40 value=note %1",
                r"LOT14D2-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot14d reboot: missing proof %r" % pat)
        for wrong in (r"ASSOC-PERSIST-1-FAIL", r"ASSOC-PERSIST-40-FAIL", r"FTYPE-PERSIST-40-FAIL"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot14d reboot: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot14d.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot14d -> assoc/ftype 40 entrees (sans plafond 32), validation cible "
          "ftype et extension assoc, persistance apres redemarrage")


def run_lot14e(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot14e")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot14e\n")
        wait_for(log, r"shell: batch file /tmp/lot14e\.bat", 30, mark)
        wait_for(log, r"LOT14E-TERMINE", 90, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch exec 'echo S0=lot14e ARGS=A B C D'",
                r"shell: batch shift args now %1=C n=2",
                r"shell: batch exec 'echo AFTER2=C D *'",
                r"shell: batch if true 'echo SHIFT2-OK'",
                r"shell: batch shift args now %1=D n=1",
                r"shell: batch if true 'echo SHIFT1-OK'",
                r"shell: batch setlocal depth 1",
                r"shell: batch if true 'echo SETLOCAL-CWD-OK'",
                r"shell: batch endlocal depth 0",
                r"LOT14E-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot14e: missing proof %r" % pat)
        for wrong in (r"LOCAL-CWD-WRONG",):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot14e: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot14e.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot14e -> shift /2 et /1 (sans toucher %0), setlocal/endlocal restaure le repertoire courant")


LOT15_SERVER = r'''
import http.server, socketserver
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    def log_message(self, *a):
        pass
    def send_body(self, code, data, extra=None):
        self.send_response(code)
        self.send_header("Content-Length", str(len(data)))
        if extra:
            for k, v in extra.items():
                self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(data)
    def do_GET(self):
        if self.path == "/cookie":
            self.send_body(200, b"cookie-set\n", {"Set-Cookie": "session=abc123; Path=/"})
        elif self.path == "/show":
            lines = [
                "X-Test: %s" % self.headers.get("X-Test", ""),
                "User-Agent: %s" % self.headers.get("User-Agent", ""),
                "Cookie: %s" % (self.headers.get("Cookie") or ""),
            ]
            self.send_body(200, ("\n".join(lines) + "\n").encode())
        elif self.path == "/status404":
            self.send_body(404, b"not-found-body\n")
        elif self.path == "/ok":
            self.send_body(200, b"lot15-ok\n")
        else:
            self.send_body(404, b"absent\n")
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n)
        ct = self.headers.get("Content-Type", "")
        self.send_body(200, b"FORM:" + body + b"\nCT:" + ct.encode() + b"\n")
socketserver.TCPServer.allow_reuse_address = True
http.server.ThreadingHTTPServer(("127.0.0.1", 8080), H).serve_forever()
'''


def run_lot15a(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot15a")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot15a\n")
        wait_for(log, r"shell: batch file /tmp/lot15a\.bat", 30, mark)
        wait_for(log, r"LOT15A-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot15a\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=2 received=2",
                r"shell: ping real host=localhost ip=127\.0\.0\.1 icmp-real=1 loopback=1 count=1 received=1 .* dns=0",
                r"shell: batch if false 'echo PING6-WRONG'",
                r"shell: tar -cjf /tmp/l15a/a\.tar\.bz2 -C /tmp/l15a a\.txt",
                r"shell: batch if false 'echo TAR-BZIP2-WRONG'",
                r"shell: tar -cJf /tmp/l15a/a\.tar\.xz -C /tmp/l15a a\.txt",
                r"shell: batch if false 'echo TAR-XZ-WRONG'",
                r"shell: tar -xjf /tmp/l15a/a\.tar\.bz2 -C /tmp/l15a/outbz",
                r"shell: comp a=tmp/l15a/a\.txt b=tmp/l15a/outbz/a\.txt identical=1",
                r"shell: tar -xJf /tmp/l15a/a\.tar\.xz -C /tmp/l15a/outxz",
                r"shell: comp a=tmp/l15a/a\.txt b=tmp/l15a/outxz/a\.txt identical=1",
                r"shell: batch if false 'echo TAR-BZ2-COMP-FAIL'",
                r"shell: batch if false 'echo TAR-XZ-COMP-FAIL'",
                r"shell: tar -czf /tmp/l15a/a\.tar\.gz -C /tmp/l15a a\.txt",
                r"shell: batch if false 'echo TAR-GZIP-WRONG'",
                r"shell: findstr pattern=\"a\.txt\" matches=\d+",
                r"shell: comp a=tmp/l15a/a\.txt b=tmp/l15a/out/a\.txt identical=1 bytes=\d+",
                r"shell: batch if false 'echo TAR-EXTRACT-WRONG'",
                r"LOT15A-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot15a: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot15a.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot15a -> ping IPv6 ::1 reel, ping IPv4 loopback reel, "
          "tar bzip2/xz/gzip cree, extrait et compare octet par octet")


def run_lot15b(iso, shot=None):
    import subprocess
    srv_path = "/tmp/wc-lot15-http.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT15_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot15b", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot15b\n")
            wait_for(log, r"shell: batch file /tmp/lot15b\.bat", 30, mark)
            wait_for(log, r"LOT15B-TERMINE", 240, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"http: cookie stored name=session",
                    r"shell: curl url=http://10\.0\.2\.2:8080/cookie http=200 bytes=\d+ ok=1 .*method=GET resume=0 exit=0 cookies=1 headers=0",
                    r"shell: findstr pattern=\"session\" matches=1",
                    r"shell: findstr pattern=\"abc123\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/show http=200 .* exit=0 cookies=1 headers=0",
                    r"shell: findstr pattern=\"Cookie: session=abc123\" matches=1",
                    r"shell: findstr pattern=\"Cookie: inline=yes\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/show http=200 .* exit=0 .* headers=2",
                    r"shell: findstr pattern=\"X-Test: windclone\" matches=1",
                    r"shell: findstr pattern=\"User-Agent: WC-Curl/15\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/form http=200 .*method=POST resume=0 exit=0",
                    r"shell: findstr pattern=\"FORM:user=alice&role=admin\" matches=1",
                    r"shell: findstr pattern=\"CT:application/x-www-form-urlencoded\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/status404 http=404 bytes=\d+ ok=0 .* exit=0",
                    r"shell: batch exec 'echo RC404=0'",
                    r"shell: findstr pattern=\"not-found-body\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/status404 http=404 .* exit=22",
                    r"shell: batch exec 'echo RC404F=22'",
                    r"shell: curl url=http://nom-introuvable-lot15\.invalid/ http=0 bytes=0 ok=0 .* exit=6",
                    r"shell: batch exec 'echo RCDNS=6'",
                    r"shell: curl url=ftp://10\.0\.2\.2/fichier http=0 bytes=0 ok=0 secure=0 exit=1",
                    r"shell: batch exec 'echo RCPROTO=1'",
                    r"shell: curl url=http:// http=0 bytes=0 ok=0 secure=0 exit=3",
                    r"shell: batch exec 'echo RCURL=3'",
                    r"shell: curl refused - usage exit=2",
                    r"shell: batch exec 'echo RCUSAGE=2'",
                    r"shell: curl url=http://10\.0\.2\.2:8080/ok http=200 .* exit=0",
                    r"shell: findstr pattern=\"lot15-ok\" matches=1",
                    r"LOT15B-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot15b: missing proof %r" % pat)
            for wrong in (r"CURL-COOKIE-SET-FAIL", r"CURL-JAR-MISSING-FAIL", r"CURL-JAR-VALUE-FAIL",
                          r"CURL-COOKIE-SEND-FAIL", r"CURL-COOKIE-HEADER-FAIL", r"CURL-COOKIE-INLINE-FAIL",
                          r"CURL-HEADER-FAIL", r"CURL-HEADER-VALUE-FAIL", r"CURL-USERAGENT-FAIL",
                          r"CURL-FORM-FAIL", r"CURL-FORM-BODY-FAIL", r"CURL-FORM-CT-FAIL",
                          r"CURL-404-NOFAIL-WRONG", r"CURL-404-BODY-FAIL", r"CURL-22-WRONG",
                          r"CURL-6-WRONG", r"CURL-1-WRONG", r"CURL-3-WRONG", r"CURL-2-WRONG",
                          r"CURL-OK-FAIL", r"CURL-OK-BODY-FAIL"):
                if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot15b: wrong branch ran: %s" % wrong)
            time.sleep(0.4)
            mon.shot("/tmp/wc-cmd-lot15b.png")
            if shot:
                mon.shot(shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=5)
        except Exception:
            srv.kill()
    print("    ok: lot15b -> curl jar de cookies -b/-c, en-tetes -H (X-Test, User-Agent), "
          "formulaire -d cumule, codes de sortie 0/1/2/3/6/22 et -f")


def run_lot15c(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot15c")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot15c\n")
        wait_for(log, r"shell: batch file /tmp/lot15c\.bat", 30, mark)
        wait_for(log, r"shell: choice prompt c=YN", 90, mark)
        mon.type_fast("y")
        wait_for(log, r"LOT15C-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch for /f file=tmp/l15c/data\.txt lines=3 delims=: tokens=2",
                r"shell: batch exec 'echo F=alpha'",
                r"shell: batch exec 'echo F=gamma'",
                r"shell: batch for /f source=command lines=3 delims=: tokens=3 .*skip=1",
                r"shell: batch exec 'echo CMD=20'",
                r"shell: batch exec 'echo CMD=30'",
                r"shell: batch for /l ran 3 commands",
                r"shell: batch exec 'echo L=3'",
                r"shell: batch for ran 3 commands",
                r"shell: batch exec 'echo ITEM=bleu'",
                r"shell: batch set CMP=1",
                r"shell: batch if true 'echo CMP-LT-OK'",
                r"shell: batch set EQ=1",
                r"shell: batch if true 'echo CMP-EQ-OK'",
                r"shell: batch set LOG=1",
                r"shell: batch if true 'echo LOG-AND-OK'",
                r"shell: batch set OR=1",
                r"shell: batch if true 'echo LOG-OR-OK'",
                r"shell: batch set NE=1",
                r"shell: batch exec 'echo NE=1'",
                r"shell: findstr pattern=\"\^alpha\[0-9\]\[0-9\]\[0-9\]\$\" matches=1",
                r"shell: findstr pattern=\"\[0-9\]\[0-9\]\" matches=\d+",
                r"shell: xcopy tmp/l15c/src\.txt -> tmp/l15c/dst\.txt files=1 bytes=\d+",
                r"shell: batch if true 'echo XCOPY-OK'",
                r"shell: robocopy tmp/l15c/rsrc -> tmp/l15c/rdst files=1 bytes=\d+",
                r"shell: batch if true 'echo ROBOCOPY-OK'",
                r"shell: choice c=YN picked=Y errorlevel=1",
                r"shell: batch if true 'echo CHOICE-Y-OK'",
                r"shell: timeout seconds=1",
                r"shell: batch exec 'echo TIMEOUT-OK'",
                r"shell: batch sync 'echo' pid \d+ done",
                r"LOT15C-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot15c: missing proof %r" % pat)
        for wrong in (r"FINDSTR-REGEX-FAIL", r"FINDSTR-DIGITS-FAIL", r"CHOICE-N-WRONG"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot15c: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot15c.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot15c -> for /f (fichier, commande, skip/tokens), for /l, for %%i, "
          "set /a comparaisons et logiques, findstr /r, xcopy/robocopy, choice, timeout, start")


def run_lot15d(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot15d")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot15d\n")
        wait_for(log, r"shell: batch file /tmp/lot15d\.bat", 30, mark)
        wait_for(log, r"shell: more pause page 1/2", 90, mark)
        mon.type_fast(" ")
        wait_for(log, r"LOT15D-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: findstr pattern=\"beta\" matches=1",
                r"shell: batch if false 'echo REDIR-APPEND-FAIL'",
                r"proc: spawned /bin/sort as pid \d+",
                r"shell: findstr pattern=\"seconde\" matches=1",
                r"shell: batch if false 'echo REDIR-IN-FAIL'",
                r"proc: spawned /bin/cat as pid \d+",
                r"shell: findstr pattern=\"cannot open\" matches=1",
                r"shell: batch if false 'echo REDIR-2AND1-FAIL'",
                r"shell: pipe stage 1 of 2: type /tmp/l15d/in\.txt",
                r"shell: pipe carried 17 bytes",
                r"shell: findstr source=pipe matches=1",
                r"shell: batch if false 'echo PIPE-INTERNAL-FAIL'",
                r"shell: pipe stage 1 of 2: dir /tmp",
                r"shell: findstr pattern=\"lot15d\.bat\" matches=1",
                r"shell: batch if false 'echo PIPE-DIR-FAIL'",
                r"shell: pipe stage 2 of 2: more",
                r"shell: more source=pipe",
                r"shell: more lines=20 pages=2 rows=16",
                r"shell: more pause page 1/2",
                r"shell: more page 2/2",
                r"shell: more done pages=2",
                r"LOT15D-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot15d: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot15d.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot15d -> redirections > >> < 2>&1, tubes entre commandes internes "
          "(type|findstr, dir|findstr) et | more pagine reellement")


def run_lot15e(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot15e")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot15e\n")
        wait_for(log, r"shell: batch file /tmp/lot15e\.bat", 30, mark)
        wait_for(log, r"LOT15E-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch call :SUB -> line \d+",
                r"shell: batch exec 'echo SUB-S=12 ARGS=5,7'",
                r"shell: batch set RC=12",
                r"shell: batch exec 'echo RETOUR=12 GE=yes LV13=no LT=no'",
                r"shell: batch if false 'echo EL-RC-WRONG'",
                r"shell: batch if false 'echo EL-GE-12-FAIL'",
                r"shell: batch if false 'echo EL-13-WRONG'",
                r"shell: batch if false 'echo EL-LT-12-WRONG'",
                r"shell: batch set OUTER=modifie",
                r"shell: batch exec 'echo LOCAL=modifie'",
                r"shell: batch endlocal depth 0",
                r"shell: batch exec 'echo APRES-APPEL=avant'",
                r"shell: batch if true 'echo SETLOCAL-RESTORE-OK'",
                r"shell: findstr exited with 1",
                r"shell: batch if false 'echo EL-NOT-UPDATED-WRONG'",
                r"shell: batch if true 'echo EL-UPDATED-OK'",
                r"shell: batch call :INNER -> line \d+",
                r"shell: batch exec 'echo INNER=one'",
                r"shell: batch exec 'echo NESTED-BACK'",
                r"shell: batch goto '.*' -> line \d+",
                r"shell: batch if true 'echo CALL-MARKER-OK'",
                r"LOT15E-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot15e: missing proof %r" % pat)
        for wrong in (r"EL-RC-WRONG", r"EL-GE-12-FAIL", r"EL-13-WRONG", r"EL-LT-12-WRONG",
                      r"EL-NOT-UPDATED-WRONG"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot15e: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot15e.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot15e -> call :label avec arguments, goto :eof, setlocal/endlocal locaux "
          "dans un sous-programme, %errorlevel% et if errorlevel mis a jour")


LOT16_SERVER = r'''
import http.server, socketserver, ssl, threading, time
FULL = b"0123456789-resume-ok\n"
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    def log_message(self, *a):
        pass
    def send_body(self, code, data, extra=None):
        self.send_response(code)
        self.send_header("Content-Length", str(len(data)))
        if extra:
            for k, v in extra.items():
                self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(data)
    def do_GET(self):
        if self.path == "/file":
            self.send_body(200, b"file-body-lot16\n")
        elif self.path == "/slow":
            time.sleep(4)
            self.send_body(200, b"slow-lot16\n")
        elif self.path == "/secure":
            self.send_body(200, b"secure-lot16\n")
        elif self.path == "/partial.txt":
            self.send_body(200, FULL[:5])
        elif self.path == "/resume.txt":
            rng = self.headers.get("Range")
            if rng and rng.startswith("bytes="):
                spec = rng[6:].strip()
                start = int(spec.split("-")[0]) if spec.split("-")[0] else 0
                if start < len(FULL):
                    self.send_body(206, FULL[start:],
                                   {"Content-Range": "bytes %d-%d/%d" % (start, len(FULL) - 1, len(FULL))})
                else:
                    self.send_body(416, b"")
            else:
                self.send_body(200, FULL)
        elif self.path == "/status404":
            self.send_body(404, b"not-found-lot16\n")
        else:
            self.send_body(404, b"absent\n")
    def do_PUT(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n)
        rng = self.headers.get("Content-Range") or "none"
        ct = self.headers.get("Content-Type") or "none"
        if self.path == "/uploadbig":
            resp = (b"RECV:" + str(len(body)).encode() + b"\nRANGE:" + rng.encode() +
                    b"\nHEAD:" + body[:16] + b"\nTAIL:" + body[-16:] + b"\n")
        else:
            resp = b"UPLOAD:" + body + b"\nRANGE:" + rng.encode() + b"\nCT:" + ct.encode() + b"\n"
        self.send_body(200, resp)
class P(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    def log_message(self, *a):
        pass
    def do_GET(self):
        body = ("PROXY-TARGET:%s\nPROXY-HOST:%s\nproxy-body-lot17\n" %
                (self.path, self.headers.get("Host", ""))).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def do_CONNECT(self):
        # Lot 18 : vrai tunnel CONNECT vers le serveur HTTPS local.
        import socket, select
        try:
            host, port = self.path.rsplit(":", 1)
            up = socket.create_connection(("127.0.0.1", int(port)), timeout=5)
        except Exception:
            self.send_error(502, "connect refused")
            return
        self.wfile.write(b"HTTP/1.1 200 Connection Established\r\n\r\n")
        self.wfile.flush()
        down = self.connection
        socks = [down, up]
        try:
            while True:
                r, _, _ = select.select(socks, [], [], 10)
                if not r:
                    break
                for s in r:
                    data = s.recv(65536)
                    if not data:
                        raise EOFError
                    (up if s is down else down).sendall(data)
        except Exception:
            pass
        finally:
            try:
                up.close()
            except Exception:
                pass
        self.close_connection = True
socketserver.TCPServer.allow_reuse_address = True
httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 8080), H)
httpsd = http.server.ThreadingHTTPServer(("127.0.0.1", 8443), H)
proxyd = http.server.ThreadingHTTPServer(("127.0.0.1", 8888), P)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain("/tmp/wc-lot16-cert.pem", "/tmp/wc-lot16-key.pem")
httpsd.socket = ctx.wrap_socket(httpsd.socket, server_side=True)
threading.Thread(target=httpd.serve_forever, daemon=True).start()
threading.Thread(target=proxyd.serve_forever, daemon=True).start()
httpsd.serve_forever()
'''


def run_lot16a(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot16a")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot16a\n")
        wait_for(log, r"shell: batch file /tmp/lot16a\.bat", 30, mark)
        wait_for(log, r"LOT16A-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot16a\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: findstr pattern=\"cat\|dog\" matches=3",
                r"shell: findstr source=/tmp/l16a/animals\.txt matches=3",
                r"shell: findstr pattern=\"\^\(cat\|dog\)\$\" matches=2",
                r"shell: findstr pattern=\"\^\[a-c\]at\" matches=2",
                r"shell: findstr pattern=\"\^\[\^a-c\]\" matches=1",
                r"shell: findstr pattern=\"cat\|dog\" matches=1",
                r"shell: findstr patterns=2 matches=2",
                r"shell: findstr pattern=\"cat\" matches=2",
                r"shell: findstr source=/tmp/l16a/sub/deep\.txt matches=1",
                r"shell: findstr pattern=\"needle\" matches=1",
                r"shell: pipe stage 1 of 2: type /tmp/l16a/animals\.txt",
                r"shell: pipe stage 2 of 2: findstr /r \"bird\|dog\"",
                r"shell: findstr source=pipe matches=2",
                r"shell: batch if false 'echo ALT-FAIL'",
                r"shell: batch if false 'echo GROUP-FAIL'",
                r"shell: batch if false 'echo CLASS-FAIL'",
                r"shell: batch if false 'echo NEGCLASS-FAIL'",
                r"shell: batch if false 'echo LIT-FAIL'",
                r"shell: batch if false 'echo MULTI-FAIL'",
                r"shell: batch if false 'echo INVERT-FAIL'",
                r"shell: batch if false 'echo RECURSE-FAIL'",
                r"shell: batch if false 'echo PIPE-REGEX-FAIL'",
                r"LOT16A-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot16a: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot16a.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot16a -> findstr /r alternative |, groupes (), classes [a-c] et [^a-c], "
          "/c: litteral, plusieurs motifs, /v, /s recursif et tube a regex")


def run_lot16b(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot16b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot16b\n")
        wait_for(log, r"shell: batch file /tmp/lot16b\.bat", 30, mark)
        wait_for(log, r"shell: more pause page 1/2", 90, mark)
        mon.type_fast("\n")
        wait_for(log, r"shell: more enter line=17/20", 30, mark)
        wait_for(log, r"shell: more pause page 2/2", 30, mark)
        mon.type_fast(" ")
        wait_for(log, r"LOT16B-TERMINE", 120, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: more source=pipe",
                r"shell: more lines=20 pages=2 rows=16",
                r"shell: more page 1/2",
                r"shell: more pause page 1/2",
                r"shell: more enter line=17/20",
                r"shell: more pause page 2/2",
                r"shell: more done pages=2",
                r"LOT16B-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot16b: missing proof %r" % pat)
        if not re.search(r"more enter line=17/20.*more page 2/2.*more pause page 2/2.*more done pages=2", text, re.S):
            raise SystemExit("cmd-test lot16b: ordre entree/espace/done inattendu")
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot16b.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot16b -> more pagine a 16 lignes (hauteur reelle 17-1), Entree avance d'une "
          "ligne (17/20), Espace passe a la page suivante, fin pages=2")


def run_lot16c(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot16c")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot16c\n")
        wait_for(log, r"shell: batch file /tmp/lot16c\.bat", 30, mark)
        wait_for(log, r"LOT16C-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot16c\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch set MAX=9223372036854775807",
                r"shell: batch exec 'echo MAX=9223372036854775807'",
                r"shell: batch set MIN=-9223372036854775808",
                r"shell: batch exec 'echo MIN=-9223372036854775808'",
                r"shell: batch set SUM=9223372036854775800",
                r"shell: batch set POW=1099511627776",
                r"shell: batch set Q=3",
                r"shell: batch set OCT=8",
                r"shell: batch set HEX=4294967295",
                r"shell: batch set /a refused - bad expression",
                r"shell: batch set /a refused - overflow",
                r"shell: batch set /a refused - division by zero",
                r"shell: batch if true 'echo BADOCT-OK'",
                r"shell: batch if true 'echo OVERFLOW-ADD-OK'",
                r"shell: batch set MUL=1000000000000000000",
                r"shell: batch if true 'echo DIVZERO-OK'",
                r"shell: batch if true 'echo NEG-OVERFLOW-OK'",
                r"shell: batch if true 'echo LITERAL-OVERFLOW-OK'",
                r"shell: batch exec 'echo OVER= DIV= NEG= LIT='",
                r"LOT16C-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot16c: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot16c.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot16c -> set /a entiers 64 bits signes (INT64_MIN/INT64_MAX, 1<<40, 7/2=3), "
          "octal 010=8, hexa 0xFFFFFFFF, depassement 64 bits, octal invalide et division par zero")


def run_lot16d(iso, shot=None):
    import subprocess
    cert = "/tmp/wc-lot16-cert.pem"
    key = "/tmp/wc-lot16-key.pem"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                    "-addext", "subjectAltName=IP:10.0.2.2"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    srv_path = "/tmp/wc-lot16-http.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT16_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot16d", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot16d\n")
            wait_for(log, r"shell: batch file /tmp/lot16d\.bat", 30, mark)
            wait_for(log, r"LOT16D-TERMINE", 240, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"shell: curl url=http://10\.0\.2\.2:8080/file http=200 bytes=\d+ ok=1 secure=0 file=/tmp/l16d/file\.txt timeout=0 method=GET resume=0 exit=0 .* insecure=0",
                    r"shell: batch exec 'echo RCGET=0'",
                    r"shell: findstr pattern=\"file-body-lot16\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/slow http=0 bytes=0 ok=0 .* timeout=1 method=GET resume=0 exit=28 .* max_time=2",
                    r"shell: batch exec 'echo RCTMO=28'",
                    r"shell: curl url=https://10\.0\.2\.2:8443/secure http=0 bytes=0 ok=0 secure=1 .* exit=60",
                    r"shell: batch exec 'echo RCTLS=60'",
                    r"tls: certificat ignore \(-k\)",
                    r"CERT IGNORE \(-k\)",
                    r"shell: curl url=https://10\.0\.2\.2:8443/secure http=200 bytes=\d+ ok=1 secure=1 .* exit=0 .* insecure=1",
                    r"shell: batch exec 'echo RCK=0'",
                    r"shell: findstr pattern=\"secure-lot16\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/upload http=200 bytes=\d+ ok=1 secure=0 .* method=PUT resume=0 exit=0 .* upload=/tmp/l16d/up\.txt",
                    r"shell: batch exec 'echo RCUP=0'",
                    r"shell: findstr pattern=\"UPLOAD:0123456789\" matches=1",
                    r"shell: findstr pattern=\"CT:application/octet-stream\" matches=1",
                    r"shell: findstr pattern=\"RANGE:none\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/upload http=200 bytes=\d+ ok=1 secure=0 .* method=PUT resume=5 exit=0 .* upload=/tmp/l16d/up\.txt",
                    r"shell: batch exec 'echo RCUR=0'",
                    r"shell: findstr pattern=\"UPLOAD:56789\" matches=1",
                    r"shell: findstr pattern=\"RANGE:bytes 5-\" matches=1",
                    r"shell: curl refused - upload resume needs explicit offset exit=2",
                    r"shell: batch exec 'echo RCUBAD=2'",
                    r"shell: curl url=http://10\.0\.2\.2:8080/partial\.txt http=200 bytes=5 ok=1 secure=0 file=/tmp/l16d/resume\.txt timeout=0 method=GET resume=0 exit=0",
                    r"shell: curl url=http://10\.0\.2\.2:8080/resume\.txt http=206 bytes=\d+ ok=1 secure=0 file=/tmp/l16d/resume\.txt timeout=0 method=GET resume=5 exit=0",
                    r"shell: batch exec 'echo RCDL=0'",
                    r"shell: findstr pattern=\"0123456789-resume-ok\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/status404 http=404 .* exit=22",
                    r"shell: batch exec 'echo RC404=22'",
                    r"LOT16D-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot16d: missing proof %r" % pat)
            for wrong in (r"CURL-FILE-FAIL", r"CURL-FILE-BODY-FAIL", r"CURL-MAXTIME-WRONG",
                          r"CURL-TLS60-WRONG", r"CURL-K-FAIL", r"CURL-K-BODY-FAIL",
                          r"CURL-UPLOAD-FAIL", r"CURL-UPLOAD-BODY-FAIL", r"CURL-UPLOAD-CT-FAIL",
                          r"CURL-UPLOAD-RANGE-FAIL", r"CURL-UPRESUME-FAIL", r"CURL-UPRESUME-BODY-FAIL",
                          r"CURL-UPRESUME-RANGE-FAIL", r"CURL-UPRESUME-DASH-WRONG",
                          r"CURL-DOWNLOAD-RESUME-FAIL", r"CURL-DOWNLOAD-RESUME-BODY-FAIL",
                          r"CURL-404F-WRONG"):
                if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot16d: wrong branch ran: %s" % wrong)
            time.sleep(0.4)
            mon.shot("/tmp/wc-cmd-lot16d.png")
            if shot:
                mon.shot(shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        srv.terminate()
        try:
            srv.wait(timeout=5)
        except Exception:
            srv.kill()
    print("    ok: lot16d -> curl -o fichier, --max-time 2 -> 28, HTTPS auto-signe sans -k -> 60 "
          "puis -k -> 0, -T PUT + reprise -C 5, -C - telechargement 206, 404 -f -> 22")


def run_lot16e(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot16e")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot16e\n")
        wait_for(log, r"shell: batch file /tmp/lot16e\.bat", 30, mark)
        wait_for(log, r"LOT16E-TERMINE", 180, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot16e\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch call :MAKE -> line \d+",
                r"shell: batch for /f file=tmp/l16/data\.txt lines=4 delims=: tokens=",
                r"shell: batch set COUNT=1",
                r"shell: batch set TOTAL=10",
                r"shell: batch set COUNT=2",
                r"shell: batch set TOTAL=30",
                r"shell: batch set COUNT=3",
                r"shell: batch set TOTAL=60",
                r"shell: batch exec 'echo COUNT=3 TOTAL=60'",
                r"shell: findstr pattern=\"\^item:\[0-9\]\[0-9\]\*\$\" matches=3",
                r"shell: comp a=tmp/l16/result\.txt b=tmp/l16/expected\.txt identical=1 bytes=41",
                r"shell: batch if false 'echo SCRIPT-COMP-FAIL'",
                r"shell: batch if true 'echo SCRIPT-COMP-OK'",
                r"LOT16E-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot16e: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot16e.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot16e -> script batch complet for /f + call :label + set /a + findstr /r "
          "redirige dans result.txt, type l'affiche, comp identique octet par octet (41 octets)")


def _start_lot17_server():
    import subprocess
    cert = "/tmp/wc-lot16-cert.pem"
    key = "/tmp/wc-lot16-key.pem"
    if not os.path.exists(cert) or not os.path.exists(key):
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                        "-addext", "subjectAltName=IP:10.0.2.2"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    srv_path = "/tmp/wc-lot16-http.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT16_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    return srv


def _stop_server(srv):
    srv.terminate()
    try:
        srv.wait(timeout=5)
    except Exception:
        srv.kill()


def run_lot17a(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot17a")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot17a\n")
        wait_for(log, r"shell: batch file /tmp/lot17a\.bat", 30, mark)
        wait_for(log, r"LOT17A-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot17a\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: findstr pattern=\"\^\[\[:alpha:\]\]\*\$\" matches=2",
                r"shell: findstr pattern=\"\^\[\[:digit:\]\]\[\[:digit:\]\]\*\$\" matches=1",
                r"shell: findstr pattern=\"\^\[\[:alnum:\]\]\*\$\" matches=5",
                r"shell: findstr pattern=\"\^\[\[:punct:\]\]\{4\}\$\" matches=0",
                r"shell: findstr pattern=\"\^a\{4\}\$\" matches=1",
                r"shell: findstr pattern=\"\^a\{3,5\}\$\" matches=1",
                r"shell: findstr pattern=\"\^z\{1,2\}\$\" matches=0",
                r"shell: findstr pattern=\"a\{4\}\" matches=1",
                r"shell: findstr pattern=\"Hello\" matches=6",
                r"shell: findstr patterns=65 matches=7",
                r"shell: batch if false 'echo POSIX-ALPHA-FAIL'",
                r"shell: batch if false 'echo POSIX-DIGIT-FAIL'",
                r"shell: batch if false 'echo POSIX-ALNUM-FAIL'",
                r"shell: batch if false 'echo POSIX-PUNCT-FAIL'",
                r"shell: batch if false 'echo QEXACT-FAIL'",
                r"shell: batch if false 'echo QRANGE-FAIL'",
                r"shell: batch if false 'echo QNOMATCH-FAIL'",
                r"shell: batch if false 'echo C-LITERAL-FAIL'",
                r"shell: batch if false 'echo V-INVERT-FAIL'",
                r"shell: batch if false 'echo P65-FAIL'",
                r"LOT17A-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot17a: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot17a.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot17a -> findstr classes POSIX [[:alpha:]]/[[:digit:]]/[[:alnum:]]/[[:punct:]], "
          "quantificateurs {n}/{n,m}, /c: et /v, 65 motifs")


def run_lot17b(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot17b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot17b\n")
        wait_for(log, r"shell: batch file /tmp/lot17b\.bat", 30, mark)
        wait_for(log, r"LOT17B-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot17b\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch set BIG=4294967297",
                r"shell: batch exec 'echo BIG=4294967297'",
                r"shell: batch set SH=1099511627776",
                r"shell: batch set MAX64=9223372036854775807",
                r"shell: batch set MIN64=-9223372036854775808",
                r"shell: batch set MUL64=1000000000000000000",
                r"shell: batch set DIV=333333333333",
                r"shell: batch set OCT=8",
                r"shell: batch set OCT2=511",
                r"shell: batch set NEGOCT=-8",
                r"shell: batch set HEX=4294967295",
                r"shell: batch set HEX64=9223372036854775807",
                r"shell: batch set /a refused - bad expression",
                r"shell: batch set /a refused - overflow",
                r"shell: batch set /a refused - division by zero",
                r"shell: batch if true 'echo BADOCT-OK'",
                r"shell: batch if true 'echo OVF64-OK'",
                r"shell: batch if true 'echo NEGOVF-OK'",
                r"shell: batch if true 'echo LIT64-OK'",
                r"shell: batch if true 'echo DIVZ-OK'",
                r"shell: batch exec 'echo OVF= NEGOVF= BAD='",
                r"LOT17B-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot17b: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot17b.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot17b -> set /a 64 bits (4294967296+1, 1<<40, INT64_MIN/MAX, "
          "1000000000^2), octaux 010/0777/-010, hexa 64 bits, depassements refuses")


def run_lot17c(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot17c")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot17c\n")
        wait_for(log, r"shell: batch file /tmp/lot17c\.bat", 30, mark)
        wait_for(log, r"shell: more pause page 1/3", 90, mark)
        mon.type_fast(" ")
        wait_for(log, r"shell: more pause page 2/3", 30, mark)
        mon.key("pgup")
        wait_for(log, r"shell: more scroll back line=1/40", 30, mark)
        wait_for(log, r"shell: more pause page 1/3", 30, mark)
        mon.key("up")
        wait_for(log, r"shell: more at top", 30, mark)
        mon.key("pgdn")
        wait_for(log, r"shell: more pagedown", 30, mark)
        wait_for(log, r"shell: more pause page 2/3", 30, mark)
        mon.key("down")
        time.sleep(0.6)
        mon.type_fast(" \n") if False else None
        for _ in range(3):
            mon.type_fast(" ")
            time.sleep(0.6)
        wait_for(log, r"LOT17C-TERMINE", 60, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: more source=pipe",
                r"shell: more lines=40 pages=3 rows=16",
                r"shell: more page 1/3",
                r"shell: more pause page 1/3",
                r"shell: more page 2/3",
                r"shell: more pause page 2/3",
                r"shell: more scroll back line=1/40",
                r"shell: more at top",
                r"shell: more pagedown",
                r"shell: more done pages=3",
                r"LOT17C-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot17c: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot17c.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot17c -> more 40 lignes pages=3 rows=16, PageDown/PageUp/fleches, "
          "defilement arriere reel jusqu'en haut (at top) puis reprise")


def run_lot17d(iso, shot=None):
    srv = _start_lot17_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot17d", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot17d\n")
            wait_for(log, r"shell: batch file /tmp/lot17d\.bat", 30, mark)
            wait_for(log, r"LOT17D-TERMINE", 300, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"shell: curl url=http://10\.0\.2\.2:8080/uploadbig http=200 bytes=\d+ ok=1 secure=0 .* method=PUT resume=0 exit=0 .* upload=/tmp/l17d/big\.txt http2=0",
                    r"shell: batch exec 'echo RCUP=0'",
                    r"shell: findstr pattern=\"RECV:3025\" matches=1",
                    r"shell: findstr pattern=\"TAIL:6789-0123456789\" matches=1",
                    r"shell: findstr pattern=\"RANGE:none\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/uploadbig http=200 bytes=\d+ ok=1 secure=0 .* method=PUT resume=5 exit=0 .* upload=/tmp/l17d/big\.txt http2=0",
                    r"shell: batch exec 'echo RCUR=0'",
                    r"shell: findstr pattern=\"RECV:3020\" matches=1",
                    r"shell: findstr pattern=\"RANGE:bytes 5-\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/file http=200 bytes=\d+ ok=1 secure=0 .* exit=0 .* proxy=10\.0\.2\.2:8888 http2=0",
                    r"shell: batch exec 'echo RCP1=0'",
                    r"shell: findstr pattern=\"PROXY-TARGET:http://10\.0\.2\.2:8080/file\" matches=1",
                    r"shell: findstr pattern=\"PROXY-HOST:10\.0\.2\.2:8080\" matches=1",
                    r"shell: curl url=http://10\.0\.2\.2:8080/status404 http=200 bytes=\d+ ok=1 secure=0 .* exit=0 .* proxy=10\.0\.2\.2:8888 http2=0",
                    r"shell: batch exec 'echo RCP2=0'",
                    r"shell: findstr pattern=\"PROXY-TARGET:http://10\.0\.2\.2:8080/status404\" matches=1",
                    r"shell: curl url=https://10\.0\.2\.2:8443/secure http=200 bytes=\d+ ok=1 secure=1 .* exit=0 .* insecure=1.* proxy=10\.0\.2\.2:8888 http2=0",
                    r"shell: batch exec 'echo RCP3=0'",
                    r"shell: findstr pattern=\"secure-lot16\" matches=1",
                    r"shell: curl http2 unsupported - using HTTP/1.1",
                    r"shell: batch if false 'echo CURL-HTTP2-FALLBACK-FAIL'",
                    r"shell: findstr pattern=\"file-body-lot16\" matches=1",
                    r"LOT17D-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot17d: missing proof %r" % pat)
            for wrong in (r"CURL-BIGUP-FAIL", r"CURL-BIGUP-LEN-FAIL", r"CURL-BIGUP-TAIL-FAIL",
                          r"CURL-BIGUP-RANGE-FAIL", r"CURL-BIGRESUME-FAIL", r"CURL-BIGRESUME-LEN-FAIL",
                          r"CURL-BIGRESUME-RANGE-FAIL", r"CURL-PROXY-ENV-FAIL",
                          r"CURL-PROXY-ENV-TARGET-FAIL", r"CURL-PROXY-ENV-HOST-FAIL",
                          r"CURL-PROXY-OPT-FAIL", r"CURL-PROXY-OPT-TARGET-FAIL",
                          r"CURL-PROXY-HTTPS-WRONG", r"CURL-PROXY-HTTPS-BODY-FAIL", r"CURL-HTTP2-FALLBACK-FAIL"):
                if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot17d: wrong branch ran: %s" % wrong)
            time.sleep(0.4)
            mon.shot("/tmp/wc-cmd-lot17d.png")
            if shot:
                mon.shot(shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot17d -> curl -T corps 3025 octets, -C 5 reprise 3020 octets, "
          "proxy HTTP par HTTP_PROXY et --proxy (cible absolue), HTTPS via proxy CONNECT (curl -k), --http2 -> HTTP/1.1")


def run_lot17e(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot17e")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot17e\n")
        wait_for(log, r"shell: batch file /tmp/lot17e\.bat", 30, mark)
        wait_for(log, r"LOT17E-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot17e\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch if true 'echo FOR-SUB-TROIS-OK'",
                r"shell: batch exec 'echo SUB2=un COUNT=1'",
                r"shell: batch block lines 1, else 1 -> then",
                r"shell: batch block lines 1, else 1 -> else",
                r"shell: batch exec 'echo CALL-IN-IF-OK'",
                r"shell: batch exec 'echo CALL-IN-ELSE-OK'",
                r"shell: batch if true 'echo CALL-IF-ARGS-EMPTY-OK'",
                r"shell: findstr pattern=\"cannot open\" matches=1",
                r"shell: batch if false 'echo R2AND1-GT-FAIL'",
                r"shell: findstr pattern=\"cannot open\" matches=2",
                r"shell: batch if false 'echo R2AND1-APPEND-FAIL'",
                r"shell: batch if false 'echo R2AND1-PIPE-FAIL'",
                r"shell: batch if false 'echo R2AND1-INTERNAL-FAIL'",
                r"shell: batch if false 'echo ORDER2-NOFILE-FAIL'",
                r"shell: batch if false 'echo ORDER2-STDERR-IN-FILE-FAIL'",
                r"shell: batch exec 'echo AVANT=a,b,c,d,e'",
                r"shell: batch exec 'echo STAR=a b c d e'",
                r"shell: batch shift args now %1=c n=2",
                r"shell: batch exec 'echo APRES=c,d,e'",
                r"shell: batch exec 'echo STAR2=c d e'",
                r"shell: batch shift args now %1=d n=1",
                r"shell: batch exec 'echo APRES2=d,e'",
                r"LOT17E-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot17e: missing proof %r" % pat)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot17e.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot17e -> call :label dans for /f et blocs if/else, 2>&1 sur > >> | et "
          "commande interne, 2>&1 > fichier laisse stderr hors fichier, shift /2 et shift")


def run_lot17f(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot17f")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot17f\n")
        wait_for(log, r"shell: batch file /tmp/lot17f\.bat", 30, mark)
        wait_for(log, r"LOT17F-TERMINE", 240, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot17f\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: cmdcmdline C:\\Windows\\system32\\cmd\.exe /c C:\\tmp\\lot17f\.bat",
                r"shell: batch if false 'echo CMDCMD-WRONG'",
                r"shell: findstr pattern=\"C:\\Windows\\system32\\cmd\.exe /c C:\\tmp\\lot17f\.bat\" matches=1",
                r"shell: batch setx WCL17=bonjour",
                r"shell: batch if false 'echo SETX-USER-FAIL'",
                r"shell: batch exec 'echo WCL17=bonjour'",
                r"shell: batch setx PATH=C:\\outils",
                r"shell: setx PATH propagated sys\+user",
                r"shell: batch exec 'echo PATH=C:\\Windows\\system32;C:\\Windows;C:\\outils'",
                r"shell: tar -cjf /tmp/l17f/a\.tar\.bz2 -C /tmp/l17f src",
                r"shell: batch if false 'echo TAR-BZ2-CREATE-FAIL'",
                r"shell: tar -cJf /tmp/l17f/a\.tar\.xz -C /tmp/l17f src",
                r"shell: batch if false 'echo TAR-XZ-CREATE-FAIL'",
                r"shell: findstr pattern=\"src/a\.txt\" matches=1",
                r"shell: batch if false 'echo TAR-BZ2-LIST-MISS-FAIL'",
                r"shell: findstr pattern=\"src/b\.txt\" matches=1",
                r"shell: batch if false 'echo TAR-XZ-LIST-MISS-FAIL'",
                r"shell: batch if false 'echo TAR-BZ2-EXTRACT-FAIL'",
                r"shell: comp a=tmp/l17f/src/a\.txt b=tmp/l17f/outb/src/a\.txt identical=1",
                r"shell: batch if false 'echo TAR-BZ2-COMP-FAIL'",
                r"shell: batch if false 'echo TAR-XZ-EXTRACT-FAIL'",
                r"shell: comp a=tmp/l17f/src/b\.txt b=tmp/l17f/outx/src/b\.txt identical=1",
                r"shell: batch if false 'echo TAR-XZ-COMP-FAIL'",
                r"shell: ping6 real host=::1 icmp6-real=1 loopback=1 count=2 received=2",
                r"shell: batch if false 'echo PING6-LOOP-FAIL'",
                r"shell: ping6 real host=fec0::2 icmp6-real=1 loopback=0 count=1 received=1",
                r"shell: batch if false 'echo PING6-FEC0-FAIL'",
                r"LOT17F-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot17f: missing proof %r" % pat)
        for wrong in (r"CMDCMD-WRONG", r"SETX-USER-FAIL", r"SETX-PATH-FAIL",
                      r"TAR-BZ2-CREATE-FAIL", r"TAR-XZ-CREATE-FAIL", r"TAR-BZ2-LIST-FAIL",
                      r"TAR-BZ2-LIST-MISS-FAIL", r"TAR-XZ-LIST-FAIL", r"TAR-XZ-LIST-MISS-FAIL",
                      r"TAR-BZ2-EXTRACT-FAIL", r"TAR-BZ2-COMP-FAIL", r"TAR-XZ-EXTRACT-FAIL",
                      r"TAR-XZ-COMP-FAIL", r"PING6-LOOP-FAIL", r"PING6-FEC0-FAIL"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot17f: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cmd-lot17f.png")
        if shot:
            mon.shot(shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot17f -> %cmdcmdline% = cmd.exe /c C:\\tmp\\lot17f.bat, setx + PATH "
          "propages sys+user, tar bzip2/xz cree/liste/extrait, ping6 ::1 et fec0::2 reels")


def run_lot18a(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot18a")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot18a\n")
        wait_for(log, r"shell: batch file /tmp/lot18a\.bat", 30, mark)
        wait_for(log, r"LOT18A-TERMINE", 90, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot18a\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch exec 'echo DIR=sub'",
                r"shell: batch exec 'echo DIR=other'",
                r"shell: batch exec 'echo REC=three\.txt'",
                r"shell: batch exec 'echo REC=top\.txt'",
                r"shell: batch for /f file=tmp/l18/data\.txt lines=4 delims=, tokens=1,3 usebackq=1 skip=1",
                r"shell: batch exec 'echo ROW=alpha-rouge'",
                r"shell: batch exec 'echo ROW=beta-vert'",
                r"shell: batch exec 'echo ROW=gamma-bleu'",
                r"shell: batch for /f source=command lines=\d+ delims== tokens=1 usebackq=1 skip=0",
                r"shell: batch exec 'echo BQ=CLE'",
                r"shell: batch exec 'echo NUM=10'",
                r"shell: batch exec 'echo NUM=2'",
                r"shell: batch exec 'echo NUM=30'",
                r"shell: batch exec 'echo N=1'",
                r"shell: batch exec 'echo N=2'",
                r"shell: batch exec 'echo N=3'",
                r"LOT18A-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot18a: missing proof %r" % pat)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot18a.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot18a -> for /d, /r, /f usebackq+delims+tokens+skip+eol combines, /l")


def run_lot18b(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot18b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot18b\n")
        wait_for(log, r"shell: batch file /tmp/lot18b\.bat", 30, mark)
        wait_for(log, r"LOT18B-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot18b\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch set V=bloc-apres",
                r"shell: batch exec 'echo BLOC=bloc-apres'",
                r"shell: batch exec 'echo LOOP=iter-1'",
                r"shell: batch exec 'echo LOOP=iter-2'",
                r"shell: batch exec 'echo LOOP=iter-3'",
                r"shell: batch setlocal depth 1",
                r"shell: delayed expansion off",
                r"shell: batch exec 'echo INNER=!V!'",
                r"shell: batch exec 'echo OUTER=iter-3'",
                r"shell: batch setlocal depth 2",
                r"shell: delayed expansion on",
                r"shell: batch exec 'echo NESTED=niveau2'",
                r"shell: batch endlocal depth 1",
                r"shell: batch exec 'echo BACK=iter-3'",
                r"shell: cmdcmdline C:\\Windows\\system32\\cmd\.exe /c C:\\tmp\\lot18b\.bat",
                r"shell: findstr pattern=\"C:\\Windows\\system32\\cmd\.exe /c C:\\tmp\\lot18b\.bat\" matches=1",
                r"shell: batch call /tmp/l18sub\.bat \(\d+ bytes\) level 1 args 2",
                r"shell: batch exec 'echo SUB-ARGS=un,deux'",
                r"shell: batch exec 'echo SURC=7'",
                r"shell: batch call done /tmp/l18sub\.bat",
                r"shell: batch exec 'echo SURC2=3'",
                r"shell: cmd /c 'echo CMDC-OK'",
                r"shell: cmd /c done errorlevel=0",
                r"shell: cmd /c 'exit /b 5'",
                r"shell: cmd /c exit code=5",
                r"shell: batch exec 'echo RCCC=5'",
                r"shell: cmd /k 'echo CMDK-OK'",
                r"shell: cmd /k done errorlevel=0",
                r"shell: cmd /c 'l18exit'",
                r"shell: batch call /tmp/l18exit\.bat",
                r"shell: batch exit /b 9",
                r"shell: batch exec 'echo RCEX=9'",
                r"LOT18B-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot18b: missing proof %r" % pat)
        for wrong in (r"CMDCMD-WRONG", r"CALL-RET-FAIL", r"CALL-VAL-FAIL",
                      r"CALL-RET2-FAIL", r"CMDC-EXIT-FAIL", r"CMDC-SCRIPT-RC-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot18b: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot18b.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot18b -> !var! dans bloc et boucle, setlocal enabledelayedexpansion "
          "imbrique, %cmdcmdline%, call entre deux .bat avec args/code retour, "
          "cmd /c et /k, exit /b propage")


def run_lot18c(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot18c")
    try:
        mark = len(read_log(log))
        mon.type_fast("run sleep 30\n")
        wait_for(log, r"proc: spawned /bin/sleep as pid", 25, mark)
        time.sleep(0.5)
        mark = len(read_log(log))
        mon.type_fast("bat lot18c\n")
        wait_for(log, r"shell: batch file /tmp/lot18c\.bat", 30, mark)
        wait_for(log, r"LOT18C-TERMINE", 240, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot18c\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: dir order opts=/b /o:n /a:-d path=tmp/l18c names=a_big\.txt,m_mid\.txt,z_small\.txt",
                r"shell: dir order opts=/b /o:s /a:-d path=tmp/l18c names=z_small\.txt,a_big\.txt,m_mid\.txt",
                r"shell: dir order opts=/b /o:d /a:-d path=tmp/l18c names=z_small\.txt,a_big\.txt,m_mid\.txt",
                r"shell: dir order opts=/b /a:d path=tmp/l18c names=sub",
                r"shell: dir order opts=/b /a:-d path=tmp/l18c names=a_big\.txt,m_mid\.txt,z_small\.txt",
                r"shell: dir order opts=/b /a:h path=tmp/l18c names=hid\.txt",
                r"shell: del /s tmp/l18c/del/\*\.tmp deleted=2",
                r"shell: start /wait 'echo'",
                r"shell: start /wait done pid \d+ errorlevel=0",
                r"shell: start /wait 'exit'",
                r"shell: start /wait done pid \d+ errorlevel=7",
                r"shell: batch exec 'echo SWRC=7'",
                r"tasklist: sleep .*",
                r"shell: taskkill /im sleep killed=1",
                r"shell: batch exec 'echo TKR=0'",
                r"shell: reg add HKCU\\Software\\WCL18 /v Cle value=Valeur18 hive=/registry-hkcu\.hive type=REG_SZ",
                r"shell: reg query HKCU\\Software\\WCL18 /v Cle value=Valeur18 hive=/registry-hkcu\.hive type=REG_SZ",
                r"shell: reg export HKCU\\Software\\WCL18 -> tmp/l18c/reg\.txt count=1 hive=/registry-hkcu\.hive",
                r"shell: reg import tmp/l18c/reg\.txt count=1 hive=/registry-hkcu\.hive",
                r"shell: net user add name=alice hive=/net\.hive",
                r"shell: net user query name=alice hive=/net\.hive",
                r"shell: net localgroup add group=Users user=alice hive=/net\.hive",
                r"shell: net localgroup query group=Users members=1 hive=/net\.hive",
                r"shell: net user delete name=alice hive=/net\.hive",
                r"shell: systeminfo version=\d+\.\d+\.\d+ procs=\d+ mem_free_kb=\d+ disk=1 net=1",
                r"shell: sc query WindCloneFS state=(RUNNING|STOPPED) real=1",
                r"shell: schtasks create task=Lot18Task cmd=echo hive=/schtasks\.hive",
                r"shell: schtasks query task=Lot18Task cmd=echo hive=/schtasks\.hive",
                r"shell: schtasks run task=Lot18Task cmd=echo real=1 hive=/schtasks\.hive",
                r"shell: schtasks delete task=Lot18Task hive=/schtasks\.hive",
                r"shell: choice timeout default=B picked=B errorlevel=2",
                r"shell: batch exec 'echo CHRC=2'",
                r"shell: timeout seconds=1",
                r"shell: batch exec 'echo TIMEOUT-RC=0'",
                r"shell: where name=a_big\.txt path=/tmp/l18c/a_big\.txt found=1",
                r"shell: where name=a_big\.txt total=1",
                r"shell: xcopy tmp/l18c/xsrc -> tmp/l18c/xdst files=3 bytes=\d+ e=1 mir=0 date=0 attr=1 a=0 m=0 h=1",
                r"shell: robocopy tmp/l18c/xsrc -> tmp/l18c/xdst2 files=3 bytes=\d+ e=1 mir=1 date=0 attr=1 a=0 m=0 h=0",
                r"shell: comp a=tmp/l18c/f1\.txt b=tmp/l18c/f1\.txt identical=1 bytes=\d+",
                r"shell: comp a=tmp/l18c/f1\.txt b=tmp/l18c/f2\.txt identical=0 offset=3",
                r"shell: fc /b a=tmp/l18c/f1\.txt b=tmp/l18c/f1\.txt identical=1 bytes=\d+",
                r"shell: fc /b a=tmp/l18c/f1\.txt b=tmp/l18c/f2\.txt identical=0 diffs=1 first=3",
                r"shell: tree tmp/l18c/xsrc dirs=1 files=3 all=0 filesopt=1",
                r"LOT18C-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot18c: missing proof %r" % pat)
        for wrong in (r"DEL-A-FAIL", r"DEL-B-FAIL", r"DEL-KEEP-FAIL", r"START-WAIT-FAIL",
                      r"START-WAIT-RC-FAIL", r"TASKKILL-RC-FAIL", r"CHOICE-TIMEOUT-FAIL",
                      r"WHERE-R-FAIL", r"XCOPY-E-FAIL", r"XCOPY-H-FAIL", r"ROBOMIR-FAIL",
                      r"COMP-SAME-FAIL", r"COMP-DIFF-FAIL", r"FCB-SAME-FAIL", r"FCB-DIFF-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot18c: wrong branch ran: %s" % wrong)
        mon.click(668, 74)
        time.sleep(0.6)
        qd._shot_png(mon, "/tmp/wc-cmd-lot18c.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot18c -> dir /o:n/s/d et /a:d/-d/h, del /s /q, start /wait, "
          "tasklist/taskkill /IM /F, reg query/export/import, net user/localgroup, "
          "systeminfo, sc query, schtasks, choice /t /d, timeout /t, where /r, "
          "robocopy /MIR, xcopy /E /H /Y, comp, fc /b, tree /f")


def run_lot18d(iso, shot=None):
    srv = _start_lot17_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot18d", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot18d\n")
            wait_for(log, r"shell: batch file /tmp/lot18d\.bat", 30, mark)
            wait_for(log, r"LOT18D-TERMINE", 120, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot18d\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"tls: proxy CONNECT 10\.0\.2\.2:8443",
                    r"tls: proxy CONNECT established 200",
                    r"shell: curl url=https://10\.0\.2\.2:8443/secure http=200 bytes=\d+ ok=1 secure=1 .* method=GET resume=0 exit=0 .* insecure=1.* proxy=10\.0\.2\.2:8888 http2=0",
                    r"shell: batch exec 'echo RCC=0'",
                    r"shell: findstr pattern=\"secure-lot16\" matches=1",
                    r"shell: curl url=https://10\.0\.2\.2:8443/secure http=0 bytes=0 ok=0 secure=1 .* exit=60 .* proxy=10\.0\.2\.2:8888 http2=0",
                    r"shell: batch exec 'echo RCV=60'",
                    r"shell: curl http2 unsupported - using HTTP/1\.1",
                    r"shell: batch exec 'echo RCH=0'",
                    r"shell: findstr pattern=\"file-body-lot16\" matches=1",
                    r"LOT18D-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot18d: missing proof %r" % pat)
            for wrong in (r"CURL-CONNECT-FAIL", r"CURL-CONNECT-BODY-FAIL",
                          r"CURL-CONNECT-CERT-FAIL", r"CURL-HTTP2-RC-FAIL",
                          r"CURL-HTTP2-BODY-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot18d: wrong branch ran: %s" % wrong)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot18d.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot18d -> curl HTTPS par proxy avec tunnel CONNECT reel "
          "(TLS verifie -k et certificat refuse sans -k), --http2 repli HTTP/1.1 documente")


def run_lot18f(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot18f")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot18f\n")
        wait_for(log, r"shell: batch file /tmp/lot18f\.bat", 30, mark)
        wait_for(log, r"LOT18F-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot18f\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch exec 'echo LIGNE=pomme-3'",
                r"shell: batch exec 'echo LIGNE=poire-4'",
                r"shell: batch exec 'echo TOTAL=7'",
                r"shell: batch exec 'echo DOUBLE=14'",
                r"shell: cmd /c 'echo E2E-CMDC-OK'",
                r"shell: cmd /c done errorlevel=0",
                r"shell: cmd /c 'exit /b 4'",
                r"shell: batch exec 'echo E2ERC=4'",
                r"shell: findstr pattern=\"E2E-CMDC-OK\" matches=1",
                r"shell: start /wait 'echo'",
                r"shell: start /wait done pid \d+ errorlevel=0",
                r"shell: comp a=tmp/l18f/a\.txt b=tmp/l18f/b\.txt identical=1 bytes=\d+",
                r"shell: fc /b a=tmp/l18f/a\.txt b=tmp/l18f/b\.txt identical=1 bytes=\d+",
                r"shell: batch call /tmp/l18sub\.bat .* level 1 args 2",
                r"shell: batch exec 'echo SUBRC=7'",
                r"LOT18F-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot18f: missing proof %r" % pat)
        for wrong in (r"E2E-TOTAL-FAIL", r"E2E-DOUBLE-FAIL", r"E2E-CMDC-RC-FAIL",
                      r"E2E-CMDC-OUT-FAIL", r"E2E-START-FAIL", r"E2E-COMP-FAIL",
                      r"E2E-FCB-FAIL", r"E2E-CALL-RC-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot18f: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot18f.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot18f -> script complet bout en bout: for /f+call :label+delayed, "
          "cmd /c + exit /b, redirection, start /wait, comp, fc /b, call l18sub")


LOT19_SERVER = r'''
import socket, ssl, threading, sys

LOG = "/tmp/wc-lot19-h2.log"
def log(s):
    try:
        with open(LOG, "a") as f:
            f.write(s + "\n")
    except Exception:
        pass

def frame(t, flags, sid, payload=b""):
    n = len(payload)
    return bytes([(n >> 16) & 255, (n >> 8) & 255, n & 255, t, flags,
                  (sid >> 24) & 127, (sid >> 16) & 255, (sid >> 8) & 255, sid & 255]) + payload

def recv_exact(c, n):
    b = b""
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d:
            raise EOFError()
        b += d
    return b

# Full response header block: :status 200 (static 8), content-type literal
# with Huffman value, x-huf literal with Huffman name+value, x-dyn literal
# incremental, then indexed dynamic entry 62 repeating x-dyn: alpha.
HDR_BLOCK = bytes.fromhex(
    "88"
    "5f92497ca58ae819aafb50938ec415305a99567b"
    "4084f2b4f6cb89f06aa42507a8ab4e2f"
    "4084f2b49eaa841d15ce3f"
    "be")
BODY = b"body-http2-lot19\n"
BODY_A = b"body-http2-lot19-A\n"
BODY_B = b"body-http2-lot19-B\n"

def serve_one(c):
    try:
        c.settimeout(8)
        pre = recv_exact(c, 24)
        log("preface=" + pre.decode("latin1").replace("\r", "\\r").replace("\n", "\\n"))
        # Send our empty SETTINGS, a PING, and a WINDOW_UPDATE, then read the
        # client settings/window/headers until stream 1 HEADERS arrives.
        c.sendall(frame(4, 0, 0, b""))
        c.sendall(frame(6, 0, 0, b"LOT19H2!"))
        c.sendall(frame(8, 0, 0, (1024).to_bytes(4, "big")))
        got1 = got3 = False
        for _ in range(30):
            if got1 and not got3:
                # With a single request the client waits for our response; with
                # two multiplexed GETs the second HEADERS follows immediately.
                c.settimeout(0.4)
            else:
                c.settimeout(8)
            try:
                h = recv_exact(c, 9)
            except (socket.timeout, TimeoutError):
                break
            n = (h[0] << 16) | (h[1] << 8) | h[2]
            t = h[3]
            flags = h[4]
            sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
            pl = recv_exact(c, n) if n else b""
            log("client frame type=%d flags=0x%x stream=%d len=%d" % (t, flags, sid, n))
            if t == 1 and sid == 1:
                got1 = True
            elif t == 1 and sid == 3:
                got3 = True
            if got1 and got3:
                break
        if got1 and got3:
            c.settimeout(8)
            c.sendall(frame(1, 0x4, 1, HDR_BLOCK))
            c.sendall(frame(1, 0x4, 3, HDR_BLOCK))
            c.sendall(frame(0, 0x0, 3, BODY_B[:5]))
            c.sendall(frame(0, 0x1, 1, BODY_A))
            c.sendall(frame(0, 0x1, 3, BODY_B[5:]))
            log("sent multiplexed streams=1,3 status=200 body1=%d body3=%d" % (len(BODY_A), len(BODY_B)))
            try:
                c.settimeout(1)
                for _ in range(10):
                    h = recv_exact(c, 9)
                    n = (h[0] << 16) | (h[1] << 8) | h[2]
                    t = h[3]; flags = h[4]; sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
                    pl = recv_exact(c, n) if n else b""
                    log("client followup type=%d flags=0x%x stream=%d len=%d" % (t, flags, sid, n))
                    if t == 7:
                        break
            except Exception:
                pass
        elif got1:
            c.settimeout(8)
            c.sendall(frame(1, 0x4, 1, HDR_BLOCK))
            c.sendall(frame(0, 0x1, 1, BODY))
            log("sent response stream=1 status=200 body=%d" % len(BODY))
            # Read a few follow-up frames (SETTINGS ACK, WINDOW_UPDATE, PING ACK)
            try:
                c.settimeout(1)
                for _ in range(10):
                    h = recv_exact(c, 9)
                    n = (h[0] << 16) | (h[1] << 8) | h[2]
                    t = h[3]; flags = h[4]; sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
                    pl = recv_exact(c, n) if n else b""
                    log("client followup type=%d flags=0x%x stream=%d len=%d" % (t, flags, sid, n))
                    if t == 7:
                        break
            except Exception:
                pass
    except Exception as e:
        log("server error: %r" % (e,))
    finally:
        try:
            c.close()
        except Exception:
            pass

def main():
    open(LOG, "w").close()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain("/tmp/wc-lot16-cert.pem", "/tmp/wc-lot16-key.pem")
    ctx.set_alpn_protocols(["h2"])
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", 8443))
    s.listen(5)
    log("listening 8443 alpn=h2")
    while True:
        c, a = s.accept()
        try:
            c = ctx.wrap_socket(c, server_side=True)
        except Exception as e:
            log("tls error: %r" % (e,))
            try:
                c.close()
            except Exception:
                pass
            continue
        serve_one(c)

main()
'''


def _start_lot19_server():
    import subprocess
    cert = "/tmp/wc-lot16-cert.pem"
    key = "/tmp/wc-lot16-key.pem"
    if not os.path.exists(cert) or not os.path.exists(key):
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                        "-addext", "subjectAltName=IP:10.0.2.2"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    srv_path = "/tmp/wc-lot19-h2.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT19_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.8)
    return srv


def run_lot19h2(iso, shot=None):
    srv = _start_lot19_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot19h2", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot19h2\n")
            wait_for(log, r"shell: batch file /tmp/lot19h2\.bat", 30, mark)
            wait_for(log, r"LOT19H2-TERMINE", 120, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot19h2\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"tls: alpn selected h2",
                    r"http2: alpn=h2 negotiated",
                    r"http2: send preface \+ SETTINGS streams=1",
                    r"http2: send HEADERS stream=1 hpack=\d+ end_stream=1",
                    r"http2: recv frame SETTINGS stream=0 len=0",
                    r"http2: recv HEADERS stream=1 status=200 headers=5",
                    r"http2: header x-huf=windclone-h2",
                    r"http2: recv frame PING stream=0 len=8",
                    r"http2: send PING ACK",
                    r"http2: recv frame WINDOW_UPDATE stream=0 len=4",
                    r"http2: recv DATA stream=1 body=17",
                    r"http2: send WINDOW_UPDATE stream=0,1 inc=17",
                    r"http2: send SETTINGS ACK",
                    r"http2: done status=200 body=17 file=/tmp/l19/h2\.txt alpn=h2",
                    r"shell: curl url=https://10\.0\.2\.2:8443/h2 http=200 bytes=17 ok=1 secure=1 .* method=GET resume=0 exit=0 .* insecure=1.* http2=1",
                    r"shell: batch exec 'echo H2RC=0'",
                    r"shell: findstr pattern=\"body-http2-lot19\" matches=1",
                    r"LOT19H2-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot19h2: missing proof %r" % pat)
            if len(re.findall(r"http2: header x-dyn=alpha", text)) < 2:
                raise SystemExit("cmd-test lot19h2: dynamic table entry x-dyn not decoded twice")
            if re.search(r"shell: batch if true 'echo H2-(RC|BODY)-FAIL'", text):
                raise SystemExit("cmd-test lot19h2: failure marker present")
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot19h2.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot19h2 -> HTTP/2 reel ALPN h2, HPACK statique/dynamique/Huffman, "
          "SETTINGS/PING/WINDOW_UPDATE/HEADERS/DATA, page servie http2=1")


def run_lot19(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot19")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot19\n")
        wait_for(log, r"shell: batch file /tmp/lot19\.bat", 30, mark)
        wait_for(log, r"LOT19-TERMINE", 180, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot19\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch for 1 'a' -> ",
                r"shell: batch exec 'echo ITEM-c'",
                r"shell: batch exec 'echo NESTED-c'",
                r"shell: batch exec 'echo COUNT=3'",
                r"shell: dir order opts=/b /o:d /a:-d path=tmp/l19/dsort names=z\.txt,m\.txt,a\.txt",
                r"shell: tree item secret\.txt file",
                r"shell: tree item driver\.sys file",
                r"shell: tree item nested\.txt file",
                r"shell: tree tmp/l19/tr dirs=1 files=4 all=0 filesopt=1",
                r"shell: schtasks create task=Lot19Cmd cmd=echo hello world args hive=/schtasks\.hive",
                r"shell: schtasks query task=Lot19Cmd cmd=echo hello world args hive=/schtasks\.hive",
                r"shell: schtasks run task=Lot19Cmd cmd=echo hello world args real=1 hive=/schtasks\.hive",
                r"shell: batch exec 'echo hello world args'",
                r"shell: schtasks delete task=Lot19Cmd hive=/schtasks\.hive",
                r"shell: batch exec 'echo MODF=C:\\tmp\\l19\\hello\.txt'",
                r"shell: batch exec 'echo MODDP0=C:\\tmp\\'",
                r"shell: batch exec 'echo MODNX0=lot19\.bat'",
                r"shell: pushd depth=1",
                r"shell: popd C:\\tmp\\l19 depth=0",
                r"shell: batch exec 'echo POPDONE'",
                r"shell: batch exec 'echo RANDOM1=\d+'",
                r"shell: batch exec 'echo RANDOM2=\d+'",
                r"shell: batch exec 'echo DATE=(dim\.|lun\.|mar\.|mer\.|jeu\.|ven\.|sam\.) \d\d/\d\d/\d{4}'",
                r"shell: batch exec 'echo TIME=\d\d:\d\d:\d\d,\d\d'",
                r"shell: vol drive=C: label=",
                r"shell: verify on=0",
                r"shell: verify on=1",
                r"shell: pause non-blocking in script",
                r"shell: batch exec 'echo AFTER-PAUSE'",
                r"LOT19-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot19: missing proof %r" % pat)
        for wrong in (r"FOR-COUNT-FAIL",):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot19: wrong branch ran: %s" % wrong)
        if "shell: batch for block refused" in text:
            raise SystemExit("cmd-test lot19: FOR block refused")
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot19.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot19 -> FOR bloc long et parentheses imbriquees, dir /o:d a la seconde, "
          "tree /f caches/systeme, schtasks /tr complet, pushd/popd lecteur, modificateurs, "
          "random/date/time localises, vol, verify, pause non bloquant")



def run_lot19mux(iso, shot=None):
    srv = _start_lot19_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot19mux", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot19mux\n")
            wait_for(log, r"shell: batch file /tmp/lot19mux\.bat", 30, mark)
            wait_for(log, r"LOT19MUX-TERMINE", 120, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot19mux\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"tls: alpn selected h2",
                    r"http2: alpn=h2 negotiated",
                    r"http2: send preface \+ SETTINGS streams=2",
                    r"http2: send HEADERS stream=1 hpack=\d+ end_stream=1",
                    r"http2: send HEADERS stream=3 hpack=\d+ end_stream=1",
                    r"http2: recv HEADERS stream=1 status=200 headers=5",
                    r"http2: recv HEADERS stream=3 status=200 headers=5",
                    r"http2: recv DATA stream=3 body=5",
                    r"http2: recv DATA stream=1 body=19",
                    r"http2: recv DATA stream=3 body=14",
                    r"http2: send WINDOW_UPDATE stream=0,1 inc=19",
                    r"http2: send WINDOW_UPDATE stream=0,3 inc=5",
                    r"http2: done stream=1 status=200 body=19 file=/tmp/l19/m1\.txt",
                    r"http2: done stream=3 status=200 body=19 file=/tmp/l19/m2\.txt",
                    r"http2: done status=200 body=38 streams=2 multiplexed=1 stream_ids=1,3 alpn=h2",
                    r"shell: curl url=https://10\.0\.2\.2:8443/m1 .* streams=2 http2=1",
                    r"shell: batch exec 'echo MRC=0'",
                    r"shell: batch exec 'echo LOT19MUX-TERMINE'",
                    r"LOT19MUX-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot19mux: missing proof %r" % pat)
            for wrong in (r"MUX-RC-FAIL", r"MUX-A-FAIL", r"MUX-B-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot19mux: wrong branch ran: %s" % wrong)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot19mux.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot19mux -> deux GET multiplexes (flux 1 et 3) sur une connexion HTTP/2, "
          "DATA entrelaces, deux fichiers complets")



LOT20_SERVER = r"""
import socket, ssl, threading, time
LOG = "/tmp/wc-lot20-h2.log"
BODY_A = b"body-http2-lot19-A\n"
BODY_B = b"body-http2-lot19-B\n"
HDR_200 = bytes.fromhex(
    "88"
    "5f92497ca58ae819aafb50938ec415305a99567b"
    "4084f2b4f6cb89f06aa42507a8ab4e2f"
    "4084f2b49eaa841d15ce3f"
    "be")
HDR_206 = bytes([0x8a]) + HDR_200[1:]
def log(s):
    try:
        with open(LOG, "a") as f:
            f.write(s + "\n")
    except Exception:
        pass
def frame(t, flags, sid, payload=b""):
    n = len(payload)
    return bytes([(n >> 16) & 255, (n >> 8) & 255, n & 255, t, flags,
                  (sid >> 24) & 127, (sid >> 16) & 255, (sid >> 8) & 255, sid & 255]) + payload
def recv_exact(c, n):
    b = b""
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d:
            raise EOFError()
        b += d
    return b
CONN = [0]
def serve_one(c):
    idx = CONN[0]
    CONN[0] += 1
    try:
        c.settimeout(8)
        pre = recv_exact(c, 24)
        log("conn=%d preface=%s" % (idx, pre.decode("latin1").replace("\r", "\\r").replace("\n", "\\n")))
        c.sendall(frame(4, 0, 0, b""))
        c.sendall(frame(6, 0, 0, b"LOT20H2!"))
        c.sendall(frame(8, 0, 0, (1024).to_bytes(4, "big")))
        ended = {1: False, 3: False}
        hdr_block = [None, None]
        data_len = {1: 0, 3: 0}
        for _ in range(80):
            h = recv_exact(c, 9)
            n = (h[0] << 16) | (h[1] << 8) | h[2]
            t = h[3]; flags = h[4]
            sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
            pl = recv_exact(c, n) if n else b""
            log("conn=%d client frame type=%d flags=0x%x stream=%d len=%d" % (idx, t, flags, sid, n))
            if t == 1 and sid in (1, 3):
                si = 0 if sid == 1 else 1
                hdr_block[si] = pl
                if pl:
                    log("conn=%d headers stream=%d first=0x%02x hex=%s" % (idx, sid, pl[0], pl.hex()))
                if flags & 0x1:
                    ended[sid] = True
            elif t == 0 and sid in (1, 3):
                data_len[sid] += n
                log("conn=%d data stream=%d bytes=%d payload=%r" % (idx, sid, n, pl[:64]))
                if flags & 0x1:
                    ended[sid] = True
            if ended[1] and ended[3]:
                break
        m0 = hdr_block[0][0] if hdr_block[0] else 0
        if m0 == 0x84:
            log("conn=%d mode=HEAD" % idx)
            c.sendall(frame(1, 0x5, 1, HDR_200))
            c.sendall(frame(1, 0x5, 3, HDR_200))
        elif idx == 3:
            log("conn=%d mode=206 resume" % idx)
            c.sendall(frame(1, 0x4, 1, HDR_206))
            c.sendall(frame(1, 0x4, 3, HDR_206))
            c.sendall(frame(0, 0x0, 3, BODY_B[:5]))
            c.sendall(frame(0, 0x1, 1, BODY_A))
            c.sendall(frame(0, 0x1, 3, BODY_B[5:]))
        else:
            log("conn=%d mode=200 method_first=0x%02x data1=%d data3=%d" % (idx, m0, data_len[1], data_len[3]))
            c.sendall(frame(1, 0x4, 1, HDR_200))
            c.sendall(frame(1, 0x4, 3, HDR_200))
            c.sendall(frame(0, 0x0, 3, BODY_B[:5]))
            c.sendall(frame(0, 0x1, 1, BODY_A))
            c.sendall(frame(0, 0x1, 3, BODY_B[5:]))
        try:
            c.settimeout(1)
            for _ in range(10):
                h = recv_exact(c, 9)
                n = (h[0] << 16) | (h[1] << 8) | h[2]
                t = h[3]; flags = h[4]; sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
                pl = recv_exact(c, n) if n else b""
                log("conn=%d followup type=%d flags=0x%x stream=%d len=%d" % (idx, t, flags, sid, n))
                if t == 7:
                    break
        except Exception:
            pass
    except Exception as e:
        log("conn=%d server error: %r" % (idx, e))
    finally:
        try:
            c.close()
        except Exception:
            pass
def main():
    open(LOG, "w").close()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain("/tmp/wc-lot16-cert.pem", "/tmp/wc-lot16-key.pem")
    ctx.set_alpn_protocols(["h2"])
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", 8443))
    s.listen(8)
    def proxy():
        import select
        ps = socket.socket()
        ps.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        ps.bind(("0.0.0.0", 8888))
        ps.listen(8)
        log("proxy listening 8888")
        while True:
            d, _ = ps.accept()
            try:
                d.settimeout(5)
                req = b""
                while b"\r\n\r\n" not in req:
                    x = d.recv(1024)
                    if not x:
                        raise EOFError()
                    req += x
                line = req.split(b"\r\n")[0].decode("latin1")
                log("proxy req=" + line)
                if not line.startswith("CONNECT "):
                    d.sendall(b"HTTP/1.1 405 No\r\n\r\n")
                    d.close()
                    continue
                hostport = line.split(" ")[1]
                port = int(hostport.rsplit(":", 1)[1])
                up = socket.create_connection(("127.0.0.1", port), timeout=5)
                d.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
                socks = [d, up]
                try:
                    while True:
                        r, _, _ = select.select(socks, [], [], 10)
                        if not r:
                            break
                        for so in r:
                            data = so.recv(65536)
                            if not data:
                                raise EOFError()
                            (up if so is d else d).sendall(data)
                except Exception:
                    pass
                try:
                    up.close()
                except Exception:
                    pass
                d.close()
            except Exception as e:
                log("proxy error: %r" % (e,))
                try:
                    d.close()
                except Exception:
                    pass
    threading.Thread(target=proxy, daemon=True).start()
    log("listening 8443 alpn=h2")
    while True:
        c, a = s.accept()
        try:
            c = ctx.wrap_socket(c, server_side=True)
        except Exception as e:
            log("tls error: %r" % (e,))
            try:
                c.close()
            except Exception:
                pass
            continue
        serve_one(c)
main()
"""

def _start_lot20_server():
    import subprocess
    cert = "/tmp/wc-lot16-cert.pem"
    key = "/tmp/wc-lot16-key.pem"
    if not os.path.exists(cert) or not os.path.exists(key):
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                        "-addext", "subjectAltName=IP:10.0.2.2"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    srv_path = "/tmp/wc-lot20-h2.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT20_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.9)
    return srv


def run_lot20(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot20")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot20\n")
        wait_for(log, r"shell: batch file /tmp/lot20\.bat", 30, mark)
        wait_for(log, r"LOT20-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot20\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: redirect '>' -> /tmp/l20/lead\.txt",
                r"shell: redirect '>' -> /tmp/l20/one\.txt",
                r"shell: redirect '>' -> /tmp/l20/two\.txt",
                r"shell: redirect '2>>' -> /tmp/l20/err\.txt",
                r"shell: pipeline 2 stages",
                r"shell: pipe stage 1 of 2: type /tmp/l20/a\.txt > /tmp/l20/stage\.txt",
                r"shell: pipe carried 0 bytes",
                r"shell: input '<' <- /tmp/l20/in\.txt",
                r"shell: pipeline 4 stages",
                r"shell: batch call :SUB -> line \d+ inline",
                r"LOT20-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot20: missing proof %r\n%s" % (pat, text[-3000:]))
        for wrong in (r"LEAD-REDIR-FAIL", r"MULTI-REDIR-FAIL", r"ERR-APPEND-FAIL",
                      r"STAGE-REDIR-FAIL", r"STAGE-FILE-FAIL", r"PIPE-INPUT-FAIL",
                      r"PIPE-INPUT-OVERRIDE-FAIL", r"FOUR-STAGE-FAIL",
                      r"CALL-REDIR-FAIL", r"CALL-PIPE-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot20: failure marker ran: %s" % wrong)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot20.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot20 -> redirection en tete, redirections multiples, 2>>, "
          "redirection par etage de tube, entree sur etage consommateur, 4 etages, call redirige et tube")


def run_lot20b(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot20b")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot20b\n")
        wait_for(log, r"shell: batch file /tmp/lot20b\.bat", 30, mark)
        wait_for(log, r"LOT20B-TERMINE", 120, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot20b\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch goto 'AFTERBLOCK' -> line \d+",
                r"shell: batch exec 'echo GOTO-BLOCK-OK'",
                r"shell: batch block lines 1, else 1 -> then",
                r"shell: batch exec 'echo OUTER-1'",
                r"shell: batch exec 'echo INNER-1'",
                r"shell: setlocal extensions on",
                r"shell: delayed expansion on",
                r"shell: batch for /f file=tmp/l20b/kv\.txt lines=1 delims== tokens=1,\*",
                r"shell: batch for /f file=tmp/l20b/kv\.txt lines=1 delims= \t tokens=\*",
                r"shell: batch exec 'echo REST=alpha/un deux trois'",
                r"shell: batch exec 'echo FULL=alpha=un deux trois'",
                r"shell: batch exec 'echo DOUBLE=42'",
                r"LOT20B-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot20b: missing proof %r\n%s" % (pat, text[-3000:]))
        for wrong in (r"BLOCK-AFTER-BAD", r"AFTER-OUTSIDE-BAD", r"INNER-ELSE-BAD",
                      r"OUTER-ELSE-BAD"):
            if re.search(r"shell: batch exec 'echo " + wrong + r"'", text) or \
               re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot20b: wrong branch ran: %s" % wrong)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot20b.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot20b -> goto dans un bloc, blocs if/else imbriques, setlocal extensions, "
          "expansion retardee dans for, call :label dans un bloc, for /f tokens=* et 1,*")


def run_lot20mux(iso, shot=None):
    srv = _start_lot20_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot20mux", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot20mux\n")
            wait_for(log, r"shell: batch file /tmp/lot20mux\.bat", 30, mark)
            wait_for(log, r"LOT20MUX-TERMINE", 180, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot20mux\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"http2: send HEADERS stream=1 .* end_stream=0",
                    r"http2: send DATA stream=1 bytes=7",
                    r"http2: send DATA stream=3 bytes=7",
                    r"http2: send HEADERS stream=1 .* end_stream=1",
                    r"shell: curl url=https://10\.0\.2\.2:8443/post1 http=200 bytes=38 ok=1 secure=1 .* method=POST resume=0 exit=0 .* streams=2 http2=1",
                    r"shell: batch exec 'echo PRC=0'",
                    r"shell: findstr pattern=\"body-http2-lot19-A\" matches=1",
                    r"shell: curl url=https://10\.0\.2\.2:8443/put1 http=200 bytes=38 ok=1 secure=1 .* method=PUT resume=0 exit=0 .* upload=/tmp/l20/up\.txt streams=2 http2=1",
                    r"shell: batch exec 'echo URC=0'",
                    r"shell: batch exec 'echo HRC=0'",
                    r"shell: curl url=https://10\.0\.2\.2:8443/head1 http=200 bytes=0 ok=1 secure=1 .* method=HEAD resume=0 exit=0 .* streams=2 http2=1",
                    r"http2: done status=200 body=0 streams=2 multiplexed=1 stream_ids=1,3 alpn=h2",
                    r"shell: curl url=https://10\.0\.2\.2:8443/res1 http=206 bytes=38 ok=1 secure=1 .* method=GET resume=4 exit=0 .* streams=2 http2=1",
                    r"shell: batch exec 'echo RRC=0'",
                    r"tls: proxy CONNECT 10\.0\.2\.2:8443",
                    r"tls: proxy CONNECT established 200",
                    r"shell: curl url=https://10\.0\.2\.2:8443/prox1 http=200 bytes=38 ok=1 secure=1 .* exit=0 .* proxy=10\.0\.2\.2:8888 streams=2 http2=1",
                    r"shell: batch exec 'echo XRC=0'",
                    r"LOT20MUX-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot20mux: missing proof %r\n%s" % (pat, text[-4000:]))
            for wrong in (r"MUX-POST-RC-FAIL", r"MUX-POST-A-FAIL", r"MUX-POST-B-FAIL",
                          r"MUX-PUT-RC-FAIL", r"MUX-PUT-A-FAIL", r"MUX-HEAD-RC-FAIL",
                          r"MUX-RESUME-RC-FAIL", r"MUX-RESUME-A-FAIL",
                          r"MUX-PROXY-RC-FAIL", r"MUX-PROXY-B-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot20mux: failure marker ran: %s" % wrong)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot20mux.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot20mux -> HTTP/2 multiplexe POST (-d) et PUT (-T) avec DATA sur les deux flux, "
          "HEAD (-I), reprise (-C 4 -> 206), proxy CONNECT")


LOT21_SERVER = r"""
import socket, ssl, time
LOG = "/tmp/wc-lot21-h2.log"
BIG_MARK = b"\nEND-LOT21-96K\n"
def log(s):
    try:
        with open(LOG, "a") as f:
            f.write(s + "\n")
    except Exception:
        pass
def frame(t, flags, sid, payload=b""):
    n = len(payload)
    return bytes([(n >> 16) & 255, (n >> 8) & 255, n & 255, t, flags,
                  (sid >> 24) & 127, (sid >> 16) & 255, (sid >> 8) & 255, sid & 255]) + payload
def recv_exact(c, n):
    b = b""
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d:
            raise EOFError()
        b += d
    return b
def read_frame(c):
    h = recv_exact(c, 9)
    n = (h[0] << 16) | (h[1] << 8) | h[2]
    t = h[3]; flags = h[4]
    sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
    pl = recv_exact(c, n) if n else b""
    return t, flags, sid, pl
def send_body(c, sid, body):
    off = 0
    while off < len(body):
        n = min(8192, len(body) - off)
        flags = 1 if off + n >= len(body) else 0
        c.sendall(frame(0, flags, sid, body[off:off + n]))
        time.sleep(0.002)
        off += n
    if not body:
        c.sendall(frame(0, 1, sid, b""))
def send_200(c, sid, body):
    c.sendall(frame(1, 4, sid, b"\x88"))
    send_body(c, sid, body)
def send_302(c, sid, loc):
    lb = loc.encode()
    hdr = b"\x08\x03302" + b"\x00\x08location" + bytes([len(lb)]) + lb
    c.sendall(frame(1, 5, sid, hdr))
def collect_headers(c, want):
    out = []
    while len(out) < want:
        t, flags, sid, pl = read_frame(c)
        log("client frame type=%d flags=0x%x stream=%d len=%d" % (t, flags, sid, len(pl)))
        if t == 1:
            log("headers stream=%d hex=%s" % (sid, pl.hex()))
            out.append((sid, flags, pl))
    return out
def serve(c, idx):
    try:
        c.settimeout(30)
        pre = recv_exact(c, 24)
        log("conn=%d preface=%s" % (idx, pre.decode("latin1").replace("\r", "\\r").replace("\n", "\\n")))
        c.sendall(frame(4, 0, 0, b""))
        c.sendall(frame(8, 0, 0, (1024).to_bytes(4, "big")))
        if idx == 0:
            hdrs = collect_headers(c, 4)
            sids = [h[0] for h in hdrs]
            log("conn=0 streams=%s" % (",".join(str(s) for s in sids)))
            for i, sid in enumerate(sids):
                send_200(c, sid, ("lot21-stream-%d\n" % (i + 1)).encode())
        elif idx == 1:
            hdrs = collect_headers(c, 2)
            sids = [h[0] for h in hdrs]
            log("conn=1 streams=%s" % (",".join(str(s) for s in sids)))
            send_200(c, sids[0], b"first-lot21-ok\n")
            big = b"lot21-big\n" + b"B" * 98304 + BIG_MARK
            log("conn=1 big_second=%d" % len(big))
            send_200(c, sids[1], big)
        elif idx == 2:
            data = {}
            ended = {}
            seen = []
            while not (seen and all(ended.get(s) for s in seen)):
                t, flags, sid, pl = read_frame(c)
                log("conn=2 client frame type=%d flags=0x%x stream=%d len=%d" % (t, flags, sid, len(pl)))
                if t == 1:
                    if sid not in data:
                        data[sid] = bytearray(); ended[sid] = False; seen.append(sid)
                    if flags & 1:
                        ended[sid] = True
                elif t == 0:
                    data.setdefault(sid, bytearray())
                    ended.setdefault(sid, False)
                    data[sid] += pl
                    if flags & 1:
                        ended[sid] = True
            for sid in seen:
                body = bytes(data[sid])
                log("conn=2 echo stream=%d bytes=%d" % (sid, len(body)))
                send_200(c, sid, body)
        elif idx == 3:
            hdrs = collect_headers(c, 2)
            for i, h in enumerate(hdrs):
                send_302(c, h[0], "/final%d" % (i + 1))
                log("conn=3 302 stream=%d loc=/final%d" % (h[0], i + 1))
            hdrs2 = collect_headers(c, 2)
            for i, h in enumerate(hdrs2):
                log("conn=3 follow stream=%d path#%d" % (h[0], i + 1))
                send_200(c, h[0], ("final-lot21-%d\n" % (i + 1)).encode())
        else:
            log("conn=%d unexpected" % idx)
        try:
            c.settimeout(20.0)
            while True:
                t, flags, sid, pl = read_frame(c)
                log("conn=%d followup type=%d flags=0x%x stream=%d len=%d" % (idx, t, flags, sid, len(pl)))
        except Exception:
            pass
    except Exception as e:
        log("conn=%d server error: %r" % (idx, e))
    finally:
        try:
            c.close()
        except Exception:
            pass
def main():
    open(LOG, "w").close()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain("/tmp/wc-lot16-cert.pem", "/tmp/wc-lot16-key.pem")
    ctx.set_alpn_protocols(["h2"])
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", 8443))
    s.listen(8)
    log("listening 8443 alpn=h2 lot21")
    idx = 0
    while True:
        c, a = s.accept()
        try:
            c = ctx.wrap_socket(c, server_side=True)
        except Exception as e:
            log("tls error: %r" % (e,))
            try:
                c.close()
            except Exception:
                pass
            continue
        serve(c, idx)
        idx += 1
main()
"""


def _start_lot21_server():
    import subprocess
    cert = "/tmp/wc-lot16-cert.pem"
    key = "/tmp/wc-lot16-key.pem"
    if not os.path.exists(cert) or not os.path.exists(key):
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                        "-addext", "subjectAltName=IP:10.0.2.2"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    srv_path = "/tmp/wc-lot21-h2.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT21_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.9)
    return srv


def run_lot21(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot21")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot21\n")
        wait_for(log, r"shell: batch file /tmp/lot21\.bat", 30, mark)
        wait_for(log, r"LOT21-TERMINE", 180, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot21\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: batch exec 'echo N1=15'",
                r"shell: batch exec 'echo N2=12'",
                r"shell: batch exec 'echo N3=48'",
                r"shell: batch exec 'echo N4=9'",
                r"shell: batch exec 'echo N5=1'",
                r"shell: batch exec 'echo N6=8'",
                r"shell: batch exec 'echo N7=9'",
                r"shell: batch exec 'echo N8=10'",
                r"shell: batch exec 'echo N9=40'",
                r"shell: batch exec 'echo N10=5'",
                r"shell: batch exec 'echo N11=21'",
                r"shell: batch exec 'echo Z=7'",
                r"shell: batch set /a refused - division by zero",
                r"shell: batch exec 'echo DERR=1'",
                r"shell: batch exec 'echo SP=6'",
                r"shell: pipeline 10 stages",
                r"shell: pipe stage 10 of 10: findstr OK",
                r"shell: findstr pattern=\"TENSTAGESOK\" matches=1",
                r"shell: findstr pattern=\"ENDLINE-LOT21\" matches=1",
                r"LOT21-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot21: missing proof %r\n%s" % (pat, text[-3000:]))
        carried = [int(m) for m in re.findall(r"shell: pipe carried (\d+) bytes", text)]
        if not carried or max(carried) <= 32768:
            raise SystemExit("cmd-test lot21: no carried output above 32 KiB: %r" % (carried,))
        if re.search(r"shell: pipe full", text):
            raise SystemExit("cmd-test lot21: pipe reported full")
        for wrong in (r"TEN-STAGE-FAIL", r"TEN-OUT-FAIL", r"BIG-PIPE-FAIL", r"BIG-OUT-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot21: failure marker ran: %s" % wrong)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot21.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot21 -> set /a compose (+= -= *= /= %%= &= |= ^= <<= >>=), pipe 10 etages, "
          "tube de plus de 32 Kio sans troncature")


def run_lot21mux(iso, shot=None):
    srv = _start_lot21_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot21mux", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot21mux\n")
            wait_for(log, r"shell: batch file /tmp/lot21mux\.bat", 30, mark)
            wait_for(log, r"LOT21MUX-TERMINE", 240, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot21mux\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"http2: send HEADERS stream=5 .* end_stream=1",
                    r"http2: send HEADERS stream=7 .* end_stream=1",
                    r"http2: done status=200 body=\d+ streams=4 multiplexed=1 stream_ids=1,3,5,7 alpn=h2",
                    r"shell: curl url=https://10\.0\.2\.2:8443/m1 http=200 bytes=\d+ ok=1 secure=1 .* method=GET resume=0 exit=0 .* streams=4 http2=1",
                    r"shell: batch exec 'echo MRC=0'",
                    r"shell: curl url=https://10\.0\.2\.2:8443/big1 http=200 bytes=\d+ ok=1 secure=1 .* method=GET resume=0 exit=0 .* streams=2 http2=1",
                    r"shell: batch exec 'echo BRC=0'",
                    r"shell: findstr pattern=\"END-LOT21-96K\" matches=1",
                    r"shell: pipe carried 983\d\d bytes",
                    r"http2: send DATA stream=1 bytes=\d+",
                    r"http2: send DATA stream=3 bytes=\d+",
                    r"shell: curl url=https://10\.0\.2\.2:8443/put1 http=200 bytes=\d+ ok=1 secure=1 .* method=PUT resume=0 exit=0 .* upload=/tmp/l21/up\.txt streams=2 http2=1",
                    r"shell: batch exec 'echo ERC=0'",
                    r"shell: fc /b a=tmp/l21/up\.txt b=tmp/l21/e1\.txt identical=1 bytes=\d+",
                    r"shell: fc /b a=tmp/l21/up\.txt b=tmp/l21/e2\.txt identical=1 bytes=\d+",
                    r"shell: pipe carried 9823 bytes",
                    r"shell: findstr pattern=\"FIN-20-YYYY\" matches=1",
                    r"http2: follow stream=5 from_status=302 hop=1 path=/final1",
                    r"http2: follow stream=7 from_status=302 hop=1 path=/final2",
                    r"shell: curl url=https://10\.0\.2\.2:8443/redir1 http=200 bytes=\d+ ok=1 secure=1 .* exit=0 .* streams=2 http2=1",
                    r"shell: batch exec 'echo LRC=0'",
                    r"LOT21MUX-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot21mux: missing proof %r\n%s" % (pat, text[-5000:]))
            m = re.search(r"http2: done stream=3 status=200 body=(\d+) file=/tmp/l21/b2\.txt", text)
            if not m or int(m.group(1)) <= 65536:
                raise SystemExit("cmd-test lot21mux: second response not above 64 KiB")
            for wrong in (r"MUX4-RC-FAIL", r"MUX4-1-FAIL", r"MUX4-2-FAIL", r"MUX4-3-FAIL",
                          r"MUX4-4-FAIL", r"BIG2-RC-FAIL", r"BIG2-1-FAIL", r"BIG2-2-FAIL",
                          r"BIGBODY-RC-FAIL", r"BIGBODY-1-FAIL", r"BIGBODY-2-FAIL",
                          r"BIGBODY-TAIL1-FAIL", r"BIGBODY-TAIL2-FAIL",
                          r"FOLLOW-RC-FAIL", r"FOLLOW-1-FAIL", r"FOLLOW-2-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot21mux: failure marker ran: %s" % wrong)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot21mux.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot21mux -> HTTP/2 4 flux, 2e reponse 96 Ko, corps PUT 9 Ko echo sur 2 flux, "
          "suivi -L par flux sur la meme connexion")


LOT22_SERVER = r"""
import socket, ssl, time
LOG = "/tmp/wc-lot22-h2.log"
def log(s):
    try:
        with open(LOG, "a") as f:
            f.write(s + "\n")
    except Exception:
        pass
def frame(t, flags, sid, payload=b""):
    n = len(payload)
    return bytes([(n >> 16) & 255, (n >> 8) & 255, n & 255, t, flags,
                  (sid >> 24) & 127, (sid >> 16) & 255, (sid >> 8) & 255, sid & 255]) + payload
def recv_exact(c, n):
    b = b""
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d:
            raise EOFError()
        b += d
    return b
def read_frame(c):
    h = recv_exact(c, 9)
    n = (h[0] << 16) | (h[1] << 8) | h[2]
    t = h[3]; flags = h[4]
    sid = ((h[5] & 127) << 24) | (h[6] << 16) | (h[7] << 8) | h[8]
    pl = recv_exact(c, n) if n else b""
    return t, flags, sid, pl
def send_body(c, sid, body):
    off = 0
    while off < len(body):
        n = min(8192, len(body) - off)
        flags = 1 if off + n >= len(body) else 0
        c.sendall(frame(0, flags, sid, body[off:off + n]))
        time.sleep(0.002)
        off += n
    if not body:
        c.sendall(frame(0, 1, sid, b""))
def serve(c, idx):
    try:
        c.settimeout(30)
        pre = recv_exact(c, 24)
        log("conn=%d preface_ok=%d" % (idx, pre == b"PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"))
        c.sendall(frame(4, 0, 0, b""))
        c.sendall(frame(8, 0, 0, (1024).to_bytes(4, "big")))
        while True:
            t, flags, sid, pl = read_frame(c)
            log("conn=%d frame type=%d flags=0x%x stream=%d len=%d" % (idx, t, flags, sid, len(pl)))
            if t == 4 and not (flags & 1):
                c.sendall(frame(4, 1, 0, b""))
                continue
            if t == 1 and (flags & 1):
                log("echo stream=%d bytes=0" % sid)
                c.sendall(frame(1, 4, sid, b"\x88"))
                send_body(c, sid, b"")
                continue
            if t == 0:
                # echo the stream's DATA: accumulate until END_STREAM
                data = bytearray(pl)
                while not (flags & 1):
                    t2, f2, s2, pl2 = read_frame(c)
                    if t2 == 0 and s2 == sid:
                        data += pl2
                        flags = f2
                    elif t2 == 4 and not (f2 & 1):
                        c.sendall(frame(4, 1, 0, b""))
                body = bytes(data)
                log("echo stream=%d bytes=%d" % (sid, len(body)))
                c.sendall(frame(1, 4, sid, b"\x88"))
                send_body(c, sid, body)
                log("echo_sent stream=%d bytes=%d" % (sid, len(body)))
                # Lot 23 : laisse le client lire toute la reponse et fermer ;
                # un close immediat provoque un RST qui coupe les gros corps.
                try:
                    c.settimeout(30.0)
                    while True:
                        read_frame(c)
                except Exception:
                    pass
                return
    except Exception as e:
        log("conn=%d server error: %r" % (idx, e))
    finally:
        try:
            c.close()
        except Exception:
            pass
def main():
    open(LOG, "w").close()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain("/tmp/wc-lot16-cert.pem", "/tmp/wc-lot16-key.pem")
    ctx.set_alpn_protocols(["h2"])
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", 8443))
    s.listen(8)
    log("listening 8443 alpn=h2 lot22")
    idx = 0
    while True:
        c, a = s.accept()
        try:
            c = ctx.wrap_socket(c, server_side=True)
        except Exception as e:
            log("tls error: %r" % (e,))
            try:
                c.close()
            except Exception:
                pass
            continue
        serve(c, idx)
        idx += 1
main()
"""


def _start_lot22_server():
    import subprocess
    cert = "/tmp/wc-lot16-cert.pem"
    key = "/tmp/wc-lot16-key.pem"
    if not os.path.exists(cert) or not os.path.exists(key):
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-keyout", key, "-out", cert, "-days", "2", "-subj", "/CN=localhost",
                        "-addext", "subjectAltName=IP:10.0.2.2"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    srv_path = "/tmp/wc-lot22-h2.py"
    with open(srv_path, "w") as fh:
        fh.write(LOT22_SERVER)
    srv = subprocess.Popen([sys.executable, srv_path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(0.9)
    return srv


def run_lot22(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot22")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot22\n")
        wait_for(log, r"shell: batch file /tmp/lot22\.bat", 30, mark)
        wait_for(log, r"LOT22-TERMINE", 240, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot22\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: findstr source=/tmp/l22/big\.txt matches=1",
                r"shell: findstr pattern=\"ENDLINE-LOT22\" matches=1",
                r"shell: batch exec 'echo LAST=ENDLINE-LOT22'",
                r"shell: batch exec 'echo DEEP=ENDLINE-LOT22'",
                r"shell: findstr source=/tmp/l22/sorted\.txt matches=1",
                r"shell: batch set Y=15",
                r"shell: batch set X=15",
                r"shell: batch exec 'echo X1=15 Y1=15'",
                r"shell: batch set Y=30",
                r"shell: batch set X=30",
                r"shell: batch exec 'echo X2=30 Y2=30'",
                r"shell: batch set Y=60",
                r"shell: batch set X=60",
                r"shell: batch exec 'echo X3=60 Y3=60'",
                r"shell: batch set X=61",
                r"shell: batch exec 'echo X4=61 Y4=60'",
                r"LOT22-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot22: missing proof %r\n%s" % (pat, text[-4000:]))
        for wrong in (r"FSTR-BIG-FAIL", r"FSTR-N-FAIL", r"FORF-BIG-FAIL", r"FORF-SKIP-FAIL",
                      r"STDIN-BIG-FAIL", r"SETA-X1-FAIL", r"SETA-Y1-FAIL", r"SETA-X2-FAIL",
                      r"SETA-Y2-FAIL", r"SETA-X3-FAIL", r"SETA-Y3-FAIL", r"SETA-X4-FAIL",
                      r"SETA-Y4-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot22: failure marker ran: %s" % wrong)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot22.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot22 -> findstr et for /f sur fichier >4096 octets, stdin < >4096 octets, "
          "set /a x = y += 1")


def run_lot22mux(iso, shot=None):
    srv = _start_lot22_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot22mux", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot22mux\n")
            wait_for(log, r"shell: batch file /tmp/lot22mux\.bat", 30, mark)
            wait_for(log, r"LOT22MUX-TERMINE", 240, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot22mux\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"shell: curl url=https://10\.0\.2\.2:8443/echo22 http=200 bytes=\d+ ok=1 secure=1 .* method=POST .* exit=0",
                    r"shell: batch exec 'echo DRC=0'",
                    r"shell: fc /b a=tmp/l22/body\.txt b=tmp/l22/echo\.txt identical=1 bytes=\d+",
                    r"shell: findstr source=/tmp/l22/echo\.txt matches=1",
                    r"shell: curl refused - data file missing exit=26",
                    r"shell: batch exec 'echo MRC=26'",
                    r"LOT22MUX-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot22mux: missing proof %r\n%s" % (pat, text[-5000:]))
            slog = read_log("/tmp/wc-lot22-h2.log")
            m = re.search(r"echo_sent stream=1 bytes=(\d+)", slog)
            if not m or int(m.group(1)) <= 4096:
                raise SystemExit("cmd-test lot22mux: echoed body not above 4096 bytes: %s" % slog[-1500:])
            for wrong in (r"DATA-RC-FAIL", r"DATA-FC-FAIL", r"DATA-TAIL-FAIL", r"DATA-MISSING-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot22mux: failure marker ran: %s" % wrong)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot22mux.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot22mux -> curl -d @fichier >4096 octets envoye en POST HTTP/2 et renvoye identique")


def run_lot23(iso, shot=None):
    proc, mon, W, H, log = open_cmd(iso, "lot23")
    try:
        mark = len(read_log(log))
        mon.type_fast("bat lot23\n")
        wait_for(log, r"shell: batch file /tmp/lot23\.bat", 30, mark)
        wait_for(log, r"LOT23-TERMINE", 420, mark)
        wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot23\.bat", 30, mark)
        text = read_log(log)[mark:]
        for pat in (
                r"shell: findstr source=/tmp/lot23big\.txt matches=1",
                r"shell: batch exec 'echo LAST=ENDLINE-LOT23'",
                r"shell: fc /b a=tmp/lot23big\.txt b=tmp/lot23big\.txt identical=1 bytes=\d+",
                r"shell: fc /b a=tmp/lot23bodybig\.txt b=tmp/lot23big\.txt identical=0 diffs=\d+ first=1",
                r"LOT23-TERMINE"):
            if not re.search(pat, text):
                raise SystemExit("cmd-test lot23: missing proof %r\n%s" % (pat, text[-4000:]))
        m = re.search(r"fc /b a=tmp/lot23big\.txt b=tmp/lot23big\.txt identical=1 bytes=(\d+)", text)
        if not m or int(m.group(1)) <= 4194304:
            raise SystemExit("cmd-test lot23: fc identical file not above 4 MiB: %s" % (m.group(0) if m else None))
        for wrong in (r"FSTR-16M-FAIL", r"FSTR-16MN-FAIL", r"FORF-16M-FAIL",
                      r"FC-BIG-SAME-FAIL", r"FC-BIG-DIFF-FAIL"):
            if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                raise SystemExit("cmd-test lot23: failure marker ran: %s" % wrong)
        for bad in (r"shell: findstr truncated", r"shell: batch for /f truncated"):
            if re.search(bad, text):
                raise SystemExit("cmd-test lot23: unexpected truncation: %s" % bad)
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-cmd-lot23.png")
        if shot:
            qd._shot_png(mon, shot)
    finally:
        qd._wc_close(proc, mon)
    print("    ok: lot23 -> fc /b en flux sur plus de 4 Mio, findstr et for /f sur plus de 4 Mio")


def run_lot23mux(iso, shot=None):
    srv = _start_lot22_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot23mux", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot23mux\n")
            wait_for(log, r"shell: batch file /tmp/lot23mux\.bat", 30, mark)
            wait_for(log, r"LOT23MUX-TERMINE", 360, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot23mux\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"shell: batch exec 'echo I1=0'",
                    r"shell: fc /b a=tmp/lot23body\.txt b=tmp/l23/in1\.txt identical=1",
                    r"shell: batch exec 'echo I2=0'",
                    r"shell: fc /b a=tmp/lot23body\.txt b=tmp/l23/in2\.txt identical=1",
                    r"shell: batch exec 'echo I3=0'",
                    r"shell: fc /b a=tmp/lot23bodybig\.txt b=tmp/l23/in3\.txt identical=1",
                    r"shell: batch exec 'echo I4=0'",
                    r"shell: fc /b a=tmp/lot23bodybig\.txt b=tmp/l23/in4\.txt identical=1",
                    r"shell: curl refused - stdin not bound exit=26",
                    r"shell: batch exec 'echo I5=26'",
                    r"LOT23MUX-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot23mux: missing proof %r\n%s" % (pat, text[-5000:]))
            slog = read_log("/tmp/wc-lot22-h2.log")
            big = [int(v) for v in re.findall(r"echo_sent stream=1 bytes=(\d+)", slog)]
            if not any(v > 65535 for v in big):
                raise SystemExit("cmd-test lot23mux: no echoed body above 65535 bytes: %s" % slog[-1500:])
            for wrong in (r"IN1-RC-FAIL", r"IN1-FC-FAIL", r"IN2-RC-FAIL", r"IN2-FC-FAIL",
                          r"IN3-RC-FAIL", r"IN3-FC-FAIL", r"IN4-RC-FAIL", r"IN4-FC-FAIL",
                          r"IN5-RC-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot23mux: failure marker ran: %s" % wrong)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot23mux.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot23mux -> curl -d @- par < et par tube, -d/-T >65535 octets echo HTTP/2")


def run_lot24(iso, shot=None):
    srv = _start_lot22_server()
    try:
        proc, mon, W, H, log = open_cmd(iso, "lot24", real_rtc=True)
        try:
            mark = len(read_log(log))
            mon.type_fast("bat lot24\n")
            wait_for(log, r"shell: batch file /tmp/lot24\.bat", 30, mark)
            wait_for(log, r"LOT24-TERMINE", 420, mark)
            wait_for(log, r"shell: batch ran \d+ commands from /tmp/lot24\.bat", 30, mark)
            text = read_log(log)[mark:]
            for pat in (
                    r"shell: batch exec 'echo B1=0'",
                    r"shell: batch exec 'echo B2=0'",
                    r"shell: batch exec 'echo B3=0'",
                    r"shell: fc /b a=tmp/lot24big\.txt b=tmp/l24/in1\.txt identical=1 bytes=2097102",
                    r"shell: fc /b a=tmp/lot24big\.txt b=tmp/l24/in2\.txt identical=1 bytes=2097102",
                    r"shell: fc /b a=tmp/lot24big\.txt b=tmp/l24/in3\.txt identical=1 bytes=2097102",
                    r"shell: fc /b a=tmp/lot24big\.txt b=tmp/lot24big\.txt identical=1 bytes=2097102",
                    r"LOT24-TERMINE"):
                if not re.search(pat, text):
                    raise SystemExit("cmd-test lot24: missing proof %r\n%s" % (pat, text[-5000:]))
            slog = read_log("/tmp/wc-lot22-h2.log")
            big = [int(v) for v in re.findall(r"echo_sent stream=1 bytes=(\d+)", slog)]
            if not any(v > 2000000 for v in big):
                raise SystemExit("cmd-test lot24: no echoed body above 2 MB: %s" % slog[-1500:])
            for wrong in (r"B1-RC-FAIL", r"B1-FC-FAIL", r"B2-RC-FAIL", r"B2-FC-FAIL",
                          r"B3-RC-FAIL", r"B3-FC-FAIL", r"FC24-FAIL"):
                if re.search(r"shell: batch if true 'echo " + wrong + r"'", text):
                    raise SystemExit("cmd-test lot24: failure marker ran: %s" % wrong)
            for bad in (r"shell: curl data truncated", r"shell: curl upload truncated"):
                if re.search(bad, text):
                    raise SystemExit("cmd-test lot24: unexpected truncation: %s" % bad)
            time.sleep(0.4)
            qd._shot_png(mon, "/tmp/wc-cmd-lot24.png")
            if shot:
                qd._shot_png(mon, shot)
        finally:
            qd._wc_close(proc, mon)
    finally:
        _stop_server(srv)
    print("    ok: lot24 -> curl -d @fichier, -d @-, -T corps 2 Mio echo HTTP/2 identique, fc /b 2 Mio")


SCENARIOS = {
    "lot1": run_lot1,
    "lot2": run_lot2,
    "lot3": run_lot3,
    "lot4": run_lot4,
    "lot5": run_lot5,
    "lot6": run_lot6,
    "lot7": run_lot7,
    "lot8": run_lot8,
    "lot9": run_lot9,
    "lot10": run_lot10,
    "lot11": run_lot11,
    "lot12": run_lot12,
    "lot13a": run_lot13a,
    "lot13b": run_lot13b,
    "lot13c": run_lot13c,
    "lot13d": run_lot13d,
    "lot14a": run_lot14a,
    "lot14b": run_lot14b,
    "lot14c": run_lot14c,
    "lot14d": run_lot14d,
    "lot14e": run_lot14e,
    "lot15a": run_lot15a,
    "lot15b": run_lot15b,
    "lot15c": run_lot15c,
    "lot15d": run_lot15d,
    "lot15e": run_lot15e,
    "lot16a": run_lot16a,
    "lot16b": run_lot16b,
    "lot16c": run_lot16c,
    "lot16d": run_lot16d,
    "lot16e": run_lot16e,
    "lot17a": run_lot17a,
    "lot17b": run_lot17b,
    "lot17c": run_lot17c,
    "lot17d": run_lot17d,
    "lot17e": run_lot17e,
    "lot17f": run_lot17f,
    "lot18a": run_lot18a,
    "lot18b": run_lot18b,
    "lot18c": run_lot18c,
    "lot18d": run_lot18d,
    "lot18f": run_lot18f,
    "lot19h2": run_lot19h2,
    "lot19": run_lot19,
    "lot19mux": run_lot19mux,
    "lot20": run_lot20,
    "lot20b": run_lot20b,
    "lot20mux": run_lot20mux,
    "lot21": run_lot21,
    "lot21mux": run_lot21mux,
    "lot22": run_lot22,
    "lot22mux": run_lot22mux,
    "lot23": run_lot23,
    "lot23mux": run_lot23mux,
    "lot24": run_lot24,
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
