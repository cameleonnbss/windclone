#!/usr/bin/env python3
"""WindClone linuxcmds (0.1.897): scenario QEMU dedie de l'issue #90.

Usage: python3 tools/tests/linuxcmds-test.py <iso> [capture.png]

Reutilise le harnais de tools/qemu/qemu-desktop.py (boot bureau, terminal,
clavier PS/2 reels) pour lancer /tmp/linuxcmds.sh et attendre le marqueur
`linuxcmds: ALL OK` ainsi que la sortie propre de sh.
"""
import importlib.util
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
QEMU_DESKTOP = os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py")


def main():
    if len(sys.argv) < 2:
        print(__doc__.strip())
        raise SystemExit(2)
    iso = sys.argv[1]
    shot = sys.argv[2] if len(sys.argv) > 2 else None
    spec = importlib.util.spec_from_file_location("wc_qemu_desktop", QEMU_DESKTOP)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.run_unix770_scenario(iso, shot, "linuxcmds", "linuxcmds.sh",
                             r"linuxcmds: ALL OK", 120)


if __name__ == "__main__":
    main()
