#!/bin/sh
# WindClone Unix base commands self-test (0.1.676), started by qemu-desktop.py
# scenario unixbasecmd. Checks the base tools that were missing or stubbed.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixbasecmd: $name ok"
        ok=$((ok + 1))
    else
        echo "unixbasecmd: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /tmp/bc

check uname "$(uname -s)" Linux
check whoami "$(whoami | tail -n 1)" user
check id_un "$(id -un)" user
check id_uid "$(id -u)" 1000
check groups "$(groups | cut -d' ' -f1)" user
check getent_passwd "$(getent passwd user | cut -d: -f1)" user
check getent_uid "$(getent passwd 1000 | cut -d: -f3)" 1000
check getent_group "$(getent group user | cut -d: -f3)" 1000

check basename "$(basename /a/b/c.txt)" c.txt
check dirname "$(dirname /a/b/c.txt)" /a/b
check seq "$(seq 1 3 | tr '\n' ',')" "1,2,3,"
check printf "$(printf 'hi-%s\n' wc)" hi-wc
check yes_head "$(yes | head -n 3 | wc -l)" 3
check true_false "$(true; false; echo $?)" 1
check test_file "$(test -f /etc/passwd && echo yes)" yes
check bracket_lt "$([ 3 -lt 5 ] && echo yes)" yes

printf 'a\na\nb\n' > /tmp/bc/dup.txt
check uniq "$(uniq /tmp/bc/dup.txt | tr '\n' ',')" "a,b,"
check sort "$(sort -r /tmp/bc/dup.txt | head -n 1)" b
printf '1\n2\n' > /tmp/bc/nums.txt
printf 'x\ny\n' > /tmp/bc/lets.txt
paste /tmp/bc/nums.txt /tmp/bc/lets.txt > /tmp/bc/paste.out
check paste "$(tr '\t' ':' < /tmp/bc/paste.out | head -n 1)" "1:x"

printf 'aa\nbb\n' > /tmp/bc/sp.txt
dd if=/tmp/bc/sp.txt of=/tmp/bc/dd.out bs=1 count=2 2>/dev/null
check dd "$(cat /tmp/bc/dd.out)" aa
printf 'one\n' > /tmp/bc/d1
printf 'two\n' > /tmp/bc/d2
diff /tmp/bc/d1 /tmp/bc/d2 >/dev/null 2>&1
check diff "$?" 1
check timeout "$(timeout 2 true; echo $?)" 0
printf 'a b\n' | xargs echo > /tmp/bc/xargs.out
check xargs "$(cat /tmp/bc/xargs.out)" "a b"

: > /tmp/bc/empty
check md5sum "$(md5sum /tmp/bc/empty | cut -d' ' -f1)" d41d8cd98f00b204e9800998ecf8427e
check sha1sum "$(sha1sum /tmp/bc/empty | cut -d' ' -f1)" da39a3ee5e6b4b0d3255bfef95601890afd80709
check sha256sum "$(sha256sum /tmp/bc/empty | cut -d' ' -f1)" e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855

cal > /tmp/bc/cal.out 2>/dev/null
if [ -s /tmp/bc/cal.out ]; then r=yes; else r=no; fi
check cal "$r" yes
nohup true >/dev/null 2>&1
check nohup "$?" 0
check file "$(file /etc/passwd | cut -d: -f1)" /etc/passwd
check nproc "$(nproc | grep -c '^[0-9]')" 1
check hostname "$(hostname | cut -c1-9 | tr 'A-Z' 'a-z')" windclone
check df "$(df / | wc -l)" 2
du -s /etc > /tmp/bc/du.out 2>/dev/null
if [ -s /tmp/bc/du.out ]; then r=yes; else r=no; fi
check du "$r" yes

echo tar-content > /tmp/bc/t.txt
tar -cf /tmp/bc/t.tar -C /tmp/bc t.txt
check tar_list "$(tar -tf /tmp/bc/t.tar)" t.txt
gzip -c /tmp/bc/t.txt > /tmp/bc/t.gz
check gunzip "$(gunzip -c /tmp/bc/t.gz)" tar-content

check expr "$(expr '2+3')" "expr: 2+3 = 5"
check which "$(which ls)" /bin/ls
sync
check sync "$?" 0
mkdir -p /tmp/bc/sub
old=$PWD
cd /tmp/bc/sub
check pwd "$(pwd)" /tmp/bc/sub
cd "$old"

if [ $bad = 0 ]; then
    echo "unixbasecmd: ALL OK ($ok checks)"
else
    echo "unixbasecmd: $bad FAILURES"
fi
