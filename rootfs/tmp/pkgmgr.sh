#!/bin/sh
# WindClone package manager self-test (0.1.650).
# Usage: sh /tmp/pkgmgr.sh http://10.0.2.2:PORT
# $1 points to a host HTTP root with index + wed/wguess/wtool and bad/ with
# a deliberately wrong SHA-256 index.
base=$(cat /tmp/pkgmgr.url)
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgmgr: $name ok"
        ok=$((ok + 1))
    else
        echo "pkgmgr: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
count() {
    grep -c "$2" "$1"
}
state() {
    if [ -f "$1" ]; then echo present; else echo gone; fi
}
cleanup_tmp() {
    /bin/rm -f /tmp/apt_update.out /tmp/apt_list.out /tmp/apt_search.out /tmp/bad.sources /tmp/apt_bad_update.out /tmp/apt_bad_install.out /tmp/apt_update2.out /tmp/apt_install.out /tmp/apt_installed.out /tmp/apt_reinstall.out /tmp/apt_remove.out /tmp/apt_installed2.out
    /bin/rm -f /tmp/apt_nosuch.out /tmp/apt_rmnosuch.out /tmp/apt_keep.out /tmp/wg_bad.out /tmp/wg_search.out /tmp/wg_install.out /tmp/wg_list.out /tmp/wg_uninstall.out /tmp/wg_list2.out /tmp/wg_uninstall2.out /tmp/wg_game.out /tmp/wg_game_rm.out
    /bin/rm -f /tmp/wg_tool.out /tmp/wg_tool_rm.out /tmp/wg_nosuch.out /tmp/wg_editor_keep.out /tmp/wg_https.out /tmp/apt_https_pre.out /tmp/apt_https.sources /tmp/apt_https_update.out /tmp/apt_https_install.out /tmp/apt_update_restore.out
}

# --- apt: local repository ------------------------------------------------
apt update > /tmp/apt_update.out
check apt_update "$(count /tmp/apt_update.out 'updated 2 packages from 1 source')" 1
apt list > /tmp/apt_list.out
check apt_list_hello "$(count /tmp/apt_list.out '^hello 1.0.0 \[available\]')" 1
check apt_list_wtool "$(count /tmp/apt_list.out '^wtool 1.0.0 \[available\]')" 1
apt search hello > /tmp/apt_search.out
check apt_search "$(head -n 1 /tmp/apt_search.out | cut -d' ' -f1)" hello

# --- apt: HTTP source with a bad checksum (simulated bad mirror) ----------
echo "deb http $base/bad/index main" > /tmp/bad.sources
APT_SOURCES=/tmp/bad.sources apt update > /tmp/apt_bad_update.out
check apt_bad_update "$(count /tmp/apt_bad_update.out 'updated 2 packages')" 1
apt install hello > /tmp/apt_bad_install.out
rc=$?
check apt_bad_rc "$rc" 1
check apt_bad_file "$(state /usr/bin/whello)" gone

# --- apt: restore good cache, real install/run/remove ---------------------
unset APT_SOURCES
apt update > /tmp/apt_update2.out
apt install hello > /tmp/apt_install.out
check apt_install_out "$(head -n 1 /tmp/apt_install.out | cut -d' ' -f1-3)" "apt: installed hello"
check apt_install_file "$(state /usr/bin/whello)" present
check apt_install_run "$(/usr/bin/whello | cut -d' ' -f1-2)" "Bonjour de"
apt list --installed > /tmp/apt_installed.out
check apt_installed "$(count /tmp/apt_installed.out '^hello 1.0.0 \[installed\]')" 1
apt install hello > /tmp/apt_reinstall.out
check apt_already "$(head -n 1 /tmp/apt_reinstall.out)" "apt: hello is already installed"
apt remove hello > /tmp/apt_remove.out
check apt_remove_out "$(head -n 1 /tmp/apt_remove.out | cut -d' ' -f1-3)" "apt: removed hello"
check apt_remove_file "$(state /usr/bin/whello)" gone
apt list --installed > /tmp/apt_installed2.out
check apt_removed_db "$(count /tmp/apt_installed2.out '^hello ')" 0
apt install nosuch > /tmp/apt_nosuch.out
rc=$?
check apt_install_unknown_rc "$rc" 1
apt remove nosuch > /tmp/apt_rmnosuch.out
rc=$?
check apt_remove_unknown_rc "$rc" 1

# Keep hello installed: the scenario reboots and checks disk persistence.
apt install hello > /tmp/apt_keep.out
check apt_keep_out "$(head -n 1 /tmp/apt_keep.out | cut -d' ' -f1-3)" "apt: installed hello"
check apt_keep_file "$(state /usr/bin/whello)" present
cleanup_tmp

# --- winget: bad checksum over HTTP ---------------------------------------
winget --source "$base/bad/index" install editor > /tmp/wg_bad.out
rc=$?
check wg_bad_rc "$rc" 1
check wg_bad_file "$(state /bin/wed)" gone

# --- winget: search, install, run, list, uninstall over HTTP --------------
winget --source "$base/index" search > /tmp/wg_search.out
check wg_search_editor "$(count /tmp/wg_search.out '^editor  1.0.0')" 1
check wg_search_game "$(count /tmp/wg_search.out '^game  1.0.0')" 1
check wg_search_tool "$(count /tmp/wg_search.out '^tool  1.0.0')" 1
cleanup_tmp

winget --source "$base/index" install editor > /tmp/wg_install.out
check wg_install_dl "$(count /tmp/wg_install.out '^winget: downloaded ')" 1
check wg_install_sha "$(count /tmp/wg_install.out '^winget: verified sha256 ')" 1
check wg_install_out "$(count /tmp/wg_install.out '^winget: installed editor 1.0.0')" 1
check wg_install_file "$(state /bin/wed)" present
check wg_install_run "$(/bin/wed --version)" "wed 1.0.0 (Windle Editor)"
winget --source "$base/index" list > /tmp/wg_list.out
check wg_list_editor "$(count /tmp/wg_list.out '^editor  1.0.0')" 1
winget --source "$base/index" uninstall editor > /tmp/wg_uninstall.out
check wg_uninstall_out "$(count /tmp/wg_uninstall.out '^winget: uninstalled editor 1.0.0')" 1
check wg_uninstall_file "$(state /bin/wed)" gone
winget --source "$base/index" list > /tmp/wg_list2.out
check wg_list_empty "$(grep -c 'editor' /tmp/wg_list2.out)" 0
winget --source "$base/index" uninstall editor > /tmp/wg_uninstall2.out
rc=$?
check wg_uninstall_unknown_rc "$rc" 1
cleanup_tmp

winget --source "$base/index" install game > /tmp/wg_game.out
check wg_game_run "$(/bin/wguess --version)" "wguess 1.0.0 (Windle Devine)"
winget --source "$base/index" uninstall game > /tmp/wg_game_rm.out
check wg_game_gone "$(state /bin/wguess)" gone
cleanup_tmp

winget --source "$base/index" install tool > /tmp/wg_tool.out
check wg_tool_run "$(/bin/wtool --version)" "wtool 1.0.0 (Windle Tool)"
winget --source "$base/index" uninstall tool > /tmp/wg_tool_rm.out
check wg_tool_gone "$(state /bin/wtool)" gone
cleanup_tmp

winget --source "$base/index" install nosuch > /tmp/wg_nosuch.out
rc=$?
check wg_install_unknown_rc "$rc" 1

# Leave editor installed so the scenario can see it in the Start menu.
winget --source "$base/index" install editor > /tmp/wg_editor_keep.out
check wg_editor_keep "$(state /bin/wed)" present
check wg_editor_keep_db "$(count /tmp/wg_editor_keep.out '^winget: installed editor 1.0.0')" 1
cleanup_tmp

# Real remote HTTPS attempt with the default source (may be unreachable in CI).
winget search > /tmp/wg_https.out
rc=$?
if [ "$rc" = "0" ] && [ "$(count /tmp/wg_https.out '^editor ')" = "1" ]; then
    echo "pkgmgr: https github ok"
else
    echo "pkgmgr: https github unavailable rc=$rc"
fi

# --- apt: real remote HTTPS source (GitHub raw Unix repository) -----------
# hello is installed locally: remove it, then update and reinstall it only
# through the HTTPS source so the download and TLS path are really used.
apt remove hello > /tmp/apt_https_pre.out
HTTPS_BASE="https://raw.githubusercontent.com/cameleonnbss/windclone/main/rootfs/var/lib/apt/repo"
HTTPS_INDEX="$HTTPS_BASE/index"
echo "deb https $HTTPS_INDEX main" > /tmp/apt_https.sources
APT_SOURCES=/tmp/apt_https.sources apt update > /tmp/apt_https_update.out
rc=$?
if [ "$rc" = "0" ] && [ "$(count /tmp/apt_https_update.out 'updated 2 packages from 1 source')" = "1" ]; then
    APT_SOURCES=/tmp/apt_https.sources apt install hello > /tmp/apt_https_install.out
    rc=$?
    if [ "$rc" = "0" ] && [ "$(head -n 1 /tmp/apt_https_install.out | cut -d' ' -f1-3)" = "apt: installed hello" ] && [ -f /usr/bin/whello ]; then
        check apt_https_run "$(/usr/bin/whello | cut -d' ' -f1-2)" "Bonjour de"
        check apt_https_file "$(state /usr/bin/whello)" present
        check apt_https_cache "$(count /var/lib/apt/lists/packages "$HTTPS_BASE")" 2
        echo "pkgmgr: apt https ok"
    else
        echo "pkgmgr: apt https install FAILED rc=$rc"
        bad=$((bad + 1))
    fi
    unset APT_SOURCES
    apt update > /tmp/apt_update_restore.out
else
    unset APT_SOURCES
    echo "pkgmgr: apt https unavailable rc=$rc"
fi
unset APT_SOURCES

# Remove the test outputs from tmpfs and sync again: the persistent store
# keeps the packages, their databases and the apt cache, not the logs.
cleanup_tmp
/bin/rm -f /tmp/pkgmgr.url
apt update > /dev/null

if [ $bad = 0 ]; then
    echo "pkgmgr: ALL OK ($ok checks)"
else
    echo "pkgmgr: $bad FAILURES"
fi
