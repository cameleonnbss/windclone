#!/bin/sh
# WindClone serveurs reseau self-test (0.1.910).
# Run from the desktop terminal: sh /tmp/unixnet.sh
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixnet: $name ok"
        ok=$((ok + 1))
    else
        echo "unixnet: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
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
wait_port() {
    n=0
    while [ $n -lt "$2" ]; do
        ss > /tmp/unixnet_ss_wait.out 2>/dev/null
        if grep -q ":$1 .*LISTEN" /tmp/unixnet_ss_wait.out; then return 0; fi
        sleep 1
        n=$((n + 1))
    done
    return 1
}

# --- httpd : GET/HEAD 200, 404, 403 traversal, corps exact -----------------
rm -f /tmp/unixnet_http.out /tmp/unixnet_body /tmp/unixnet_miss /tmp/unixnet_tr
mkdir -p /www
if [ ! -f /www/hello.txt ]; then
    printf 'bonjour windclone\nligne deux\n' > /www/hello.txt
fi
httpd -p 39080 -r /www > /tmp/unixnet_httpd.log 2>&1 &
httpd_pid=$!
wait_port 39080 10
check httpd_listen "$?" 0

nettest http 127.0.0.1 39080 /hello.txt /tmp/unixnet_body > /tmp/unixnet_http.out 2>&1
check http_get_rc "$?" 0
check http_get_code "$(count_in 'code=200' /tmp/unixnet_http.out)" 1
check http_get_type "$(count_in 'type=text/plain' /tmp/unixnet_http.out)" 1
if cmp -s /tmp/unixnet_body /www/hello.txt; then cb=yes; else cb=no; fi
check http_get_body_bytes "$cb" yes

nettest head 127.0.0.1 39080 /hello.txt > /tmp/unixnet_head.out 2>&1
check http_head_code "$(count_in 'code=200' /tmp/unixnet_head.out)" 1
check http_head_no_body "$(count_in 'bytes=0' /tmp/unixnet_head.out)" 1
check http_head_length "$(count_in 'length=29' /tmp/unixnet_head.out)" 1

nettest http 127.0.0.1 39080 /absent.txt /tmp/unixnet_miss > /tmp/unixnet_404.out 2>&1
check http_404_code "$(count_in 'code=404' /tmp/unixnet_404.out)" 1

nettest http 127.0.0.1 39080 /../etc/passwd /tmp/unixnet_tr > /tmp/unixnet_403.out 2>&1
check http_403_code "$(count_in 'code=403' /tmp/unixnet_403.out)" 1
if grep -q 'root:x:0:0' /tmp/unixnet_tr; then leak=yes; else leak=no; fi
check http_403_no_leak "$leak" no

# --- inetd : deux ports, socket transmis a httpd --inetd sur stdin/stdout --
cat > /etc/inetd.conf <<'EOS'
39081 tcp nowait root /bin/httpd --inetd --root /www
39082 stream nowait root /bin/httpd --inetd --root /www
EOS
inetd > /tmp/unixnet_inetd.log 2>&1 &
inetd_pid=$!
wait_port 39081 10
check inetd_listen_1 "$?" 0
wait_port 39082 10
check inetd_listen_2 "$?" 0
nettest http 127.0.0.1 39081 /hello.txt /tmp/unixnet_i1 > /tmp/unixnet_i1.out 2>&1
check inetd_http_1_code "$(count_in 'code=200' /tmp/unixnet_i1.out)" 1
if cmp -s /tmp/unixnet_i1 /www/hello.txt; then ib=yes; else ib=no; fi
check inetd_http_1_body "$ib" yes
nettest http 127.0.0.1 39082 /hello.txt /tmp/unixnet_i2 > /tmp/unixnet_i2.out 2>&1
check inetd_http_2_code "$(count_in 'code=200' /tmp/unixnet_i2.out)" 1

# --- telnetd : login /etc/shadow puis shell sur la connexion ----------------
if ! getent passwd bob > /dev/null 2>&1; then
    useradd -m bob > /tmp/unixnet_useradd.out 2>&1
fi
printf 'secret\nsecret\n' | passwd bob > /tmp/unixnet_pw.out 2>&1
check passwd_bob_rc "$?" 0

telnetd -p 39023 > /tmp/unixnet_telnetd.log 2>&1 &
telnetd_pid=$!
wait_port 39023 10
check telnetd_listen "$?" 0

ss > /tmp/unixnet_ss_before.out 2>&1
check ss_before_listen "$(count_in ':39023 .*LISTEN' /tmp/unixnet_ss_before.out)" 1

# garder une vraie connexion ouverte pour observer l'etat etabli
nettest hold 127.0.0.1 39023 3 > /tmp/unixnet_hold.out 2>&1 &
hold_pid=$!
sleep 1
ss > /tmp/unixnet_ss_during.out 2>&1
check ss_during_established "$(count_in ':39023 .*ESTABLISHED' /tmp/unixnet_ss_during.out)" 1
netstat > /tmp/unixnet_ns_during.out 2>&1
check netstat_during_established "$(count_in ':39023 .*ESTABLISHED' /tmp/unixnet_ns_during.out)" 1
wait $hold_pid
sleep 1
ss > /tmp/unixnet_ss_after.out 2>&1
check ss_after_listen "$(count_in ':39023 .*LISTEN' /tmp/unixnet_ss_after.out)" 1
check ss_after_no_established "$(count_in ':39023 .*ESTABLISHED' /tmp/unixnet_ss_after.out)" 0

# mauvais mot de passe refuse
nettest telnet 127.0.0.1 39023 bob wrong 'echo nope' > /tmp/unixnet_bad.out 2>&1
check telnet_bad_rc "$?" 1
check telnet_bad_msg "$(count_in 'Login incorrect' /tmp/unixnet_bad.out)" 1

# bon mot de passe : shell reel sur le socket
nettest telnet 127.0.0.1 39023 bob secret 'echo windclone-telnet-ok; exit' > /tmp/unixnet_tel.out 2>&1
check telnet_good_rc "$?" 0
check telnet_login_prompt "$(count_in 'login:' /tmp/unixnet_tel.out)" 1
check telnet_password_prompt "$(count_in 'Password:' /tmp/unixnet_tel.out)" 1
check telnet_shell_output "$(count_in 'windclone-telnet-ok' /tmp/unixnet_tel.out)" 1

kill $httpd_pid $inetd_pid $telnetd_pid 2>/dev/null
wait $httpd_pid 2>/dev/null
wait $inetd_pid 2>/dev/null
wait $telnetd_pid 2>/dev/null

if [ $bad = 0 ]; then
    echo "unixnet: ALL OK ($ok checks)"
else
    echo "unixnet: $bad FAILURES ($ok ok)"
fi
