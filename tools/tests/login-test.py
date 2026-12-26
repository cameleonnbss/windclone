#!/usr/bin/env python3
"""QEMU smoke test for the login screen."""
import importlib.util, os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec); spec.loader.exec_module(qd)

LOG, MON, QMP = "/tmp/wc-login-1.log", "/tmp/wc-login-1-mon", "/tmp/wc-login-1-qmp"
PROC = [None]

def spawn(iso, disk):
    for f in (LOG, MON, QMP):
        try: os.remove(f)
        except FileNotFoundError: pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk,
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
        print("usage: login-test.py <iso> [disk]", file=sys.stderr); sys.exit(2)
    iso = sys.argv[1]; disk = sys.argv[2] if len(sys.argv) > 2 else "/tmp/wc-login.img"
    proc = spawn(iso, disk); PROC[0] = proc
    wait_serial(r"gfx: desktop composited (\d+)x(\d+)", 120)
    txt = read_log(); mm = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(mm.group(1)), int(mm.group(2))
    m = qd.Monitor(MON); m.qmp = qd.Qmp(QMP)
    # wait for login screen
    try:
        if "wm: oobe activated" in read_log() and "wm: oobe complete" not in read_log():
            m.key("ret")
            wait_serial(r"wm: oobe complete", 30)
        if "wm: login ready" not in read_log():
            m.qmp.chord("meta_l-l")
        wait_serial(r"wm: login ready", 120)
        print("login-test: OK login screen shown")
    except SystemExit as e:
        print("login-test: KO login screen not shown"); print(e); sys.exit(1)
    # press Enter (empty password) to open desktop
    lx, ly = max(0, (W - 640)//2), max(0, (H - 460)//2)
    m.click(lx + 455, ly + 175)
    time.sleep(0.5)
    m.key("ret")
    try:
        wait_serial(r"wm: login session", 30)
        print("login-test: OK desktop opened")
    except SystemExit as e:
        print("login-test: KO desktop not opened"); print(e); sys.exit(1)
    try: proc.kill()
    except Exception: pass
    print("LOGIN-TEST OK")

if __name__ == "__main__":
    main()
"""