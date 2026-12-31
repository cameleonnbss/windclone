#!/bin/sh
# WindClone cron/at self-test (0.1.701), started by qemu-desktop.py cronat.
# Real crontabs per user, crontab -e via $EDITOR, crond and atd daemons.
# Scratch files stay in /tmp/ca: only inputs and the editor script live there,
# so the 64 tmpfs slots stay free.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "cronat: $name ok"
        ok=$((ok + 1))
    else
        echo "cronat: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
wait_file() {
    f=$1 n=0
    while [ ! -f "$f" ] && [ $n -lt "$2" ]; do
        sleep 1
        n=$((n + 1))
    done
    if [ -f "$f" ]; then echo yes; else echo no; fi
}

mkdir -p /tmp/ca
o=$(sudo useradd alice 2>&1); rc=$?
printf 'secret\nsecret\n' | sudo passwd alice > /dev/null 2>&1
check alice_added "$(getent passwd alice | cut -d: -f1)" alice

cat > /tmp/ca/ed.sh <<'EOF'
#!/bin/sh
echo '* * * * * echo edit-ok > /tmp/cron_edit_out' >> "$1"
EOF
chmod 755 /tmp/ca/ed.sh

printf '@reboot echo cron-reboot-ok > /tmp/cron_reboot_out\n* * * * * echo root-ok > /tmp/cron_root_out\n' > /tmp/ca/rootcron
sudo crontab /tmp/ca/rootcron > /dev/null 2>&1
check root_install_rc "$?" 0
o=$(sudo crontab -l | grep -c '^@reboot echo cron-reboot-ok'); check root_crontab_list "$o" 1
o=$(sudo crontab -l | grep -c '^[*] [*] [*] [*] [*] echo root-ok'); check root_crontab_job "$o" 1

printf '* * * * * echo alice-ok > /tmp/cron_alice_out\n' > /tmp/ca/alicecron
sudo crontab -u alice /tmp/ca/alicecron > /dev/null 2>&1
check alice_install_rc "$?" 0
o=$(sudo crontab -l -u alice | grep -c 'echo alice-ok'); check alice_crontab_list "$o" 1
alice_path_ok=no
if [ -f /var/spool/cron/crontabs/alice ]; then alice_path_ok=yes; fi
check alice_spool_file "$alice_path_ok" yes

export EDITOR=/tmp/ca/ed.sh
crontab -e 2>&1
check user_edit_rc "$?" 0
o=$(crontab -l | grep -c 'echo edit-ok'); check user_crontab_list "$o" 1
o=$(grep -c 'echo edit-ok' /var/spool/cron/crontabs/user); check user_spool_file "$o" 1

printf 'not a valid line\n' | crontab - > /dev/null 2>&1
check invalid_rc "$?" 1
o=$(crontab -l | grep -c 'echo edit-ok'); check invalid_kept "$o" 1

# carol: list without crontab, install from stdin, remove it
sudo useradd carol > /dev/null 2>&1
sudo crontab -u carol -l > /dev/null 2>&1
check carol_missing_rc "$?" 1
printf '* * * * * true\n' | sudo crontab -u carol -
check carol_stdin_rc "$?" 0
o=$(sudo crontab -u carol -l | grep -c '^[*] [*] [*] [*] [*] true'); check carol_list "$o" 1
sudo crontab -u carol -r
check carol_remove_rc "$?" 0
sudo crontab -u carol -l > /dev/null 2>&1
check carol_removed_rc "$?" 1

# /var/spool/cron/NAME flat format (0.1.830): carol has no crontabs/carol file
printf '* * * * * echo flat-ok > /tmp/cron_flat_out\n' | sudo /bin/tee /var/spool/cron/carol > /dev/null
check flat_spool_written "$?" 0

# start both daemons as root (allowed by /etc/sudoers)
sudo crond > /tmp/crond.log 2>&1 &
sudo atd > /tmp/atd.log 2>&1 &
sleep 1
check cron_reboot_file "$(wait_file /tmp/cron_reboot_out 15)" yes
sleep 1
o=$(cat /var/log/cron); echo "cronat: cronlog=[$o]"
check cron_reboot_content "$(cat /tmp/cron_reboot_out 2>/dev/null)" cron-reboot-ok

n=0
while [ ! -f /tmp/cron_root_out ] && [ $n -lt 80 ]; do sleep 1; n=$((n + 1)); done
check cron_root_file "$(cat /tmp/cron_root_out 2>/dev/null)" root-ok
check cron_alice_file "$(cat /tmp/cron_alice_out 2>/dev/null)" alice-ok
check cron_edit_file "$(cat /tmp/cron_edit_out 2>/dev/null)" edit-ok
stat /tmp/cron_alice_out > /tmp/ca/alice.stat 2>/dev/null
check cron_alice_uid "$(grep -c 'Uid: 1001' /tmp/ca/alice.stat)" 1
check cron_log_has_job "$(grep -c 'root-ok.*-> started' /var/log/cron)" 1
n=0
while [ ! -f /tmp/cron_flat_out ] && [ $n -lt 20 ]; do sleep 1; n=$((n + 1)); done
check cron_flat_file "$(cat /tmp/cron_flat_out 2>/dev/null)" flat-ok
check cron_flat_log "$(grep -c 'user/carol: CMD echo flat-ok.*-> started' /var/log/cron)" 1

# at: immediate job
printf 'echo at-now-ok > /tmp/at_now_out\n' | at now > /dev/null 2>&1
check at_submit_rc "$?" 0
o=$(printf 'x\n' | at now 2>&1); check at_submit_msg "$(echo "$o" | cut -d' ' -f1-2)" "at: job"
check at_now_file "$(wait_file /tmp/at_now_out 15)" yes
check at_now_content "$(cat /tmp/at_now_out 2>/dev/null)" at-now-ok

# atd removes the finished job right after the script exits: wait for it.
atq > /tmp/ca/atq.out
n=0
while [ "$(wc -l < /tmp/ca/atq.out)" != "0" ] && [ $n -lt 15 ]; do
    sleep 1
    n=$((n + 1))
    atq > /tmp/ca/atq.out
done
check atq_immediate_gone "$(wc -l < /tmp/ca/atq.out)" 0

# at: queued job, atq then atrm
echo 'echo later > /tmp/at_later_out' | at now + 5 minutes > /dev/null 2>&1
check at_queue_rc "$?" 0
atq > /tmp/ca/atq.out
o=$(wc -l < /tmp/ca/atq.out); check atq_count "$o" 1
jid=$(cut -f1 /tmp/ca/atq.out)
o=$(atrm "$jid" 2>&1)
check atrm_msg "$(echo "$o" | cut -d' ' -f1-3)" "atrm: removed job"
atq > /tmp/ca/atq.out
o=$(wc -l < /tmp/ca/atq.out); check atq_empty "$o" 0
check at_later_absent "$(test -f /tmp/at_later_out && echo present || echo gone)" gone

# at as another user: su reads the password file, at reads the job file
printf 'echo at-alice-ok > /tmp/at_alice_out\n' > /tmp/ca/alice_job
printf 'secret\n' > /tmp/ca/pwfile
o=$(su alice -c 'at -f /tmp/ca/alice_job now' < /tmp/ca/pwfile 2>&1); rc=$?
check at_alice_submit_rc "$rc" 0
check at_alice_file "$(wait_file /tmp/at_alice_out 15)" yes
check at_alice_content "$(cat /tmp/at_alice_out 2>/dev/null)" at-alice-ok
stat /tmp/at_alice_out > /tmp/ca/alice.stat 2>/dev/null
check at_alice_uid "$(grep -c 'Uid: 1001' /tmp/ca/alice.stat)" 1
# atd removes the finished alice job right after its script exits: wait for it.
atq > /tmp/ca/atq.out
n=0
while [ "$(wc -l < /tmp/ca/atq.out)" != "0" ] && [ $n -lt 15 ]; do
    sleep 1
    n=$((n + 1))
    atq > /tmp/ca/atq.out
done

# midnight parse + remove, then leave one queued job for the reboot check
echo 'echo midnight' | at midnight > /dev/null 2>&1
check at_midnight_rc "$?" 0
atq > /tmp/ca/atq.out
mid=$(head -n 1 /tmp/ca/atq.out | cut -f1)
atrm "$mid" > /dev/null 2>&1
atq > /tmp/ca/atq.out
o=$(wc -l < /tmp/ca/atq.out); check at_midnight_removed "$o" 0
echo 'echo future' | at now + 10 minutes > /dev/null 2>&1
check at_future_rc "$?" 0
atq > /tmp/ca/atq.out
o=$(cat /tmp/ca/atq.out); echo "cronat: atqdbg=[$o]"
o=$(wc -l < /tmp/ca/atq.out); check atq_persist_count "$o" 1

# at 14:30 parse and spool, then remove (0.1.830)
echo 'echo at1430 > /tmp/at_1430_out' | at 14:30 > /tmp/ca_at1430.out 2>&1
check at_1430_rc "$?" 0
atq > /tmp/ca/atq.out
check at_1430_queued "$(grep -c '14:30' /tmp/ca/atq.out)" 1
jid=$(grep '14:30' /tmp/ca/atq.out | head -n 1 | cut -f1)
atrm "$jid" > /dev/null 2>&1
atq > /tmp/ca/atq.out
check at_1430_removed "$(grep -c '14:30' /tmp/ca/atq.out)" 0

# Clean scratch files so the 64 tmpfs slots stay free on reboot; keep the
# crontabs, the pending at job and alice for the persistence check.
/bin/rm -rf /tmp/ca
/bin/rm -f /tmp/cron_reboot_out /tmp/cron_root_out /tmp/cron_alice_out
/bin/rm -f /tmp/cron_edit_out /tmp/at_now_out /tmp/at_alice_out /tmp/at_later_out
/bin/rm -f /tmp/cron_flat_out /tmp/ca_at1430.out
/bin/rm -f /tmp/crond.log /tmp/atd.log
/bin/sync
if [ $bad = 0 ]; then
    echo "cronat: ALL OK ($ok checks)"
else
    echo "cronat: $bad FAILURES"
fi
