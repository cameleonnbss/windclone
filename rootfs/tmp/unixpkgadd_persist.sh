#!/bin/sh
# WindClone pkg add persistence check (0.1.676): second boot on the same disk.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgadd: PERSIST $name ok"
        ok=$((ok + 1))
    else
        echo "pkgadd: PERSIST $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
pkg list --installed > /tmp/pl_inst.out
check persist_wapp "$(grep -c '^wapp 1.0.0 \[installed\]' /tmp/pl_inst.out)" 1
check persist_libbase "$(grep -c '^libbase 1.0.0 \[installed\]' /tmp/pl_inst.out)" 1
check persist_run "$(sh /usr/bin/wapp | tail -n 1)" wapp-ok
check persist_db_dep "$(grep -c 'dep:libbase' /var/lib/pkg/installed.db)" 1
pkg remove wapp > /tmp/pp1.out 2>&1
check persist_rm_wapp "$?" 0
pkg remove libbase > /tmp/pp2.out 2>&1
check persist_rm_base "$?" 0
if [ -f /usr/bin/wapp ]; then r=still; else r=gone; fi
check persist_gone "$r" gone

if [ $bad = 0 ]; then
    echo "pkgadd: PERSIST OK ($ok checks)"
else
    echo "pkgadd: PERSIST $bad FAILURES"
fi
