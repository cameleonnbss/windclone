#!/usr/bin/env python3
"""Preuve QEMU dediee w11904 : Horloge, sessions de concentration (lot applis
Windows 11, issue #422) : 25 min, demarrage, pause, reprise, persistance de
l'etat en pause apres fermeture et reouverture, fin reelle avec bip,
notification, compteur de sessions et etat conserve apres redemarrage.

Usage : python3 tools/qemu/w11904.py windclone.iso [capture.png]
"""
import importlib.util
import os
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def run_w11904_scenario(iso, shot=None):
    disk = _fresh_disk("w11904")
    log, monp, qmpp = ("/tmp/wc-w11904.log", "/tmp/wc-w11904-mon", "/tmp/wc-w11904-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    OX, OY = 181, 138
    def cc(cx, cy):
        return (OX + cx, OY + cy)
    RAIL_X, RX = 76, 174
    try:
        _wc_clean_desktop(mon, W, H)
        # 1) Horloge : onglet Concentration, preregle 25 min, demarrer, pause, reprendre.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("clock")
        mon.key("ret")
        _settings_wait_after(log, mark, r"clock: opened\n", 20)
        _settings_wait_after(log, mark, r"clock: focus loaded dur=900 rem=900 state=0 sessions=0", 20)
        mark = _log_size(log)
        mon.click(*cc(RAIL_X, 74 + 4 * 44 + 20))
        _settings_wait_after(log, mark, r"clock: tab focus", 20)
        mark = _log_size(log)
        mon.click(*cc(RX + 146 + 68, 202 + 17))
        _settings_wait_after(log, mark, r"clock: focus preset 1500", 20)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-w11904-focus.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.click(*cc(RX + 210, 250 + 21))
        _settings_wait_after(log, mark, r"clock: focus start dur=1500 rem=1500", 20)
        time.sleep(1.4)
        mark = _log_size(log)
        mon.click(*cc(RX + 210, 250 + 21))
        _settings_wait_after(log, mark, r"clock: focus pause rem=\d+", 20)
        mark = _log_size(log)
        mon.click(*cc(RX + 210, 250 + 21))
        _settings_wait_after(log, mark, r"clock: focus start dur=1500 rem=\d+", 20)
        time.sleep(0.5)
        # 2) Fermer en pleine session : la reouverture restaure l'etat en pause.
        mark = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, mark, r"clock: closed", 20)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("clock")
        mon.key("ret")
        _settings_wait_after(log, mark, r"clock: focus loaded dur=1500 rem=\d+ state=2 sessions=0", 20)
        mark = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, mark, r"clock: closed", 20)
        # 3) Session courte de 3 s preparee dans /horloge.ini, avec 1 session deja terminee.
        _ui_run_open(mon, log, "cmd", r"shell: running 'cmd' from the prompt", 20)
        time.sleep(1.2)
        for line in ("echo focus.dur=60 > /horloge.ini",
                     "echo focus.rem_cs=300 >> /horloge.ini",
                     "echo focus.state=0 >> /horloge.ini",
                     "echo focus.sessions=1 >> /horloge.ini"):
            mark = _log_size(log)
            _ui_term_type(mon, W, H, line + "\n")
            _settings_wait_after(log, mark, r"echo exited with 0", 20)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("clock")
        mon.key("ret")
        _settings_wait_after(log, mark, r"clock: focus loaded dur=60 rem=3 state=0 sessions=1", 20)
        mark = _log_size(log)
        mon.click(*cc(RAIL_X, 74 + 4 * 44 + 20))
        _settings_wait_after(log, mark, r"clock: tab focus", 20)
        mark = _log_size(log)
        mon.click(*cc(RX + 210, 250 + 21))
        _settings_wait_after(log, mark, r"clock: focus start dur=60 rem=3", 20)
        _settings_wait_after(log, mark, r"clock: alarm beep", 30)
        _settings_wait_after(log, mark, r"clock: focus done sessions=2", 20)
        _settings_wait_after(log, mark, r"wm: notification", 20)
        time.sleep(0.5)
        _shot_png(mon, "/tmp/wc-w11904-termine.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, mark, r"clock: closed", 20)
        # Fermer le terminal cmd avant de redemarrer.
        _ui_term_type(mon, W, H, "exit\n")
        time.sleep(0.9)
        # 4) Redemarrage reel : etat termine et compteur conserves.
        mark = _log_size(log)
        sx, sy = _wc_start_button(log, H)
        mon.click(sx, sy)
        _settings_wait_after(log, mark, r"wm: start menu opened", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(menu_x() + MENU_W - 35, menu_pinned_show_y(H))
        _settings_wait_after(log, mark, r"wm: power menu opened", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(W - 117, H - TASKBAR_H - 67)
        _settings_wait_after(log, mark, r"wm: power reboot confirm", 20)
        time.sleep(0.2)
        try:
            mon.click((W - 360) // 2 + 90, (H - 130) // 2 + 86)
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass
        _settings_wait_after(log, mark, r"power: reboot screen shown", 20)
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            pass
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, monp2, qmpp2 = ("/tmp/wc-w11904-boot2.log",
                          "/tmp/wc-w11904-boot2-mon", "/tmp/wc-w11904-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, monp2, qmpp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        mark = _log_size(log2)
        mon2.qmp.chord("meta_l-r")
        _settings_wait_after(log2, mark, r"wm: run dialog opened", 20)
        mon2.type_text("clock")
        mon2.key("ret")
        _settings_wait_after(log2, mark, r"clock: focus loaded dur=60 rem=0 state=3 sessions=2", 20)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: w11904 -> Horloge > Concentration : presets, pause, reprise, etat restaure en pause, fin avec bip et notification, sessions=2 conservees apres redemarrage")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11904.py <iso> [capture.png]")
    run_w11904_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
