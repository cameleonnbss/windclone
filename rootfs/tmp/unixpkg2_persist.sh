#!/bin/sh
# WindClone offline package manager persistence check (0.1.800): second boot
# on the same disk verifies installed wcpkg files and DB, then removes them.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixpkg2: PERSIST $name ok"
        ok=$((ok + 1))
    else
        echo "unixpkg2: PERSIST $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
pkg list --installed > /tmp/pk_pl.out
check persist_list_rc "$?" 0
check persist_libbase "$(grep -c '^libbase 1.1.0 \[installed\]$' /tmp/pk_pl.out)" 1
check persist_wapp "$(grep -c '^wapp 2.0.0 \[installed\]$' /tmp/pk_pl.out)" 1
check persist_tool "$(grep -c '^tool 1.0.0 \[installed\]$' /tmp/pk_pl.out)" 1
check persist_wapp_run "$(sh /usr/bin/wapp | tail -n 1)" wapp-2.0-ok
check persist_wapp_dep "$(sh /usr/bin/wapp | head -n 1)" libbase-1.1-ok
check persist_wed_gone "$(test -f /bin/wed && echo still || echo gone)" gone
check persist_tool_run "$(/bin/wtool --version)" "wtool 1.0.0 (Windle Tool)"
check persist_info_yes "$(pkg info wapp | grep -c '^Installed: yes$')" 1
check persist_db_dep "$(grep -c '^wapp 2.0.0 usr/bin/wapp dep:libbase$' /var/lib/pkg/installed.db)" 1
check persist_index_gone_does_not_matter "$(test -f /var/lib/pkg/repo/wapp-2.0.0.wcpkg && echo yes || echo no)" yes

pkg remove tool > /tmp/pk_pp1.out 2>&1
check persist_rm_tool "$?" 0
pkg remove wapp > /tmp/pk_pp2.out 2>&1
check persist_rm_wapp "$?" 0
pkg remove libbase > /tmp/pk_pp3.out 2>&1
check persist_rm_libbase "$?" 0
check persist_wapp_gone "$(test -f /usr/bin/wapp && echo still || echo gone)" gone
check persist_libbase_gone "$(test -f /usr/lib/libbase/hello.sh && echo still || echo gone)" gone
check persist_tool_gone "$(test -f /bin/wtool && echo still || echo gone)" gone
check persist_db_empty "$(cat /var/lib/pkg/installed.db | wc -c)" 0

/bin/rm -f /tmp/pk_pl.out /tmp/pk_pp1.out /tmp/pk_pp2.out /tmp/pk_pp3.out
/bin/sync
if [ $bad = 0 ]; then
    echo "unixpkg2: PERSIST OK ($ok checks)"
else
    echo "unixpkg2: PERSIST $bad FAILURES"
fi
