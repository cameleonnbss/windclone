#!/usr/bin/env python3
"""End-to-end QEMU smoke test for WindClone's fifth wave of applications.

Boots the ISO without a network card and drives each new app with PS/2 mouse
and keyboard, from both the Start menu and the desktop icon:
  - Caméra: test preview, Photo/Vidéo modes, shutter, gallery, desktop launch.
  - Contacts: list, contact card, call action.
  - Téléphone: call simulation and persistent call log.
  - To Do: lists, checkable tasks, due dates, /Users/<user> persistence.
Captures screenshots in /tmp/wc-app5-*.png.
Usage: apps5-test.py <iso> [disk]
SPDX-License-Identifier: MIT
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG, MON, QMP = "/tmp/wc-app5-1.log", "/tmp/wc-app5-1-mon", "/tmp/wc-app5-1-qmp"
PROC = [None]

CAMERA_RECT = (120, 70, 780, 560)
CONTACTS_RECT = (130, 90, 760, 520)
PHONE_RECT = (140, 80, 760, 540)
TODO_RECT = (130, 85, 760, 520)
ICON_CAMERA = (54, 542)
ICON_CONTACTS = (134, 542)
ICON_PHONE = (54, 616)
ICON_TODO = (134, 616)


def spawn(iso, disk):
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk,
           "-m", "512", "-display", "none", "-no-reboot",
           "-net", "none",
           "-serial", "file:%s" % LOG,
           "-monitor", "unix:%s,server,nowait" % MON,
           "-qmp", "unix:%s,server,nowait" % QMP]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def read_log():
    try:
        return open(LOG, errors="replace").read()
    except OSError:
        return ""


def wait_serial(pattern, timeout=60, after=0):
    for _ in range(timeout * 4):
        txt = read_log()
        m = re.search(pattern, txt[after:])
        if m:
            return after + m.start(), m
        time.sleep(0.25)
    if PROC[0] is not None:
        try:
            PROC[0].kill()
        except Exception:
            pass
    raise SystemExit("serial never said %s\n--- tail ---\n%s"
                     % (pattern, read_log()[-2200:]))


def boot(iso, disk):
    proc = spawn(iso, disk)
    PROC[0] = proc
    wait_serial(r"gfx: desktop composited (\d+)x(\d+)", 120)
    txt = read_log()
    mm = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(mm.group(1)), int(mm.group(2))
    m = qd.Monitor(MON)
    m.qmp = qd.Qmp(QMP)
    if "wm: oobe activated" in read_log() and "wm: oobe complete" not in read_log():
        m.key("ret")
        wait_serial(r"wm: oobe complete", 30)
    direct = False
    for _ in range(480):
        txt = read_log()
        if "wm: login ready" in txt:
            break
        if "wm: oobe session" in txt:
            direct = True
            break
        time.sleep(0.25)
    else:
        raise SystemExit("serial never said wm: login ready or wm: oobe session")
    if not direct:
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        m.click(lx + 455, ly + 175)
        wait_serial(r"wm: login layout qwerty", 30)
        m.key("ret")
        wait_serial(r"wm: login session", 30)
    time.sleep(1.5)
    return proc, W, H, m


def quit(proc, m):
    try:
        m.close()
        if m.qmp is not None:
            m.qmp.close()
    except Exception:
        pass
    try:
        proc.kill()
    except Exception:
        pass
    try:
        proc.wait(timeout=5)
    except Exception:
        pass


def open_start(m, tries=6):
    """Click Start until the menu reports open."""
    mark = len(read_log())
    for _ in range(tries):
        mark = len(read_log())
        m.click(*qd.start_button())
        for _ in range(40):
            if "wm: start menu opened" in read_log()[mark:]:
                return mark
            time.sleep(0.1)
        time.sleep(0.4)
    wait_serial(r"wm: start menu opened", 30, after=mark)
    return mark


def open_from_start(m, query, marker, after=0):
    """Open an app through the Start menu search field (kernel app row)."""
    mark = open_start(m)
    m.type_text(query)
    wait_serial(r"wm: start search " + query + r" apps=(\d+)", 25, after=mark)
    mark2 = len(read_log())
    m.key("ret")
    wait_serial(marker, 30, after=mark2)
    wait_serial(r"wm: start launch " + query, 10, after=mark2)
    return mark2


def open_from_desktop(m, pos, marker):
    mark = len(read_log())
    m.double_click(pos[0], pos[1])
    wait_serial(marker, 30, after=mark)
    wait_serial(r"wm: window opened from icon", 10, after=mark)
    return mark


def close_window(m, rect, marker=None):
    bx, by = qd.title_button(rect, 2)
    mark = len(read_log())
    m.click(bx, by)
    if marker:
        wait_serial(marker, 15, after=mark)
    time.sleep(0.4)


def test_camera(m, W, H):
    # --- Start menu launch and full camera walkthrough ---
    open_from_start(m, "camera", r"camera: opened")
    wait_serial(r"camera: opened via shell")
    x, y, w, h = CAMERA_RECT
    cx, cy = x + 1, y + qd.TITLE_H          # client origin
    cw, ch = w - 2, h - qd.TITLE_H - 1
    # Mode Vidéo, puis enregistrement simulé.
    m.click(cx + cw - 252 + 116 + 56, cy + 23)
    wait_serial(r"camera: mode video")
    sx = cx + 18 + (cw - 252 - 190) // 2
    sy = cy + ch - 54
    mark = len(read_log())
    m.click(sx + 95, sy + 18)
    wait_serial(r"camera: video started", 10, after=mark)
    time.sleep(0.9)
    m.click(sx + 95, sy + 18)
    wait_serial(r"camera: video saved #1", 10, after=mark)
    wait_serial(r"camera: gallery 1 shots", 10, after=mark)
    # Mode Photo, deux déclenchements.
    m.click(cx + cw - 252 + 56, cy + 23)
    wait_serial(r"camera: mode photo")
    mark = len(read_log())
    m.click(sx + 95, sy + 18)
    wait_serial(r"camera: photo saved #1", 10, after=mark)
    m.click(sx + 95, sy + 18)
    wait_serial(r"camera: photo saved #2", 10, after=mark)
    wait_serial(r"camera: gallery 3 shots", 10, after=mark)
    # Sélection dans la galerie.
    gx = cx + cw - 222
    gy = cy + 60
    mark = len(read_log())
    m.click(gx + 100, gy + 40 + 42 + 18)
    wait_serial(r"camera: gallery select #2", 10, after=mark)
    time.sleep(0.4)
    close_window(m, CAMERA_RECT, r"camera: closed")
    # --- Desktop icon launch, shutter with Space key ---
    open_from_desktop(m, ICON_CAMERA, r"camera: opened")
    mark = len(read_log())
    m.key("spc")
    wait_serial(r"camera: photo saved #3", 10, after=mark)
    time.sleep(0.4)
    close_window(m, CAMERA_RECT, r"camera: closed")


def test_contacts(m, W, H):
    # --- Desktop icon launch, list, contact card and call action ---
    open_from_desktop(m, ICON_CONTACTS, r"contacts: opened")
    wait_serial(r"contacts: (seeded defaults in|loaded \d+ contacts from) /Users/user/contacts\.txt")
    wait_serial(r"contacts: fiche Amina Diallo phone=\+33 6 12 34 56 78")
    x, y, w, h = CONTACTS_RECT
    cx, cy = x + 1, y + qd.TITLE_H
    # Deuxième contact de la liste.
    mark = len(read_log())
    m.click(cx + 100, cy + 64 + 56 + 26)
    wait_serial(r"contacts: select Camille Martin", 10, after=mark)
    wait_serial(r"contacts: fiche Camille Martin phone=\+33 6 24 55 10 09 email=camille\.martin@exemple\.fr", 10, after=mark)
    # Bouton Appeler de la fiche.
    cw, ch = w - 2, h - qd.TITLE_H - 1
    bx = cx + 246 + 24 + 24
    by = cy + 20 + (ch - 40) - 56
    mark = len(read_log())
    m.click(bx + 74, by + 18)
    wait_serial(r"contacts: call Camille Martin \+33 6 24 55 10 09", 10, after=mark)
    wait_serial(r"calllog: added Camille Martin duration=0s outgoing=1 calls=1", 10, after=mark)
    wait_serial(r"calllog: saved 1 calls in /Users/user/calls\.txt", 10, after=mark)
    wait_serial(r"contacts: journal 1 calls", 10, after=mark)
    time.sleep(0.4)
    close_window(m, CONTACTS_RECT, r"contacts: closed")
    # --- Start menu launch, keyboard selection then call ---
    open_from_start(m, "contacts", r"contacts: opened")
    mark = len(read_log())
    m.click(cx + 100, cy + 64 + 26)
    wait_serial(r"contacts: select Amina Diallo", 10, after=mark)
    mark = len(read_log())
    m.key("tab")
    wait_serial(r"contacts: select Camille Martin", 10, after=mark)
    m.key("c")
    wait_serial(r"contacts: call Camille Martin", 10, after=mark)
    wait_serial(r"calllog: saved 2 calls in /Users/user/calls\.txt", 10, after=mark)
    wait_serial(r"contacts: journal 2 calls", 10, after=mark)
    time.sleep(0.4)
    close_window(m, CONTACTS_RECT, r"contacts: closed")


def test_phone(m, W, H):
    # --- Start menu launch, call simulation and call log ---
    open_from_start(m, "phone", r"phone: opened")
    wait_serial(r"phone: journal 2 calls")
    x, y, w, h = PHONE_RECT
    cx, cy = x + 1, y + qd.TITLE_H
    # Sélection du troisième contact (Hugo Bernard).
    mark = len(read_log())
    m.click(cx + 100, cy + 56 + 2 * 56 + 26)
    wait_serial(r"phone: select Hugo Bernard", 10, after=mark)
    # Bouton Appeler puis Raccrocher après une seconde d'appel simulé.
    bx, by = cx + 258, cy + 188
    mark = len(read_log())
    m.click(bx + 93, by + 20)
    wait_serial(r"phone: calling Hugo Bernard \+33 7 08 77 62 41", 10, after=mark)
    time.sleep(1.3)
    m.click(bx + 93, by + 20)
    wait_serial(r"phone: call ended Hugo Bernard duration=\d+s", 10, after=mark)
    wait_serial(r"calllog: added Hugo Bernard duration=\d+s outgoing=1 calls=3", 10, after=mark)
    wait_serial(r"calllog: saved 3 calls in /Users/user/calls\.txt", 10, after=mark)
    wait_serial(r"phone: journal 3 calls", 10, after=mark)
    time.sleep(0.4)
    close_window(m, PHONE_RECT, r"phone: closed")
    # --- Desktop icon launch, keyboard selection and call ---
    open_from_desktop(m, ICON_PHONE, r"phone: opened")
    wait_serial(r"phone: journal 3 calls")
    mark = len(read_log())
    m.key("2")
    wait_serial(r"phone: select Camille Martin", 10, after=mark)
    m.key("c")
    wait_serial(r"phone: calling Camille Martin \+33 6 24 55 10 09", 10, after=mark)
    time.sleep(0.5)
    m.key("c")
    wait_serial(r"phone: call ended Camille Martin duration=\d+s", 10, after=mark)
    wait_serial(r"calllog: saved 4 calls in /Users/user/calls\.txt", 10, after=mark)
    wait_serial(r"phone: journal 4 calls", 10, after=mark)
    time.sleep(0.4)
    close_window(m, PHONE_RECT, r"phone: closed")


def test_todo(m, W, H):
    # --- Desktop icon launch: lists, add, check, due date ---
    open_from_desktop(m, ICON_TODO, r"todo: opened")
    wait_serial(r"todo: seeded 4 tasks in /Users/user/todo\.txt")
    wait_serial(r"todo: saved 4 tasks in /Users/user/todo\.txt")
    x, y, w, h = TODO_RECT
    cx, cy = x + 1, y + qd.TITLE_H
    # Liste Travail (deuxième entrée de la barre latérale).
    mark = len(read_log())
    m.click(cx + 100, cy + 72 + 46 + 20)
    wait_serial(r"todo: list travail", 10, after=mark)
    # Bouton + Ajouter puis saisie clavier.
    ax, ay = cx + w - 136, cy + 18
    mark = len(read_log())
    m.click(ax + 56, ay + 16)
    wait_serial(r"todo: add focus", 10, after=mark)
    m.type_text("Appeler le garage")
    m.key("ret")
    _, mm = wait_serial(r"todo: added Appeler le garage list=travail due=(\d{4}-\d{2}-\d{2}) tasks=5", 15, after=mark)
    due0 = mm.group(1)
    wait_serial(r"todo: saved 5 tasks in /Users/user/todo\.txt", 10, after=mark)
    # Première ligne de Travail : cocher la tâche.
    rx = cx + 228 + 18
    rw = (w - 248) - 36
    ty0 = cy + 82
    mark = len(read_log())
    m.click(rx + 26, ty0 + 26)
    wait_serial(r"todo: toggle Envoyer le rapport hebdo done=1", 10, after=mark)
    wait_serial(r"todo: saved 5 tasks in /Users/user/todo\.txt", 10, after=mark)
    # Deuxième ligne : cliquer l'échéance pour la décaler d'un jour.
    mark = len(read_log())
    m.click(rx + rw - 63, ty0 + 58 + 26)
    _, md = wait_serial(r"todo: due Appeler le garage (\d{4}-\d{2}-\d{2})", 10, after=mark)
    assert md.group(1) != due0, "due date did not advance"
    wait_serial(r"todo: saved 5 tasks in /Users/user/todo\.txt", 10, after=mark)
    time.sleep(0.4)
    close_window(m, TODO_RECT, r"todo: closed")
    # --- Start menu launch: reload from /Users/user/todo.txt ---
    open_from_start(m, "todo", r"todo: opened")
    wait_serial(r"todo: loaded 5 tasks from /Users/user/todo\.txt")
    wait_serial(r"todo: task \d+ list=travail done=1 due=\d{4}-\d{2}-\d{2} title=Envoyer le rapport hebdo")
    wait_serial(r"todo: task \d+ list=travail done=0 due=\d{4}-\d{2}-\d{2} title=Appeler le garage")
    time.sleep(0.4)
    close_window(m, TODO_RECT, r"todo: closed")


def main():
    if len(sys.argv) < 2:
        print("usage: apps5-test.py <iso> [disk]", file=sys.stderr)
        sys.exit(2)
    iso = sys.argv[1]
    disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-app5-disk.img"
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk)
    qd.LOG = LOG
    try:
        test_camera(m, W, H)
        print("apps5-test: OK camera")
        test_contacts(m, W, H)
        print("apps5-test: OK contacts")
        test_phone(m, W, H)
        print("apps5-test: OK phone")
        test_todo(m, W, H)
        print("apps5-test: OK todo")
    finally:
        quit(proc, m)


if __name__ == "__main__":
    main()
