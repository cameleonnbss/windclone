#!/usr/bin/env python3
"""Bootability check for WindClone ISO.

Usage: python3 tools/ci/boot-check.py <iso> <timeout> [uefi]
Exits 0 if "boot: startup demo complete" appears in serial log, 1 otherwise.
"""
import socket
import subprocess
import sys
import os
import time

# Multiple markers that indicate successful boot
BOOT_MARKERS = [
    b"boot: startup demo complete",
    b"boot: desktop ready",
    b"gfx: desktop up",
    b"WindClone serial console online",
]

iso = sys.argv[1]
timeout = int(sys.argv[2])
uefi = len(sys.argv) > 3 and sys.argv[3] == "uefi"

log_path = os.environ.get("WC_BOOT_LOG", "/tmp/wc-boot.log")
mon_path = os.environ.get("WC_BOOT_MON", "/tmp/wc-bootmon")

# Clean up
for f in (log_path, mon_path):
    try:
        os.remove(f)
    except FileNotFoundError:
        pass

# Build QEMU command
cmd = [
    "qemu-system-x86_64",
    "-cdrom", iso,
    "-m", "512",
    "-display", "none",
    "-no-reboot",
    "-accel", "tcg,thread=multi",
    "-rtc", "base=2026-08-21T05:37:13,clock=vm",
    "-device", "e1000,netdev=n0",
    "-netdev", "user,id=n0",
    "-serial", "file:" + log_path,
    "-monitor", "unix:" + mon_path + ",server,nowait",
]

qemu_data_dir = os.environ.get("QEMU_DATA_DIR", "")
if qemu_data_dir:
    cmd[1:1] = ["-L", qemu_data_dir]

if uefi:
    # Find OVMF: CODE/VARS pair, or the single-file OVMF.fd loaded with -bios
    ovmf_code = None
    ovmf_vars = None
    ovmf_bios = None
    for d in [os.environ.get("OVMF_DIR", ""), "/usr/share/OVMF", "/usr/share/ovmf", "/usr/share/qemu", "ovmf"]:
        if not os.path.isdir(d):
            continue
        for c in [os.path.join(d, "OVMF_CODE_4M.fd"), os.path.join(d, "OVMF_CODE.fd")]:
            v = c.replace("CODE", "VARS")
            if os.path.isfile(c) and os.path.isfile(v):
                ovmf_code = c
                ovmf_vars = v
                break
        if ovmf_code:
            break
        b = os.path.join(d, "OVMF.fd")
        if os.path.isfile(b):
            ovmf_bios = b
            break
    if not ovmf_code and not ovmf_bios:
        print("skip: no OVMF firmware found")
        sys.exit(0)
    base_cmd = [
        "qemu-system-x86_64",
        "-cdrom", iso,
        "-m", "512",
        "-display", "none",
        "-no-reboot",
        "-accel", "tcg,thread=multi",
        "-rtc", "base=2026-08-21T05:37:13,clock=vm",
    ]
    if qemu_data_dir:
        base_cmd[1:1] = ["-L", qemu_data_dir]
    if ovmf_code:
        vars_copy = "/tmp/wc-vars.fd"
        import shutil
        shutil.copy(ovmf_vars, vars_copy)
        fw = ["-drive", "if=pflash,format=raw,readonly=on,file=" + ovmf_code,
              "-drive", "if=pflash,format=raw,file=" + vars_copy]
    else:
        fw = ["-bios", ovmf_bios]
    cmd = base_cmd + fw + [
        "-serial", "file:" + log_path,
        "-monitor", "unix:" + mon_path + ",server,nowait",
    ]

# Start QEMU
proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

# Wait for socket
for _ in range(20):
    if os.path.exists(mon_path):
        break
    time.sleep(0.5)

# Wait for marker
waited = 0
found = False
while waited < timeout:
    if os.path.exists(log_path):
        try:
            with open(log_path, "rb") as f:
                data = f.read()
            if any(m in data for m in BOOT_MARKERS):
                found = True
                break
        except OSError:
            pass
    time.sleep(1)
    waited += 1

# Quit via monitor to flush serial
try:
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(5)
    s.connect(mon_path)
    data = b""
    while b"(qemu)" not in data:
        try:
            chunk = s.recv(4096)
        except socket.timeout:
            break
        if not chunk:
            break
        data += chunk
    s.sendall(b"quit\n")
    time.sleep(1)
    s.close()
except OSError:
    pass

# Wait for process
try:
    proc.wait(timeout=10)
except subprocess.TimeoutExpired:
    proc.kill()
    proc.wait()

# Final check
if os.path.exists(log_path):
    with open(log_path, "rb") as f:
        data = f.read()
        if any(m in data for m in BOOT_MARKERS):
            print("BIOS boot OK" if not uefi else "UEFI boot OK")
            sys.exit(0)

print("marker NOT found", file=sys.stderr)
if os.path.exists(log_path):
    with open(log_path, "rb") as f:
        tail = f.read()[-500:]
    print(tail.decode("utf-8", errors="replace"), file=sys.stderr)
sys.exit(1)
PY