#!/usr/bin/env python3
"""QEMU smoke test for removable FAT disk support."""
import importlib.util, os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec); spec.loader.exec_module(qd)

LOG, MON, QMP = "/tmp/wc-disk-1.log", "/tmp/wc-disk-1-mon", "/tmp/wc-disk-1-qmp"
PROC = [None]

def spawn(iso, disk, fatdisk):
    for f in (LOG, MON, QMP):
        try: os.remove(f)
        except FileNotFoundError: pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk,
           "-drive", "file=%s,format=raw" % fatdisk,
           "-m", "512", "-display", "none", "-no-reboot",
           "-serial", "file:%s" % LOG,
           "-monitor", "unix:%s,server,nowait" % MON,
           "-qmp", "unix:%s,server,nowait" % QMP]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def read_log():
    try: return open(LOG, errors="replace").read()
    except OSError: return ""

def wait_serial(pattern, timeout=60, after=0):
    for _ in range(timeout*4):
        txt = read_log()
        m = re.search(pattern, txt[after:])
        if m: return after + m.start(), m
        time.sleep(0.25)
    if PROC[0] is not None:
        try: PROC[0].kill()
        except Exception: pass
    raise SystemExit("serial never said %s\n--- tail ---\n%s" % (pattern, read_log()[-1800:]))

def main():
    if len(sys.argv) < 2:
        print("usage: disk-test.py <iso> [disk]", file=sys.stderr); sys.exit(2)
    iso = sys.argv[1]; disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-disk.img"
    fatdisk = "/tmp/wc-fat.img"
    # create a small FAT image if missing
    if not os.path.exists(fatdisk):
        subprocess.run(["dd", "if=/dev/zero", "of="+fatdisk, "bs=1M", "count=32"], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["mkfs.fat", "-F", "32", fatdisk], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    proc = spawn(iso, disk, fatdisk); PROC[0] = proc
    wait_serial(r"gfx: desktop composited (\d+)x(\d+)", 120)
    # wait for removable disk marker
    try:
        wait_serial(r"wm: removable disk", 60)
        print("disk-test: OK removable disk detected")
    except SystemExit as e:
        print("disk-test: KO removable disk NOT detected")
        print(e); sys.exit(1)
    # cleanup
    try: proc.kill()
    except Exception: pass
    print("DISK-TEST OK")

if __name__ == "__main__":
    main()
"""