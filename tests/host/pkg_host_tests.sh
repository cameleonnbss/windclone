#!/bin/sh
# Host functional tests for /bin/pkg's .wpkg package manager (0.1.901).
# Runs the real pkg.c compiled with -DWC_HOST against a temporary root
# (WC_HOST_ROOT), with .wpkg archives built by our real /bin/zip host binary
# and an extra archive built by Python zipfile.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
PKG="$B/pkg_host_bin"
ZIP="$B/zip_host_bin"
TMP=$(mktemp -d /tmp/wc_pkg_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
ROOT="$TMP/root"
mkdir -p "$ROOT/tmp" "$ROOT/var/lib/pkg/repo" "$ROOT/var/lib/pkg/installed"
pass=0
fail=0
chk() {
    name=$1; got=$2; want=$3
    if [ "$got" = "$want" ]; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name"; echo "  got : $got"; echo "  want: $want"; fi
}
has() {
    name=$1; file=$2; pat=$3
    if grep -q -- "$pat" "$file"; then pass=$((pass + 1));
    else fail=$((fail + 1)); echo "FAIL $name: missing '$pat' in $file"; cat "$file"; fi
}
runpkg() {
    WC_HOST_ROOT="$ROOT" "$PKG" "$@" >"$TMP/out" 2>"$TMP/err"
}

# Build a .wpkg ZIP archive with our real /bin/zip implementation.
# usage: make_wpkg NAME VERSION DESC DEPENDS RELPATH CONTENT MODE
make_wpkg() {
    name=$1; ver=$2; desc=$3; deps=$4; rel=$5; content=$6; mode=$7
    st="$TMP/stage_${name}_${ver}"
    rm -rf "$st"
    mkdir -p "$st/data/$(dirname "$rel")"
    printf '%s\n' "$content" > "$st/data/$rel"
    chmod "$mode" "$st/data/$rel"
    {
        printf 'name: %s\n' "$name"
        printf 'version: %s\n' "$ver"
        printf 'description: %s\n' "$desc"
        if [ -n "$deps" ]; then printf 'depends: %s\n' "$deps"; fi
    } > "$st/control"
    (cd "$st" && "$ZIP" -r "$TMP/${name}-${ver}.wpkg" control data >/dev/null 2>&1)
    chk "wpkg_zip_${name}_${ver}" "$?" "0"
}

# ============================ repository ==================================
make_wpkg libbase 1.2.10 "Base library" "" "usr/lib/libbase.txt" "base 1.2.10" 0644
make_wpkg app 1.0.0 "Demo app on libbase" "libbase>=1.2.9" "usr/bin/app" "#!/bin/sh
echo app" 0755
cp "$TMP/libbase-1.2.10.wpkg" "$ROOT/var/lib/pkg/repo/libbase-1.2.10.wpkg"
cp "$TMP/app-1.0.0.wpkg" "$ROOT/var/lib/pkg/repo/app-1.0.0.wpkg"
cp "$TMP/app-1.0.0.wpkg" "$ROOT/tmp/app-1.0.0.wpkg"
cp "$TMP/libbase-1.2.10.wpkg" "$ROOT/tmp/libbase-1.2.10.wpkg"
cat > "$ROOT/var/lib/pkg/repo/index" <<'EOF'
wpkg-index-v1
repo: test-local
libbase 1.2.10 libbase-1.2.10.wpkg Base library
app 1.0.0 app-1.0.0.wpkg Demo app on libbase
EOF

runpkg update
chk update_rc "$?" "0"
has update_out "$TMP/out" "pkg: updated 2 package(s)"
chk update_cache_exists "$(test -f "$ROOT/var/lib/pkg/lists/wpkg.index" && echo yes || echo no)" "yes"
has update_cache_libbase "$ROOT/var/lib/pkg/lists/wpkg.index" "^libbase 1.2.10 libbase-1.2.10.wpkg Base library$"

runpkg list
chk list_rc "$?" "0"
has list_libbase "$TMP/out" "^libbase 1.2.10 Base library$"
has list_app "$TMP/out" "^app 1.0.0 Demo app on libbase$"

runpkg search Base
chk search_rc "$?" "0"
has search_libbase "$TMP/out" "^libbase 1.2.10 Base library$"
runpkg search libbase
has search_app "$TMP/out" "^app 1.0.0 Demo app on libbase$"

runpkg info libbase
chk info_available_rc "$?" "0"
has info_available_name "$TMP/out" "^Package: libbase$"
has info_available_version "$TMP/out" "^Version: 1.2.10$"
has info_available_desc "$TMP/out" "^Description: Base library$"
has info_available_no "$TMP/out" "^Installed: no$"

# ============================ install with dependency =====================
runpkg install /tmp/app-1.0.0.wpkg
chk install_rc "$?" "0"
has install_dep_line "$TMP/out" "^pkg: installed libbase 1.2.10 (1 file(s))$"
has install_app_line "$TMP/out" "^pkg: installed app 1.0.0 (1 file(s))$"
chk install_order "$(head -n 1 "$TMP/out" | cut -d' ' -f1-4)" "pkg: installed libbase 1.2.10"
chk installed_libbase_content "$(cat "$ROOT/usr/lib/libbase.txt")" "base 1.2.10"
chk installed_app_content "$(tail -n 1 "$ROOT/usr/bin/app")" "echo app"
chk installed_app_mode "$(stat -c %a "$ROOT/usr/bin/app")" "755"
chk db_libbase "$(test -f "$ROOT/var/lib/pkg/installed/libbase" && echo yes || echo no)" "yes"
has db_libbase_version "$ROOT/var/lib/pkg/installed/libbase" "^version: 1.2.10$"
has db_libbase_file "$ROOT/var/lib/pkg/installed/libbase" "^file: usr/lib/libbase.txt$"
has db_app_dep "$ROOT/var/lib/pkg/installed/app" "^dep: libbase >= 1.2.9$"

runpkg list --installed
chk list_installed_rc "$?" "0"
has list_installed_libbase "$TMP/out" "^libbase 1.2.10 \[installed\]$"
has list_installed_app "$TMP/out" "^app 1.0.0 \[installed\]$"

runpkg info app
chk info_installed_rc "$?" "0"
has info_installed_yes "$TMP/out" "^Installed: yes$"
has info_installed_deps "$TMP/out" "^Dependencies: libbase >= 1.2.9$"
has info_installed_desc "$TMP/out" "^Description: Demo app on libbase$"

runpkg files app
chk files_rc "$?" "0"
has files_app "$TMP/out" "^/usr/bin/app$"
runpkg files libbase
chk files_libbase_rc "$?" "0"
has files_libbase "$TMP/out" "^/usr/lib/libbase.txt$"

# reinstall same version is a no-op
runpkg install /tmp/app-1.0.0.wpkg
chk install_again_rc "$?" "0"
has install_again_msg "$TMP/out" "^pkg: app is already installed$"

# ============================ remove dependency refusal ===================
runpkg remove libbase
chk remove_dep_rc "$?" "1"
has remove_dep_msg "$TMP/err" "pkg: cannot remove libbase: required by app"
chk remove_dep_file_kept "$(test -f "$ROOT/usr/lib/libbase.txt" && echo yes || echo no)" "yes"
chk remove_dep_db_kept "$(test -f "$ROOT/var/lib/pkg/installed/libbase" && echo yes || echo no)" "yes"

# remove in order: app first, then libbase
runpkg remove app
chk remove_app_rc "$?" "0"
has remove_app_msg "$TMP/out" "^pkg: removed app 1.0.0$"
chk remove_app_file_gone "$(test -e "$ROOT/usr/bin/app" && echo yes || echo no)" "no"
chk remove_app_db_gone "$(test -e "$ROOT/var/lib/pkg/installed/app" && echo yes || echo no)" "no"
runpkg remove libbase
chk remove_libbase_rc "$?" "0"
has remove_libbase_msg "$TMP/out" "^pkg: removed libbase 1.2.10$"
chk remove_libbase_file_gone "$(test -e "$ROOT/usr/lib/libbase.txt" && echo yes || echo no)" "no"
chk remove_libbase_db_gone "$(test -e "$ROOT/var/lib/pkg/installed/libbase" && echo yes || echo no)" "no"
runpkg list --installed
chk list_empty "$(wc -l < "$TMP/out" | tr -d ' ')" "0"

# ============================ version constraints =========================
# 1.2.10 must be accepted for >=1.2.9 (numeric compare, not lexical).
make_wpkg tool2 1.0.0 "Tool needing 1.2.9" "libbase>=1.2.9" "usr/bin/tool2" "tool2" 0755
cp "$TMP/tool2-1.0.0.wpkg" "$ROOT/tmp/tool2-1.0.0.wpkg"
runpkg install /tmp/tool2-1.0.0.wpkg
chk ver_ge_1_2_9_rc "$?" "0"
has ver_ge_1_2_9_lib "$TMP/out" "^pkg: installed libbase 1.2.10 "
runpkg remove tool2
chk ver_remove_tool2_rc "$?" "0"
runpkg remove libbase
chk ver_remove_lib_rc "$?" "0"

# unsupported version must fail and leave nothing installed
make_wpkg neednew 1.0.0 "Tool needing 1.3.0" "libbase>=1.3.0" "usr/bin/neednew" "neednew" 0755
cp "$TMP/neednew-1.0.0.wpkg" "$ROOT/tmp/neednew-1.0.0.wpkg"
runpkg install /tmp/neednew-1.0.0.wpkg
chk ver_too_new_rc "$?" "1"
has ver_too_new_err "$TMP/err" "libbase"
chk ver_too_new_no_file "$(test -e "$ROOT/usr/bin/neednew" && echo yes || echo no)" "no"
chk ver_too_new_no_db "$(test -e "$ROOT/var/lib/pkg/installed/neednew" && echo yes || echo no)" "no"
chk ver_too_new_dep_not_installed "$(test -e "$ROOT/var/lib/pkg/installed/libbase" && echo yes || echo no)" "no"

# ============================ update and upgrade ==========================
# Start with libbase 1.2.10 + app from the repository, then publish 1.2.11.
runpkg install libbase
chk inst_named_rc "$?" "0"
has inst_named_msg "$TMP/out" "^pkg: installed libbase 1.2.10 "
runpkg install app
chk inst_named_app_rc "$?" "0"
make_wpkg libbase 1.2.11 "Base library newer" "" "usr/lib/libbase.txt" "base 1.2.11" 0644
cp "$TMP/libbase-1.2.11.wpkg" "$ROOT/var/lib/pkg/repo/libbase-1.2.11.wpkg"
cat > "$ROOT/var/lib/pkg/repo/index" <<'EOF'
wpkg-index-v1
repo: test-local
libbase 1.2.11 libbase-1.2.11.wpkg Base library newer
app 1.0.0 app-1.0.0.wpkg Demo app on libbase
EOF
runpkg update
chk update2_rc "$?" "0"
has update2_newver "$ROOT/var/lib/pkg/lists/wpkg.index" "^libbase 1.2.11 libbase-1.2.11.wpkg Base library newer$"
runpkg upgrade
chk upgrade_rc "$?" "0"
has upgrade_msg "$TMP/out" "^pkg: upgraded libbase 1.2.10 -> 1.2.11$"
chk upgrade_content "$(cat "$ROOT/usr/lib/libbase.txt")" "base 1.2.11"
has upgrade_db "$ROOT/var/lib/pkg/installed/libbase" "^version: 1.2.11$"
chk upgrade_app_kept "$(test -f "$ROOT/usr/bin/app" && echo yes || echo no)" "yes"
runpkg upgrade
chk upgrade_again_rc "$?" "0"
has upgrade_again_msg "$TMP/out" "^pkg: no packages to upgrade$"
runpkg remove app
chk up_remove_app_rc "$?" "0"
runpkg remove libbase
chk up_remove_lib_rc "$?" "0"

# ============================ Python zipfile archive ======================
python3 - "$TMP/pylib-1.0.0.wpkg" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w', zipfile.ZIP_DEFLATED) as z:
    z.writestr('control', 'name: pylib\nversion: 1.0.0\ndescription: Built by Python\n')
    zi = zipfile.ZipInfo('data/usr/share/pylib.txt')
    zi.external_attr = 0o644 << 16
    z.writestr(zi, 'from python zipfile\n')
PY
cp "$TMP/pylib-1.0.0.wpkg" "$ROOT/tmp/pylib-1.0.0.wpkg"
runpkg install /tmp/pylib-1.0.0.wpkg
chk py_install_rc "$?" "0"
has py_install_msg "$TMP/out" "^pkg: installed pylib 1.0.0 (1 file(s))$"
chk py_content "$(cat "$ROOT/usr/share/pylib.txt")" "from python zipfile"
runpkg remove pylib
chk py_remove_rc "$?" "0"
chk py_file_gone "$(test -e "$ROOT/usr/share/pylib.txt" && echo yes || echo no)" "no"

# ============================ unsafe / invalid packages ====================
python3 - "$TMP/evil-1.0.0.wpkg" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w') as z:
    z.writestr('control', 'name: evil\nversion: 1.0.0\ndescription: Escape\n')
    z.writestr('data/../../evil.txt', 'escape\n')
PY
cp "$TMP/evil-1.0.0.wpkg" "$ROOT/tmp/evil-1.0.0.wpkg"
runpkg install /tmp/evil-1.0.0.wpkg
chk evil_rc "$?" "1"
has evil_err "$TMP/err" "unsafe"
chk evil_not_written "$(test -e "$ROOT/evil.txt" || test -e "$ROOT/tmp/evil.txt"; echo $?)" "1"
chk evil_no_db "$(test -e "$ROOT/var/lib/pkg/installed/evil" && echo yes || echo no)" "no"

python3 - "$TMP/nocontrol-1.0.0.wpkg" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], 'w') as z:
    z.writestr('data/usr/bin/nope', 'nope\n')
PY
cp "$TMP/nocontrol-1.0.0.wpkg" "$ROOT/tmp/nocontrol-1.0.0.wpkg"
runpkg install /tmp/nocontrol-1.0.0.wpkg
chk nocontrol_rc "$?" "1"
has nocontrol_err "$TMP/err" "missing control file"

echo "pkg_host_tests: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
