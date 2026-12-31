#!/usr/bin/env python3
"""Persistence check for the three desktop games in QEMU (persistent disk).

    python3 tools/tests/games-save-test.py [iso]

Boot 1 on a blank data disk: play Tetris (hard drops -> score, closed -> save),
turn cards in Solitaire (score, closed -> save), play DOOM and save slot 0
(F2, name, Enter), close. Boot 2 on the same disk: each game must load back
its saved score/record; DOOM must read /Doom/.default.cfg and the savegame.
Screenshots go to /tmp/wc-gs-*.png.
"""
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

fails = []


def fail(msg):
    print("FAIL:", msg)
    fails.append(msg)


def text(log):
    try:
        return open(log, errors="replace").read()
    except OSError:
        return ""


def wait(log, pattern, timeout=20.0, start=0):
    deadline = time.time() + timeout
    rx = re.compile(pattern)
    while time.time() < deadline:
        txt = text(log)[start:]
        m = rx.search(txt)
        if m:
            return m
        time.sleep(0.15)
    raise RuntimeError("timeout waiting for %r (tail %r)" % (pattern, text(log)[-300:]))


def check(log, pattern, msg, timeout=15.0, start=0):
    try:
        m = wait(log, pattern, timeout, start)
        print("PASS:", msg)
        return m
    except RuntimeError:
        fail(msg + " (missing %r)" % pattern)
        return None


def open_game(mon, log, x, y, opened):
    mark = len(text(log))
    mon.double_click(x, y)
    wait(log, opened, 15, mark)
    time.sleep(0.6)


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    disk = qd._fresh_disk("games-save")
    log1, monp1, qmpp1 = "/tmp/wc-gs1.log", "/tmp/wc-gs1-mon", "/tmp/wc-gs1-qmp"
    proc, mon, W, H = qd._wc_boot(iso, disk, log1, monp1, qmpp1)
    try:
        qd._wc_clean_desktop(mon, W, H)
        # ---- Tetris: hard drop 3 pieces, read score, close -> save --------
        open_game(mon, log1, 294, 608, r"tetris: opened")
        wait(log1, r"tetris: started", 10)
        for _ in range(3):
            mon.qmp.chord("spc")
            time.sleep(0.55)
        time.sleep(0.4)
        m = re.search(r"tetris: lock score=(\d+) lines=(\d+) best=(\d+)", text(log1))
        tet_score = int(m.group(1)) if m else 0
        if tet_score <= 0:
            fail("Tetris score stayed at 0 after hard drops")
        qd._shot_png(mon, "/tmp/wc-gs-tetris.png")
        mark = len(text(log1))
        mon.click(312 + 400 - 23, 80 + 19)
        wait(log1, r"tetris: closed", 10, mark)
        m = wait(log1, r"tetris: save best=(\d+) lines=(\d+) on close", 10, mark)
        tet_best = int(m.group(1))
        if tet_best <= 0 or tet_best < tet_score:
            fail("Tetris record not saved (best=%d score=%d)" % (tet_best, tet_score))
        print("PASS: Tetris close saves record best=%d" % tet_best)
        time.sleep(0.6)

        # ---- Solitaire: turn 3 cards, score 3, close -> save --------------
        open_game(mon, log1, 534, 50, r"solitaire: opened")
        wait(log1, r"solitaire: dealt stock=24", 10)
        for n in range(3):
            mark = len(text(log1))
            mon.click(273, 158)
            wait(log1, r"solitaire: draw waste=%d stock=%d" % (n + 1, 23 - n), 5, mark)
            time.sleep(0.25)
        qd._shot_png(mon, "/tmp/wc-gs-solitaire.png")
        mark = len(text(log1))
        mon.click(190 + 640 - 23, 60 + 19)
        wait(log1, r"solitaire: closed", 10, mark)
        m = wait(log1, r"solitaire: save score=3 best=3 games=1 wins=0 on close", 10, mark)
        print("PASS: Solitaire close saves score=3 best=3 games=1")

        # ---- DOOM: enter E1M1, save slot 0 (F2, name, Enter), close -------
        open_game(mon, log1, 374, 608, r"doom: opened")
        for _ in range(4):
            mon.key("ret")
            time.sleep(0.9)
        wait(log1, r"doom: level 1 1", 25)
        time.sleep(1.5)
        qd._shot_png(mon, "/tmp/wc-gs-doom.png")
        mark = len(text(log1))
        mon.key("esc")
        time.sleep(0.5)
        for _ in range(3):
            mon.key("down")
            time.sleep(0.25)
        mon.key("ret")
        time.sleep(0.6)
        mon.key("ret")
        time.sleep(0.5)
        mon.type_text("test")
        time.sleep(0.4)
        mon.key("ret")
        wait(log1, r"doom: saved /Doom/\.savegame/temp\.dsg bytes=\d+", 15, mark)
        wait(log1, r"doom: renamed /Doom/\.savegame/temp\.dsg -> /Doom/\.savegame/doomsav0\.dsg", 10, mark)
        print("PASS: DOOM saves slot 0 to /Doom/.savegame/doomsav0.dsg")
        mark = len(text(log1))
        mon.key("esc")
        time.sleep(0.5)
        # the menu remembers the last selected item (Save Game, index 3):
        # two downs reach Quit Game (index 5), Enter, then y confirms.
        for _ in range(2):
            mon.key("down")
            time.sleep(0.25)
        mon.key("ret")
        time.sleep(0.5)
        mon.type_text("y")
        wait(log1, r"doom: closed", 10, mark)
        wait(log1, r"doom: saved /Doom/\.default\.cfg bytes=\d+", 10, mark)
        print("PASS: DOOM writes /Doom/.default.cfg on close")
        time.sleep(0.6)
    finally:
        qd._wc_close(proc, mon)
    time.sleep(0.8)

    # ---- Boot 2 on the same disk: everything must load back ---------------
    log2, monp2, qmpp2 = "/tmp/wc-gs2.log", "/tmp/wc-gs2-mon", "/tmp/wc-gs2-qmp"
    proc, mon, W, H = qd._wc_boot(iso, disk, log2, monp2, qmpp2)
    try:
        qd._wc_clean_desktop(mon, W, H)
        open_game(mon, log2, 294, 608, r"tetris: opened")
        m = wait(log2, r"tetris: save loaded best=(\d+) lines=(\d+)", 10)
        if int(m.group(1)) != tet_best:
            fail("Tetris loaded best=%s, expected %d" % (m.group(1), tet_best))
        else:
            print("PASS: Tetris reboot loads record best=%d" % tet_best)
        wait(log2, r"tetris: started", 10)
        time.sleep(0.5)
        mark = len(text(log2))
        mon.click(312 + 400 - 23, 80 + 19)
        wait(log2, r"tetris: closed", 10, mark)
        time.sleep(0.6)

        open_game(mon, log2, 534, 50, r"solitaire: opened")
        m = wait(log2, r"solitaire: save loaded best=(\d+) games=(\d+) wins=(\d+)", 10)
        if (m.group(1), m.group(2), m.group(3)) != ("3", "1", "0"):
            fail("Solitaire loaded best/games/wins=%s/%s/%s, expected 3/1/0" % m.groups())
        else:
            print("PASS: Solitaire reboot loads best=3 games=1 wins=0")
        wait(log2, r"solitaire: resumed stock=21 waste=3 score=3", 10)
        print("PASS: Solitaire reboot resumes the saved board (stock=21 waste=3 score=3)")
        time.sleep(0.4)
        qd._shot_png(mon, "/tmp/wc-gs-solitaire2.png")
        mark = len(text(log2))
        mon.click(190 + 640 - 23, 60 + 19)
        wait(log2, r"solitaire: closed", 10, mark)
        wait(log2, r"solitaire: save score=3 best=3 games=1 wins=0 on close", 10, mark)
        time.sleep(0.6)

        open_game(mon, log2, 374, 608, r"doom: opened")
        check(log2, r"doom: vfs read /Doom/\.default\.cfg bytes=\d+",
              "DOOM reboot reads its saved config", 10)
        for _ in range(4):
            mon.key("ret")
            time.sleep(0.9)
        wait(log2, r"doom: level 1 1", 25)
        time.sleep(1.0)
        mark = len(text(log2))
        mon.key("esc")
        time.sleep(0.5)
        mon.key("down")
        time.sleep(0.25)
        mon.key("down")
        time.sleep(0.25)
        mon.key("ret")
        wait(log2, r"doom: vfs read /Doom/\.savegame/doomsav0\.dsg bytes=\d+", 10, mark)
        print("PASS: DOOM reboot reads savegame slot 0")
        time.sleep(0.3)
    finally:
        qd._wc_close(proc, mon)
    if fails:
        print("games-save-test: %d failure(s)" % len(fails))
        sys.exit(1)
    print("GAMES SAVE TEST OK")


if __name__ == "__main__":
    main()
