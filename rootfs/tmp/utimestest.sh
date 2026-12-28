#!/bin/sh
# WindClone timestamp self-test (0.1.699): a file extracted by tar keeps its
# exact original mtime (utimensat), tar -m/--touch keeps the current time,
# tar -p restores exact permissions with fchmod; cp -p, mv and install -p
# keep the dates too.  Started by qemu-desktop.py scenario `utimes`.
ok=0
bad=0
check() {
    name=$1 got=$2 want=$3
    if [ "$got" = "$want" ]; then
        echo "utimes: $name ok"
        ok=$((ok + 1))
    else
        echo "utimes: $name FAIL got=[$got] want=[$want]"
        bad=$((bad + 1))
    fi
}
sm() { stat "$1" | grep 'Mtime:' | cut -d: -f2 | tr -d ' '; }
pm() { stat "$1" | grep 'Mode:' | cut -d: -f2 | tr -d ' '; }
OLD=1577934245
rm -rf /tmp/utd
mkdir -p /tmp/utd/src
mkdir -p /tmp/utd/out
mkdir -p /tmp/utd/outm
mkdir -p /tmp/utd/outp
mkdir -p /tmp/utd/outq
printf 'dated content\n' > /tmp/utd/src/dated.txt
chmod 640 /tmp/utd/src/dated.txt
touch -d @$OLD /tmp/utd/src/dated.txt
mkdir -p /tmp/utd/src/ddir
chmod 750 /tmp/utd/src/ddir
printf 'inner\n' > /tmp/utd/src/ddir/inner.txt
touch -d @$OLD /tmp/utd/src/ddir/inner.txt
touch -d @$OLD /tmp/utd/src/ddir
check setup_mtime "$(sm /tmp/utd/src/dated.txt)" "$OLD"
cd /tmp/utd/src
tar -cf /tmp/utd/dates.tar dated.txt ddir
check tar_create "$?" 0

# Default extraction restores the exact date with utimensat.
tar -xf /tmp/utd/dates.tar -C /tmp/utd/out
check tar_extract_rc "$?" 0
check tar_content "$(cat /tmp/utd/out/dated.txt)" "dated content"
check tar_mtime_exact "$(sm /tmp/utd/out/dated.txt)" "$OLD"
check tar_dir_mtime "$(sm /tmp/utd/out/ddir)" "$OLD"
check tar_inner_mtime "$(sm /tmp/utd/out/ddir/inner.txt)" "$OLD"

# -m / --touch keeps the extraction time (GNU tar meaning).
tar -xmf /tmp/utd/dates.tar -C /tmp/utd/outm
m=$(sm /tmp/utd/outm/dated.txt)
if [ "$m" != "$OLD" ]; then r=now; else r=old; fi
check tar_touch_flag "$r" now
tar -x --touch -f /tmp/utd/dates.tar -C /tmp/utd/outq
m=$(sm /tmp/utd/outq/dated.txt)
if [ "$m" != "$OLD" ]; then r=now; else r=old; fi
check tar_touch_long "$r" now

# Without -p the umask masks the mode; -p restores exact bits with fchmod.
umask 077
tar -xf /tmp/utd/dates.tar -C /tmp/utd/outp
umask 022
check tar_umask_mode "$(pm /tmp/utd/outp/dated.txt)" "0600"
tar -xpf /tmp/utd/dates.tar -C /tmp/utd/outq
check tar_p_mode "$(pm /tmp/utd/outq/dated.txt)" "0640"
check tar_p_dir_mode "$(pm /tmp/utd/outq/ddir)" "0750"
check tar_p_mtime "$(sm /tmp/utd/outq/dated.txt)" "$OLD"

# cp -p keeps the date; cp alone does not.
cp -p /tmp/utd/src/dated.txt /tmp/utd/cp_p.txt
check cp_p_rc "$?" 0
check cp_p_mtime "$(sm /tmp/utd/cp_p.txt)" "$OLD"
check cp_p_mode "$(pm /tmp/utd/cp_p.txt)" "0640"
cp /tmp/utd/src/dated.txt /tmp/utd/cp.txt
m=$(sm /tmp/utd/cp.txt)
if [ "$m" != "$OLD" ]; then r=now; else r=old; fi
check cp_mtime_fresh "$r" now

# mv and mv -p keep the date.
mv -p /tmp/utd/cp_p.txt /tmp/utd/mv_p.txt
check mv_p_rc "$?" 0
check mv_p_mtime "$(sm /tmp/utd/mv_p.txt)" "$OLD"
check mv_p_content "$(cat /tmp/utd/mv_p.txt)" "dated content"
cp -p /tmp/utd/src/dated.txt /tmp/utd/mv_src.txt
mv /tmp/utd/mv_src.txt /tmp/utd/mv.txt
check mv_mtime "$(sm /tmp/utd/mv.txt)" "$OLD"

# install -p keeps dates, -m sets mode, default mode is 0755.
install -p -m 0640 /tmp/utd/mv_p.txt /tmp/utd/inst_p.txt
check install_p_rc "$?" 0
check install_p_mtime "$(sm /tmp/utd/inst_p.txt)" "$OLD"
check install_p_mode "$(pm /tmp/utd/inst_p.txt)" "0640"
check install_p_content "$(cat /tmp/utd/inst_p.txt)" "dated content"
install /tmp/utd/src/dated.txt /tmp/utd/inst_new.txt
check install_new_rc "$?" 0
check install_new_mode "$(pm /tmp/utd/inst_new.txt)" "0755"
m=$(sm /tmp/utd/inst_new.txt)
if [ "$m" != "$OLD" ]; then r=now; else r=old; fi
check install_new_mtime_fresh "$r" now
install -d -m 0750 /tmp/utd/idir
check install_d_mode "$(pm /tmp/utd/idir)" "0750"

if [ $bad = 0 ]; then
    echo "utimes: ALL OK ($ok checks)"
else
    echo "utimes: $bad FAILURES"
fi
