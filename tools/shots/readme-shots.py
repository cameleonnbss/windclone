#!/usr/bin/env python3
"""Real QEMU captures for the README of the current WindClone version.

Boots the ISO on a fresh 64 MiB disk, drives the desktop with real PS/2 mouse
and keyboard input (the same monitor/QMP path as tools/qemu/qemu-desktop.py)
and writes versioned PNGs into docs/screenshots/:

  desktop-<ver>.png            desktop, icons and taskbar
  start-menu-<ver>.png         Start menu, pinned apps
  explorer-<ver>.png           Explorer
  browser-github-<ver>.png     github.com/cameleonnbss/windclone loaded
  browser-wikipedia-<ver>.png  fr.wikipedia.org/wiki/Windows_11 loaded
  wincraft-<ver>.png           WinCraft, Solo world in game
  doom-<ver>.png               DOOM (Freedoom), E1M1 in game
  win32-exe-<ver>.png          real Windows .exe window (TinyNotebook.exe)
  unix-terminal-<ver>.png      POSIX sh in the terminal (uname, os-release, ls, df)

Usage: python3 tools/shots/readme-shots.py [a|b|c|d|e|all] [iso]
       a = desktop, start menu, explorer
       b = browser (GitHub, Wikipedia)
       c = WinCraft
       d = DOOM
       e = Windows .exe window (TinyNotebook.exe), Unix sh terminal

Set QEMU_DATA_DIR when QEMU's firmware files are outside /usr/share/qemu.
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "docs", "screenshots")


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


qd = load("qd", os.path.join(ROOT, "tools/qemu/qemu-desktop.py"))
at = load("at", os.path.join(ROOT, "tools/tests/apps-test.py"))


def version():
    path = os.path.join(ROOT, "src", "kernel", "include", "version.h")
    with open(path, "r", encoding="utf-8") as fh:
        m = re.search(r'#define\s+WC_VERSION\s+"([^"]+)"', fh.read())
    if not m:
        raise SystemExit("WC_VERSION missing from %s" % path)
    return m.group(1)


VER = version()


def run_boot(iso, tag, actions, disk_mb=64):
    log = "/tmp/wc-readme-%s.log" % tag
    mon = "/tmp/wc-readme-%s-mon" % tag
    qmp = "/tmp/wc-readme-%s-qmp" % tag
    disk = "/tmp/wc-readme-%s.img" % tag
    out = "/tmp/wc-readme-%s-qemu.out" % tag
    for f in (log, mon, qmp):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    with open(disk, "wb") as fh:
        fh.truncate(disk_mb * 1024 * 1024)
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk, "-m", "1536",
           "-display", "none", "-no-reboot", "-accel", "tcg,thread=multi",
           "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
           "-device", "sb16",
           "-serial", "file:%s" % log,
           "-monitor", "unix:%s,server,nowait" % mon,
           "-qmp", "unix:%s,server,nowait" % qmp]
    qdd = os.environ.get("QEMU_DATA_DIR", "")
    if qdd:
        cmd[1:1] = ["-L", qdd]
    qout = open(out, "wb")
    proc = subprocess.Popen(cmd, stdout=qout, stderr=subprocess.STDOUT)
    qd.LOG = log
    try:
        at.wait_serial(log, r"gfx: desktop composited (\d+)x(\d+)", 180)
        txt = at.read_log(log)
        m = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
        W, H = int(m.group(1)), int(m.group(2))
        mon = qd.Monitor(mon, log)
        mon.qmp = qd.Qmp(qmp)
        if "wm: oobe activated" in txt and "wm: oobe complete" not in txt:
            mon.key("ret")
            at.wait_serial(log, r"wm: oobe complete", 40)
            time.sleep(2.0)
        txt = at.read_log(log)
        if "wm: login ready" in txt and "wm: login session" not in txt:
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            mon.click(lx + 455, ly + 175)
            at.wait_serial(log, r"wm: login layout qwerty", 30)
            mon.key("ret")
            at.wait_serial(log, r"wm: login session", 30)
            time.sleep(1.5)
        elif "wm: login ready" in txt and "wm: unlocked" not in txt:
            mon.key("ret")
            at.wait_serial(log, r"wm: unlocked|wm: login session", 20)
            time.sleep(1.5)
        qd.LOG = log
        time.sleep(1.5)

        def shot(name):
            path = os.path.join(OUT, "%s-%s.png" % (name, VER))
            qd._shot_png(mon, path)
            try:
                os.remove(path + ".ppm")
            except OSError:
                pass
            print("SHOT", os.path.relpath(path, ROOT), os.path.getsize(path), flush=True)

        def wait(pat, timeout=30, after=None):
            return at.wait_serial(log, pat, timeout, after=after or 0)

        def wait_quiet(pat, timeout=15, after=None):
            try:
                return wait(pat, timeout, after=after)
            except SystemExit:
                print("note: marker not seen:", pat, flush=True)
                return None

        def run_dialog(cmd, marker, timeout=40):
            mark = len(at.read_log(log))
            mon.qmp.chord("meta_l-r")
            wait(r"wm: run dialog opened", 15, after=mark)
            mon.type_text(cmd + "\n")
            wait(r"wm: run '" + re.escape(cmd) + r"'", 15, after=mark)
            if marker:
                wait(marker, timeout, after=mark)
            time.sleep(1.2)

        def close_default_windows():
            for _ in range(2):
                mark = len(at.read_log(log))
                mon.key("alt-f4")
                wait(r"wm: window closing '", 10, after=mark)
                time.sleep(0.8)

        actions(W, H, mon, log, shot, wait, wait_quiet, run_dialog,
                close_default_windows)
        print("BOOT", tag, "OK", flush=True)
    finally:
        try:
            mon.close()
            if mon.qmp is not None:
                mon.qmp.close()
        except Exception:
            pass
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        qout.close()


def close_one(m, log, wait):
    mark = len(at.read_log(log))
    m.key("alt-f4")
    wait(r"wm: window closing '", 10, after=mark)
    time.sleep(0.8)


def session_a(W, H, m, log, shot, wait, wait_quiet, run_dialog, close_default_windows):
    close_default_windows()
    shot("desktop")
    mark = len(at.read_log(log))
    m.click(*qd.start_button())
    wait(r"wm: start menu opened", 15, after=mark)
    time.sleep(0.8)
    shot("start-menu")
    m.key("esc")
    time.sleep(0.5)

    run_dialog("explorer", r"wm: explorer status", 40)
    time.sleep(1.0)
    shot("explorer")


def open_browser(W, H, m, log, wait, run_dialog):
    run_dialog("browser", r"wm: program window opened 'browser' pid (\d+)", 60)
    time.sleep(2.0)


def browser_nav(m, log, wait, url, name, timeout=200):
    mark = len(at.read_log(log))
    m.key("ctrl-l")
    time.sleep(0.5)
    m.type_text(url + "\n")
    wait(r"browser: navigate " + re.escape(url), 40, after=mark)
    wait(r"browser: (rendered|gfx|title |status url=)", timeout, after=mark)
    try:
        wait(r"browser: status url=" + re.escape(url) + r" code=\d+", 30, after=mark)
    except SystemExit:
        pass
    wait(r"browser: title ", timeout, after=mark)
    time.sleep(4.0)
    return mark


def session_b(W, H, m, log, shot, wait, wait_quiet, run_dialog, close_default_windows):
    close_default_windows()
    open_browser(W, H, m, log, wait, run_dialog)
    m.double_click(450, 120)                # focus the browser window
    time.sleep(1.0)
    browser_nav(m, log, wait, "https://github.com/cameleonnbss/windclone",
                "browser-github")
    shot("browser-github")
    browser_nav(m, log, wait, "https://fr.wikipedia.org/wiki/Windows_11",
                "browser-wikipedia", 180)
    # The Wikipedia sidebar takes the first screen: scroll to the article.
    mark = len(at.read_log(log))
    for _ in range(22):
        m.wheel(1)
        time.sleep(0.08)
    wait_quiet(r"browser: wheel delta=\d+ down scroll=[1-9]", 15, after=mark)
    time.sleep(2.0)
    shot("browser-wikipedia")


def session_c(W, H, m, log, shot, wait, wait_quiet, run_dialog, close_default_windows):
    close_default_windows()
    run_dialog("wincraft", r"wm: wincraft opened via shell", 30)
    wait(r"wincraft: title ready", 30)
    time.sleep(2.0)
    m.click(512, 333)                       # Solo
    wait(r"wincraft: world created seed=\d+", 30)
    # Pick the known dense-tree seed 2024 so the capture does not depend on
    # the random world drawn at boot (trees, water, several biomes).
    mark = len(at.read_log(log))
    m.type_text("/seed 2024\n")
    wait(r"wincraft: cheat seed set 2024\b", 25, after=mark)
    wait(r"wincraft: world created seed=2024\b", 25, after=mark)
    time.sleep(8.0)
    # Look slightly around so the capture shows the terrain, HUD and hotbar
    # without walking into the first slope.
    for _ in range(5):
        m.move_rel(10, 0)
        time.sleep(0.12)
    time.sleep(1.5)
    shot("wincraft")


def session_d(W, H, m, log, shot, wait, wait_quiet, run_dialog, close_default_windows):
    close_default_windows()
    run_dialog("doom", r"wm: doom opened via shell", 30)
    wait(r"doom: started \(doomgeneric, Freedoom phase 1\)", 40)
    wait(r"doom: frames 60", 30)
    time.sleep(3.0)
    pos = len(at.read_log(log))
    for i in range(8):
        m.key("ret")
        time.sleep(1.3)
        if re.search(r"doom: level 1 1\b", at.read_log(log)[pos:]):
            break
    wait(r"doom: level 1 1\b", 20, after=pos)
    time.sleep(2.0)
    # Walk forward, turn right and fire once so the capture shows a real game.
    m.qmp.key_event("up", True)
    time.sleep(2.0)
    m.qmp.key_event("up", False)
    m.qmp.key_event("right", True)
    time.sleep(0.8)
    m.qmp.key_event("right", False)
    m.qmp.chord("ctrl")
    time.sleep(0.5)
    m.qmp.chord("ctrl")
    time.sleep(1.0)
    shot("doom")


def session_e(W, H, m, log, shot, wait, wait_quiet, run_dialog, close_default_windows):
    close_default_windows()
    run_dialog("cmd", r"shell: running 'cmd' from the prompt", 20)
    time.sleep(1.0)

    # Unix side: POSIX sh in the terminal, output kept on screen.
    mark = len(at.read_log(log))
    qd._ui_term_type(m, W, H,
                     'sh -c "uname -a; cat /etc/os-release; ls /; id; df -h"\n')
    wait(r"shell: sh exited with 0", 30, after=mark)
    time.sleep(1.5)
    shot("unix-terminal")

    # Real Windows PE32+ program from the same prompt: TinyNotebook.exe
    # (free software, MIT) creates its own Win32 window through WIN32.DLL.
    mark = len(at.read_log(log))
    qd._ui_term_type(m, W, H, "perun /apps/TinyNotebook.exe\n")
    wait(r"win32: CreateWindow\w* hwnd 0x[0-9a-f]+ .*title 'Tiny Notebook'", 40, after=mark)
    time.sleep(1.5)
    m.double_click(400, 96)              # maximise the .exe window
    time.sleep(1.0)
    m.click(512, 300)                    # focus its edit area
    time.sleep(0.4)
    m.type_text("Hello WindClone\n")
    wait_quiet(r"win32: EDIT insert", 15, after=mark)
    time.sleep(1.0)
    shot("win32-exe")


SESSIONS = {
    "a": ("a", session_a),
    "b": ("b", session_b),
    "c": ("c", session_c),
    "d": ("d", session_d),
    "e": ("e", session_e),
}


if __name__ == "__main__":
    which = sys.argv[1] if len(sys.argv) > 1 else "all"
    iso = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "windclone.iso")
    os.makedirs(OUT, exist_ok=True)
    names = list(SESSIONS) if which == "all" else [which]
    for name in names:
        tag, fn = SESSIONS[name]
        print("== session", tag, "version", VER, flush=True)
        run_boot(iso, tag, fn)
    print("README SHOTS DONE", VER, flush=True)
