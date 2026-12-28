#!/bin/sh
# WindClone users and permissions self-test (0.1.676), started by qemu-desktop.py
# scenario unixusers. Real setuid root helpers, shadow passwords, sudo policy.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixusers: $name ok"
        ok=$((ok + 1))
    else
        echo "unixusers: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

check sudo_id_u "$(sudo id -u)" 0
check sudo_list "$(sudo -l | grep -c 'may run')" 1
sudo useradd -m alice > /tmp/u_add.out
check useradd_out "$(cat /tmp/u_add.out)" "useradd: user 'alice' added (uid 1001)"
check passwd_alice "$(getent passwd alice | cut -d: -f1)" alice
check passwd_alice_uid "$(getent passwd alice | cut -d: -f3)" 1001
check passwd_alice_home "$(getent passwd alice | cut -d: -f6)" /home/alice
if [ -d /home/alice ]; then r=yes; else r=no; fi
check alice_home_dir "$r" yes

printf 'secret\nsecret\n' | sudo passwd alice > /tmp/u_pw.out 2> /tmp/u_pw.err
check passwd_rc "$?" 0
check passwd_msg "$(grep -c 'password updated for alice' /tmp/u_pw.err)" 1
if [ -f /var/lib/users/shadow ]; then r=yes; else r=no; fi
check shadow_file "$r" yes
check shadow_mode "$(stat /var/lib/users/shadow | grep -c 'Mode: 0600')" 1

check su_alice_name "$(echo secret | su alice -c 'id -un')" alice
check su_alice_uid "$(echo secret | su alice -c 'id -u')" 1001
echo wrong | su alice -c 'id -un' > /tmp/u_badsu.out 2> /tmp/u_badsu.err
check su_bad_rc "$?" 1
check su_bad_msg "$(grep -c 'Authentication failure' /tmp/u_badsu.err)" 1

check sudo_u_alice "$(sudo -u alice id -un)" alice
sudo cat /etc/passwd > /tmp/u_deny.out 2> /tmp/u_deny.err
check sudo_denied_rc "$?" 1
check sudo_denied_msg "$(grep -c 'not allowed' /tmp/u_deny.err)" 1

touch /tmp/u2f
chmod 600 /tmp/u2f
stat /tmp/u2f > /tmp/u_stat2.out
check chmod_600 "$(grep -c 'Mode: 0600' /tmp/u_stat2.out)" 1
chmod 755 /tmp/u2f
stat /tmp/u2f > /tmp/u_stat3.out
check chmod_755 "$(grep -c 'Mode: 0755' /tmp/u_stat3.out)" 1
sudo chown alice /tmp/u2f
check chown_rc "$?" 0
stat /tmp/u2f > /tmp/u_stat.out
check chown_uid "$(grep -c 'Uid: 1001' /tmp/u_stat.out)" 1
chmod 600 /tmp/u2f 2>/dev/null
stat /tmp/u2f > /tmp/u_deny_stat.out
check chmod_not_owner "$(grep -c 'Mode: 0755' /tmp/u_deny_stat.out)" 1

printf 'root-owned\n' > /tmp/u_perm
chmod 644 /tmp/u_perm
echo secret | su alice -c 'echo hacked >> /tmp/u_perm' > /tmp/u_perm.out 2> /tmp/u_perm.err
check perm_denied_rc "$?" 1
check perm_denied_content "$(cat /tmp/u_perm)" root-owned
echo secret | su alice -c 'cat /tmp/u_perm' > /tmp/u_perm.out 2>/dev/null
check perm_read_ok "$(cat /tmp/u_perm.out)" root-owned

sudo passwd -l alice > /tmp/u_lock.out 2> /tmp/u_lock.err
check passwd_lock_rc "$?" 0
echo secret | su alice -c 'id -un' > /tmp/u_locksu.out 2> /tmp/u_locksu.err
check su_locked_rc "$?" 1
# unlock alice again for the persistence check
printf 'secret\nsecret\n' | sudo passwd alice > /tmp/u_pw2.out 2> /tmp/u_pw2.err
check passwd_unlock_rc "$?" 0

sudo useradd bob > /tmp/u_bob_add.out 2>/tmp/u_bob_add.err
bob_rc=$?
check bob_add_rc "$bob_rc" 0
check bob_add_msg "$(cat /tmp/u_bob_add.out)" "useradd: user 'bob' added (uid 1002)"
check bob_added "$(getent passwd bob | cut -d: -f1)" bob
check bob_add_err "$(cat /tmp/u_bob_add.err)" ""
sudo userdel bob > /tmp/u_bob_del.out
check userdel_out "$(cat /tmp/u_bob_del.out)" "userdel: user 'bob' removed"
check bob_gone "$(getent passwd bob | wc -l)" 0

check etc_passwd_clean "$(grep -c '^alice:' /etc/passwd)" 0
check overlay_passwd "$(grep -c '^alice:' /var/lib/users/passwd)" 1

# Clean the scratch output files so the 64 tmpfs slots stay free on reboot;
# alice, her home and /tmp/u2f stay for the persistence check.
/bin/rm -f /tmp/u_add.out /tmp/u_pw.out /tmp/u_pw.err /tmp/u_pw2.out /tmp/u_pw2.err
/bin/rm -f /tmp/u_badsu.out /tmp/u_badsu.err /tmp/u_deny.out /tmp/u_deny.err
/bin/rm -f /tmp/u_deny_stat.out /tmp/u_lock.out /tmp/u_lock.err /tmp/u_locksu.out /tmp/u_locksu.err
/bin/rm -f /tmp/u_perm /tmp/u_perm.out /tmp/u_perm.err /tmp/u_stat.out /tmp/u_stat2.out /tmp/u_stat3.out
/bin/rm -f /tmp/u_bob_add.out /tmp/u_bob_add.err /tmp/u_bob_del.out
/bin/sync
# Keep alice and her password for the persistence check in unixusers_persist.
if [ $bad = 0 ]; then
    echo "unixusers: ALL OK ($ok checks)"
else
    echo "unixusers: $bad FAILURES"
fi
