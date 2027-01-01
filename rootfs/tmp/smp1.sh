#!/bin/sh
# WindClone multiprocesseur (0.1.910), preuve QEMU -smp 1 : le meme noyau
# demarre en mode uniprocesseur, /proc/cpuinfo annonce un seul coeur et le
# test de contention local reste vert.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "smp1: $name ok"
        ok=$((ok + 1))
    else
        echo "smp1: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
cat /proc/cpuinfo > /tmp/smp1.ci
check processors "$(grep -c '^processor' /tmp/smp1.ci)" 1
check siblings "$(grep '^siblings' /tmp/smp1.ci | tr -d ' \t')" "siblings:1"
check apicid "$(grep '^apicid' /tmp/smp1.ci | tr -d ' \t')" "apicid:0"
check nproc "$(/bin/nproc)" 1
if [ $bad = 0 ]; then
    echo "smp1: ALL OK ($ok checks)"
else
    echo "smp1: $bad FAILURES"
    exit 1
fi
