#!/bin/sh
# Host functional tests for the real /bin/zip, /bin/unzip, /bin/bzip2,
# /bin/bunzip2, /bin/bzcat, /bin/xz, /bin/unxz, /bin/xzcat and for the
# tar -z/-j/-J codecs (0.1.841).  Each tool is built from its real source with
# -DWC_HOST and compared against the system tools and Python's zipfile/bz2/lzma
# reference implementations on the host filesystem.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
ZIP="$B/zip_host_bin"
UNZIP="$B/unzip_host_bin"
BZ="$B/bzip2_host_bin"
XZ="$B/xz_host_bin"
TAR="$B/tar_host_bin"
TMP=$(mktemp -d /tmp/wc_compress_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
export TZ=UTC
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
bad() {
    name=$1; got=$2
    if [ "$got" = "0" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: 0"; fi
}

SRC="$TMP/src"
mkdir -p "$SRC/sub"
printf 'hello zip bzip2 xz\nline two\n' > "$SRC/note.txt"
python3 -c 'import sys; sys.stdout.buffer.write(bytes(range(256)) * 40)' > "$SRC/bin.dat"
printf 'inner\n' > "$SRC/sub/inner.txt"
touch -t 202403151234.56 "$SRC/note.txt" "$SRC/bin.dat" "$SRC/sub/inner.txt" "$SRC/sub"
EXPECT=$(python3 -c 'import calendar; print(calendar.timegm((2024,3,15,12,34,56)))')

# ============================ ZIP ==========================================
cd "$SRC" || exit 1
"$ZIP" -r "$TMP/ours.zip" note.txt bin.dat sub
chk zip_create_rc "$?" "0"
chk zip_magic "$(od -An -tx1 -N4 "$TMP/ours.zip" | tr -d ' \n')" "504b0304"
python3 - "$TMP/ours.zip" "$SRC" <<'PY'
import sys, zipfile, os
z = zipfile.ZipFile(sys.argv[1])
names = z.namelist()
assert 'note.txt' in names and 'bin.dat' in names and 'sub/' in names and 'sub/inner.txt' in names, names
assert z.testzip() is None
src = sys.argv[2]
assert z.read('note.txt') == open(os.path.join(src, 'note.txt'), 'rb').read()
assert z.read('bin.dat') == open(os.path.join(src, 'bin.dat'), 'rb').read()
assert z.read('sub/inner.txt') == open(os.path.join(src, 'sub/inner.txt'), 'rb').read()
i = z.getinfo('note.txt')
assert i.date_time == (2024, 3, 15, 12, 34, 56), i.date_time
assert i.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED), i.compress_type
assert z.getinfo('bin.dat').compress_type == zipfile.ZIP_DEFLATED
PY
chk zip_python_ref "$?" "0"

if command -v unzip >/dev/null 2>&1; then
    mkdir -p "$TMP/hostout"
    unzip -q -o "$TMP/ours.zip" -d "$TMP/hostout"
    chk zip_host_unzip_rc "$?" "0"
    chk zip_host_text "$(cmp -s "$TMP/hostout/note.txt" "$SRC/note.txt"; echo $?)" "0"
    chk zip_host_bin "$(cmp -s "$TMP/hostout/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
    chk zip_host_nested "$(cmp -s "$TMP/hostout/sub/inner.txt" "$SRC/sub/inner.txt"; echo $?)" "0"
    chk zip_host_mtime "$(stat -c %Y "$TMP/hostout/note.txt")" "$EXPECT"
    unzip -l "$TMP/ours.zip" | grep -q '2024-03-15 12:34'
    chk zip_host_list_date "$?" "0"
    unzip -t "$TMP/ours.zip" >/dev/null 2>&1
    chk zip_host_test "$?" "0"
fi

out=$("$UNZIP" -l "$TMP/ours.zip")
chk unzip_list_rc "$?" "0"
printf '%s\n' "$out" | grep -q 'note.txt'
chk unzip_list_name "$?" "0"
printf '%s\n' "$out" | grep -q 'sub/inner.txt'
chk unzip_list_nested "$?" "0"
printf '%s\n' "$out" | grep -q '2024-03-15 12:34'
chk unzip_list_date "$?" "0"
printf '%s\n' "$out" | grep -q 'line'
chk unzip_list_no_content "$?" "1"

mkdir -p "$TMP/ourout"
"$UNZIP" -q -d "$TMP/ourout" "$TMP/ours.zip"
chk unzip_d_rc "$?" "0"
chk unzip_text "$(cmp -s "$TMP/ourout/note.txt" "$SRC/note.txt"; echo $?)" "0"
chk unzip_bin "$(cmp -s "$TMP/ourout/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
chk unzip_nested "$(cmp -s "$TMP/ourout/sub/inner.txt" "$SRC/sub/inner.txt"; echo $?)" "0"
chk unzip_mtime "$(stat -c %Y "$TMP/ourout/note.txt")" "$EXPECT"

# add an entry to an existing archive, and replace an entry with the same name
"$ZIP" "$TMP/add.zip" note.txt
chk zip_add_first_rc "$?" "0"
"$ZIP" "$TMP/add.zip" bin.dat
chk zip_add_second_rc "$?" "0"
printf 'first version\n' > "$SRC/updateme.txt"
"$ZIP" "$TMP/add.zip" updateme.txt
printf 'second version\n' > "$SRC/updateme.txt"
"$ZIP" "$TMP/add.zip" updateme.txt
chk zip_replace_rc "$?" "0"
python3 - "$TMP/add.zip" <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
names = z.namelist()
assert names.count('updateme.txt') == 1, names
assert 'note.txt' in names and 'bin.dat' in names, names
assert z.read('updateme.txt') == b'second version\n'
assert z.testzip() is None
PY
chk zip_add_python "$?" "0"

# Host-created reference archive: our unzip must list and extract it.
if command -v zip >/dev/null 2>&1; then
    (cd "$SRC" && zip -q -r "$TMP/ref.zip" note.txt bin.dat sub)
    chk zip_ref_host_create "$?" "0"
    out=$("$UNZIP" -l "$TMP/ref.zip")
    chk unzip_host_zip_list_rc "$?" "0"
    printf '%s\n' "$out" | grep -q 'sub/inner.txt'
    chk unzip_host_zip_list_name "$?" "0"
    mkdir -p "$TMP/refout"
    "$UNZIP" -q -d "$TMP/refout" "$TMP/ref.zip"
    chk unzip_host_zip_extract_rc "$?" "0"
    chk unzip_host_zip_text "$(cmp -s "$TMP/refout/note.txt" "$SRC/note.txt"; echo $?)" "0"
    chk unzip_host_zip_bin "$(cmp -s "$TMP/refout/bin.dat" "$SRC/bin.dat"; echo $?)" "0"
    chk unzip_host_zip_nested "$(cmp -s "$TMP/refout/sub/inner.txt" "$SRC/sub/inner.txt"; echo $?)" "0"
    chk unzip_host_zip_mtime "$(stat -c %Y "$TMP/refout/note.txt")" "$EXPECT"
    # add to an archive created by the host zip
    cp "$TMP/ref.zip" "$TMP/refadd.zip"
    "$ZIP" "$TMP/refadd.zip" updateme.txt
    chk zip_add_to_host_rc "$?" "0"
    python3 - "$TMP/refadd.zip" "$SRC" <<'PY'
import sys, zipfile, os
z = zipfile.ZipFile(sys.argv[1])
assert z.testzip() is None
assert 'note.txt' in z.namelist() and 'updateme.txt' in z.namelist()
assert z.read('note.txt') == open(os.path.join(sys.argv[2], 'note.txt'), 'rb').read()
assert z.read('updateme.txt') == b'second version\n'
PY
    chk zip_add_to_host_python "$?" "0"
    if command -v unzip >/dev/null 2>&1; then
        unzip -t "$TMP/refadd.zip" >/dev/null 2>&1
        chk zip_add_to_host_unzip_test "$?" "0"
    fi
fi

printf 'not a zip archive\n' > "$TMP/bad.zip"
"$UNZIP" -d "$TMP/badout" "$TMP/bad.zip" >/dev/null 2>&1
rc=$?
[ "$rc" -ne 0 ]; chk unzip_corrupt_nonzero "$?" "0"

# ============================ bzip2 ========================================
mkdir -p "$TMP/bin"
ln -s "$BZ" "$TMP/bin/bzip2"
ln -s "$BZ" "$TMP/bin/bunzip2"
ln -s "$BZ" "$TMP/bin/bzcat"
cp "$SRC/note.txt" "$TMP/bz_orig"
cp "$TMP/bz_orig" "$TMP/bz_work"
"$BZ" "$TMP/bz_work"
chk bz_create_rc "$?" "0"
[ ! -e "$TMP/bz_work" ]; chk bz_removes_input "$?" "0"
python3 - "$TMP/bz_work.bz2" "$TMP/bz_orig" <<'PY'
import sys, bz2
assert bz2.decompress(open(sys.argv[1], 'rb').read()) == open(sys.argv[2], 'rb').read()
PY
chk bz_python_ref "$?" "0"
"$TMP/bin/bunzip2" -k "$TMP/bz_work.bz2"
chk bunzip2_k_rc "$?" "0"
chk bunzip2_k_content "$(cmp -s "$TMP/bz_work" "$TMP/bz_orig"; echo $?)" "0"
chk bunzip2_k_kept "$(test -f "$TMP/bz_work.bz2"; echo $?)" "0"
"$TMP/bin/bzcat" "$TMP/bz_work.bz2" > "$TMP/bz_cat.out"
chk bzcat_rc "$?" "0"
chk bzcat_content "$(cmp -s "$TMP/bz_cat.out" "$TMP/bz_orig"; echo $?)" "0"
"$BZ" -d -c "$TMP/bz_work.bz2" > "$TMP/bz_dc.out"
chk bz_dc_rc "$?" "0"
chk bz_dc_content "$(cmp -s "$TMP/bz_dc.out" "$TMP/bz_orig"; echo $?)" "0"
"$BZ" -t "$TMP/bz_work.bz2"
chk bz_test_rc "$?" "0"
chk bz_test_keeps "$(test -f "$TMP/bz_work.bz2"; echo $?)" "0"
for lvl in 1 5 9; do
    "$BZ" -$lvl -c "$TMP/bz_orig" > "$TMP/bz_l$lvl.bz2"
    chk "bz_level_${lvl}_rc" "$?" "0"
    python3 - "$TMP/bz_l$lvl.bz2" "$TMP/bz_orig" <<'PY'
import sys, bz2
assert bz2.decompress(open(sys.argv[1], 'rb').read()) == open(sys.argv[2], 'rb').read()
PY
    chk "bz_level_${lvl}_python" "$?" "0"
done
printf '' > "$TMP/empty"
"$BZ" -c "$TMP/empty" > "$TMP/empty.bz2"
chk bz_empty_create_rc "$?" "0"
python3 - "$TMP/empty.bz2" <<'PY'
import sys, bz2
assert bz2.decompress(open(sys.argv[1], 'rb').read()) == b''
PY
chk bz_empty_python "$?" "0"
"$BZ" -d -c "$TMP/empty.bz2" | wc -c | grep -qx '0'
chk bz_empty_roundtrip "$?" "0"

if command -v bzip2 >/dev/null 2>&1; then
    bzip2 -t "$TMP/bz_work.bz2" 2>/dev/null
    chk bz_host_test_ours "$?" "0"
    bzip2 -dc "$TMP/bz_work.bz2" > "$TMP/bz_host_dc.out"
    chk bz_host_dc_rc "$?" "0"
    chk bz_host_dc_content "$(cmp -s "$TMP/bz_host_dc.out" "$TMP/bz_orig"; echo $?)" "0"
    bzip2 -9 -c "$TMP/bz_orig" > "$TMP/bz_ref.bz2"
    "$BZ" -t "$TMP/bz_ref.bz2"
    chk bz_ours_test_host "$?" "0"
    "$BZ" -d -c "$TMP/bz_ref.bz2" > "$TMP/bz_ours_dc.out"
    chk bz_ours_dc_host_rc "$?" "0"
    chk bz_ours_dc_host_content "$(cmp -s "$TMP/bz_ours_dc.out" "$TMP/bz_orig"; echo $?)" "0"
fi
# Python-generated reference stream, always checked.
python3 - "$TMP/bz_orig" > "$TMP/bz_pyref.bz2" <<'PY'
import sys, bz2
sys.stdout.buffer.write(bz2.compress(open(sys.argv[1], 'rb').read(), 9))
PY
"$TMP/bin/bunzip2" -d -c "$TMP/bz_pyref.bz2" > "$TMP/bz_pyref.out"
chk bz_pyref_rc "$?" "0"
chk bz_pyref_content "$(cmp -s "$TMP/bz_pyref.out" "$TMP/bz_orig"; echo $?)" "0"

# ============================ xz ===========================================
ln -s "$XZ" "$TMP/bin/xz"
ln -s "$XZ" "$TMP/bin/unxz"
ln -s "$XZ" "$TMP/bin/xzcat"
cp "$SRC/note.txt" "$TMP/xz_orig"
cp "$TMP/xz_orig" "$TMP/xz_work"
"$XZ" "$TMP/xz_work"
chk xz_create_rc "$?" "0"
[ ! -e "$TMP/xz_work" ]; chk xz_removes_input "$?" "0"
chk xz_magic "$(od -An -tx1 -N6 "$TMP/xz_work.xz" | tr -d ' \n')" "fd377a585a00"
python3 - "$TMP/xz_work.xz" "$TMP/xz_orig" <<'PY'
import sys, lzma
assert lzma.decompress(open(sys.argv[1], 'rb').read()) == open(sys.argv[2], 'rb').read()
PY
chk xz_python_ref "$?" "0"
"$TMP/bin/unxz" -k "$TMP/xz_work.xz"
chk unxz_k_rc "$?" "0"
chk unxz_k_content "$(cmp -s "$TMP/xz_work" "$TMP/xz_orig"; echo $?)" "0"
chk unxz_k_kept "$(test -f "$TMP/xz_work.xz"; echo $?)" "0"
"$TMP/bin/xzcat" "$TMP/xz_work.xz" > "$TMP/xz_cat.out"
chk xzcat_rc "$?" "0"
chk xzcat_content "$(cmp -s "$TMP/xz_cat.out" "$TMP/xz_orig"; echo $?)" "0"
"$XZ" -d -c "$TMP/xz_work.xz" > "$TMP/xz_dc.out"
chk xz_dc_rc "$?" "0"
chk xz_dc_content "$(cmp -s "$TMP/xz_dc.out" "$TMP/xz_orig"; echo $?)" "0"
"$XZ" -t "$TMP/xz_work.xz"
chk xz_test_rc "$?" "0"
chk xz_test_keeps "$(test -f "$TMP/xz_work.xz"; echo $?)" "0"
for lvl in 1 5 9; do
    "$XZ" -$lvl -c "$TMP/xz_orig" > "$TMP/xz_l$lvl.xz"
    chk "xz_level_${lvl}_rc" "$?" "0"
    python3 - "$TMP/xz_l$lvl.xz" "$TMP/xz_orig" <<'PY'
import sys, lzma
assert lzma.decompress(open(sys.argv[1], 'rb').read()) == open(sys.argv[2], 'rb').read()
PY
    chk "xz_level_${lvl}_python" "$?" "0"
done
printf '' > "$TMP/empty"
"$XZ" -c "$TMP/empty" > "$TMP/empty.xz"
chk xz_empty_create_rc "$?" "0"
python3 - "$TMP/empty.xz" <<'PY'
import sys, lzma
assert lzma.decompress(open(sys.argv[1], 'rb').read()) == b''
PY
chk xz_empty_python "$?" "0"
"$XZ" -d -c "$TMP/empty.xz" | wc -c | grep -qx '0'
chk xz_empty_roundtrip "$?" "0"

if command -v xz >/dev/null 2>&1; then
    xz -t "$TMP/xz_work.xz" 2>/dev/null
    chk xz_host_test_ours "$?" "0"
    xz -dc "$TMP/xz_work.xz" > "$TMP/xz_host_dc.out"
    chk xz_host_dc_rc "$?" "0"
    chk xz_host_dc_content "$(cmp -s "$TMP/xz_host_dc.out" "$TMP/xz_orig"; echo $?)" "0"
    xz -9 -c "$TMP/xz_orig" > "$TMP/xz_ref.xz"
    "$XZ" -t "$TMP/xz_ref.xz"
    chk xz_ours_test_host "$?" "0"
    "$XZ" -d -c "$TMP/xz_ref.xz" > "$TMP/xz_ours_dc.out"
    chk xz_ours_dc_host_rc "$?" "0"
    chk xz_ours_dc_host_content "$(cmp -s "$TMP/xz_ours_dc.out" "$TMP/xz_orig"; echo $?)" "0"
fi
python3 - "$TMP/xz_orig" > "$TMP/xz_pyref.xz" <<'PY'
import sys, lzma
sys.stdout.buffer.write(lzma.compress(open(sys.argv[1], 'rb').read(), format=lzma.FORMAT_XZ, preset=9))
PY
"$TMP/bin/unxz" -d -c "$TMP/xz_pyref.xz" > "$TMP/xz_pyref.out"
chk xz_pyref_rc "$?" "0"
chk xz_pyref_content "$(cmp -s "$TMP/xz_pyref.out" "$TMP/xz_orig"; echo $?)" "0"

# ============================ tar -z/-j/-J =================================
TSRC="$TMP/tarsrc"
mkdir -p "$TSRC/sub"
cp "$SRC/note.txt" "$TSRC/note.txt"
cp "$SRC/bin.dat" "$TSRC/bin.dat"
cp "$SRC/sub/inner.txt" "$TSRC/sub/inner.txt"
cd "$TSRC" || exit 1
"$TAR" -czf "$TMP/ours.tgz" note.txt bin.dat sub
chk tar_z_create_rc "$?" "0"
chk tar_z_magic "$(od -An -tx1 -N2 "$TMP/ours.tgz" | tr -d ' \n')" "1f8b"
"$TAR" -cjf "$TMP/ours.tbz" note.txt bin.dat sub
chk tar_j_create_rc "$?" "0"
chk tar_j_magic "$(od -An -tx1 -N3 "$TMP/ours.tbz" | tr -d ' \n')" "425a68"
"$TAR" -cJf "$TMP/ours.txz" note.txt bin.dat sub
chk tar_J_create_rc "$?" "0"
chk tar_J_magic "$(od -An -tx1 -N6 "$TMP/ours.txz" | tr -d ' \n')" "fd377a585a00"
for flag in z j J; do
    case "$flag" in
        z) file="$TMP/ours.tgz" ;;
        j) file="$TMP/ours.tbz" ;;
        J) file="$TMP/ours.txz" ;;
    esac
    out=$("$TAR" -t${flag}f "$file" | tr '\n' ',')
    chk "tar_${flag}_list" "$out" "note.txt,bin.dat,sub/,sub/inner.txt,"
    out=$("$TAR" -tf "$file" | tr '\n' ',')
    chk "tar_${flag}_auto_list" "$out" "note.txt,bin.dat,sub/,sub/inner.txt,"
    mkdir -p "$TMP/tarout_$flag"
    "$TAR" -x${flag}f "$file" -C "$TMP/tarout_$flag"
    chk "tar_${flag}_extract_rc" "$?" "0"
    chk "tar_${flag}_text" "$(cmp -s "$TMP/tarout_$flag/note.txt" "$TSRC/note.txt"; echo $?)" "0"
    chk "tar_${flag}_bin" "$(cmp -s "$TMP/tarout_$flag/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
    chk "tar_${flag}_nested" "$(cmp -s "$TMP/tarout_$flag/sub/inner.txt" "$TSRC/sub/inner.txt"; echo $?)" "0"
done
python3 - "$TMP/ours.tgz" "$TMP/ours.tbz" "$TMP/ours.txz" "$TSRC" <<'PY'
import sys, tarfile, os
for path, mode in ((sys.argv[1], 'r:gz'), (sys.argv[2], 'r:bz2'), (sys.argv[3], 'r:xz')):
    t = tarfile.open(path, mode)
    assert t.extractfile('note.txt').read() == open(os.path.join(sys.argv[4], 'note.txt'), 'rb').read()
    assert t.extractfile('bin.dat').read() == open(os.path.join(sys.argv[4], 'bin.dat'), 'rb').read()
    assert t.extractfile('sub/inner.txt').read() == b'inner\n'
    t.close()
PY
chk tar_python_ref "$?" "0"

if command -v tar >/dev/null 2>&1; then
    (cd "$TSRC" && tar -czf "$TMP/ref.tgz" note.txt bin.dat sub)
    mkdir -p "$TMP/tarref_z"
    "$TAR" -xzf "$TMP/ref.tgz" -C "$TMP/tarref_z"
    chk tar_ref_z_extract "$?" "0"
    chk tar_ref_z_bin "$(cmp -s "$TMP/tarref_z/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
    (cd "$TSRC" && tar -cjf "$TMP/ref.tbz" note.txt bin.dat sub)
    mkdir -p "$TMP/tarref_j"
    "$TAR" -xjf "$TMP/ref.tbz" -C "$TMP/tarref_j"
    chk tar_ref_j_extract "$?" "0"
    chk tar_ref_j_bin "$(cmp -s "$TMP/tarref_j/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
    (cd "$TSRC" && tar -cJf "$TMP/ref.txz" note.txt bin.dat sub)
    mkdir -p "$TMP/tarref_J"
    "$TAR" -xJf "$TMP/ref.txz" -C "$TMP/tarref_J"
    chk tar_ref_J_extract "$?" "0"
    chk tar_ref_J_bin "$(cmp -s "$TMP/tarref_J/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
    mkdir -p "$TMP/tarhost_z" "$TMP/tarhost_j" "$TMP/tarhost_J"
    tar -xzf "$TMP/ours.tgz" -C "$TMP/tarhost_z"
    chk tar_host_z_extract "$?" "0"
    chk tar_host_z_bin "$(cmp -s "$TMP/tarhost_z/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
    tar -xjf "$TMP/ours.tbz" -C "$TMP/tarhost_j"
    chk tar_host_j_extract "$?" "0"
    chk tar_host_j_bin "$(cmp -s "$TMP/tarhost_j/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
    tar -xJf "$TMP/ours.txz" -C "$TMP/tarhost_J"
    chk tar_host_J_extract "$?" "0"
    chk tar_host_J_bin "$(cmp -s "$TMP/tarhost_J/bin.dat" "$TSRC/bin.dat"; echo $?)" "0"
fi

echo "compress_host_tests: $pass passed, $fail failed"
[ "$fail" = "0" ]
