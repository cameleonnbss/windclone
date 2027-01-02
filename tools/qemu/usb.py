#!/usr/bin/env python3
"""WindClone USB mass-storage end-to-end driver.

Boots windclone.iso with one 64 MiB FAT16 superfloppy attached to an emulated
UHCI controller (`-device usb-storage`):

  * the kernel must find the UHCI controller (8086:7020), enumerate the
    mass-storage interface (class 0x08 / subclass 0x06 / protocol 0x50),
    speak Bulk-Only Transport and SCSI, and register it as ata slot 5;
  * D: must come from that USB mass-storage key (`ata=5`);
  * the shell reads /USB.TXT written by mtools before boot, writes new files,
    creates and removes directory entries, and deletes the original file;
  * the host checks the FAT16 image after boot 1 with fsck.vfat and mtools;
  * a second boot over the same image proves persistence.

    usb-test.py <iso> [workdir]
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

WORK = "/tmp/wc-usb-test"
IMG = os.path.join(WORK, "usb.img")
SRC = os.path.join(WORK, "USB.TXT")
LOG = ""
MON = ""
QMP = ""


def fail(msg):
    tail = ""
    if LOG:
        try:
            tail = "\n--- serial tail ---\n" + "\n".join(open(LOG, errors="replace").read().splitlines()[-50:])
        except OSError:
            pass
    raise SystemExit("usb-test: " + msg + tail)


def run_host(cmd, text=True):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=text)
    return p.returncode, p.stdout or ""


def make_disk():
    os.makedirs(WORK, exist_ok=True)
    if os.path.exists(IMG):
        os.remove(IMG)
    with open(IMG, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    rc, out = run_host(["mkfs.vfat", "-F", "16", "-n", "WINUSB", IMG])
    if rc != 0:
        fail("mkfs.vfat failed: " + out)
    with open(SRC, "wb") as fh:
        fh.write(b"hello from usb\n")
    rc, out = run_host(["mcopy", "-i", IMG, SRC, "::/USB.TXT"])
    if rc != 0:
        fail("mcopy failed: " + out)


def start_vm(iso, tag):
    global LOG, MON, QMP
    LOG = os.path.join(WORK, tag + ".log")
    MON = os.path.join(WORK, tag + ".mon")
    QMP = os.path.join(WORK, tag + ".qmp")
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    qd.LOG = LOG
    cmd = ["qemu-system-x86_64", "-boot", "d", "-cdrom", iso, "-m", "512",
           "-display", "none", "-no-reboot",
           "-rtc", "base=2026-08-21T05:37:13,clock=vm",
           "-drive", "file=%s,format=raw,if=none,id=usbdisk" % IMG,
           "-device", "piix3-usb-uhci",
           "-device", "usb-storage,drive=usbdisk,serial=WCUSB001",
           "-serial", "file:%s" % LOG,
           "-monitor", "unix:%s,server,nowait" % MON,
           "-qmp", "unix:%s,server,nowait" % QMP]
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(240):
        time.sleep(0.5)
        try:
            if "gfx: desktop composited" in open(LOG, errors="replace").read():
                break
        except OSError:
            pass
    else:
        proc.terminate()
        fail("desktop never came up (%s)" % LOG)
    text = open(LOG, errors="replace").read()
    m = re.search(r"gfx: desktop composited (\d+)x(\d+)", text)
    if not m:
        fail("no framebuffer size in " + LOG)
    W, H = int(m.group(1)), int(m.group(2))
    mon = qd.Monitor(MON, LOG)
    mon.qmp = qd.Qmp(QMP)
    if ("wm: oobe activated" in qd.read_log()
            and "wm: oobe complete" not in qd.read_log()):
        mark = len(qd.read_log())
        mon.key("ret")
        qd.wait_serial_after(mark, r"wm: oobe complete", timeout=60)
    if "wm: login ready" in qd.read_log():
        flow = "login"
    else:
        flow = qd.wait_login_or_desktop(0, timeout=30)
    if flow == "login":
        qd.wait_serial(r"wm: login ready")
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        for _ in range(4):
            mon.click(lx + 455, ly + 175)
            time.sleep(0.4)
            if "wm: login layout qwerty" in qd.read_log():
                break
        fm = len(qd.read_log())
        mon.key("ret")
        qd.wait_serial(r"wm: login session")
        qd.wait_serial_after(fm, r"gfx: flip ")
    try:
        qd.wait_serial(r"boot: startup demo complete", timeout=90)
    except SystemExit:
        pass
    return proc, mon, W, H


def stop_vm(proc, mon):
    try:
        if mon.qmp is not None:
            mon.qmp.cmd("quit")
    except Exception:
        pass
    try:
        mon.close()
        if mon.qmp is not None:
            mon.qmp.close()
    except Exception:
        pass
    try:
        proc.wait(timeout=10)
    except Exception:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
    time.sleep(0.4)


def wait(pat, timeout=40):
    try:
        return qd.wait_serial(pat, timeout=timeout)
    except SystemExit as e:
        fail("waiting %r: %s" % (pat, e))


def fast_type(mon, text):
    for ch in text:
        if "A" <= ch <= "Z":
            name = "shift-" + ch.lower()
        else:
            name = qd.KEYMAP.get(ch, ch)
        mon.s.sendall(("sendkey %s\n" % name).encode())
        time.sleep(0.04)
    time.sleep(0.08)


def shell(mon, line, pat, timeout=40):
    mark = len(qd.read_log())
    fast_type(mon, line + "\n")
    try:
        return qd.wait_serial_after(mark, pat, timeout=timeout)
    except SystemExit as e:
        fail("command %r: %s" % (line, e))


def expect(text, pat, what):
    if not re.search(pat, text):
        fail("missing %s (%r)" % (what, pat))


def boot1(iso):
    proc, mon, W, H = start_vm(iso, "boot1")
    try:
        text = open(LOG, errors="replace").read()
        expect(text, r"usb: uhci 8086:7020 io=0x[0-9a-f]+ fl=0x[0-9a-f]+", "UHCI controller")
        expect(text, r"usb: MSC addr=\d+ vid=0x[0-9a-f]+ pid=0x[0-9a-f]+ ep_in=0x[0-9a-f]+ ep_out=0x[0-9a-f]+ mps=\d+/\d+",
               "USB mass storage endpoints")
        expect(text, r"usb: MSC INQUIRY vendor=\"[^\"]+\" product=\"[^\"]+\" rev=\"[^\"]+\"",
               "SCSI INQUIRY")
        expect(text, r'usb: MSC model "[^"]+" sectors=131072 lba=512 - registered as ata slot 5',
               "READ CAPACITY + USB slot 5")
        expect(text, r"\[ata\] slot usb0: .*, sectors=131072 \(USB\)",
               "USB slot 5")
        expect(text, r'mount: D: FAT16 mounted read-write label="WINUSB".*check=ok',
               "FAT16 mount on USB")
        expect(text, r'vol: D: FAT16 "WINUSB" 67108864 bytes, free \d+ bytes, ata=5 part_lba=0',
               "volume D: from ata slot 5")

        shell(mon, "volumes", r'shell: volume D: FAT16 "WINUSB" total=67108864 free=\d+ ata=5')
        wait(r"shell: ata 5 usb0 model=[^\n]+ sectors=131072 lba48=\d")
        shell(mon, "dir D:/", r"shell: dir D:/ shows \d+ entries, \d+ bytes")
        shell(mon, "type D:/USB.TXT", r"shell: type D:/USB.TXT \(15 bytes\)")
        wait(r"hello from usb")

        shell(mon, "echo bonjour usb > D:/ECRIT.TXT", r"shell: redirect closed fd \d+")
        shell(mon, "type D:/ECRIT.TXT", r"shell: type D:/ECRIT.TXT \(12 bytes\)")
        wait(r"bonjour usb")
        shell(mon, "copy D:/ECRIT.TXT D:/COPIE.TXT", r"shell: copied D:/ECRIT.TXT -> D:/COPIE.TXT \(12 bytes\)")
        shell(mon, "md D:/REP", r"shell: md D:/REP")
        shell(mon, "echo ok > D:/REP/OK.TXT", r"shell: redirect closed fd \d+")
        shell(mon, "del D:/USB.TXT", r"shell: deleted D:/USB.TXT")
        shell(mon, "dir D:/", r"shell: dir D:/ shows \d+ entries")
        shell(mon, "type D:/REP/OK.TXT", r"shell: type D:/REP/OK.TXT \(3 bytes\)")
    finally:
        stop_vm(proc, mon)

    rc, out = run_host(["fsck.vfat", "-n", IMG])
    if rc != 0:
        fail("fsck.vfat reported errors after boot 1: " + out)
    rc, out = run_host(["mtype", "-i", IMG, "::/ECRIT.TXT"])
    if rc != 0 or out != "bonjour usb\n":
        fail("host mtype ECRIT.TXT: rc=%d out=%r" % (rc, out))
    rc, out = run_host(["mdir", "-i", IMG, "::/"])
    if (rc != 0 or not re.search(r"ECRIT\s+TXT", out)
            or not re.search(r"COPIE\s+TXT", out)
            or not re.search(r"REP\s+<DIR>", out)
            or re.search(r"USB\s+TXT", out)):
        fail("host mdir listing unexpected: " + out)
    print("    ok: usb boot 1 (slot 5, D: WINUSB, read/write/delete, fsck.vfat clean)")


def boot2(iso):
    proc, mon, W, H = start_vm(iso, "boot2")
    try:
        text = open(LOG, errors="replace").read()
        expect(text, r'vol: D: FAT16 "WINUSB" 67108864 bytes, free \d+ bytes, ata=5 part_lba=0',
               "volume D: after reboot")
        shell(mon, "type D:/ECRIT.TXT", r"shell: type D:/ECRIT.TXT \(12 bytes\)")
        wait(r"bonjour usb")
        shell(mon, "type D:/COPIE.TXT", r"shell: type D:/COPIE.TXT \(12 bytes\)")
        shell(mon, "type D:/REP/OK.TXT", r"shell: type D:/REP/OK.TXT \(3 bytes\)")
    finally:
        stop_vm(proc, mon)
    print("    ok: usb boot 2 (files persist across reboot)")


def main():
    if len(sys.argv) < 2:
        raise SystemExit("usage: usb-test.py <iso> [workdir]")
    iso = sys.argv[1]
    global WORK, IMG, SRC
    if len(sys.argv) > 2:
        WORK = sys.argv[2]
        IMG = os.path.join(WORK, "usb.img")
        SRC = os.path.join(WORK, "USB.TXT")
    make_disk()
    boot1(iso)
    boot2(iso)
    print("USB-TEST OK")


if __name__ == "__main__":
    main()
