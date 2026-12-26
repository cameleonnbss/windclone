#!/bin/mpy
# WindClone /bin/wcinfo: formatted system report.
#   /bin/wcinfo [OUTPUT_FILE]
# Reads the kernel's procfs/sysfs files through the MicroPython port (os/open)
# and prints a compact human-readable report; optionally saves it to a file.
import sys
import os


def read(path, default=""):
    try:
        f = open(path)
        s = f.read()
        f.close()
        return s.strip()
    except OSError:
        return default


def count_procs():
    try:
        n = 0
        for name in os.listdir("/proc"):
            if name and name[0].isdigit():
                n += 1
        return n
    except OSError:
        return 0


def count_packages():
    try:
        n = 0
        for name in os.listdir("/lib/python"):
            if name.endswith(".py"):
                n += 1
        return n
    except OSError:
        return 0


def parse_mem(raw):
    mem = {}
    for line in raw.split("\n"):
        parts = line.split(":")
        if len(parts) == 2:
            mem[parts[0]] = parts[1].strip()
    return mem


version = read("/proc/version", "WindClone")
host = read("/sys/kernel/hostname", "windclone")
uptime = read("/proc/uptime", "0 0").split()[0]
mem_raw = read("/proc/meminfo", "")
mem = parse_mem(mem_raw)
total = mem.get("MemTotal", "?")
free = mem.get("MemFree", "?")
procs = count_procs()
pkgs = count_packages()

lines = [
    "WindClone system information",
    "----------------------------------------",
    "Host        : " + host,
    "Kernel      : " + version,
    "Uptime      : " + uptime + " s",
    "Processes   : " + str(procs),
    "Memory total: " + total,
    "Memory free : " + free,
    "Python libs : " + str(pkgs) + " modules in /lib/python",
]
report = "\n".join(lines) + "\n"
for line in lines:
    print(line)

if len(sys.argv) > 1:
    out = sys.argv[1]
    f = open(out, "w")
    f.write(report)
    f.close()
    print("wcinfo: report saved:", out, len(report), "bytes")

print("PYTEST wcinfo:", host, "kernel", version, "mem", total, "procs", procs > 0, "pkgs", pkgs > 0)
