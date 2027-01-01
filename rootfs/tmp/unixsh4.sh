#!/bin/sh
# WindClone shell interactive check (0.1.917): validates the side effects and
# numbered history left by the fixed keystroke sequence of scenario unixsh4
# (middle edit, history arrows, Ctrl+R preview, !-2, option completion).
cd /tmp || exit 1
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "unixsh4: $name ok"
        ok=$((ok + 1))
    else
        echo "unixsh4: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}

read b < wc_unixsh4_b
check copied_file "$b" data
check hist_world "$(grep -c '^    5  echo world$' wc_unixsh4_hist)" 1
check hist_world_ok "$(grep -c '^    6  echo world ok$' wc_unixsh4_hist)" 1
check hist_beta "$(grep -c '^    7  echo beta_two$' wc_unixsh4_hist)" 1
check hist_bang_minus_2 "$(grep -c '^    8  echo world ok$' wc_unixsh4_hist)" 1
check hist_option_completion \
    "$(grep -c '^    9  cp --recursive /tmp/wc_unixsh4_a /tmp/wc_unixsh4_b$' wc_unixsh4_hist)" 1

if [ "$bad" = 0 ]; then
    echo "unixsh4: ALL OK ($ok checks)"
else
    echo "unixsh4: $bad FAILURES"
    exit 1
fi
