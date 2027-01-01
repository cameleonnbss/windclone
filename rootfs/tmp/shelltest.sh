#!/bin/sh
# WindClone /bin/sh self-test (0.1.594), started by tools/qemu/qemu-desktop.py
# scenario "shelltest". Prints one marker per feature and a final ALL OK.
ok=0
bad=0
check() {
    name=$1 device=$2 got=$3 want=$4
    if [ "$got" = "$want" ]; then
        echo "shelltest: $name ok"
        ok=$((ok + 1))
    else
        echo "shelltest: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

x=5
if [ "$x" -gt 9 ]; then r=big; elif [ "$x" -gt 3 ]; then r=big; elif [ "$x" -gt 1 ]; then r=mid; else r=small; fi
check if_elif x "$r" big

r=
for v in a b c; do r=$r$v; done
check for_list x "$r" abc

i=0
r=
while [ $i -lt 3 ]; do r=$r$i; i=$((i + 1)); done
check while_loop x "$r" 012

i=0
r=
until [ $i -ge 2 ]; do r=$r$i; i=$((i + 1)); done
check until_loop x "$r" 01

r=
for v in alpha .dot; do
    case $v in a*) r="${r}A";; .*) r="${r}D";; *) r="${r}X";; esac
done
check case_pattern x "$r" AD

f() { echo "$# $1 $2 $3"; }
check func_params x "$(f p1 p2 p3)" "3 p1 p2 p3"

g() { local x=in; echo $x; return 3; }
x=out
r=$(g)
st=$?
check func_local x "$r/$st/$x" "in/3/out"

echo one > /tmp/sh1
echo two >> /tmp/sh1
check redir_append x "$(cat /tmp/sh1 | tr '\n' ',')" "one,two,"
check redir_input x "$(cat < /tmp/sh1 | head -n 1)" one

r=$(echo a b c | tr a-z A-Z)
check pipe_tr x "$r" "A B C"

r=$(echo a b c | tr a-z A-Z | cut -d " " -f 2)
check pipe_cut x "$r" B

r=$(echo $(echo xy) `echo z`)
check cmdsub_backtick x "$r" "xy z"

a=4
r=$((2+3*4))-$((a + 5))-$(( (a + 2) * 2 ))
check arith x "$r" "14-9-12"

v=file.tar.gz
r="${v%.*}|${v##*.}|${unsetv:-def}"
check param_expand x "$r" "file.tar|gz|def"

v="a b"
r=
for w in $v; do r="$r[$w]"; done
r="$r<$v>"
check quoting_split x "$r" "[a][b]<a b>"

r=ok
false || r=ok
true && r="$r&ok"
check and_or x "$r" "ok&ok"

false
r=$?
check status_var x "$r" 1

r=$(exit 7; echo no)
st=$?
check exit_code x "$st" 7

r=$(trap "echo bye" EXIT; echo hi | tr '\n' ',')
check trap_exit x "$r" "hi,bye"

printf 'sv=42\necho src=$sv\n' > /tmp/shsrc.sh
. /tmp/shsrc.sh > /tmp/shsrc.out
check source_dot x "$(cat /tmp/shsrc.out)" "src=42"

mkdir -p /tmp/shg
: > /tmp/shg/1.txt
: > /tmp/shg/2.txt
: > /tmp/shg/3.log
old=$PWD
cd /tmp/shg
r=$(echo *.txt)
cd "$old"
check glob x "$r" "1.txt 2.txt"

r=$(echo "a b" 'c d' | wc -w)
check quotes_wc x "$r" 4

# 0.1.634: here-documents, aliases, pipefail, IFS, background, #! scripts.
cat > /tmp/sh_hd1 <<'EOF'
hello $notexpanded
EOF
check heredoc_quoted x "$(cat /tmp/sh_hd1)" 'hello $notexpanded'
x=world
cat <<EOF > /tmp/sh_hd2
hello $x
EOF
check heredoc_expand x "$(cat /tmp/sh_hd2)" "hello world"
cat <<-EOF > /tmp/sh_hd3
	tabbed
	EOF
check heredoc_strip x "$(cat /tmp/sh_hd3)" tabbed

check alias_cmd x "$(sh -c 'alias hi="echo hello"; hi')" hello
r=$(sh -c 'alias hi="echo hello"; unalias hi; type hi >/dev/null 2>&1; echo $?')
check unalias_cmd x "$r" 1

sh -c 'false | true'
check pipe_status x "$?" 0
sh -c 'set -o pipefail; false | true'
st=$?
check pipefail_status x "$st" 1

r=$(sh -c 'set -e; false; echo no')
st=$?
check set_e x "$r/$st" "/1"

IFS=:
v=a:b:c
r=
for w in $v; do r="$r[$w]"; done
IFS=' '
check ifs_split x "$r" "[a][b][c]"

(sleep 1; echo bgok) > /tmp/shbg.out &
bpid=$!
wait
check background x "$(cat /tmp/shbg.out)" bgok
case "$bpid" in ""|0) r=bad;; *) r=ok;; esac
check bg_pid x "$r" ok

printf '#!/bin/sh\necho shebangok\n' > /tmp/shexec.sh
chmod 755 /tmp/shexec.sh
check shebang_exec x "$(/tmp/shexec.sh)" shebangok

# 0.1.660: large here-documents stream to tmpfs, no 2048-byte body limit.
cat <<'BIGHD' > /tmp/sh_hd_big
big line 000 0123456789abcdef
big line 001 0123456789abcdef
big line 002 0123456789abcdef
big line 003 0123456789abcdef
big line 004 0123456789abcdef
big line 005 0123456789abcdef
big line 006 0123456789abcdef
big line 007 0123456789abcdef
big line 008 0123456789abcdef
big line 009 0123456789abcdef
big line 010 0123456789abcdef
big line 011 0123456789abcdef
big line 012 0123456789abcdef
big line 013 0123456789abcdef
big line 014 0123456789abcdef
big line 015 0123456789abcdef
big line 016 0123456789abcdef
big line 017 0123456789abcdef
big line 018 0123456789abcdef
big line 019 0123456789abcdef
big line 020 0123456789abcdef
big line 021 0123456789abcdef
big line 022 0123456789abcdef
big line 023 0123456789abcdef
big line 024 0123456789abcdef
big line 025 0123456789abcdef
big line 026 0123456789abcdef
big line 027 0123456789abcdef
big line 028 0123456789abcdef
big line 029 0123456789abcdef
big line 030 0123456789abcdef
big line 031 0123456789abcdef
big line 032 0123456789abcdef
big line 033 0123456789abcdef
big line 034 0123456789abcdef
big line 035 0123456789abcdef
big line 036 0123456789abcdef
big line 037 0123456789abcdef
big line 038 0123456789abcdef
big line 039 0123456789abcdef
big line 040 0123456789abcdef
big line 041 0123456789abcdef
big line 042 0123456789abcdef
big line 043 0123456789abcdef
big line 044 0123456789abcdef
big line 045 0123456789abcdef
big line 046 0123456789abcdef
big line 047 0123456789abcdef
big line 048 0123456789abcdef
big line 049 0123456789abcdef
big line 050 0123456789abcdef
big line 051 0123456789abcdef
big line 052 0123456789abcdef
big line 053 0123456789abcdef
big line 054 0123456789abcdef
big line 055 0123456789abcdef
big line 056 0123456789abcdef
big line 057 0123456789abcdef
big line 058 0123456789abcdef
big line 059 0123456789abcdef
big line 060 0123456789abcdef
big line 061 0123456789abcdef
big line 062 0123456789abcdef
big line 063 0123456789abcdef
big line 064 0123456789abcdef
big line 065 0123456789abcdef
big line 066 0123456789abcdef
big line 067 0123456789abcdef
big line 068 0123456789abcdef
big line 069 0123456789abcdef
big line 070 0123456789abcdef
big line 071 0123456789abcdef
big line 072 0123456789abcdef
big line 073 0123456789abcdef
big line 074 0123456789abcdef
big line 075 0123456789abcdef
big line 076 0123456789abcdef
big line 077 0123456789abcdef
big line 078 0123456789abcdef
big line 079 0123456789abcdef
big line 080 0123456789abcdef
big line 081 0123456789abcdef
big line 082 0123456789abcdef
big line 083 0123456789abcdef
big line 084 0123456789abcdef
big line 085 0123456789abcdef
big line 086 0123456789abcdef
big line 087 0123456789abcdef
big line 088 0123456789abcdef
big line 089 0123456789abcdef
BIGHD
check heredoc_big_bytes x "$(wc -c < /tmp/sh_hd_big)" 2700
cat <<EOF > /tmp/sh_hd_bigx
big line 000 $x-0123456789
big line 001 $x-0123456789
big line 002 $x-0123456789
big line 003 $x-0123456789
big line 004 $x-0123456789
big line 005 $x-0123456789
big line 006 $x-0123456789
big line 007 $x-0123456789
big line 008 $x-0123456789
big line 009 $x-0123456789
big line 010 $x-0123456789
big line 011 $x-0123456789
big line 012 $x-0123456789
big line 013 $x-0123456789
big line 014 $x-0123456789
big line 015 $x-0123456789
big line 016 $x-0123456789
big line 017 $x-0123456789
big line 018 $x-0123456789
big line 019 $x-0123456789
big line 020 $x-0123456789
big line 021 $x-0123456789
big line 022 $x-0123456789
big line 023 $x-0123456789
big line 024 $x-0123456789
big line 025 $x-0123456789
big line 026 $x-0123456789
big line 027 $x-0123456789
big line 028 $x-0123456789
big line 029 $x-0123456789
big line 030 $x-0123456789
big line 031 $x-0123456789
big line 032 $x-0123456789
big line 033 $x-0123456789
big line 034 $x-0123456789
big line 035 $x-0123456789
big line 036 $x-0123456789
big line 037 $x-0123456789
big line 038 $x-0123456789
big line 039 $x-0123456789
big line 040 $x-0123456789
big line 041 $x-0123456789
big line 042 $x-0123456789
big line 043 $x-0123456789
big line 044 $x-0123456789
big line 045 $x-0123456789
big line 046 $x-0123456789
big line 047 $x-0123456789
big line 048 $x-0123456789
big line 049 $x-0123456789
big line 050 $x-0123456789
big line 051 $x-0123456789
big line 052 $x-0123456789
big line 053 $x-0123456789
big line 054 $x-0123456789
big line 055 $x-0123456789
big line 056 $x-0123456789
big line 057 $x-0123456789
big line 058 $x-0123456789
big line 059 $x-0123456789
big line 060 $x-0123456789
big line 061 $x-0123456789
big line 062 $x-0123456789
big line 063 $x-0123456789
big line 064 $x-0123456789
big line 065 $x-0123456789
big line 066 $x-0123456789
big line 067 $x-0123456789
big line 068 $x-0123456789
big line 069 $x-0123456789
big line 070 $x-0123456789
big line 071 $x-0123456789
big line 072 $x-0123456789
big line 073 $x-0123456789
big line 074 $x-0123456789
big line 075 $x-0123456789
big line 076 $x-0123456789
big line 077 $x-0123456789
big line 078 $x-0123456789
big line 079 $x-0123456789
big line 080 $x-0123456789
big line 081 $x-0123456789
big line 082 $x-0123456789
big line 083 $x-0123456789
big line 084 $x-0123456789
big line 085 $x-0123456789
big line 086 $x-0123456789
big line 087 $x-0123456789
big line 088 $x-0123456789
big line 089 $x-0123456789
EOF
check heredoc_big_expand x "$(grep -c 'world-0123456789' /tmp/sh_hd_bigx)" 90

# 0.1.764: special parameters, select and here-strings.
set -- "a" "b c" "d"
r=$(printf '%s|%s|' "$#" "$*"; for x in "$@"; do printf '%s|' "$x"; done)
check special_star_at x "$r" '3|a b c d|a|b c|d|'
case $$ in ""|0) r=bad;; *) r=ok;; esac
check special_dollar x "$r" ok
(sleep 1) > /tmp/sh_bg2.out &
bpid2=$!
case "$bpid2" in ""|0) r=bad;; *) r=ok;; esac
check special_bang x "$r" ok
wait

r=$(cat <<< "hello world")
check herestring_basic x "$r" 'hello world'
hv=abc
r=$(cat <<< "$hv def")
check herestring_expand x "$r" 'abc def'
r=$(cat <<< "")
check herestring_empty x "$r" ''

r=$(select x in a b; do echo "pick=$x"; break; done <<< 2)
check select_choice x "$r" 'pick=b'
r=$(select x in a b; do echo "[$x]"; break; done <<< 9)
check select_invalid x "$r" '[]'
printf '1\n2\n' > /tmp/sh_selin
r=$(select x in one two; do echo "got=$x"; if [ "$x" = two ]; then break; fi; done < /tmp/sh_selin)
check select_two x "$r" 'got=one
got=two'

# 0.1.860: parameter expansion, pathname expansion per component,
# here-doc/here-string and real traps.
v=abcdef
check param_substr x "${v:2}" cdef
check param_substr_len x "${v:2:3}" cde
check param_substr_neg x "${v: -2}" ef
set -- a b c d
r=$(printf '%s,' "${@:2:2}")
check param_substr_at x "$r" "b,c,"
check param_len_star x "${#*} ${#@}" "4 4"
IFS=:
set -- a b c
r=$(echo "$*")
check star_ifs x "$r" a:b:c
r=$(printf '[%s]' $*)
check star_ifs_unquoted x "$r" '[a][b][c]'
unset IFS
check arith_shift x "$((1 << 4)) $((16 >> 2))" "16 4"
mkdir -p /tmp/shgp/a /tmp/shgp/b
: > /tmp/shgp/a/x.txt
: > /tmp/shgp/b/x.txt
r=$(echo /tmp/shgp/*/x.txt | wc -w)
check glob_component x "$r" 2
echo out 3>&1 1>/dev/null
check fd_dup x "$?" 0
r=$( (trap "echo SUBEXIT" EXIT; echo hi); echo done)
check subshell_exit_trap x "$r" "hi
SUBEXIT
done"
printf 'trap "echo TERM" TERM\nkill -TERM $$\necho AFTER\n' > /tmp/shtr.sh
r=$(sh /tmp/shtr.sh)
check trap_term_real x "$r" "TERM
AFTER"
printf 'trap "echo INT" INT\nkill -INT $$\necho AFTER\n' > /tmp/shtri.sh
r=$(sh /tmp/shtri.sh)
check trap_int_real x "$r" "INT
AFTER"
printf 'trap "" TERM\nkill -TERM $$\necho ALIVE\n' > /tmp/shtrign.sh
r=$(sh /tmp/shtrign.sh)
check trap_ignore x "$r" ALIVE
rm -f /tmp/shtr.sh /tmp/shtri.sh /tmp/shtrign.sh
r=$(x=$(cat <<EOF
$(echo hi)-$((1 + 2))
EOF
); echo "[$x]")
check heredoc_cmdsub x "$r" "[hi-3]"
hv=world
r=$(cat <<<"hello $hv $(echo ok)")
check herestring_subst x "$r" "hello world ok"

# 0.1.868: classes POSIX/UTF-8 dans les motifs et here-doc de 3000 octets.
LC_ALL=fr_FR.UTF-8
r=$(case "é" in [[:alpha:]]) echo oui;; *) echo non;; esac)
check sh_class_alpha_utf8 x "$r" oui
r=$(case "Ω" in [[:upper:]]) echo up;; *) echo no;; esac; case "ж" in [[:lower:]]) echo low;; *) echo no;; esac)
check sh_class_greek_cyrillic x "$r" "up
low"
r=$(x=été; echo "${x%[[:alpha:]]}|${x#?}")
check sh_trim_utf8 x "$r" "ét|té"
LC_ALL=C
r=$(case "é" in [[:alpha:]]) echo oui;; *) echo non;; esac)
check sh_class_alpha_c x "$r" non
unset LC_ALL
big=$(head -c 3000 /dev/zero | tr '\0' x)
r=$(cat <<EOF
$big
EOF
)
check heredoc_3000 x "${#r}" 3000

# 0.1.871: expansions POSIX, chemins, read, set -f/-x, exec fd3, >|, erreurs.
u=
v=abc
set -- ${u} ${v:+y} ${u:+y} ${u-x} ${u+x} $u
check param_empty_unquoted x "$#|$1|$2" '2|y|x'
unset u
v=
r="${u-x}|${u+x}|${u:-x}|${u:+x}|${v-x}|${v+x}|${v:-x}|${v:+x}"
check param_word_ops x "$r" 'x||x|||x|x|'
HOME=/home/test
r=$(echo ~); check tilde_home x "$r" /home/test
r=$(echo ~/x); check tilde_slash x "$r" /home/test/x
r=$(echo ~root); check tilde_user x "$r" /root
x=~/y; check tilde_assign x "$x" /home/test/y
r=$(printf 'a\134 b c\n' | { read x y; echo "[$x][$y]"; })
check read_escape x "$r" '[a b][c]'
r=$(printf 'ab\134\ncd ef\n' | { read x y; echo "[$x][$y]"; })
check read_cont x "$r" '[abcd][ef]'
r=$(printf 'x:y:z\n' | { IFS=: read a b; echo "[$a][$b]"; })
check read_ifs x "$r" '[x][y:z]'
mkdir -p /tmp/shng; : > /tmp/shng/a.txt; : > /tmp/shng/b.txt
r=$(cd /tmp/shng; echo *); check glob_on x "$r" 'a.txt b.txt'
r=$(cd /tmp/shng; set -f; echo *); check noglob x "$r" '*'
r=$(cd /tmp/shng; set -f; echo $-; set +f; echo *); check set_f_flags x "$r" "f
a.txt b.txt"
rm -rf /tmp/shng
exec 3>/tmp/shfd3
echo out >&3
exec 3>&-
r=$(cat /tmp/shfd3); check fd3_exec x "$r" out
rm -f /tmp/shfd3
echo old >/tmp/shcl; echo new >|/tmp/shcl
r=$(cat /tmp/shcl); check clobber x "$r" new
rm -f /tmp/shcl
r=$( (echo $((1/0)); echo after) 2>/dev/null ); st=$?
check arith_div0 x "$st:$r" '2:'
unset v
r=$( (echo ${v:?oops}; echo after) 2>/dev/null ); st=$?
check param_q x "$st:$r" '2:'
(cd /nonexistent_xyz) 2>/dev/null; st=$?
check cd_err x "$st" 2
r=$( (set -x; echo hi) 2>/tmp/shtr ); st=$?
l=$(head -n 1 /tmp/shtr)
check xtrace x "$st:$r:$l" '0:hi:+ echo hi'
rm -f /tmp/shtr
r=$( (trap 'echo E' EXIT; echo A; exit 5) )
st=$?
check trap_exit_real x "$st:$r" "5:A
E"

# 0.1.894 : parametres speciaux, quoting, $@, glob, trap, here-doc.
set --
false
r="${?}|${#}|${#?}"
check special_brace x "$r" '1|0|1'
set -- a b c
check special_hash x "${#}" 3
r="${#-}"; set -x; r2="${-}"; set +x
case $r2 in *x*) check special_flags x "$r" 0;; *) check special_flags x "$r2" x;; esac
unset u
r=${u:-"a b"}
check default_quoted x "$r" 'a b'
r=$(printf '[%s]' ${u:-a b"c d"e})
check default_mixed x "$r" '[a][bc de]'
HOME=/home/test
r=$(echo "${u:-~}"); r2=$(echo ${u:-~})
check tilde_quoted x "$r|$r2" '~|/home/test'
set -- "a b" "c d"
r=$(printf '[%s]' $@)
check at_unquoted_split x "$r" '[a][b][c][d]'
r=$(printf '[%s]' x$@y)
check at_unquoted_concat x "$r" '[xa][b][c][dy]'
mkdir -p /tmp/shgl2; : > /tmp/shgl2/a.txt; : > /tmp/shgl2/b.txt
v='*.txt'
r=$(cd /tmp/shgl2; echo $v)
check glob_var x "$r" 'a.txt b.txt'
rm -rf /tmp/shgl2
v=abcdef; i=2; n=3
check substr_arith x "${v:$i:$n}" cde
p=$$
r=$( (echo $$) )
check pid_subshell x "$r|$p" "$p|$p"
trap 'echo E' EXIT; trap 'echo T' TERM
trap > /tmp/shtl
trap - EXIT; trap - TERM
r=$(cat /tmp/shtl); rm -f /tmp/shtl
check trap_list x "$r" "trap -- 'echo E' EXIT
trap -- 'echo T' TERM"
r=$( (trap 'echo P' EXIT; echo hi) )
check trap_subshell_reset x "$r" "hi
P"
r=$( (trap '' INT; trap) )
check trap_list_ignore x "$r" "trap -- '' INT"
(exit 0); r=$( (trap 'exit 5' EXIT; exit 0) ); st=$?
check trap_exit_override x "$st" 5
r=$(cat <<EOF
$(case x in x) echo ok;; esac)
EOF
)
check heredoc_cmdsub_case x "$r" ok
unset x
r=$(cat <<EOF
${x:-"a}b"}
EOF
)
check heredoc_nested_brace x "$r" 'a}b'
i=0
while [ $i -lt 30 ]; do read v <<< x; i=$((i + 1)); done
check herestring_many x "$v" x

if [ $bad = 0 ]; then
    echo "shelltest: ALL OK ($ok checks)"
else
    echo "shelltest: $bad FAILURES"
fi
