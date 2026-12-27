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

if [ $bad = 0 ]; then
    echo "shelltest: ALL OK ($ok checks)"
else
    echo "shelltest: $bad FAILURES"
fi
