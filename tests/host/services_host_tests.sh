#!/bin/sh
# Host functional tests for /bin/service and /bin/chkconfig (0.1.902).
# Runs the real sources compiled with -DWC_HOST against a temporary root
# (WC_HOST_ROOT).  The process table is the host shim's: 4001 is a live
# sleeping process and 4002 is a zombie, which is enough to prove the status
# return codes and --status-all without a guest boot.
B=${1:-build}
case "$B" in /*) ;; *) B="$PWD/$B" ;; esac
SERVICE="$B/service_host_bin"
CHKCONFIG="$B/chkconfig_host_bin"
TMP=$(mktemp -d /tmp/wc_services_tests.XXXXXX) || exit 1
trap 'rm -rf "$TMP"' EXIT
ROOT="$TMP/root"
mkdir -p "$ROOT/etc/init.d" "$ROOT/etc/rc.d" "$ROOT/var/run" \
         "$ROOT/var/lib/chkconfig" "$ROOT/var/log" "$ROOT/tmp"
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
run_service() {
    WC_HOST_ROOT="$ROOT" "$SERVICE" "$@" >"$TMP/out" 2>"$TMP/err"
    rc=$?
}
run_chkconfig() {
    WC_HOST_ROOT="$ROOT" "$CHKCONFIG" "$@" >"$TMP/out" 2>"$TMP/err"
    rc=$?
}

cat > "$ROOT/etc/init.d/foo" <<'EOF'
#!/bin/sh
# chkconfig: 2345 20 80
case "$1" in
 start)
   echo start >> "$WC_HOST_ROOT/tmp/foo.log"
   echo 4001 > "$WC_HOST_ROOT/var/run/foo.pid"
   ;;
 stop)
   echo stop >> "$WC_HOST_ROOT/tmp/foo.log"
   rm -f "$WC_HOST_ROOT/var/run/foo.pid"
   ;;
esac
EOF
cat > "$ROOT/etc/init.d/bar" <<'EOF'
#!/bin/sh
case "$1" in
 start) echo bar-start >> "$WC_HOST_ROOT/tmp/bar.log" ;;
 stop)  echo bar-stop >> "$WC_HOST_ROOT/tmp/bar.log" ;;
esac
EOF
printf '# keep\n' > "$ROOT/etc/init.d/.keep"
FOO_SUM=$(md5sum "$ROOT/etc/init.d/foo" | cut -d' ' -f1)

# ============================ chkconfig ===================================
run_chkconfig foo on
chk chk_on_rc "$rc" 0
has chk_on_out "$TMP/out" '^chkconfig: foo on (S20foo)$'
chk chk_on_link "$(readlink "$ROOT/etc/rc.d/S20foo")" "/etc/init.d/foo"
chk chk_on_link_is_symlink "$(test -L "$ROOT/etc/rc.d/S20foo" && echo yes || echo no)" "yes"
chk chk_on_marker "$(cat "$ROOT/var/lib/chkconfig/foo")" "on 20"
chk chk_script_untouched_on "$(md5sum "$ROOT/etc/init.d/foo" | cut -d' ' -f1)" "$FOO_SUM"

run_chkconfig foo off
chk chk_off_rc "$rc" 0
has chk_off_out "$TMP/out" '^chkconfig: foo off$'
chk chk_off_link_gone "$(test -e "$ROOT/etc/rc.d/S20foo" && echo yes || echo no)" "no"
chk chk_off_marker "$(cat "$ROOT/var/lib/chkconfig/foo")" "off"
chk chk_script_untouched_off "$(md5sum "$ROOT/etc/init.d/foo" | cut -d' ' -f1)" "$FOO_SUM"

# priority default 50 when the script has no header
run_chkconfig bar on
chk chk_default_rc "$rc" 0
chk chk_default_link "$(readlink "$ROOT/etc/rc.d/S50bar")" "/etc/init.d/bar"
run_chkconfig foo on
chk chk_reenable_rc "$rc" 0
chk chk_reenable_link "$(readlink "$ROOT/etc/rc.d/S20foo")" "/etc/init.d/foo"

run_chkconfig nosuch on
chk chk_missing_rc "$rc" 1
has chk_missing_err "$TMP/err" 'no such init script'

# ============================ service status ==============================
run_service foo status
chk status_stopped_rc "$rc" 3
has status_stopped_out "$TMP/out" '^foo is stopped$'

echo 4001 > "$ROOT/var/run/foo.pid"
run_service foo status
chk status_running_rc "$rc" 0
has status_running_out "$TMP/out" '^foo is running (pid 4001)$'

echo 4002 > "$ROOT/var/run/foo.pid"
run_service foo status
chk status_zombie_rc "$rc" 3
has status_zombie_out "$TMP/out" '^foo is stopped$'
rm -f "$ROOT/var/run/foo.pid"

run_service --status-all
chk status_all_rc "$rc" 0
has status_all_foo_minus "$TMP/out" '^ \[ - \]  foo$'
has status_all_minus "$TMP/out" '^ \[ - \]  bar$'
chk status_all_no_keep "$(grep -c '\.keep' "$TMP/out")" 0
chk status_all_sorted "$(sed -n '1p' "$TMP/out")" " [ - ]  bar"

# ============================ start/stop/restart ==========================
run_service foo start
chk start_rc "$rc" 0
has start_out "$TMP/out" '^service: foo started (pid 4001)$'
has start_log "$ROOT/tmp/foo.log" '^start$'
chk start_pidfile "$(cat "$ROOT/var/run/foo.pid")" "4001"
run_service --status-all
has status_all_foo_plus "$TMP/out" '^ \[ + \]  foo$'
has status_all_bar_minus "$TMP/out" '^ \[ - \]  bar$'

run_service foo start
chk start_again_rc "$rc" 0
has start_again_out "$TMP/out" 'already running'
chk start_again_no_log "$(grep -c '^start$' "$ROOT/tmp/foo.log")" 1

run_service foo stop
chk stop_rc "$rc" 0
has stop_out "$TMP/out" '^service: foo stopped$'
has stop_log "$ROOT/tmp/foo.log" '^stop$'
chk stop_pidfile_gone "$(test -e "$ROOT/var/run/foo.pid" && echo yes || echo no)" "no"

run_service foo start
chk restart_pre_rc "$rc" 0
run_service foo restart
chk restart_rc "$rc" 0
has restart_stop_log "$ROOT/tmp/foo.log" '^stop$'
chk restart_log_order "$(tr '\n' ',' < "$ROOT/tmp/foo.log")" "start,stop,start,stop,start,"
run_service foo status
chk restart_status_rc "$rc" 0

run_service nosuch status
chk missing_service_rc "$rc" 1
has missing_service_err "$TMP/err" 'no such init script'

run_service bar frobnicate
chk bad_action_rc "$rc" 2
has bad_action_err "$TMP/err" 'unknown action'

if [ "$fail" = 0 ]; then
    echo "services: ALL OK ($pass checks)"
else
    echo "services: $fail FAILURES ($pass passed)"
    exit 1
fi
