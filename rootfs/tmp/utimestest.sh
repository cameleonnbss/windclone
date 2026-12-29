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
uid_of() { stat "$1" | grep 'Uid:' | cut -d: -f2 | cut -d' ' -f2; }
gid_of() { stat "$1" | grep 'Uid:' | cut -d: -f3 | tr -d ' '; }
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

# Symlink dates (0.1.724): touch -h sets the link itself, tar restores it
# with utimensat(AT_SYMLINK_NOFOLLOW), and mv keeps it.
rm -rf /tmp/utd/sl
mkdir -p /tmp/utd/sl/src /tmp/utd/sl/out
printf 'link target\n' > /tmp/utd/sl/src/target.txt
ln -s target.txt /tmp/utd/sl/src/link
touch -d @$OLD /tmp/utd/sl/src/target.txt
touch -h -d @$OLD /tmp/utd/sl/src/link
check link_setup_mtime "$(sm /tmp/utd/sl/src/link)" "$OLD"
cd /tmp/utd/sl/src
tar -cf /tmp/utd/sl/links.tar target.txt link
check link_tar_create "$?" 0
cd /
tar -xf /tmp/utd/sl/links.tar -C /tmp/utd/sl/out
check link_tar_extract_rc "$?" 0
check link_tar_target_mtime "$(sm /tmp/utd/sl/out/target.txt)" "$OLD"
check link_tar_link_mtime "$(sm /tmp/utd/sl/out/link)" "$OLD"
check link_tar_readlink "$(stat /tmp/utd/sl/out/link | grep 'Link:' | tr -d ' ')" "Link:->target.txt"
mv /tmp/utd/sl/out/link /tmp/utd/sl/out/link2
check link_mv_rc "$?" 0
check link_mv_mtime "$(sm /tmp/utd/sl/out/link2)" "$OLD"
mv /tmp/utd/sl/out/target.txt /tmp/utd/sl/out/target2.txt
check file_mv_mtime "$(sm /tmp/utd/sl/out/target2.txt)" "$OLD"

# pax header mtime overrides the ustar header (0.1.724).
rm -rf /tmp/utd/pax
mkdir -p /tmp/utd/pax
tar -xf /tmp/pax-mtime.tar -C /tmp/utd/pax
check pax_extract_rc "$?" 0
check pax_mtime "$(sm /tmp/utd/pax/pax.txt)" "1577934245"
check pax_content "$(cat /tmp/utd/pax/pax.txt)" "pax dated"

# Hard links (0.1.705): type '1' in the archive, wc_link on extraction.
rm -rf /tmp/utd/hl
mkdir -p /tmp/utd/hl/src /tmp/utd/hl/out
printf 'hardlink data\n' > /tmp/utd/hl/src/one.txt
ln /tmp/utd/hl/src/one.txt /tmp/utd/hl/src/two.txt
cd /tmp/utd/hl/src
tar -cf /tmp/utd/hl/hl.tar one.txt two.txt
check hardlink_create "$?" 0
cd /
tar -xf /tmp/utd/hl/hl.tar -C /tmp/utd/hl/out
check hardlink_extract_rc "$?" 0
check hardlink_content "$(cat /tmp/utd/hl/out/two.txt)" "hardlink data"
printf 'more\n' >> /tmp/utd/hl/out/one.txt
check hardlink_shared "$(grep -c more /tmp/utd/hl/out/two.txt)" 1

# /tmp is a small tmpfs: free the archives and copies made so far so the
# exclude/owner sections below keep room.
rm -rf /tmp/utd/sl /tmp/utd/pax /tmp/utd/hl /tmp/utd/out /tmp/utd/outm \
       /tmp/utd/outp /tmp/utd/outq /tmp/utd/dates.tar /tmp/utd/cp.txt \
       /tmp/utd/mv.txt /tmp/utd/mv_p.txt /tmp/utd/inst_p.txt /tmp/utd/inst_new.txt
rm -f /tmp/pax-mtime.tar

# --exclude patterns on create, list and extract (0.1.705).
rm -rf /tmp/utd/ex
mkdir -p /tmp/utd/ex/src/build /tmp/utd/ex/out
printf 'a\n' > /tmp/utd/ex/src/a.o
printf 'keep\n' > /tmp/utd/ex/src/keep.c
printf 'x\n' > /tmp/utd/ex/src/build/x.c
cd /tmp/utd/ex/src
tar -cf /tmp/utd/ex/noo.tar --exclude '*.o' a.o keep.c build
check exclude_create "$?" 0
out=$(tar -tf /tmp/utd/ex/noo.tar | tr '\n' ',')
check exclude_glob "$out" "keep.c,build/,build/x.c,"
tar -cf /tmp/utd/ex/nob.tar --exclude 'build/*' a.o keep.c build
out=$(tar -tf /tmp/utd/ex/nob.tar | tr '\n' ',')
check exclude_prefix "$out" "a.o,keep.c,build/,"
cd /
tar -xf /tmp/utd/ex/noo.tar --exclude '*.o' -C /tmp/utd/ex/out
check exclude_extract_rc "$?" 0
if [ -f /tmp/utd/ex/out/a.o ]; then r=present; else r=absent; fi
check exclude_extract_skipped "$r" absent
check exclude_extract_kept "$(cat /tmp/utd/ex/out/keep.c)" "keep"

# -C DIR changes directory before extraction (0.1.705).
rm -rf /tmp/utd/cdir
mkdir -p /tmp/utd/cdir
cd /tmp/utd/src
tar -cf /tmp/utd/c.tar dated.txt
cd /
tar -xf /tmp/utd/c.tar -C /tmp/utd/cdir
check dash_C_extract_rc "$?" 0
check dash_C_extract_file "$(cat /tmp/utd/cdir/dated.txt)" "dated content"

# -p restores uid/gid with fchown when root (0.1.705).
rm -rf /tmp/utd/own
mkdir -p /tmp/utd/own/src /tmp/utd/own/out
printf 'owned\n' > /tmp/utd/own/src/f.txt
chown 1234:5678 /tmp/utd/own/src/f.txt
check owner_setup "$?" 0
cd /tmp/utd/own/src
tar -cf /tmp/utd/own/own.tar f.txt
check owner_create "$?" 0
cd /
tar -xpf /tmp/utd/own/own.tar -C /tmp/utd/own/out
check owner_extract_rc "$?" 0
check owner_uid "$(uid_of /tmp/utd/own/out/f.txt)" 1234
check owner_gid "$(gid_of /tmp/utd/own/out/f.txt)" 5678

# Deterministic order + extended --exclude (0.1.710).
rm -rf /tmp/utd/ex2
mkdir -p /tmp/utd/ex2/src/sortdir /tmp/utd/ex2/src/.git /tmp/utd/ex2/out /tmp/utd/ex2/out2
printf 'z\n' > /tmp/utd/ex2/src/sortdir/z.txt
printf 'a\n' > /tmp/utd/ex2/src/sortdir/a.txt
printf 'o\n' > /tmp/utd/ex2/src/a.o
printf 'k\n' > /tmp/utd/ex2/src/keep.c
printf 'b2\n' > /tmp/utd/ex2/src/b2
printf 'b3\n' > /tmp/utd/ex2/src/b3
printf 'back\n' > /tmp/utd/ex2/src/keep.c~
printf 'git\n' > /tmp/utd/ex2/src/.git/objects
printf 'a.o\nb[23]\n' > /tmp/utd/ex2/pat
cd /tmp/utd/ex2/src
tar -cf /tmp/utd/ex2/sort.tar sortdir
check order_sorted "$(tar -tf /tmp/utd/ex2/sort.tar | tr '\n' ',')" "sortdir/,sortdir/a.txt,sortdir/z.txt,"
tar -cf /tmp/utd/ex2/x.tar --exclude-from /tmp/utd/ex2/pat keep.c a.o b2 b3
check exclude_from_list "$(tar -tf /tmp/utd/ex2/x.tar | tr '\n' ',')" "keep.c,"
tar -cf /tmp/utd/ex2/b.tar --exclude-backups --exclude-vcs keep.c 'keep.c~' .git
check exclude_backups_vcs "$(tar -tf /tmp/utd/ex2/b.tar | tr '\n' ',')" "keep.c,"
tar -cf /tmp/utd/ex2/og.tar --owner=alice:4242 --group=devs:4343 keep.c
check owner_group_create "$?" 0
cd /
tar -xpf /tmp/utd/ex2/og.tar -C /tmp/utd/ex2/out
check owner_group_extract "$?" 0
check owner_group_uid "$(uid_of /tmp/utd/ex2/out/keep.c)" 4242
check owner_group_gid "$(gid_of /tmp/utd/ex2/out/keep.c)" 4343
printf 'keep.c\n' | tar -cf - -T - -C /tmp/utd/ex2/src | tar -tf - > /tmp/utd/ex2/list.txt
check dash_T_stdin "$(cat /tmp/utd/ex2/list.txt)" "keep.c"

# --transform, --strip-components, ** and POSIX classes (0.1.720).
rm -rf /tmp/utd/tr
mkdir -p /tmp/utd/tr/src/olddir/sub /tmp/utd/tr/out /tmp/utd/tr/out2
printf 'file\n' > /tmp/utd/tr/src/olddir/file.txt
printf 'inner\n' > /tmp/utd/tr/src/olddir/sub/inner.txt
cd /tmp/utd/tr/src
tar -cf /tmp/utd/tr/plain.tar olddir
check transform_plain "$?" 0
tar -cf /tmp/utd/tr/t.tar --transform 's/old/new/' olddir
check transform_list "$(tar -tf /tmp/utd/tr/t.tar | tr '\n' ',')" "newdir/,newdir/file.txt,newdir/sub/,newdir/sub/inner.txt,"
tar -cf /tmp/utd/tr/t2.tar --transform 's/old/new/' --transform 's/newdir/FINAL/' olddir
check transform_multi "$(tar -tf /tmp/utd/tr/t2.tar | tr '\n' ',')" "FINAL/,FINAL/file.txt,FINAL/sub/,FINAL/sub/inner.txt,"
cd /
tar -xf /tmp/utd/tr/plain.tar -C /tmp/utd/tr/out --transform 's/old/new/'
check transform_extract_rc "$?" 0
check transform_extract_file "$(cat /tmp/utd/tr/out/newdir/sub/inner.txt)" "inner"
tar -xf /tmp/utd/tr/plain.tar -C /tmp/utd/tr/out2 --strip-components=1
check strip_rc "$?" 0
if [ -e /tmp/utd/tr/out2/olddir ]; then r=present; else r=absent; fi
check strip_top_absent "$r" absent
check strip_file "$(cat /tmp/utd/tr/out2/file.txt)" "file"
check strip_nested "$(cat /tmp/utd/tr/out2/sub/inner.txt)" "inner"

rm -rf /tmp/utd/gl
mkdir -p /tmp/utd/gl/src/a/b/c
printf 'keep\n' > /tmp/utd/gl/src/a/b/c/keep.txt
printf 'drop\n' > /tmp/utd/gl/src/a/drop.tmp
printf 'drop\n' > /tmp/utd/gl/src/a/b/drop.tmp
printf 'f1\n' > /tmp/utd/gl/src/f1.txt
printf 'fA\n' > /tmp/utd/gl/src/fA.txt
cd /tmp/utd/gl/src
tar -cf /tmp/utd/gl/star.tar --exclude 'a/**/drop.tmp' a
check exclude_doublestar "$(tar -tf /tmp/utd/gl/star.tar | tr '\n' ',')" "a/,a/b/,a/b/c/,a/b/c/keep.txt,"
tar -cf /tmp/utd/gl/cls.tar --exclude 'f[[:digit:]].txt' f1.txt fA.txt
check exclude_posix_digit "$(tar -tf /tmp/utd/gl/cls.tar | tr '\n' ',')" "fA.txt,"

# ln, stat -c et chown -h (0.1.720).
rm -rf /tmp/utd/tools
mkdir -p /tmp/utd/tools/dir
printf 'data\n' > /tmp/utd/tools/file
chmod 640 /tmp/utd/tools/file
chmod 750 /tmp/utd/tools/dir
ln -s file /tmp/utd/tools/link
ln /tmp/utd/tools/file /tmp/utd/tools/hard
check stat_c_file "$(stat -c '%a %U:%G %n' /tmp/utd/tools/file)" "640 root:root /tmp/utd/tools/file"
check stat_c_dir "$(stat -c '%a %U:%G %n' /tmp/utd/tools/dir)" "750 root:root /tmp/utd/tools/dir"
check stat_c_link "$(stat -c '%a %U:%G %n' /tmp/utd/tools/link)" "777 root:root /tmp/utd/tools/link"
chown -h 4242:4343 /tmp/utd/tools/link
check chown_h_rc "$?" 0
check chown_h_link "$(stat -c '%u:%g' /tmp/utd/tools/link)" "4242:4343"
check chown_h_target "$(stat -c '%u:%g' /tmp/utd/tools/file)" "0:0"

if [ $bad = 0 ]; then
    echo "utimes: ALL OK ($ok checks)"
else
    echo "utimes: $bad FAILURES"
fi
