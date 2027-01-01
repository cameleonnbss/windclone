#!/bin/sh
# Host CLI tests for gzip/gunzip/zcat (0.1.822): real gzip format interop
# with the system gzip/gunzip in both directions.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
TMP=$(mktemp -d /tmp/wc_gzip_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
for a in gzip gunzip zcat; do ln -sf "$B/gzip_host_bin" "$TMP/$a"; done
printf 'hello windclone gzip\nsecond line\n' > "$TMP/plain"

# WindClone compress -> system gunzip decompress.
"$TMP/gzip" "$TMP/plain"
chk gz_creates_gz "$(test -f "$TMP/plain.gz" && echo yes)" "yes"
chk gz_removes_input "$(test -e "$TMP/plain" && echo yes || echo no)" "no"
chk gz_sys_gunzip "$(gunzip -c "$TMP/plain.gz")" "hello windclone gzip
second line"

# System gzip -> WindClone gunzip decompress.
cp "$TMP/plain.gz" "$TMP/sys.gz" 2>/dev/null || true
printf 'system made payload\n' > "$TMP/sysin"
gzip -c "$TMP/sysin" > "$TMP/sys.gz"
chk gunzip_sys_file "$("$TMP/gunzip" -c "$TMP/sys.gz")" "system made payload"

# -k keeps input, -d with .gz restores name, zcat writes stdout.
printf 'keep me\n' > "$TMP/keep"
"$TMP/gzip" -k "$TMP/keep"
chk gz_keep_input "$(cat "$TMP/keep")" "keep me"
chk gz_keep_gz "`gunzip -c "$TMP/keep.gz"`" "keep me"
rm -f "$TMP/keep"
"$TMP/gunzip" "$TMP/keep.gz"
chk gunzip_restores "$(cat "$TMP/keep")" "keep me"
chk gunzip_removes_gz "$(test -e "$TMP/keep.gz" && echo yes || echo no)" "no"
gzip -c "$TMP/keep" > "$TMP/keep2.gz"
chk zcat_stdout "$("$TMP/zcat" "$TMP/keep2.gz")" "keep me"

# -c to stdout with every level accepted.
for lvl in 1 5 9; do
    chk gz_level_$lvl "$(printf 'level payload\n' | "$TMP/gzip" -$lvl -c | gunzip -c)" "level payload"
done
chk gz_c_stdout "$(printf 'stdin payload\n' | "$TMP/gzip" -c | "$TMP/gunzip" -c)" "stdin payload"

# 0.1.868: concatenated gzip members decompress completely.
printf 'first member\n' > "$TMP/m1"
printf 'second member\n' > "$TMP/m2"
gzip -c "$TMP/m1" > "$TMP/cat.gz"
gzip -c "$TMP/m2" >> "$TMP/cat.gz"
chk gunzip_concat "$("$TMP/gunzip" -c "$TMP/cat.gz")" "first member
second member"
chk gunzip_concat_test "$("$TMP/gzip" -t "$TMP/cat.gz" >/dev/null 2>&1; echo $?)" "0"
printf '\0\0\0\0' >> "$TMP/cat.gz"
chk gunzip_concat_pad "$("$TMP/gunzip" -c "$TMP/cat.gz")" "first member
second member"

# -t detects good and corrupt archives.
chk gz_test_ok "$("$TMP/gzip" -t "$TMP/keep2.gz" >/dev/null 2>&1; echo $?)" "0"
sz=$(wc -c < "$TMP/keep2.gz")
head -c $((sz - 1)) "$TMP/keep2.gz" > "$TMP/bad.gz"
chk gz_test_bad "$("$TMP/gzip" -t "$TMP/bad.gz" >/dev/null 2>&1; echo $?)" "1"

echo "gzip host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
