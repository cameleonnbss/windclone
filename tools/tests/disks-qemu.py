#!/usr/bin/env python3
"""WindClone multi-disk end-to-end driver.

Boots windclone.iso with three ATA disks at once:
  * primary master  : 64 MiB FAT16 superfloppy (WIN16)
  * primary slave   : 96 MiB FAT32 superfloppy (WIN32, LFN)
  * secondary slave : 3 MiB disk with an MBR primary partition holding FAT12 (WIN12)

The first boot drives the shell and the graphical Explorer/Bloc-notes, the
second boot drives the shell again to prove persistence.  The caller checks
the four images on the host with mtools afterwards.
"""
import os, sys, re, time, subprocess, importlib.util

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
spec = importlib.util.spec_from_file_location("qd", os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

def usage():
    raise SystemExit("usage: disks-qemu.py <iso> <workdir>")

def start_vm(iso, work, tag, d16, d32, dmbr, shot=None):
    log = os.path.join(work, tag + ".log")
    monp = os.path.join(work, tag + ".mon")
    qmpp = os.path.join(work, tag + ".qmp")
    for f in (log, monp, qmpp):
        if os.path.exists(f):
            os.remove(f)
    qd.LOG = log
    cmd = ["qemu-system-x86_64"]
    if os.path.isdir("/tmp/qemu-data"):
        cmd += ["-L", "/tmp/qemu-data"]
    cmd += ["-boot", "d", "-cdrom", iso, "-m", "512",
           "-display", "none", "-no-reboot", "-rtc", "base=2026-08-21T05:37:13,clock=vm",
           "-drive", "file=%s,format=raw,if=ide,index=0" % d16,
           "-drive", "file=%s,format=raw,if=ide,index=1" % d32,
           "-drive", "file=%s,format=raw,if=ide,index=3" % dmbr,
           "-serial", "file:%s" % log,
           "-monitor", "unix:%s,server,nowait" % monp,
           "-qmp", "unix:%s,server,nowait" % qmpp]
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(180):
        time.sleep(0.5)
        if os.path.exists(log) and "gfx: desktop composited" in open(log, errors="replace").read():
            break
    else:
        proc.terminate()
        raise SystemExit("desktop never came up (%s)" % log)
    text = open(log, errors="replace").read()
    m = re.search(r"gfx: desktop composited (\d+)x(\d+)", text)
    if not m:
        raise SystemExit("no framebuffer size in %s" % log)
    W, H = int(m.group(1)), int(m.group(2))
    mon = qd.Monitor(monp, log)
    mon.qmp = qd.Qmp(qmpp)
    # First boot on a fresh ISO shows OOBE (default name "user"): press
    # Enter once, as a user does, before the sign-in screen.
    if ("wm: oobe activated" in qd.read_log()
            and "wm: oobe complete" not in qd.read_log()):
        mon.key("ret")
        qd.wait_serial(r"wm: oobe complete")
    qd.wait_serial(r"wm: login ready")
    lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
    mon.click(lx + 455, ly + 175)
    qd.wait_serial(r"wm: login layout qwerty")
    fm = len(qd.read_log())
    mon.key("ret")
    qd.wait_serial(r"wm: login session")
    qd.wait_serial_after(fm, r"gfx: flip ")
    return proc, mon, log

def stop_vm(proc, mon):
    try:
        mon.close()
        if mon.qmp is not None:
            mon.qmp.close()
    except Exception:
        pass
    try:
        proc.wait(timeout=8)
    except Exception:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
    time.sleep(0.4)

def fail(msg):
    raise SystemExit("disks-qemu: " + msg + "\n--- serial tail ---\n" +
                     "\n".join(qd.read_log().splitlines()[-40:]))

def wait(pat, timeout=40):
    try:
        return qd.wait_serial(pat, timeout=timeout)
    except SystemExit as e:
        fail("waiting %r: %s" % (pat, e))

def fast_type(mon, text):
    """Type faster than Monitor.type_text: pipeline HMP sendkey commands and
    only sleep enough for the PS/2/8042 + shell to keep up."""
    for ch in text:
        if "A" <= ch <= "Z":
            name = "shift-" + ch.lower()
        else:
            name = qd.KEYMAP.get(ch, ch)
        mon.s.sendall(("sendkey %s\n" % name).encode())
        time.sleep(0.04)
    time.sleep(0.08)

def run(mon, line, pat, timeout=40):
    mark = len(qd.read_log())
    fast_type(mon, line + "\n")
    try:
        _, m = qd.wait_serial_after(mark, pat, timeout=timeout)
    except SystemExit as e:
        fail("command %r: %s" % (line, e))
    return mark, m

def expect(text, pat, what):
    if not re.search(pat, text):
        fail("missing %s (%r)" % (what, pat))

def boot1(iso, work, d16, d32, dmbr):
    proc, mon, log = start_vm(iso, work, "boot1", d16, d32, dmbr)
    try:
        text = open(log, errors="replace").read()
        # Safe data-disk policy: a disk holding FAT is never selected.
        expect(text, r"disk: no WindClone data disk, persistence disabled",
               "FAT volumes protected from WindClone persistence")
        expect(text, r"vol: D: FAT16 \"WIN16\" 67108864 bytes", "D: volume size")
        expect(text, r"vol: E: FAT32 \"WIN32\" 100663296 bytes", "E: volume size")
        expect(text, r"vol: F: FAT12 \"WIN12\" 2097152 bytes", "F: volume size")
        expect(text, r"vol: C: WindClone \"WindClone\"", "C: store")

        run(mon, "volumes", r"shell: volume D: FAT16 \"WIN16\" total=67108864 free=\d+ ata=0")
        wait(r"shell: volume E: FAT32 \"WIN32\" total=100663296 free=\d+ ata=1")
        wait(r"shell: volume F: FAT12 \"WIN12\" total=2097152 free=\d+ ata=3")
        wait(r"shell: volume C: WindClone \"WindClone\" total=33554432 free=\d+ ata=-1")
        wait(r"shell: ata 0 primary master model=QEMU HARDDISK sectors=131072 lba48=0")
        wait(r"shell: ata 1 primary slave model=QEMU HARDDISK sectors=196608 lba48=0")
        wait(r"shell: ata 3 secondary slave model=QEMU HARDDISK sectors=6144 lba48=0")

        # Correct volume, exact size and content on each filesystem.
        run(mon, "dir D:/", r"shell: dir D:/ shows 2 entries, 123 bytes")
        run(mon, "type D:/FROM16.TXT", r"shell: type D:/FROM16.TXT \(17 bytes\)")
        wait(r"hello from fat16")
        run(mon, "dir E:/", r"shell: dir E:/ shows 2 entries, 36 bytes")
        run(mon, "type E:/LongFileName32.txt", r"shell: type E:/LongFileName32.txt \(19 bytes\)")
        wait(r"long name on fat32")
        run(mon, "dir F:/", r"shell: dir F:/ shows 1 entries, 25 bytes")
        run(mon, "type F:/TWELVE.TXT", r"shell: type F:/TWELVE.TXT \(25 bytes\)")
        wait(r"hello from mbr partition")

        # Shell mutations: mkdir, redirect/write, rename, copy across disks, delete.
        run(mon, "md D:/SUB", r"shell: md D:/SUB")
        run(mon, "md D:/SUB/DEEP", r"shell: md D:/SUB/DEEP")
        run(mon, "echo bonjour > D:/SUB/HELLO.TXT", r"shell: redirect closed fd \d+")
        run(mon, "type D:/SUB/HELLO.TXT", r"shell: type D:/SUB/HELLO.TXT \(8 bytes\)")
        wait(r"bonjour")
        run(mon, "ren D:/SUB/HELLO.TXT D:/SUB/HI.TXT",
            r"shell: renamed D:/SUB/HELLO.TXT -> D:/SUB/HI.TXT")
        run(mon, "copy D:/FROM16.TXT E:/COPY.TXT", r"shell: copy exited with 0")
        run(mon, "type E:/COPY.TXT", r"shell: type E:/COPY.TXT \(17 bytes\)")
        run(mon, "copy E:/COPY.TXT D:/BACK.TXT", r"shell: copy exited with 0")
        run(mon, "type D:/BACK.TXT", r"shell: type D:/BACK.TXT \(17 bytes\)")
        run(mon, "del D:/SUB/HI.TXT", r"shell: deleted D:/SUB/HI.TXT")
        run(mon, "rd D:/SUB/DEEP", r"shell: rd D:/SUB/DEEP")
        run(mon, "rd D:/SUB", r"shell: rd D:/SUB")
        run(mon, "md E:/LongDirectoryName", r"shell: md E:/LongDirectoryName")
        run(mon, "md E:/LongDirectoryName/SubFolder", r"shell: md E:/LongDirectoryName/SubFolder")
        run(mon, "rd E:/LongDirectoryName/SubFolder", r"shell: rd E:/LongDirectoryName/SubFolder")
        run(mon, "rd E:/LongDirectoryName", r"shell: rd E:/LongDirectoryName")
        run(mon, "echo fat12 > F:/SMALL.TXT", r"shell: redirect closed fd \d+")
        run(mon, "type F:/SMALL.TXT", r"shell: type F:/SMALL.TXT \(6 bytes\)")
        wait(r"fat12")

        # Explorer: volumes in the rail, create a folder on D:, copy a file to E:.
        mon.double_click(qd.ICON_X + qd.ICON_W // 2, 108 + 30)
        wait(r"wm: explorer opened")
        mon.click(150, 464)                      # D: WIN16 in the sidebar
        wait(r"wm: explorer drive D: WIN16 FAT16 67108864 bytes")
        wait(r"wm: explorer rows 3")
        mon.click(150, 118)                      # Nouveau dossier
        wait(r"wm: explorer dialog new folder")
        fast_type(mon, "UIFOLDER")
        mon.key("ret")
        wait(r"wm: explorer mkdir D:/UIFOLDER")
        time.sleep(0.3)
        mon.click(400, 267)                      # 3rd row: FROM16.TXT (two files + folder)
        wait(r"wm: explorer select FROM16.TXT")
        mon.click(280, 118)                      # Copier
        wait(r"wm: explorer copy D:/FROM16.TXT")
        mon.click(150, 490)                      # E: WIN32 in the sidebar
        wait(r"wm: explorer drive E: WIN32 FAT32 100663296 bytes")
        wait(r"wm: explorer rows 3")
        mon.click(455, 118)                      # Coller
        wait(r"wm: explorer paste D:/FROM16.TXT -> E:/FROM16.TXT")
        wait(r"wm: explorer copy result 1 files, 17 bytes")
        time.sleep(0.5)
        mon.shot("/tmp/wc-disks-explorer.png")

        # Bloc-notes: open a file from FAT32, Save As through the dialog onto FAT16.
        mon.double_click(400, 241)               # E:/FROM16.TXT (2nd row, after COPY.TXT)
        wait(r"wm: explorer notewin E:/FROM16.TXT")
        time.sleep(0.5)
        mon.qmp.chord("ctrl-y")
        time.sleep(0.4)
        # Save As pre-fills the current file name: clear it before typing the
        # new absolute path on D:.
        for _ in range(20):
            mon.key("backspace")
        fast_type(mon, "D:/NOTE.TXT")
        mon.key("ret")
        wait(r"wm: notewin saved D:/NOTE.TXT")
        time.sleep(0.5)
    finally:
        stop_vm(proc, mon)

def boot2(iso, work, d16, d32, dmbr):
    proc, mon, log = start_vm(iso, work, "boot2", d16, d32, dmbr)
    try:
        text = open(log, errors="replace").read()
        expect(text, r"disk: no WindClone data disk, persistence disabled",
               "FAT volumes still protected on reboot")
        expect(text, r"vol: D: FAT16 \"WIN16\" 67108864 bytes", "D: re-mounted after reboot")
        expect(text, r"vol: E: FAT32 \"WIN32\" 100663296 bytes", "E: re-mounted after reboot")
        expect(text, r"vol: F: FAT12 \"WIN12\" 2097152 bytes", "F: re-mounted after reboot")

        run(mon, "volumes", r"shell: volume D: FAT16 \"WIN16\" total=67108864 free=\d+ ata=0")
        wait(r"shell: volume E: FAT32 \"WIN32\" total=100663296 free=\d+ ata=1")
        wait(r"shell: volume F: FAT12 \"WIN12\" total=2097152 free=\d+ ata=3")
        run(mon, "dir D:/", r"shell: dir D:/ shows 5 entries, 157 bytes")
        run(mon, "dir D:/UIFOLDER", r"shell: dir D:/UIFOLDER shows 0 entries, 0 bytes")
        run(mon, "type D:/BACK.TXT", r"shell: type D:/BACK.TXT \(17 bytes\)")
        wait(r"hello from fat16")
        run(mon, "type D:/NOTE.TXT", r"shell: type D:/NOTE.TXT \(17 bytes\)")
        run(mon, "dir E:/", r"shell: dir E:/ shows 4 entries, 70 bytes")
        run(mon, "type E:/FROM16.TXT", r"shell: type E:/FROM16.TXT \(17 bytes\)")
        run(mon, "type E:/COPY.TXT", r"shell: type E:/COPY.TXT \(17 bytes\)")
        run(mon, "type E:/LongFileName32.txt", r"shell: type E:/LongFileName32.txt \(19 bytes\)")
        run(mon, "type F:/SMALL.TXT", r"shell: type F:/SMALL.TXT \(6 bytes\)")
        wait(r"fat12")
    finally:
        stop_vm(proc, mon)

def main():
    if len(sys.argv) < 3:
        usage()
    iso, work = sys.argv[1], sys.argv[2]
    d16 = os.path.join(work, "d16.img")
    d32 = os.path.join(work, "d32.img")
    dmbr = os.path.join(work, "mbr.img")
    mode = sys.argv[3] if len(sys.argv) > 3 else "all"
    if mode in ("boot1", "all"):
        boot1(iso, work, d16, d32, dmbr)
        print("    ok: disks boot 1 (shell + Explorer + Bloc-notes)")
    if mode in ("boot2", "all"):
        boot2(iso, work, d16, d32, dmbr)
        print("    ok: disks boot 2 (persistence across reboot)")

if __name__ == "__main__":
    main()
