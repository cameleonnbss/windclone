#!/usr/bin/env python3
"""Host pty replay of the guest unixsh4 fixed keystroke scenario.

The same key sequence is sent by run_unixsh4_scenario() to the real /bin/sh
window in QEMU. This test runs it without QEMU against build/sh_host over a
real pty, compares the exact lines and real command output, then runs the
guest validator script rootfs/tmp/unixsh4.sh on the files it produced.

Run: python3 tests/host/unixsh4_test.py build/sh_host
SPDX-License-Identifier: MIT
"""
import os
import pty
import select
import shutil
import subprocess
import sys
import tempfile
import time
import tty

SH = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/sh_host")
HERE = os.path.dirname(os.path.abspath(__file__))
VALIDATOR = os.path.join(HERE, "..", "..", "rootfs", "tmp", "unixsh4.sh")
PASS = 0
FAIL = 0
LEFT = b"\x1b[D"
UP = b"\x1b[A"


def check(name, cond, detail=""):
    global PASS, FAIL
    if cond:
        PASS += 1
        print("ok   " + name)
    else:
        FAIL += 1
        print("FAIL " + name + (" :: " + detail if detail else ""))


def clean(out):
    """Screen model: backspace, overwrite, newline."""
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


def run_steps(steps, cwd, home, path, pause=0.12, timeout=8):
    master, slave = pty.openpty()
    tty.setraw(slave)
    env = dict(os.environ)
    env["HOME"] = home
    env["PATH"] = path
    env.pop("WC_HOST_ROOT", None)
    env.pop("WC_HOST_BIN_DIR", None)
    proc = subprocess.Popen(
        [SH], stdin=slave, stdout=slave, stderr=slave,
        cwd=cwd, env=env, start_new_session=True,
    )
    os.close(slave)
    out = b""
    snaps = []

    def drain(wait):
        nonlocal out
        end = time.time() + wait
        while time.time() < end:
            r, _, _ = select.select([master], [], [], 0.02)
            if not r:
                if proc.poll() is not None:
                    break
                continue
            try:
                data = os.read(master, 4096)
            except OSError:
                return
            if not data:
                return
            out += data

    try:
        time.sleep(0.15)
        for s in steps:
            try:
                os.write(master, s)
            except OSError:
                break
            drain(pause)
            snaps.append(clean(out))
        end = time.time() + timeout
        while time.time() < end and proc.poll() is None:
            drain(0.2)
        drain(0.15)
        if proc.poll() is None:
            proc.kill()
    finally:
        try:
            os.close(master)
        except OSError:
            pass
    return clean(out), snaps


def has_line(text, content):
    want = "$ " + content
    for line in text.split("\n"):
        if content.endswith(" "):
            if line == want:
                return True
        elif line.rstrip(" ") == want:
            return True
    return False


def has_output(text, content):
    return any(line == content for line in text.split("\n"))


def main():
    root = tempfile.mkdtemp(prefix="wc_unixsh4_")
    home = os.path.join(root, "home")
    work = os.path.join(root, "work")
    bindir = os.path.join(root, "bin")
    os.makedirs(home)
    os.makedirs(work)
    os.makedirs(bindir)
    path = bindir + ":/usr/bin:/bin"
    for name in ("wc_unixsh4_a", "wc_unixsh4_b", "wc_unixsh4_hist"):
        try:
            os.remove("/tmp/" + name)
        except OSError:
            pass
    try:
        # Fixed keystroke sequence shared with run_unixsh4_scenario() in
        # tools/qemu/qemu-desktop.py.
        steps = [
            b"echo alpha_one\n",
            b"echo beta_two\n",
            b"echo gamma_three\n",
            b"echo data > /tmp/wc_unixsh4_a\n",
            b"echo wrld" + LEFT * 3 + b"o\n",
            UP + b" ok\n",
            b"\x12",          # Ctrl+R
            b"beta",
            b"\t\n",          # Tab accepts, Enter runs
            b"!-2\n",
            b"cp --rec\t/tmp/wc_unixsh4_a /tmp/wc_unixsh4_b\n",
            b"cat /tmp/wc_unixsh4_b\n",
            b"history > /tmp/wc_unixsh4_hist\n",
            b"exit\n",
        ]
        text, snaps = run_steps(steps, work, home, path)
        preview = snaps[7] if len(snaps) > 7 else ""
        check("unixsh4_preview", "(reverse-i-search) beta -> echo beta_two" in preview,
              repr(preview))
        check("unixsh4_midline_line", has_line(text, "echo world"), repr(text))
        check("unixsh4_midline_output", has_output(text, "world"), repr(text))
        check("unixsh4_up_edit_line", has_line(text, "echo world ok"), repr(text))
        check("unixsh4_up_edit_output", text.split("\n").count("world ok") >= 2,
              repr(text))
        check("unixsh4_ctrl_r_line", has_line(text, "echo beta_two"), repr(text))
        check("unixsh4_ctrl_r_output", has_output(text, "beta_two"), repr(text))
        check("unixsh4_bang_minus_2_output",
              text.split("\n").count("world ok") >= 2, repr(text))
        check("unixsh4_option_line",
              has_line(text, "cp --recursive /tmp/wc_unixsh4_a /tmp/wc_unixsh4_b"),
              repr(text))
        check("unixsh4_cat_output", has_output(text, "data"), repr(text))
        p = subprocess.run([SH, os.path.abspath(VALIDATOR)], cwd="/tmp",
                           env={"HOME": home, "PATH": path},
                           capture_output=True, text=True, timeout=8)
        vout = p.stdout
        check("unixsh4_validator", p.returncode == 0 and "unixsh4: ALL OK" in vout,
              repr(vout + p.stderr))
    finally:
        for name in ("wc_unixsh4_a", "wc_unixsh4_b", "wc_unixsh4_hist"):
            try:
                os.remove("/tmp/" + name)
            except OSError:
                pass
        shutil.rmtree(root, ignore_errors=True)
    print("unixsh4 tests: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
