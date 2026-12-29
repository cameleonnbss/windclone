#!/bin/sh
# Host functional tests for cp -p, mv and install timestamps (0.1.699).
# build/cp_host_bin, build/mv_host_bin and build/install_host_bin are the
# real userland sources compiled with -DWC_HOST against tests/host/wc_host.c
# (whose utimensat/futimens/fchmod/fchown/ftruncate/fstat shims were added
# for this lot).  They run on the host filesystem.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
CP="$B/cp_host_bin"
MV="$B/mv_host_bin"
INSTALL="$B/install_host_bin"
TMP=$(mktemp -d /tmp/wc_utimes_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
OLD=1577934245

# --- cp -p keeps the exact mtime and mode; cp alone gives a fresh mtime ---
printf 'dated payload\n' > "$TMP/src.txt"
chmod 640 "$TMP/src.txt"
touch -d "@$OLD" "$TMP/src.txt"
"$CP" -p "$TMP/src.txt" "$TMP/cp_p.txt"
chk cp_p_rc "$?" "0"
chk cp_p_mtime "$(stat -c %Y "$TMP/cp_p.txt")" "$OLD"
chk cp_p_mode "$(stat -c %a "$TMP/cp_p.txt")" "640"
chk cp_p_content "$(cat "$TMP/cp_p.txt")" "dated payload"
"$CP" "$TMP/src.txt" "$TMP/cp_plain.txt"
chk cp_plain_rc "$?" "0"
m=$(stat -c %Y "$TMP/cp_plain.txt")
if [ "$m" != "$OLD" ]; then r=fresh; else r=kept; fi
chk cp_plain_mtime_fresh "$r" fresh

# --- cp -rp keeps directory and file times ---
mkdir -p "$TMP/dir/sub"
printf 'in dir\n' > "$TMP/dir/sub/f.txt"
touch -d "@$OLD" "$TMP/dir/sub/f.txt"
touch -d "@$OLD" "$TMP/dir/sub"
touch -d "@$OLD" "$TMP/dir"
"$CP" -rp "$TMP/dir" "$TMP/dirp"
chk cp_rp_rc "$?" "0"
chk cp_rp_file_mtime "$(stat -c %Y "$TMP/dirp/sub/f.txt")" "$OLD"
chk cp_rp_sub_mtime "$(stat -c %Y "$TMP/dirp/sub")" "$OLD"
chk cp_rp_dir_mtime "$(stat -c %Y "$TMP/dirp")" "$OLD"

# --- mv and mv -p keep the mtime (rename, and -p accepted) ---
"$MV" -p "$TMP/src.txt" "$TMP/mv_p.txt"
chk mv_p_rc "$?" "0"
chk mv_p_mtime "$(stat -c %Y "$TMP/mv_p.txt")" "$OLD"
chk mv_p_mode "$(stat -c %a "$TMP/mv_p.txt")" "640"
chk mv_p_content "$(cat "$TMP/mv_p.txt")" "dated payload"
[ -e "$TMP/src.txt" ] && r=left || r=moved
chk mv_p_removed_source "$r" moved
printf 'second\n' > "$TMP/src2.txt"
touch -d "@$OLD" "$TMP/src2.txt"
"$MV" "$TMP/src2.txt" "$TMP/mv_plain.txt"
chk mv_plain_rc "$?" "0"
chk mv_plain_mtime "$(stat -c %Y "$TMP/mv_plain.txt")" "$OLD"

# --- install -p keeps dates, -m sets the mode, default mode is 0755 ---
"$INSTALL" -p -m 0640 "$TMP/mv_p.txt" "$TMP/inst_p.txt"
chk install_p_rc "$?" "0"
chk install_p_mtime "$(stat -c %Y "$TMP/inst_p.txt")" "$OLD"
chk install_p_mode "$(stat -c %a "$TMP/inst_p.txt")" "640"
chk install_p_content "$(cat "$TMP/inst_p.txt")" "dated payload"
printf 'fresh\n' > "$TMP/new.txt"
touch -d "@$OLD" "$TMP/new.txt"
"$INSTALL" "$TMP/new.txt" "$TMP/inst_new.txt"
chk install_new_rc "$?" "0"
chk install_new_mode "$(stat -c %a "$TMP/inst_new.txt")" "755"
m=$(stat -c %Y "$TMP/inst_new.txt")
if [ "$m" != "$OLD" ]; then r=fresh; else r=kept; fi
chk install_new_mtime_fresh "$r" fresh
"$INSTALL" -d -m 0750 "$TMP/idir"
chk install_d_rc "$?" "0"
chk install_d_mode "$(stat -c %a "$TMP/idir")" "750"
"$INSTALL" --preserve-timestamps -m 600 "$TMP/new.txt" "$TMP/inst_long.txt"
chk install_long_mtime "$(stat -c %Y "$TMP/inst_long.txt")" "$OLD"
chk install_long_mode "$(stat -c %a "$TMP/inst_long.txt")" "600"

# --- mv keeps the dates of a file and of a symbolic link (0.1.724) ---
mkdir -p "$TMP/slink"
printf 'target\n' > "$TMP/slink/target.txt"
ln -s target.txt "$TMP/slink/link"
touch -d "@$OLD" "$TMP/slink/target.txt"
touch -h -d "@$OLD" "$TMP/slink/link"
"$MV" "$TMP/slink/link" "$TMP/slink/link2"
chk mv_link_rc "$?" "0"
chk mv_link_mtime "$(stat -c %Y "$TMP/slink/link2")" "$OLD"
chk mv_link_target "$(readlink "$TMP/slink/link2")" "target.txt"
"$MV" "$TMP/slink/link2" "$TMP/slink/link3"
chk mv_link_mtime_again "$(stat -c %Y "$TMP/slink/link3")" "$OLD"
"$MV" "$TMP/slink/target.txt" "$TMP/slink/target2.txt"
chk mv_file_mtime "$(stat -c %Y "$TMP/slink/target2.txt")" "$OLD"

echo "utimes host tests: $pass passed, $fail failed"
[ "$fail" = 0 ]
