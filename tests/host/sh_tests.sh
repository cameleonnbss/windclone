#!/bin/sh
# Host functional tests for /bin/sh (0.1.593).
# Usage: tests/host/sh_tests.sh [path-to-sh-host-binary]
# Each case runs the shell under the host shim (tests/host/wc_host.c) and
# compares stdout and exit status with the POSIX shell behaviour.
SH=${1:-build/sh_host}
case "$SH" in /*) ;; *) SH="$PWD/$SH" ;; esac
TMP=${TMPDIR:-/tmp}/wc_sh_tests_$$
mkdir -p "$TMP" || exit 1
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0

# run <name> <expected-status> <expected-stdout> <script>
run() {
    name=$1; est=$2; eout=$3; script=$4
    out=$(PATH=/usr/bin:/bin "$SH" -c "$script" </dev/null 2>"$TMP/err")
    st=$?
    if [ "$st" != "$est" ] || [ "$out" != "$eout" ]; then
        fail=$((fail + 1))
        echo "FAIL $name: status=$st (want $est)"
        echo "  got : $(printf '%s' "$out" | tr '\n' '|')"
        echo "  want: $(printf '%s' "$eout" | tr '\n' '|')"
        sed 's/^/  err : /' "$TMP/err"
    else
        pass=$((pass + 1))
    fi
}

run if_elif 0 'big
mid' 'x=5; if [ "$x" -gt 9 ]; then echo big; elif [ "$x" -gt 3 ]; then echo big; elif [ "$x" -gt 1 ]; then echo mid; else echo small; fi
x=2; if [ "$x" -gt 9 ]; then echo big; elif [ "$x" -gt 3 ]; then echo big; elif [ "$x" -gt 1 ]; then echo mid; else echo small; fi'

run for_list 0 'a
b
c' 'for x in a b c; do echo $x; done'

run for_break_continue 0 'n1
n3' 'for i in 1 2 3 4; do if [ $i = 2 ]; then continue; fi; if [ $i = 4 ]; then break; fi; echo n$i; done'

run while_loop 0 'w0
w1
w2' 'i=0; while [ $i -lt 3 ]; do echo w$i; i=$((i+1)); done'

run until_loop 0 'u0
u1' 'i=0; until [ $i -ge 2 ]; do echo u$i; i=$((i+1)); done'

run case_patterns 0 'A
other
dot' 'for x in alpha beta .hidden; do case $x in a*) echo A;; .*) echo dot;; *) echo other;; esac; done'

run case_alt 0 'yes
no' 'for x in 7 9; do case $x in 1|2|7) echo yes;; *) echo no;; esac; done'

run func_params 0 '3 p1 p2 p3 p1 p2 p3' 'f() { echo $# $1 $2 $3 "$@"; }; f p1 p2 p3'

run func_local_return 0 'in
rc=3 x=out' 'f() { local x=in; echo $x; return 3; }; x=out; f; echo rc=$? x=$x'

run func_recursive 0 '120' 'f() { if [ $1 -le 1 ]; then echo 1; return; fi; echo $(( $1 * $(f $(( $1 - 1 ))) )); }; f 5'

run redir_write_append 0 'one
two' 'echo one > '"$TMP"'/f1; echo two >> '"$TMP"'/f1; cat '"$TMP"'/f1'

run redir_input 0 'hello' 'echo hello > '"$TMP"'/f2; cat < '"$TMP"'/f2'

run redir_stderr 0 'CAT' 'cat /nonexistent_zzz 2>'"$TMP"'/f3; cat '"$TMP"'/f3 | tr a-z A-Z | cut -d: -f1'

run redir_2to1 0 'merged' 'echo merged 2>&1 >'"$TMP"'/f4; cat '"$TMP"'/f4'

run redir_2to1_both 0 'both' '{ echo both; cat /nonexistent_zzz; } >'"$TMP"'/f5 2>&1; cat '"$TMP"'/f5 | head -n 1'

run pipe_two 0 'A B C' 'echo a b c | tr a-z A-Z | tr -d ""'

run pipe_three 0 'HELLO' 'printf "hello\n" | tr a-z A-Z | head -n 1'

run pipe_read 0 'La
Lb' 'printf "a\nb\n" | while read w; do echo L$w; done'
run read_file 0 'x1 y2' 'printf "x1 y2\n" > '"$TMP"'/rd; read a b < '"$TMP"'/rd; echo $a $b'

run cmdsub 0 'a b
c d' 'echo $(echo a b); echo "$(echo c d)"'

run backticks 0 'abc' 'echo `echo abc`'

run arith 0 '14
7
1' 'echo $((2+3*4)); echo $(( (2+5) )); echo $((10/10))'

run arith_vars 0 '9' 'x=4; echo $((x + 5))'

run param_default 0 'def val
val' 'echo ${unset:-def} ${unset2:=val}; echo ${unset2}'

run param_trim 0 'tar.gz gz file.tar file' 'v=file.tar.gz; echo ${v#*.} ${v##*.} ${v%.*} ${v%%.*}'

run param_len 0 '3' 'v=abc; echo ${#v}'

run quoting 0 'a b|c d|e f' 'x="c d"; echo "a b|$x|e f"'

run field_split 0 '[a]
[b]
[c]
<a b c>' 'x="a b c"; for w in $x; do echo "[$w]"; done; for w in "$x"; do echo "<$w>"; done'

run set_e 1 '' 'set -e; false; echo NO'

run set_e_cond 0 'AFTER' 'set -e; false && echo NO; echo AFTER'

run status_var 0 '1
0' 'false; echo $?; true; echo $?'

run exit_code 7 '' 'exit 7'

run exit_code_sub 0 'sub=7' '(exit 7); echo sub=$?'

run trap_exit 0 'hi
bye' 'trap "echo bye" EXIT; echo hi'

run source_dot 0 'fromsrc=42
sourced=42' 'printf "v=42\necho fromsrc=\$v\n" > '"$TMP"'/src.sh; . '"$TMP"'/src.sh; echo sourced=$v'

run eval_builtin 0 'evaly=9
y=9' 'eval "y=9; echo evaly=\$y"; echo y=9'

run globbing 0 '1.txt 2.txt' 'mkdir '"$TMP"'/g; : > '"$TMP"'/g/1.txt; : > '"$TMP"'/g/2.txt; : > '"$TMP"'/g/z.log; cd '"$TMP"'/g; echo *.txt'


run brace_group 0 'brace' 'true && { echo brace; }'

run shift_args 0 'p2 1' 'set -- p1 p2; shift; echo $1 $#'

run exit_status_pipe 0 '0' 'true | true; echo $?'

# 0.1.606: aliases, type, command, pipefail, IFS.
run alias_basic 0 'hello world' "alias ll='echo hello'; ll world"
run alias_chain 0 'hello B C' "alias ll='echo hello'; alias b='ll B'; b C"
run alias_list 0 "a='echo A'" "alias a='echo A'; alias a"
run alias_unalias 1 '' 'alias x="echo X"; unalias x; type x >/dev/null 2>&1'
run type_builtin 0 'echo is a shell builtin' 'type echo'
run type_function 0 'f is a shell function' 'f() { :; }; type f'
run type_alias 0 "ll is aliased to 'echo hi'" "alias ll='echo hi'; type ll"
run command_bypass 0 '127' 'f() { echo fn; }; command f >/dev/null 2>&1; echo $?'
run command_builtin 0 'hi' 'command echo hi'
run command_v 0 "echo
alias ll='echo hi'" "alias ll='echo hi'; command -v echo; command -v ll"
run pipefail_on 0 '1
1' 'set -o pipefail; false | true; echo $?; true | false; echo $?'
run pipefail_off 0 '0' 'set -o pipefail; set +o pipefail; false | true; echo $?'
run ifs_colon 0 '[a]
[b]
[c]' 'IFS=:; x=a:b:c; for w in $x; do echo "[$w]"; done'
run ifs_empty_field 0 '3' 'IFS=:; x="a::b"; set -- $x; echo $#'
run ifs_none 0 '1' 'IFS=; x="a b"; set -- $x; echo $#'
run exec_builtin 0 'replaced' 'exec echo replaced'

# Lot base Unix 0.1.764: select, here-strings and special parameters.
run special_star_at 0 '3|a b c d|a|b c|d|' 'set -- "a" "b c" "d"; printf "%s|%s|" "$#" "$*"; for x in "$@"; do printf "%s|" "$x"; done'
run special_star_expand 0 '[a][b][c][d]' 'set -- "a" "b c" "d"; for x in $*; do printf "[%s]" "$x"; done'
run special_dollar 0 'ok' 'case $$ in ""|0) echo bad;; *) echo ok;; esac'
run special_bang 0 'ok' '{ sleep 0.05 & p=$!; wait; case "$p" in ""|0) echo bad;; *) echo ok;; esac; } | tail -n 1'
run herestring_basic 0 'hello world' 'cat <<< "hello world"'
run herestring_unquoted 0 'hi' 'cat <<< hi'
run herestring_expand 0 'abc def' 'x=abc; cat <<< "$x def"'
run herestring_cmd 0 'one two' 'cat <<< "$(echo one) two"'
run herestring_empty 0 '' 'cat <<< ""'
run select_choice 0 'pick=b' 'select x in a b; do echo "pick=$x"; break; done <<< 2'
run select_invalid 0 '[]' 'select x in a b; do echo "[$x]"; break; done <<< 9'
run select_two 0 'got=one
got=two' 'printf "1\n2\n" > '"$TMP"'/selin; select x in one two; do echo "got=$x"; if [ "$x" = two ]; then break; fi; done < '"$TMP"'/selin'
run select_break_status 0 'loop=b' 'select x in a b; do break; done <<< 2; echo "loop=$x"'

# Lot base Unix 0.1.797: getopts, trap, times, umask, ulimit, read -d/-r,
# export -p, LINENO, $? after &&/||/pipeline.
run getopts_basic 0 'a:|b:val|c:|5' 'set -- -a -b val -c; r=; while getopts "ab:c" o; do r="$r$o:$OPTARG|"; done; echo "$r$OPTIND"'
run getopts_explicit_silent 0 'x:|b:val|?:q|5' 'r=; while getopts ":xb:" o -x -b val -q; do r="$r$o:$OPTARG|"; done; echo "$r$OPTIND"'
run getopts_cluster 0 'a:|b:val|c:|3' 'set -- -abval -c; r=; while getopts "ab:c" o; do r="$r$o:$OPTARG|"; done; echo "$r$OPTIND"'
run getopts_end 0 'b/val/3' 'OPTIND=1; getopts "b:" o -b val; echo "$o/$OPTARG/$OPTIND"'
run getopts_missing_arg 0 '?/0/2' 'OPTIND=1; getopts "b:" o -b; x=$?; echo "$o/$x/$OPTIND"'
run trap_exit_code 3 'bye' 'trap "echo bye" EXIT; exit 3'
run trap_int 0 'caught
after' 'trap "echo caught" INT; kill -INT $$; echo after'
run umask_get 0 '0027' 'umask 027; umask'
run ulimit_query_set 0 'unlimited
512
unlimited' 'ulimit -v; ulimit -v 512; ulimit -v; ulimit -v unlimited; ulimit -v'
run ulimit_bad 0 'rc=1' 'ulimit -v abc; echo rc=$?'
run read_delim 0 '[alpha]' 'printf "alpha:beta" > '"$TMP"'/rd; read -d : x < '"$TMP"'/rd; echo "[$x]"'
run read_delim_newline 0 '2' 'printf "one\ntwo:three" > '"$TMP"'/rd2; read -d : x < '"$TMP"'/rd2; echo "$x" > '"$TMP"'/rd2.out; wc -l < '"$TMP"'/rd2.out'
run read_raw 0 '[a\b c]' 'echo '\''a\b c'\'' > '"$TMP"'/bs; read -r x < '"$TMP"'/bs; echo "[$x]"'
run read_no_raw 0 '[ab c]' 'echo '\''a\b c'\'' > '"$TMP"'/bs; read x < '"$TMP"'/bs; echo "[$x]"'
run export_p 0 '1' 'FOO=bar; export FOO; export -p > '"$TMP"'/exp; grep -c "^export FOO=bar$" '"$TMP"'/exp'
run lineno_lines 0 '1
2' 'echo $LINENO
echo ${LINENO}'
run lineno_func 0 '2' 'f() {
 echo $LINENO
}
f'
run status_andor_pipe 0 '1
0
0
1
1' 'false && echo x; echo $?; true || echo y; echo $?; false | true; echo $?; true | false; echo $?; false | false; echo $?'

# Lot base Unix next (0.1.804): here-documents and [[ ]].
run heredoc_basic 0 'hello
world' 'cat <<EOF
hello
world
EOF'
run heredoc_expand 0 'val!' 'x=val; cat <<EOF
$x!
EOF'
run heredoc_quoted 0 '$x!' 'x=val; cat <<\EOF
$x!
EOF'
run heredoc_strip 0 'a
b' 'cat <<-EOF
	a
	b
	EOF'
run heredoc_two 0 'one
two' 'cat <<A; cat <<B
one
A
two
B'
run heredoc_stdin 0 '3' 'cat <<EOF | wc -l
l1
l2
l3
EOF'
run dbracket_pattern 0 'yes
no' 'x=abc; if [[ $x == a* ]]; then echo yes; fi; if [[ $x == "z*" ]]; then echo yes; else echo no; fi'
run dbracket_logic 0 'both
not' 'x=5; if [[ $x -eq 5 && -n "$x" ]]; then echo both; fi; if [[ ! ( $x -lt 3 || $x -gt 9 ) ]]; then echo not; fi'
run dbracket_ne 0 'diff' '[[ abc != def ]] && echo diff'
run dbracket_unary 0 'file
empty' 'f=/tmp/wc_db_$$; printf x > "$f"; [[ -f "$f" && -s "$f" ]] && echo file; rm -f "$f"; e=; [[ -z "$e" ]] && echo empty'
run dbracket_status 0 '1
0
2' '[[ 1 -eq 2 ]]; echo $?; [[ 1 -eq 1 ]]; echo $?; [[ a -bogus c ]]; echo $?'

# ---- 0.1.819 : shell POSIX, variables, boucles, case, redirections ----
run shell_zero 0 'ok' 'case "$0" in *sh) echo ok;; *) echo bad;; esac'
run while_read_file 0 'Ra
Rb' 'printf "a\nb\n" > '"$TMP"'/wf; while read l; do echo R$l; done < '"$TMP"'/wf'
run if_and_or 0 'andok
orok
elseok' 'if true && [ 1 = 1 ]; then echo andok; fi; if false || true; then echo orok; fi; if false && true; then echo bad; else echo elseok; fi'
run redir_append 0 'first
second' 'echo first > '"$TMP"'/ra; echo second >> '"$TMP"'/ra; cat '"$TMP"'/ra'
run redir_merge_pipe 0 'OUT' '{ echo out; cat /nonexistent_zzz; } 2>&1 | head -n 1 | tr a-z A-Z'
run pipe_multi3 0 'A B' 'printf "a b\n" | tr a-z A-Z | tr " " ":" | tr ":" " "'
run for_and_case 0 'one:A
two:B' 'for w in one two; do case $w in one) echo "$w:A";; *) echo "$w:B";; esac; done'
run positional_at 0 '2|a b|c|' 'f() { echo "$#|$1|$2|$3"; }; f "a b" c'

run dbracket_regex 0 'yes
no
lit
re' 'if [[ abc123 =~ ^[a-z]+[0-9]+$ ]]; then echo yes; fi; if [[ abc =~ ^[0-9]+$ ]]; then echo bad; else echo no; fi; if [[ "a.c" =~ "a.c" ]]; then echo lit; fi; if [[ abc =~ a.c ]]; then echo re; fi'

out=$(PATH=/usr/bin:/bin "$SH" -c 'times' </dev/null 2>"$TMP/err")
st=$?
n=$(printf '%s\n' "$out" | wc -l)
if [ "$st" = 0 ] && [ "$n" = 2 ] && printf '%s\n' "$out" | grep -q 'm[0-9]*\.[0-9][0-9][0-9]s [0-9]*m[0-9]*\.[0-9][0-9][0-9]s'; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL times: status=$st lines=$n out=[$out]"
fi

# interactive-style stdin: script on stdin
out=$(printf 'echo stdin-ok\nexit 0\n' | PATH=/usr/bin:/bin "$SH" 2>"$TMP/err")
st=$?
if [ "$st" = 0 ] && [ "$out" = "stdin-ok" ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1))
    echo "FAIL stdin_script: status=$st out=[$out]"
fi

# ---- 0.1.823 : command -v, type, test/[ unary & comparisons, kill signals ---
run command_v_builtin 0 'echo' 'command -v echo'
run command_v_path 0 'yes' 'test -x "$(command -v ls)" && echo yes'
run command_v_missing 1 '' 'command -v wc_no_such_cmd_xyz'
run type_builtin_ok 0 'yes' 'type true | grep -q "is " && echo yes'
run bracket_d 0 'yes' '[ -d /tmp ] && echo yes'
run bracket_e 0 'yes' '[ -e /etc/passwd ] && echo yes'
run bracket_f 0 'yes' '[ -f /etc/passwd ] && echo yes'
run bracket_z_n 0 'yes' 'e=; [ -z "$e" ] && [ -n x ] && echo yes'
run bracket_rwx 0 'yes' 'f=/tmp/wc_sh_perm_$$; printf x > "$f"; chmod 755 "$f"; [ -r "$f" ] && [ -w "$f" ] && [ -x "$f" ] && echo yes; rm -f "$f"'
run bracket_notx 1 '' 'f=/tmp/wc_sh_perm2_$$; printf x > "$f"; chmod 644 "$f"; [ -x "$f" ]; r=$?; rm -f "$f"; exit $r'
run bracket_cmp 0 'yes' '[ 1 -eq 1 ] && [ 1 -ne 2 ] && [ 1 -lt 2 ] && [ 2 -le 2 ] && [ 3 -gt 2 ] && [ 3 -ge 3 ] && [ abc = abc ] && [ abc != abd ] && echo yes'
run kill_default_term 0 '143' 'o=$(sleep 30 & p=$!; kill "$p"; wait "$p"; echo $?); echo "$o" | tail -n 1'
run kill_15 0 '143' 'o=$(sleep 30 & p=$!; kill -15 "$p"; wait "$p"; echo $?); echo "$o" | tail -n 1'
run kill_TERM 0 '143' 'o=$(sleep 30 & p=$!; kill -TERM "$p"; wait "$p"; echo $?); echo "$o" | tail -n 1'
run kill_9 0 '137' 'o=$(sleep 30 & p=$!; kill -9 "$p"; wait "$p"; echo $?); echo "$o" | tail -n 1'
run kill_KILL 0 '137' 'o=$(sleep 30 & p=$!; kill -KILL "$p"; wait "$p"; echo $?); echo "$o" | tail -n 1'
run kill_ignored 0 'alive' 'trap "" TERM; kill -TERM $$; echo alive'

# ---- 0.1.830 : jobs -l, suspension/reprise, |&, >&2, logout ---------------
ck() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
run logout_builtin 0 'bye' 'echo bye; logout'
run pipe_both 0 'err' '{ echo out; echo err >&2; } |& grep err'
run pipe_both_both 0 'out|err|' '{ echo out; echo err >&2; } |& tr "\n" "|"'
run stderr_to_stdout_redirect 0 'E' 'x=$(echo E 2>&1 >&2); echo "$x"'
run out_to_err_redirect 0 'E' 'echo E 2>'"$TMP"'/oe >&2; cat '"$TMP"'/oe'
run gt2_stdout_err 0 'E' 'x=$(echo E 2>&1 >&2); echo "$x"'
run redir_err_file 0 'err' 'echo err 2>'"$TMP"'/ef >&2; cat '"$TMP"'/ef'
run tee_in_pipe 0 'HI
hi' 'echo hi | tee '"$TMP"'/tf | tr a-z A-Z; cat '"$TMP"'/tf'
run pipefail_off 0 '0' 'false | true; echo $?'
run pipefail_on 0 '1' 'set -o pipefail; false | true; echo $?'
run pipefail_ok 0 '0' 'set -o pipefail; true | true; echo $?'
run pipe_status_last 0 '1' 'true | false; echo $?'
run wait_dollar_bang 0 '0' 'o=$(sleep 0.1 & a=$!; wait "$a"; echo $?); echo "$o" | tail -n 1'
run wait_second 0 '0' 'o=$(sleep 0.1 & b=$!; wait "$b"; echo $?); echo "$o" | tail -n 1'
run bg_job_table 0 'ok' 'x=$(sleep 30 & p=$!; o=$(jobs); kill "$p"; wait "$p" >/dev/null 2>&1; echo "$o" | grep Running >/dev/null && echo "$o" | grep sleep >/dev/null && echo ok || echo bad); echo "$x" | tail -n 1'

out=$(PATH=/usr/bin:/bin "$SH" -c 'sleep 30 & echo P=$!; jobs -l; kill "$!"; wait "$!" >/dev/null 2>&1; true' </dev/null 2>"$TMP/err")
pid=$(printf '%s\n' "$out" | sed -n 's/^P=//p')
jobline=$(printf '%s\n' "$out" | grep '^\[1\].*Running')
ck jobs_l_pid "$(printf '%s\n' "$jobline" | awk '{print $2}')" "$pid"
ck jobs_l_state "$(printf '%s\n' "$jobline" | awk '{print $3}')" "Running"
ck jobs_l_cmd "$(printf '%s\n' "$jobline" | grep -c 'sleep 30')" "1"

out=$(PATH=/usr/bin:/bin "$SH" -c 'sleep 30 & p=$!; sleep 0.2; kill -TSTP %1; sleep 0.2; echo A; jobs -l; bg %1; sleep 0.1; echo B; jobs -l; kill -KILL %1; wait %1 >/dev/null 2>&1; true' </dev/null 2>"$TMP/err")
ck stopped_state "$(printf '%s\n' "$out" | awk '/^A$/{f=1;next} /^B$/{f=0} f && /^\[1\]/{print $3; exit}')" "Stopped"
ck bg_resumed "$(printf '%s\n' "$out" | awk '/^B$/{f=1;next} f && /^\[1\]/{print $3; exit}')" "Running"

out=$(PATH=/usr/bin:/bin "$SH" -c 'sleep 0.5 & p=$!; sleep 0.1; kill -TSTP %1; sleep 0.1; fg %1; echo fgrc=$?' </dev/null 2>"$TMP/err")
ck fg_resume_rc "$(printf '%s\n' "$out" | sed -n 's/^fgrc=//p')" "0"

# ---- 0.1.848 : nounset, $- and set +u ------------------------------------
run nounset_unset 1 '' 'set -u; echo $NOPE'
run nounset_brace 1 '' 'set -u; echo ${NOPE}'
run nounset_default 0 'ok' 'set -u; echo ${NOPE:-ok}'
run nounset_off 0 'u:ok' 'set -u; a=$-; set +u; NOPE=ok; echo "$a:$NOPE"'
run dash_flags 0 'eu' 'set -e; set -u; echo "$-"'
run nounset_opt 1 '' 'set -o nounset; echo $NOPE'
run nounset_opt_off 0 'ok' 'set -o nounset; set +o nounset; NOPE=ok; echo "$NOPE"'

# ---- 0.1.860 : parameter expansion, here-doc/here-string, real traps ----
run param_substr 0 'cdef' 'v=abcdef; echo "${v:2}"'
run param_substr_len 0 'cde' 'v=abcdef; echo "${v:2:3}"'
run param_substr_neg 0 'ef' 'v=abcdef; echo "${v: -2}"'
run param_substr_neg_len 0 'bcde' 'v=abcdef; echo "${v:1:-1}"'
run param_substr_pos 0 'b c' 'set -- a b c d; echo "${@:2:2}"'
run param_len_star 0 '2 2' 'set -- a b; echo "${#*}" "${#@}"'
run star_ifs_quoted 0 'a:b:c' 'IFS=:; set -- a b c; echo "$*"'
run star_ifs_unquoted 0 '[a][b][c]' 'IFS=:; set -- a b c; printf "[%s]" $*; echo'
run arith_shift 0 '16 4' 'echo $((1<<4)) $((16>>2))'
run glob_path_component 0 '2' 'mkdir -p '"$TMP"'/gp/a '"$TMP"'/gp/b; : > '"$TMP"'/gp/a/x.txt; : > '"$TMP"'/gp/b/x.txt; echo '"$TMP"'/gp/*/x.txt | wc -w'
run fd_dup_3 0 'done' 'echo out 3>&1 1>/dev/null; echo done'
run subshell_exit_trap 0 'hi
SUBEXIT
done' '(trap "echo SUBEXIT" EXIT; echo hi); echo done'
run subshell_exit_trap_code 0 'E
rc=2' '(trap "echo E" EXIT; exit 2); echo rc=$?'
run trap_term_real 0 'TERM
AFTER' 'trap "echo TERM" TERM; kill -TERM $$; echo AFTER'
run trap_int_real 0 'INT
AFTER' 'trap "echo INT" INT; kill -INT $$; echo AFTER'
run trap_ignore 0 'ALIVE' 'trap "" TERM; kill -TERM $$; echo ALIVE'
run trap_reset 143 '' 'trap "echo T" TERM; trap - TERM; kill -TERM $$; echo ALIVE'
run trap_exit_multi 0 'A
B' 'trap "echo A; echo B" EXIT; exit 0'
run heredoc_cmdsub 0 '[hi-3]' 'x=$(cat <<EOF
$(echo hi)-$((1+2))
EOF
); echo "[$x]"'
run herestring_expand 0 'hello world ok' 'x=world; cat <<<"hello $x $(echo ok)"'
run herestring_pipe 0 'ABC' 'cat <<<"abc" | tr a-z A-Z'

# ---- 0.1.868 : classes POSIX/UTF-8 dans les motifs et here-docs etendus ----
run sh_class_alpha_utf8 0 'oui' 'LC_ALL=fr_FR.UTF-8; case "é" in [[:alpha:]]) echo oui;; *) echo non;; esac'
run sh_class_alpha_c 0 'non' 'LC_ALL=C; case "é" in [[:alpha:]]) echo oui;; *) echo non;; esac'
run sh_class_case_upper_lower 0 'up
low' 'LC_ALL=fr_FR.UTF-8; case "Ω" in [[:upper:]]) echo up;; *) echo no;; esac; case "ж" in [[:lower:]]) echo low;; *) echo no;; esac'
run sh_class_dbracket 0 'yes
yes' 'LC_ALL=fr_FR.UTF-8; [[ "École" == [[:upper:]]* ]] && echo yes; [[ "café" == *[[:alpha:]] ]] && echo yes'
run sh_class_glob_utf8 0 '1' 'mkdir -p '"$TMP"'/cl; : > '"$TMP"'/cl/été.txt; LC_ALL=fr_FR.UTF-8; set -- '"$TMP"'/cl/[[:alpha:]]*.txt; echo $#'
run sh_trim_utf8_class 0 'ét|té' 'LC_ALL=fr_FR.UTF-8; x=été; echo "${x%[[:alpha:]]}|${x#?}"'
run sh_trim_utf8_suffix_c 0 'té' 'LC_ALL=C; x=été; echo "${x#??}"'
run sh_trim_utf8_suffix_utf8 0 'é' 'LC_ALL=fr_FR.UTF-8; x=été; echo "${x#??}"'
printf 'x' > /dev/null
big=$(awk 'BEGIN { s=""; for (i=0; i<5000; i++) s = s "x"; print s }')
run heredoc_long_5000 0 '5001' 'cat <<EOF | wc -c
'"$big"'
EOF'
hd20=''
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    hd20="${hd20}cat <<EOF
body$i
EOF
"
done
hd20want=''
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    hd20want="${hd20want}body$i
"
done
hd20want=${hd20want%?}
run heredoc_20_bodies 0 "$hd20want" "$hd20"

# ---- 0.1.871 : shell POSIX, expansions, redirections, divergences ----
run sh_param_empty_unquoted 0 '2|y|x' 'u=; v=abc; set -- ${u} ${v:+y} ${u:+y} ${u-x} ${u+x} $u; echo "$#|$1|$2"'
run sh_param_word_ops 0 'x||x|||x|x|' 'unset u; v=; echo "${u-x}|${u+x}|${u:-x}|${u:+x}|${v-x}|${v+x}|${v:-x}|${v:+x}"'
run sh_tilde 0 '/home/test
/home/test/x
/root
/home/test/y' 'HOME=/home/test; echo ~; echo ~/x; echo ~root; x=~/y; echo $x'
run sh_read_escape 0 '[a b][c]' 'printf '\''a\134 b c\n'\'' | { read x y; echo "[$x][$y]"; }'
run sh_read_cont 0 '[abcd][ef]' 'printf '\''ab\134\ncd ef\n'\'' | { read x y; echo "[$x][$y]"; }'
run sh_read_ifs 0 '[x][y:z]' 'printf '\''x:y:z\n'\'' | { IFS=: read a b; echo "[$a][$b]"; }'
run sh_noglob 0 'a.txt b.txt
*
f
a.txt b.txt' 'mkdir -p '"$TMP"'/ng; : > '"$TMP"'/ng/a.txt; : > '"$TMP"'/ng/b.txt; cd '"$TMP"'/ng; echo *; set -f; echo *; echo $-; set +f; echo *'
run sh_fd3_exec 0 'out' 'exec 3>'"$TMP"'/fd3; echo out >&3; exec 3>&-; cat '"$TMP"'/fd3'
run sh_clobber 0 'new' 'echo old >'"$TMP"'/clobberfile; echo new >|'"$TMP"'/clobberfile; cat '"$TMP"'/clobberfile'
run sh_arith_div0 2 '' 'echo $((1/0)); echo after'
run sh_param_q 2 '' 'unset v; echo ${v:?oops}; echo after'
run sh_cd_err 0 'rc=2' 'cd /nonexistent_xyz 2>/dev/null; echo rc=$?'
run sh_cmdsub_case 0 'A' 'r=$(case x in x) echo A;; *) echo O;; esac); echo $r'
xout=$(PATH=/usr/bin:/bin "$SH" -c 'set -x; echo hi' 2>"$TMP/xerr" </dev/null); xst=$?
if [ "$xst" = 0 ] && [ "$xout" = hi ] && [ "$(cat "$TMP/xerr")" = '+ echo hi' ]; then
    pass=$((pass + 1))
else
    fail=$((fail + 1)); echo "FAIL sh_xtrace: status=$xst out=[$xout] err=[$(cat "$TMP/xerr")]"
fi

# ---- 0.1.894 : parametres speciaux, quoting, $@, glob, trap, here-doc ----
run sh_special_brace_q 0 '1' 'false; echo ${?}'
run sh_special_brace_q_prev 0 '1' 'false; (exit 1); echo ${?}'
run sh_special_brace_pid 0 'same' 'p=${$}; q=$$; if [ "$p" = "$q" ]; then echo same; fi'
run sh_special_pid_subshell 0 'same' 'p=$$; q=$(echo $$); (echo $$ > '"$TMP"'/pid2); read s < '"$TMP"'/pid2; if [ "$p" = "$q" ] && [ "$p" = "$s" ]; then echo same; fi'
run sh_special_brace_bang 0 'empty' 'set -- a b c; echo ${#}|${#?}|${#-}; [ -z "${!}" ] && echo empty'
run sh_special_brace_hash_len 0 '1' 'false; echo ${#?}'
run sh_brace_dash_flags 0 'x' 'set -x; r=${-}; set +x; case $r in *x*) echo x;; esac'
run sh_default_quoted 0 '[a b]' 'unset u; printf "[%s]" ${u:-"a b"}; echo'
run sh_default_squoted 0 '[a b]' 'unset u; printf "[%s]" ${u:-'\''a b'\''}; echo'
run sh_default_mixed 0 '[a][bc de]' 'unset u; printf "[%s]" ${u:-a b"c d"e}; echo'
run sh_default_prefix 0 '[xa][by]' 'unset u; printf "[%s]" x${u:-a b}y; echo'
run sh_default_tilde_quoted 0 '~' 'unset u; echo "${u:-~}"'
run sh_default_tilde_unquoted 0 '/home/test' 'unset u; HOME=/home/test; echo ${u:-~}'
run sh_at_unquoted_split 0 '[a][b][c][d]' 'set -- "a b" "c d"; printf "[%s]" $@; echo'
run sh_at_unquoted_concat 0 '[xa][b][c][dy]' 'set -- "a b" "c d"; printf "[%s]" x$@y; echo'
run sh_at_unquoted_empty 0 '[a]' 'set -- a ""; printf "[%s]" $@; echo'
run sh_glob_var 0 'a.txt b.txt' 'mkdir -p '"$TMP"'/g2; : > '"$TMP"'/g2/a.txt; : > '"$TMP"'/g2/b.txt; cd '"$TMP"'/g2; v="*.txt"; echo $v'
run sh_glob_var_quoted 0 '*.txt' 'mkdir -p '"$TMP"'/g2; : > '"$TMP"'/g2/a.txt; cd '"$TMP"'/g2; v="*.txt"; echo "$v"'
run sh_glob_default 0 'a.txt b.txt' 'mkdir -p '"$TMP"'/g2; : > '"$TMP"'/g2/a.txt; : > '"$TMP"'/g2/b.txt; cd '"$TMP"'/g2; unset u; echo ${u:-*.txt}'
run sh_substr_arith_var 0 'cde' 'v=abcdef; i=2; n=3; echo "${v:$i:$n}"'
run sh_trap_list 0 'trap -- '\''echo E'\'' EXIT
trap -- '\''echo T'\'' TERM' 'trap "echo E" EXIT; trap "echo T" TERM; trap; trap - EXIT'
run sh_trap_list_ignore 0 'trap -- '\'''\'' INT' 'trap "" INT; trap'
run sh_trap_exit_override 5 '' 'trap "exit 5" EXIT; exit 0'
run sh_trap_exit_mix 5 'E' 'trap "echo E; exit 5" EXIT; exit 3'
run sh_trap_subshell_reset 0 'hi
P' 'trap "echo P" EXIT; (echo hi)'
run sh_trap_subshell_term 0 'alive
T' 'trap "echo T" TERM; (kill -TERM $$; echo alive)'
run sh_trap_sig_prefix 0 'T
ok' 'trap "echo T" SIGTERM; kill -TERM $$; echo ok'
run sh_heredoc_cmdsub_case 0 'ok' 'cat <<EOF
$(case x in x) echo ok;; esac)
EOF'
run sh_heredoc_cmdsub_case_nested 0 'ok' 'r=$(cat <<EOF
$(case x in x) echo ok;; esac)
EOF
); echo "$r"'
run sh_heredoc_cmdsub_quote 0 'a)b' 'cat <<EOF
$(echo "a)b")
EOF'
run sh_heredoc_nested_brace 0 'a}b' 'cat <<EOF
${x:-"a}b"}
EOF'
run sh_herestring_many 0 'x' 'i=0; while [ $i -lt 300 ]; do read v <<< x; i=$((i + 1)); done; echo "$v"'

# ---- 0.1.913 : alias effective, export enfant, set/unset, fonctions, ~ ----
run alias_changes_command 0 'ALIAS-LS /definitely_missing' "alias ls='echo ALIAS-LS'; ls /definitely_missing"
run alias_list_all 0 "z='echo Z'" "alias z='echo Z'; alias"
run alias_unalias_list 0 '' "alias z='echo Z'; unalias z; alias"
run export_child_env 0 'WC_CHILD=visible' 'export WC_CHILD=visible; env | grep "^WC_CHILD=visible$"'
run set_lists_var 0 'X=1' 'X=1; set | grep "^X=1$"'
run unset_var 0 'gone' 'V=1; unset V; echo "${V-gone}"'
run function_echo_args 0 'FUNC-ok two' 'greet() { echo FUNC-$1 $2; }; greet ok two'
run tilde_cd_home 0 'homeok' 'HOME='"$TMP"'/th2; mkdir -p "$HOME"; cd ~; echo homeok'
run tilde_ls_home 0 'tf' 'HOME='"$TMP"'/th3; mkdir -p "$HOME"; : > "$HOME"/tf; ls ~'
run tilde_redirect_home 0 'ok' 'HOME='"$TMP"'/th4; mkdir -p "$HOME"; echo ok > ~/f; cat ~/f'

# Differential check against the host /bin/sh (dash) on POSIX cases.
if [ -x /bin/sh ]; then
    for scr in \
        'set -- "a b" c; printf "%s|%s\n" "$#" "$*"' \
        'IFS=:; set -- a b c; echo "$*"' \
        'trap "echo bye" EXIT; echo hi; exit 3' \
        'cat <<EOF
$x-$((2+3))
EOF' \
        'rm -rf /tmp/wc_diffglob; mkdir -p /tmp/wc_diffglob; : > /tmp/wc_diffglob/a.txt; : > /tmp/wc_diffglob/b.log; echo /tmp/wc_diffglob/*.txt; rm -rf /tmp/wc_diffglob'; do
        a=$(PATH=/usr/bin:/bin /bin/sh -c "$scr" </dev/null 2>&1); ra=$?
        b=$(PATH=/usr/bin:/bin "$SH" -c "$scr" </dev/null 2>&1); rb=$?
        if [ "$a" = "$b" ] && [ "$ra" = "$rb" ]; then pass=$((pass + 1));
        else fail=$((fail + 1)); echo "FAIL diff_sh: [$scr] dash=[$a]/$ra sh=[$b]/$rb"; fi
    done
fi

echo "sh host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
