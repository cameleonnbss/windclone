#!/bin/sh
# WindClone offline package manager self-test (0.1.800): wcpkg-index-v1 local
# repository (index + archives) installed by name without network, pkg info,
# pkg list, dependency-aware pkg remove. Prints markers for qemu-desktop.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixpkg2: $name ok"
        ok=$((ok + 1))
    else
        echo "unixpkg2: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

# --- local repository: index file + archives, no network ------------------
check index_header "$(head -n 1 /var/lib/pkg/repo/index)" wcpkg-index-v1
check index_repo "$(head -n 2 /var/lib/pkg/repo/index | tail -n 1)" "repo: windclone-local"
check archive_libbase "$(sha256sum /var/lib/pkg/repo/libbase-1.1.0.wcpkg | cut -d' ' -f1)" 13b7d3b1bfb3c7ef71dd69e3c5365daef0b0fdd4391f64c59660efec465a1be5
check archive_wapp "$(sha256sum /var/lib/pkg/repo/wapp-2.0.0.wcpkg | cut -d' ' -f1)" 2297b81afa4412758add98b844e3f9157dce7d593d00370b941b8ed289a43dee
check archive_wed "$(sha256sum /var/lib/pkg/repo/wed.wcpkg | cut -d' ' -f1)" 65b0f315aa988c028d569c216b1d4c949bc109fc8866cbc4c012b9c5f4eae3ab

# --- pkg info reads the index, archive metadata and installed state -------
pkg info wapp > /tmp/pk_info.out 2> /tmp/pk_info.err
irc=$?
check info_rc "$irc" 0
check info_package "$(grep -c '^Package: wapp$' /tmp/pk_info.out)" 1
check info_version "$(grep -c '^Version: 2.0.0$' /tmp/pk_info.out)" 1
check info_filename "$(grep -c '^Filename: wapp-2.0.0.wcpkg$' /tmp/pk_info.out)" 1
check info_size "$(grep -c '^Size: 329$' /tmp/pk_info.out)" 1
check info_repo "$(grep -c '^Repository: windclone-local$' /tmp/pk_info.out)" 1
check info_deps "$(grep -c '^Dependencies: libbase$' /tmp/pk_info.out)" 1
check info_file "$(grep -c '^File: usr/bin/wapp 56 bytes$' /tmp/pk_info.out)" 1
check info_not_installed "$(grep -c '^Installed: no$' /tmp/pk_info.out)" 1
check info_sha "$(grep -c '^SHA256: 2297b81afa4412758add98b844e3f9157dce7d593d00370b941b8ed289a43dee$' /tmp/pk_info.out)" 1

pkg info editor > /tmp/pk_edinfo.out 2>&1
check info_editor_rc "$?" 0
check info_editor_name "$(grep -c '^Package: editor$' /tmp/pk_edinfo.out)" 1
check info_editor_deps "$(grep -c '^Dependencies: none$' /tmp/pk_edinfo.out)" 1
check info_editor_file "$(grep -c '^File: bin/wed 9032 bytes$' /tmp/pk_edinfo.out)" 1

pkg info nosuch > /tmp/pk_noinfo.out 2> /tmp/pk_noinfo.err
check info_unknown_rc "$?" 1
check info_unknown_msg "$(grep -c 'package not found' /tmp/pk_noinfo.err)" 1

pkg info > /tmp/pk_noarg.out 2> /tmp/pk_noarg.err
check info_noarg_rc "$?" 2

pkg info hello > /tmp/pk_legacyinfo.out 2>&1
check info_legacy_rc "$?" 0
check info_legacy_ver "$(grep -c '^Version: 1.0.0$' /tmp/pk_legacyinfo.out)" 1
check info_legacy_repo "$(grep -c '^Repository: legacy payload$' /tmp/pk_legacyinfo.out)" 1

# --- pkg list: legacy payload index, local wcpkg index, installed DB --------
pkg list > /tmp/pk_list.out
check list_rc "$?" 0
check list_legacy_first "$(head -n 1 /tmp/pk_list.out | cut -d' ' -f1)" hello
check list_demo "$(grep -c '^demo 1.2.0 ' /tmp/pk_list.out)" 1
check list_libbase "$(grep -c '^libbase 1.1.0 ' /tmp/pk_list.out)" 1
check list_wapp "$(grep -c '^wapp 2.0.0 ' /tmp/pk_list.out)" 1
check list_editor "$(grep -c '^editor 1.0.0 ' /tmp/pk_list.out)" 1
check list_game "$(grep -c '^game 1.0.0 ' /tmp/pk_list.out)" 1
check list_tool "$(grep -c '^tool 1.0.0 ' /tmp/pk_list.out)" 1
check list_installed_empty "$(pkg list --installed | wc -l)" 0

# --- offline install by name: dependency resolved through the index --------
pkg install wapp > /tmp/pk_inst.out 2> /tmp/pk_inst.err
irc=$?
if [ "$irc" != 0 ]; then echo "unixpkg2: install_err=[$(cat /tmp/pk_inst.err)]"; fi
check install_rc "$irc" 0
check install_libbase "$(grep -c '^pkg: added libbase 1.1.0 ' /tmp/pk_inst.out)" 1
check install_wapp "$(grep -c '^pkg: added wapp 2.0.0 ' /tmp/pk_inst.out)" 1
check install_order "$(head -n 1 /tmp/pk_inst.out | cut -d' ' -f1-4)" "pkg: added libbase 1.1.0"
check installed_wapp_run "$(sh /usr/bin/wapp | tail -n 1)" wapp-2.0-ok
check installed_wapp_dep "$(sh /usr/bin/wapp | head -n 1)" libbase-1.1-ok
check installed_libbase_run "$(sh /usr/lib/libbase/hello.sh)" libbase-1.1-ok
check installed_db_wapp "$(grep -c '^wapp 2.0.0 usr/bin/wapp dep:libbase$' /var/lib/pkg/installed.db)" 1
check installed_db_libbase "$(grep -c '^libbase 1.1.0 usr/lib/libbase/hello.sh$' /var/lib/pkg/installed.db)" 1
check info_now_installed "$(pkg info wapp | grep -c '^Installed: yes$')" 1
check list_installed_two "$(pkg list --installed | wc -l)" 2

pkg install editor > /tmp/pk_edinst.out 2> /tmp/pk_edinst.err
check install_editor_rc "$?" 0
check install_editor_msg "$(grep -c '^pkg: added editor 1.0.0 ' /tmp/pk_edinst.out)" 1
check editor_exists "$(test -f /bin/wed && echo yes || echo no)" yes
check editor_version "$(/bin/wed --version)" "wed 1.0.0 (Windle Editor)"

pkg install tool > /tmp/pk_toolinst.out 2>&1
check install_tool_rc "$?" 0
check tool_exists "$(test -f /bin/wtool && echo yes || echo no)" yes
check tool_version "$(/bin/wtool --version)" "wtool 1.0.0 (Windle Tool)"

pkg install game > /tmp/pk_gameinst.out 2>&1
check install_game_rc "$?" 0
check game_exists "$(test -f /bin/wguess && echo yes || echo no)" yes
check game_version "$(/bin/wguess --version)" "wguess 1.0.0 (Windle Devine)"

pkg install wapp > /tmp/pk_reinst.out 2>&1
check reinstall_rc "$?" 0
check reinstall_msg "$(head -n 1 /tmp/pk_reinst.out)" "pkg: wapp is already installed"

pkg install nosuch > /tmp/pk_instbad.out 2> /tmp/pk_instbad.err
check install_unknown_rc "$?" 1
check install_unknown_msg "$(grep -c 'package not found' /tmp/pk_instbad.err)" 1

# --- pkg remove: dependency refusal, leaf removal, files gone, index kept ---
pkg remove libbase > /tmp/pk_rmdep.out 2> /tmp/pk_rmdep.err
check rm_dep_rc "$?" 1
check rm_dep_msg "$(grep -c 'required by wapp' /tmp/pk_rmdep.err)" 1
check rm_dep_kept "$(test -f /usr/lib/libbase/hello.sh && echo yes || echo no)" yes

pkg remove editor > /tmp/pk_rmed.out 2>&1
check rm_editor_rc "$?" 0
check rm_editor_msg "$(head -n 1 /tmp/pk_rmed.out)" "pkg: removed editor 1.0.0"
check rm_editor_gone "$(test -f /bin/wed && echo still || echo gone)" gone
check rm_editor_archive_kept "$(test -f /var/lib/pkg/repo/wed.wcpkg && echo yes || echo no)" yes

pkg remove game > /tmp/pk_rmgame.out 2>&1
check rm_game_rc "$?" 0
check rm_game_gone "$(test -f /bin/wguess && echo still || echo gone)" gone

pkg remove tool > /tmp/pk_rmtool.out 2>&1
check rm_tool_rc "$?" 0
check rm_tool_gone "$(test -f /bin/wtool && echo still || echo gone)" gone

pkg remove wapp > /tmp/pk_rmwapp.out 2>&1
check rm_wapp_rc "$?" 0
check rm_wapp_gone "$(test -f /usr/bin/wapp && echo still || echo gone)" gone
check rm_wapp_kept_dep "$(test -f /usr/lib/libbase/hello.sh && echo yes || echo no)" yes
pkg remove libbase > /tmp/pk_rmbase.out 2>&1
check rm_base_rc "$?" 0
check rm_base_gone "$(test -f /usr/lib/libbase/hello.sh && echo still || echo gone)" gone
check db_empty "$(cat /var/lib/pkg/installed.db | wc -c)" 0

pkg remove nosuch > /tmp/pk_rmnone.out 2> /tmp/pk_rmnone.err
check rm_unknown_rc "$?" 1
check rm_unknown_msg "$(grep -c 'package not installed' /tmp/pk_rmnone.err)" 1

# Leave wapp 2.0.0 + libbase 1.1.0 + tool 1.0.0 installed for the reboot check.
pkg install wapp > /tmp/pk_keep1.out 2>&1
check keep_wapp_rc "$?" 0
pkg install tool > /tmp/pk_keep2.out 2>&1
check keep_tool_rc "$?" 0
check keep_db "$(pkg list --installed | wc -l)" 3

# Version conflict: installing another version over wapp 2.0.0 is refused.
pkg add /var/lib/pkg/repo/wapp.wcpkg > /tmp/pk_conf.out 2> /tmp/pk_conf.err
check conflict_rc "$?" 1
check conflict_msg "$(grep -c 'version conflict: wapp' /tmp/pk_conf.err)" 1
check conflict_kept "$(sh /usr/bin/wapp | tail -n 1)" wapp-2.0-ok

# Rollback: a bad 3.0.0 candidate in the repo fails during upgrade; the
# installed 2.0.0 files and database record must stay intact.
sed -e 's/^version: 2.0.0$/version: 3.0.0/' -e 's/^IyEv/JyEv/' /var/lib/pkg/repo/wapp-2.0.0.wcpkg > /var/lib/pkg/repo/wapp-bad.wcpkg
pkg upgrade wapp > /tmp/pk_bad.out 2> /tmp/pk_bad.err
check rollback_rc "$?" 1
check rollback_msg "$(grep -c 'rolled back wapp' /tmp/pk_bad.err)" 1
check rollback_wapp "$(sh /usr/bin/wapp | tail -n 1)" wapp-2.0-ok
check rollback_dep "$(sh /usr/lib/libbase/hello.sh)" libbase-1.1-ok
check rollback_db "$(grep -c '^wapp 2.0.0 ' /var/lib/pkg/installed.db)" 1
printf 'removed\n' > /var/lib/pkg/repo/wapp-bad.wcpkg

# Example package for each tool added in this step (kind of a sample tool).
pkg install cut-example > /tmp/pk_exinst.out 2>&1
check example_rc "$?" 0
check example_file "$(test -f /usr/share/wcpkg-examples/cut.sh && echo yes || echo no)" yes
check example_run "$(sh /usr/share/wcpkg-examples/cut.sh)" b
pkg install xxd-example > /tmp/pk_exinst2.out 2>&1
check example_xxd_rc "$?" 0
check example_xxd_run "$(sh /usr/share/wcpkg-examples/xxd.sh)" 414243
pkg remove cut-example > /tmp/pk_exrm.out 2>&1
check example_rm_rc "$?" 0
check example_rm_gone "$(test -f /usr/share/wcpkg-examples/cut.sh && echo still || echo gone)" gone
pkg remove xxd-example > /tmp/pk_exrm2.out 2>&1
check example_rm2_rc "$?" 0

rm -f /tmp/pk_info.out /tmp/pk_info.err /tmp/pk_edinfo.out /tmp/pk_noinfo.out /tmp/pk_noinfo.err /tmp/pk_noarg.out /tmp/pk_noarg.err /tmp/pk_legacyinfo.out /tmp/pk_list.out /tmp/pk_inst.out /tmp/pk_inst.err /tmp/pk_edinst.out /tmp/pk_edinst.err /tmp/pk_toolinst.out /tmp/pk_gameinst.out /tmp/pk_reinst.out /tmp/pk_instbad.out /tmp/pk_instbad.err /tmp/pk_rmdep.out /tmp/pk_rmdep.err /tmp/pk_rmed.out /tmp/pk_rmgame.out /tmp/pk_rmtool.out /tmp/pk_rmwapp.out /tmp/pk_rmbase.out /tmp/pk_rmnone.out /tmp/pk_rmnone.err /tmp/pk_keep1.out /tmp/pk_keep2.out /tmp/pk_conf.out /tmp/pk_conf.err /tmp/pk_bad.out /tmp/pk_bad.err /tmp/pk_exinst.out /tmp/pk_exinst2.out /tmp/pk_exrm.out /tmp/pk_exrm2.out
/bin/sync
if [ $bad = 0 ]; then
    echo "unixpkg2: ALL OK ($ok checks)"
else
    echo "unixpkg2: $bad FAILURES"
fi
