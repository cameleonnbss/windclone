#!/bin/sh
# WindClone users persistence check (0.1.676): second boot on the same disk.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixusers: PERSIST $name ok"
        ok=$((ok + 1))
    else
        echo "unixusers: PERSIST $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check persist_alice "$(getent passwd alice | cut -d: -f1)" alice
check persist_uid "$(getent passwd alice | cut -d: -f3)" 1001
check persist_shadow "$(stat /var/lib/users/shadow | grep -c 'Mode: 0600')" 1
echo secret | su alice -c 'id -un' > /tmp/u_p_su.out 2>/dev/null
check persist_su "$(cat /tmp/u_p_su.out)" alice
stat /tmp/u2f > /tmp/u_p_stat.out
check persist_owner "$(grep -c 'Uid: 1001' /tmp/u_p_stat.out)" 1
check persist_mode "$(grep -c 'Mode: 0755' /tmp/u_p_stat.out)" 1
if [ $bad = 0 ]; then
    echo "unixusers: PERSIST OK ($ok checks)"
else
    echo "unixusers: PERSIST $bad FAILURES"
fi
