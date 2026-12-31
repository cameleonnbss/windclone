#!/bin/sh
# WindClone pkg/top/ps self-test (0.1.597), started by qemu-desktop.py pkgtop.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgtop: $name ok"
        ok=$((ok + 1))
    else
        echo "pkgtop: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check pkg_list "$(pkg list | head -n 1 | cut -d' ' -f1)" hello
check pkg_search "$(pkg search demo | head -n 1 | cut -d' ' -f1)" demo
pkg install hello > /tmp/pkg_install.out
check pkg_install "$(cat /tmp/pkg_install.out | cut -d' ' -f1-2)" "pkg: installed"
check pkg_run "$(sh /tmp/pkg/bin/hello)" "hello from pkg"
check pkg_installed "$(pkg installed | head -n 1)" hello
pkg remove hello > /tmp/pkg_remove.out
check pkg_remove "$(cat /tmp/pkg_remove.out | cut -d' ' -f1-2)" "pkg: removed"
if [ -f /tmp/pkg/bin/hello ]; then r=still; else r=gone; fi
check pkg_file_gone "$r" gone
ps > /tmp/ps.out
check ps_header "$(head -n 1 /tmp/ps.out | cut -c1-5)" "  PID"
top -b -n 1 > /tmp/top.out
check top_header "$(head -n 1 /tmp/top.out)" "top - WindClone"
check top_uptime "$(grep -c uptime: /tmp/top.out)" 1
check top_proc "$(tail -n 1 /tmp/top.out | cut -d' ' -f1)" "top:"
check top_processes "$(grep -c processes /tmp/top.out)" 1
check ps_user_col "$(grep -c 'USER' /tmp/ps.out)" 1
check ps_rss_col "$(grep -c 'RSS' /tmp/ps.out)" 1
check ps_vsz_col "$(grep -c 'VSZ' /tmp/ps.out)" 1
check ps_time_col "$(grep -c 'TIME' /tmp/ps.out)" 1
check ps_cmd_col "$(grep -c 'COMMAND' /tmp/ps.out)" 1
check top_time_col "$(grep -c 'TIME' /tmp/top.out)" 1
check ps_row_time "$(awk 'NR>1{print $7; exit}' /tmp/ps.out | grep -c ':')" 1
check top_state_col "$(grep -c 'STAT' /tmp/top.out)" 1
check top_pri_col "$(grep -c 'PRI' /tmp/top.out)" 1
check ps_aux_header "$(ps aux | head -n 1 | cut -c1-5)" "  PID"
check ps_ef_header "$(ps -ef | head -n 1 | cut -c1-5)" "  PID"
cpuhog > /tmp/hog.out 2>&1 &
hogpid=$!
sleep 2
ps > /tmp/ps2.out
top -b -n 2 -d 1 > /tmp/top2.out
kill -9 $hogpid 2>/dev/null
v=$(awk '$8=="cpuhog"{exit}' /tmp/ps2.out)
r=$(awk '$8=="cpuhog"{print $5" "$6}' /tmp/ps2.out | head -n 1)
echo "pkgtop: ps cpuhog [VSZ RSS]=[$r]"
p=${r%% *}
m=${r##* }
case "$p" in ""|0) r=zero;; *) r=nonzero;; esac
check ps_vsz_live "$r" nonzero
case "$m" in ""|0) r=zero;; *) r=nonzero;; esac
check ps_rss_live "$r" nonzero
r=$(awk '$10=="cpuhog"{print $8" "$7}' /tmp/top2.out | tail -n 1)
echo "pkgtop: top cpuhog [%CPU RSS]=[$r]"
p=${r%% *}
m=${r##* }
case "$p" in ""|0|0.0) r=zero;; *) r=nonzero;; esac
check top_cpu_live "$r" nonzero
case "$m" in ""|0) r=zero;; *) r=nonzero;; esac
check top_rss_live "$r" nonzero
check top_second_header "$(grep -c 'top - WindClone' /tmp/top2.out)" 2
check top_row_time "$(awk '$10=="cpuhog"{print $9}' /tmp/top2.out | head -n 1 | grep -c ':')" 1
if [ $bad = 0 ]; then
    echo "pkgtop: ALL OK ($ok checks)"
else
    echo "pkgtop: $bad FAILURES"
fi
