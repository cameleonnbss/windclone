#!/bin/sh
# WindClone top/CPU/RSS + find -mtime self-test (0.1.604), started by
# qemu-desktop.py systop.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "systop: $name ok"
        ok=$((ok + 1))
    else
        echo "systop: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
top -b -n 1 > /tmp/st1.out
check top_title "$(head -n 1 /tmp/st1.out)" "top - WindClone"
check top_cols "$(grep -c '^  PID  PPID STAT PRI  %CPU    RSS NAME$' /tmp/st1.out)" 1
check top_uptime "$(grep -c '^uptime: ' /tmp/st1.out)" 1
check top_meminfo "$(grep -c '^MemTotal:' /tmp/st1.out)" 1
check top_summary "$(tail -n 1 /tmp/st1.out | cut -d' ' -f1)" "top:"
check top_cpu_format "$(awk '/^  PID /{h=1;next} h&&NF>=7{print $5; exit}' /tmp/st1.out | grep -c '^[0-9][0-9]*\.[0-9]$')" 1
check top_rss_numeric "$(awk '/^  PID /{h=1;next} h&&NF>=7{print $6; exit}' /tmp/st1.out | grep -c '^[0-9][0-9]*$')" 1

# A real spinning process must show a non-zero CPU share and a positive RSS,
# and the second sample must differ from a single boot-average snapshot.
/bin/cpuhog > /tmp/sthog.out 2>&1 &
CP=$!
sleep 1
top -b -n 2 -d 1 -o cpu > /tmp/st2.out
kill $CP 2>/dev/null
sleep 0.2
check top_two_samples "$(grep -c '^  PID  PPID STAT' /tmp/st2.out)" 2
HOGCPU=$(awk '$7=="cpuhog"{print $5}' /tmp/st2.out | tail -n 1)
HOGHOG=$(awk '$7=="cpuhog"{print $6}' /tmp/st2.out | tail -n 1)
check hog_seen "$(awk '$7=="cpuhog"{n++} END{print n+0}' /tmp/st2.out | awk '{print ($1>=1)?1:0}')" 1
check hog_cpu_nonzero "$(printf '%s' "$HOGCPU" | grep -v '^0\.0$' | grep -c '^[0-9]')" 1
check hog_rss_positive "$(printf '%s' "$HOGHOG" | grep -c '^[1-9]')" 1

# Sorting: pid ascending and rss descending.
top -b -n 1 -o pid > /tmp/st3.out
check sort_pid "$(awk 'BEGIN{p=-1} /^  PID /{h=1;next} h&&NF>=7{if(($1+0)<p)bad=1; p=$1+0} END{print bad+0}' /tmp/st3.out)" 0
top -b -n 1 -o mem > /tmp/st4.out
check sort_mem "$(awk '/^  PID /{h=1;next} h&&NF>=7{if(seen&&($6+0)>p)bad=1; p=$6+0; seen=1} END{print bad+0}' /tmp/st4.out)" 0

# find -mtime: 0 = today, 1 = yesterday, -1 = less than a day, +0 = more.
mkdir -p /tmp/stm/sub
printf 'x' > /tmp/stm/new.txt
check find_mtime0 "$(find /tmp/stm -name '*.txt' -mtime 0 | tr '\n' ',')" "/tmp/stm/new.txt,"
check find_mtime1 "$(find /tmp/stm -name '*.txt' -mtime 1 | tr '\n' ',')" ""
check find_mtime_less "$(find /tmp/stm -name '*.txt' -mtime -1 | tr '\n' ',')" "/tmp/stm/new.txt,"
check find_mtime_more "$(find /tmp/stm -name '*.txt' -mtime +0 | tr '\n' ',')" ""
check find_mtime_type "$(find /tmp/stm -type d -mtime 0 | tr '\n' ',')" "/tmp/stm,/tmp/stm/sub,"

if [ $bad = 0 ]; then
    echo "systop: ALL OK ($ok checks)"
else
    echo "systop: $bad FAILURES"
fi
