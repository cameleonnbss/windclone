#!/bin/sh
# WindClone multiprocesseur (0.1.910), preuve QEMU -smp 2.
# Verifie que /proc/cpuinfo annonce les deux coeurs reels, leurs APIC ID,
# et que le noyau a bien reveille l'AP (le log serie est controle par le
# scenario QEMU : cpus=2, apic 1 online, contention 10 000 pages ok).
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "smp2: $name ok"
        ok=$((ok + 1))
    else
        echo "smp2: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
cat /proc/cpuinfo > /tmp/smp2.ci
n=$(grep -c '^processor' /tmp/smp2.ci)
check processors "$n" 2
check processor_ids "$(grep '^processor' /tmp/smp2.ci | tr -d ' \t' | tr '\n' ',')" "processor:0,processor:1,"
check siblings "$(grep -c '^siblings' /tmp/smp2.ci)" 2
check siblings_value "$(grep '^siblings' /tmp/smp2.ci | tr -d ' \t' | sort -u)" "siblings:2"
check cpu_cores "$(grep '^cpu cores' /tmp/smp2.ci | tr -d ' \t' | sort -u)" "cpucores:2"
check apic_ids "$(grep '^apicid' /tmp/smp2.ci | tr -d ' \t' | tr '\n' ',')" "apicid:0,apicid:1,"
check nproc "$(/bin/nproc)" 2
if [ $bad = 0 ]; then
    echo "smp2: ALL OK ($ok checks)"
else
    echo "smp2: $bad FAILURES"
    exit 1
fi
