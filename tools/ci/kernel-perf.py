#!/usr/bin/env python3
"""WindClone kernel performance audit.

Boots the ISO headless on BIOS, waits for the startup demo to finish, prints
every `perf:` line and exits. Exit status 0 only when the boot milestones, the
microbenchmarks and the runtime summary are all present.

Usage: tools/ci/kernel-perf.py [windclone.iso] [--timeout 120]
"""
import os
import re
import subprocess
import sys
import time

iso = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith("--") else "windclone.iso"
timeout = 120
for i, a in enumerate(sys.argv):
    if a == "--timeout" and i + 1 < len(sys.argv):
        timeout = int(sys.argv[i + 1])
log = os.environ.get("WM_LOG", "/tmp/wc-perf.log")
qmp = "/tmp/wc-perf-qmp"
for f in (log, qmp):
    try:
        os.remove(f)
    except FileNotFoundError:
        pass

cmd = [
    "qemu-system-x86_64", "-cdrom", iso, "-m", "512", "-display", "none",
    "-no-reboot", "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
    "-serial", "file:" + log, "-qmp", "unix:%s,server,nowait" % qmp,
]
p = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
deadline = time.time() + timeout
text = ""
try:
    while time.time() < deadline:
        if os.path.exists(log):
            text = open(log, "rb").read().decode("latin-1", "replace")
            if "boot: startup demo complete" in text and "perf: bench text_ui" in text:
                break
            if "KERNEL PANIC" in text or "CPU EXCEPTION" in text:
                break
        time.sleep(0.25)
    # Quit through QMP so the serial file is flushed.
    if os.path.exists(qmp):
        import socket
        try:
            s = socket.socket(socket.AF_UNIX)
            s.settimeout(2)
            s.connect(qmp)
            s.sendall(b'{"execute":"qmp_capabilities"}\n')
            time.sleep(0.1)
            s.sendall(b'{"execute":"quit"}\n')
            time.sleep(0.2)
            s.close()
        except OSError:
            pass
finally:
    try:
        p.wait(timeout=5)
    except Exception:
        p.kill()

text = open(log, "rb").read().decode("latin-1", "replace") if os.path.exists(log) else ""
lines = [l.strip() for l in text.splitlines() if l.strip().startswith("perf:")]
for l in lines:
    print(l)
need = [
    "perf: boot total",
    "perf: boot desktop",
    "perf: bench text_ui",
    "perf: syscalls=",
    "perf: pmm_free=",
]
missing = [n for n in need if not any(n in l for l in lines)]
if missing:
    print("FAIL: missing perf markers: " + ", ".join(missing))
    tail = "\n".join(text.splitlines()[-15:])
    print("--- serial tail ---\n" + tail)
    sys.exit(1)
m = re.search(r"perf: bench text_ui=400 reps (\d+) ms text8=400 reps (\d+) ms flip=8x320x200 (\d+) ms", text)
if not m:
    print("FAIL: malformed bench line")
    sys.exit(1)
print("PERF OK: text_ui=%s ms text8=%s ms flip=%s ms" % m.groups())
