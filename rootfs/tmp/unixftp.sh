#!/bin/sh
# WindClone FTP self-test (0.1.912).  Run: sh /tmp/unixftp.sh
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixftp: $name ok"
        ok=$((ok + 1))
    else
        echo "unixftp: $name FAIL got=[$got] want=[$want]"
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
        ss > /tmp/unixftp_ss_wait.out 2>/dev/null
        if grep -q ":$1 .*LISTEN" /tmp/unixftp_ss_wait.out; then return 0; fi
        sleep 1
        n=$((n + 1))
    done
    return 1
}

# --- preparation ------------------------------------------------------------
rm -rf /tmp/ftproot /tmp/unixftp_*.out /tmp/unixftp_*dl* /tmp/unixftp_anon.txt
mkdir -p /tmp/ftproot/sub /tmp/ftproot/upload /tmp/ftproot/readonly
printf 'bonjour ftp windclone\nligne deux\n' > /tmp/ftproot/hello.txt
printf 'read only\n' > /tmp/ftproot/readonly/secret.txt
printf 'upload depuis une seconde session\n' > /tmp/unixftp_src.bin
chmod 0777 /tmp/ftproot /tmp/ftproot/sub /tmp/ftproot/upload
chmod 0555 /tmp/ftproot/readonly
chmod 0644 /tmp/ftproot/hello.txt /tmp/ftproot/readonly/secret.txt

if ! getent passwd bob > /dev/null 2>&1; then
    useradd -m bob > /tmp/unixftp_useradd.out 2>&1
fi
printf 'secret\nsecret\n' | passwd bob > /tmp/unixftp_pw.out 2>&1
check passwd_bob_rc "$?" 0
printf '# anonyme refuse\n' > /etc/ftpusers

ftpd -p 39021 -r /tmp/ftproot > /tmp/unixftp_ftpd.log 2>&1 &
ftpd_pid=$!
wait_port 39021 10
check ftpd_listen "$?" 0

# --- connexion avec mot de passe, envoi puis relecture, SHA-256 --------------
ftp -u bob -w secret -P 39021 127.0.0.1 > /tmp/unixftp_auto.out 2>&1 <<'EOF'
put /tmp/unixftp_src.bin upload.bin
get upload.bin /tmp/unixftp_dl.bin
pwd
ls /
bye
EOF
check ftp_auto_rc "$?" 0
check ftp_auto_stor "$(count_in '226 Transfer complete' /tmp/unixftp_auto.out)" 2
h1=$(sha256sum /tmp/unixftp_src.bin | cut -d ' ' -f 1)
h2=$(sha256sum /tmp/unixftp_dl.bin | cut -d ' ' -f 1)
check ftp_sha256_upload "$h1" "$h2"

# open hote port sur stdin
ftp -u bob -w secret > /tmp/unixftp_open.out 2>&1 <<'EOF'
open 127.0.0.1 39021
pwd
ls /
bye
EOF
check ftp_open_rc "$?" 0
check ftp_open_pwd "$(count_in 'is the current directory' /tmp/unixftp_open.out)" 1
check ftp_open_ls_hello "$(count_in 'hello.txt' /tmp/unixftp_open.out)" 1

# --- fichier absent et traversee --------------------------------------------
ftp -u bob -w secret -P 39021 127.0.0.1 -c 'get absent.bin /tmp/unixftp_missing.bin; bye' > /tmp/unixftp_missing.out 2>&1
check ftp_missing_rc "$?" 1
check ftp_missing_550 "$(count_in '550' /tmp/unixftp_missing.out)" 1

ftp -u bob -w secret -P 39021 127.0.0.1 -c 'get ../etc/passwd /tmp/unixftp_leak.txt; bye' > /tmp/unixftp_trav.out 2>&1
check ftp_traversal_rc "$?" 1
check ftp_traversal_550 "$(count_in '550' /tmp/unixftp_trav.out)" 1
if [ -f /tmp/unixftp_leak.txt ]; then leak=$(grep -c 'root:x:0:0' /tmp/unixftp_leak.txt 2>/dev/null); else leak=0; fi
check ftp_traversal_no_leak "$leak" 0

ftp -u bob -w secret -P 39021 127.0.0.1 -c 'cd ../../etc; pwd; bye' > /tmp/unixftp_cdtrav.out 2>&1
check ftp_cdtrav_550 "$(count_in '550' /tmp/unixftp_cdtrav.out)" 1
check ftp_cdtrav_pwd_root "$(count_in '257 "/" is the current directory' /tmp/unixftp_cdtrav.out)" 1

# mauvais mot de passe refuse
ftp -u bob -w wrong -P 39021 127.0.0.1 -c 'ls /; bye' > /tmp/unixftp_bad.out 2>&1
check ftp_badpass_rc "$?" 1

# --- droits insuffisants : STOR dans readonly --------------------------------
ftp -u bob -w secret -P 39021 127.0.0.1 -c 'put /tmp/unixftp_src.bin readonly/nope.bin; bye' > /tmp/unixftp_ro.out 2>&1
check ftp_ro_stor_rc "$?" 1
check ftp_ro_stor_550 "$(count_in '550' /tmp/unixftp_ro.out)" 1
if [ -e /tmp/ftproot/readonly/nope.bin ]; then exists=yes; else exists=no; fi
check ftp_ro_no_file "$exists" no

# --- MKD / DELE / RMD -------------------------------------------------------
ftp -u bob -w secret -P 39021 127.0.0.1 -c 'mkdir newdir; cd newdir; put /tmp/unixftp_src.bin up.bin; delete up.bin; cd /; rmdir newdir; bye' > /tmp/unixftp_ops.out 2>&1
check ftp_ops_rc "$?" 0
check ftp_ops_mkd "$(count_in '257' /tmp/unixftp_ops.out)" 1
check ftp_ops_delete "$(count_in '250 Delete' /tmp/unixftp_ops.out)" 1
check ftp_ops_rmd "$(count_in '250 Remove directory' /tmp/unixftp_ops.out)" 1
if [ -e /tmp/ftproot/newdir ]; then gone=no; else gone=yes; fi
check ftp_ops_newdir_gone "$gone" yes

# --- transfert de 200 Kio ----------------------------------------------------
dd if=/dev/zero of=/tmp/unixftp_big.bin bs=1024 count=200 > /tmp/unixftp_dd.out 2>&1
ftp -u bob -w secret -P 39021 127.0.0.1 -c 'put /tmp/unixftp_big.bin big.bin; bye' > /tmp/unixftp_bigput.out 2>&1
check ftp_big_put_rc "$?" 0
ftp -u bob -w secret -P 39021 127.0.0.1 -c 'get big.bin /tmp/unixftp_big_dl.bin; bye' > /tmp/unixftp_bigget.out 2>&1
check ftp_big_get_rc "$?" 0
bsize=$(wc -c < /tmp/unixftp_big_dl.bin | tr -d ' ')
check ftp_big_size "$bsize" 204800
h3=$(sha256sum /tmp/unixftp_big.bin | cut -d ' ' -f 1)
h4=$(sha256sum /tmp/unixftp_big_dl.bin | cut -d ' ' -f 1)
check ftp_big_sha256 "$h3" "$h4"

# --- ss / netstat voient la connexion etablie pendant un transfert ----------
nettest hold 127.0.0.1 39021 3 > /tmp/unixftp_hold.out 2>&1 &
hold_pid=$!
sleep 1
ss > /tmp/unixftp_ss.out 2>&1
check ss_established "$(count_in ':39021 .*ESTABLISHED' /tmp/unixftp_ss.out)" 1
netstat > /tmp/unixftp_ns.out 2>&1
check netstat_established "$(count_in ':39021 .*ESTABLISHED' /tmp/unixftp_ns.out)" 1
wait $hold_pid
sleep 1
ss > /tmp/unixftp_ss_after.out 2>&1
check ss_after_no_established "$(count_in ':39021 .*ESTABLISHED' /tmp/unixftp_ss_after.out)" 0

# --- compte anonyme autorise par /etc/ftpusers -------------------------------
ftp -u anonymous -w x -P 39021 127.0.0.1 -c 'ls /; bye' > /tmp/unixftp_anondeny.out 2>&1
check ftp_anon_denied_rc "$?" 1
printf 'anonymous\n' > /etc/ftpusers
ftp -u anonymous -w guest@example.com -P 39021 127.0.0.1 get /hello.txt /tmp/unixftp_anon.txt > /tmp/unixftp_anon.out 2>&1
check ftp_anon_rc "$?" 0
if cmp -s /tmp/unixftp_anon.txt /tmp/ftproot/hello.txt; then ab=yes; else ab=no; fi
check ftp_anon_body "$ab" yes

kill $ftpd_pid 2>/dev/null
wait $ftpd_pid 2>/dev/null
printf '# anonyme refuse\n' > /etc/ftpusers

if [ $bad = 0 ]; then
    echo "unixftp: ALL OK ($ok checks)"
else
    echo "unixftp: $bad FAILURES ($ok ok)"
fi
