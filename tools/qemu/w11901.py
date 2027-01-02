#!/usr/bin/env python3
"""Preuve QEMU dediee w11901 : Parametres > Applications > Applications de
demarrage (lot applis Windows 11, issue #316).

Script autonome : il charge les primitives de tools/qemu/qemu-desktop.py puis
joue le scenario sur l'ISO fournie.

Usage : python3 tools/qemu/w11901.py windclone.iso [capture.png]
"""
import importlib.util
import os
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def _w11901_open_startup_page(mon, log):
    """Ouvrir Parametres > Applications puis la sous-page Applications de
    demarrage par un clic reel sur le bouton de la page."""
    _ui_open_settings_page(mon, log, 4, "applications")
    time.sleep(0.3)
    mark = _log_size(log)
    mon.click(772, 133)
    _settings_wait_after(log, mark, r"settings: page applications_demarrage", 20)
    _settings_wait_after(log, mark, r"settings: startup state entries=2 enabled=\d+", 20)
    time.sleep(0.4)


def _w11901_reboot(mon, log, proc, W, H):
    sx, sy = _wc_start_button(log, H)
    mark = _log_size(log)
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
    mark = _log_size(log)
    try:
        mon.click((W - 360) // 2 + 90, (H - 130) // 2 + 86)
    except (BrokenPipeError, ConnectionResetError, OSError):
        pass
    _settings_wait_after(log, mark, r"power: reboot requested", 20)
    _settings_wait_after(log, mark, r"power: reboot screen shown", 20)
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        pass


def run_w11901_scenario(iso, shot=None):
    """Parametres > Applications > Applications de demarrage : liste reelle de
    /startup.ini, interrupteurs persistants et pris en compte au redemarrage."""
    disk = _fresh_disk("w11901")
    log, monp, qmpp = ("/tmp/wc-w11901.log", "/tmp/wc-w11901-mon", "/tmp/wc-w11901-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        # 1) Deux applications ajoutees dans le Gestionnaire des taches.
        mark = _log_size(log)
        mon.key("ctrl-shift-esc")
        _settings_wait_after(log, mark, r"taskmgr: opened", 20)
        mark = _log_size(log)
        mon.key("2")
        _settings_wait_after(log, mark, r"taskmgr: tab startup", 20)
        for cmd in ("calc", "settings"):
            mark = _log_size(log)
            mon.key("a")
            _settings_wait_after(log, mark, r"taskmgr: startup add prompt", 20)
            mon.type_text(cmd)
            mon.key("ret")
            _settings_wait_after(log, mark, r"startup: added " + cmd, 20)
            _settings_wait_after(log, mark, r"taskmgr: startup add " + cmd + " ok", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(*title_button((170, 90, 600, 460), 2))
        _settings_wait_after(log, mark, r"taskmgr: closed", 20)
        time.sleep(0.4)
        # 2) Parametres > Applications > Applications de demarrage.
        _w11901_open_startup_page(mon, log)
        _settings_wait(log, r"settings: startup app calc enabled=1", 10)
        _settings_wait(log, r"settings: startup app settings enabled=1", 10)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-w11901-applications-demarrage.png")
        if shot:
            mon.shot(shot)
        time.sleep(0.4)
        # 3) Bascule de calc : etat persiste, journal explicite.
        mark = _log_size(log)
        mon.click(500, 191)
        _settings_wait_after(log, mark, r"startup: disabled calc", 20)
        _settings_wait_after(log, mark, r"settings: startup toggle calc off enabled=1/2", 20)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-w11901-calc-desactivee.png")
        if shot:
            mon.shot(shot)
        time.sleep(0.4)
        _w11901_reboot(mon, log, proc, W, H)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    # Boot 2 : settings lancee, calc ignoree.
    log2, mon2, qmp2 = ("/tmp/wc-w11901-boot2.log",
                        "/tmp/wc-w11901-boot2-mon", "/tmp/wc-w11901-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"startup: 2 entries 1 enabled", 30)
        _settings_wait(log2, r"startup: run settings", 30)
        _settings_wait(log2, r"startup: skipped calc", 30)
        time.sleep(0.8)
        body = open(log2, errors="replace").read()
        if "startup: run calc" in body:
            raise SystemExit("w11901: calc still launched after disable")
        if "wm: program window opened 'calc'" in body:
            raise SystemExit("w11901: calc window opened after disable")
        time.sleep(0.4)
        _shot_png(mon2, "/tmp/wc-w11901-apres-redemarrage.png")
        # La page relit l'etat persiste, puis reactive calc.
        _w11901_open_startup_page(mon2, log2)
        _settings_wait(log2, r"settings: startup state entries=2 enabled=1", 10)
        _settings_wait(log2, r"settings: startup app calc enabled=0", 10)
        mark = _log_size(log2)
        mon2.click(500, 191)
        _settings_wait_after(log2, mark, r"startup: enabled calc", 20)
        _settings_wait_after(log2, mark, r"settings: startup toggle calc on enabled=2/2", 20)
        time.sleep(0.4)
        _w11901_reboot(mon2, log2, proc2, W2, H2)
    finally:
        _wc_close(proc2, mon2)
    time.sleep(0.5)
    # Boot 3 : les deux applications sont relancees.
    log3, mon3, qmp3 = ("/tmp/wc-w11901-boot3.log",
                        "/tmp/wc-w11901-boot3-mon", "/tmp/wc-w11901-boot3-qmp")
    proc3, mon3, W3, H3 = _wc_boot(iso, disk, log3, mon3, qmp3)
    try:
        _settings_wait(log3, r"startup: 2 entries 2 enabled", 30)
        _settings_wait(log3, r"startup: run calc", 30)
        _settings_wait(log3, r"startup: run settings", 30)
        _settings_wait(log3, r"wm: program window opened 'calc'", 30)
    finally:
        _wc_close(proc3, mon3)
    print("    ok: w11901 -> Parametres > Applications de demarrage : liste reelle, bascule persistante, calc ignoree puis relancee au redemarrage")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11901.py <iso> [capture.png]")
    run_w11901_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
