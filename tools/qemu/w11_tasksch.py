#!/usr/bin/env python3
"""Preuve QEMU dediee : Planificateur de taches (0.1.941).

Cree une tache (programme calc, heure +3 s, repetition 10 s), verifie deux
executions reelles (lancement de la Calculatrice), puis desactive la tache,
la reactive et la supprime. Journal des executions verifie.

Usage : python3 tools/qemu/w11_tasksch.py windclone.iso [capture.png]
"""
import importlib.util
import os
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def run_tasksch(iso, shot=None):
    disk = _fresh_disk("tasksch")
    log = "/tmp/wc-tasksch.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-tasksch-mon", "/tmp/wc-tasksch-qmp")
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("tasksch")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: tasksch opened via shell", 20)
        _settings_wait_after(log, mark, r"tasksch: opened tasks=0", 10)

        m = _log_size(log)
        mon.key("n")
        _settings_wait_after(log, m, r"tasksch: create form program", 10)
        mon.type_text("calc")
        mon.key("ret")
        mon.type_text("3")
        mon.key("ret")
        mon.key("r")
        _settings_wait_after(log, m, r"tasksch: form repeat 10s", 10)
        mon.key("ret")
        _settings_wait_after(log, m, r"tasksch: created id=1 program=calc time=3 repeat=10s enabled=1", 10)

        _settings_wait_after(log, m, r"tasksch: run id=1 program=calc repeat=10s", 15)
        _settings_wait_after(log, m, r"tasksch: exec id=1 program=calc result=0 runs=1", 10)
        _settings_wait_after(log, m, r"shell: launched 'calc' from the start menu", 10)
        # Deuxieme execution = repetition effective 10 s plus tard.
        _settings_wait_after(log, m, r"tasksch: exec id=1 program=calc result=0 runs=2", 20)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-tasksch.png")
        if shot:
            _shot_png(mon, shot)

        m2 = _log_size(log)
        mon.key("t")
        _settings_wait_after(log, m2, r"tasksch: disabled id=1", 10)
        time.sleep(2.5)
        seg = open(log, "rb").read().decode("utf-8", "replace")[m2:]
        runs_after_disable = seg.count("tasksch: run id=1")
        if runs_after_disable != 0:
            raise SystemExit("tasksch: task still ran while disabled (%d)" % runs_after_disable)
        m3 = _log_size(log)
        mon.key("t")
        _settings_wait_after(log, m3, r"tasksch: enabled id=1", 10)
        m4 = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, m4, r"tasksch: removed id=1", 10)
        time.sleep(2.0)
        seg = open(log, "rb").read().decode("utf-8", "replace")[m4:]
        if "tasksch: run id=1" in seg:
            raise SystemExit("tasksch: removed task ran again")
        m5 = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, m5, r"tasksch: closed", 10)
    finally:
        _wc_close(proc, mon)
    print("    ok: tasksch -> tache calc +3s rep 10s creee, 2 executions reelles (runs=2, calculatrice lancee), desactivee (0 execution), reactivee, supprimee")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_tasksch.py <iso> [capture.png]")
    run_tasksch(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
