#!/bin/sh
# WindClone sed/grep/awk self-test (0.1.595), started by the QEMU scenario
# "texttools". Prints one marker per feature and a final ALL OK.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "texttest: $name ok"
        ok=$((ok + 1))
    else
        echo "texttest: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

printf 'foo bar\nFOO baz\nhello world 42\nlast line\n' > /tmp/tt1
printf 'one 1\ntwo 2\nthree 3\n' > /tmp/tt2
printf 'a:b:c\nd:e:f\n' > /tmp/tt3
mkdir -p /tmp/ttd/sub
printf 'needle here\n' > /tmp/ttd/a.txt
printf 'nothing\n' > /tmp/ttd/b.txt
printf 'needle deep\n' > /tmp/ttd/sub/c.txt

r=$(sed 's/foo/bar/' /tmp/tt1 | head -n 1)
check sed_sub "$r" "bar bar"

r=$(sed 's/o/0/g' /tmp/tt1 | head -n 1)
check sed_global "$r" "f00 bar"

r=$(sed -n '/FOO/p' /tmp/tt1)
check sed_n_p "$r" "FOO baz"

r=$(sed '/foo/d' /tmp/tt1 | head -n 1)
check sed_d "$r" "FOO baz"

printf 'a\nb\nc\nd\ne\n' > /tmp/tt4
r=$(sed -n '/b/,/d/p' /tmp/tt4 | tr '\n' ',')
check sed_range "$r" "b,c,d,"

r=$(sed 's/\(foo\) \(bar\)/\2:\1/' /tmp/tt1 | head -n 1)
check sed_backref "$r" "bar:foo"

printf 'x y\n' > /tmp/tt5
sed -i 's/x/X/' /tmp/tt5
check sed_inplace "$(cat /tmp/tt5 | tr -d '\n')" "X y"

r=$(grep -i '^foo' /tmp/tt1 | tr '\n' ',')
check grep_i "$r" "foo bar,FOO baz,"

r=$(grep -v '^foo' /tmp/tt1 | tr '\n' ',')
check grep_v "$r" "FOO baz,hello world 42,last line,"

r=$(grep -n 'hello' /tmp/tt1)
check grep_n "$r" "3:hello world 42"

r=$(grep -c 'foo' /tmp/tt1)
check grep_c "$r" "1"

r=$(grep -E '^foo|^FOO' /tmp/tt1 | tr '\n' ',')
check grep_alt "$r" "foo bar,FOO baz,"

r=$(grep 'line$' /tmp/tt1)
check grep_anchor "$r" "last line"

r=$(grep -F 'f.o' /tmp/tt1)
st=$?
check grep_F "$r/$st" "/1"

r=$(grep -l 'hello' /tmp/tt1)
check grep_l "$r" "/tmp/tt1"

r=$(grep -r 'needle' /tmp/ttd | tr '\n' ',')
check grep_r "$r" "/tmp/ttd/a.txt:needle here,/tmp/ttd/sub/c.txt:needle deep,"

r=$(grep -r -l 'needle' /tmp/ttd | tr '\n' ',')
check grep_rl "$r" "/tmp/ttd/a.txt,/tmp/ttd/sub/c.txt,"

r=$(awk '{ print NR ":" $1 }' /tmp/tt2 | tr '\n' ',')
check awk_fields "$r" "1:one,2:two,3:three,"

r=$(awk -F: '{ print $2 }' /tmp/tt3 | tr '\n' ',')
check awk_F "$r" "b,e,"

r=$(awk '{ s += $2 } END { print "sum=" s; print "total=" NR }' /tmp/tt2 | tr '\n' ',')
check awk_begin_end "$r" "sum=6,total=3,"

r=$(awk '/^two/ { print $1, $2 }' /tmp/tt2)
check awk_pattern "$r" "two 2"

r=$(awk 'BEGIN { printf "%s %d\n", "alpha", 3 }')
check awk_printf "$r" "alpha 3"

printf 'start\nmid\nend\nafter\n' > /tmp/tt6
r=$(awk '/start/,/end/ { print }' /tmp/tt6 | tr '\n' ',')
check awk_range "$r" "start,mid,end,"

r=$(awk -v x=5 'BEGIN { y = x + 2; print "x=" x, "y=" y }')
check awk_vars "$r" "x=5 y=7"

# 0.1.720s additions: sed nth/-i.bak, awk functions/FS regex, less, vi
printf 'foo foo foo\n' > /tmp/tts2
r=$(sed 's/foo/X/2' /tmp/tts2)
check sed_nth "$r" "foo X foo"

cp /tmp/tt4 /tmp/tts3
sed -i.bak 's/^b$/B/' /tmp/tts3
check sed_inplace_bak "$(cat /tmp/tts3 | tr '\n' ',')" "a,B,c,d,e,"
check sed_inplace_bakfile "$(cat /tmp/tts3.bak | tr '\n' ',')" "a,b,c,d,e,"

r=$(awk 'function sq(n) { return n * n } BEGIN { print sq(7) }')
check awk_function "$r" "49"

printf 'a::b::c\n' > /tmp/tta2
r=$(awk -F'::' '{ print NF, $2 }' /tmp/tta2)
check awk_fs_regex "$r" "3 b"

printf 'one\ntwo\nthree\n' > /tmp/ttl
printf 'q' | env COLUMNS=30 LINES=6 less /tmp/ttl > /tmp/ttlo
r=$(grep -c 'two' /tmp/ttlo)
check less_show "$r" "1"
printf '/three\nq' | env COLUMNS=30 LINES=6 less /tmp/ttl > /tmp/ttlo
r=$(grep -c '3/3' /tmp/ttlo)
check less_search "$r" "1"

rm -f /tmp/ttvi
printf 'ihello\e:wq\n' | vi /tmp/ttvi > /tmp/ttvo
check vi_create "$(cat /tmp/ttvi)" "hello"
printf 'jdd:wq\n' | vi /tmp/ttl > /tmp/ttlo
check vi_dd "$(cat /tmp/ttl | tr '\n' ',')" "one,three,"
printf '/three\nA!\e:wq\n' | vi /tmp/ttl > /tmp/ttlo
check vi_search_append "$(cat /tmp/ttl | tr '\n' ',')" "one,three!,"
printf ':q\n' | vi /tmp/ttl > /tmp/ttlo
check vi_q "$(cat /tmp/ttl | tr '\n' ',')" "one,three!,"

# 0.1.734 vi: regex search, visual, undo levels, :%s
printf 'alpha\nbeta\ngamma\n' > /tmp/ttv1
printf '/^g.*a$\nA!\e:wq\n' | vi /tmp/ttv1 > /tmp/ttvo
check vi_regex "$(cat /tmp/ttv1 | tr '\n' ',')" "alpha,beta,gamma!,"

printf 'hello world\n' > /tmp/ttv2
printf ':%%s/hello/hi/\n:wq\n' | vi /tmp/ttv2 > /tmp/ttvo
check vi_subst "$(cat /tmp/ttv2)" "hi world"

printf 'a\nb\nc\n' > /tmp/ttv3
printf 'dddduu:wq\n' | vi /tmp/ttv3 > /tmp/ttvo
check vi_undo_levels "$(cat /tmp/ttv3 | tr '\n' ',')" "a,b,c,"

printf 'one\ntwo\nthree\n' > /tmp/ttv4
printf 'Vjd:wq\n' | vi /tmp/ttv4 > /tmp/ttvo
check vi_visual "$(cat /tmp/ttv4)" "three"

# 0.1.735 less: regex search (ERE)
printf 'alpha one\nbeta two\ngamma three\ndelta 42\n' > /tmp/ttlr
printf '/^delta [0-9]+$\nq' | env COLUMNS=30 LINES=6 less /tmp/ttlr > /tmp/ttlo
r=$(grep -c '4/4' /tmp/ttlo)
check less_regex "$r" "1"
printf '/gamma|beta\nq' | env COLUMNS=30 LINES=6 less /tmp/ttlr > /tmp/ttlo
r=$(grep -c '2/4' /tmp/ttlo)
check less_regex_alt "$r" "1"

# 0.1.860: sed multi-line n/N/P/D, sed blocks, grep --exclude.
printf 'one\ntwo\nthree\n' > /tmp/ttml
printf 'a\nb\nc\nd\n' > /tmp/ttblk
r=$(sed 'N;P;D' /tmp/ttml | tr '\n' ',')
check sed_N_P_D "$r" "one,two,three,"
r=$(sed -n 'n;p' /tmp/ttml)
check sed_n_adv "$r" two
r=$(sed 'N;s/$/!/' /tmp/ttml | tr '\n' ',')
check sed_N_join "$r" "one,two!,three,"
r=$(sed -n '2,3{2p;3p}' /tmp/ttblk | tr '\n' ',')
check sed_block_range "$r" "b,c,"
r=$(sed '2,3{s/b/X/;s/c/X/}' /tmp/ttblk | tr '\n' ',')
check sed_block_cond "$r" "a,X,X,d,"
mkdir -p /tmp/ttexc/sub
printf 'needle a\n' > /tmp/ttexc/a.txt
printf 'needle b\n' > /tmp/ttexc/b.log
printf 'needle c\n' > /tmp/ttexc/sub/c.txt
r=$(grep -r --exclude '*.log' needle /tmp/ttexc | wc -l)
check grep_exclude "$r" 2
r=$(grep -rl --exclude='*.txt' --exclude='*.log' needle /tmp/ttexc | wc -l)
check grep_exclude_all "$r" 0

# 0.1.868: classes grecques/cyrilliques, awk do/while, length(tableau),
# redirections de print/printf.
printf '\316\221\316\222\316\223\n\320\260\320\261\320\262\nabc\n' > /tmp/ttgr
r=$(LC_ALL=fr_FR.UTF-8 grep '^[[:alpha:]]*$' /tmp/ttgr | wc -l)
check grep_utf8_greek_alpha "$r" 3
r=$(LC_ALL=fr_FR.UTF-8 grep '^[[:upper:]]' /tmp/ttgr | head -n 1)
check grep_utf8_greek_upper "$r" 'ΑΒΓ'
r=$(LC_ALL=C grep '^[[:alpha:]]*$' /tmp/ttgr | wc -l)
check grep_utf8_greek_alpha_c "$r" 1
r=$(printf '\316\221\316\222\316\223\n' | LC_ALL=fr_FR.UTF-8 sed 's/[[:alpha:]]/./g')
check sed_utf8_greek_class "$r" "..."
r=$(awk 'BEGIN { n=0; do { n++; if (n==2) continue; s=s n } while (n<4); print s }')
check awk_do_while "$r" 134
r=$(awk 'BEGIN { a["x"]=1; a["y"]=2; a["x"]=3; print length(a) }')
check awk_length_array "$r" 2
rm -f /tmp/ttrout
awk 'BEGIN { print "one" > "/tmp/ttrout"; print "x" >> "/tmp/ttrout"; close("/tmp/ttrout"); print "two" >> "/tmp/ttrout" }'
r=$(tr '\n' ',' < /tmp/ttrout)
check awk_print_redirect "$r" "one,x,two,"
rm -f /tmp/ttrout

# 0.1.871: classes Unicode CJK, kana, hangul, extension B.
printf '\346\274\242\345\255\227\343\201\202\343\202\242\352\260\200\nabc\n' > /tmp/ttcjk
r=$(LC_ALL=fr_FR.UTF-8 grep -c '^[[:alpha:]]*$' /tmp/ttcjk)
check grep_utf8_cjk_alpha "$r" 2
r=$(LC_ALL=C grep -c '^[[:alpha:]]*$' /tmp/ttcjk)
check grep_utf8_cjk_alpha_c "$r" 1
r=$(printf '\346\274\242\345\255\227\n' | LC_ALL=fr_FR.UTF-8 sed 's/[[:alpha:]]/./g')
check sed_utf8_cjk_class "$r" ".."
r=$(printf '\360\240\200\200\n' | LC_ALL=fr_FR.UTF-8 grep -c '^[[:alpha:]]$')
check grep_utf8_extb_alpha "$r" 1
r=$(printf '\360\240\200\200\n' | LC_ALL=C grep -c '^[[:alpha:]]$')
check grep_utf8_extb_alpha_c "$r" 0

if [ $bad = 0 ]; then
    echo "texttest: ALL OK ($ok checks)"
else
    echo "texttest: $bad FAILURES"
fi
