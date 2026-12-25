# WindClone utility: print kernel, uptime, host and memory facts from procfs.
def read(path):
    f = open(path)
    s = f.read()
    f.close()
    return s

version = read("/proc/version")
host = read("/sys/kernel/hostname").replace("\n", "")
uptime = read("/proc/uptime").split()[0]
mem = {}
for line in read("/proc/meminfo").split("\n"):
    parts = line.split(":")
    if len(parts) == 2:
        mem[parts[0]] = parts[1].strip()
print("PYTEST sysinfo:", host, "uptime", uptime, "version ok", "WindClone" in version)
print("PYTEST mem:", mem.get("MemTotal", "?"), mem.get("MemFree", "?"))
