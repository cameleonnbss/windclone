#!/bin/sh
# WindClone SysV services persistence check (0.1.902), second boot.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "services: PERSIST $name ok"
        ok=$((ok + 1))
    else
        echo "services: PERSIST $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
wait_cond() {
    n=0
    while [ $n -lt "$3" ]; do
        if eval "$1"; then return 0; fi
        sleep 1
        n=$((n + 1))
    done
    return 1
}
wait_pid_change() {
    f=$1 old=$2 n=0
    while [ $n -lt 20 ]; do
        if [ -f "$f" ]; then
            v=$(cat "$f")
            if [ "$v" != "$old" ]; then echo "$v"; return 0; fi
        fi
        sleep 1
        n=$((n + 1))
    done
    echo same
}

# --- auto-start at boot: enabled rc.d services, in numeric order ----------
check autostart_svc_log "$(grep -c '^start$' /var/log/unixsvc.log 2>/dev/null)" 1
service unixsvc status > /tmp/svc.out 2>&1
check autostart_status_rc "$?" 0
check rc_order "$(tr '\n' ',' < /var/log/unixboot.log 2>/dev/null)" "svc,ord1,ord2,"
if [ -f /var/log/unixoff.log ]; then off_ran=yes; else off_ran=no; fi
check chkconfig_off_skipped "$off_ran" no
check rc_local_ran "$(grep -c '^rc-local$' /var/log/rclocal.log 2>/dev/null)" 1

# --- respawn entry started at boot and still supervised -------------------
ok_resp=$(wait_cond '[ -f /var/run/unixresp.pid ]' 0 20 && echo yes || echo no)
check respawn_boot_started "$ok_resp" yes
rpid=$(cat /var/run/unixresp.pid)
if [ -d "/proc/$rpid" ]; then alive=yes; else alive=no; fi
check respawn_boot_alive "$alive" yes
service --status-all > /tmp/svc.out 2>&1
check status_all_respawn_plus "$(grep -c '^ \[ + \]  unixresp$' /tmp/svc.out)" 1
check status_all_svc_plus "$(grep -c '^ \[ + \]  unixsvc$' /tmp/svc.out)" 1
kill "$rpid"
rpid2=$(wait_pid_change /var/run/unixresp.pid "$rpid")
if [ "$rpid2" != "same" ] && [ "$rpid2" != "$rpid" ]; then changed=yes; else changed=no; fi
check respawn_pid_changed "$changed" yes
if [ -d "/proc/$rpid2" ]; then ralive=yes; else ralive=no; fi
check respawn_new_alive "$ralive" yes

# Clean stop after the checks.
service unixsvc stop > /tmp/svc.out 2>&1
check cleanup_stop_rc "$?" 0
service unixsvc status > /tmp/svc.out 2>&1
check cleanup_status_rc "$?" 3

if [ $bad = 0 ]; then
    echo "services: PERSIST OK ($ok checks)"
else
    echo "services: PERSIST $bad FAILURES"
fi
