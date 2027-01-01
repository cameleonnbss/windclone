#!/bin/sh
# WindClone SysV services self-test (0.1.902), first boot.
# Run from the desktop terminal: sh /tmp/unixservices.sh
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "services: $name ok"
        ok=$((ok + 1))
    else
        echo "services: $name FAIL got=[$got] want=[$want]"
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

mkdir -p /var/run /etc/init.d /etc/rc.d /var/lib/chkconfig /var/log
rm -f /var/log/unixsvc.log /var/log/unixboot.log /var/log/unixoff.log \
      /var/log/rclocal.log /var/log/unixresp.log /var/run/unixsvc.pid \
      /var/run/unixresp.pid

cat > /etc/init.d/unixsvc <<'EOF'
#!/bin/sh
# chkconfig: 2345 10 90
P=/var/run/unixsvc.pid
L=/var/log/unixsvc.log
B=/var/log/unixboot.log
case "$1" in
 start)
   echo start >> "$L"
   echo svc >> "$B"
   /bin/sleep 300 &
   echo $! > "$P"
   ;;
 stop)
   if [ -f "$P" ]; then
     kill "$(cat "$P")" 2>/dev/null
     rm -f "$P"
   fi
   ;;
esac
EOF
cat > /etc/init.d/unixord1 <<'EOF'
#!/bin/sh
# chkconfig: 2345 20 90
echo ord1 >> /var/log/unixboot.log
EOF
cat > /etc/init.d/unixord2 <<'EOF'
#!/bin/sh
# chkconfig: 2345 30 90
echo ord2 >> /var/log/unixboot.log
EOF
cat > /etc/init.d/unixoff <<'EOF'
#!/bin/sh
# chkconfig: 2345 40 90
echo started >> /var/log/unixoff.log
EOF
cat > /etc/init.d/unixresp <<'EOF'
#!/bin/sh
case "$1" in
 run)
   echo $$ > /var/run/unixresp.pid
   echo run >> /var/log/unixresp.log
   exec /bin/sleep 300
   ;;
esac
EOF
cat > /etc/rc.local <<'EOF'
#!/bin/sh
echo rc-local >> /var/log/rclocal.log
EOF
cat > /etc/inittab <<'EOF'
# respawn service test
unixresp:respawn:/bin/sh /etc/init.d/unixresp run
EOF

# --- service status and start/stop ---------------------------------------
service unixsvc status > /tmp/svc.out 2>&1
check status_stopped_rc "$?" 3
service unixsvc start > /tmp/svc.out 2>&1
check start_rc "$?" 0
check start_line "$(grep -c '^start$' /var/log/unixsvc.log)" 1
service unixsvc status > /tmp/svc.out 2>&1
check status_running_rc "$?" 0
pid1=$(cat /var/run/unixsvc.pid)
if [ -d "/proc/$pid1" ]; then alive=yes; else alive=no; fi
check start_process_alive "$alive" yes

# --- stop truly kills the process ----------------------------------------
service unixsvc stop > /tmp/svc.out 2>&1
check stop_rc "$?" 0
service unixsvc status > /tmp/svc.out 2>&1
check stop_status_rc "$?" 3
sleep 1
if [ -d "/proc/$pid1" ]; then gone=no; else gone=yes; fi
check stop_process_gone "$gone" yes

# --- restart changes the PID ---------------------------------------------
service unixsvc start > /tmp/svc.out 2>&1
check restart_start_rc "$?" 0
pid_a=$(cat /var/run/unixsvc.pid)
service unixsvc restart > /tmp/svc.out 2>&1
check restart_rc "$?" 0
pid_b=$(cat /var/run/unixsvc.pid)
if [ "$pid_a" != "$pid_b" ]; then changed=yes; else changed=no; fi
check restart_pid_changed "$changed" yes
if [ -d "/proc/$pid_a" ]; then old=still; else old=gone; fi
check restart_old_gone "$old" gone
if [ -d "/proc/$pid_b" ]; then new=alive; else new=dead; fi
check restart_new_alive "$new" alive
service unixsvc stop > /tmp/svc.out 2>&1

# --- chkconfig on/off and --status-all -----------------------------------
sum_before=$(md5sum /etc/init.d/unixsvc | cut -d' ' -f1)
chkconfig unixsvc on > /tmp/svc.out 2>&1
check chk_on_rc "$?" 0
check chk_on_link "$(readlink /etc/rc.d/S10unixsvc)" "/etc/init.d/unixsvc"
check chk_script_unchanged "$(md5sum /etc/init.d/unixsvc | cut -d' ' -f1)" "$sum_before"
service unixsvc start > /tmp/svc.out 2>&1
service --status-all > /tmp/svc.out 2>&1
check status_all_plus "$(grep -c '^ \[ + \]  unixsvc$' /tmp/svc.out)" 1
service unixsvc stop > /tmp/svc.out 2>&1
service --status-all > /tmp/svc.out 2>&1
check status_all_minus "$(grep -c '^ \[ - \]  unixsvc$' /tmp/svc.out)" 1
chkconfig unixord1 on > /tmp/svc.out 2>&1
check chk_ord1_rc "$?" 0
chkconfig unixord2 on > /tmp/svc.out 2>&1
check chk_ord2_rc "$?" 0
chkconfig unixoff on > /tmp/svc.out 2>&1
check chk_off_on_rc "$?" 0
chkconfig unixoff off > /tmp/svc.out 2>&1
check chk_off_off_rc "$?" 0
if [ -e /etc/rc.d/S40unixoff ]; then gone=no; else gone=yes; fi
check chk_off_link_gone "$gone" yes

# --- respawn service relaunched after kill --------------------------------
ok_start=$(wait_cond '[ -f /var/run/unixresp.pid ]' 0 20 && echo yes || echo no)
check respawn_started "$ok_start" yes
rpid1=$(cat /var/run/unixresp.pid)
if [ -d "/proc/$rpid1" ]; then ra=yes; else ra=no; fi
check respawn_alive "$ra" yes
kill "$rpid1"
rpid2=$(wait_pid_change /var/run/unixresp.pid "$rpid1")
if [ "$rpid2" != "same" ] && [ "$rpid2" != "$rpid1" ]; then rchanged=yes; else rchanged=no; fi
check respawn_pid_changed "$rchanged" yes
if [ -d "/proc/$rpid2" ]; then rb=yes; else rb=no; fi
check respawn_new_alive "$rb" yes
check respawn_log_runs "$(grep -c '^run$' /var/log/unixresp.log)" 2

# Leave enabled services and inittab on disk for the second-boot check.
rm -f /var/log/unixsvc.log /var/log/unixboot.log /var/log/unixoff.log \
      /var/log/rclocal.log
service unixsvc stop > /tmp/svc.out 2>&1
rm -f /var/run/unixsvc.pid /var/run/unixresp.pid
sync
if [ $bad = 0 ]; then
    echo "services: ALL OK ($ok checks)"
else
    echo "services: $bad FAILURES"
fi
