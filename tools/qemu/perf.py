#!/usr/bin/env python3
"""Scénario QEMU performances (0.1.948).

Mesure dans l'invité avec RDTSC (TSC calibré sur le PIT) :
  - démarrage : `perf: boot desktop` et la durée totale jusqu'à la fin des
    démos de démarrage ;
  - rendu du bureau : 3 repaints complets (desktop_frame) ;
  - ouverture d'une fenêtre : 5 ouvertures de la Calculatrice + premier rendu ;
  - changement d'application : 10 bascules entre deux fenêtres ouvertes ;
  - écriture disque : 256 Kio dans le store persistant + disk_save (data,
    index, en-tête, relecture et flush ATA).
La commande `perfbench` est lancée trois fois ; le script prend la médiane.

Usage : python3 tools/qemu/perf.py [iso] [--json]
"""
import importlib.util
import json
import os
import re
import statistics
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
spec = importlib.util.spec_from_file_location("qemu_desktop",
                                              os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG = "/tmp/wc-perf.log"
MON = "/tmp/wc-perf-mon"
QMP = "/tmp/wc-perf-qmp"
AUDIO = "/tmp/wc-perf-audio.wav"


def bench_once(mon, log, rep):
    mark = qd._log_size(log)
    mon.type_fast("perfbench\n")
    qd._settings_wait_after(log, mark, r"perf: bench vm desktop=3 reps", 90)
    txt = open(log, errors="replace").read()[mark:]
    m = re.search(r"perf: bench vm desktop=3 reps ([0-9.]+) ms "
                  r"open=5 reps ([0-9.]+) ms switch=10 reps ([0-9.]+) ms "
                  r"disk=262144 bytes ([0-9.]+) ms", txt)
    if not m:
        raise SystemExit("perf: ligne bench vm absente (essai %d)" % rep)
    return {"desktop": float(m.group(1)) / 3.0,
            "open": float(m.group(2)) / 5.0,
            "switch": float(m.group(3)) / 10.0,
            "disk": float(m.group(4))}


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    as_json = "--json" in sys.argv
    iso = args[0] if args else os.path.join(ROOT, "windclone-0.1.948.iso")
    for f in (LOG, AUDIO):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    disk = qd._fresh_disk("perf")
    proc, mon, W, H = qd._wc_boot(iso, disk, LOG, MON, QMP, audio_wav=AUDIO, mem=1024)
    try:
        qd._settings_wait(LOG, r"boot: startup demo complete", 90)
        txt = open(LOG, errors="replace").read()
        m = re.search(r"perf: boot desktop ([0-9.]+) ms", txt)
        if not m:
            raise SystemExit("perf: marqueur boot desktop absent")
        boot_desktop = float(m.group(1))
        m = re.search(r"perf: boot icons ([0-9.]+) ms", txt)
        boot_icons = float(m.group(1)) if m else 0.0
        m = re.search(r"perf: boot demo ([0-9.]+) ms", txt)
        boot_demo = float(m.group(1)) if m else 0.0
        m = re.search(r"perf: bench text_ui=400 reps (\d+) ms text8=400 reps (\d+) ms "
                      r"flip=8x320x200 (\d+) ms", txt)
        if not m:
            raise SystemExit("perf: ligne bench texte/flip absente")
        bench_text, bench_bench8, bench_flip = (int(x) for x in m.groups())
        # Le terminal est au premier plan : clic sur sa barre de titre.
        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.4)
        runs = [bench_once(mon, LOG, i + 1) for i in range(3)]
        result = {"boot_desktop_ms": boot_desktop,
                  "boot_icons_ms": boot_icons,
                  "boot_demo_ms": boot_demo,
                  "bench_text_ms": bench_text,
                  "bench_text8_ms": bench_bench8,
                  "bench_flip_ms": bench_flip}
        for key in ("desktop", "open", "switch", "disk"):
            result[key + "_ms"] = round(statistics.median(r[key] for r in runs), 2)
            result[key + "_runs"] = [round(r[key], 2) for r in runs]
        txt = open(LOG, errors="replace").read()
        if re.search(r"panic|page fault|fatal exception", txt, re.I):
            raise SystemExit("perf: panne detectee dans le journal")
    finally:
        qd._wc_close(proc, mon)
    if as_json:
        print(json.dumps(result, indent=2))
    else:
        print("    ISO: %s" % os.path.basename(iso))
        print("    demarrage: desktop=%0.2f ms  icons=%0.2f ms  demo_total=%0.2f ms"
              % (result["boot_desktop_ms"], result["boot_icons_ms"],
                 result["boot_demo_ms"]))
        print("    micro-bench: text_ui=%d ms  text8=%d ms  flip=%d ms"
              % (result["bench_text_ms"], result["bench_text8_ms"],
                 result["bench_flip_ms"]))
        for label, key in (("rendu bureau", "desktop"), ("ouverture fenetre", "open"),
                           ("changement application", "switch"),
                           ("ecriture disque 256 Kio", "disk")):
            print("    %-24s %8.2f ms  (essais: %s)"
                  % (label + ":", result[key + "_ms"], result[key + "_runs"]))
    print("PERF-TEST OK")


if __name__ == "__main__":
    main()
