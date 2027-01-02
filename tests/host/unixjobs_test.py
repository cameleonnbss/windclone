#!/usr/bin/env python3
"""Host replay of the guest unixjobs scenario without QEMU.

Drives the interactive shell over a real pty: two background jobs with
[job] pid notices, jobs Running/Done/removed, a foreground job stopped with
SIGTSTP (the signal Ctrl+Z sends), bg %2 / fg %2, kill %1, wait return codes,
nohup surviving SIGHUP, and disown removing a job without killing it.  Then
runs rootfs/tmp/unixjobs.sh to verify the produced files and history.

Run: python3 tests/host/unixjobs_test.py build/sh_host
SPDX-License-Identifier: MIT
"""
import os
import pty
import re
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import tty

SH = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/sh_host")
HERE = os.path.dirname(os.path.abspath(__file__))
VALIDATOR = os.path.join(HERE, "..", "..", "rootfs", "tmp", "unixjobs.sh")
NAME = "wc_unixjobs"
TMPFILES = (
    "/tmp/" + NAME + "_fg", "/tmp/" + NAME + "_surv", "/tmp/" + NAME + "_err",
    "/tmp/" + NAME + "_hist", "/tmp/" + NAME + "_jobs1",
    "/tmp/" + NAME + "_jobs_after_done", "/tmp/" + NAME + "_jobs_stopped",
    "/tmp/" + NAME + "_jobs_bg", "/tmp/" + NAME + "_jobs_empty",
    "/tmp/" + NAME + "_jobs_disown", "/tmp/" + NAME + "_nhlog",
)
PASS = 0
FAIL = 0


def check(name, cond, detail=""):
    global PASS, FAIL
    if cond:
        PASS += 1
        print("ok   " + name)
    else:
        FAIL += 1
        print("FAIL " + name + (" :: " + detail if detail else ""))


def clean(out):
    lines = []
    cur = []
    col = 0
    for ch in out.decode("latin1"):
        if ch == "\b":
            if col > 0:
                col -= 1
        elif ch == "\r":
            col = 0
        elif ch == "\n":
            lines.append("".join(cur))
            cur = []
            col = 0
        else:
            while len(cur) < col:
                cur.append(" ")
            if col < len(cur):
                cur[col] = ch
            else:
                cur.append(ch)
            col += 1
    lines.append("".join(cur))
    return "\n".join(lines)


class Shell:
    def __init__(self, cwd, home, path):
        self.master, slave = pty.openpty()
        tty.setraw(slave)
        env = dict(os.environ)
        env["HOME"] = home
        env["PATH"] = path
        env.pop("WC_HOST_ROOT", None)
        env.pop("WC_HOST_BIN_DIR", None)
        self.proc = subprocess.Popen(
            [SH], stdin=slave, stdout=slave, stderr=slave,
            cwd=cwd, env=env, start_new_session=True,
        )
        os.close(slave)
        self.out = b""

    def drain(self, wait):
        end = time.time() + wait
        while time.time() < end:
            r, _, _ = select.select([self.master], [], [], 0.02)
            if not r:
                if self.proc.poll() is not None:
                    break
                continue
            try:
                data = os.read(self.master, 4096)
            except OSError:
                return
            if not data:
                return
            self.out += data

    def send(self, text, wait=0.2):
        os.write(self.master, text.encode())
        self.drain(wait)

    def text(self):
        return clean(self.out)

    def wait_for(self, pattern, timeout=5):
        end = time.time() + timeout
        while time.time() < end:
            self.drain(0.1)
            if re.search(pattern, self.text()):
                return True
        return False

    def close(self):
        if self.proc.poll() is None:
            self.proc.kill()
        try:
            os.close(self.master)
        except OSError:
            pass


def find_child(shpid, needle, timeout=3):
    end = time.time() + timeout
    while time.time() < end:
        path = "/proc/%d/task/%d/children" % (shpid, shpid)
        try:
            with open(path) as f:
                ids = [int(x) for x in f.read().split()]
        except OSError:
            ids = []
        for pid in ids:
            try:
                with open("/proc/%d/cmdline" % pid, "rb") as f:
                    cmd = f.read().replace(b"\0", b" ").decode("latin1")
            except OSError:
                continue
            if needle in cmd:
                return pid
        time.sleep(0.05)
    return 0


def main():
    root = tempfile.mkdtemp(prefix="wc_unixjobs_host_")
    home = os.path.join(root, "home")
    work = os.path.join(root, "work")
    bindir = os.path.join(root, "bin")
    os.makedirs(home)
    os.makedirs(work)
    os.makedirs(bindir)
    path = bindir + ":/usr/bin:/bin"
    for p in TMPFILES:
        try:
            os.remove(p)
        except OSError:
            pass
    sh = Shell(work, home, path)
    try:
        time.sleep(0.15)
        sh.drain(0.2)

        sh.send("sleep 30 &\n")
        check("unixjobs_bg1_notice", sh.wait_for(r"\[1\] \d+"), repr(sh.text()))
        sh.send("sh -c 'sleep 3; exit 7' &\n")
        check("unixjobs_bg2_notice", sh.wait_for(r"\[2\] \d+"), repr(sh.text()))

        sh.send("jobs\n")
        check("unixjobs_jobs_running1", sh.wait_for(r"\[1\] Running.*sleep 30"),
              repr(sh.text()))
        check("unixjobs_jobs_running2", sh.wait_for(r"\[2\] Running"), repr(sh.text()))
        sh.send("jobs > /tmp/%s_jobs1\n" % NAME)

        sh.send("wait %2; echo wait2=$?\n")
        check("unixjobs_wait_code7", sh.wait_for(r"wait2=7", 8), repr(sh.text()))

        sh.send("sh -c 'exit 9' &\n")
        check("unixjobs_done_job_notice", sh.wait_for(r"\[2\] \d+"), repr(sh.text()))
        sh.send("sleep 0.3\n")
        sh.drain(0.5)
        sh.send("jobs\n")
        check("unixjobs_done_once", sh.wait_for(r"\[2\] Done"), repr(sh.text()))
        sh.send("jobs > /tmp/%s_jobs_after_done\n" % NAME)

        sh.send("sh -c 'sleep 2; echo fg_done > /tmp/%s_fg; exit 5'\n" % NAME, 0.4)
        child = find_child(sh.proc.pid, NAME + "_fg")
        if child > 0:
            try:
                os.killpg(os.getpgid(child), signal.SIGTSTP)
            except OSError:
                pass
        check("unixjobs_ctrl_z_stopped", sh.wait_for(r"\[2\] Stopped", 4),
              repr(sh.text()))
        sh.send("jobs > /tmp/%s_jobs_stopped\n" % NAME)

        sh.send("bg %2\n")
        check("unixjobs_bg_resumes", sh.wait_for(r"\[2\] Running"), repr(sh.text()))
        sh.send("jobs > /tmp/%s_jobs_bg\n" % NAME)

        sh.send("fg %2; echo fg2=$?\n")
        check("unixjobs_fg_code5", sh.wait_for(r"fg2=5", 8), repr(sh.text()))

        sh.send("kill %1\n")
        sh.send("wait %1; echo kill1=$?\n")
        check("unixjobs_kill_code143", sh.wait_for(r"kill1=143", 4), repr(sh.text()))
        sh.send("fg %%1 2> /tmp/%s_err\n" % NAME)
        sh.send("jobs > /tmp/%s_jobs_empty\n" % NAME)

        sh.send("nohup sh -c 'sleep 4; echo survived > /tmp/%s_surv' "
                "> /tmp/%s_nhlog 2>&1 &\n" % (NAME, NAME))
        check("unixjobs_nohup_notice", sh.wait_for(r"\[1\] \d+"), repr(sh.text()))
        sh.send("p=$!\n")
        sh.send('kill -HUP "$p"\n')
        sh.send("disown %1\n")
        sh.send("jobs > /tmp/%s_jobs_disown\n" % NAME)
        sh.send("sleep 5\n", 0.2)
        sh.drain(5.2)
        sh.send("cat /tmp/%s_surv\n" % NAME)
        check("unixjobs_nohup_survives", sh.wait_for(r"survived", 2), repr(sh.text()))

        sh.send("history > /tmp/%s_hist\n" % NAME)
        sh.drain(0.3)
        sh.send("exit\n", 0.2)
        end = time.time() + 2
        while time.time() < end and sh.proc.poll() is None:
            sh.drain(0.1)
    finally:
        sh.close()

    ok_early = PASS
    bad_early = FAIL
    try:
        p = subprocess.run([SH, os.path.abspath(VALIDATOR)], cwd="/tmp",
                           env={"HOME": home, "PATH": path},
                           capture_output=True, text=True, timeout=10)
        check("unixjobs_validator",
              p.returncode == 0 and "unixjobs: ALL OK" in p.stdout,
              repr(p.stdout + p.stderr))
    finally:
        for pth in TMPFILES:
            try:
                os.remove(pth)
            except OSError:
                pass
        shutil.rmtree(root, ignore_errors=True)
    # Keep the early job-control checks visible in the count.
    _ = (ok_early, bad_early)
    print("unixjobs tests: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
