#!/bin/sh
# WindClone unixcu2 (0.1.800): coreutils requested for the usable Unix base.
# Covers sed (-n, -e, -i, s///), sort (-k/-n/-r/-u), cut (-d/-f), tr, xargs
# (-n/-I/-0), tee -a, diff -u, stat, du, df, chmod, chown, ln -s, date +format.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixcu2: $name ok"
        ok=$((ok + 1))
    else
        echo "unixcu2: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
mkdir -p /tmp/cu2

# ---- sed ---------------------------------------------------------------
printf 'one two\nthree four\n' > /tmp/cu2/sed.in
sed 's/o/0/g' /tmp/cu2/sed.in > /tmp/cu2/sed.out
check sed_subst "$(sed -n '1p' /tmp/cu2/sed.out)" "0ne tw0"
check sed_line2 "$(sed -n '2p' /tmp/cu2/sed.out)" "three f0ur"
sed -n '2p' /tmp/cu2/sed.in > /tmp/cu2/sed.p
check sed_n "$(cat /tmp/cu2/sed.p)" "three four"
sed -n -e '1s/one/ONE/p' -e '2s/three/THREE/p' /tmp/cu2/sed.in > /tmp/cu2/sed.e
check sed_e "$(tr '\n' ',' < /tmp/cu2/sed.e)" "ONE two,THREE four,"
cp /tmp/cu2/sed.in /tmp/cu2/sed.i
sed -i 's/one/uno/' /tmp/cu2/sed.i
check sed_i "$(sed -n '1p' /tmp/cu2/sed.i)" "uno two"

# ---- sort --------------------------------------------------------------
printf 'b 2\na 10\nc 1\na 10\n' > /tmp/cu2/sort.in
sort -k 2 -n /tmp/cu2/sort.in > /tmp/cu2/sort.n
check sort_k "$(head -n 1 /tmp/cu2/sort.n)" "c 1"
check sort_n "$(tr '\n' ',' < /tmp/cu2/sort.n)" "c 1,b 2,a 10,a 10,"
sort -k2 -n -r /tmp/cu2/sort.in > /tmp/cu2/sort.r
check sort_r "$(head -n 1 /tmp/cu2/sort.r)" "a 10"
check sort_r_last "$(tail -n 1 /tmp/cu2/sort.r)" "c 1"
sort -u /tmp/cu2/sort.in > /tmp/cu2/sort.u
check sort_u "$(wc -l < /tmp/cu2/sort.u)" "3"
printf 'a 2 x\nb 10 y\na 2 z\n' > /tmp/cu2/sort.key
sort -k2,2 -n -u /tmp/cu2/sort.key > /tmp/cu2/sort.ku
check sort_ku_lines "$(wc -l < /tmp/cu2/sort.ku)" "2"
check sort_ku_first "$(head -n 1 /tmp/cu2/sort.ku)" "a 2 x"

# ---- cut / tr ----------------------------------------------------------
printf 'a:b:c\nd:e:f\n' > /tmp/cu2/col.in
cut -d: -f2 /tmp/cu2/col.in > /tmp/cu2/cut2.out
check cut_f2 "$(tr '\n' ',' < /tmp/cu2/cut2.out)" "b,e,"
cut -d ':' -f1,3 /tmp/cu2/col.in > /tmp/cu2/cut13.out
check cut_f13 "$(tr '\n' ',' < /tmp/cu2/cut13.out)" "a:c,d:f,"
printf 'hello\n' > /tmp/cu2/tr.in
tr 'a-z' 'A-Z' < /tmp/cu2/tr.in > /tmp/cu2/tr.out
check tr_upper "$(cat /tmp/cu2/tr.out)" "HELLO"
printf 'a1b2c3\n' > /tmp/cu2/tr2.in
tr -d '0-9' < /tmp/cu2/tr2.in > /tmp/cu2/tr2.out
check tr_del "$(cat /tmp/cu2/tr2.out)" "abc"
printf 'aabbcc\n' > /tmp/cu2/tr3.in
tr -s 'a' < /tmp/cu2/tr3.in > /tmp/cu2/tr3.out
check tr_squeeze "$(cat /tmp/cu2/tr3.out)" "abbcc"

# ---- xargs -------------------------------------------------------------
printf 'a b c d\n' > /tmp/cu2/x.in
xargs -n 2 echo pre < /tmp/cu2/x.in > /tmp/cu2/x.out
check xargs_n_lines "$(wc -l < /tmp/cu2/x.out)" "2"
check xargs_n_1 "$(head -n 1 /tmp/cu2/x.out)" "pre a b"
check xargs_n_2 "$(tail -n 1 /tmp/cu2/x.out)" "pre c d"
printf 'one two\nthree\n' > /tmp/cu2/xi.in
xargs -I {} echo "item={} end={}" < /tmp/cu2/xi.in > /tmp/cu2/xi.out
check xargs_I_lines "$(wc -l < /tmp/cu2/xi.out)" "2"
check xargs_I_1 "$(head -n 1 /tmp/cu2/xi.out)" "item=one two end=one two"
check xargs_I_2 "$(tail -n 1 /tmp/cu2/xi.out)" "item=three end=three"
/bin/printf 'a b\0c\0' > /tmp/cu2/x0.in
xargs -0 -n 1 echo pre < /tmp/cu2/x0.in > /tmp/cu2/x0.out
check xargs_0_lines "$(wc -l < /tmp/cu2/x0.out)" "2"
check xargs_0_1 "$(head -n 1 /tmp/cu2/x0.out)" "pre a b"
check xargs_0_2 "$(tail -n 1 /tmp/cu2/x0.out)" "pre c"

# ---- tee -a ------------------------------------------------------------
printf 'one\n' | tee /tmp/cu2/tee.out > /dev/null
printf 'two\n' | tee -a /tmp/cu2/tee.out > /dev/null
check tee_a "$(tr '\n' ',' < /tmp/cu2/tee.out)" "one,two,"

# ---- diff -u -----------------------------------------------------------
printf 'a\nb\nc\n' > /tmp/cu2/d1
printf 'a\nB\nc\n' > /tmp/cu2/d2
diff -u /tmp/cu2/d1 /tmp/cu2/d2 > /tmp/cu2/du.out
arc=$?
check diff_u_rc "$arc" "1"
check diff_u_minus "$(grep -c '^--- ' /tmp/cu2/du.out)" "1"
check diff_u_plus "$(grep -c '^+++ ' /tmp/cu2/du.out)" "1"
check diff_u_hunk "$(grep -c '^@@ -1,3 +1,3 @@' /tmp/cu2/du.out)" "1"
check diff_u_del "$(grep -c '^-b$' /tmp/cu2/du.out)" "1"
check diff_u_add "$(grep -c '^+B$' /tmp/cu2/du.out)" "1"
check diff_u_ctx "$(grep -c '^ c$' /tmp/cu2/du.out)" "1"
diff -u /tmp/cu2/d1 /tmp/cu2/d1 > /tmp/cu2/du.same
check diff_u_same_rc "$?" "0"
check diff_u_same_lines "$(wc -l < /tmp/cu2/du.same)" "0"

# ---- stat / chmod / chown / ln ----------------------------------------
printf 'abcdef' > /tmp/cu2/f
check stat_size "$(stat -c '%s' /tmp/cu2/f)" "6"
check stat_fmt "$(stat -c '%n|%s|%F' /tmp/cu2/f)" "/tmp/cu2/f|6|regular file"
chmod 640 /tmp/cu2/f
check chmod_oct "$(stat -c '%a' /tmp/cu2/f)" "640"
chmod u+x /tmp/cu2/f
check chmod_sym "$(stat -c '%a' /tmp/cu2/f)" "740"
printf 'x' > /tmp/cu2/own
sudo chown 1234:5678 /tmp/cu2/own
check chown_rc "$?" "0"
check chown_ids "$(stat -c '%u:%g' /tmp/cu2/own)" "1234:5678"
chown nosuchuser /tmp/cu2/own > /dev/null 2>&1
check chown_bad_rc "$?" "2"
printf 'target-data\n' > /tmp/cu2/lt
ln -s /tmp/cu2/lt /tmp/cu2/sym
check ln_s_target "$(readlink /tmp/cu2/sym)" "/tmp/cu2/lt"
check ln_s_read "$(cat /tmp/cu2/sym)" "target-data"
check ln_s_type "$(stat -c '%F' /tmp/cu2/sym)" "symbolic link"

# ---- du / df -----------------------------------------------------------
dd if=/dev/zero of=/tmp/cu2/blob bs=1000 count=2 2>/dev/null
check du_blocks "$(du -s /tmp/cu2/blob | cut -f1)" "2"
check df_row "$(df /tmp | grep -c '^tmpfs')" "1"
check df_h "$(df -h /tmp | grep -c '^tmpfs')" "1"
df /tmp/cu2/missing > /dev/null 2>&1
check df_missing_rc "$?" "1"

# ---- date +format ------------------------------------------------------
Y=$(date +%Y)
case "$Y" in
    [0-9][0-9][0-9][0-9]) r=ok ;;
    *) r=bad ;;
esac
check date_year "$r" "ok"
D=$(date +%Y-%m-%d)
case "$D" in
    "$Y-"[0-9][0-9]-[0-9][0-9]) r=ok ;;
    *) r=bad ;;
esac
check date_fmt "$r" "ok"
T=$(date +%H:%M:%S)
case "$T" in
    [0-9][0-9]:[0-9][0-9]:[0-9][0-9]) r=ok ;;
    *) r=bad ;;
esac
check date_time "$r" "ok"
E=$(date +%s)
case "$E" in
    [0-9]*) r=ok ;;
    *) r=bad ;;
esac
check date_epoch "$r" "ok"
check date_text "$(date +%Z)" "UTC"

if [ $bad = 0 ]; then
    echo "unixcu2: ALL OK ($ok checks)"
else
    echo "unixcu2: $bad FAILURES ($ok checks ok)"
    exit 1
fi
