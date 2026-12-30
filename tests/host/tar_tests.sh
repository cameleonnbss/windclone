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

# --- corrupt gzip and compressed streams are refused cleanly ---
printf '\037\213\010\000garbage-not-deflate' > "$TMP/bad.tgz"
"$TAR" -tzf "$TMP/bad.tgz" >/dev/null 2>&1
chk corrupt_gz_fails "$?" "2"
"$TAR" -xf "$TMP/bad.tgz" -C "$TMP" >/dev/null 2>&1
chk corrupt_gz_x_fails "$?" "2"

# --- bzip2 (lot 17): creation -cjf/--bzip2, listing -tjf, extraction -xjf,
#     auto-detection from magic "BZh", real streams made by Python bz2 ---
"$TAR" -cjf "$TMP/a.tbz" note.txt bin.dat sub link
chk bzip_create_rc "$?" "0"
chk bzip_magic "$(od -An -tc -N3 "$TMP/a.tbz" | tr -d ' ')" "BZh"
python3 - "$TMP/a.tbz" "$TMP/a.tbz.tar" <<'PY'
import bz2, sys
open(sys.argv[2], "wb").write(bz2.decompress(open(sys.argv[1], "rb").read()))
PY
chk bzip_python_valid "$?" "0"
out=$("$TAR" -tf "$TMP/a.tbz.tar" | tr '\n' ',')
chk bzip_tar_members "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" -tjf "$TMP/a.tbz" | tr '\n' ',')
chk bzip_list_j "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" -tf "$TMP/a.tbz" | tr '\n' ',')
chk bzip_list_auto "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" --bzip2 -tf "$TMP/a.tbz" | tr '\n' ',')
chk bzip_long_opt "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
mkdir -p "$TMP/outbz"
"$TAR" -xjf "$TMP/a.tbz" -C "$TMP/outbz"
chk bzip_extract_rc "$?" "0"
chk bzip_extract_bin "$(cmp -s "$TMP/outbz/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
chk bzip_extract_text "$(cat "$TMP/outbz/note.txt" | tr '\n' '|')" "hello tar gzip|line two|"
mkdir -p "$TMP/outbz2"
"$TAR" -xf "$TMP/a.tbz" -C "$TMP/outbz2"
chk bzip_extract_auto "$(cat "$TMP/outbz2/sub/inner.txt")" "inner"
python3 - "$TMP/ref.tbz" "$TMP/p.tar" <<'PY'
import bz2, sys
open(sys.argv[1], "wb").write(bz2.compress(open(sys.argv[2], "rb").read(), 9))
PY
out=$("$TAR" -tf "$TMP/ref.tbz" | tr '\n' ',')
chk bzip_ref_list "$out" "note.txt,bin.dat,"
mkdir -p "$TMP/outbz3"
"$TAR" -xjf "$TMP/ref.tbz" -C "$TMP/outbz3"
chk bzip_ref_extract "$(cmp -s "$TMP/outbz3/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
out=$("$TAR" -cjf - note.txt | "$TAR" -tf - | tr '\n' ',')
chk bzip_pipe_auto "$out" "note.txt,"
out=$("$TAR" -cjf - note.txt | "$TAR" -tjf - | tr '\n' ',')
chk bzip_pipe_j "$out" "note.txt,"
msg=$("$TAR" -tjf "$TMP/a.tgz" 2>&1)
chk bzip_wrong_opt_rc "$?" "2"
chk bzip_wrong_opt_msg "$(printf '%s' "$msg" | grep -ci 'bzip2')" "1"
printf 'BZh9garbage-not-bzip2' > "$TMP/bad.tbz"
"$TAR" -tjf "$TMP/bad.tbz" >/dev/null 2>&1
chk corrupt_bzip_fails "$?" "2"
"$TAR" -xf "$TMP/bad.tbz" -C "$TMP" >/dev/null 2>&1
chk corrupt_bzip_x_fails "$?" "2"
"$TAR" -czjf "$TMP/conflict.tgz" note.txt >/dev/null 2>&1
chk conflict_zj "$?" "2"

# --- xz (lot 17): creation -cJf/--xz/--lzma2 (valid .xz, LZMA2 chunks
#     uncompressed), listing -tJf, extraction -xJf, auto-detection from the
#     magic, real LZMA-compressed streams made by Python lzma ---
"$TAR" -cJf "$TMP/a.txz" note.txt bin.dat sub link
chk xz_create_rc "$?" "0"
chk xz_magic "$(od -An -tx1 -N6 "$TMP/a.txz" | tr -d ' \n')" "fd377a585a00"
python3 - "$TMP/a.txz" "$TMP/a.txz.tar" <<'PY'
import lzma, sys
open(sys.argv[2], "wb").write(lzma.decompress(open(sys.argv[1], "rb").read()))
PY
chk xz_python_valid "$?" "0"
out=$("$TAR" -tf "$TMP/a.txz.tar" | tr '\n' ',')
chk xz_tar_members "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" -tJf "$TMP/a.txz" | tr '\n' ',')
chk xz_list_J "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" -tf "$TMP/a.txz" | tr '\n' ',')
chk xz_list_auto "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
out=$("$TAR" --xz -tf "$TMP/a.txz" | tr '\n' ',')
chk xz_long_opt "$out" "note.txt,bin.dat,sub/,sub/inner.txt,link,"
mkdir -p "$TMP/outxz"
"$TAR" -xJf "$TMP/a.txz" -C "$TMP/outxz"
chk xz_extract_rc "$?" "0"
chk xz_extract_bin "$(cmp -s "$TMP/outxz/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
chk xz_extract_text "$(cat "$TMP/outxz/note.txt" | tr '\n' '|')" "hello tar gzip|line two|"
python3 - "$TMP/ref.txz" "$TMP/p.tar" <<'PY'
import lzma, sys
open(sys.argv[1], "wb").write(lzma.compress(open(sys.argv[2], "rb").read(), format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC64, preset=6))
PY
out=$("$TAR" -tf "$TMP/ref.txz" | tr '\n' ',')
chk xz_ref_list "$out" "note.txt,bin.dat,"
out=$("$TAR" -tJf "$TMP/ref.txz" | tr '\n' ',')
chk xz_ref_list_J "$out" "note.txt,bin.dat,"
mkdir -p "$TMP/outxz2"
"$TAR" -xf "$TMP/ref.txz" -C "$TMP/outxz2"
chk xz_ref_extract "$(cmp -s "$TMP/outxz2/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
out=$("$TAR" -cJf - note.txt | "$TAR" -tf - | tr '\n' ',')
chk xz_pipe_auto "$out" "note.txt,"
out=$("$TAR" -cJf - note.txt | "$TAR" -tJf - | tr '\n' ',')
chk xz_pipe_J "$out" "note.txt,"
printf '\3757zXZ\000garbage' > "$TMP/bad.txz"
"$TAR" -tJf "$TMP/bad.txz" >/dev/null 2>&1
chk corrupt_xz_fails "$?" "2"
"$TAR" -xf "$TMP/bad.txz" -C "$TMP" >/dev/null 2>&1
chk corrupt_xz_x_fails "$?" "2"
"$TAR" -cJzf "$TMP/conflict2.tgz" note.txt >/dev/null 2>&1
chk conflict_Jz "$?" "2"
if command -v xz >/dev/null 2>&1; then
    xz -t "$TMP/a.txz"
    chk xz_gnu_tool "$?" "0"
    bzip2 -t "$TMP/a.tbz" 2>/dev/null
    chk bzip_gnu_tool "$?" "0"
fi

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

# --- symlink mtime survives tar creation/extraction (0.1.724) ---
rm -rf "$TMP/sl"
mkdir -p "$TMP/sl/src" "$TMP/sl/out"
printf 'link target\n' > "$TMP/sl/src/target.txt"
ln -s target.txt "$TMP/sl/src/link"
touch -d "@$OLD" "$TMP/sl/src/target.txt"
touch -h -d "@$OLD" "$TMP/sl/src/link"
chk link_setup_mtime "$(stat -c %Y "$TMP/sl/src/link")" "$OLD"
( cd "$TMP/sl/src" && "$TAR" -cf "$TMP/sl/links.tar" target.txt link )
chk link_tar_create "$?" "0"
"$TAR" -xf "$TMP/sl/links.tar" -C "$TMP/sl/out"
chk link_tar_extract_rc "$?" "0"
chk link_tar_target_mtime "$(stat -c %Y "$TMP/sl/out/target.txt")" "$OLD"
chk link_tar_link_mtime "$(stat -c %Y "$TMP/sl/out/link")" "$OLD"
chk link_tar_readlink "$(readlink "$TMP/sl/out/link")" "target.txt"

# --- pax extended header mtime overrides the ustar header (0.1.724) ---
python3 - "$TMP/sl/pax.tar" <<'PY'
import sys, tarfile, io
with tarfile.open(sys.argv[1], "w", format=tarfile.USTAR_FORMAT) as tf:
    rec = b"mtime=1577934245\n"
    data = b"pax dated\n"
    n = len(rec) + 2
    while len(str(n)) + 1 + len(rec) != n:
        n = len(str(n)) + 1 + len(rec)
    body = str(n).encode() + b" " + rec
    assert len(body) == n
    ph = tarfile.TarInfo("PaxHeaders/pax.txt")
    ph.type = tarfile.XHDTYPE
    ph.size = len(body)
    tf.addfile(ph, io.BytesIO(body))
    ti = tarfile.TarInfo("pax.txt")
    ti.size = len(data); ti.mode = 0o644; ti.mtime = 1000
    tf.addfile(ti, io.BytesIO(data))
PY
mkdir -p "$TMP/sl/paxout"
out=$("$TAR" -tf "$TMP/sl/pax.tar" | tr '\n' ',')
chk pax_list_hides_extended "$out" "pax.txt,"
"$TAR" -xf "$TMP/sl/pax.tar" -C "$TMP/sl/paxout"
chk pax_extract_rc "$?" "0"
chk pax_mtime_overrides_header "$(stat -c %Y "$TMP/sl/paxout/pax.txt")" "1577934245"
chk pax_content "$(cat "$TMP/sl/paxout/pax.txt")" "pax dated"

# --- pax path wins over the ustar name; pax size drives the payload (0.1.791) ---
python3 - "$TMP/sl/pax2.tar" <<'PY'
import sys, tarfile

def rec(kv):
    b = kv.encode() + b"\n"
    n = len(b) + 2
    while len(str(n)) + 1 + len(b) != n:
        n = len(str(n)) + 1 + len(b)
    return str(n).encode() + b" " + b

def hdr(name, size, typeflag=b'0'):
    ti = tarfile.TarInfo(name)
    ti.size = size
    ti.mode = 0o644
    ti.mtime = 1000
    ti.type = typeflag
    return ti.tobuf(format=tarfile.USTAR_FORMAT)

body = rec("path=real.txt") + rec("size=11")
data = b"pax sized!\n"
with open(sys.argv[1], "wb") as f:
    f.write(hdr("PaxHeaders/real.txt", len(body), tarfile.XHDTYPE))
    f.write(body + b"\0" * ((-len(body)) % 512))
    f.write(hdr("wrong.txt", 0))
    f.write(data + b"\0" * (512 - (len(data) % 512)))
    f.write(b"\0" * 1024)
PY
mkdir -p "$TMP/sl/pax2out"
out=$("$TAR" -tf "$TMP/sl/pax2.tar" | tr '\n' ',')
chk pax_path_overrides_header "$out" "real.txt,"
"$TAR" -xf "$TMP/sl/pax2.tar" -C "$TMP/sl/pax2out"
chk pax_path_extract_rc "$?" "0"
chk pax_size_content "$(cat "$TMP/sl/pax2out/real.txt")" "pax sized!"
if [ -e "$TMP/sl/pax2out/wrong.txt" ]; then r=present; else r=absent; fi
chk pax_header_name_unused "$r" absent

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

# --- --transform, --strip-components, ** and POSIX classes (0.1.720) ---
rm -rf "$TMP/tr"
mkdir -p "$TMP/tr/src/olddir/sub" "$TMP/tr/out" "$TMP/tr/out2"
printf 'file\n' > "$TMP/tr/src/olddir/file.txt"
printf 'inner\n' > "$TMP/tr/src/olddir/sub/inner.txt"
printf 'aaa\n' > "$TMP/tr/src/aaa"
( cd "$TMP/tr/src" && "$TAR" -cf "$TMP/tr/plain.tar" olddir aaa )
chk transform_plain_rc "$?" "0"
( cd "$TMP/tr/src" && "$TAR" -cf "$TMP/tr/t1.tar" --transform 's/old/new/' olddir )
out=$("$TAR" -tf "$TMP/tr/t1.tar" | tr '\n' ',')
chk transform_create_list "$out" "newdir/,newdir/file.txt,newdir/sub/,newdir/sub/inner.txt,"
( cd "$TMP/tr/src" && "$TAR" -cf "$TMP/tr/t2.tar" --transform 's/old/new/' --transform 's/newdir/FINAL/' olddir )
out=$("$TAR" -tf "$TMP/tr/t2.tar" | tr '\n' ',')
chk transform_multiple_order "$out" "FINAL/,FINAL/file.txt,FINAL/sub/,FINAL/sub/inner.txt,"
( cd "$TMP/tr/src" && "$TAR" -cf "$TMP/tr/nth.tar" --transform 's/a/X/2' aaa )
out=$("$TAR" -tf "$TMP/tr/nth.tar" | tr '\n' ',')
chk transform_nth "$out" "aXa,"
( cd "$TMP/tr/src" && "$TAR" -cf "$TMP/tr/g.tar" --transform 's/a/X/g' aaa )
out=$("$TAR" -tf "$TMP/tr/g.tar" | tr '\n' ',')
chk transform_global "$out" "XXX,"
( cd "$TMP/tr/src" && "$TAR" -cf "$TMP/tr/ng.tar" --transform 's/a/X/2g' aaa )
out=$("$TAR" -tf "$TMP/tr/ng.tar" | tr '\n' ',')
chk transform_nth_global "$out" "aXX,"
"$TAR" -xf "$TMP/tr/plain.tar" -C "$TMP/tr/out" --transform 's/old/new/'
chk transform_extract_rc "$?" "0"
chk transform_extract_new "$(cat "$TMP/tr/out/newdir/sub/inner.txt" 2>/dev/null)" "inner"
chk transform_extract_old "$([ -e "$TMP/tr/out/olddir" ] && echo present || echo absent)" "absent"
out=$("$TAR" -tf "$TMP/tr/plain.tar" --transform 's/old/new/' | tr '\n' ',')
chk transform_list_applied "$out" "newdir/,newdir/file.txt,newdir/sub/,newdir/sub/inner.txt,aaa,"

rm -rf "$TMP/st"
mkdir -p "$TMP/st/src/top/sub" "$TMP/st/out" "$TMP/st/out2" "$TMP/st/bad"
printf 'shallow\n' > "$TMP/st/src/top/a.txt"
printf 'deep\n' > "$TMP/st/src/top/sub/f.txt"
ln "$TMP/st/src/top/sub/f.txt" "$TMP/st/src/top/h.txt"
ln -s sub/f.txt "$TMP/st/src/top/l.txt"
( cd "$TMP/st/src" && "$TAR" -cf "$TMP/st/st.tar" top )
chk strip_create_rc "$?" "0"
"$TAR" -xf "$TMP/st/st.tar" -C "$TMP/st/out" --strip-components=1
chk strip1_rc "$?" "0"
chk strip1_top_absent "$([ -e "$TMP/st/out/top" ] && echo present || echo absent)" "absent"
chk strip1_file "$(cat "$TMP/st/out/a.txt" 2>/dev/null)" "shallow"
chk strip1_nested "$(cat "$TMP/st/out/sub/f.txt" 2>/dev/null)" "deep"
chk strip1_hardlink "$(stat -c %i "$TMP/st/out/h.txt")" "$(stat -c %i "$TMP/st/out/sub/f.txt")"
chk strip1_symlink "$(readlink "$TMP/st/out/l.txt")" "sub/f.txt"
out=$("$TAR" -tf "$TMP/st/st.tar" --strip-components=1 | tr '\n' ',')
chk strip_list_applied "$out" "a.txt,h.txt,l.txt,sub/,sub/f.txt,"
rm -rf "$TMP/st/s2" "$TMP/st/src2" "$TMP/st/out2"
mkdir -p "$TMP/st/src2/top/sub" "$TMP/st/out2"
printf 'shallow\n' > "$TMP/st/src2/top/a.txt"
printf 'deep2\n' > "$TMP/st/src2/top/sub/f.txt"
( cd "$TMP/st/src2" && "$TAR" -cf "$TMP/st/st2.tar" top )
"$TAR" -xf "$TMP/st/st2.tar" -C "$TMP/st/out2" --strip-components=2
chk strip2_rc "$?" "0"
chk strip2_skips_shallow "$([ -e "$TMP/st/out2/a.txt" ] && echo present || echo absent)" "absent"
chk strip2_keeps_deep "$(cat "$TMP/st/out2/f.txt" 2>/dev/null)" "deep2"
python3 - "$TMP/st/malformed.tar" <<'PY'
import sys, tarfile, io
with tarfile.open(sys.argv[1], "w", format=tarfile.USTAR_FORMAT) as tf:
    ti = tarfile.TarInfo("top/h.txt"); ti.type = tarfile.LNKTYPE
    ti.linkname = "single"; ti.mode = 0o644
    tf.addfile(ti)
    data = b"kept\n"
    ti = tarfile.TarInfo("top/keep.txt"); ti.size = len(data); ti.mode = 0o644
    tf.addfile(ti, io.BytesIO(data))
PY
"$TAR" -xf "$TMP/st/malformed.tar" -C "$TMP/st/bad" --strip-components=1
chk strip_malformed_hardlink_rc "$?" "0"
chk strip_malformed_hardlink_skipped "$([ -e "$TMP/st/bad/h.txt" ] && echo present || echo absent)" "absent"
chk strip_malformed_hardlink_kept "$(cat "$TMP/st/bad/keep.txt" 2>/dev/null)" "kept"

rm -rf "$TMP/gl"
mkdir -p "$TMP/gl/src/a/b/c" "$TMP/gl/src/a/b/d"
printf 'keep\n' > "$TMP/gl/src/a/b/c/keep.txt"
printf 'drop\n' > "$TMP/gl/src/a/drop.tmp"
printf 'drop\n' > "$TMP/gl/src/a/b/drop.tmp"
printf 'drop\n' > "$TMP/gl/src/a/b/c/drop.tmp"
printf 'f1\n' > "$TMP/gl/src/f1.txt"
printf 'fA\n' > "$TMP/gl/src/fA.txt"
printf 'fspace\n' > "$TMP/gl/src/f .txt"
( cd "$TMP/gl/src" && "$TAR" -cf "$TMP/gl/star.tar" --exclude 'a/**/drop.tmp' a )
out=$("$TAR" -tf "$TMP/gl/star.tar" | tr '\n' ',')
chk exclude_doublestar "$out" "a/,a/b/,a/b/c/,a/b/c/keep.txt,a/b/d/,"
( cd "$TMP/gl/src" && "$TAR" -cf "$TMP/gl/star2.tar" --exclude '**/*.tmp' a )
out=$("$TAR" -tf "$TMP/gl/star2.tar" | tr '\n' ',')
chk exclude_doublestar_lead "$out" "a/,a/b/,a/b/c/,a/b/c/keep.txt,a/b/d/,"
( cd "$TMP/gl/src" && "$TAR" -cf "$TMP/gl/digit.tar" --exclude 'f[[:digit:]].txt' f1.txt fA.txt 'f .txt' )
out=$("$TAR" -tf "$TMP/gl/digit.tar" | tr '\n' ',')
chk exclude_posix_digit "$out" "fA.txt,f .txt,"
( cd "$TMP/gl/src" && "$TAR" -cf "$TMP/gl/alpha.tar" --exclude 'f[[:alpha:]].txt' f1.txt fA.txt 'f .txt' )
out=$("$TAR" -tf "$TMP/gl/alpha.tar" | tr '\n' ',')
chk exclude_posix_alpha "$out" "f1.txt,f .txt,"
( cd "$TMP/gl/src" && "$TAR" -cf "$TMP/gl/space.tar" --exclude 'f[[:space:]].txt' f1.txt fA.txt 'f .txt' )
out=$("$TAR" -tf "$TMP/gl/space.tar" | tr '\n' ',')
chk exclude_posix_space "$out" "f1.txt,fA.txt,"
( cd "$TMP/gl/src" && "$TAR" -cf "$TMP/gl/neg.tar" --exclude 'f[![:digit:]].txt' f1.txt fA.txt 'f .txt' )
out=$("$TAR" -tf "$TMP/gl/neg.tar" | tr '\n' ',')
chk exclude_posix_neg "$out" "f1.txt,"

# --- ln, stat -c and chown -h coherence (0.1.720) ---
rm -rf "$TMP/tools"
mkdir -p "$TMP/tools/dir"
printf 'data\n' > "$TMP/tools/file"
chmod 640 "$TMP/tools/file"
chmod 750 "$TMP/tools/dir"
"$B/ln_host_bin" -s file "$TMP/tools/link"
chk ln_symlink_rc "$?" "0"
"$B/ln_host_bin" "$TMP/tools/file" "$TMP/tools/hard"
chk ln_hardlink_rc "$?" "0"
chk ln_hardlink_inode "$(stat -c %i "$TMP/tools/hard")" "$(stat -c %i "$TMP/tools/file")"
u="$(stat -c %U:%G "$TMP/tools/file")"
chk stat_c_file "$("$B/stat_host_bin" -c '%a %U:%G %n' "$TMP/tools/file")" "640 $u $TMP/tools/file"
chk stat_c_dir "$("$B/stat_host_bin" -c '%a %U:%G %n' "$TMP/tools/dir")" "750 $u $TMP/tools/dir"
lid="$(id -u):$(id -g)"
ulink="$(stat -c %U:%G "$TMP/tools/link")"
chk stat_c_link "$("$B/stat_host_bin" -c '%a %U:%G %n' "$TMP/tools/link")" "777 $ulink $TMP/tools/link"
if [ "$(id -u)" = "0" ]; then
    "$B/chown_host_bin" -h 4242:4343 "$TMP/tools/link"
    chk chown_h_rc "$?" "0"
    chk chown_h_link_uid "$(stat -c %u "$TMP/tools/link")" "4242"
    chk chown_h_link_gid "$(stat -c %g "$TMP/tools/link")" "4343"
    chk chown_h_target_untouched "$(stat -c %u "$TMP/tools/file")" "0"
    chk stat_c_link_after "$("$B/stat_host_bin" -c '%a %n' "$TMP/tools/link")" "777 $TMP/tools/link"
else
    "$B/chown_host_bin" -h "$lid" "$TMP/tools/link"
    chk chown_h_self_rc "$?" "0"
    chk chown_h_self_link "$(stat -c %u:%g "$TMP/tools/link")" "$lid"
    chk chown_h_self_target "$(stat -c %u:%g "$TMP/tools/file")" "$lid"
fi

# --- pax and GNU long headers + symlink owner (0.1.725) ---
rm -rf "$TMP/ext"
mkdir -p "$TMP/ext/src" "$TMP/ext/out" "$TMP/ext/outg" "$TMP/ext/outp"
DEEP=$(python3 -c 'print("/".join(["dir%02d" % i + "y" * 35 for i in range(6)]))')
mkdir -p "$TMP/ext/src/$DEEP"
printf 'deep pax\n' > "$TMP/ext/src/$DEEP/file.txt"
( cd "$TMP/ext/src" && ln -s "$DEEP/file.txt" longlink && printf 'short\n' > top.txt && "$TAR" -cf "$TMP/ext/pax.tar" "$DEEP" longlink top.txt )
chk pax_create_rc "$?" "0"
chk pax_first_type "$(python3 -c 'import sys; print(chr(open(sys.argv[1],"rb").read()[156]))' "$TMP/ext/pax.tar")" "x"
chk pax_fields "$(python3 - "$TMP/ext/pax.tar" <<'PY'
import sys, tarfile
with tarfile.open(sys.argv[1]) as tf:
    ms = tf.getmembers()
    d = ms[1]; s = ms[2]
    print("%s %s %s %s" % ("path" in d.pax_headers, "size" in d.pax_headers, "mtime" in d.pax_headers, "linkpath" in s.pax_headers))
PY
)" "True True True True"
out=$("$TAR" -tf "$TMP/ext/pax.tar" | tr '\n' ',')
chk pax_list "$out" "$DEEP/,$DEEP/file.txt,longlink,top.txt,"
"$TAR" -xf "$TMP/ext/pax.tar" -C "$TMP/ext/out"
chk pax_extract_rc "$?" "0"
chk pax_deep_content "$(cat "$TMP/ext/out/$DEEP/file.txt" 2>/dev/null)" "deep pax"
chk pax_long_link "$(readlink "$TMP/ext/out/longlink")" "$DEEP/file.txt"
( cd "$TMP/ext/src" && "$TAR" --format=pax -cf "$TMP/ext/force.tar" top.txt )
chk format_pax_rc "$?" "0"
chk format_pax_fields "$(python3 - "$TMP/ext/force.tar" <<'PY'
import sys, tarfile
with tarfile.open(sys.argv[1]) as tf:
    m = tf.getmembers()[0]
    print("%s %s %s" % (m.pax_headers.get("path"), m.pax_headers.get("size"), m.pax_headers.get("mtime") is not None))
PY
)" "top.txt 6 True"
"$TAR" --format=ustar -cf "$TMP/ext/u.tar" "$DEEP" >/dev/null 2>&1
chk format_ustar_refuses_long "$?" "2"
( cd "$TMP/ext/src" && "$TAR" --format=gnu -cf "$TMP/ext/gnu.tar" "$DEEP" longlink top.txt )
chk gnu_create_rc "$?" "0"
chk gnu_types "$(python3 - "$TMP/ext/gnu.tar" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
types = set()
for i in range(0, len(d) - 511, 512):
    if d[i:i+100].strip(b"\0"):
        t = d[i+156:i+157]
        if t in (b"L", b"K", b"0", b"2", b"5"):
            types.add(t.decode())
print("K L" if "K" in types and "L" in types else "".join(sorted(types)))
PY
)" "K L"
chk gnu_py_name "$(python3 - "$TMP/ext/gnu.tar" <<'PY'
import sys, tarfile
with tarfile.open(sys.argv[1]) as tf:
    ms = tf.getmembers()
    print("%d %d %d %d %d" % (len(ms), len(ms[1].name) > 200, len(ms[2].linkname) > 200, ms[2].linkname == ms[1].name, ms[1].name == ms[0].name + "/file.txt"))
PY
)" "4 1 1 1 1"
out=$("$TAR" -tf "$TMP/ext/gnu.tar" | tr '\n' ',')
chk gnu_list "$out" "$DEEP/,$DEEP/file.txt,longlink,top.txt,"
"$TAR" -xf "$TMP/ext/gnu.tar" -C "$TMP/ext/outg"
chk gnu_extract_rc "$?" "0"
chk gnu_deep_content "$(cat "$TMP/ext/outg/$DEEP/file.txt" 2>/dev/null)" "deep pax"
chk gnu_long_link "$(readlink "$TMP/ext/outg/longlink")" "$DEEP/file.txt"
# GNU longname/longlink written by Python tarfile, read by our tar.
python3 - "$TMP/ext/gpy.tar" <<'PY'
import sys, tarfile, io
deep="/".join(["g%02d" % i + "w" * 35 for i in range(6)])
with tarfile.open(sys.argv[1], "w", format=tarfile.GNU_FORMAT) as tf:
    data = b"gnu py\n"
    ti = tarfile.TarInfo(deep + "/f.txt"); ti.size = len(data); ti.mode = 0o644; ti.mtime = 1000
    tf.addfile(ti, io.BytesIO(data))
    ti = tarfile.TarInfo("gl"); ti.type = tarfile.SYMTYPE; ti.linkname = deep + "/f.txt"; ti.mode = 0o777; ti.mtime = 1000
    tf.addfile(ti)
PY
GWD=$(python3 -c 'print("/".join(["g%02d" % i + "w" * 35 for i in range(6)]))')
out=$("$TAR" -tf "$TMP/ext/gpy.tar" | tr '\n' ',')
chk gnu_read_list "$out" "$GWD/f.txt,gl,"
mkdir -p "$TMP/ext/outgnu"
"$TAR" -xf "$TMP/ext/gpy.tar" -C "$TMP/ext/outgnu"
chk gnu_read_extract_rc "$?" "0"
chk gnu_read_content "$(cat "$TMP/ext/outgnu/$GWD/f.txt" 2>/dev/null)" "gnu py"
chk gnu_read_link "$(readlink "$TMP/ext/outgnu/gl")" "$GWD/f.txt"
# pax path/linkpath/mtime written by Python tarfile + symlink owner via lchown.
python3 - "$TMP/ext/py.tar" <<'PY'
import sys, tarfile, io
with tarfile.open(sys.argv[1], "w", format=tarfile.PAX_FORMAT) as tf:
    deep = "/".join(["p%02d" % i + "z" * 35 for i in range(6)])
    data = b"pax deep\n"
    ti = tarfile.TarInfo(deep + "/f.txt"); ti.size = len(data); ti.mode = 0o640
    ti.mtime = 1577934245; ti.uid = 4242; ti.gid = 4343
    tf.addfile(ti, io.BytesIO(data))
    ti = tarfile.TarInfo("sl"); ti.type = tarfile.SYMTYPE; ti.linkname = deep + "/f.txt"
    ti.uid = 4242; ti.gid = 4343; ti.mtime = 1577934245
    tf.addfile(ti)
PY
PDEEP=$(python3 -c 'print("/".join(["p%02d" % i + "z" * 35 for i in range(6)]))')
out=$("$TAR" -tf "$TMP/ext/py.tar" | tr '\n' ',')
chk pax_read_list "$out" "$PDEEP/f.txt,sl,"
chk pax_read_list_path "$(python3 -c 'import sys; print(len(sys.argv[1]))' "$PDEEP")" "233"
"$TAR" -xf "$TMP/ext/py.tar" -C "$TMP/ext/outp"
chk pax_read_extract_rc "$?" "0"
chk pax_read_content "$(cat "$TMP/ext/outp/$PDEEP/f.txt" 2>/dev/null)" "pax deep"
chk pax_read_mode "$(stat -c %a "$TMP/ext/outp/$PDEEP/f.txt")" "640"
chk pax_read_mtime "$(stat -c %Y "$TMP/ext/outp/$PDEEP/f.txt")" "1577934245"
chk pax_read_link "$(readlink "$TMP/ext/outp/sl")" "$PDEEP/f.txt"
if [ "$(id -u)" = "0" ]; then
    chk symlink_lchown_uid "$(stat -c %u "$TMP/ext/outp/sl")" "4242"
    chk symlink_lchown_gid "$(stat -c %g "$TMP/ext/outp/sl")" "4343"
else
    chk symlink_lchown_uid "$(stat -c %u "$TMP/ext/outp/sl")" "$(id -u)"
    chk symlink_lchown_gid "$(stat -c %g "$TMP/ext/outp/sl")" "$(id -g)"
fi
# pax size= overrides the ustar size field (0 in the fallback header).
python3 - "$TMP/ext/size.tar" <<'PY'
import sys
def hdr(name, size, typ=b"0"):
    b = bytearray(512)
    b[0:len(name)] = name.encode(); b[100:108] = b"0000644\0"
    b[108:116] = b"0000000\0"; b[116:124] = b"0000000\0"
    b[124:136] = ("%011o\0" % size).encode(); b[136:148] = b"00000000000\0"
    b[148:156] = b"        "; b[156:157] = typ
    b[257:263] = b"ustar\0"; b[263:265] = b"00"
    b[148:156] = ("%06o\0 " % sum(b)).encode()
    return bytes(b)
def rec(kv):
    body = kv.encode() + b"\n"; n = len(body) + 2
    while len(str(n)) + 1 + len(body) != n:
        n = len(str(n)) + 1 + len(body)
    return str(n).encode() + b" " + body
body = rec("size=6") + rec("path=p.txt")
ph = hdr("PaxHeaders/p.txt", len(body), b"x")
payload = (body + b"\0" * 512)[:((len(body) + 511) // 512) * 512]
open(sys.argv[1], "wb").write(ph + payload + hdr("trunc", 0) + b"hello\n" + b"\0" * 506 + hdr("after.txt", 3) + b"ok\n" + b"\0" * 509 + b"\0" * 1024)
PY
mkdir -p "$TMP/ext/outsize"
"$TAR" -xf "$TMP/ext/size.tar" -C "$TMP/ext/outsize"
chk pax_size_rc "$?" "0"
chk pax_size_content "$(cat "$TMP/ext/outsize/p.txt" 2>/dev/null)" "hello"
chk pax_size_next "$(cat "$TMP/ext/outsize/after.txt" 2>/dev/null)" "ok"
# -t applies --transform and --strip-components, even on pax names.
out=$("$TAR" -tf "$TMP/ext/pax.tar" --transform 's/dir/d/' --strip-components=1 | tr '\n' ',')
LISTEXP=$(python3 -c 'd="/".join(["dir%02d" % i + "y" * 35 for i in range(1, 6)]); print(d+"/,"+d+"/file.txt,")')
chk pax_list_xform_strip "$out" "$LISTEXP"
# -z gzip round trip with pax long names.
( cd "$TMP/ext/src" && "$TAR" -czf "$TMP/ext/long.tgz" "$DEEP" longlink )
chk pax_gzip_create_rc "$?" "0"
mkdir -p "$TMP/ext/outz"
"$TAR" -xzf "$TMP/ext/long.tgz" -C "$TMP/ext/outz"
chk pax_gzip_extract_rc "$?" "0"
chk pax_gzip_content "$(cat "$TMP/ext/outz/$DEEP/file.txt" 2>/dev/null)" "deep pax"
chk pax_gzip_link "$(readlink "$TMP/ext/outz/longlink")" "$DEEP/file.txt"

# --- append/delete, wildcards/-T, --occurrence, owner dirs (0.1.790) ---
rm -rf "$TMP/ap"
mkdir -p "$TMP/ap/src" "$TMP/ap/out"
printf 'one\n' > "$TMP/ap/src/a.txt"
printf 'two\n' > "$TMP/ap/src/b.txt"
printf 'three\n' > "$TMP/ap/src/c.txt"
( cd "$TMP/ap/src" && "$TAR" -cf "$TMP/ap/a.tar" a.txt )
( cd "$TMP/ap/src" && "$TAR" -rf "$TMP/ap/a.tar" b.txt )
chk append_r_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk append_r_list "$out" "a.txt,b.txt,"
( cd "$TMP/ap/src" && "$TAR" --append -f "$TMP/ap/a.tar" c.txt )
chk append_long_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk append_long_list "$out" "a.txt,b.txt,c.txt,"
chk append_trailer "$(python3 - "$TMP/ap/a.tar" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
print("%d %d" % (len(d) % 512 == 0 and d[-1024:] == b"\0" * 1024, len(d) % 10240 == 0))
PY
)" "1 0"
chk append_python_valid "$(python3 -c 'import tarfile,sys; print(",".join(tarfile.open(sys.argv[1]).getnames()))' "$TMP/ap/a.tar")" "a.txt,b.txt,c.txt"
"$TAR" -xf "$TMP/ap/a.tar" -C "$TMP/ap/out"
chk append_extract_rc "$?" "0"
chk append_extract_b "$(cat "$TMP/ap/out/b.txt")" "two"
chk append_extract_c "$(cat "$TMP/ap/out/c.txt")" "three"
rm -f "$TMP/ap/new.tar"
( cd "$TMP/ap/src" && "$TAR" -rf "$TMP/ap/new.tar" a.txt )
chk append_new_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/new.tar" | tr '\n' ',')
chk append_new_list "$out" "a.txt,"
"$TAR" --delete -f "$TMP/ap/a.tar" b.txt
chk delete_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk delete_list "$out" "a.txt,c.txt,"
chk delete_python_valid "$(python3 -c 'import tarfile,sys; print(",".join(tarfile.open(sys.argv[1]).getnames()))' "$TMP/ap/a.tar")" "a.txt,c.txt"
rm -rf "$TMP/ap/out2"
mkdir -p "$TMP/ap/out2"
"$TAR" -xf "$TMP/ap/a.tar" -C "$TMP/ap/out2"
chk delete_extract_rc "$?" "0"
chk delete_extract_c "$(cat "$TMP/ap/out2/c.txt")" "three"
chk delete_b_absent "$([ -e "$TMP/ap/out2/b.txt" ] && echo present || echo absent)" "absent"
"$TAR" --delete -f "$TMP/ap/a.tar" a.txt
chk delete_first_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk delete_first_list "$out" "c.txt,"
"$TAR" --delete -f "$TMP/ap/a.tar" missing.txt
chk delete_missing_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk delete_missing_kept "$out" "c.txt,"
( cd "$TMP/ap/src" && "$TAR" -rf "$TMP/ap/a.tar" a.txt b.txt )
printf 'a.txt\nb.txt\n' > "$TMP/ap/dellist"
"$TAR" --delete -f "$TMP/ap/a.tar" -T "$TMP/ap/dellist"
chk delete_T_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk delete_T_list "$out" "c.txt,"
printf '*.txt\n' > "$TMP/ap/allpat"
"$TAR" --delete -f "$TMP/ap/a.tar" --wildcards -T "$TMP/ap/allpat"
chk delete_wild_rc "$?" "0"
out=$("$TAR" -tf "$TMP/ap/a.tar" | tr '\n' ',')
chk delete_wild_empty "$out" ""
chk delete_wild_python "$(python3 -c 'import tarfile,sys; print(len(tarfile.open(sys.argv[1]).getnames()))' "$TMP/ap/a.tar")" "0"
( cd "$TMP/ap/src" && "$TAR" -czf "$TMP/ap/a.tgz" a.txt )
( cd "$TMP/ap/src" && "$TAR" -rf "$TMP/ap/a.tgz" b.txt ) >/dev/null 2>&1
chk append_compressed_refused "$?" "2"
"$TAR" --delete -f "$TMP/ap/a.tgz" a.txt >/dev/null 2>&1
chk delete_compressed_refused "$?" "2"

# --wildcards with -T and --occurrence=N (duplicated names).
python3 - "$TMP/ap/dup.tar" <<'PY'
import sys, tarfile, io
with tarfile.open(sys.argv[1], "w", format=tarfile.USTAR_FORMAT) as tf:
    for name, data in [("keep.txt", b"keep\n"), ("foo1.txt", b"1\n"),
                       ("dup.txt", b"first\n"), ("foo2.log", b"2\n"),
                       ("dup.txt", b"second\n")]:
        ti = tarfile.TarInfo(name); ti.size = len(data); ti.mode = 0o644
        ti.mtime = 1577934245
        tf.addfile(ti, io.BytesIO(data))
PY
printf '*.txt\n' > "$TMP/ap/txtlist"
out=$("$TAR" -tf "$TMP/ap/dup.tar" -T "$TMP/ap/txtlist" | tr '\n' ',')
chk T_literal_no_match "$out" ""
out=$("$TAR" -tf "$TMP/ap/dup.tar" --wildcards -T "$TMP/ap/txtlist" | tr '\n' ',')
chk wildcards_T "$out" "keep.txt,foo1.txt,dup.txt,dup.txt,"
out=$("$TAR" -tf "$TMP/ap/dup.tar" --wildcards --no-wildcards -T "$TMP/ap/txtlist" | tr '\n' ',')
chk no_wildcards_T "$out" ""
printf 'dup.txt\n' > "$TMP/ap/duplist"
out=$("$TAR" -tf "$TMP/ap/dup.tar" --occurrence=2 -T "$TMP/ap/duplist" | tr '\n' ',')
chk occurrence_list2 "$out" "dup.txt,"
rm -rf "$TMP/ap/occ1" "$TMP/ap/occ2"
mkdir -p "$TMP/ap/occ1" "$TMP/ap/occ2"
"$TAR" -xf "$TMP/ap/dup.tar" --occurrence=1 -T "$TMP/ap/duplist" -C "$TMP/ap/occ1"
chk occurrence_x_rc "$?" "0"
chk occurrence_x1 "$(cat "$TMP/ap/occ1/dup.txt")" "first"
"$TAR" -xf "$TMP/ap/dup.tar" --occurrence=2 -T "$TMP/ap/duplist" -C "$TMP/ap/occ2"
chk occurrence_x2 "$(cat "$TMP/ap/occ2/dup.txt")" "second"
out=$("$TAR" -tf "$TMP/ap/dup.tar" --occurrence=3 -T "$TMP/ap/duplist" | tr '\n' ',')
chk occurrence_none "$out" ""
out=$("$TAR" -tf "$TMP/ap/dup.tar" --wildcards --occurrence=1 -T "$TMP/ap/txtlist" | tr '\n' ',')
chk wildcards_occ "$out" "keep.txt,foo1.txt,dup.txt,"
"$TAR" -tf "$TMP/ap/dup.tar" --occurrence=0 -T "$TMP/ap/duplist" >/dev/null 2>&1
chk occurrence_zero_refused "$?" "2"

# Directory owner restore and --same-owner/--no-same-owner.
python3 - "$TMP/ap/own.tar" <<'PY'
import sys, tarfile, io
with tarfile.open(sys.argv[1], "w", format=tarfile.USTAR_FORMAT) as tf:
    ti = tarfile.TarInfo("odir"); ti.type = tarfile.DIRTYPE; ti.mode = 0o755
    ti.uid = 4242; ti.gid = 4343; ti.mtime = 1577934245
    tf.addfile(ti)
    data = b"in dir\n"
    ti = tarfile.TarInfo("odir/f.txt"); ti.size = len(data); ti.mode = 0o644
    ti.uid = 4242; ti.gid = 4343; ti.mtime = 1577934245
    tf.addfile(ti, io.BytesIO(data))
PY
mkdir -p "$TMP/ap/o1" "$TMP/ap/o2"
"$TAR" -xf "$TMP/ap/own.tar" -C "$TMP/ap/o1" --same-owner
chk same_owner_rc "$?" "0"
"$TAR" -xf "$TMP/ap/own.tar" -C "$TMP/ap/o2" --no-same-owner
chk no_same_owner_rc "$?" "0"
if [ "$(id -u)" = "0" ]; then
    chk dir_owner_uid "$(stat -c %u "$TMP/ap/o1/odir")" "4242"
    chk dir_owner_gid "$(stat -c %g "$TMP/ap/o1/odir")" "4343"
    chk dir_file_owner_uid "$(stat -c %u "$TMP/ap/o1/odir/f.txt")" "4242"
    chk no_same_owner_dir_uid "$(stat -c %u "$TMP/ap/o2/odir")" "0"
    chk no_same_owner_file_uid "$(stat -c %u "$TMP/ap/o2/odir/f.txt")" "0"
else
    chk dir_owner_uid "$(stat -c %u "$TMP/ap/o1/odir")" "$(id -u)"
    chk dir_owner_gid "$(stat -c %g "$TMP/ap/o1/odir")" "$(id -g)"
    chk dir_file_owner_uid "$(stat -c %u "$TMP/ap/o1/odir/f.txt")" "$(id -u)"
    chk no_same_owner_dir_uid "$(stat -c %u "$TMP/ap/o2/odir")" "$(id -u)"
    chk no_same_owner_file_uid "$(stat -c %u "$TMP/ap/o2/odir/f.txt")" "$(id -u)"
fi

# --- no temporary files left behind ---
chk no_tmp_left "$(ls /tmp/.tar-*.tmp 2>/dev/null | wc -l | tr -d ' ')" "0"

echo "tar host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
