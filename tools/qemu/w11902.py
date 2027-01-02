#!/usr/bin/env python3
"""Preuve QEMU dediee w11902 : Parametres > Applications, desinstallation
reelle avec la base winget (lot applis Windows 11, issue #310).

Script autonome : il charge les primitives de tools/qemu/qemu-desktop.py puis
joue le scenario sur l'ISO fournie.

Usage : python3 tools/qemu/w11902.py windclone.iso [capture.png]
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


def run_w11902_scenario(iso, shot=None):
    """Desinstaller audiotest depuis Parametres > Applications retire le
    fichier, l'enregistrement winget et ses fichiers, et la base est reecrite."""
    disk = _fresh_disk("w11902")
    log, monp, qmpp = ("/tmp/wc-w11902.log", "/tmp/wc-w11902-mon", "/tmp/wc-w11902-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        # 1) Base winget : un paquet audiotest installe (fichier /bin/audiotest).
        _ui_run_open(mon, log, "cmd", r"shell: running 'cmd' from the prompt", 20)
        time.sleep(1.2)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "ver\n")
        _settings_wait_after(log, mark, r"shell: ver 0\.1\.\d+", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "cd /var/lib/winget\n")
        _settings_wait_after(log, mark, r"shell: cd", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo audiotest 1.0 /bin/audiotest > installed.db\n")
        _settings_wait_after(log, mark, r"echo exited with 0", 20)
        # 2) Parametres > Applications : la liste montre audiotest.
        _ui_open_settings_page(mon, log, 4, "applications")
        _settings_wait(log, r"settings: app audiotest size=\d+ system=0", 20)
        time.sleep(0.5)
        _shot_png(mon, "/tmp/wc-w11902-avant.png")
        if shot:
            mon.shot(shot)
        # 3) Desinstaller audiotest : confirmation puis oui.
        mark = _log_size(log)
        mon.click(556, 355)                     # zone Desinstaller d'audiotest
        _settings_wait_after(log, mark, r"settings: uninstall confirm audiotest", 20)
        mark = _log_size(log)
        mon.click(700, 429)                     # Desinstaller dans la modale
        _settings_wait_after(log, mark, r"settings: app uninstalled audiotest", 20)
        _settings_wait_after(log, mark, r"settings: winget file removed /bin/audiotest", 20)
        _settings_wait_after(log, mark, r"settings: winget record removed audiotest files=1 db=0", 20)
        _settings_wait_after(log, mark, r"settings: uninstalled audiotest", 20)
        time.sleep(0.5)
        _shot_png(mon, "/tmp/wc-w11902-apres.png")
        if shot:
            mon.shot(shot)
        # 4) La base winget est videe sur le disque : un redemarrage le confirme.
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
        mark = _log_size(log)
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
    # Boot 2 : la base relue est vide et l'application reste absente.
    log2, mon2, qmp2 = ("/tmp/wc-w11902-boot2.log",
                        "/tmp/wc-w11902-boot2-mon", "/tmp/wc-w11902-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 4, "applications")
        _settings_wait(log2, r"settings: apps count=\d+", 20)
        time.sleep(0.6)
        body = open(log2, errors="replace").read()
        if "settings: app audiotest " in body:
            raise SystemExit("w11902: audiotest still listed after reboot")
        _shot_png(mon2, "/tmp/wc-w11902-redemarrage.png")
        if shot:
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: w11902 -> Parametres > Applications : desinstallation reelle, fichier et entree winget retires, base reecrite et absente apres redemarrage")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11902.py <iso> [capture.png]")
    run_w11902_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
