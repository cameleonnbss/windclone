#!/bin/sh
# Host test for userland AF_UNIX sockets, syslogd and logger (0.1.907).
# Runs the real WindClone user binaries against tests/host/wc_host.c with a
# private WC_HOST_ROOT, so /dev/log and /tmp paths never touch the host.
set -eu

ROOT=$(mktemp -d "${TMPDIR:-/tmp}/wc_unixhost.XXXXXX")
pids=""
cleanup() {
    for p in $pids; do kill "$p" 2>/dev/null || true; done
    rm -rf "$ROOT"
}
trap cleanup EXIT HUP INT TERM

mkdir -p "$ROOT/tmp" "$ROOT/dev" "$ROOT/var/log" "$ROOT/var/run" "$ROOT/etc"
export WC_HOST_ROOT="$ROOT"

fail() { echo "unix_socket_user_host_test: FAIL $*" >&2; exit 1; }

./build/unixsocktest_host_bin pair || fail "socketpair"
./build/unixsocktest_host_bin errors /tmp/err.sock || fail "errors"

# 10 datagrams in a row, no loss.
./build/unixsocktest_host_bin dgram-server /tmp/d10.sock 10 >/dev/null 2>&1 &
S=$!; pids="$pids $S"
sleep 0.3
./build/unixsocktest_host_bin dgram-client /tmp/d10.sock 10 || fail "dgram client"
wait "$S" || fail "dgram server"

# Writer starts before the reader.
./build/unixsocktest_host_bin dgram-client-wait /tmp/late.sock 1 >/dev/null 2>&1 &
C=$!; pids="$pids $C"
sleep 0.5
./build/unixsocktest_host_bin dgram-server /tmp/late.sock 1 || fail "late server"
wait "$C" || fail "late client"

# SOCK_STREAM listen/accept and several messages each way.
./build/unixsocktest_host_bin stream-server /tmp/st.sock 3 >/dev/null 2>&1 &
S=$!; pids="$pids $S"
sleep 0.3
./build/unixsocktest_host_bin stream-client /tmp/st.sock 3 || fail "stream client"
wait "$S" || fail "stream server"

# /dev/log is a real AF_UNIX/SOCK_DGRAM socket handled by syslogd, and logger
# writes 10 messages in a row without loss or duplicate.
printf 'daemon.* /var/log/daemon.log\nauth.* /var/log/auth.log\nkern.* /var/log/kern.log\n*.* /var/log/syslog\n' \
    > "$ROOT/etc/syslog.conf"
./build/syslogd_host_bin >/dev/null 2>&1 &
SP=$!; pids="$pids $SP"
sleep 0.5
[ -S "$ROOT/dev/log" ] || fail "/dev/log is not a socket"
./build/logger_host_bin -t daemon -p daemon.info host test un || fail "logger daemon"
i=1
while [ "$i" -le 10 ]; do
    ./build/logger_host_bin -t burst -p user.info "burst $i" || fail "logger burst $i"
    i=$((i + 1))
done
sleep 0.5
kill "$SP" 2>/dev/null || true
wait "$SP" 2>/dev/null || true
[ -f "$ROOT/var/log/syslog" ] || fail "missing syslog"
[ "$(grep -c 'burst\[' "$ROOT/var/log/syslog")" -eq 10 ] || fail "expected 10 burst lines"
grep -q 'windclone daemon\[[0-9]*\]: host test un' "$ROOT/var/log/syslog" \
    || fail "daemon message missing from syslog"
grep -q 'windclone daemon\[[0-9]*\]: host test un' "$ROOT/var/log/daemon.log" \
    || fail "daemon message missing from daemon.log"

echo "unix_socket_user_host_test: ALL OK"
