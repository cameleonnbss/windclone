#!/bin/sh
# WindClone pkg upgrade persistence check (0.1.764): second boot on same disk.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgupgrade: PERSIST $name ok"
        ok=$((ok + 1))
    else
        echo "pkgupgrade: PERSIST $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

pkg list --installed > /tmp/pu_list.out
check persist_list_libbase "$(grep -c '^libbase 1.1.0 \[installed\]' /tmp/pu_list.out)" 1
check persist_list_wapp "$(grep -c '^wapp 2.0.0 \[installed\]' /tmp/pu_list.out)" 1
check persist_libbase_file "$(sh /usr/lib/libbase/hello.sh)" libbase-1.1-ok
check persist_wapp_tail "$(sh /usr/bin/wapp | tail -n 1)" wapp-2.0-ok
check persist_db_dep "$(grep -c 'dep:libbase' /var/lib/pkg/installed.db)" 1
pkg upgrade > /tmp/pu_up2.out 2>&1
check persist_up_to_date "$(head -n 1 /tmp/pu_up2.out)" "pkg: no packages to upgrade"

pkg remove wapp > /tmp/pu_rm1.out 2>&1
check persist_rm_wapp "$?" 0
pkg remove libbase > /tmp/pu_rm2.out 2>&1
check persist_rm_libbase "$?" 0
if [ -f /usr/bin/wapp ]; then r=still; else r=gone; fi
check persist_wapp_gone "$r" gone
if [ -f /usr/lib/libbase/hello.sh ]; then r=still; else r=gone; fi
check persist_libbase_gone "$r" gone
check persist_db_empty "$(cat /var/lib/pkg/installed.db | wc -c)" 0

/bin/rm -f /tmp/pu_*.out /tmp/pu_*.err
/bin/sync
if [ $bad = 0 ]; then
    echo "pkgupgrade: PERSIST OK ($ok checks)"
else
    echo "pkgupgrade: PERSIST $bad FAILURES"
fi
