#!/bin/sh
# WindClone cron/at persistence check (0.1.676): second boot on the same disk.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "cronat: PERSIST $name ok"
        ok=$((ok + 1))
    else
        echo "cronat: PERSIST $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check root_crontab "$(sudo crontab -l | grep -c 'echo root-ok')" 1
check alice_crontab "$(sudo crontab -u alice -l | grep -c 'echo alice-ok')" 1
check user_crontab "$(crontab -l | grep -c 'echo edit-ok')" 1
check alice_account "$(getent passwd alice | cut -d: -f1)" alice
check at_job_persists "$(atq | wc -l)" 1
atq > /tmp/ca_atq.out
jid=$(head -n 1 /tmp/ca_atq.out | cut -f1)
atrm "$jid" > /tmp/ca_rm.out 2>&1
check at_job_removed "$(atq | wc -l)" 0

rm -f /tmp/cron_alice_out /tmp/cron_root_out
sudo crond > /tmp/crond.log 2>&1 &
n=0
while [ ! -f /tmp/cron_alice_out ] && [ $n -lt 80 ]; do sleep 1; n=$((n + 1)); done
check cron_alice_rerun "$(cat /tmp/cron_alice_out 2>/dev/null)" alice-ok
check cron_root_rerun "$(cat /tmp/cron_root_out 2>/dev/null)" root-ok
stat /tmp/cron_alice_out > /tmp/ca_alice.stat 2>/dev/null
check cron_alice_uid "$(grep -c 'Uid: 1001' /tmp/ca_alice.stat)" 1

if [ $bad = 0 ]; then
    echo "cronat: PERSIST OK ($ok checks)"
else
    echo "cronat: PERSIST $bad FAILURES"
fi
