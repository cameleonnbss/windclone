#!/bin/sh
# WindClone job-control check (0.1.919): validates the files and numbered
# history left by the fixed unixjobs sequence (background jobs, jobs states,
# Ctrl+Z stop, bg/fg, kill %job, wait codes, nohup/disown).
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixjobs: $name ok"
        ok=$((ok + 1))
    else
        echo "unixjobs: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
check_file() {
    name=$1 path=$2 want=$3
    if [ -r "$path" ]; then
        read got < "$path"
    else
        got="<missing>"
    fi
    check "$name" "$got" "$want"
}
check_grep() {
    name=$1 want=$2; shift 2
    got=$(grep -F -c "$@" 2>/dev/null)
    check "$name" "$got" "$want"
}

check_file fg_file /tmp/wc_unixjobs_fg fg_done
check_file nohup_survives /tmp/wc_unixjobs_surv survived
check_grep fg_no_job_msg 1 'sh: fg: %1: no such job' /tmp/wc_unixjobs_err

# jobs while both background tasks run
check_grep jobs1_job1 1 '[1] Running' /tmp/wc_unixjobs_jobs1
check_grep jobs1_job2 1 '[2] Running' /tmp/wc_unixjobs_jobs1
check_grep jobs1_cmd 1 'sleep 30' /tmp/wc_unixjobs_jobs1
# Done is reported once, then the completed job is gone
check_grep jobs2_running 1 '[1] Running' /tmp/wc_unixjobs_jobs_after_done
check_grep jobs2_done_gone 0 '[2]' /tmp/wc_unixjobs_jobs_after_done
# Stopped foreground job and bg/fg states
check_grep jobs_stopped 1 '[2] Stopped' /tmp/wc_unixjobs_jobs_stopped
check_grep jobs_stopped_running 1 '[1] Running' /tmp/wc_unixjobs_jobs_stopped
check_grep jobs_bg 1 '[2] Running' /tmp/wc_unixjobs_jobs_bg
# every task was removed at the end; disown removes without a trace
check_grep jobs_empty 0 ']' /tmp/wc_unixjobs_jobs_empty
check_grep jobs_disown 0 ']' /tmp/wc_unixjobs_jobs_disown

# numbered history proves the exact interactive lines and builtins used
h=/tmp/wc_unixjobs_hist
check_grep hist_bg1 1 'sleep 30 &' "$h"
check_grep hist_bg2 1 'sleep 3; exit 7' "$h"
check_grep hist_wait2 1 'wait %2; echo wait2=$?' "$h"
check_grep hist_done_job 1 'sleep 0.3' "$h"
check_grep hist_after_done 1 'jobs > /tmp/wc_unixjobs_jobs_after_done' "$h"
check_grep hist_bg 1 'bg %2' "$h"
check_grep hist_fg2 1 'fg %2; echo fg2=$?' "$h"
check_grep hist_kill1 1 'kill %1' "$h"
check_grep hist_wait1 1 'wait %1; echo kill1=$?' "$h"
check_grep hist_fg_missing 1 'fg %1 2> /tmp/wc_unixjobs_err' "$h"
check_grep hist_disown 1 'disown %1' "$h"
check_grep hist_nohup 1 'nohup sh -c' "$h"
check_grep hist_hup 1 'kill -HUP "$p"' "$h"

if [ "$bad" = 0 ]; then
    echo "unixjobs: ALL OK ($ok checks)"
else
    echo "unixjobs: $bad FAILURES"
    exit 1
fi
