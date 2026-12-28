#!/bin/sh
# Host functional tests for the real /bin/tar binary (0.1.665, issue #111).
# build/tar_host_bin is src/user/tar.c compiled with -DWC_HOST against
# tests/host/wc_host.c, linked with the gzip/miniz engine.  It runs real
# -czf/-tzf/-xzf round trips (text + binary 0..255), auto-detection, pipes,
# -j refusal and corrupt gzip refusal on the host filesystem.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
TAR="$B/tar_host_bin"
TMP=$(mktemp -d /tmp/wc_tar_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}

SRC="$TMP/src"
mkdir -p "$SRC/sub"
printf 'hello tar gzip\nline two\n' > "$SRC/note.txt"
python3 -c 'import sys; sys.stdout.buffer.write(bytes(range(256)) * 40)' > "$SRC/bin.dat"
printf 'inner\n' > "$SRC/sub/inner.txt"
ln -s note.txt "$SRC/link"
chmod 640 "$SRC/note.txt"
cd "$SRC" || exit 1

# --- gzip creation: -czf, magic, listing, verbose listing ---
"$TAR" -czf "$TMP/a.tgz" note.txt bin.dat sub link
chk create_rc "$?" "0"
chk gzip_magic "$(od -An -tx1 -N2 "$TMP/a.tgz" | tr -d ' ')" "1f8b"
out=$("$TAR" -tzf "$TMP/a.tgz" | tr '\n' ',')
chk list_z "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" -tf "$TMP/a.tgz" | tr '\n' ',')
chk list_auto "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
chk tv_mode "$("$TAR" -tvzf "$TMP/a.tgz" | grep ' note.txt$' | cut -c1-10)" "-rw-r-----"
chk tv_dir "$("$TAR" -tvzf "$TMP/a.tgz" | grep ' sub/$' | cut -c1)" "d"
chk tv_link "$("$TAR" -tvzf "$TMP/a.tgz" | grep ' link$' | cut -c1)" "l"

# --- extraction with -xzf into another directory ---
mkdir -p "$TMP/out"
"$TAR" -xzf "$TMP/a.tgz" -C "$TMP/out"
chk extract_rc "$?" "0"
chk text_roundtrip "$(cat "$TMP/out/note.txt" | tr '\n' '|')" "hello tar gzip|line two|"
chk bin_roundtrip "$(cmp -s "$TMP/out/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
chk nested_roundtrip "$(cat "$TMP/out/sub/inner.txt")" "inner"
chk mode_restored "$(stat -c %a "$TMP/out/note.txt")" "640"
chk symlink_kept "$(readlink "$TMP/out/link")" "note.txt"

# --- extraction without -z: gzip is auto-detected from the magic ---
mkdir -p "$TMP/out2"
"$TAR" -xf "$TMP/a.tgz" -C "$TMP/out2"
chk auto_extract_rc "$?" "0"
chk auto_bin_roundtrip "$(cmp -s "$TMP/out2/bin.dat" "$SRC/bin.dat"; echo $?)" "0"

# --- plain ustar archive still works ---
"$TAR" -cf "$TMP/p.tar" note.txt bin.dat
chk plain_rc "$?" "0"
chk plain_not_gzip "$(od -An -tc -N2 "$TMP/p.tar" | tr -d ' ' | cut -c1-2)" "no"
out=$("$TAR" -tf "$TMP/p.tar" | tr '\n' ',')
chk plain_list "$out" "note.txt,bin.dat,"
mkdir -p "$TMP/outp"
"$TAR" -xf "$TMP/p.tar" -C "$TMP/outp"
chk plain_bin_roundtrip "$(cmp -s "$TMP/outp/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
"$TAR" -tzf "$TMP/p.tar" >/dev/null 2>&1
chk plain_with_z_fails "$?" "2"

# --- pipes: -czf - | -tzf - (and auto-detect on stdin), plain -cf - | -tf - ---
out=$("$TAR" -czf - note.txt | "$TAR" -tzf - | tr '\n' ',')
chk pipe_gz "$out" "note.txt,"
out=$("$TAR" -czf - note.txt | "$TAR" -tf - | tr '\n' ',')
chk pipe_gz_auto "$out" "note.txt,"
out=$("$TAR" -cf - note.txt | "$TAR" -tf - | tr '\n' ',')
chk pipe_plain "$out" "note.txt,"
mkdir -p "$TMP/outp2"
"$TAR" -czf - sub/inner.txt | "$TAR" -xzf - -C "$TMP/outp2"
chk pipe_extract "$(cat "$TMP/outp2/sub/inner.txt" 2>/dev/null)" "inner"

# --- corrupt gzip and unsupported compressors are refused cleanly ---
printf '\037\213\010\000garbage-not-deflate' > "$TMP/bad.tgz"
"$TAR" -tzf "$TMP/bad.tgz" >/dev/null 2>&1
chk corrupt_gz_fails "$?" "2"
"$TAR" -xf "$TMP/bad.tgz" -C "$TMP" >/dev/null 2>&1
chk corrupt_gz_x_fails "$?" "2"
msg=$("$TAR" -cjf "$TMP/x.tbz" note.txt 2>&1)
chk bzip_create_rc "$?" "2"
chk bzip_create_msg "$(printf '%s' "$msg" | grep -ci 'bzip2')" "1"
msg=$("$TAR" -tjf "$TMP/a.tgz" 2>&1)
chk bzip_list_rc "$?" "2"
chk bzip_list_msg "$(printf '%s' "$msg" | grep -ci 'bzip2')" "1"
"$TAR" -cJf "$TMP/x.xz" note.txt >/dev/null 2>&1
chk xz_refused "$?" "2"

# --- mtime restoration (0.1.699): tar -x restores the exact date with
#     utimensat, -m/--touch keeps the extraction time, -p restores the exact
#     mode with fchmod while the default is masked by umask ---
OLD=1577934245
printf 'dated\n' > "$SRC/dated.txt"
chmod 640 "$SRC/dated.txt"
touch -d "@$OLD" "$SRC/dated.txt"
mkdir -p "$SRC/ddir"
chmod 750 "$SRC/ddir"
printf 'inner\n' > "$SRC/ddir/inner.txt"
touch -d "@$OLD" "$SRC/ddir/inner.txt"
touch -d "@$OLD" "$SRC/ddir"
"$TAR" -cf "$TMP/dates.tar" dated.txt ddir
chk dates_create_rc "$?" "0"
mkdir -p "$TMP/outd"
"$TAR" -xf "$TMP/dates.tar" -C "$TMP/outd"
chk extract_mtime_exact "$(stat -c %Y "$TMP/outd/dated.txt")" "$OLD"
chk extract_dir_mtime_exact "$(stat -c %Y "$TMP/outd/ddir")" "$OLD"
chk extract_inner_mtime_exact "$(stat -c %Y "$TMP/outd/ddir/inner.txt")" "$OLD"
mkdir -p "$TMP/outm"
"$TAR" -xmf "$TMP/dates.tar" -C "$TMP/outm"
t=$(stat -c %Y "$TMP/outm/dated.txt")
if [ "$t" != "$OLD" ]; then r=now; else r=old; fi
chk touch_flag_keeps_now "$r" now
mkdir -p "$TMP/outm2"
"$TAR" -x --touch -f "$TMP/dates.tar" -C "$TMP/outm2"
t=$(stat -c %Y "$TMP/outm2/dated.txt")
if [ "$t" != "$OLD" ]; then r=now; else r=old; fi
chk touch_long_keeps_now "$r" now
mkdir -p "$TMP/outp3" "$TMP/outp4"
(umask 077; "$TAR" -xf "$TMP/dates.tar" -C "$TMP/outp3")
(umask 077; "$TAR" -xpf "$TMP/dates.tar" -C "$TMP/outp4")
chk umask_masks_file "$(stat -c %a "$TMP/outp3/dated.txt")" "600"
chk umask_masks_dir "$(stat -c %a "$TMP/outp3/ddir")" "700"
chk preserve_restores_file "$(stat -c %a "$TMP/outp4/dated.txt")" "640"
chk preserve_restores_dir "$(stat -c %a "$TMP/outp4/ddir")" "750"
chk preserve_keeps_mtime "$(stat -c %Y "$TMP/outp4/dated.txt")" "$OLD"

# --- hard links (0.1.705): type '1' at creation, wc_link on extraction ---
rm -rf "$TMP/hl"
mkdir -p "$TMP/hl/src" "$TMP/hl/out"
printf 'shared hard content\n' > "$TMP/hl/src/a.txt"
ln "$TMP/hl/src/a.txt" "$TMP/hl/src/b.txt"
( cd "$TMP/hl/src" && "$TAR" -cf "$TMP/hl/hl.tar" a.txt b.txt )
chk hardlink_create_rc "$?" "0"
out=$("$TAR" -tf "$TMP/hl/hl.tar" | tr '\n' ',')
chk hardlink_list "$out" "a.txt,b.txt,"
chk hardlink_type1 "$(python3 -c 'import sys; d=open(sys.argv[1],"rb").read(); print(chr([d[i+156] for i in range(0,len(d)-511,512) if d[i:i+6]==b"b.txt\x00"][0]))' "$TMP/hl/hl.tar")" "1"
"$TAR" -xf "$TMP/hl/hl.tar" -C "$TMP/hl/out"
chk hardlink_extract_rc "$?" "0"
chk hardlink_same_inode "$(stat -c %i "$TMP/hl/out/a.txt")" "$(stat -c %i "$TMP/hl/out/b.txt")"
chk hardlink_nlink "$(stat -c %h "$TMP/hl/out/b.txt")" "2"
chk hardlink_content "$(cat "$TMP/hl/out/b.txt")" "shared hard content"
printf 'changed\n' >> "$TMP/hl/out/a.txt"
chk hardlink_shared_edit "$(grep -c changed "$TMP/hl/out/b.txt")" "1"

# --- --exclude patterns on create, list and extract (0.1.705) ---
rm -rf "$TMP/ex"
mkdir -p "$TMP/ex/src/build/sub" "$TMP/ex/out"
printf 'obj\n' > "$TMP/ex/src/a.o"
printf 'keep\n' > "$TMP/ex/src/keep.c"
printf 'src\n' > "$TMP/ex/src/build/x.c"
printf 'sub\n' > "$TMP/ex/src/build/sub/y.o"
( cd "$TMP/ex/src" && "$TAR" -cf "$TMP/ex/all.tar" a.o keep.c build )
chk exclude_all_rc "$?" "0"
( cd "$TMP/ex/src" && "$TAR" -cf "$TMP/ex/noo.tar" --exclude '*.o' a.o keep.c build )
out=$("$TAR" -tf "$TMP/ex/noo.tar" | tr '\n' ',')
chk exclude_glob_list "$out" "keep.c,build/,build/sub/,build/x.c,"
( cd "$TMP/ex/src" && "$TAR" -cf "$TMP/ex/nob.tar" --exclude 'build/*' a.o keep.c build )
out=$("$TAR" -tf "$TMP/ex/nob.tar" | tr '\n' ',')
chk exclude_prefix_list "$out" "a.o,keep.c,build/,"
out=$("$TAR" -tf "$TMP/ex/all.tar" --exclude '*.o' | tr '\n' ',')
chk exclude_list_mode "$out" "keep.c,build/,build/sub/,build/x.c,"
out=$("$TAR" -tf "$TMP/ex/all.tar" --exclude=keep.c | tr '\n' ',')
chk exclude_equals_form "$out" "a.o,build/,build/sub/,build/sub/y.o,build/x.c,"
"$TAR" -xf "$TMP/ex/noo.tar" --exclude '*.o' -C "$TMP/ex/out"
chk exclude_extract_rc "$?" "0"
chk exclude_extract_skipped "$([ -f "$TMP/ex/out/a.o" ] && echo present || echo absent)" "absent"
chk exclude_extract_kept "$(cat "$TMP/ex/out/keep.c")" "keep"

# --- deterministic directory order + extended --exclude (0.1.710) ---
rm -rf "$TMP/ex2"
mkdir -p "$TMP/ex2/src/sortdir/sub" "$TMP/ex2/src/build" \
    "$TMP/ex2/src/.git/objects" "$TMP/ex2/src/.svn" "$TMP/ex2/src/.hg" \
    "$TMP/ex2/out"
printf 'z\n' > "$TMP/ex2/src/sortdir/z.txt"
printf 'a\n' > "$TMP/ex2/src/sortdir/a.txt"
printf 'm\n' > "$TMP/ex2/src/sortdir/m.txt"
printf 's\n' > "$TMP/ex2/src/sortdir/sub/s.txt"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/sort.tar" sortdir )
out=$("$TAR" -tf "$TMP/ex2/sort.tar" | tr '\n' ',')
chk order_sorted_dir "$out" "sortdir/,sortdir/a.txt,sortdir/m.txt,sortdir/sub/,sortdir/sub/s.txt,sortdir/z.txt,"
printf 'a\n' > "$TMP/ex2/src/a.o"
printf 'keep\n' > "$TMP/ex2/src/keep.c"
printf 'b1\n' > "$TMP/ex2/src/b1"
printf 'b2\n' > "$TMP/ex2/src/b2"
printf 'b3\n' > "$TMP/ex2/src/b3"
printf 'keep\n' > "$TMP/ex2/src/build/keep.c"
printf 'other\n' > "$TMP/ex2/src/build/other.c"
printf 'backup\n' > "$TMP/ex2/src/z.txt~"
printf 'emacs\n' > "$TMP/ex2/src/.#lock"
printf 'auto\n' > "$TMP/ex2/src/#auto#"
printf 'g\n' > "$TMP/ex2/src/.git/objects/o"
printf 's\n' > "$TMP/ex2/src/.svn/entries"
printf 'h\n' > "$TMP/ex2/src/.hg/store"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/cls.tar" --exclude 'b[2-3]' a.o keep.c b1 b2 b3 )
out=$("$TAR" -tf "$TMP/ex2/cls.tar" | tr '\n' ',')
chk exclude_class_range "$out" "a.o,keep.c,b1,"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/neg.tar" --exclude 'b[!2]' a.o keep.c b1 b2 b3 )
out=$("$TAR" -tf "$TMP/ex2/neg.tar" | tr '\n' ',')
chk exclude_class_neg "$out" "a.o,keep.c,b2,"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/base.tar" --exclude keep.c build )
out=$("$TAR" -tf "$TMP/ex2/base.tar" | tr '\n' ',')
chk exclude_basename "$out" "build/,build/other.c,"
printf '*.o\nb[2-3]\r\n\n' > "$TMP/ex2/patterns"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/from.tar" --exclude-from "$TMP/ex2/patterns" a.o keep.c b1 b2 b3 )
out=$("$TAR" -tf "$TMP/ex2/from.tar" | tr '\n' ',')
chk exclude_from_file "$out" "keep.c,b1,"
printf '*.o\n' > "$TMP/ex2/patx"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/xf.tar" -X "$TMP/ex2/patx" a.o keep.c b1 )
out=$("$TAR" -tf "$TMP/ex2/xf.tar" | tr '\n' ',')
chk exclude_X_file "$out" "keep.c,b1,"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/bak.tar" --exclude-backups a.o keep.c z.txt~ .#lock '#auto#' )
out=$("$TAR" -tf "$TMP/ex2/bak.tar" | tr '\n' ',')
chk exclude_backups "$out" "a.o,keep.c,"
( cd "$TMP/ex2/src" && "$TAR" -cf "$TMP/ex2/vcs.tar" --exclude-vcs .git .svn .hg keep.c )
out=$("$TAR" -tf "$TMP/ex2/vcs.tar" | tr '\n' ',')
chk exclude_vcs "$out" "keep.c,"

# --- --owner/--group with --numeric-owner (0.1.710) ---
rm -rf "$TMP/og"
mkdir -p "$TMP/og/src" "$TMP/og/out" "$TMP/og/out2"
printf 'owned\n' > "$TMP/og/src/f.txt"
( cd "$TMP/og/src" && "$TAR" -cf "$TMP/og/own.tar" --owner=alice:4242 --group=devs:4343 f.txt )
chk owner_group_create_rc "$?" "0"
hdr=$(python3 -c 'import sys; h=open(sys.argv[1],"rb").read()[:512]; o=lambda a,w:int(h[a:a+w].rstrip(b"\0 ").decode() or "0",8); print("%d %d %s %s" % (o(108,8), o(116,8), h[265:297].split(b"\0")[0].decode(), h[297:329].split(b"\0")[0].decode()))' "$TMP/og/own.tar")
chk owner_group_header "$hdr" "4242 4343 alice devs"
( cd "$TMP/og/src" && "$TAR" -cf "$TMP/og/num.tar" --owner=alice:4242 --group=devs:4343 --numeric-owner f.txt )
hdr=$(python3 -c 'import sys; h=open(sys.argv[1],"rb").read()[:512]; o=lambda a,w:int(h[a:a+w].rstrip(b"\0 ").decode() or "0",8); print("%d %d %s %s" % (o(108,8), o(116,8), h[265:297].split(b"\0")[0].decode(), h[297:329].split(b"\0")[0].decode()))' "$TMP/og/num.tar")
chk numeric_owner_header "$hdr" "4242 4343  "
"$TAR" -xpf "$TMP/og/own.tar" --owner=1111 --group=2222 -C "$TMP/og/out"
chk owner_override_rc "$?" "0"
"$TAR" -xpf "$TMP/og/num.tar" --numeric-owner -C "$TMP/og/out2"
chk numeric_extract_rc "$?" "0"
if [ "$(id -u)" = "0" ]; then
    chk owner_override_uid "$(stat -c %u "$TMP/og/out/f.txt")" "1111"
    chk owner_override_gid "$(stat -c %g "$TMP/og/out/f.txt")" "2222"
    chk numeric_extract_uid "$(stat -c %u "$TMP/og/out2/f.txt")" "4242"
    chk numeric_extract_gid "$(stat -c %g "$TMP/og/out2/f.txt")" "4343"
else
    chk owner_override_uid "$(stat -c %u "$TMP/og/out/f.txt")" "$(id -u)"
    chk owner_override_gid "$(stat -c %g "$TMP/og/out/f.txt")" "$(id -g)"
    chk numeric_extract_uid "$(stat -c %u "$TMP/og/out2/f.txt")" "$(id -u)"
fi

# --- -T / --files-from, including stdin (0.1.710) ---
rm -rf "$TMP/tf"
mkdir -p "$TMP/tf/src/dir" "$TMP/tf/out"
printf 'one\n' > "$TMP/tf/src/f.txt"
printf 'two\n' > "$TMP/tf/src/g.txt"
printf 'inner\n' > "$TMP/tf/src/dir/h.txt"
printf 'g.txt\ndir\n' > "$TMP/tf/list.txt"
printf 'dir\n' > "$TMP/tf/filter.txt"
( cd "$TMP/tf/src" && "$TAR" -cf "$TMP/tf/fromlist.tar" -T "$TMP/tf/list.txt" )
out=$("$TAR" -tf "$TMP/tf/fromlist.tar" | tr '\n' ',')
chk dash_T_list "$out" "g.txt,dir/,dir/h.txt,"
( cd "$TMP/tf/src" && "$TAR" -cf "$TMP/tf/long.tar" --files-from "$TMP/tf/list.txt" )
out=$("$TAR" -tf "$TMP/tf/long.tar" | tr '\n' ',')
chk files_from_long "$out" "g.txt,dir/,dir/h.txt,"
out=$(printf 'f.txt\ng.txt\n' | ( cd "$TMP/tf/src" && "$TAR" -cf - -T - ) | "$TAR" -tf - | tr '\n' ',')
chk dash_T_stdin "$out" "f.txt,g.txt,"
out=$("$TAR" -tf "$TMP/tf/fromlist.tar" -T "$TMP/tf/filter.txt" | tr '\n' ',')
chk dash_T_filter_list "$out" "dir/,dir/h.txt,"
"$TAR" -xf "$TMP/tf/fromlist.tar" -T "$TMP/tf/filter.txt" -C "$TMP/tf/out"
chk dash_T_filter_extract_rc "$?" "0"
chk dash_T_filter_extract_file "$(cat "$TMP/tf/out/dir/h.txt")" "inner"
chk dash_T_filter_extract_skip "$([ -f "$TMP/tf/out/g.txt" ] && echo present || echo absent)" "absent"

# --- -C DIR changes directory before extraction (0.1.705) ---
rm -rf "$TMP/outC"
mkdir -p "$TMP/outC"
"$TAR" -xf "$TMP/p.tar" -C "$TMP/outC"
chk dash_C_extract_rc "$?" "0"
chk dash_C_extract_file "$(cmp -s "$TMP/outC/note.txt" "$SRC/note.txt"; echo $?)" "0"

# --- -p restores uid/gid with fchown when root, stays silent otherwise ---
rm -rf "$TMP/own"
mkdir -p "$TMP/own/src" "$TMP/own/out"
printf 'owner\n' > "$TMP/own/src/f.txt"
( cd "$TMP/own/src" && "$TAR" -cf "$TMP/own/own.tar" f.txt )
"$TAR" -xpf "$TMP/own/own.tar" -C "$TMP/own/out"
chk owner_extract_rc "$?" "0"
chk owner_self_uid "$(stat -c %u "$TMP/own/out/f.txt")" "$(id -u)"
chk owner_self_gid "$(stat -c %g "$TMP/own/out/f.txt")" "$(id -g)"
python3 - "$TMP/own/foreign.tar" <<'PY'
import sys, tarfile, io
with tarfile.open(sys.argv[1], "w", format=tarfile.USTAR_FORMAT) as tf:
    data = b"foreign\n"
    ti = tarfile.TarInfo("foreign.txt")
    ti.size = len(data); ti.uid = 4242; ti.gid = 4242
    ti.mode = 0o644; ti.mtime = 1577934245
    tf.addfile(ti, io.BytesIO(data))
PY
"$TAR" -xpf "$TMP/own/foreign.tar" -C "$TMP/own/out"
chk owner_foreign_rc "$?" "0"
if [ "$(id -u)" = "0" ]; then
    chk owner_foreign_uid "$(stat -c %u "$TMP/own/out/foreign.txt")" "4242"
    chk owner_foreign_gid "$(stat -c %g "$TMP/own/out/foreign.txt")" "4242"
else
    chk owner_foreign_uid "$(stat -c %u "$TMP/own/out/foreign.txt")" "$(id -u)"
    chk owner_foreign_gid "$(stat -c %g "$TMP/own/out/foreign.txt")" "$(id -g)"
fi

# --- no temporary files left behind ---
chk no_tmp_left "$(ls /tmp/.tar-*.tmp 2>/dev/null | wc -l | tr -d ' ')" "0"

echo "tar host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
