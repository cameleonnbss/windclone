#!/bin/sh
# WindClone pkg add/list/remove with dependencies self-test (0.1.676).
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgadd: $name ok"
        ok=$((ok + 1))
    else
        echo "pkgadd: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

# legacy repository still works (pkgtop compatibility)
pkg list > /tmp/pkg_tmp
check legacy_list "$(head -n 1 /tmp/pkg_tmp | cut -d' ' -f1)" hello
pkg search demo > /tmp/pkg_tmp
check legacy_search "$(head -n 1 /tmp/pkg_tmp | cut -d' ' -f1)" demo

# add wapp: its dependency libbase must be installed first from the local repo
pkg add /var/lib/pkg/repo/wapp.wcpkg > /tmp/pkg_add.out 2> /tmp/pkg_add.err
arc=$?
if [ "$arc" != 0 ]; then echo "pkgadd: add_err=[$(cat /tmp/pkg_add.err)]"; fi
check add_rc "$arc" 0
check add_libbase_msg "$(grep -c '^pkg: added libbase 1.0.0' /tmp/pkg_add.out)" 1
check add_wapp_msg "$(grep -c '^pkg: added wapp 1.0.0' /tmp/pkg_add.out)" 1
check add_order "$(head -n 1 /tmp/pkg_add.out | cut -d' ' -f1-4)" "pkg: added libbase 1.0.0"
check libbase_file "$(sh /usr/lib/libbase/hello.sh)" libbase-ok
check wapp_file "$(sh /usr/bin/wapp | tail -n 1)" wapp-ok
sh /usr/bin/wapp > /tmp/pkg_tmp
check wapp_libdep "$(head -n 1 /tmp/pkg_tmp)" libbase-ok
if [ -f /usr/bin/wapp ]; then r=yes; else r=no; fi
check wapp_exists "$r" yes
if [ -f /usr/lib/libbase/hello.sh ]; then r=yes; else r=no; fi
check libbase_exists "$r" yes

# pkg list shows the legacy index first and the installed database after it
pkg list > /tmp/pkg_list.out
check list_legacy_first "$(head -n 1 /tmp/pkg_list.out | cut -d' ' -f1)" hello
check list_libbase "$(grep -c '^libbase 1.0.0 \[installed\]' /tmp/pkg_list.out)" 1
check list_wapp "$(grep -c '^wapp 1.0.0 \[installed\]' /tmp/pkg_list.out)" 1
check list_installed_only "$(pkg list --installed | wc -l)" 2
check installed_db "$(cat /var/lib/pkg/installed.db | grep -c '^wapp 1.0.0 usr/bin/wapp dep:libbase')" 1

# removing libbase while wapp needs it must fail
pkg remove libbase > /tmp/pkg_rm_dep.out 2> /tmp/pkg_rm_dep.err
check rm_dep_rc "$?" 1
check rm_dep_msg "$(grep -c 'required by' /tmp/pkg_rm_dep.err)" 1
if [ -f /usr/lib/libbase/hello.sh ]; then r=yes; else r=no; fi
check rm_dep_kept "$r" yes

# re-adding an installed package is a no-op
pkg add /var/lib/pkg/repo/wapp.wcpkg > /tmp/pkg_readd.out 2>&1
check readd_rc "$?" 0
check readd_msg "$(head -n 1 /tmp/pkg_readd.out)" "pkg: wapp is already installed"

# remove the dependent first, then its dependency
pkg remove wapp > /tmp/pkg_rm_wapp.out 2>&1
check rm_wapp_rc "$?" 0
check rm_wapp_msg "$(head -n 1 /tmp/pkg_rm_wapp.out)" "pkg: removed wapp 1.0.0"
if [ -f /usr/bin/wapp ]; then r=still; else r=gone; fi
check rm_wapp_gone "$r" gone
if [ -f /usr/lib/libbase/hello.sh ]; then r=yes; else r=no; fi
check rm_wapp_kept_dep "$r" yes
pkg remove libbase > /tmp/pkg_rm_base.out 2>&1
check rm_base_rc "$?" 0
check rm_base_msg "$(head -n 1 /tmp/pkg_rm_base.out)" "pkg: removed libbase 1.0.0"
if [ -f /usr/lib/libbase/hello.sh ]; then r=still; else r=gone; fi
check rm_base_gone "$r" gone
check db_empty "$(cat /var/lib/pkg/installed.db | wc -c)" 0

# missing dependency and unknown package errors
pkg remove nosuch > /tmp/pkg_rm_nosuch.out 2> /tmp/pkg_rm_nosuch.err
check rm_unknown_rc "$?" 1
check rm_unknown_msg "$(grep -c 'package not installed' /tmp/pkg_rm_nosuch.err)" 1
pkg add /var/lib/pkg/repo/nosuch.wcpkg > /tmp/pkg_nosuch.out 2> /tmp/pkg_nosuch.err
check add_unknown_rc "$?" 1

# leave wapp installed for the reboot persistence check
pkg add /var/lib/pkg/repo/wapp.wcpkg > /tmp/pkg_keep.out 2>&1
check keep_rc "$?" 0
check keep_msg "$(grep -c '^pkg: added wapp 1.0.0' /tmp/pkg_keep.out)" 1

/bin/rm -f /tmp/pkg_*.out /tmp/pkg_*.err /tmp/pkg_tmp
/bin/sync
if [ $bad = 0 ]; then
    echo "pkgadd: ALL OK ($ok checks)"
else
    echo "pkgadd: $bad FAILURES"
fi
