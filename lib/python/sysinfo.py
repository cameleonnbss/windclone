#!/bin/mpy
# WindClone system report utility, installed as /bin/sysinfo.
# It runs on the embedded /bin/mpy interpreter like a native command:
# /bin/sysinfo [OUTPUT_FILE] prints the report and optionally saves it
# (the default startup passes /tmp/sysinfo.txt so the report is also on disk).
import sys


def read(path):
    f = open(path)
    s = f.read()
    f.close()
    return s


version = read("/proc/version").replace("\n", "")
host = read("/sys/kernel/hostname").replace("\n", "")
uptime = read("/proc/uptime").split()[0]
mem = {}
for line in read("/proc/meminfo").split("\n"):
    parts = line.split(":")
    if len(parts) == 2:
        mem[parts[0]] = parts[1].strip()

lines = [
    "WindClone system report",
    "hostname: " + host,
    "kernel: " + version,
    "uptime: " + uptime + " s",
    "memory: " + mem.get("MemTotal", "?") + " total, " + mem.get("MemFree", "?") + " free",
]
report = "\n".join(lines) + "\n"
for line in lines:
    print(line)

if len(sys.argv) > 1:
    out = sys.argv[1]
    f = open(out, "w")
    f.write(report)
    f.close()
    print("report saved:", out, len(report), "bytes")

print("PYTEST sysinfo:", host, "uptime", uptime, "version ok", "WindClone" in version)
print("PYTEST mem:", mem.get("MemTotal", "?"), mem.get("MemFree", "?"))
