#!/usr/bin/env python3
"""Host pty tests for /bin/sh interactive line editing, history and completion.

Run: python3 tests/host/sh_line_test.py build/sh_host
SPDX-License-Identifier: MIT
"""
import os
import pty
import select
import shutil
import stat
import subprocess
import sys
import tempfile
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


def clean(out):
    """Render terminal bytes the way a screen does (backspace, overwrite,
    newline) so assertions see the line the user actually obtains."""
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
    return "\n".join(lines).encode("latin1")


def run_pty(inp, cwd, home, path, timeout=8):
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
    return clean(out)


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


def main():
    test_completion()
    test_history_and_bang()
    test_alias_and_shell_features()
    test_tilde_user_cd()
    print("sh line tests: %d passed, %d failed" % (PASS, FAIL))
    return 0 if FAIL == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
