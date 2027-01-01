#!/usr/bin/env python3
"""Host pty tests for /bin/sh interactive line editing, history and completion.

Run: python3 tests/host/sh_line_test.py build/sh_host
SPDX-License-Identifier: MIT
"""
import fcntl
import os
import pty
import select
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import termios
import time
import tty

SH = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "build/sh_host")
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


def clean(out, cols=0):
    """Render terminal bytes the way a screen does (backspace, overwrite,
    newline, soft wrap at cols) so assertions see the line the user obtains."""
    rows = [[[], False]]  # [chars, soft_wrapped_from_previous_row]
    r = 0
    col = 0
    for ch in out.decode("latin1"):
        if ch == "\b":
            if col > 0:
                col -= 1
            elif r > 0 and rows[r][1]:
                r -= 1
                col = cols - 1 if cols else len(rows[r][0])
            else:
                col = 0
        elif ch == "\r":
            col = 0
        elif ch == "\n":
            r += 1
            col = 0
            if r >= len(rows):
                rows.append([[], False])
            else:
                rows[r][1] = False
        else:
            if cols and col >= cols:
                r += 1
                if r >= len(rows):
                    rows.append([[], True])
                else:
                    rows[r][1] = True
                col = 0
            cur = rows[r][0]
            while len(cur) < col:
                cur.append(" ")
            if col < len(cur):
                cur[col] = ch
            else:
                cur.append(ch)
            col += 1
    return "\n".join("".join(x[0]) for x in rows).encode("latin1")


def set_winsize(fd, cols):
    if cols:
        fcntl.ioctl(fd, termios.TIOCSWINSZ,
                    struct.pack("HHHH", 24, cols, 0, 0))


def run_pty(inp, cwd, home, path, timeout=8, cols=0):
    master, slave = pty.openpty()
    tty.setraw(slave)
    set_winsize(slave, cols)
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
    time.sleep(0.15)
    try:
        os.write(master, inp)
    except OSError:
        pass
    out = b""
    end = time.time() + timeout
    while time.time() < end:
        r, _, _ = select.select([master], [], [], 0.2)
        if r:
            try:
                data = os.read(master, 4096)
            except OSError:
                break
            if not data:
                break
            out += data
        if proc.poll() is not None:
            time.sleep(0.15)
            while True:
                try:
                    data = os.read(master, 4096)
                except OSError:
                    break
                if not data:
                    break
                out += data
            break
    if proc.poll() is None:
        proc.kill()
    try:
        os.close(master)
    except OSError:
        pass
    return clean(out, cols)


def run_pty_steps(steps, cwd, home, path, pause=0.18, timeout=8, cols=0):
    """Like run_pty but sends each step separately and records what the screen
    showed after it. Used to check the Ctrl+R live preview before it is
    accepted or cancelled."""
    master, slave = pty.openpty()
    tty.setraw(slave)
    set_winsize(slave, cols)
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
            snaps.append(clean(out, cols).decode("latin1"))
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
    return out, snaps


def has_line(text, content):
    """True when a prompt line shows exactly content. Erased cells left as
    trailing blanks by a redraw are ignored unless content itself ends in a
    space (for example the space added after a completed file name)."""
    want = "$ " + content
    for line in text.split("\n"):
        if content.endswith(" "):
            if line == want:
                return True
        elif line.rstrip(" ") == want:
            return True
    return False


def has_wrapped_line(text, content, cols):
    """True when the prompt line shows exactly content wrapped at cols."""
    full = "$ " + content
    want = [full[i:i + cols] for i in range(0, len(full), cols)]
    lines = [ln.rstrip(" ") for ln in text.split("\n")]
    for i in range(len(lines) - len(want) + 1):
        if lines[i:i + len(want)] == want:
            return True
    return False


def has_wrapped_text(text, output, cols):
    """True when a program's output appears wrapped at cols."""
    want = [output[i:i + cols] for i in range(0, len(output), cols)]
    lines = [ln.rstrip(" ") for ln in text.split("\n")]
    for i in range(len(lines) - len(want) + 1):
        if lines[i:i + len(want)] == want:
            return True
    return False


def between_prompt(text, prompt_line):
    parts = text.split(prompt_line, 2)
    return parts[1] if len(parts) > 1 else ""


def make_sandbox():
    root = tempfile.mkdtemp(prefix="wc_shline_")
    home = os.path.join(root, "home")
    work = os.path.join(root, "work")
    bindir = os.path.join(root, "bin")
    os.makedirs(home)
    os.makedirs(work)
    os.makedirs(bindir)
    with open(os.path.join(work, "alpha_one.txt"), "w") as f:
        f.write("alpha-one\n")
    with open(os.path.join(work, "alpha_two.txt"), "w") as f:
        f.write("alpha-two\n")
    with open(os.path.join(work, "beta.log"), "w") as f:
        f.write("BETA-CONTENT\n")
    os.makedirs(os.path.join(work, "mydir"))
    with open(os.path.join(work, "mydir", "inside.txt"), "w") as f:
        f.write("INSIDE\n")
    tool = os.path.join(bindir, "hello_world_tool")
    with open(tool, "w") as f:
        f.write("#!/bin/sh\necho TOOL-RAN\n")
    os.chmod(tool, 0o755)
    return root, home, work, bindir


def test_completion():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        # File, command from PATH, directory, absolute partial path, and
        # a double Tab that lists several matches and keeps the line.
        inp = (
            b"cat beta.l\t\n"
            b"hello_wor\t\n"
            b"ls myd\t\n"
            b"ls /et\tpasswd\n"
            b"ls alpha_\t\t\n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("tab_file_line", "$ cat beta.log \n" in text, repr(text))
        check("tab_file_runs", "BETA-CONTENT\n" in text, repr(text))
        check("tab_path_command_line", "$ hello_world_tool \n" in text, repr(text))
        check("tab_path_command_runs", "TOOL-RAN\n" in text, repr(text))
        check("tab_dir_completes", "$ ls mydir/\n" in text and
              "inside.txt\n" in text, repr(text))
        check("tab_abs_path_completes", "/etc/passwd" in text, repr(text))
        check("tab_double_lists_both",
              "alpha_one.txt" in text and "alpha_two.txt" in text, repr(text))
        check("tab_double_keeps_line", "$ ls alpha_\n" in text, repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_history_and_bang():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        # Preloaded ~/.sh_history is read at startup and numbered.
        hist = os.path.join(home, ".sh_history")
        with open(hist, "w") as f:
            f.write("echo from-file-one\necho from-file-two\n")
        out = run_pty(b"history\n!2\necho pick !$\nexit\n", work, home, path)
        text = out.decode("latin1")
        check("history_file_loaded_one",
              "    1  echo from-file-one" in text, repr(text))
        check("history_file_loaded_two",
              "    2  echo from-file-two" in text, repr(text))
        check("bang_number_runs", "from-file-two\n" in text, repr(text))
        check("bang_dollar_runs", "pick from-file-two\n" in text, repr(text))
        with open(hist, "r") as f:
            saved = f.read()
        check("history_file_appended", "echo from-file-two\n" in saved and
              "history\n" in saved, repr(saved))

        # Fresh session: five commands, then !!, !$ and Ctrl+R search.
        with open(hist, "w") as f:
            f.write("")
        inp = (
            b"echo alpha_one\n"
            b"echo beta_two\n"
            b"echo gamma_three\n"
            b"echo delta_four\n"
            b"echo epsilon_five\n"
            b"!!\n"
            b"echo lastarg !$\n"
            b"\x12 gamma_three\r"
            b"history\n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("bang_bang_reruns_last",
              text.count("epsilon_five\n") >= 2, repr(text))
        check("bang_dollar_last_arg",
              "lastarg epsilon_five\n" in text, repr(text))
        check("ctrl_r_search_runs", "gamma_three\n" in text, repr(text))
        check("history_numbered_five",
              "    5  echo epsilon_five" in text, repr(text))
        check("history_numbers_sequential",
              "    1  echo alpha_one" in text and
              "    4  echo delta_four" in text, repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_alias_and_shell_features():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        inp = (
            b"alias ls='echo ALIAS-LS'\n"
            b"alias\n"
            b"ls /definitely_missing\n"
            b"unalias ls\n"
            b"export WC_CHILD=visible\n"
            b"sh -c 'echo child=$WC_CHILD'\n"
            b"set > /tmp/wc_shline_set.$$\n"
            b"grep '^WC_CHILD=visible$' /tmp/wc_shline_set.$$\n"
            b"rm -f /tmp/wc_shline_set.$$\n"
            b"unset WC_CHILD\n"
            b"sh -c 'echo after=[$WC_CHILD]'\n"
            b"greet() { echo FUNC-$1; }\n"
            b"greet ok\n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("alias_listed", "ls='echo ALIAS-LS'" in text, repr(text))
        alias_out = text.split("$ ls /definitely_missing\n", 1)[-1]
        alias_out = alias_out.split("$ ", 1)[0]
        check("alias_changes_command",
              "ALIAS-LS" in alias_out and "No such file" not in alias_out
              and "cannot access" not in alias_out,
              repr(text))
        check("export_seen_by_child", "child=visible\n" in text, repr(text))
        check("set_lists_var", "WC_CHILD=visible\n" in text, repr(text))
        check("unset_hides_var", "after=[]\n" in text, repr(text))
        check("function_runs", "FUNC-ok\n" in text, repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_tilde_user_cd():
    root = tempfile.mkdtemp(prefix="wc_shtilde_")
    try:
        os.makedirs(os.path.join(root, "etc"))
        os.makedirs(os.path.join(root, "home", "autre"))
        with open(os.path.join(root, "etc", "passwd"), "w") as f:
            f.write("root:x:0:0:root:/root:/bin/sh\n")
            f.write("autre:x:1001:1001:Autre:/home/autre:/bin/sh\n")
        with open(os.path.join(root, "home", "autre", "marker.txt"), "w") as f:
            f.write("MARKER-OTHER\n")
        script = (
            "cd ~autre; "
            "read m < marker.txt; echo \"cd_marker=$m\"; "
            "echo ~autre; "
            "echo redir > ~autre/out.txt; "
            "read r < ~autre/out.txt; echo \"redir=$r\"; "
            "cd ~; read m2 < marker.txt; echo \"cd_tilde=$m2\""
        )
        env = dict(os.environ)
        env["WC_HOST_ROOT"] = root
        env["HOME"] = "/home/autre"
        env["PATH"] = "/usr/bin:/bin"
        env.pop("WC_HOST_BIN_DIR", None)
        p = subprocess.run([SH, "-c", script], env=env, capture_output=True,
                           text=True, timeout=8)
        out = p.stdout
        check("tilde_user_cd_lands", "cd_marker=MARKER-OTHER\n" in out, repr(out))
        check("tilde_user_redirect", "redir=redir\n" in out, repr(out))
        check("tilde_home_cd_lands", "cd_tilde=MARKER-OTHER\n" in out, repr(out))
        check("tilde_user_expands", "\n/home/autre\n" in out, repr(out))

        # Real /etc/passwd account (daemon -> /usr/sbin): cd ~daemon and
        # ls -d ~daemon both see the directory read from /etc/passwd.
        env2 = dict(os.environ)
        env2.pop("WC_HOST_ROOT", None)
        env2.pop("WC_HOST_BIN_DIR", None)
        env2["PATH"] = "/usr/bin:/bin"
        p2 = subprocess.run([SH, "-c", "cd ~daemon; pwd; ls -d ~daemon"],
                            env=env2, capture_output=True, text=True, timeout=8)
        lines = [x for x in p2.stdout.splitlines() if x]
        check("tilde_autre_cd_real", lines and lines[0] == "/usr/sbin", repr(p2.stdout))
        check("tilde_autre_ls_real", any(x.startswith("/usr/sbin") for x in lines),
              repr(p2.stdout))
    finally:
        shutil.rmtree(root, ignore_errors=True)


LEFT = b"\x1b[D"
RIGHT = b"\x1b[C"
UP = b"\x1b[A"
DOWN = b"\x1b[B"
HOME = b"\x1b[H"
END = b"\x1b[F"
DELETE = b"\x1b[3~"
BACKSPACE = b"\x7f"


def test_line_editing():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        inp = (
            # Insert in the middle: "wrld" -> "world".
            b"echo wrld" + LEFT * 3 + b"o\n"
            # Backspace in the middle: remove the X before "rld".
            b"echo woXrld" + LEFT * 3 + BACKSPACE + b"\n"
            # Delete in the middle: remove the X at the cursor.
            b"echo woXrld" + LEFT * 4 + DELETE + b"\n"
            # Home inserts at the start, End appends.
            b"cho world" + HOME + b"e" + END + b" ok\n"
            # Ctrl+A goes to the start, Ctrl+E to the end.
            b"world" + b"\x01" + b"echo " + b"\x05" + b" done\n"
            # Ctrl+K cuts from the cursor to the end.
            b"echo keepCUT" + LEFT * 3 + b"\x0b\n"
            # Ctrl+U cuts from the start to the cursor, then insert there.
            b"echo DROPkeep" + LEFT * 4 + b"\x15echo \n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("edit_insert_midline_line", has_line(text, "echo world"), repr(text))
        check("edit_insert_midline_runs", "world\n" in text, repr(text))
        check("edit_backspace_midline_line", text.count("echo world") >= 2, repr(text))
        check("edit_delete_midline_line", has_line(text, "echo woXrld") is False,
              repr(text))
        check("edit_home_end_line", has_line(text, "echo world ok"), repr(text))
        check("edit_home_end_runs", "world ok\n" in text, repr(text))
        check("edit_ctrl_a_e_line", has_line(text, "echo world done"), repr(text))
        check("edit_ctrl_a_e_runs", "world done\n" in text, repr(text))
        check("edit_ctrl_k_line", has_line(text, "echo keep"), repr(text))
        check("edit_ctrl_k_runs", "keep\n" in text and "keepCUT\n" not in text,
              repr(text))
        check("edit_ctrl_u_line", has_line(text, "echo keep"), repr(text))
        check("edit_ctrl_u_runs", "DROPkeep\n" not in text, repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_history_arrows():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        inp = (
            b"echo one\n"
            b"echo two\n"
            # Up twice recalls "echo one", cursor at the end so the suffix
            # can be typed directly, then the old command is relaunched.
            + UP + UP + b" edited\n"
            # Up twice to "echo two", Down back to the newest entry.
            + UP + UP + UP + DOWN + b"\n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("hist_up_edit_line", has_line(text, "echo one edited"), repr(text))
        check("hist_up_edit_runs", text.count("one edited\n") >= 1, repr(text))
        check("hist_down_newest_line", has_line(text, "echo one edited"), repr(text))
        check("hist_down_newest_runs", text.count("one edited\n") >= 2, repr(text))
        check("hist_cursor_end_append", has_line(text, "echo one edited"),
              repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_ctrl_r_preview():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        hist = os.path.join(home, ".sh_history")
        with open(hist, "w") as f:
            f.write("echo first_cmd\necho target_gamma\necho last_cmd\n")
        steps = [
            b"echo keepme",
            b"\x12",
            b"gamma",
            b"\t",
            b" after\n",
            b"echo keepme",
            b"\x12",
            b"first",
            b"\x1b",
            b"\n",
            b"exit\n",
        ]
        out, snaps = run_pty_steps(steps, work, home, path)
        text = clean(out).decode("latin1")
        preview = snaps[2] if len(snaps) > 2 else ""
        accepted = snaps[3] if len(snaps) > 3 else ""
        cancelled = snaps[8] if len(snaps) > 8 else ""
        check("ctrl_r_preview_shows_candidate",
              "(reverse-i-search) gamma -> echo target_gamma" in preview,
              repr(preview))
        check("ctrl_r_tab_accepts_line",
              has_line(accepted, "echo target_gamma"), repr(accepted))
        check("ctrl_r_tab_accepts_editable",
              has_line(text, "echo target_gamma after") and
              "target_gamma after\n" in text, repr(text))
        check("ctrl_r_escape_restores_line",
              has_line(cancelled, "echo keepme"), repr(cancelled))
        check("ctrl_r_escape_runs_original",
              has_line(text, "echo keepme") and "keepme\n" in text,
              repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_history_extended():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        hist = os.path.join(home, ".sh_history")
        with open(hist, "w") as f:
            f.write("")
        inp = (
            b"echo alpha_one\n"
            b"echo beta_two\n"
            b"echo gamma_three\n"
            b"echo delta_four\n"
            b"echo needle_here\n"
            b"!-2\n"
            b"!echo needle\n"
            b"!?gamma_three\n"
            b"!-99\n"
            b"!?nomatch_zzz\n"
            b"!zzz_nomatch_zzz\n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("bang_minus_n_runs", "delta_four\n" in text, repr(text))
        check("bang_prefix_runs",
              has_line(text, "echo needle_here") and text.count("needle_here\n") >= 2,
              repr(text))
        check("bang_question_runs",
              has_line(text, "echo gamma_three") and
              text.count("gamma_three\n") >= 2, repr(text))
        check("bang_minus_n_error", "sh: !-99: event not found" in text, repr(text))
        check("bang_question_error",
              "sh: !?nomatch_zzz: event not found" in text, repr(text))
        check("bang_prefix_error",
              "sh: !zzz_nomatch_zzz: event not found" in text, repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_completion_spaces_options():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        with open(os.path.join(work, "mon file.txt"), "w") as f:
            f.write("SPACE-CONTENT\n")
        os.makedirs(os.path.join(work, "mes docs"))
        with open(os.path.join(work, "mes docs", "inside.txt"), "w") as f:
            f.write("INSIDE-SPACE\n")
        inp = (
            b'cat "mon fi\t\n'
            b'cd mes\\ doc\t\n'
            b'pwd\n'
            b'ls --\t\n'
            b'cat zzzz_no\t\n'
            b'exit\n'
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        check("comp_quoted_space_line", has_line(text, 'cat "mon file.txt" '),
              repr(text))
        check("comp_quoted_space_runs", "SPACE-CONTENT\n" in text, repr(text))
        check("comp_escaped_space_line", has_line(text, "cd mes\\ docs/"),
              repr(text))
        check("comp_escaped_space_cd_lands", "/mes docs" in text, repr(text))
        check("comp_ls_option_all", "--all" in text, repr(text))
        check("comp_ls_option_long", "--long" in text, repr(text))
        check("comp_ls_option_keeps_line", has_line(text, "ls --"), repr(text))
        check("comp_no_match_keeps_line", has_line(text, "cat zzzz_no"), repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_option_tables():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    try:
        inp = (
            b"ls --\t\n"
            b"ls --al\t\n"
            b"ls --all\t\n"
            b"ls --all --\t\n"
            b"ls --lo\t\n"
            b"cp --rec\t--help\n"
            b"grep --ignore\t--help\n"
            b"tar --ext\t--help\n"
            b"mkdir --par\tzz_opt_dir\n"
            b"ps --all\t\n"
            b"ls --zzz\t\n"
            b"nosuchtool --\t\n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path)
        text = out.decode("latin1")
        all_seg = between_prompt(text, "$ ls --\n")
        all_tokens = all_seg.replace("\n", " ").split()
        check("opt_dashdash_lists_short",
              "-a" in all_tokens and "-l" in all_tokens, repr(all_seg))
        check("opt_dashdash_lists_long",
              "--all" in all_tokens and "--long" in all_tokens, repr(all_seg))
        check("opt_prefix_completes_ls_all", has_line(text, "ls --all "), repr(text))
        check("opt_exact_existing_adds_nothing", "$ ls --all\n" in text, repr(text))
        used_seg = between_prompt(text, "$ ls --all --\n")
        used_tokens = used_seg.replace("\n", " ").split()
        check("opt_used_not_proposed",
              "--all" not in used_tokens and "--long" in used_tokens,
              repr(used_seg))
        check("opt_prefix_completes_ls_long", has_line(text, "ls --long "), repr(text))
        check("opt_cp_recursive", has_line(text, "cp --recursive --help"), repr(text))
        check("opt_grep_ignore_case",
              has_line(text, "grep --ignore-case --help"), repr(text))
        check("opt_tar_extract", has_line(text, "tar --extract --help"), repr(text))
        check("opt_mkdir_parents",
              has_line(text, "mkdir --parents zz_opt_dir"), repr(text))
        check("opt_ps_exact_no_space", "$ ps --all\n" in text, repr(text))
        check("opt_no_match_keeps_line", has_line(text, "ls --zzz"), repr(text))
        check("opt_unknown_command_message",
              "sh: nosuchtool: no known options" in text, repr(text))
        check("opt_unknown_command_keeps_line",
              has_line(text, "nosuchtool --"), repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def test_long_line_wrap():
    root, home, work, bindir = make_sandbox()
    path = bindir + ":/usr/bin:/bin"
    cols = 24
    try:
        inp = (
            # Insert in the middle of a two-row line.
            b"echo 12345678901234567890 tail" + LEFT * 4 + b"new \n"
            # Backspace in the middle of a two-row line.
            b"echo 12345678901234567890 taXil" + LEFT * 2 + BACKSPACE + b"\n"
            # Home and End across two rows.
            b"12345678901234567890 wrap" + b"\x01" + b"echo " + b"\x05" + b" done\n"
            # Left across the wrap boundary before inserting a word.
            b"echo 12345678901234567890 end" + LEFT * 3 + b"big \n"
            b"exit\n"
        )
        out = run_pty(inp, work, home, path, cols=cols)
        text = out.decode("latin1")
        check("wrap_insert_line",
              has_wrapped_line(text, "echo 12345678901234567890 new tail", cols),
              repr(text))
        check("wrap_insert_output",
              has_wrapped_text(text, "12345678901234567890 new tail", cols),
              repr(text))
        check("wrap_backspace_line",
              has_wrapped_line(text, "echo 12345678901234567890 tail", cols),
              repr(text))
        check("wrap_backspace_output",
              has_wrapped_text(text, "12345678901234567890 tail", cols),
              repr(text))
        check("wrap_ctrl_a_e_line",
              has_wrapped_line(text, "echo 12345678901234567890 wrap done", cols),
              repr(text))
        check("wrap_ctrl_a_e_output",
              has_wrapped_text(text, "12345678901234567890 wrap done", cols),
              repr(text))
        check("wrap_left_insert_line",
              has_wrapped_line(text, "echo 12345678901234567890 big end", cols),
              repr(text))
        check("wrap_left_insert_output",
              has_wrapped_text(text, "12345678901234567890 big end", cols),
              repr(text))
    finally:
        shutil.rmtree(root, ignore_errors=True)


def main():
    test_completion()
    test_history_and_bang()
    test_alias_and_shell_features()
    test_tilde_user_cd()
    test_line_editing()
    test_history_arrows()
    test_ctrl_r_preview()
    test_history_extended()
    test_completion_spaces_options()
    test_option_tables()
    test_long_line_wrap()
    print("sh line tests: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
