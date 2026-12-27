#!/bin/sh
# WindClone coreutils self-test (0.1.596), started by qemu-desktop.py coreutils.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "coretest: $name ok"
        ok=$((ok + 1))
    else
        echo "coretest: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /tmp/cud/sub
printf 'a\nb\nc\nd\n' > /tmp/cud/lines
check head_n "$(head -n 2 /tmp/cud/lines | tr '\n' ',')" "a,b,"
check head_c "$(head -c 3 /tmp/cud/lines | tr '\n' ',')" "a,b"
check tail_n "$(tail -n 2 /tmp/cud/lines | tr '\n' ',')" "c,d,"
check tail_c "$(tail -c 4 /tmp/cud/lines | tr '\n' ',')" "c,d,"
printf 'x' > /tmp/cud/b.txt
printf 'yy' > /tmp/cud/a.txt
printf 'z' > /tmp/cud/sub/c.log
check ls_sorted "$(ls -1 /tmp/cud | tr '\n' ',')" "a.txt,b.txt,lines,sub,"
check ls_rev "$(ls -1 -r /tmp/cud | tr '\n' ',')" "sub,lines,b.txt,a.txt,"
printf '10 ten\n2 two\n1 one\n' > /tmp/cud/nums
check sort_n "$(sort -n /tmp/cud/nums | head -n 1)" "1 one"
check sort_r "$(sort -r -n /tmp/cud/nums | head -n 1)" "10 ten"
check sort_k "$(sort -k 2 /tmp/cud/nums | head -n 1)" "10 ten"
chmod 644 /tmp/cud/a.txt
check chmod_octal "$(ls -l /tmp/cud/a.txt | cut -c1-10)" "-rw-r--r--"
chmod u+x /tmp/cud/a.txt
check chmod_symbolic "$(ls -l /tmp/cud/a.txt | cut -c1-10)" "-rwxr--r--"
check find_name "$(find /tmp/cud -name '*.txt' -type f | tr '\n' ',')" "/tmp/cud/a.txt,/tmp/cud/b.txt,"
check find_type "$(find /tmp/cud -type d | tr '\n' ',')" "/tmp/cud,/tmp/cud/sub,"
printf 'abc' > /tmp/cud/abc
check md5sum "$(md5sum /tmp/cud/abc | cut -d' ' -f1)" "900150983cd24fb0d6963f7d28e17f72"
check sha256sum "$(sha256sum /tmp/cud/abc | cut -d' ' -f1)" "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
case "$(date +%Y-%m-%d)" in
    ????-??-??) r=ok;;
    *) r=bad;;
esac
check date_format "$r" ok
if [ $bad = 0 ]; then
    echo "coretest: ALL OK ($ok checks)"
else
    echo "coretest: $bad FAILURES"
fi
