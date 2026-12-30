#!/bin/sh
# WindClone memory-map check (0.1.764): real /proc/meminfo counters from the
# PMM, tmpfs mounts, fork/exec pressure showing no frame leak. The desktop
# allocates a transient 2x3 MiB wallpaper transition buffer (~6.2 MiB with
# page tables), so the free-memory samples allow 128 KiB of noise and retry up
# to 4 times; a real per-process/frame leak does not disappear on retry.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixmem: $name ok"
        ok=$((ok + 1))
    else
        echo "unixmem: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
snap() {
    cat /proc/meminfo > /tmp/unixmem.mi
}
mi() {
    grep "^$1:" /tmp/unixmem.mi | tr -s ' ' | cut -d' ' -f2
}
snap
total=$(mi MemTotal)
free=$(mi MemFree)
used=$(mi MemUsed)
low=$(mi MemFreeLow)
avail=$(mi MemAvailable)
if [ "$total" -ge 45000 ]; then r=ok; else r=small; fi
check memtotal_ge_45m "$r" ok
check memused_sum "$((free + used))" "$total"
if [ "$avail" -ge "$free" ]; then r=ok; else r=bad; fi
check memavailable_ge_free "$r" ok
if [ "$low" -le "$free" -a "$low" -gt 0 ]; then r=ok; else r=bad; fi
check memfreelow_order "$r" ok
check mounts_root "$(grep -c '^tmpfs / tmpfs' /proc/mounts)" 1
check mounts_tmp "$(grep -c ' /tmp tmpfs' /proc/mounts)" 1
echo "unixmem: MemTotal=$total kB MemFree=$free kB MemUsed=$used kB MemAvailable=$avail kB MemFreeLow=$low kB"

# Fork/exec 20 processes: every child's image frames and page tables must be
# returned to the PMM when it exits.
try=0
fork_ok=0
fd=0
while [ $try -lt 4 ]; do
    snap
    before=$(mi MemFree)
    i=0
    while [ $i -lt 20 ]; do
        /bin/true
        i=$((i + 1))
    done
    snap
    after=$(mi MemFree)
    if [ "$before" -ge "$after" ]; then fd=$((before - after)); else fd=$((after - before)); fi
    if [ "$fd" -le 128 ]; then fork_ok=1; break; fi
    try=$((try + 1))
done
check fork_leak "$fork_ok" 1
echo "unixmem: fork_delta=$fd kB tries=$((try + 1))"

# A mmap self-test and a tmpfs churn pass must leave the free count stable too.
# Warm-up pass: lazy desktop allocations land before the measured passes.
/bin/mmaptest > /dev/null 2>&1
dd if=/dev/zero of=/tmp/unixmem.bin bs=4096 count=8 2>/dev/null
rm -f /tmp/unixmem.bin
try=0
mmap_ok=0
md=0
mrc=1
while [ $try -lt 4 ]; do
    snap
    b2=$(mi MemFree)
    /bin/mmaptest > /tmp/unixmem.mmaptest 2>&1
    mrc=$?
    i=0
    while [ $i -lt 8 ]; do
        dd if=/dev/zero of=/tmp/unixmem.bin bs=4096 count=8 2>/dev/null
        rm -f /tmp/unixmem.bin
        i=$((i + 1))
    done
    snap
    a2=$(mi MemFree)
    if [ "$b2" -ge "$a2" ]; then md=$((b2 - a2)); else md=$((a2 - b2)); fi
    if [ "$md" -le 128 ]; then mmap_ok=1; break; fi
    try=$((try + 1))
done
check mmaptest_rc "$mrc" 0
check mmap_churn_leak "$mmap_ok" 1
echo "unixmem: mmap_churn_delta=$md kB tries=$((try + 1))"
rm -f /tmp/unixmem.mmaptest /tmp/unixmem.mi
if [ $bad = 0 ]; then
    echo "unixmem: ALL OK ($ok checks)"
else
    echo "unixmem: $bad FAILURES"
    exit 1
fi
