#!/usr/bin/env python3
"""Prove /settings.ini persistence across a reboot, including a corrupt file."""
import importlib.util, os, socket, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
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

def login(mon, qmp, W, H, log):
    m = qd.Monitor(mon)
    m.qmp = qd.Qmp(qmp)
    # First boot on a fresh ISO shows OOBE (default name "user"): press Enter.
    if "wm: oobe activated" in open(log, errors="replace").read():
        m.key("ret")
        for _ in range(60):
            time.sleep(0.5)
            if "wm: oobe complete" in open(log, errors="replace").read():
                break
    # After OOBE the merged look flow enters the session directly; lock it with
    # Win+L so the sign-in screen still runs.
    if "wm: login ready" not in open(log, errors="replace").read():
        m.qmp.chord("meta_l-l")
    for _ in range(120):
        time.sleep(0.5)
        if "wm: login ready" in open(log, errors="replace").read():
            break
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
    m = login(mon, qmp, W, H, log)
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
        m.click(W - 117, H - 81)
    except BrokenPipeError:
        pass
    wait_serial(log, r"wm: power shutdown confirm", 30)
    try:
        m.click((W - 360) // 2 + 90, (H - 130) // 2 + 86)   # Oui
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
    m.double_click(54, 218)
    wait_serial(LOG1, r"wm: settings opened", 30)
    # accounts nav (index 3)
    m.click(205, 330)
    wait_serial(LOG1, r"wm: settings page 3", 30)
    # click the name field to edit
    m.click(595, 413)
    wait_serial(LOG1, r"settings: editing account name", 30)
    # clear and type Test
    for _ in range(8):
        m.key("backspace")
    m.type_text("Test")
    m.key("ret")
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
    if "shell: user user" not in txt4:
        print("FAIL: corrupt settings did not fall back to user", file=sys.stderr)
        print(txt4[-500:], file=sys.stderr)
        sys.exit(1)
    qemu_quit(MON4, proc4.pid)

    # --- scenario 3: wallpaper persists ---
    disk3 = disk + ".wall"
    try: os.remove(disk3)
    except FileNotFoundError: pass
    with open(disk3, "wb") as fh: fh.truncate(64 * 1024 * 1024)
    proc5, W5, H5, m5 = boot(iso, disk3, "/tmp/wc-settings-5.log", "/tmp/wc-settings-5-mon", "/tmp/wc-settings-5-qmp")
    qd.LOG = "/tmp/wc-settings-5.log"
    m5.double_click(54, 218)
    wait_serial("/tmp/wc-settings-5.log", r"wm: settings opened", 30)
    m5.click(205, 250)
    wait_serial("/tmp/wc-settings-5.log", r"wm: settings page 1", 30)
    # choose second wallpaper thumbnail
    m5.click(614, 267)
    wait_serial("/tmp/wc-settings-5.log", r"settings: saved", 30)
    shutdown(m5, W5, H5, "/tmp/wc-settings-5.log")
    qemu_quit("/tmp/wc-settings-5-mon", proc5.pid)
    time.sleep(1)
    proc6, W6, H6, m6 = boot(iso, disk3, "/tmp/wc-settings-6.log", "/tmp/wc-settings-6-mon", "/tmp/wc-settings-6-qmp")
    wait_serial("/tmp/wc-settings-6.log", r"boot: startup demo complete", 90)
    txt6 = open("/tmp/wc-settings-6.log", errors="replace").read()
    if "wm: wallpaper style 2" not in txt6:
        print("FAIL: wallpaper did not persist", file=sys.stderr); sys.exit(1)
    qemu_quit("/tmp/wc-settings-6-mon", proc6.pid)
    time.sleep(1)

    # --- scenario 4: theme persists ---
    disk4 = disk + ".theme"
    try: os.remove(disk4)
    except FileNotFoundError: pass
    with open(disk4, "wb") as fh: fh.truncate(64 * 1024 * 1024)
    proc7, W7, H7, m7 = boot(iso, disk4, "/tmp/wc-settings-7.log", "/tmp/wc-settings-7-mon", "/tmp/wc-settings-7-qmp")
    qd.LOG = "/tmp/wc-settings-7.log"
    m7.double_click(54, 218)
    wait_serial("/tmp/wc-settings-7.log", r"wm: settings opened", 30)
    m7.click(205, 250)
    wait_serial("/tmp/wc-settings-7.log", r"wm: settings page 1", 30)
    # theme toggle at content x~347, cw~534 -> x 825..875, y ~491..523
    m7.click(850, 507)
    wait_serial("/tmp/wc-settings-7.log", r"settings: theme dark", 30)
    shutdown(m7, W7, H7, "/tmp/wc-settings-7.log")
    qemu_quit("/tmp/wc-settings-7-mon", proc7.pid)
    time.sleep(1)
    proc8, W8, H8, m8 = boot(iso, disk4, "/tmp/wc-settings-8.log", "/tmp/wc-settings-8-mon", "/tmp/wc-settings-8-qmp")
    wait_serial("/tmp/wc-settings-8.log", r"boot: startup demo complete", 90)
    txt8 = open("/tmp/wc-settings-8.log", errors="replace").read()
    if "wm: theme dark" not in txt8:
        print("FAIL: theme did not persist", file=sys.stderr); sys.exit(1)
    qemu_quit("/tmp/wc-settings-8-mon", proc8.pid)
    time.sleep(1)

    # --- scenario 5: interface size persists ---
    disk5 = disk + ".size"
    try: os.remove(disk5)
    except FileNotFoundError: pass
    with open(disk5, "wb") as fh: fh.truncate(64 * 1024 * 1024)
    proc9, W9, H9, m9 = boot(iso, disk5, "/tmp/wc-settings-9.log", "/tmp/wc-settings-9-mon", "/tmp/wc-settings-9-qmp")
    qd.LOG = "/tmp/wc-settings-9.log"
    m9.double_click(54, 218)
    wait_serial("/tmp/wc-settings-9.log", r"wm: settings opened", 30)
    m9.click(205, 250)
    wait_serial("/tmp/wc-settings-9.log", r"wm: settings page 1", 30)
    m9.click(850, 567)
    wait_serial("/tmp/wc-settings-9.log", r"settings: size large", 30)
    shutdown(m9, W9, H9, "/tmp/wc-settings-9.log")
    qemu_quit("/tmp/wc-settings-9-mon", proc9.pid)
    time.sleep(1)
    proc10, W10, H10, m10 = boot(iso, disk5, "/tmp/wc-settings-10.log", "/tmp/wc-settings-10-mon", "/tmp/wc-settings-10-qmp")
    wait_serial("/tmp/wc-settings-10.log", r"boot: startup demo complete", 90)
    txt10 = open("/tmp/wc-settings-10.log", errors="replace").read()
    if "wm: interface size large" not in txt10:
        print("FAIL: interface size did not persist", file=sys.stderr); sys.exit(1)
    qemu_quit("/tmp/wc-settings-10-mon", proc10.pid)
    time.sleep(1)

    print("settings persistence: OK")

if __name__ == "__main__":
    main()
