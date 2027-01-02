#!/usr/bin/env python3
"""Host replay of the guest unixedit scenario without QEMU.

Drives build/edit_host_bin through its full-screen TUI with scripted keys
(same TUI_* escape sequences the kernel terminal emits): movement, insertion
in the middle, Enter/Backspace line split/join, search, cut/paste, line
numbers, help, save confirmation, discard-on-exit, directory refusal and a
500-line scrolling file.

Run: python3 tests/host/unixedit_test.py build/edit_host_bin
SPDX-License-Identifier: MIT
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

EDIT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/edit_host_bin")
PASS = 0
FAIL = 0

ESC = b"\x1b"
UP = ESC + b"[A"
DOWN = ESC + b"[B"
RIGHT = ESC + b"[C"
LEFT = ESC + b"[D"
HOME = ESC + b"[H"
END = ESC + b"[F"
PGUP = ESC + b"[5~"
PGDN = ESC + b"[6~"
DEL = ESC + b"[3~"
BS = b"\x7f"
CTRL_O = b"\x0f"
CTRL_X = b"\x18"
CTRL_W = b"\x17"
CTRL_K = b"\x0b"
CTRL_U = b"\x15"
CTRL_L = b"\x0c"
CTRL_G = b"\x07"


def check(name, cond, detail=""):
    global PASS, FAIL
    if cond:
        PASS += 1
        print("ok   " + name)
    else:
        FAIL += 1
        print("FAIL " + name + (" :: " + detail if detail else ""))


def run_edit(path, keys, cols=60, lines=10, timeout=5):
    env = dict(os.environ)
    env["TUI_PLAIN"] = "1"
    env["COLUMNS"] = str(cols)
    env["LINES"] = str(lines)
    t0 = time.monotonic()
    p = subprocess.run([EDIT, path], input=keys, capture_output=True,
                       env=env, timeout=timeout)
    elapsed = time.monotonic() - t0
    out = p.stdout.decode("latin1").replace("\x0c", "")
    err = p.stderr.decode("latin1")
    return p.returncode, out, err, elapsed


def main():
    root = tempfile.mkdtemp(prefix="wc_unixedit_")
    try:
        p = os.path.join(root, "alpha_file")
        with open(p, "w") as f:
            f.write("alpha\nbeta\n")
        rc, out, err, _ = run_edit(p, b"")
        first = out.split("\n")[0] if out else ""
        check("unixedit_header_top",
              rc == 0 and first.startswith("edit  alpha_file") and "line 1/2" in first,
              repr((rc, first, err)))
        check("unixedit_shortcut_bar",
              all(s in out for s in ("^O Save", "^X Exit", "^W Find",
                                     "^K Cut", "^U Paste", "^L Num", "^G Help")),
              repr(out[-300:]))

        # Insertion in the middle, arrows/Home/End, save confirmation.
        p = os.path.join(root, "mid")
        with open(p, "w") as f:
            f.write("hello world\n")
        keys = HOME + RIGHT * 5 + b"," + CTRL_O + b"y" + CTRL_X
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read()
        check("unixedit_insert_middle", rc == 0 and body == "hello, world\n",
              repr((rc, body, err)))
        check("unixedit_save_confirm_prompt",
              "Save to mid? (y/n)" in out and "Saved mid" in out, repr(out[-400:]))

        # Ctrl+O then n must not write; Ctrl+X then n must keep original.
        p = os.path.join(root, "keep")
        with open(p, "w") as f:
            f.write("original\n")
        keys = b"CHANGED" + CTRL_O + b"n" + CTRL_X + b"n"
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read()
        check("unixedit_save_cancel",
              rc == 0 and body == "original\n" and "Cancelled" in out,
              repr((rc, body, err)))
        check("unixedit_discard_exit_prompt",
              "Save modified buffer? (y/n)" in out, repr(out[-400:]))

        # Enter splits a line; Backspace at line start joins it back.
        p = os.path.join(root, "splitjoin")
        with open(p, "w") as f:
            f.write("abc\ndef\n")
        keys = HOME + RIGHT * 2 + b"\r" + BS + CTRL_O + b"y" + CTRL_X
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read()
        check("unixedit_enter_split_backspace_join",
              rc == 0 and body == "abc\ndef\n", repr((rc, body, err)))

        # Delete and Backspace corrections.
        p = os.path.join(root, "delbs")
        with open(p, "w") as f:
            f.write("abcdef\n")
        keys = RIGHT * 3 + DEL + BS + CTRL_O + b"y" + CTRL_X
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read()
        check("unixedit_delete_backspace",
              rc == 0 and body == "abef\n", repr((rc, body, err)))

        # Search places the cursor on the match; absent word reports clearly.
        p = os.path.join(root, "search")
        with open(p, "w") as f:
            f.write("alpha\nbeta target\ngamma\n")
        keys = (CTRL_W + b"target\r" + b"FOUND" + CTRL_W + b"missing\r"
                + CTRL_O + b"y" + CTRL_X)
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read()
        check("unixedit_search_cursor_on_match",
              rc == 0 and body == "alpha\nbeta FOUNDtarget\ngamma\n",
              repr((rc, body, err)))
        check("unixedit_search_not_found_message",
              "Not found: missing" in out and "Found" in out, repr(out[-500:]))

        # PageUp/PageDown and arrows on 500 lines; edit line 25 and line 1.
        p = os.path.join(root, "big")
        with open(p, "w") as f:
            for i in range(1, 501):
                f.write("line %03d\n" % i)
        keys = (PGDN * 3 + b"P25" + PGUP * 3 + HOME + b"TOP"
                + CTRL_O + b"y" + CTRL_X)
        rc, out, err, elapsed = run_edit(p, keys, cols=60, lines=12, timeout=8)
        lines = open(p).read().splitlines()
        check("unixedit_page_scroll_500_lines",
              rc == 0 and len(lines) == 500 and
              lines[0] == "TOPline 001" and lines[24] == "P25line 025",
              repr((rc, len(lines), lines[:2], lines[24:26], err)))
        check("unixedit_500_lines_fast", elapsed < 4.0, "elapsed=%.2fs" % elapsed)

        # Ctrl+K cuts the current line, DOWN moves, Ctrl+U pastes it there.
        p = os.path.join(root, "cutpaste")
        with open(p, "w") as f:
            f.write("one\ntwo\nthree\n")
        keys = CTRL_K + DOWN + CTRL_U + CTRL_O + b"y" + CTRL_X
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read()
        check("unixedit_cut_paste",
              rc == 0 and body == "two\none\nthree\n" and
              "Line cut" in out and "Uncut" in out,
              repr((rc, body, err)))

        # Ctrl+L line numbers and Ctrl+G help screen.
        p = os.path.join(root, "nums")
        with open(p, "w") as f:
            f.write("one\ntwo\nthree\n")
        keys = CTRL_L + CTRL_G + b"x" + CTRL_X
        rc, out, err, _ = run_edit(p, keys, cols=60, lines=10)
        check("unixedit_line_numbers",
              "NUM" in out and "   1 one" in out and "Line numbers on" in out,
              repr(out[-600:]))
        check("unixedit_help_screen",
              "keyboard shortcuts" in out and "^W Search" in out and
              "Ctrl+G" not in out, repr(out[-700:]))

        # New file creation and save.
        p = os.path.join(root, "newfile")
        keys = b"first\rsecond\rthird" + CTRL_O + b"y" + CTRL_X
        rc, out, err, _ = run_edit(p, keys)
        body = open(p).read() if os.path.exists(p) else "<missing>"
        check("unixedit_new_file_three_lines",
              rc == 0 and body == "first\nsecond\nthird\n", repr((rc, body, err)))
        check("unixedit_new_file_header",
              "edit  newfile" in out and "[Modified]" in out, repr(out[:300]))

        # Directory refused with a clear message.
        d = os.path.join(root, "adir")
        os.mkdir(d)
        rc, out, err, _ = run_edit(d, b"")
        check("unixedit_directory_refused",
              rc != 0 and "Is a directory" in err, repr((rc, out, err)))

        # A save target that cannot be opened reports the error and stays.
        bad = os.path.join(root, "nodir", "file")
        keys = b"x" + CTRL_O + b"y" + CTRL_X + b"n"
        rc, out, err, _ = run_edit(bad, keys)
        check("unixedit_save_error_message",
              "Cannot write file: No such file or directory" in out and
              not os.path.exists(bad),
              repr((rc, out[-500:], err)))
    finally:
        shutil.rmtree(root, ignore_errors=True)
    print("unixedit tests: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
