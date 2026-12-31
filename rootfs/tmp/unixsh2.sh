#!/bin/sh
# WindClone POSIX shell check (0.1.800): getopts, trap EXIT/INT, times,
# umask, ulimit, read -d/-r, export -p, LINENO and $? after &&/||/pipeline.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixsh2: $name ok"
        ok=$((ok + 1))
    else
        echo "unixsh2: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

# --- getopts: positional parameters, explicit args, cluster, silent errors.
set -- -a -b val -c
res=
while getopts "ab:c" o; do
    res="$res$o=${OPTARG-}|"
done
check getopts_pos "$res" "a=|b=val|c=|"
check getopts_ind "$OPTIND" 5

OPTIND=1
res=
while getopts ":xb:" o -x -b val -q; do
    res="$res$o=${OPTARG-}|"
done
check getopts_explicit "$res" "x=|b=val|?=q|"
check getopts_explicit_ind "$OPTIND" 5

set -- -abval -c
OPTIND=1
res=
while getopts "ab:c" o; do
    res="$res$o=${OPTARG-}|"
done
check getopts_cluster "$res" "a=|b=val|c=|"
check getopts_cluster_ind "$OPTIND" 3

# --- trap EXIT (status kept) and INT (handler runs after a real signal).
sh -c 'trap "echo bye" EXIT; exit 3' > /tmp/unixsh2_trap.out
trc=$?
check trap_exit_rc "$trc" 3
check trap_exit_out "$(cat /tmp/unixsh2_trap.out)" bye

sh -c 'trap "echo caught" INT; kill -INT $$; echo after' > /tmp/unixsh2_int.out
irc=$?
tr '\n' ',' < /tmp/unixsh2_int.out > /tmp/unixsh2_int.flat
check trap_int_rc "$irc" 0
check trap_int_out "$(cat /tmp/unixsh2_int.flat)" "caught,after,"

# --- times: two lines, user/sys format for shell and children.
times > /tmp/unixsh2_times
tlines=$(wc -l < /tmp/unixsh2_times)
check times_lines "$tlines" 2
check times_format "$(grep -c 'm.*s .*m.*s' /tmp/unixsh2_times)" 2

# --- umask: printed mask and effect on a new file.
umask 027
check umask_output "$(umask)" 0027
umask 077
echo x > /tmp/unixsh2_umask
check umask_file_mode "$(stat -c '%a' /tmp/unixsh2_umask)" 600
umask 022

# --- ulimit: query, set in KB, reset to unlimited, reject bad input.
ulimit -v 2048
check ulimit_set "$(ulimit -v)" 2048
ulimit -v unlimited
check ulimit_unlimited "$(ulimit -v)" unlimited
ulimit -v abc > /tmp/unixsh2_ul.out 2> /tmp/unixsh2_ul.err
ulrc=$?
check ulimit_bad_rc "$ulrc" 1
check ulimit_bad_msg "$(cat /tmp/unixsh2_ul.err)" "sh: ulimit: abc: invalid limit"

# --- read -d DELIM (keeps newlines inside the value) and read -r.
printf 'alpha:beta' > /tmp/unixsh2_rd
read -d : ra < /tmp/unixsh2_rd
check read_delim "$ra" alpha
printf 'one\ntwo:three' > /tmp/unixsh2_rd2
read -d : rb < /tmp/unixsh2_rd2
echo "$rb" > /tmp/unixsh2_rb.out
check read_delim_newline "$(wc -l < /tmp/unixsh2_rb.out)" 2

echo 'a\b c' > /tmp/unixsh2_bs
read -r rx < /tmp/unixsh2_bs
check read_raw "$rx" 'a\b c'
read ry < /tmp/unixsh2_bs
check read_no_raw "$ry" 'ab c'

# --- export -p lists exported variables in NAME=value form.
FOO=bar
export FOO
export -p > /tmp/unixsh2_exp
check export_p "$(grep -c '^export FOO=bar$' /tmp/unixsh2_exp)" 1

# --- LINENO in a script and inside a function body.
echo 'echo $LINENO' > /tmp/unixsh2_ln.sh
echo 'echo ${LINENO}' >> /tmp/unixsh2_ln.sh
sh /tmp/unixsh2_ln.sh > /tmp/unixsh2_ln.out
check lineno_line1 "$(head -n 1 /tmp/unixsh2_ln.out)" 1
check lineno_line2 "$(tail -n 1 /tmp/unixsh2_ln.out)" 2

echo 'f() {' > /tmp/unixsh2_lnf.sh
echo ' echo $LINENO' >> /tmp/unixsh2_lnf.sh
echo '}' >> /tmp/unixsh2_lnf.sh
echo 'f' >> /tmp/unixsh2_lnf.sh
sh /tmp/unixsh2_lnf.sh > /tmp/unixsh2_lnf.out
check lineno_func "$(cat /tmp/unixsh2_lnf.out)" 2

# --- $? after &&, || and pipelines (last pipeline command status).
false && true
check status_and_skip "$?" 1
true || false
check status_or_skip "$?" 0
false && echo NO > /tmp/unixsh2_no
check status_and_no_file "$(cat /tmp/unixsh2_no 2> /dev/null)" ""
false | true
check status_pipe_false_true "$?" 0
true | false
check status_pipe_true_false "$?" 1
false | false
check status_pipe_false_false "$?" 1
false || true
check status_or_run "$?" 0
true && false
check status_and_run "$?" 1

# --- nounset, $- and set +u (0.1.848).
sh -c 'set -u; echo $UNIXSH2_UNSET' > /tmp/unixsh2_ns.out 2> /tmp/unixsh2_ns.err
nsrc=$?
check nounset_rc "$nsrc" 1
check nounset_msg "$(grep -c 'parameter not set' /tmp/unixsh2_ns.err)" 1
sh -c 'set -u; echo ${UNIXSH2_UNSET:-ok}' > /tmp/unixsh2_nsd.out
check nounset_default "$(cat /tmp/unixsh2_nsd.out)" ok
sh -c 'set -u; a=$-; set +u; echo "$a:$UNIXSH2_UNSET"' > /tmp/unixsh2_nso.out
check nounset_off "$(cat /tmp/unixsh2_nso.out)" "u:"
check dash_flags "$(sh -c 'set -e; set -u; echo "$-"')" eu
/bin/rm -f /tmp/unixsh2_ns.out /tmp/unixsh2_ns.err /tmp/unixsh2_nsd.out /tmp/unixsh2_nso.out

if [ "$bad" = 0 ]; then
    echo "unixsh2: ALL OK ($ok checks)"
else
    echo "unixsh2: $bad FAILURES"
    exit 1
fi
