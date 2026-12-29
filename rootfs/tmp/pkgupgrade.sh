#!/bin/sh
# WindClone pkg upgrade self-test (0.1.764): install 1.0.0, upgrade through
# the local repository with dependency order, files and persistent database.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgupgrade: $name ok"
        ok=$((ok + 1))
    else
        echo "pkgupgrade: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

pkg add /var/lib/pkg/repo/wapp.wcpkg > /tmp/pu_add.out 2> /tmp/pu_add.err
arc=$?
if [ "$arc" != 0 ]; then echo "pkgupgrade: add_err=[$(cat /tmp/pu_add.err)]"; fi
check add_rc "$arc" 0
check add_libbase "v$(sh /usr/lib/libbase/hello.sh)" vlibbase-ok
check add_wapp "v$(sh /usr/bin/wapp | tail -n 1)" vwapp-ok

pkg upgrade > /tmp/pu_up.out 2> /tmp/pu_up.err
urc=$?
if [ "$urc" != 0 ]; then echo "pkgupgrade: up_err=[$(cat /tmp/pu_up.err)]"; fi
check upgrade_rc "$urc" 0
check up_line1 "$(head -n 1 /tmp/pu_up.out)" "pkg: upgraded libbase 1.0.0 -> 1.1.0"
check up_line2 "$(tail -n 1 /tmp/pu_up.out)" "pkg: upgraded wapp 1.0.0 -> 2.0.0"
check up_count "$(wc -l < /tmp/pu_up.out)" 2
check libbase_file "$(sh /usr/lib/libbase/hello.sh)" libbase-1.1-ok
check wapp_tail "$(sh /usr/bin/wapp | tail -n 1)" wapp-2.0-ok
check wapp_head "$(sh /usr/bin/wapp | head -n 1)" libbase-1.1-ok
check list_libbase "$(pkg list --installed | grep -c '^libbase 1.1.0 \[installed\]')" 1
check list_wapp "$(pkg list --installed | grep -c '^wapp 2.0.0 \[installed\]')" 1
check list_count "$(pkg list --installed | wc -l)" 2
check db_wapp "$(grep -c '^wapp 2.0.0 usr/bin/wapp dep:libbase' /var/lib/pkg/installed.db)" 1
check db_libbase "$(grep -c '^libbase 1.1.0 usr/lib/libbase/hello.sh' /var/lib/pkg/installed.db)" 1

# A second upgrade is a no-op: no file rewrite, no new versions.
pkg upgrade > /tmp/pu_noop.out 2> /tmp/pu_noop.err
nrc=$?
check noop_rc "$nrc" 0
check noop_msg "$(cat /tmp/pu_noop.out)" "pkg: no packages to upgrade"

# Named package already at the newest repository version.
pkg upgrade wapp > /tmp/pu_same.out 2> /tmp/pu_same.err
src=$?
check same_rc "$src" 0
check same_msg "$(head -n 1 /tmp/pu_same.out)" "pkg: wapp is up to date"

# Explicitly named upgrade of one package only.
pkg upgrade nosuch > /tmp/pu_bad.out 2> /tmp/pu_bad.err
check unknown_rc "$?" 1
check unknown_msg "$(grep -c 'package not installed' /tmp/pu_bad.err)" 1

# The installed state stays in place for the reboot persistence check.
/bin/rm -f /tmp/pu_*.out /tmp/pu_*.err
/bin/sync
if [ $bad = 0 ]; then
    echo "pkgupgrade: ALL OK ($ok checks)"
else
    echo "pkgupgrade: $bad FAILURES"
fi
