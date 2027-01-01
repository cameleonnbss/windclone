#!/bin/sh
# WindClone per-process memory limit and MemTotal accounting proof (0.1.800).
# 1) /proc/meminfo counters come from the PMM: MemFree + MemUsed == MemTotal.
# 2) ulimit -v sets a real address-space limit: a 64 MiB mmap under an 8 MiB
#    limit fails cleanly with ENOMEM and mmaptest reports it without a panic.
# 3) after restoring the limit, mmaptest runs fully and leaves MemFree stable.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixmem2: $name ok"
        ok=$((ok + 1))
    else
        echo "unixmem2: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
snap() {
    cat /proc/meminfo > /tmp/unixmem2.mi
}
mi() {
    grep "^$1:" /tmp/unixmem2.mi | tr -s ' ' | cut -d' ' -f2
}
snap
total=$(mi MemTotal)
free=$(mi MemFree)
used=$(mi MemUsed)
low=$(mi MemFreeLow)
avail=$(mi MemAvailable)
echo "unixmem2: MemTotal=$total kB MemFree=$free kB MemUsed=$used kB MemAvailable=$avail kB MemFreeLow=$low kB"
if [ "$total" -gt 30000 ]; then r=ok; else r=small; fi
check memtotal_ge_30m "$r" ok
check memtotal_page_align "$((total % 4))" 0
check memused_sum "$((free + used))" "$total"
check memavailable_eq_free "$avail" "$free"
if [ "$low" -gt 0 -a "$low" -le "$free" ]; then r=ok; else r=bad; fi
check memfreelow_order "$r" ok

# Default query is unlimited; setting and resetting is visible through ulimit.
check limit_default "$(ulimit -v)" unlimited
ulimit -v 8192
ulrc=$?
check limit_set_rc "$ulrc" 0
check limit_set "$(ulimit -v)" 8192

# A 64 MiB reservation must fail with ENOMEM under the 8 MiB limit. mmaptest's
# first test prints FAIL large and exits 1; the shell itself keeps running.
/bin/mmaptest > /tmp/unixmem2.mm 2>&1
mrc=$?
check limit_mmap_rc "$mrc" 1
check limit_mmap_msg "$(grep -c 'mmaptest: FAIL large' /tmp/unixmem2.mm)" 1

# Restore and run the full mmap suite (64 MiB demand, shared anon/file, COW).
ulimit -v unlimited
check limit_reset "$(ulimit -v)" unlimited
snap
before=$(mi MemFree)
/bin/mmaptest > /tmp/unixmem2.ok 2>&1
mrc=$?
check mmaptest_rc "$mrc" 0
check mmaptest_msg "$(grep -c 'mmaptest: ALL OK' /tmp/unixmem2.ok)" 1
check mmaptest_probe_reread "$(grep -c 'mmaptest: probe reread=0x5a' /tmp/unixmem2.ok)" 1
check mmaptest_probe_rowrite "$(grep -c 'mmaptest: probe ro_write=refused signal=11' /tmp/unixmem2.ok)" 1
check mmaptest_probe_freed "$(grep -c 'mmaptest: probe pages_freed=8 mapped=8' /tmp/unixmem2.ok)" 1
check mmaptest_addr "$(grep -c 'mmaptest: addresses aligned distinct ok' /tmp/unixmem2.ok)" 1
check mmaptest_filero "$(grep -c 'mmaptest: file read-only refused ok' /tmp/unixmem2.ok)" 1
check mmaptest_unmap "$(grep -c 'mmaptest: munmap reread refused ok' /tmp/unixmem2.ok)" 1
check mmaptest_forkrights "$(grep -c 'mmaptest: fork keeps rights ok' /tmp/unixmem2.ok)" 1
snap
after=$(mi MemFree)
if [ "$after" -ge "$before" ]; then delta=$((after - before)); else delta=$((before - after)); fi
if [ "$delta" -le 256 ]; then r=ok; else r=leak; fi
check mmap_free_stable "$r" ok
echo "unixmem2: memfree_before=$before kB memfree_after=$after kB delta=$delta kB"

if [ $bad = 0 ]; then
    echo "unixmem2: ALL OK ($ok checks)"
else
    echo "unixmem2: $bad FAILURES"
    exit 1
fi
