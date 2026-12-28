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

# --- no temporary files left behind ---
chk no_tmp_left "$(ls /tmp/.tar-*.tmp 2>/dev/null | wc -l | tr -d ' ')" "0"

echo "tar host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
