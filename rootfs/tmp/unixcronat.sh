#!/bin/sh
# WindClone cron/at self-test (0.1.676), started by qemu-desktop.py cronat.
# Real crontabs per user, crontab -e via $EDITOR, crond and atd daemons.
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
sudo useradd alice > /tmp/ca/add.out
printf 'secret\nsecret\n' | sudo passwd alice > /tmp/ca/pw.out 2> /tmp/ca/pw.err
check alice_added "$(getent passwd alice | cut -d: -f1)" alice

cat > /tmp/ca/ed.sh <<'EOF'
#!/bin/sh
echo '* * * * * echo edit-ok > /tmp/cron_edit_out' >> "$1"
EOF
chmod 755 /tmp/ca/ed.sh

printf '@reboot echo cron-reboot-ok > /tmp/cron_reboot_out\n* * * * * echo root-ok > /tmp/cron_root_out\n' > /tmp/ca/rootcron
sudo crontab /tmp/ca/rootcron
check root_install_rc "$?" 0
check root_crontab_list "$(sudo crontab -l | grep -c '^@reboot echo cron-reboot-ok')" 1
check root_crontab_job "$(sudo crontab -l | grep -c '^[*] [*] [*] [*] [*] echo root-ok')" 1

printf '* * * * * echo alice-ok > /tmp/cron_alice_out\n' > /tmp/ca/alicecron
sudo crontab -u alice /tmp/ca/alicecron
check alice_install_rc "$?" 0
check alice_crontab_list "$(sudo crontab -l -u alice | grep -c 'echo alice-ok')" 1
alice_path_ok=no
if [ -f /var/spool/cron/crontabs/alice ]; then alice_path_ok=yes; fi
check alice_spool_file "$alice_path_ok" yes

export EDITOR=/tmp/ca/ed.sh
crontab -e
check user_edit_rc "$?" 0
check user_crontab_list "$(crontab -l | grep -c 'echo edit-ok')" 1
check user_spool_file "$(grep -c 'echo edit-ok' /var/spool/cron/crontabs/user)" 1

printf 'not a valid line\n' | crontab - > /tmp/ca/bad.out 2> /tmp/ca/bad.err
check invalid_rc "$?" 1
check invalid_kept "$(crontab -l | grep -c 'echo edit-ok')" 1

# carol: list without crontab, install from stdin, remove it
sudo useradd carol > /tmp/ca/carol.out
sudo crontab -u carol -l > /tmp/ca/carol.out 2> /tmp/ca/carol.err
check carol_missing_rc "$?" 1
printf '* * * * * true\n' | sudo crontab -u carol -
check carol_stdin_rc "$?" 0
check carol_list "$(sudo crontab -u carol -l | grep -c '^[*] [*] [*] [*] [*] true')" 1
sudo crontab -u carol -r
check carol_remove_rc "$?" 0
sudo crontab -u carol -l > /tmp/ca/carol2.out 2>/dev/null
check carol_removed_rc "$?" 1

# start both daemons as root (allowed by /etc/sudoers)
sudo crond > /tmp/crond.log 2>&1 &
sudo atd > /tmp/atd.log 2>&1 &
sleep 1
check cron_reboot_file "$(wait_file /tmp/cron_reboot_out 15)" yes
sleep 1
echo "cronat: cronlog=[$(cat /var/log/cron 2>/dev/null | tr '\n' '|')]"
check cron_reboot_content "$(cat /tmp/cron_reboot_out 2>/dev/null)" cron-reboot-ok

n=0
while [ ! -f /tmp/cron_root_out ] && [ $n -lt 80 ]; do sleep 1; n=$((n + 1)); done
check cron_root_file "$(cat /tmp/cron_root_out 2>/dev/null)" root-ok
check cron_alice_file "$(cat /tmp/cron_alice_out 2>/dev/null)" alice-ok
check cron_edit_file "$(cat /tmp/cron_edit_out 2>/dev/null)" edit-ok
stat /tmp/cron_alice_out > /tmp/ca/alice.stat 2>/dev/null
check cron_alice_uid "$(grep -c 'Uid: 1001' /tmp/ca/alice.stat)" 1
check cron_log_has_job "$(grep -c 'root-ok' /var/log/cron)" 1

# at: immediate job
printf 'echo at-now-ok > /tmp/at_now_out\n' | at now > /tmp/ca/at1.out 2>/tmp/ca/at1.err
check at_submit_rc "$?" 0
check at_submit_msg "$(head -n 1 /tmp/ca/at1.out | cut -d' ' -f1-2)" "at: job"
check at_now_file "$(wait_file /tmp/at_now_out 15)" yes
check at_now_content "$(cat /tmp/at_now_out 2>/dev/null)" at-now-ok

# at: queued job, atq then atrm
echo 'echo later > /tmp/at_later_out' | at now + 5 minutes > /tmp/ca/at2.out 2>&1
check at_queue_rc "$?" 0
check atq_count "$(atq | wc -l)" 1
jid=$(atq | head -n 1 | cut -f1)
atrm "$jid" > /tmp/ca/atrm.out 2>&1
check atrm_msg "$(head -n 1 /tmp/ca/atrm.out | cut -d' ' -f1-3)" "atrm: removed job"
check atq_empty "$(atq | wc -l)" 0
check at_later_absent "$(test -f /tmp/at_later_out && echo present || echo gone)" gone

# at as another user: su reads the password file, at reads the job file
printf 'echo at-alice-ok > /tmp/at_alice_out\n' > /tmp/ca/alice_job
printf 'secret\n' > /tmp/ca/pwfile
su alice -c 'at -f /tmp/ca/alice_job now' < /tmp/ca/pwfile > /tmp/ca/at3.out 2> /tmp/ca/at3.err
check at_alice_submit_rc "$?" 0
check at_alice_err "$(cat /tmp/ca/at3.err)" ""
check at_alice_file "$(wait_file /tmp/at_alice_out 15)" yes
check at_alice_content "$(cat /tmp/at_alice_out 2>/dev/null)" at-alice-ok
stat /tmp/at_alice_out > /tmp/ca/at_alice.stat 2>/dev/null
check at_alice_uid "$(grep -c 'Uid: 1001' /tmp/ca/at_alice.stat)" 1

# midnight parse + remove, then leave one queued job for the reboot check
echo 'echo midnight' | at midnight > /tmp/ca/at4.out 2>&1
check at_midnight_rc "$?" 0
mid=$(atq | head -n 1 | cut -f1)
atrm "$mid" > /tmp/ca/atrm2.out 2>&1
check at_midnight_removed "$(atq | wc -l)" 0
echo 'echo future' | at now + 10 minutes > /tmp/ca/at5.out 2>&1
check at_future_rc "$?" 0
echo "cronat: atqdbg=[$(atq | tr '\n' '|')]"
check atq_persist_count "$(atq | wc -l)" 1

/bin/rm -rf /tmp/ca
/bin/rm -f /tmp/cron_*.out /tmp/at_*.out
/bin/sync
if [ $bad = 0 ]; then
    echo "cronat: ALL OK ($ok checks)"
else
    echo "cronat: $bad FAILURES"
fi
