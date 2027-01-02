#!/bin/sh
# WindClone ordonnanceur par coeur (0.1.914), preuve QEMU -smp 2.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "smp3: $name ok"
        ok=$((ok + 1))
    else
        echo "smp3: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
b0=$(awk '/^cpu0 /{print $2}' /proc/stat)
t0=$(awk '/^cpu0 /{print $3}' /proc/stat)
b1=$(awk '/^cpu1 /{print $2}' /proc/stat)
t1=$(awk '/^cpu1 /{print $3}' /proc/stat)

# Quatre processus gourmands finis: les deux coeurs doivent travailler.
cpuhog 120 > /tmp/smp3_h1.out 2>&1 &
h1=$!
cpuhog 120 > /tmp/smp3_h2.out 2>&1 &
h2=$!
cpuhog 120 > /tmp/smp3_h3.out 2>&1 &
h3=$!
cpuhog 120 > /tmp/smp3_h4.out 2>&1 &
h4=$!
wait "$h1"
wait "$h2"
wait "$h3"
wait "$h4"
nb0=$(awk '/^cpu0 /{print $2}' /proc/stat)
nt0=$(awk '/^cpu0 /{print $3}' /proc/stat)
nb1=$(awk '/^cpu1 /{print $2}' /proc/stat)
nt1=$(awk '/^cpu1 /{print $3}' /proc/stat)
check hog_done1 "$(grep -c '\[cpuhog\] done' /tmp/smp3_h1.out)" 1
check hog_done2 "$(grep -c '\[cpuhog\] done' /tmp/smp3_h2.out)" 1
check hog_done3 "$(grep -c '\[cpuhog\] done' /tmp/smp3_h3.out)" 1
check hog_done4 "$(grep -c '\[cpuhog\] done' /tmp/smp3_h4.out)" 1
check core0_busy "$((nb0 > b0 ? 1 : 0))" 1
check core1_busy "$((nb1 > b1 ? 1 : 0))" 1
check core0_total "$((nt0 > t0 ? 1 : 0))" 1
check core1_total "$((nt1 > t1 ? 1 : 0))" 1

# Quatre gourmands infinis: top par coeur, puis kill -9 sur le second coeur.
cpuhog > /tmp/smp3_k1.out 2>&1 &
k1=$!
cpuhog > /tmp/smp3_k2.out 2>&1 &
k2=$!
cpuhog > /tmp/smp3_k3.out 2>&1 &
k3=$!
cpuhog > /tmp/smp3_k4.out 2>&1 &
k4=$!
sleep 1
top -b -n 2 -d 1 > /tmp/smp3_top.out 2>&1
check top_cpu0_line "$(grep -c '^cpu0:' /tmp/smp3_top.out)" 2
check top_cpu1_line "$(grep -c '^cpu1:' /tmp/smp3_top.out)" 2
check top_core_procs "$(grep -c 'procs' /tmp/smp3_top.out)" 4
tot=$(tail -n 1 /tmp/smp3_top.out | awk '{print $2}')
sum=$(awk '/^top - WindClone/{s=0} /^cpu[01]:/{s += $(NF)} /^top:/{v=s} END{print v+0}' /tmp/smp3_top.out)
check top_total_sum "$sum" "$tot"
check top_uptime "$(grep -c '^uptime:' /tmp/smp3_top.out)" 2
p0=$(awk '/^cpu0:/{v=$2} END{print v}' /tmp/smp3_top.out)
p1=$(awk '/^cpu1:/{v=$2} END{print v}' /tmp/smp3_top.out)
check top_load0_nonzero "$(echo "$p0" | grep -c '^[1-9]')" 1
check top_load1_nonzero "$(echo "$p1" | grep -c '^[1-9]')" 1
victim=0
i=0
while [ $i -lt 20 ]; do
    for p in "$k1" "$k2" "$k3" "$k4"; do
        c=$(awk '/^Core:/{print $2}' /proc/$p/status 2>/dev/null)
        if [ "$c" = "1" ]; then victim=$p; break; fi
    done
    if [ "$victim" != 0 ]; then break; fi
    sleep 1
    i=$((i + 1))
done
check core1_victim "$([ "$victim" != 0 ] && echo 1 || echo 0)" 1
if [ "$victim" != 0 ]; then
    kill -9 "$victim"
    wait "$victim"
    rc=$?
    check kill_exit "$([ "$rc" -ne 0 ] && echo 1 || echo 0)" 1
    check victim_gone "$([ -d /proc/$victim ] && echo alive || echo gone)" gone
fi
kill -9 "$k1" 2>/dev/null
kill -9 "$k2" 2>/dev/null
kill -9 "$k3" 2>/dev/null
kill -9 "$k4" 2>/dev/null
wait "$k1" 2>/dev/null
wait "$k2" 2>/dev/null
wait "$k3" 2>/dev/null
wait "$k4" 2>/dev/null
if [ $bad = 0 ]; then
    echo "smp3: ALL OK ($ok checks)"
else
    echo "smp3: $bad FAILURES"
    exit 1
fi
