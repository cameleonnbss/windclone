#!/usr/bin/env python3
"""Real QEMU screenshots for the icon audit.

Boots the ISO on fresh disks and writes into docs/screenshots/:

  icones-bureau.png              desktop: every application and game tile
  icones-menu-demarrer.png       Start menu, pinned view
  icones-menu-recherche-doom.png Start menu search result for "doom"
  icones-menu-applis.png         Start menu "Toutes les applications"
  icones-explorateur.png         Explorer: folder/file icons at 20 px
  icones-menu-recherche-pdf.png Start menu search result for "pdf"
  icones-barre-taches-1.png      taskbar with Paint, Capture, Camera, Contacts, Phone
  icones-barre-taches-2.png      taskbar with To Do, WinCraft, DOOM, Tetris, Solitaire
  icones-barre-taches-3.png      taskbar with Météo, Magnétophone, Lecteur multimédia,
                                 Visionneuse PDF, Observateur d'événements, Gestionnaire
                                 de périphériques

Usage: python3 tools/shots/icons-shots.py [all|a|b|c] [iso]
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


qd = load("qd", os.path.join(ROOT, "tools/qemu/qemu-desktop.py"))
at = load("at", os.path.join(ROOT, "tools/tests/apps-test.py"))


def run_boot(iso, out, tag, actions):
    log = "/tmp/wc-ic-%s.log" % tag
    mon = "/tmp/wc-ic-%s-mon" % tag
    qmp = "/tmp/wc-ic-%s-qmp" % tag
    disk = "/tmp/wc-ic-%s.img" % tag
    for f in (log, mon, qmp):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    qd.LOG = log
    proc, W, H, m = at.boot(iso, disk, log, mon, qmp)
    qd.LOG = log
    time.sleep(1.5)

    def shot(name):
        ppm = "/tmp/wc-ic-%s-%s.ppm" % (tag, name)
        png = os.path.join(out, name + ".png")
        m.shot(ppm)
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", ppm, png], check=True)
        os.remove(ppm)
        print("SHOT", name, os.path.getsize(png), flush=True)

    def run_app(cmd, marker):
        mark = len(at.read_log(log))
        m.qmp.chord("meta_l-r")
        at.wait_serial(log, r"wm: run dialog opened", 15, after=mark)
        m.type_text(cmd + "\n")
        at.wait_serial(log, r"wm: run '" + re.escape(cmd) + r"'", 15, after=mark)
        at.wait_serial(log, marker, 40, after=mark)
        time.sleep(1.2)

    def close_default_windows():
        # The shell starts with "À propos de WindClone" and the terminal open;
        # close both so the desktop tiles and the taskbar are unobstructed.
        for _ in range(2):
            mark = len(at.read_log(log))
            m.key("alt-f4")
            at.wait_serial(log, r"wm: window closing '", 10, after=mark)
            time.sleep(0.8)

    try:
        actions(W, H, m, log, shot, run_app, close_default_windows)
        print("BOOT", tag, "OK", flush=True)
    finally:
        at.quit(proc, mon, qmp, m)


def boot_a(W, H, m, log, shot, run_app, close_default_windows):
    close_default_windows()
    shot("icones-bureau")
    mark = len(at.read_log(log))
    m.click(*qd.start_button())
    at.wait_serial(log, r"wm: start menu opened", 15, after=mark)
    time.sleep(0.8)
    shot("icones-menu-demarrer")
    mark = len(at.read_log(log))
    m.type_text("doom")
    at.wait_serial(log, r"wm: start search doom apps=1 ", 15, after=mark)
    time.sleep(0.5)
    shot("icones-menu-recherche-doom")
    m.key("esc")
    time.sleep(0.3)
    m.key("esc")
    time.sleep(0.6)
    mark = len(at.read_log(log))
    m.click(*qd.start_button())
    at.wait_serial(log, r"wm: start menu opened", 15, after=mark)
    time.sleep(0.5)
    mark = len(at.read_log(log))
    m.type_text("pdf")
    at.wait_serial(log, r"wm: start search pdf apps=1 ", 15, after=mark)
    time.sleep(0.5)
    shot("icones-menu-recherche-pdf")
    m.key("esc")
    time.sleep(0.3)
    m.key("esc")
    time.sleep(0.6)
    mark = len(at.read_log(log))
    m.click(*qd.start_button())
    at.wait_serial(log, r"wm: start menu opened", 15, after=mark)
    time.sleep(0.6)
    qd.menu_open_all(m, W, H)
    time.sleep(0.8)
    shot("icones-menu-applis")
    m.key("esc")
    time.sleep(0.6)
    run_app("explorer", r"wm: explorer status")
    shot("icones-explorateur")
    m.key("alt-f4")
    time.sleep(1.0)
    for cmd, marker in [
        ("paint", r"wm: paint opened via shell"),
        ("snip", r"snipwin: opened via shell"),
        ("camera", r"camera: opened via shell"),
        ("contacts", r"contacts: opened via shell"),
        ("phone", r"phone: opened via shell"),
    ]:
        run_app(cmd, marker)
    time.sleep(1.0)
    shot("icones-barre-taches-1")


def boot_b(W, H, m, log, shot, run_app, close_default_windows):
    close_default_windows()
    for cmd, marker in [
        ("todo", r"todo: opened via shell"),
        ("wincraft", r"wm: wincraft opened via shell"),
        ("doom", r"wm: doom opened via shell"),
        ("tetris", r"wm: tetris opened via shell"),
        ("solitaire", r"wm: solitaire opened via shell"),
    ]:
        run_app(cmd, marker)
    time.sleep(1.5)
    shot("icones-barre-taches-2")


def boot_c(W, H, m, log, shot, run_app, close_default_windows):
    close_default_windows()
    for cmd, marker in [
        ("weather", r"shell: running 'weather' from the prompt"),
        ("recorder", r"shell: running 'recorder' from the prompt"),
        ("media", r"shell: running 'media' from the prompt"),
        ("pdf", r"shell: running 'pdf' from the prompt"),
        ("eventlog", r"shell: running 'eventlog' from the prompt"),
        ("devmgr", r"shell: running 'devmgr' from the prompt"),
    ]:
        run_app(cmd, marker)
    time.sleep(1.5)
    shot("icones-barre-taches-3")


if __name__ == "__main__":
    which = sys.argv[1] if len(sys.argv) > 1 else "all"
    iso = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "windclone.iso")
    out = os.path.join(ROOT, "docs/screenshots")
    if which in ("all", "a"):
        run_boot(iso, out, "a", boot_a)
    if which in ("all", "b"):
        run_boot(iso, out, "b", boot_b)
    if which in ("all", "c"):
        run_boot(iso, out, "c", boot_c)
    print("ICONAUDIT DONE", flush=True)
