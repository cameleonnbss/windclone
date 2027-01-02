#!/usr/bin/env python3
"""Preuve QEMU dediee : Gestionnaire de peripheriques reel (0.1.940).

Ouvre devmgr, verifie la liste issue du noyau (PCI reels, disques, audio,
affichage), selectionne la carte reseau (N), la desactive (D) puis la
reactive (D) : le registre de commande PCI et le reseau changent reellement.

Usage : python3 tools/qemu/w11_devmgr.py windclone.iso [capture.png]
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


def run_devmgr(iso, shot=None):
    disk = _fresh_disk("devmgr")
    log = "/tmp/wc-devmgr.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-devmgr-mon", "/tmp/wc-devmgr-qmp")
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("devmgr")
        mon.key("ret")
        _settings_wait_after(log, mark, r"devmgr: opened", 20)
        _, md = _settings_wait_after(log, mark, r"devmgr: devices (\d+) pci=(\d+) disks=(\d+)", 10)
        ndev, npci, ndisks = int(md.group(1)), int(md.group(2)), int(md.group(3))
        if npci < 3 or ndev < npci:
            raise SystemExit("devmgr: bad real counts devices=%d pci=%d disks=%d" % (ndev, npci, ndisks))
        _settings_wait_after(log, mark, r"devmgr: list pci-[0-9a-f]+\.[0-9a-f]+\.[0-9a-f]+ cat=Reseau .*driver=(e1000|rtl8139|none)", 10)
        _settings_wait_after(log, mark, r"devmgr: list disk-\S+ cat=Stockage", 10)
        _settings_wait_after(log, mark, r"devmgr: list display-main cat=Affichage", 10)

        m = _log_size(log)
        mon.key("n")
        _, ms = _settings_wait_after(log, m, r"devmgr: select (pci-[0-9a-f]+\.[0-9a-f]+\.[0-9a-f]+)", 10)
        net_id = ms.group(1)
        _settings_wait_after(log, m, r"devmgr: properties id=%s .*state=ok" % net_id.replace(".", r"\."), 10)

        m = _log_size(log)
        mon.key("d")
        _settings_wait_after(log, m, r"devmgr: disable %s" % net_id.replace(".", r"\."), 10)
        _, mc1 = _settings_wait_after(log, m, r"devmgr: pci cmd bus=(\d+) dev=(\d+) func=(\d+) before=(0x[0-9a-f]+) after=(0x[0-9a-f]+) readback=(0x[0-9a-f]+)", 10)
        cmd_before, cmd_after, rb_off = mc1.group(4), mc1.group(5), mc1.group(6)
        if rb_off != cmd_after or rb_off == cmd_before:
            raise SystemExit("devmgr: PCI command not cleared before=%s after=%s readback=%s" % (cmd_before, cmd_after, rb_off))
        _settings_wait_after(log, m, r"devmgr: effect net off enabled=0", 10)
        _settings_wait_after(log, m, r"devmgr: properties id=%s .*state=disabled" % net_id.replace(".", r"\."), 10)

        m = _log_size(log)
        mon.key("d")
        _settings_wait_after(log, m, r"devmgr: enable %s" % net_id.replace(".", r"\."), 10)
        _, mc2 = _settings_wait_after(log, m, r"devmgr: pci cmd bus=(\d+) dev=(\d+) func=(\d+) before=(0x[0-9a-f]+) after=(0x[0-9a-f]+) readback=(0x[0-9a-f]+)", 10)
        if mc2.group(6) != cmd_before:
            raise SystemExit("devmgr: PCI command not restored before=%s readback=%s" % (cmd_before, mc2.group(6)))
        _settings_wait_after(log, m, r"devmgr: effect net on enabled=1", 10)
        _settings_wait_after(log, m, r"devmgr: properties id=%s .*state=ok" % net_id.replace(".", r"\."), 10)
        time.sleep(0.3)
        _shot_png(mon, "/tmp/wc-devmgr.png")
        if shot:
            _shot_png(mon, shot)
        m = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, m, r"devmgr: closed", 10)
    finally:
        _wc_close(proc, mon)
    print("    ok: devmgr -> %d peripheriques reels (pci=%d, disques=%d) ; %s desactive (cmd %s -> %s, reseau off) puis reactive (cmd %s, reseau on)" % (ndev, npci, ndisks, net_id, cmd_before, cmd_after, cmd_before))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_devmgr.py <iso> [capture.png]")
    run_devmgr(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
