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
if [ $bad = 0 ]; then
    echo "pkgtop: ALL OK ($ok checks)"
else
    echo "pkgtop: $bad FAILURES"
fi
