#!/bin/sh
# WindClone system logs self-test (0.1.906), first boot.
# Run from the desktop terminal: sh /tmp/unixsyslog.sh
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "syslog: $name ok"
        ok=$((ok + 1))
    else
        echo "syslog: $name FAIL got=[$got] want=[$want]"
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
count_in() {
    pat=$1 file=$2
    if [ -f "$file" ]; then
        c=$(grep -c "$pat" "$file" 2>/dev/null)
        if [ -n "$c" ]; then echo "$c"; else echo 0; fi
    else
        echo 0
    fi
}

# --- service syslog running (auto-start or manual) -------------------------
if ! service syslog status > /dev/null 2>&1; then
    service syslog start > /tmp/syslog_svc.out 2>&1
fi
up=$(wait_cond '[ -f /var/run/syslogd.pid ] && [ -S /dev/log ]' 0 15 && echo yes || echo no)
check service_up "$up" yes
check dev_log_socket "$([ -S /dev/log ] && echo yes || echo no)" yes
check dev_log_not_fifo "$([ -p /dev/log ] && echo yes || echo no)" no
sleep 1

# --- 10 messages d'affilee dans /dev/log AF_UNIX, sans perte -------------- 
i=0
while [ $i -lt 10 ]; do
    logger -t burst-app "burst message $i"
    i=$((i + 1))
done
wait_cond '[ "$(grep -c "burst message" /var/log/daemon.log 2>/dev/null)" = "10" ]' 0 15
sleep 1
check burst_ten_daemon "$(count_in 'burst message' /var/log/daemon.log)" 10
check burst_ten_syslog "$(count_in 'burst message' /var/log/syslog)" 10

# --- 3 messages from 2 programs -------------------------------------------
logger -t daemon-app "daemon message one"
logger -p daemon.info -t daemon-app "daemon message two"
logger -t auth-app "auth message three"
wait_cond '[ "$(grep -c "auth message three" /var/log/syslog 2>/dev/null)" = "1" ]' 0 15
sleep 1

check daemon_log_one "$(count_in 'daemon message one' /var/log/daemon.log)" 1
check daemon_log_two "$(count_in 'daemon message two' /var/log/daemon.log)" 1
check auth_log_three "$(count_in 'auth message three' /var/log/auth.log)" 1
check daemon_not_in_auth "$(count_in 'daemon message' /var/log/auth.log)" 0
check auth_not_in_daemon "$(count_in 'auth message three' /var/log/daemon.log)" 0
check auth_not_in_kern "$(count_in 'auth message three' /var/log/kern.log)" 0
check daemon_not_in_kern "$(count_in 'daemon message' /var/log/kern.log)" 0
check syslog_all "$(count_in 'daemon message one' /var/log/syslog)" 1
check syslog_all_two "$(count_in 'daemon message two' /var/log/syslog)" 1
check syslog_all_auth "$(count_in 'auth message three' /var/log/syslog)" 1

line=$(grep 'daemon message one' /var/log/syslog | head -1)
fmt=$(echo "$line" | grep -c '^[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9] [0-9][0-9]:[0-9][0-9]:[0-9][0-9] windclone daemon-app\[[0-9][0-9]*\]: daemon message one$')
check syslog_format "$fmt" 1

# --- kernel messages, dmesg and grep filter -------------------------------
kmsg=$(count_in 'kernel:' /var/log/messages)
if [ "$kmsg" -gt 0 ] 2>/dev/null; then km=yes; else km=no; fi
check messages_kernel "$km" yes
dmesg > /tmp/syslog_dmesg.out 2>/dev/null
kboot=$(grep -c 'boot' /tmp/syslog_dmesg.out 2>/dev/null)
if [ "$kboot" -gt 0 ] 2>/dev/null; then dk=yes; else dk=no; fi
check dmesg_kernel "$dk" yes
if [ "$(count_in 'kernel:' /var/log/messages)" -gt 0 ] 2>/dev/null; then kg=yes; else kg=no; fi
check grep_kernel_filter "$kg" yes
if [ "$(count_in 'syslogd' /var/log/messages)" -gt 0 ] 2>/dev/null; then sg=yes; else sg=no; fi
check grep_syslog_program "$sg" yes

# --- forced rotation: old content in .1.gz readable with zcat -------------
logrotate -f /etc/logrotate.conf > /tmp/syslog_lr.out 2>&1
check logrotate_rc "$?" 0
has_gz=$(wait_cond '[ -f /var/log/syslog.1.gz ]' 0 10 && echo yes || echo no)
check rotate_1gz_exists "$has_gz" yes
check zcat_old_one "$(zcat /var/log/syslog.1.gz | grep -c 'daemon message one')" 1
check zcat_old_auth "$(zcat /var/log/syslog.1.gz | grep -c 'auth message three')" 1
check old_not_in_current "$(count_in 'daemon message one' /var/log/syslog)" 0
logger -t daemon-app "after rotate"
wait_cond '[ "$(grep -c "after rotate" /var/log/syslog 2>/dev/null)" = "1" ]' 0 15
sleep 1
check new_after_rotate "$(count_in 'after rotate' /var/log/syslog)" 1
check old_still_not_current "$(count_in 'daemon message one' /var/log/syslog)" 0

# --- journalctl rereads recorded (and rotated) journals --------------------
check journal_u_old "$(journalctl -u daemon-app | grep -c 'daemon message one')" 1
check journal_u_new "$(journalctl -u daemon-app | grep -c 'after rotate')" 1
check journal_u_auth "$(journalctl -u auth-app | grep -c 'auth message three')" 1
check journal_since "$(journalctl --since '1970-01-01' | grep -c 'auth message three')" 1
check journal_n_last "$(journalctl -n 1 | grep -c 'after rotate')" 1
if [ "$(journalctl -n 1 | grep -c 'daemon message one')" = "0" ]; then jn=yes; else jn=no; fi
check journal_n_one_line "$jn" yes

# --- second rotation: .1.gz shifts to .2.gz, rotate 2 keeps both -----------
logrotate -f /etc/logrotate.conf > /tmp/syslog_lr2.out 2>&1
check logrotate_second_rc "$?" 0
has_2gz=$(wait_cond '[ -f /var/log/syslog.2.gz ]' 0 10 && echo yes || echo no)
check rotate_2gz_exists "$has_2gz" yes
check zcat_2gz_old "$(zcat /var/log/syslog.2.gz | grep -c 'daemon message one')" 1
check zcat_1gz_recent "$(zcat /var/log/syslog.1.gz | grep -c 'after rotate')" 1
if [ -f /var/log/syslog.3.gz ]; then old3=yes; else old3=no; fi
check rotate_max_two "$old3" no
logger -t auth-app "final auth message"
wait_cond '[ "$(grep -c "final auth message" /var/log/syslog 2>/dev/null)" = "1" ]' 0 15
sleep 1
check after_reload_file "$(count_in 'final auth message' /var/log/syslog)" 1
check auth_final_log "$(count_in 'final auth message' /var/log/auth.log)" 1
check journal_u_deep "$(journalctl -u daemon-app | grep -c 'daemon message one')" 1

if [ $bad = 0 ]; then
    echo "syslog: ALL OK ($ok checks)"
else
    echo "syslog: $bad FAILURES ($ok ok)"
fi
