#!/usr/bin/env python3
"""Prove /settings.ini persistence across a reboot, including a corrupt file."""
import importlib.util, os, socket, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(HERE, "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

LOG1 = "/tmp/wc-settings-1.log"
MON1 = "/tmp/wc-settings-1-mon"
QMP1 = "/tmp/wc-settings-1-qmp"
LOG2 = "/tmp/wc-settings-2.log"
MON2 = "/tmp/wc-settings-2-mon"
QMP2 = "/tmp/wc-settings-2-qmp"
LOG3 = "/tmp/wc-settings-3.log"
MON3 = "/tmp/wc-settings-3-mon"
QMP3 = "/tmp/wc-settings-3-qmp"
LOG4 = "/tmp/wc-settings-4.log"
MON4 = "/tmp/wc-settings-4-mon"
QMP4 = "/tmp/wc-settings-4-qmp"

def spawn(iso, disk, log, mon, qmp):
    for f in (log, mon, qmp):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    cmd = ["qemu-system-x86_64", "-cdrom", iso,
           "-drive", "file=%s,format=raw" % disk,
           "-m", "512", "-display", "none", "-no-reboot",
           "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
           "-serial", "file:%s" % log,
           "-monitor", "unix:%s,server,nowait" % mon,
           "-qmp", "unix:%s,server,nowait" % qmp]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def wait_desktop(log, timeout=90):
    for _ in range(timeout * 2):
        time.sleep(0.5)
        if os.path.exists(log) and "gfx: desktop composited" in open(log, errors="replace").read():
            return
    raise SystemExit("desktop never came up (%s)" % log)

def login(mon, qmp, W, H):
    m = qd.Monitor(mon)
    m.qmp = qd.Qmp(qmp)
    # wait for login ready via log not here; caller ensures
    lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
    m.click(lx + 455, ly + 175)
    time.sleep(0.5)
    m.key("ret")
    time.sleep(1.0)
    return m

def boot(iso, disk, log, mon, qmp):
    proc = spawn(iso, disk, log, mon, qmp)
    wait_desktop(log)
    text = open(log, errors="replace").read()
    mm = __import__("re").search(r"gfx: desktop composited (\d+)x(\d+)", text)
    if not mm:
        raise SystemExit("no framebuffer size")
    W, H = int(mm.group(1)), int(mm.group(2))
    # wait login ready
    for _ in range(120):
        time.sleep(0.5)
        if "wm: login ready" in open(log, errors="replace").read():
            break
    m = login(mon, qmp, W, H)
    # wait session
    for _ in range(120):
        time.sleep(0.5)
        if "wm: login session" in open(log, errors="replace").read():
            break
    return proc, W, H, m


def wait_serial(log, pattern, timeout=90):
    import re
    for _ in range(timeout * 2):
        time.sleep(0.5)
        txt = open(log, errors="replace").read()
        if re.search(pattern, txt):
            return
    raise SystemExit("serial never said %s" % pattern)

def qemu_quit(mon_path, pid):
    try:
        s = socket.socket(socket.AF_UNIX); s.settimeout(3)
        for _ in range(10):
            try:
                s.connect(mon_path); break
            except OSError:
                time.sleep(0.5)
        else:
            s = None
        if s is not None:
            data = b""
            while b"(qemu)" not in data:
                try:
                    chunk = s.recv(4096)
                except (socket.timeout, OSError):
                    break
                if not chunk:
                    break
                data += chunk
            try:
                s.sendall(b"quit\n")
            except OSError:
                pass
            s.settimeout(10)
            try:
                while True:
                    chunk = s.recv(4096)
                    if not chunk:
                        break
            except (socket.timeout, OSError):
                pass
            try:
                s.close()
            except OSError:
                pass
    except OSError:
        pass
    n = 0
    while n < 30:
        try:
            os.kill(pid, 0)
        except OSError:
            break
        time.sleep(0.5); n += 1
    try:
        os.kill(pid, 9)
    except OSError:
        pass

def shutdown(m, W, H, log):
    qd.LOG = log
    m.click(*qd.start_button())
    wait_serial(log, r"wm: start menu opened", 30)
    power_x = qd.menu_x() + 600 - 35
    power_y = qd.menu_pinned_show_y(H)
    m.click(power_x, power_y)
    wait_serial(log, r"wm: power menu opened", 30)
    try:
        m.click(W - 117, H - 48 - 59)
    except BrokenPipeError:
        pass
    wait_serial(log, r"power: shutdown requested|power: ACPI S5", 30)

def send_text(mon_path, keys):
    s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(mon_path)
    time.sleep(0.2); s.recv(4096)
    for k in keys:
        s.sendall(("sendkey %s\n" % k).encode())
        reply = b""
        while b"(qemu)" not in reply:
            chunk = s.recv(4096)
            if not chunk:
                break
            reply += chunk
        time.sleep(0.15)
    s.close()

def main():
    if len(sys.argv) != 3:
        print("usage: settings-persist.py <iso> <disk>", file=sys.stderr)
        sys.exit(2)
    iso, disk = sys.argv[1], sys.argv[2]

    # --- scenario 1: Settings screen writes /settings.ini ---
    for f in (disk,):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    # create empty disk
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc, W, H, m = boot(iso, disk, LOG1, MON1, QMP1)
    qd.LOG = LOG1
    # open settings
    m.click(54, 218)
    wait_serial(LOG1, r"wm: settings opened", 30)
    # accounts nav (index 3)
    m.click(205, 330)
    wait_serial(LOG1, r"wm: settings page 3", 30)
    # change name button
    m.click(427, 439)
    wait_serial(LOG1, r"settings: saved", 30)
    wait_serial(LOG1, r"settings: account name Test", 30)
    shutdown(m, W, H, LOG1)
    qemu_quit(MON1, proc.pid)
    time.sleep(1)

    # boot 2: expect Test
    proc2, W2, H2, m2 = boot(iso, disk, LOG2, MON2, QMP2)
    wait_serial(LOG2, r"boot: startup demo complete", 90)
    txt = open(LOG2, errors="replace").read()
    if "shell: user Test" not in txt:
        print("FAIL: settings did not persist (no 'shell: user Test')", file=sys.stderr)
        sys.exit(1)
    if "settings: loaded" not in txt:
        print("FAIL: settings: loaded missing", file=sys.stderr)
        sys.exit(1)
    qemu_quit(MON2, proc2.pid)
    time.sleep(1)

    # --- scenario 2: corrupt /settings.ini is ignored ---
    disk2 = disk + ".corrupt"
    try:
        os.remove(disk2)
    except FileNotFoundError:
        pass
    with open(disk2, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    proc3, W3, H3, m3 = boot(iso, disk2, LOG3, MON3, QMP3)
    qd.LOG = LOG3
    # focus terminal title bar
    tw = min(600, W3 - 40)
    tx = W3 - tw - 48
    ty = H3 - 48 - 380 - 60
    m3.click(tx + tw // 2, ty + 16)
    time.sleep(0.5)
    # type echo garbage > /settings.ini
    keys = list("echo garbage > /settings.ini")
    # map chars to key names
    keymap = {}
    for c in "abcdefghijklmnopqrstuvwxyz":
        keymap[c] = c
    for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ":
        keymap[c] = "shift-" + c.lower()
    keymap[" "] = "spc"
    keymap[">"] = "shift-dot"  # approximate? qemu uses shift-dot for >
    # Actually '>' is shift-. in US; qemu key name maybe 'dot' with shift
    # We'll send as shift-dot
    m3.type_text("echo garbage ")
    m3.key("shift-dot")
    m3.type_text(" /settings.ini")
    m3.key("ret")
    wait_serial(LOG3, r"shell: running 'echo' from the prompt", 30)
    time.sleep(2)
    shutdown(m3, W3, H3, LOG3)
    qemu_quit(MON3, proc3.pid)
    time.sleep(1)

    proc4, W4, H4, m4 = boot(iso, disk2, LOG4, MON4, QMP4)
    wait_serial(LOG4, r"boot: startup demo complete", 90)
    txt4 = open(LOG4, errors="replace").read()
    if "shell: user Florian" not in txt4:
        print("FAIL: corrupt settings did not fall back to Florian", file=sys.stderr)
        print(txt4[-500:], file=sys.stderr)
        sys.exit(1)
    qemu_quit(MON4, proc4.pid)
    print("settings persistence: OK")

if __name__ == "__main__":
    main()
