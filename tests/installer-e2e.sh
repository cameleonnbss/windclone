#!/bin/bash
# WindClone — end-to-end test of the graphical installer.
set -e
cd "$(git rev-parse --show-toplevel 2>/dev/null || dirname "$(dirname "$0")")"

Q="qemu-system-x86_64"
TIMEOUT=${TIMEOUT:-90}
fail() { echo "FAIL: $1" >&2; exit 1; }

poll_for() {
    local file=$1 marker=$2 deadline=$3 waited=0
    while [ "$waited" -lt "$deadline" ]; do
        [ -f "$file" ] && grep -aqF "$marker" "$file" && return 0
        sleep 1
        waited=$((waited + 1))
    done
    grep -aqF "$marker" "$file"
}

qemu_quit() {
    local mon=$1 pid=$2 n=0
    if [ -S "$mon" ]; then
        python3 - "$mon" <<'PYEOF' 2>/dev/null || true
import socket, sys
try:
    s = socket.socket(socket.AF_UNIX); s.settimeout(3); s.connect(sys.argv[1])
    s.recv(4096); s.sendall(b'quit\n'); s.close()
except OSError:
    pass
PYEOF
    fi
    while kill -0 "$pid" 2>/dev/null && [ "$n" -lt 12 ]; do
        sleep 0.5; n=$((n + 1))
    done
    kill -TERM "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
}

send_keys() {
    local mon=$1; shift
    python3 - "$mon" "$@" <<'PYEOF'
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
    time.sleep(0.15)
s.close()
PYEOF
}

DISK=/tmp/wc-installer-disk.img
LOG1=/tmp/wc-installer1.log
MON1=/tmp/wc-installer1mon
LOG2=/tmp/wc-installer2.log
MON2=/tmp/wc-installer2mon
rm -f "$DISK" "$LOG1" "$MON1" "$LOG2" "$MON2"
truncate -s 64M "$DISK"

[ -f windclone.iso ] || make iso

echo '==> installer e2e: boot 1'
timeout "$((TIMEOUT * 3))" "$Q" \
    -cdrom windclone.iso -drive file="$DISK",format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:"$LOG1" \
    -monitor unix:"$MON1",server,nowait &
P1=$!
poll_for "$LOG1" "boot: startup demo complete" "$TIMEOUT" \
    || fail "boot 1 never finished its startup demo"
sleep 2

# login with empty password, QWERTY layout
send_keys "$MON1" tab ret
poll_for "$LOG1" "wm: login session" "$TIMEOUT" \
    || fail "initial login failed"
sleep 2

# open Run dialog and launch installer
send_keys "$MON1" "meta_l-r"
sleep 1
send_keys "$MON1" i n s t a l l e r ret
poll_for "$LOG1" "installer: opened" "$TIMEOUT" \
    || fail "installer did not open"

# screen 0: QWERTY + validate
send_keys "$MON1" q ret
sleep 1
# screen 1: confirm disk wipe
send_keys "$MON1" o
poll_for "$LOG1" "installer: disk confirmed" "$TIMEOUT" \
    || fail "disk confirmation did not happen"

# screen 2: account
send_keys "$MON1" t e s t u s e r tab t e s t p c tab s e c r e t tab s e c r e t ret
poll_for "$LOG1" "installer: account ok" "$TIMEOUT" \
    || fail "account step did not complete"
# screen 3: summary -> launch install
send_keys "$MON1" ret
poll_for "$LOG1" "installer: installing" "$TIMEOUT" \
    || fail "install did not start"
poll_for "$LOG1" "installer: complete" "$TIMEOUT" \
    || fail "install did not complete"

# screen 5: reboot
send_keys "$MON1" ret
sleep 6
qemu_quit "$MON1" "$P1" 2>/dev/null || true
wait "$P1" 2>/dev/null || true

grep -aqF "installer: complete" "$LOG1" || fail "installer: complete missing"
grep -aqF "installer: rebooting" "$LOG1" || fail "installer: rebooting missing"
echo '    ok: install + reboot'

echo '==> installer e2e: boot 2 (account restored)'
timeout "$((TIMEOUT * 3))" "$Q" \
    -cdrom windclone.iso -drive file="$DISK",format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:"$LOG2" \
    -monitor unix:"$MON2",server,nowait &
P2=$!
poll_for "$LOG2" "boot: startup demo complete" "$TIMEOUT" \
    || fail "boot 2 never finished its startup demo"
sleep 2
grep -aqF "wm: account loaded from disk" "$LOG2" \
    || fail "account not loaded from disk on reboot"

# login with created password
send_keys "$MON2" s e c r e t ret
poll_for "$LOG2" "wm: login session" "$TIMEOUT" \
    || fail "login with created account failed"
sleep 2

echo '==> paint: open + draw + save'
python3 - "$MON2" <<'PYEOF'
import socket, time
mon="/tmp/wc-installer2mon"
s=socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(mon); time.sleep(0.2); s.recv(4096)
def send(k):
    s.sendall(('sendkey %s\n'%k).encode())
    r=b''
    while b'(qemu)' not in r:
        c=s.recv(4096)
        if not c: break
        r+=c
    time.sleep(0.12)
# Win+R
s.sendall(b'sendkey meta_l-r\n'); time.sleep(1)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
for k in ['p','a','i','n','t']:
    send(k)
send('ret')
time.sleep(2)
# mouse drag
s.sendall(b'mouse_move 0 0\n'); time.sleep(0.3)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
s.sendall(b'mouse_button 1\n'); time.sleep(0.2)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
s.sendall(b'mouse_move 80 60\n'); time.sleep(0.3)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
s.sendall(b'mouse_button 0\n'); time.sleep(0.5)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
# save
send('s')
time.sleep(2)
s.close()
PYEOF
poll_for "$LOG2" "paint: saved" "$TIMEOUT" \
    || fail "paint save did not happen"
grep -aqF "paint: saved" "$LOG2" || fail "paint: saved marker missing"
echo '    ok: paint drew and saved'

qemu_quit "$MON2" "$P2" 2>/dev/null || true
wait "$P2" 2>/dev/null || true
echo '    ok: account restored and login succeeded'

echo '==> installer e2e: PASS'
exit 0