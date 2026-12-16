#!/bin/bash
# tools/https-test.sh — real HTTPS check for CI.
# Boots the ISO under QEMU with user-mode (slirp) networking, types
# `https https://example.com/` and `https https://github.com/` at the shell,
# and fails unless the serial log reports a 2xx status for at least one of
# them and no kernel panic.
set -e
cd "$(git rev-parse --show-toplevel 2>/dev/null || dirname "$(dirname "$0")")"
ISO="${1:-windclone.iso}"
Q="qemu-system-x86_64"
rm -f /tmp/wc-https.log /tmp/wc-httpsmon
timeout 240 $Q -cdrom "$ISO" -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:/tmp/wc-https.log \
    -monitor unix:/tmp/wc-httpsmon,server,nowait &
QPID=$!
# wait for boot
waited=0
while [ "$waited" -lt 90 ]; do
    [ -f /tmp/wc-https.log ] && grep -aqF "boot: startup demo complete" /tmp/wc-https.log && break
    sleep 1; waited=$((waited+1))
done
grep -aqF "boot: startup demo complete" /tmp/wc-https.log || { echo "FAIL: boot never finished"; kill $QPID 2>/dev/null; exit 1; }
# login: tab picks QWERTY, enter opens session
python3 - /tmp/wc-httpsmon tab ret <<'PYEOF'
import socket, time, sys
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(sys.argv[1])
time.sleep(0.2); s.recv(4096)
for k in sys.argv[2:]:
    s.sendall(('sendkey %s\n' % k).encode())
    reply = b''
    while b'(qemu)' not in reply:
        chunk = s.recv(4096)
        if not chunk: break
        reply += chunk
    time.sleep(0.3)
s.close()
PYEOF
sleep 4
# type the https commands
type_cmd() {
    python3 - /tmp/wc-httpsmon "$@" <<'PYEOF'
import socket, time, sys
keys = sys.argv[2:]
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(sys.argv[1])
time.sleep(0.2); s.recv(4096)
for k in keys:
    s.sendall(('sendkey %s\n' % k).encode())
    reply = b''
    while b'(qemu)' not in reply:
        chunk = s.recv(4096)
        if not chunk: break
        reply += chunk
    time.sleep(0.15)
s.close()
PYEOF
}
type_cmd h t t p s spc h t t p s colon slash slash e x a m p l e dot c o m slash ret
sleep 12
type_cmd h t t p s spc h t t p s colon slash slash g i t h u b dot c o m slash ret
sleep 20
# quit
python3 - /tmp/wc-httpsmon <<'PYEOF'
import socket, time
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-httpsmon')
time.sleep(0.2); s.recv(4096)
s.sendall(b'quit\n'); time.sleep(1); s.close()
PYEOF
wait $QPID 2>/dev/null || true
echo "=== serial tail ==="
tail -40 /tmp/wc-https.log
if grep -aq "panic\|page fault\|triple fault" /tmp/wc-https.log; then
    echo "FAIL: kernel panic during https"; exit 1
fi
if grep -aqE "https: status 2[0-9][0-9]" /tmp/wc-https.log; then
    echo "OK: https returned 2xx"; exit 0
fi
echo "FAIL: no 2xx https status in serial log"; exit 1