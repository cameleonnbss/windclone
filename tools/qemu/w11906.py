#!/usr/bin/env python3
"""Preuve QEMU dediee w11906 : Moniteur de performance (lot applis Windows 11,
issue #430). Ouvre perfmon, verifie les mesures reelles memoire/stockage et au
moins deux echantillons CPU/memoire/stockage journalises, puis ferme par Q.

Usage : python3 tools/qemu/w11906.py windclone.iso [capture.png]
"""
import importlib.util
import os
import re
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def run_w11906_scenario(iso, shot=None):
    disk = _fresh_disk("w11906")
    log, monp, qmpp = ("/tmp/wc-w11906.log", "/tmp/wc-w11906-mon", "/tmp/wc-w11906-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("perfmon")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: perfmon opened via shell", 20)
        _settings_wait_after(log, mark, r"perfmon: opened", 20)
        _, m = _settings_wait_after(log, mark, r"perfmon: memory total MB=(\d+)", 20)
        mem_total = int(m.group(1))
        _, m = _settings_wait_after(log, mark, r"perfmon: memory used MB=(\d+)", 20)
        mem_used = int(m.group(1))
        _, m = _settings_wait_after(log, mark, r"perfmon: storage total MB=(\d+)", 20)
        disk_total = int(m.group(1))
        _, m = _settings_wait_after(log, mark, r"perfmon: storage used MB=(\d+)", 20)
        disk_used = int(m.group(1))
        if mem_total <= 0 or mem_used <= 0 or mem_used > mem_total:
            raise SystemExit("w11906: bad memory values used=%d total=%d" % (mem_used, mem_total))
        if disk_total <= 0 or disk_used > disk_total:
            raise SystemExit("w11906: bad storage values used=%d total=%d" % (disk_used, disk_total))
        rx = (r"perfmon: sample cpu=(\d+)% mem=(\d+)% mem_used=(\d+)MB mem_free=(\d+)MB "
              r"mem_total=(\d+)MB disk=(\d+)% disk_used=(\d+)MB disk_total=(\d+)MB "
              r"hist=(\d+) procs=(\d+)")
        _settings_wait_after(log, mark, rx, 25)
        time.sleep(2.4)
        _, m2 = _settings_wait_after(log, mark, rx, 25)
        cpu, mem, dsk = int(m2.group(1)), int(m2.group(2)), int(m2.group(6))
        hist = int(m2.group(9))
        procs = int(m2.group(10))
        if not (0 <= cpu <= 100 and 0 <= mem <= 100 and 0 <= dsk <= 100 and hist >= 2 and procs > 0):
            raise SystemExit("w11906: bad sample cpu=%d mem=%d disk=%d hist=%d procs=%d" % (cpu, mem, dsk, hist, procs))
        _shot_png(mon, "/tmp/wc-w11906-perfmon.png")
        if shot:
            mon.shot(shot)
        time.sleep(0.2)
        m3 = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, m3, r"perfmon: closed samples=\d+", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: w11906 -> Moniteur de performance : memoire %d/%d Mo, stockage %d/%d Mo, sample cpu=%d%% mem=%d%% disk=%d%% hist=%d procs=%d, fermeture Q" % (mem_used, mem_total, disk_used, disk_total, cpu, mem, dsk, hist, procs))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11906.py <iso> [capture.png]")
    run_w11906_scenario(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
