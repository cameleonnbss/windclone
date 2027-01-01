#!/bin/sh
# WindClone users and permissions self-test (0.1.905), started by
# qemu-desktop.py scenario unixusers.  Real setuid root helpers, /etc
# databases, shadow passwords, groups, sudo policy.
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
check passwd_alice_gid "$(getent passwd alice | cut -d: -f4)" 1001
check passwd_alice_home "$(getent passwd alice | cut -d: -f6)" /home/alice
check passwd_alice_shell "$(getent passwd alice | cut -d: -f7)" /bin/sh
check passwd_alice_in_etc "$(grep -c '^alice:' /etc/passwd)" 1
if [ -d /home/alice ]; then r=yes; else r=no; fi
check alice_home_dir "$r" yes
check alice_home_owner "$(stat /home/alice | grep -c 'Uid: 1001')" 1
check alice_group_in_etc "$(grep -c '^alice:x:1001:' /etc/group)" 1

printf 'secret\nsecret\n' | sudo passwd alice > /tmp/u_pw.out 2> /tmp/u_pw.err
check passwd_rc "$?" 0
check passwd_msg "$(grep -c 'password updated for alice' /tmp/u_pw.err)" 1
if [ -f /etc/shadow ]; then r=yes; else r=no; fi
check shadow_file "$r" yes
check shadow_mode "$(stat /etc/shadow | grep -c 'Mode: 0600')" 1
check shadow_hash_alg "$(sudo grep '^alice:' /etc/shadow | cut -d: -f2 | cut -c1-5)" '$ws1$'
check shadow_fields "$(sudo grep '^alice:' /etc/shadow | awk -F: '{print NF}')" 9
check shadow_login_shell "$(sudo grep '^alice:' /etc/shadow | cut -d: -f3)" 0

check su_alice_name "$(echo secret | su alice -c 'id -un')" alice
check su_alice_uid "$(echo secret | su alice -c 'id -u')" 1001
echo wrong | su alice -c 'id -un' > /tmp/u_badsu.out 2> /tmp/u_badsu.err
check su_bad_rc "$?" 1
check su_bad_msg "$(grep -c 'Authentication failure' /tmp/u_badsu.err)" 1

check sudo_u_alice "$(sudo -u alice id -un)" alice
sudo cat /etc/passwd > /tmp/u_deny.out 2> /tmp/u_deny.err
check sudo_denied_rc "$?" 1
check sudo_denied_msg "$(grep -c 'not allowed' /tmp/u_deny.err)" 1

# sudo rule without NOPASSWD: alice must give her password (0.1.804).
printf 'secret\n' | su alice -c 'echo secret | sudo /bin/id' > /tmp/u_spw.out 2> /tmp/u_spw.err
check sudo_pw_rc "$?" 0
check sudo_pw_uid "$(head -n 1 /tmp/u_spw.out | cut -d' ' -f1)" "uid=0(root)"
printf 'secret\n' | su alice -c 'echo wrong | sudo /bin/id' > /tmp/u_spwbad.out 2> /tmp/u_spwbad.err
check sudo_pwbad_rc "$?" 1
check sudo_pwbad_msg "$(grep -c '1 incorrect password attempt' /tmp/u_spwbad.err)" 1
check sudo_pwbad_kept "$(head -n 1 /tmp/u_spwbad.out | wc -c)" 0

# sudo rule added to /etc/sudoers, then removed again.
cat > /tmp/u_sudoers_base <<'EOS'
root ALL=(ALL) NOPASSWD: ALL
user ALL=(root) NOPASSWD: /bin/id, /bin/useradd, /bin/userdel, /bin/passwd, /bin/groupadd, /bin/groupdel, /bin/usermod, /bin/chown, /bin/chgrp, /bin/crontab, /bin/crond, /bin/atd, /bin/login, /bin/getty, /bin/tee, /bin/grep
user ALL=(alice) NOPASSWD: /bin/id
alice ALL=(root) /bin/id
EOS
printf 'allowed\n' > /tmp/u_allow
chmod 644 /tmp/u_allow
cp /tmp/u_sudoers_base /tmp/u_sudoers_test
echo 'alice ALL=(ALL) NOPASSWD: /bin/cat' >> /tmp/u_sudoers_test
sudo tee /etc/sudoers < /tmp/u_sudoers_test > /dev/null
check sudo_rule_added "$(echo secret | su alice -c 'sudo cat /tmp/u_allow')" allowed
sudo tee /etc/sudoers < /tmp/u_sudoers_base > /dev/null
echo secret | su alice -c 'sudo cat /tmp/u_allow' > /tmp/u_rule.out 2> /tmp/u_rule.err
check sudo_rule_removed_rc "$?" 1
check sudo_rule_removed_msg "$(grep -c 'not allowed' /tmp/u_rule.err)" 1

# %group rule in /etc/sudoers.
sudo groupadd staff
check groupadd_out "$(grep -c '^staff:x:' /etc/group)" 1
sudo usermod -aG staff alice
check usermod_alice_staff "$(groups alice | grep -c staff)" 1
cp /tmp/u_sudoers_base /tmp/u_sudoers_test
echo '%staff ALL=(ALL) NOPASSWD: /bin/cat' >> /tmp/u_sudoers_test
sudo tee /etc/sudoers < /tmp/u_sudoers_test > /dev/null
check sudo_group_added "$(echo secret | su alice -c 'sudo cat /tmp/u_allow')" allowed
sudo tee /etc/sudoers < /tmp/u_sudoers_base > /dev/null
echo secret | su alice -c 'sudo cat /tmp/u_allow' > /tmp/u_grule.out 2> /tmp/u_grule.err
check sudo_group_removed_rc "$?" 1

touch /tmp/u2f
chmod 600 /tmp/u2f
stat /tmp/u2f > /tmp/u_stat2.out
check chmod_600 "$(grep -c 'Mode: 0600' /tmp/u_stat2.out)" 1
chmod 755 /tmp/u2f
stat /tmp/u2f > /tmp/u_stat3.out
check chmod_755 "$(grep -c 'Mode: 0755' /tmp/u_stat3.out)" 1
touch /tmp/u_sym
chmod 660 /tmp/u_sym
chmod u+x /tmp/u_sym
chmod g-w /tmp/u_sym
chmod o=r /tmp/u_sym
stat /tmp/u_sym > /tmp/u_sym.out
check chmod_symbolic "$(grep -c 'Mode: 0744' /tmp/u_sym.out)" 1
sudo chown alice /tmp/u2f
check chown_rc "$?" 0
stat /tmp/u2f > /tmp/u_stat.out
check chown_uid "$(grep -c 'Uid: 1001' /tmp/u_stat.out)" 1
chmod 600 /tmp/u2f 2>/dev/null
stat /tmp/u2f > /tmp/u_deny_stat.out
check chmod_not_owner "$(grep -c 'Mode: 0755' /tmp/u_deny_stat.out)" 1
sudo chown alice:staff /tmp/u2f
check chown_user_group_rc "$?" 0
check chown_gid "$(stat /tmp/u2f | grep -c 'Gid: 1002')" 1
echo secret | su alice -c 'chown alice:staff /tmp/u2f' > /tmp/u_chown.out 2> /tmp/u_chown.err
check chown_nonroot_rc "$?" 1

printf 'root-owned\n' > /tmp/u_perm
chmod 644 /tmp/u_perm
echo secret | su alice -c 'echo hacked >> /tmp/u_perm' > /tmp/u_perm.out 2> /tmp/u_perm.err
check perm_denied_rc "$?" 1
check perm_denied_content "$(cat /tmp/u_perm)" root-owned
check perm_denied_msg "$(grep -c 'Permission denied' /tmp/u_perm.err)" 1
echo secret | su alice -c 'cat /tmp/u_perm' > /tmp/u_perm.out 2>/dev/null
check perm_read_ok "$(cat /tmp/u_perm.out)" root-owned

# /tmp is sticky 1777: alice cannot remove a file owned by the session user.
check tmp_sticky_mode "$(stat /tmp | grep -c 'Mode: 01777')" 1
printf 'mine\n' > /tmp/stickyf
chmod 644 /tmp/stickyf
echo secret | su alice -c 'rm /tmp/stickyf' > /tmp/u_sticky.out 2> /tmp/u_sticky.err
check sticky_rm_rc "$?" 1
check sticky_rm_kept "$(test -f /tmp/stickyf && echo yes || echo no)" yes
echo secret | su alice -c 'touch /tmp/alice_sticky && rm /tmp/alice_sticky' > /dev/null 2>&1
check sticky_own_rm "$?" 0

# umask applies to new files and directories.
(umask 077; echo x > /tmp/umaskf; mkdir /tmp/umaskd)
check umask_file_mode "$(stat /tmp/umaskf | grep -c 'Mode: 0600')" 1
check umask_dir_mode "$(stat /tmp/umaskd | grep -c 'Mode: 0700')" 1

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
check etc_passwd_entry "$(grep -c '^alice:' /etc/passwd)" 1
if [ -f /var/lib/users/passwd ]; then r=yes; else r=no; fi
check no_overlay_passwd "$r" no

# groupadd / usermod -aG / groups / groupdel and useradd -G -s -m.
sudo groupadd dev > /tmp/u_ga.out
check groupadd_dev_rc "$?" 0
check groupadd_dev_etc "$(grep -c '^dev:x:' /etc/group)" 1
sudo useradd -m -s /bin/sh -G staff,dev carol > /tmp/u_carol_add.out 2>/tmp/u_carol_add.err
check carol_add_rc "$?" 0
check carol_passwd_fields "$(getent passwd carol | cut -d: -f1,6,7)" "carol:/home/carol:/bin/sh"
check carol_home_dir "$(test -d /home/carol && echo yes || echo no)" yes
check carol_home_owner "$(stat /home/carol | grep -c 'Uid: 1002')" 1
check carol_groups "$(groups carol | grep -c staff)" 1
check carol_in_dev "$(groups carol | grep -c dev)" 1
sudo usermod -aG dev alice > /tmp/u_um.out
check usermod_rc "$?" 0
check usermod_alice_dev "$(groups alice | grep -c dev)" 1
sudo groupdel dev > /tmp/u_gd.out
check groupdel_rc "$?" 0
check groupdel_dev_gone "$(grep -c '^dev:' /etc/group)" 0
check groupdel_member_gone "$(groups alice | grep -c dev)" 0
sudo groupdel carol > /tmp/u_gd_bad.out 2> /tmp/u_gd_bad.err
check groupdel_primary_rc "$?" 1
sudo userdel -r carol > /tmp/u_carol_del.out
check carol_del_rc "$?" 0
check carol_home_gone "$(test -d /home/carol && echo yes || echo no)" no
check carol_group_gone "$(grep -c '^carol:' /etc/group)" 0
sudo groupdel staff > /tmp/u_gd_staff.out
check groupdel_staff_rc "$?" 0
check staff_gone "$(grep -c '^staff:' /etc/group)" 0

# ---- 0.1.830 : login /etc/shadow, getty session, env and logout -------------
echo wrong | sudo login alice -c 'id -un' > /tmp/u_loginbad.out 2> /tmp/u_loginbad.err
check login_bad_rc "$?" 1
check login_bad_msg "$(grep -c 'Login incorrect' /tmp/u_loginbad.err)" 1
echo secret | sudo login alice -c 'echo "$USER:$HOME:$SHELL"' > /tmp/u_loginok.out 2> /tmp/u_loginok.err
check login_ok_rc "$?" 0
check login_ok_env "$(cat /tmp/u_loginok.out)" "alice:/home/alice:/bin/sh"
sudo getty -f root -c 'echo "$USER:$HOME:$SHELL"' > /tmp/u_getty.out 2> /tmp/u_getty.err
check getty_rc "$?" 0
check getty_env "$(cat /tmp/u_getty.out)" "root:/root:/bin/sh"
sudo getty -f root -c 'logout' > /tmp/u_logout.out 2> /tmp/u_logout.err
check logout_rc "$?" 0
sudo getty nobody > /tmp/u_gettybad.out 2> /tmp/u_gettybad.err
check getty_unknown_rc "$?" 1
check getty_unknown_msg "$(grep -c 'unknown user' /tmp/u_gettybad.err)" 1

# Clean the scratch output files so the 64 tmpfs slots stay free on reboot;
# alice, her home and /tmp/u2f stay for the persistence check.
/bin/rm -f /tmp/u_add.out /tmp/u_pw.out /tmp/u_pw.err /tmp/u_pw2.out /tmp/u_pw2.err
/bin/rm -f /tmp/u_badsu.out /tmp/u_badsu.err /tmp/u_deny.out /tmp/u_deny.err
/bin/rm -f /tmp/u_deny_stat.out /tmp/u_lock.out /tmp/u_lock.err /tmp/u_locksu.out /tmp/u_locksu.err
/bin/rm -f /tmp/u_perm /tmp/u_perm.out /tmp/u_perm.err /tmp/u_stat.out /tmp/u_stat2.out /tmp/u_stat3.out
/bin/rm -f /tmp/u_bob_add.out /tmp/u_bob_add.err /tmp/u_bob_del.out /tmp/u_sticky.out /tmp/u_sticky.err /tmp/stickyf
/bin/rm -f /tmp/umaskf /tmp/u_spw.out /tmp/u_spw.err /tmp/u_spwbad.out /tmp/u_spwbad.err
/bin/rm -f /tmp/u_loginbad.out /tmp/u_loginbad.err /tmp/u_loginok.out /tmp/u_loginok.err
/bin/rm -f /tmp/u_allow /tmp/u_rule.out /tmp/u_rule.err /tmp/u_grule.out /tmp/u_grule.err
/bin/rm -f /tmp/u_sudoers_base /tmp/u_sudoers_test /tmp/u_sym /tmp/u_sym.out /tmp/u_chown.out /tmp/u_chown.err
/bin/rm -f /tmp/u_ga.out /tmp/u_carol_add.out /tmp/u_carol_add.err /tmp/u_um.out /tmp/u_gd.out
/bin/rm -f /tmp/u_gd_bad.out /tmp/u_gd_bad.err /tmp/u_carol_del.out /tmp/u_gd_staff.out
/bin/rm -f /tmp/u_getty.out /tmp/u_getty.err /tmp/u_logout.out /tmp/u_logout.err /tmp/u_gettybad.out /tmp/u_gettybad.err
/bin/rmdir /tmp/umaskd 2>/dev/null
/bin/sync
# Keep alice and her password for the persistence check in unixusers_persist.
if [ $bad = 0 ]; then
    echo "unixusers: ALL OK ($ok checks)"
else
    echo "unixusers: $bad FAILURES"
fi
