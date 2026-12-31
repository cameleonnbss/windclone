#!/bin/sh
# WindClone background jobs, signals and pipelines self-test (0.1.676).
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "bgjobs: $name ok"
        ok=$((ok + 1))
    else
        echo "bgjobs: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

# background job, $!, jobs builtin, wait and exit status
(sleep 5; echo bg-done > /tmp/bg_out) &
pid=$!
case "$pid" in
    ""|0) r=bad;;
    *) r=ok;;
esac
check bg_pid "$r" ok
jobs > /tmp/bg_jobs.out
check jobs_running "$(grep -c 'Running' /tmp/bg_jobs.out)" 1
wait "$pid"
check wait_rc "$?" 0
check bg_output "$(cat /tmp/bg_out)" bg-done
jobs > /tmp/bg_jobs2.out
check jobs_empty "$(grep -c 'Running' /tmp/bg_jobs2.out)" 0

# background exit code preserved
sh -c 'exit 7' &
p2=$!
wait "$p2"
check bg_exit7 "$?" 7

# kill a background process by pid, then by %job
sleep 30 &
p3=$!
kill -TERM "$p3"
wait "$p3" 2>/dev/null
rc=$?
if [ $rc = 143 ] || [ $rc = 130 ] || [ $rc = 1 ] || [ $rc = 0 ]; then r=ok; else r=bad; fi
check kill_pid "$r" ok
ps > /tmp/bg_ps.out
check kill_pid_gone "$(grep -c 'sleep 30' /tmp/bg_ps.out)" 0

printf 'sleep 30 &\nkill %%1\nwait %%1\necho jobkill=$?\n' | sh > /tmp/bg_jobkill.out 2>&1
check kill_job_status "$(grep -c '^jobkill=143$' /tmp/bg_jobkill.out)" 1

# kill -l lists signal names, signals by number and name are accepted
kill -l > /tmp/bg_sig.out 2>&1
check kill_list "$(grep -c 'TERM' /tmp/bg_sig.out)" 1
sh -c 'trap "echo got-term > /tmp/bg_trap.out; exit 0" TERM; kill -TERM $$; sleep 5' &
p4=$!
wait "$p4"
check signal_term "$?" 0
check signal_trap_file "$(cat /tmp/bg_trap.out 2>/dev/null)" got-term

# fg and bg builtins: drive sh through a pipe (same job table)
printf 'sleep 1 &\njobs\nfg %%1\necho fgrc=$?\n' | sh > /tmp/bg_fg.out 2>&1
check fg_builtin_running "$(grep -c 'Running' /tmp/bg_fg.out)" 1
check fg_builtin_rc "$(grep -c '^fgrc=0$' /tmp/bg_fg.out)" 1
printf 'sleep 1 &\nbg %%1\njobs\necho bgrc=$?\n' | sh > /tmp/bg_bg.out 2>&1
check bg_builtin_running "$(grep -c 'Running' /tmp/bg_bg.out)" 2
check bg_builtin_rc "$(grep -c '^bgrc=0$' /tmp/bg_bg.out)" 1

# redirections mixed with background and pipelines
(echo out; ls /tmp/bg_nosuch_r 2>/tmp/bg_r_err) > /tmp/bg_r_out &
wait
check redir_stdout "$(cat /tmp/bg_r_out)" out
check redir_stderr "$(grep -c 'bg_nosuch_r' /tmp/bg_r_err)" 1
echo over > /tmp/bg_exist
(echo new) > /tmp/bg_exist
check redir_truncate "$(cat /tmp/bg_exist)" new
echo more >> /tmp/bg_exist
check redir_append "$(cat /tmp/bg_exist | tr '\n' ',')" "new,more,"
cat < /tmp/bg_exist > /tmp/bg_in.out
check redir_input "$(cat /tmp/bg_in.out | head -n 1)" new
(echo ignored > /tmp/bg_both) 2>&1
ls /tmp/bg_nosuch_file 2>/tmp/bg_e2 >/dev/null
check redir_err_only "$(grep -c 'bg_nosuch_file' /tmp/bg_e2)" 1

# multi-command pipeline: 4 stages
r=$(printf 'a b c\n' | cut -d' ' -f2 | tr a-z A-Z | tr -d '\n')
check pipe_4stages "$r" "B"
r=$(printf 'one two three\n' | cut -d' ' -f2 | wc -c)
check pipe_split_wc "$r" 4
r=$(printf 'x\ny\nz\n' | grep -v y | wc -l)
check pipe_grep_v "$r" 2
r=$(echo hello | sed s/hello/world/ | cut -c1-3)
check pipe_sed_cut "$r" wor

# pipeline exit status and pipefail
sh -c 'false | true'
check pipe_status "$?" 0
sh -c 'set -o pipefail; false | true'
check pipefail "$?" 1
sh -c 'exit 3 | exit 4'
check pipe_last_status "$?" 4
r=$(sh -c 'echo x | nosuchcommand' 2>/dev/null; echo $?)
check pipe_cmdnotfound "$r" 127

# background job in a pipeline writes to file after wait
(printf 'b\na\n' | tr a-z A-Z > /tmp/bg_pipe.out) &
wait
check bg_pipeline "$(tr '\n' ',' < /tmp/bg_pipe.out)" "B,A,"

# ---- 0.1.830 : |&, >&2, jobs -l, suspension, pstree/pgrep/pkill/renice ----
r=$(sh -c '{ echo out; echo err >&2; } |& grep err')
check pipe_amp "$r" err
r=$(sh -c 'x=$(echo E 2>&1 >&2); echo "$x"')
check redir_out_to_err "$r" E
r=$(printf 'hi\n' | tee /tmp/bg_tee | tr a-z A-Z)
check pipe_tee "$r" HI
check pipe_tee_file "$(cat /tmp/bg_tee 2>/dev/null)" hi
sh -c 'logout'
check logout_rc "$?" 0
printf 'sleep 30 &\nkill -TSTP %%1\nsleep 1\njobs -l\nkill %%1\n' | sh > /tmp/bg_jl.out 2>&1
check jobs_l_stopped "$(grep -c 'Stopped' /tmp/bg_jl.out)" 1
check jobs_l_sig "$(grep -c 'signal=20' /tmp/bg_jl.out)" 1
check jobs_l_pid "$(grep -c '^\[1\] [0-9][0-9]* Stopped' /tmp/bg_jl.out)" 1
pstree -p > /tmp/bg_tree.out 2>&1
check pstree_rc "$?" 0
check pstree_has_sh "$(grep -c 'sh(' /tmp/bg_tree.out)" 1
sleep 30 &
tp=$!
pgrep sleep > /tmp/bg_pgrep.out 2>&1
check pgrep_found "$(grep -c "^$tp$" /tmp/bg_pgrep.out)" 1
pgrep 'sl.*p' > /tmp/bg_pgrep_ere.out 2>&1
check pgrep_ere "$(grep -c "^$tp$" /tmp/bg_pgrep_ere.out)" 1
pgrep -l sleep > /tmp/bg_pgrep_l.out 2>&1
check pgrep_l_name "$(grep -c "^$tp sleep$" /tmp/bg_pgrep_l.out)" 1
check renice_msg "$(renice 10 "$tp" | cut -d: -f2-)" " old priority 0, new priority 3"
pkill -TERM sleep
check pkill_rc "$?" 0
wait "$tp" 2>/dev/null
check pkill_term "$?" 143
printenv USER >/dev/null 2>&1
/bin/rm -f /tmp/bg_tee /tmp/bg_jl.out /tmp/bg_tree.out /tmp/bg_pgrep.out /tmp/bg_pgrep_ere.out /tmp/bg_pgrep_l.out

if [ $bad = 0 ]; then
    echo "bgjobs: ALL OK ($ok checks)"
else
    echo "bgjobs: $bad FAILURES"
fi
