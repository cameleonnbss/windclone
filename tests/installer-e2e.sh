#!/bin/bash
# WindClone — end-to-end test of the graphical installer + Paint.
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
rm -f "$DISK"
truncate -s 64M "$DISK"

[ -f windclone.iso ] || make iso

# ---------- Boot 1 : install ----------
LOG1=/tmp/wc-e2e-1.log; MON1=/tmp/wc-e2e-1.mon
rm -f "$LOG1" "$MON1"
echo '==> e2e: boot 1 (install)'
timeout "$((TIMEOUT * 3))" "$Q" \
    -cdrom windclone.iso -drive file="$DISK",format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:"$LOG1" -monitor unix:"$MON1",server,nowait &
P1=$!
poll_for "$LOG1" "boot: startup demo complete" "$TIMEOUT" || fail "boot 1"
grep -aqF "boot: desktop ready" "$LOG1" || fail "desktop not drawn before boot end"
sleep 2
send_keys "$MON1" tab ret
poll_for "$LOG1" "wm: login session" "$TIMEOUT" || fail "login 1"
sleep 2
send_keys "$MON1" "meta_l-r"; sleep 1
send_keys "$MON1" i n s t a l l e r ret
poll_for "$LOG1" "installer: opened" "$TIMEOUT" || fail "installer open"
sleep 1
send_keys "$MON1" q ret; sleep 1
send_keys "$MON1" o
poll_for "$LOG1" "installer: disk confirmed" "$TIMEOUT" || fail "disk confirm"
send_keys "$MON1" t e s t u s e r tab t e s t p c tab s e c r e t tab s e c r e t ret
poll_for "$LOG1" "installer: account ok" "$TIMEOUT" || fail "account"
sleep 1
send_keys "$MON1" ret
poll_for "$LOG1" "installer: installing" "$TIMEOUT" || fail "install start"
poll_for "$LOG1" "installer: complete" "$TIMEOUT" || fail "install complete"
send_keys "$MON1" ret
sleep 6
qemu_quit "$MON1" "$P1"
grep -aqF "installer: rebooting" "$LOG1" || fail "reboot marker"
echo '    ok: install + reboot'

# ---------- Boot 2 : paint + save as ----------
LOG2=/tmp/wc-e2e-2.log; MON2=/tmp/wc-e2e-2.mon
rm -f "$LOG2" "$MON2"
echo '==> e2e: boot 2 (paint save as)'
timeout "$((TIMEOUT * 3))" "$Q" \
    -cdrom windclone.iso -drive file="$DISK",format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:"$LOG2" -monitor unix:"$MON2",server,nowait &
P2=$!
poll_for "$LOG2" "boot: startup demo complete" "$TIMEOUT" || fail "boot 2"
sleep 2
send_keys "$MON2" s e c r e t ret
poll_for "$LOG2" "wm: login session" "$TIMEOUT" || fail "login 2"
sleep 2
# open paint
python3 - "$MON2" <<'PYEOF'
import socket, time
mon="/tmp/wc-e2e-2.mon"
s=socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(mon); time.sleep(0.2); s.recv(4096)
def send(k):
    s.sendall(('sendkey %s\n'%k).encode())
    r=b''
    while b'(qemu)' not in r:
        c=s.recv(4096)
        if not c: break
        r+=c
    time.sleep(0.12)
s.sendall(b'sendkey meta_l-r\n'); time.sleep(1)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
for k in ['p','a','i','n','t']:
    send(k)
send('ret'); time.sleep(2)
# drag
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
# save as test.paint
send('a'); time.sleep(0.5)
for k in ['t','e','s','t','dot','p','a','i','n','t']:
    send(k)
send('ret'); time.sleep(2)
s.close()
PYEOF
poll_for "$LOG2" "paint: saved" "$TIMEOUT" || fail "paint save"
grep -aqF "paint: saved docs/test.paint" "$LOG2" || fail "paint saved marker/file"
echo '    ok: paint drew and saved test.paint'
# disk already saved by paint; stop vm
sleep 2
qemu_quit "$MON2" "$P2"
echo '    ok: reboot'

# ---------- Boot 3 : reopen and verify pixels ----------
LOG3=/tmp/wc-e2e-3.log; MON3=/tmp/wc-e2e-3.mon
rm -f "$LOG3" "$MON3"
echo '==> e2e: boot 3 (reopen test.paint)'
timeout "$((TIMEOUT * 3))" "$Q" \
    -cdrom windclone.iso -drive file="$DISK",format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:"$LOG3" -monitor unix:"$MON3",server,nowait &
P3=$!
poll_for "$LOG3" "boot: startup demo complete" "$TIMEOUT" || fail "boot 3"
sleep 2
send_keys "$MON3" s e c r e t ret
poll_for "$LOG3" "wm: login session" "$TIMEOUT" || fail "login 3"
sleep 2
# open paint and reopen file
python3 - "$MON3" <<'PYEOF'
import socket, time
mon="/tmp/wc-e2e-3.mon"
s=socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(mon); time.sleep(0.2); s.recv(4096)
def send(k):
    s.sendall(('sendkey %s\n'%k).encode())
    r=b''
    while b'(qemu)' not in r:
        c=s.recv(4096)
        if not c: break
        r+=c
    time.sleep(0.12)
s.sendall(b'sendkey meta_l-r\n'); time.sleep(1)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
for k in ['p','a','i','n','t']:
    send(k)
send('ret'); time.sleep(2)
# open dialog
send('o'); time.sleep(0.5)
# navigate to test.paint (should be first/only)
send('ret'); time.sleep(2)
s.close()
PYEOF
poll_for "$LOG3" "paint: loaded" "$TIMEOUT" || fail "paint reopen"
grep -aqE "paint: loaded docs/test.paint \([1-9][0-9]* painted pixels\)" "$LOG3" || fail "pixels not restored"
echo '    ok: file reopened, pixels restored'
qemu_quit "$MON3" "$P3"
echo '    ok: reboot'

# ---------- Boot 4 : task manager ----------
LOG4=/tmp/wc-e2e-4.log; MON4=/tmp/wc-e2e-4.mon
rm -f "$LOG4" "$MON4"
echo '==> e2e: boot 4 (task manager)'
timeout "$((TIMEOUT * 3))" "$Q" \
    -cdrom windclone.iso -drive file="$DISK",format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:"$LOG4" -monitor unix:"$MON4",server,nowait &
P4=$!
poll_for "$LOG4" "boot: startup demo complete" "$TIMEOUT" || fail "boot 4"
sleep 2
send_keys "$MON4" s e c r e t ret
poll_for "$LOG4" "wm: login session" "$TIMEOUT" || fail "login 4"
sleep 2
send_keys "$MON4" h o l d ret
poll_for "$LOG4" "proc: spawned /bin/hold" "$TIMEOUT" || fail "hold did not start"
python3 - "$MON4" <<'PYEOF'
import socket, time
mon="/tmp/wc-e2e-4.mon"
s=socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(mon); time.sleep(0.1); s.recv(4096)
def send(k):
    s.sendall(('sendkey %s\n'%k).encode())
    r=b''
    while b'(qemu)' not in r:
        c=s.recv(4096)
        if not c: break
        r+=c
    time.sleep(0.12)
def qcmd(cmd):
    s.sendall((cmd+'\n').encode())
    r=b''
    while b'(qemu)' not in r:
        c=s.recv(4096)
        if not c: break
        r+=c
    time.sleep(0.3)
s.sendall(b'sendkey meta_l-r\n'); time.sleep(0.2)
r=b''
while b'(qemu)' not in r:
    c=s.recv(4096)
    if not c: break
    r+=c
for k in ['t','a','s','k','m','g','r']:
    send(k)
send('ret')
# wait for taskmgr to open with hold still alive
import os
for _ in range(50):
    try:
        if b'taskmgr: listed 2 tasks' in open('/tmp/wc-e2e-4.log','rb').read():
            break
    except OSError:
        pass
    time.sleep(0.1)
time.sleep(0.3)
# real arrow keys: down then up, proving selection changes
send('down'); time.sleep(0.5)
send('up'); time.sleep(0.5)
send('down'); time.sleep(0.5)
# mouse: layout-derived button positions (W=640,H=400)
W,H=640,400
by=H-40
refresh_cx=8+96//2
refresh_cy=by+24//2
end_cx=112+96//2
end_cy=by+24//2
# click Actualiser
def click_at(x,y):
    # Reset cursor to (0,0) via small steps (PS/2 deltas are ~127 max).
    for _ in range(6):
        qcmd('mouse_move -120 -120')
    time.sleep(0.4)
    # Move to target in chunks.
    rx,ry=0,0
    while rx < x:
        step=min(100,x-rx); qcmd('mouse_move %d 0'%step); rx+=step; time.sleep(0.15)
    while ry < y:
        step=min(100,y-ry); qcmd('mouse_move 0 %d'%step); ry+=step; time.sleep(0.15)
    time.sleep(0.4)
    qcmd('mouse_button 1')
    time.sleep(0.5)
    qcmd('mouse_button 0')
    time.sleep(0.8)
click_at(refresh_cx,refresh_cy)
# click Terminer (kills selected task)
click_at(end_cx,end_cy)
time.sleep(1)
send('esc'); time.sleep(1)
s.close()
PYEOF
poll_for "$LOG4" "taskmgr: opened" "$TIMEOUT" || fail "taskmgr open"
echo "    diag: $(grep -ao 'taskmgr: listed [0-9]* tasks' "$LOG4" | sort -u | tr '\n' ' ')"
grep -aqF "taskmgr: listed 2 tasks" "$LOG4" || fail "taskmgr listed 2"
grep -aqF "taskmgr: selected 1" "$LOG4" || fail "taskmgr arrow down did not move selection"
grep -aqF "taskmgr: selected 0" "$LOG4" || fail "taskmgr arrow up did not move selection"
grep -aqF "taskmgr: refresh" "$LOG4" || fail "taskmgr mouse refresh did not fire"
grep -aqF "taskmgr: killed window" "$LOG4" || fail "taskmgr kill"
grep -aqF "taskmgr: window gone" "$LOG4" || fail "taskmgr window gone"
grep -aqF "taskmgr: listed 1 tasks" "$LOG4" || fail "taskmgr listed 1 after kill"
# F1 opens the help/cheatsheet built from the real command list
send_keys "$MON4" f1
poll_for "$LOG4" "wm: help opened" "$TIMEOUT" || fail "help open"
echo '    ok: taskmgr arrows moved selection, mouse refresh + kill worked; help opened'
qemu_quit "$MON4" "$P4"
echo '==> e2e: PASS'
exit 0
