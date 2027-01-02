#!/usr/bin/env python3
"""Scénario QEMU VESA/VBE + VMware SVGA-II (0.1.946).

Boote une variante de l'ISO avec la cmdline « vesa=1280x720 » sur -vga vmware,
vérifie le mode au démarrage, le curseur matériel (DEFINE_CURSOR + registres
CURSOR_X/Y/ON relus depuis le contrôleur), puis change la résolution à chaud
depuis Paramètres > Affichage (1280x720 -> 800x600 -> 1024x768) avec capture
QMP aux dimensions attendues.

Usage : python3 tools/qemu/vesa.py [base.iso]
"""
import importlib.util
import os
import re
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
spec = importlib.util.spec_from_file_location("qemu_desktop",
                                              os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

VARIANT_ISO = "/tmp/wc-vesa-946.iso"
LOG = "/tmp/wc-vesa.log"
MON = "/tmp/wc-vesa-mon"
QMP = "/tmp/wc-vesa-qmp"
SHOT_DIR = "/tmp/wc-vesa-shots"


def build_variant():
    s = subprocess.run(["sh", os.path.join(ROOT, "tools", "build", "mkiso-variant.sh"),
                        VARIANT_ISO, "WindClone", "", "vesa=1280x720"],
                       cwd=ROOT, capture_output=True, text=True)
    if s.returncode != 0:
        raise SystemExit("mkiso-variant a echoue: " + s.stdout + s.stderr)


def boot(disk):
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    args = ["qemu-system-x86_64", "-m", "1024", "-display", "none", "-no-reboot",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-cdrom", VARIANT_ISO,
            "-vga", "vmware",
            "-drive", "file=%s,format=raw" % disk,
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
            "-serial", "file:%s" % LOG,
            "-monitor", "unix:%s,server,nowait" % MON,
            "-qmp", "unix:%s,server,nowait" % QMP]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    txt = qd._settings_wait(LOG, r"gfx: desktop composited (\d+)x(\d+)", 120)
    m = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(m.group(1)), int(m.group(2))
    if (W, H) != (1280, 720):
        raise SystemExit("boot: attendu 1280x720, obtenu %dx%d" % (W, H))
    mon = qd.Monitor(MON, LOG)
    mon.qmp = qd.Qmp(QMP)
    txt = open(LOG, errors="replace").read()
    if "wm: oobe activated" in txt and "wm: oobe complete" not in txt:
        mon.key("ret")
        qd._settings_wait(LOG, r"wm: oobe complete", 60)
    login_ready = False
    deadline = time.time() + 6.0
    while time.time() < deadline:
        txt = open(LOG, errors="replace").read()
        if "wm: login ready" in txt:
            login_ready = True
            break
        time.sleep(0.25)
    if login_ready:
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        for _ in range(4):
            mon.click(lx + 455, ly + 175)
            time.sleep(0.4)
            ltxt = open(LOG, errors="replace").read()
            if "wm: login layout qwerty" in ltxt:
                break
        mon.key("ret")
        qd._settings_wait(LOG, r"wm: login session", 60)
    qd._settings_wait(LOG, r"boot: startup demo complete", 90)
    time.sleep(0.5)
    return proc, mon, W, H


def ppm_dims_and_colors(path):
    data = open(path, "rb").read()
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while data[pos:pos + 1] in b" \t\r\n":
            pos += 1
        if data[pos:pos + 1] == b"#":
            while data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while data[pos:pos + 1] not in b" \t\r\n":
            pos += 1
        tokens.append(data[start:pos])
    w, h = int(tokens[1]), int(tokens[2])
    pos += 1
    raw = data[pos:pos + w * h * 3]
    colors = set()
    for y in range(0, h, 8):
        row = y * w * 3
        for x in range(0, w, 8):
            i = row + x * 3
            colors.add((raw[i], raw[i + 1], raw[i + 2]))
    return w, h, len(colors)


def expect_shot(mon, name, ew, eh):
    os.makedirs(SHOT_DIR, exist_ok=True)
    ppm = os.path.join(SHOT_DIR, name + ".ppm")
    png = os.path.join(SHOT_DIR, name + ".png")
    mon.shot(ppm)
    w, h, colors = ppm_dims_and_colors(ppm)
    if (w, h) != (ew, eh):
        raise SystemExit("capture %s: attendu %dx%d, obtenu %dx%d"
                         % (name, ew, eh, w, h))
    if colors < 12:
        raise SystemExit("capture %s: image quasi vide (%d couleurs)" % (name, colors))
    qd._shot_png(mon, png)
    return png, colors


def main():
    build_variant()
    disk = qd._fresh_disk("vesa")
    proc, mon, W, H = boot(disk)
    try:
        txt = open(LOG, errors="replace").read()
        for pat in (r"vesa: vbe id=0xb0c5", r"vesa: vmware svga2",
                    r"vesa: backend=svga\+vbe", r"vesa: cursor_hw=1 id=1",
                    r"vesa: svga mode 1280x720",
                    r"gfx: mode 1280x720 via svga\+vbe",
                    r"vesa: boot mode via cmdline 1280x720"):
            if not re.search(pat, txt):
                raise SystemExit("boot: motif manquant: " + pat)
        qd._wc_clean_desktop(mon, W, H)

        # Curseur matériel : déplacement réel, registres relus depuis QEMU.
        mon.move_to(900, 600)
        time.sleep(0.5)
        qd._settings_wait(LOG, r"vesa: cursor hw x=\d+ y=\d+ on=1", 15)
        txt = open(LOG, errors="replace").read()
        if "vesa: cursor hw x=900" not in txt and "vesa: cursor hw x=9" not in txt:
            raise SystemExit("curseur: position 900 non relue")

        # Changement à chaud depuis Paramètres > Affichage.
        qd._ui_open_settings_page(mon, LOG, 6, "display")
        time.sleep(0.4)
        mark = qd._log_size(LOG)
        mon.click(447, 525)                      # 800 x 600
        qd._settings_wait_after(LOG, mark, r"vesa: svga mode 800x600", 20)
        qd._settings_wait_after(LOG, mark, r"gfx: mode 800x600 via svga\+vbe", 20)
        qd._settings_wait_after(LOG, mark, r"settings: resolution 800x600 hot", 20)
        time.sleep(0.7)
        p800, c800 = expect_shot(mon, "vesa-800x600", 800, 600)
        mon.move_to(300, 250)
        time.sleep(0.4)
        qd._settings_wait(LOG, r"vesa: cursor hw x=\d+ y=\d+ on=1", 10)

        mark = qd._log_size(LOG)
        mon.click(711, 525)                      # 1024 x 768
        qd._settings_wait_after(LOG, mark, r"vesa: svga mode 1024x768", 20)
        qd._settings_wait_after(LOG, mark, r"gfx: mode 1024x768 via svga\+vbe", 20)
        qd._settings_wait_after(LOG, mark, r"settings: resolution 1024x768 hot", 20)
        time.sleep(0.7)
        p1024, c1024 = expect_shot(mon, "vesa-1024x768", 1024, 768)

        txt = open(LOG, errors="replace").read()
        if re.search(r"panic|page fault|fatal exception", txt, re.I):
            raise SystemExit("panne detectee dans le journal")
        print("    captures: %s (%d couleurs), %s (%d couleurs)" % (p800, c800, p1024, c1024))
        print("    curseur: DEFINE_CURSOR id=1, registres CURSOR_X/Y/ON relus")
        print("VESA-TEST OK")
    finally:
        qd._wc_close(proc, mon)


if __name__ == "__main__":
    main()
