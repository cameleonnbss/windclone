#!/bin/sh
# WindClone package manager reboot test (0.1.641).
# Runs after a reboot on the same data disk: the packages and both databases
# installed by /tmp/pkgmgr.sh must still be there, and must uninstall cleanly.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "pkgmgr: persist_$name ok"
        ok=$((ok + 1))
    else
        echo "pkgmgr: persist_$name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
count() {
    grep -c "$2" "$1"
}
state() {
    if [ -f "$1" ]; then echo present; else echo gone; fi
}

# --- files and programs restored from the disk store ----------------------
check hello_file "$(state /usr/bin/whello)" present
check hello_run "$(/usr/bin/whello | cut -d' ' -f1-2)" "Bonjour de"
check wed_file "$(state /bin/wed)" present
check wed_run "$(/bin/wed --version)" "wed 1.0.0 (Windle Editor)"

# --- /var/lib/apt and /var/lib/winget kept across the reboot --------------
apt list --installed > /tmp/apt_persist_installed.out
check apt_db "$(count /tmp/apt_persist_installed.out '^hello 1.0.0 \[installed\]')" 1
# The apt cache from `apt update` before the reboot is also still usable.
apt list > /tmp/apt_persist_list.out
check apt_cache "$(count /tmp/apt_persist_list.out '^hello 1.0.0 \[installed\]')" 1
winget list > /tmp/wg_persist_list.out
check winget_db "$(count /tmp/wg_persist_list.out '^editor  1.0.0')" 1

# --- uninstall still works on the restored records ------------------------
winget uninstall editor > /tmp/wg_persist_rm.out
check winget_rm "$(head -n 1 /tmp/wg_persist_rm.out)" "winget: uninstalled editor 1.0.0"
check winget_gone "$(state /bin/wed)" gone
apt remove hello > /tmp/apt_persist_rm.out
check apt_rm "$(head -n 1 /tmp/apt_persist_rm.out | cut -d' ' -f1-3)" "apt: removed hello"
check apt_gone "$(state /usr/bin/whello)" gone
apt list --installed > /tmp/apt_persist_installed2.out
check apt_db_empty "$(count /tmp/apt_persist_installed2.out '^hello ')" 0
winget list > /tmp/wg_persist_list2.out
check winget_db_empty "$(grep -c '^editor ' /tmp/wg_persist_list2.out)" 0

if [ $bad = 0 ]; then
    echo "pkgmgr: PERSIST OK ($ok checks)"
else
    echo "pkgmgr: PERSIST $bad FAILURES"
fi
