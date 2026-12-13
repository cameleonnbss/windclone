#!/bin/bash
# WindClone — local smoke tests (what CI runs, on your machine).
#
#   ./tools/local-test.sh          # build + BIOS + UEFI boot checks
#
# Requires: make, qemu-system-x86_64, ovmf, nasm, xorriso.
# SPDX-License-Identifier: MIT
set -e
cd "$(git rev-parse --show-toplevel 2>/dev/null || dirname "$(dirname "$0")")"

Q="qemu-system-x86_64"

# 0) The icon image, before anything is built. A call site that names an icon
#    the generated table does not hold still compiles and still runs - it just
#    paints the fallback - so this check is the only thing between a missing
#    icon and a release that claims to have it. It also fails on a placeholder
#    (a flat colour square) and on an enum entry no interface uses.
echo "== icons: every icon asked for exists and is real =="
python3 tools/check-icons.py \
    || fail "the icon image does not match the interface (see the FAIL lines above)"
# A CI runner is slower than a laptop, so a fixed wall used to be the boot
# checks' only stop signal: run QEMU under `timeout`, let it SIGTERM, grep the
# serial file. That coupled correctness to one machine's speed. OVMF spends many
# seconds in POST before the kernel's first instruction, the image keeps growing
# a few KiB, and the guest simply had not printed the later demo markers
# ("\[exit\] code 9 pid") when the wall expired — the v0.1.23 UEFI and v0.1.40
# push flakes, both of which self-healed on a rerun.
#
# TIMEOUT is no longer the answer to "when do I stop"; it is the answer to "how
# long am I willing to wait for a positive signal". poll_for()/qemu_quit() below
# wait for the kernel's own "boot: startup demo complete" line and the last
# interactive marker, then close the session through the monitor so the serial
# file is flushed. A slow runner just waits longer up to this deadline; it cannot
# lose the tail. Each QEMU launch keeps a wall-clock `timeout` only as a hang
# guard, set to TIMEOUT*3 so it can never be the thing that cuts a healthy boot
# short. Override the per-phase deadline with e.g. TIMEOUT=20 locally.
TIMEOUT=${TIMEOUT:-90}
fail() { echo "FAIL: $1" >&2; exit 1; }

# Inject keystrokes through a QEMU monitor unix socket once the kernel
# is up: `sendkey a` makes the emulated 8042 deliver a real IRQ1, so the
# keyboard decode path is proven end-to-end, headless.
#
# The reply is read and checked because a name this QEMU does not know is
# silently dropped: `sendkey sp` (space) used to be typed as nothing at all,
# and the shell then received "echozzz" as one word and answered "command
# unknown" - a wrong-looking but passing-looking failure. Now an unaccepted
# key name stops the run instead of quietly changing the command line.
send_keys() {
    local sock=$1; shift
    python3 - "$sock" "$@" <<'EOF'
import socket, time, sys
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(sys.argv[1])
time.sleep(0.2); s.recv(4096)
for k in sys.argv[2:]:
    s.sendall(('sendkey %s\n' % k).encode())
    reply = b''
    while b'(qemu)' not in reply:
        chunk = s.recv(4096)
        if not chunk:
            break
        reply += chunk
    if b'invalid' in reply.lower():
        sys.exit('    sendkey: this QEMU rejected the key name %r' % k)
    time.sleep(0.15)
# a real PS/2 packet through the emulated 8042, same idea as sendkey
s.sendall(b'mouse_move 80 40\n'); time.sleep(0.3)
s.close()
EOF
}

# Decode the VGA text buffer (0xB8000) through a QEMU monitor unix socket
# and check that `want` appears somewhere on screen.
screen_has() {
    local sock=$1 want=$2
    python3 - "$sock" "$want" <<'EOF'
import socket, time, re, sys
sock, want = sys.argv[1], sys.argv[2]
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(sock)
time.sleep(0.2); s.recv(4096)
s.sendall(b'xp/4000xb 0xb8000\n')
buf = b''
while b'(qemu)' not in buf[-20:]:
    buf += s.recv(65536)
s.sendall(b'quit\n')
clean = re.sub(rb'\x1b\[[KD]', b'', buf).decode('latin1')
hb = []
for line in clean.split('\n'):
    m = re.match(r'^\s*0{6,}[0-9a-f]{2,16}:\s+(.*)$', line)
    if m: hb += re.findall(r'0x([0-9a-f]{2})(?![0-9a-f])', m.group(1))
text = ''.join(chr(int(h,16)) if 32 <= int(h,16) < 127 else ' ' for h in hb[0::2])
rows = [l for l in (text[i*80:(i+1)*80].strip() for i in range(25)) if l]
if want not in text:
    print('    screen rows:', rows[-3:]); sys.exit(1)
print('    screen says:', [r for r in rows if want in r][0][:72])
EOF
}

# --- boot capture: wait for the guest, then quit it cleanly ------------------
# The boot checks used to hand the whole stop decision to a fixed wall: run QEMU
# under `timeout $TIMEOUT`, let that SIGTERM it, then grep the serial file. That
# tied correctness to one machine's speed. On a contended CI runner OVMF spends
# many seconds in POST before the kernel's first instruction, the image keeps
# growing a few KiB, and the guest simply had not printed the later demo markers
# (`\[exit\] code 9 pid`) by the time the wall expired, so the line was truncated
# out of the log — the v0.1.23 and v0.1.40 CI flakes. A hard SIGTERM can also drop
# the last bytes QEMU had buffered for the `-serial file:` sink.
#
# poll_for() replaces the guess with a positive signal: it waits until `marker`
# really appears in `file`, up to DEADLINE seconds, so a slow runner just takes
# longer instead of losing the tail. qemu_quit() then closes the session through
# the monitor (`quit`) so QEMU flushes the serial file and exits on its own, with
# a bounded SIGTERM/SIGKILL only as a last resort. The wall-clock `timeout` that
# still wraps each launch becomes a pure hang guard, never the completion signal.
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
        python3 - "$mon" <<'PYEOF'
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

echo '==> build kernel + ISO + MBR image'
make -j"$(nproc)" >/dev/null
make build/mbr.img >/dev/null

# 1) no SSE in the kernel binary (would triple-fault before the IDT exists)
if objdump -d build/kernel.elf | grep -qE 'movdqa|shufps|punpck'; then
    fail "SSE instructions found in kernel — check CFLAGS (-mno-sse)"
fi
echo '    ok: kernel is scalar (no SSE)'

# 2) BIOS boot: serial must show the memory + interrupt + PCI + keyboard
#    + uptime markers; the injected `sendkey` must come back decoded.
rm -f /tmp/wc-bios.log /tmp/wc-biosmon
timeout "$((TIMEOUT * 3))" $Q -cdrom windclone.iso -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:/tmp/wc-bios.log \
    -monitor unix:/tmp/wc-biosmon,server,nowait &
BIOPID=$!
# Do not type into a guest that is still posting. Wait until the kernel has
# finished its synchronous startup demo — the prompt only accepts keys once the
# keyboard is live, and the demo-complete marker is printed after that — then
# send the keystrokes. A fixed `sleep` was the other half of the old wall-clock
# guess: too short and the words mis-typed into a booting kernel.
poll_for /tmp/wc-bios.log "boot: startup demo complete" "$TIMEOUT" \
    || fail "BIOS boot never finished its startup demo (deadline ${TIMEOUT}s)"

# v0.1.77: the sign-in screen owns the keyboard before the prompt does. Tab
# picks QWERTY (the layout this unmodified keyboard test has always typed in),
# and Enter opens the password-less session. Only then can the same keys reach
# the prompt, which is what the rest of this test proves.
send_keys /tmp/wc-biosmon tab ret
timeout $TIMEOUT bash -c "while ! grep -aq 'wm: login session layout=qwerty' /tmp/wc-bios.log; do sleep 1; done" \
    || fail "the BIOS sign-in screen never opened the QWERTY session"

# a/b prove the decoder; the shell then really runs `hello` in ring 3,
# `ls` enumerates the archive through SYS_GETDIRENT, `echo zzz` proves the
# command line reached _start (the word comes back verbatim), and `cat
# /etc/issue` prints bytes that exist nowhere else in this log. `spc` is
# what this QEMU's monitor calls the space bar. The last four words are the
# process table seen from a keyboard: `reaper` runs a real child, kills it and
# reaps it, `whoami` reports its own pid and tries to kill the shell, `vanish`
# kills *itself* so the prompt has to report a -9 that it did not invent, and
# `orphan` is the one that leaves somebody behind: it
# spawns /bin/nest and exits without waiting, so the prompt is the place where a
# child outlives its parent and the process table has to have an answer for that.
send_keys /tmp/wc-biosmon a b ret h e l l o ret \
    l s ret \
    e c h o spc z z z ret \
    c a t spc slash e t c slash i s s u e ret \
    r e a p e r ret \
    w h o a m i ret \
    v a n i s h ret \
    o r p h a n ret \
    h o l d ret
# The typed orphan/nest line is the last thing this boot must show. Wait for it,
# then quit cleanly so the serial file is flushed — never grep a log the guest
# was killed in the middle of writing.
poll_for /tmp/wc-bios.log "[nest] exiting pid" "$TIMEOUT" \
    || fail "BIOS boot never ran the typed orphan/nest command (deadline ${TIMEOUT}s)"
qemu_quit /tmp/wc-biosmon $BIOPID
# The uptime marker below is deliberately the prefix and not the whole line. The
# idle loop prints its first `uptime: Ns (ticks T)` the moment T crosses 100, and
# it writes N as T/100 - so a boot that reaches that first second at tick 191
# claims "1s" and one that reaches it at tick 204 claims "2s". Both are the same
# kernel fact, and which one a machine produces depends on how busy the host is
# (a UEFI boot under load has been seen to land at 4s). Pinning the digit would
# pin the test to the host's speed, not to the timer's; what the row has to prove
# is that the timer drove the loop to its first second, and the tick counter in
# the line says that in the guest's own words.
for want in "step: pmm ok" "paging: self-checks passed" "step: paging ok" \
            "vga: text console live" "kmalloc selftest ok" "step: heap ok" \
            "boot complete" "step: interrupts armed" \
            "icons: " "real icons from the ISO" \
            "irq0: timer interrupt firing" "uptime: " \
            "step: log ring armed" "pci: enumeration done" \
            "pci: host bridge" \
            "e1000: found 82540EM" \
            "e1000: link up, mac 52:54:00:12:34:56" \
            "e1000: rx ring 8 desc" \
            "e1000: tx probe 60 bytes, descriptor done" \
            "step: keyboard live" \
            "keyboard: key decoded end-to-end" "shell: running 'hello'" \
            "log ring (most recent):" \
            "step: initrd ok" "initrd: /etc/motd" \
            "initrd: missing path lookup returns NULL" \
            "gdt: our own table live" "syscall: int 0x80 gate installed" \
            "vfs: descriptor table live" "step: vfs ok" \
            "vfs: read-back, offset, ebadf and enoent checks passed" \
            "vfs: exists + dirent enumeration matches the archive" \
            "tmpfs: writable store live" \
            "vfs: merged enumeration lists the store and the archive" \
            "tmpfs: write, read-back, eexist, eperm and stale-fd checks passed" \
            "elf64, entry" "hello from ring 3" \
            "step: userland ok (elf64 + ring 3 round trip)" \
            "\\[motd\\] segments: .data marker=0x5a5a .bss counter=0" \
            "\\[motd\\] closed. bytes read: " \
            "\\[motd\\] read after close returned -9" \
            "gfx: framebuffer" "gfx: back buffer" "gfx: desktop composited" \
            "mouse: 8042 aux channel live" "mouse: first packet decoded" \
            "shell: hello ran and returned" \
            "shell: running 'ls'" "\\[ls\\] " "entries, " \
            "shell: ls ran and returned" \
            "shell: running 'echo'" "zzz" \
            "shell: echo ran and returned" \
            "shell: running 'cat'" "0.0.4 - initrd live" \
            "shell: cat ran and returned" "shell: cat exited with 0" \
            "shell: running 'reaper'" \
            "shell: reaper ran and returned" \
            "proc: a parent that dies before its child does" \
            "step: adoption ok (an orphan is re-parented and its exit code comes back)" \
            "boot: startup demo complete" \
            "adopted by pid" \
            "shell: running 'orphan'" \
            "shell: orphan ran and returned" \
            "\\[orphan\\] leaving now, I will not wait" \
            "\\[nest\\] exiting pid"; do
    grep -aq "$want" /tmp/wc-bios.log || fail "BIOS log missing: $want"
done

# v0.1.12: the compositor draws into a RAM back buffer and pushes a frame in one
# flip. The "gfx: back buffer" line above already proves the buffer exists (a
# machine that could not allocate one says so and never ships silently); this
# proves the *first* frame really flipped the whole screen, because there is no
# prior content to update. The size is read from the kernel's own banner and the
# area from its own flip line - neither number is written down in this test.
GBOX=$(grep -aoE 'gfx: desktop composited [0-9]+x[0-9]+' /tmp/wc-bios.log | head -1)
GW=$(printf '%s' "$GBOX" | sed -n 's/.*composited \([0-9]*\)x.*/\1/p')
GH=$(printf '%s' "$GBOX" | sed -n 's/.*composited [0-9]*x\([0-9]*\).*/\1/p')
GFIRST=$(grep -aoE 'gfx: flip [0-9]+ rects, [0-9]+ px' /tmp/wc-bios.log | head -1)
GN=$(printf '%s' "$GFIRST" | sed -n 's/gfx: flip \([0-9]*\) rects.*/\1/p')
GA=$(printf '%s' "$GFIRST" | sed -n 's/.*, \([0-9]*\) px/\1/p')
[ -n "$GW" ] && [ -n "$GH" ] \
    || fail 'BIOS boot gave no composited size to check the flip against'
[ "$GN" = "1" ] && [ "$GA" = "$((GW * GH))" ] \
    || fail "the boot flip was not the whole screen: ${GN:-?} rects, ${GA:-?} px (want 1, $((GW * GH)))"
echo '    ok: back buffer + a whole-screen boot flip'

# The shell is a process, and that changes what a typed program can do. Until
# the shell had a slot in the table, `reaper` at the prompt could only be
# refused: spawn answered -1 and wait answered -10, because nothing would ever
# have scheduled the child. Now the same word, typed the same way through a
# real IRQ1 keystroke, runs the same program the boot demo runs — as a CHILD OF
# THE SHELL — and the whole kill chain happens again from the keyboard.
#
# This block is scoped on purpose: `[reaper] ...` lines exist twice by now (the
# boot demo and this run), so everything is read out of the part of the log that
# begins with the shell's own "running 'reaper'" line. Pids are not written
# down anywhere: the shell took pid 1, the demos moved, and a number hardcoded
# here would rot the next time the boot sequence changed.
SEG=$(awk '/shell: running .reaper./{f=1} f' /tmp/wc-bios.log)
RPID=$(printf '%s\n' "$SEG" | grep -aF 'proc: spawned /bin/reaper as pid' | sed 's/.*pid \([0-9-]*\).*/\1/')
KID2=$(printf '%s\n' "$SEG" | grep -aF '[reaper] spawned pid' | sed 's/.*pid \([0-9-]*\).*/\1/')
[ -n "$RPID" ] || fail "the shell never gave the typed reaper a pid of its own"
[ -n "$KID2" ] || fail "the typed reaper reported no child pid"
[ "$KID2" -gt 0 ] || fail "spawn refused the typed reaper a child (pid $KID2)"
[ "$KID2" != "$RPID" ] || fail "the typed reaper spawned itself?"
for want in "proc: spawned /bin/reaper as pid $RPID" \
            "[reaper] spawned pid $KID2" \
            "[bell] ringing pid $KID2" \
            "[reaper] kill $KID2 -> 0" \
            "proc: killed pid $KID2 (SIGKILL) by pid $RPID" \
            "[reaper] reaped pid $KID2 code -9" \
            "shell: reaped pid $RPID code 0"; do
    printf '%s\n' "$SEG" | grep -aqF "$want" \
        || fail "a program typed at the prompt could not run the kill chain: $want"
done
{ printf '%s\n' "$SEG" | grep -aqF '[bell] done' \
  && fail "the bell the prompt started finished on its own — kill() missed it"; } || true
echo '    ok: the prompt is a process — a typed program spawns, kills and is reaped'

# The shell's pid, and what that means for everybody else. The slot is claimed
# in shell_init(), before any program can be started, so the shell is pid 1 and
# every launch is its child. /bin/whoami is the witness from the other side of
# the boundary: getpid() used to answer 0 for a prompt-started program (there
# was no table entry to answer with) and now answers the very pid the kernel
# printed when it spawned it. The same program then tries to kill pid 1 and
# must be refused: EPERM, not ESRCH, because the shell really is in the table.
grep -aqF 'proc: shell is pid 1' /tmp/wc-bios.log \
    || fail 'the shell did not claim pid 1'
WSEG=$(awk "/shell: running .whoami./{f=1} f" /tmp/wc-bios.log)
WPID=$(printf '%s\n' "$WSEG" | grep -aF 'proc: spawned /bin/whoami as pid' | sed 's/.*pid \([0-9-]*\).*/\1/')
[ -n "$WPID" ] || fail 'the shell never spawned /bin/whoami'
for want in "[whoami] pid $WPID" \
            "[whoami] kill 1 -> -1" \
            "proc: refused to kill pid 1 (the shell owns it)" \
            "shell: reaped pid $WPID code 0"; do
    printf '%s\n' "$WSEG" | grep -aqF "$want" \
        || fail "whoami did not report what a real process reports: $want"
done
[ "$WPID" != "1" ] || fail "the shell's own pid was handed to a program it started"
echo '    ok: getpid — a prompt-started program is a process, and pid 1 is unkillable'

# Giving the shell a slot makes a new number reachable at the prompt. A program
# it starts can now be killed, so its exit code can be -SIGKILL, and an unsigned
# printer turns -9 into a twenty-digit nothing: the screen would report an
# ending as a clean exit. `vanish` kills itself, so everything below is the
# shell having to say what the kernel actually witnessed — including the code
# the sweep handed back, which is the one number a kill leaves behind.
VSEG=$(awk "/shell: running .vanish./{f=1} f" /tmp/wc-bios.log)
VPID2=$(printf '%s\n' "$VSEG" | grep -aF 'proc: spawned /bin/vanish as pid' | sed -n 's/.*pid \([0-9-]*\).*/\1/p')
[ -n "$VPID2" ] || fail 'the shell never spawned /bin/vanish'
for want in "[vanish] bye pid $VPID2" \
            "proc: killed pid $VPID2 (SIGKILL) by pid $VPID2" \
            "shell: reaped pid $VPID2 code -9" \
            "shell: vanish exited with -9"; do
    printf '%s\n' "$VSEG" | grep -aqF "$want" \
        || fail "the prompt misreported a process it had seen killed: $want"
done
{ printf '%s\n' "$VSEG" | grep -aqF '[vanish] STILL HERE' \
  && fail "a prompt-started vanish survived its own kill()"; } || true
echo '    ok: -9 arrives whole — a killed program is not reported as an exit 0'

# A child outlives its parent, and four numbers have to agree about what the
# process table did about that. `orphan` spawns /bin/nest and exits without
# waiting: before this release the survivor kept the pid of a dead process in its
# `parent` field, so no wait() could ever name it and its exit code 7 was written
# into a slot nobody would read — the sweep freed the memory and the relationship
# was forgotten. Now the adopter (the shell, pid 1) is handed the child, the
# kernel says so, the child reads the new parent back through the twelfth
# syscall, and the code comes out of the shell.
#
# Nothing here is hardcoded: the shell's pid comes from the line that claims it,
# the two program pids from the spawn lines inside this run, and every check reads
# one of those numbers back out of a *different* witness. The order check is the
# one that makes it an adoption rather than an accident — the re-parenting has to
# land before the child's own ending, or nothing ever outlived anything.
OSEG=$(awk "/shell: running .orphan./{f=1} f" /tmp/wc-bios.log)
SHELL_PID=$(grep -aF 'proc: shell is pid' /tmp/wc-bios.log | sed -n '1s/.*pid \([0-9]*\).*/\1/p')
OPID=$(printf '%s\n' "$OSEG" | grep -aF 'proc: spawned /bin/orphan as pid' | sed -n 's/.*pid \([0-9-]*\).*/\1/p')
NPID=$(printf '%s\n' "$OSEG" | grep -aF 'proc: spawned /bin/nest as pid' | sed -n 's/.*pid \([0-9-]*\).*/\1/p')
[ -n "$SHELL_PID" ] || fail 'the shell never said which pid it claimed'
[ -n "$OPID" ] && [ -n "$NPID" ] || fail 'the typed orphan produced no spawn lines'
[ "$OPID" != "$NPID" ] || fail 'orphan spawned itself as its own child'
[ "$OPID" != "$SHELL_PID" ] || fail 'the shell started a program under its own pid'
for want in "[orphan] pid $OPID ppid $SHELL_PID child $NPID" \
            "proc: pid $NPID adopted by pid $SHELL_PID (parent $OPID is gone)" \
            "shell: reaped pid $OPID code 0" \
            "shell: reaped pid $NPID code 7" \
            "shell: orphan exited with 0"; do
    printf '%s\n' "$OSEG" | grep -aqF "$want" \
        || fail "a child that outlived its parent was not accounted for: $want"
done
# The adopted process's side of the same fact. Which round the adoption landed in
# is scheduling luck — a tick may hand the CPU to nest before or after the parent's
# exit — so the claim stays "some round reported the adopter's pid", not "round 2
# did". A getppid() that never changed would mean the kernel wrote a line about a
# re-parenting the table did not actually perform.
printf '%s\n' "$OSEG" | grep -aF '[nest] round' \
    | grep -aqF "pid $NPID ppid $SHELL_PID" \
    || fail 'the adopted process never read its new parent back through getppid()'
ADOPT_LN=$(printf '%s\n' "$OSEG" | grep -anF "proc: pid $NPID adopted by pid $SHELL_PID" | head -1 | cut -d: -f1)
EXIT_LN=$(printf '%s\n' "$OSEG" | grep -anF "[nest] exiting pid $NPID" | head -1 | cut -d: -f1)
[ -n "$ADOPT_LN" ] && [ -n "$EXIT_LN" ] \
    || fail 'adoption left no order to check — the re-parenting line or the child ending is missing'
[ "$ADOPT_LN" -lt "$EXIT_LN" ] \
    || fail 'the child ended before its parent was placed — nobody outlived anybody'
{ printf '%s\n' "$OSEG" | grep -aqF 'sched: deadlock' \
  && fail "the adoption run deadlocked — an orphan was never scheduled"; } || true
echo '    ok: adoption — a child outlives its parent and the adopter collects its exit code'

# A launch that is *live*, not an excursion — the whole point of v0.1.10. The
# programs above are short: they finish inside one visit, so the old synchronous
# markers still describe them (proc_reap_live prints the very same "ran and
# returned" / "exited with" lines, late instead of at launch). `hold` is built to
# run long — twenty rounds, each a yield and a busy stretch — so it stays READY
# across several idle-loop visits while its output streams into the terminal. The
# claim that separates this from the old run-to-completion launch is not that a
# paint happened (the boot paints for free) but that a paint landed *strictly
# between two of hold's own rounds*. Nothing is hardcoded: the pid comes from the
# spawn line, the check is order-free, and the exit code 5 arrives later than the
# "started, pid P (running)" line on the reap.
HSEG=$(awk "/shell: running .hold./{f=1} f" /tmp/wc-bios.log)
HPID=$(printf '%s\n' "$HSEG" | grep -aF 'proc: spawned /bin/hold as pid' | sed -n 's/.*pid \([0-9-]*\).*/\1/p')
[ -n "$HPID" ] || fail 'the shell never gave the live /bin/hold a pid'
# the honest async launch line, before any round has run
printf '%s\n' "$HSEG" | grep -aqF "shell: hold started, pid $HPID (running)" \
    || fail 'the async launch did not report a started-but-still-running pid'
R1=$(printf '%s\n' "$HSEG" | grep -anF "[hold] round" | head -1 | cut -d: -f1)
RN=$(printf '%s\n' "$HSEG" | grep -anF "[hold] round" | tail -1 | cut -d: -f1)
[ -n "$R1" ] && [ -n "$RN" ] && [ "$R1" -lt "$RN" ] \
    || fail '/bin/hold left no run of rounds to interleave a paint into'
PAINT=$(printf '%s\n' "$HSEG" | grep -anF 'wm: frame painted' \
    | awk -F: -v a="$R1" -v b="$RN" '$1>a && $1<b {print $1; exit}')
[ -n "$PAINT" ] \
    || fail 'no repaint landed between two live hold rounds — the screen still froze'
for want in "[hold] round 1 pid $HPID" \
            "[hold] exiting pid $HPID code 5" \
            "shell: hold ran and returned" \
            "shell: hold exited with 5" \
            "shell: reaped pid $HPID code 5"; do
    printf '%s\n' "$HSEG" | grep -aqF "$want" \
        || fail "the live /bin/hold did not reach its async end: $want"
done

# v0.1.11: a launched program's output belongs to *its own* window, not the
# shared terminal, and that window outlives the process. The keyboard run types
# nine programs and, headless, nothing ever clicks a close button — so the six
# window slots fill with finished-but-still-open windows and the later launches
# (vanish, orphan, hold) correctly fall back to the terminal: the documented,
# honest edge of "a launched program gets a window", not "every process does".
# The lifecycle claim is therefore checked against the FIRST program that really
# did get a window, and every marker names the same dynamic pid and name read
# back out of the kernel's own open line — nothing here is hardcoded.
WOPEN=$(grep -aF 'wm: program window opened' /tmp/wc-bios.log | head -1)
WPID=$(printf '%s\n' "$WOPEN" | sed -n 's/.*pid \([0-9]*\).*/\1/p')
WNAME=$(printf '%s\n' "$WOPEN" | sed -n "s/.*opened '\([^']*\)'.*/\1/p")
[ -n "$WPID" ] && [ -n "$WNAME" ] \
    || fail 'not one program in the keyboard run got a window of its own'
grep -aqF "wm: program window opened '$WNAME' pid $WPID" /tmp/wc-bios.log \
    || fail "a launched program opened no window bound to pid $WPID"
grep -aqF "wm: routed output pid $WPID" /tmp/wc-bios.log \
    || fail "$WNAME's output was not routed to its own window (pid $WPID)"
grep -aqF "wm: program window pid $WPID finished code" /tmp/wc-bios.log \
    || fail "$WNAME's window did not record the exit code its process left"
# The window outlives its process: nothing was clicked closed in this run, so no
# closed marker may exist — a finished program's window is dismissed by the user.
grep -aqF "wm: program window closed '$WNAME'" /tmp/wc-bios.log \
    && fail "$WNAME's window closed itself after the process died — it must survive"
# And the overflow is real, not silent: hold is past the six slots, so its output
# falls back to the terminal — which is also why its rounds still interleave with
# repaints in the block above. The router caused the earlier windows; this proves
# the fallback is what happens when there is no window room.
grep -aqF "wm: no window room, 'hold' output to terminal" /tmp/wc-bios.log \
    || fail 'the seventh+ launch did not fall back to the terminal as documented'
echo "    ok: $WNAME ran in a window of its own that outlived the process (pid $WPID)"

{ printf '%s\n' "$HSEG" | grep -aqF 'sched: deadlock' \
  && fail 'the idle-driven visit deadlocked a live process'; } || true
echo '    ok: a launch is live — a running program interleaves with repaints, reaps late'

# The scheduler demo runs on its own once the timer is up: two copies of
# /bin/tick, each with its own address space and pid, printing a line and
# yielding in turn. Every marker below is a fixed line; the interesting one
# is the ORDER, proven separately under this — a run-to-completion loop with
# extra steps would still print all eight lines, just as A-1 A-2 A-3 A-done
# B-1 ..., so the interleaving check is the one that actually fails if the
# context switch is a lie.
#
# The pids are read out of the spawn lines instead of written down. The shell
# claims pid 1 now, so every demo process moved, and a literal number in a test
# is a claim about the order of the boot sequence rather than about the
# scheduler — which is precisely the kind of check that rots.
TA_PID=$(grep -aF 'proc: spawned /bin/tick as pid' /tmp/wc-bios.log | sed -n '1s/.*pid \([0-9]*\).*/\1/p')
TB_PID=$(grep -aF 'proc: spawned /bin/tick as pid' /tmp/wc-bios.log | sed -n '2s/.*pid \([0-9]*\).*/\1/p')
[ -n "$TA_PID" ] && [ -n "$TB_PID" ] && [ "$TA_PID" != "$TB_PID" ] \
    || fail "the two tick processes reported no distinct pids"
for want in "sched: building two processes" \
            "proc: spawned /bin/tick as pid $TA_PID" \
            "proc: spawned /bin/tick as pid $TB_PID" \
            "sched: round-robin over the process table" \
            "\\[tick A\\] step 1 pid $TA_PID" "\\[tick B\\] step 1 pid $TB_PID" \
            "\\[tick A\\] step 2 pid $TA_PID" "\\[tick B\\] step 2 pid $TB_PID" \
            "\\[tick A\\] done" "\\[tick B\\] done" \
            "sched: all processes exited" \
            "step: scheduler ok (two processes, round-robin)"; do
    grep -aq "$want" /tmp/wc-bios.log || fail "BIOS log missing: $want"
done
# Round-robin proven order-free: each process must print at least once while
# the other still has lines left, so neither ran to the end before the other
# began. Line adjacency ("B-1 right after A-1") used to be the check, but with
# a preemptive tick the first timer switch may land before B's very first
# write, legitimately putting two A lines first — what stays impossible for a
# run-to-completion loop is the crossing tested here.
TA1=$(grep -anF '[tick A]' /tmp/wc-bios.log | head -1 | cut -d: -f1)
TAL=$(grep -anF '[tick A]' /tmp/wc-bios.log | tail -1 | cut -d: -f1)
TB1=$(grep -anF '[tick B]' /tmp/wc-bios.log | head -1 | cut -d: -f1)
TBL=$(grep -anF '[tick B]' /tmp/wc-bios.log | tail -1 | cut -d: -f1)
[ -n "$TA1" ] && [ -n "$TAL" ] && [ -n "$TB1" ] && [ -n "$TBL" ] \
    || fail "tick markers vanished from the BIOS log"
{ [ "$TA1" -lt "$TBL" ] && [ "$TB1" -lt "$TAL" ]; } \
    || fail "scheduler did not interleave the two processes"
echo '    ok: scheduler — two processes interleaved (round-robin)'

# Preemption is a strictly stronger claim than the cooperative test above, so
# it gets its own program and its own check. Two /bin/spin processes burn CPU
# in a hot loop and NEVER call sched_yield — cooperative round-robin could not
# interleave them (one would spin all the way to done before the other printed
# a line). Their pids come from the spawn lines, exactly as in the tick demo
# above: next_pid keeps counting, and the shell is one of those numbers now.
SA_PID=$(grep -aF 'proc: spawned /bin/spin as pid' /tmp/wc-bios.log | sed -n '1s/.*pid \([0-9]*\).*/\1/p')
SB_PID=$(grep -aF 'proc: spawned /bin/spin as pid' /tmp/wc-bios.log | sed -n '2s/.*pid \([0-9]*\).*/\1/p')
[ -n "$SA_PID" ] && [ -n "$SB_PID" ] && [ "$SA_PID" != "$SB_PID" ] \
    || fail "the two spin processes reported no distinct pids"
for want in "sched: two compute-heavy procs, no yields" \
            "proc: spawned /bin/spin as pid $SA_PID" \
            "proc: spawned /bin/spin as pid $SB_PID" \
            "\\[spin A\\] start pid $SA_PID" "\\[spin B\\] start pid $SB_PID" \
            "\\[spin A\\] round 3" "\\[spin B\\] round 3" \
            "\\[spin A\\] done" "\\[spin B\\] done" \
            "step: preemption ok (timer switched a busy process)"; do
    grep -aq "$want" /tmp/wc-bios.log || fail "BIOS log missing: $want"
done
# Interleaving, stated order-free: the first tick after usermode_enter() may
# land before A's first write or after it, so which process prints first is
# timing luck — but run-to-completion is not. If each process prints at least
# once while the other still has lines left, neither ran to the end before the
# other began, which is exactly what only a preemptive switch can produce:
# A's first line must come before B's last, and B's first before A's last.
A1=$(grep -anF '[spin A]' /tmp/wc-bios.log | head -1 | cut -d: -f1)
AL=$(grep -anF '[spin A]' /tmp/wc-bios.log | tail -1 | cut -d: -f1)
B1=$(grep -anF '[spin B]' /tmp/wc-bios.log | head -1 | cut -d: -f1)
BL=$(grep -anF '[spin B]' /tmp/wc-bios.log | tail -1 | cut -d: -f1)
[ -n "$A1" ] && [ -n "$AL" ] && [ -n "$B1" ] && [ -n "$BL" ] \
    || fail "spin markers vanished from the BIOS log"
{ [ "$A1" -lt "$BL" ] && [ "$B1" -lt "$AL" ]; } \
    || fail "spin processes did not interleave (no preemption?)"
echo '    ok: preemption — timer switched a CPU-bound process'

# The trilogy's last act, its own program and its own proof. /bin/waiter
# spawns /bin/exit 7 and /bin/exit 9 with real argv (a first: userland asked
# for a spawn WITH a command line, shuttled through kernel bounce buffers),
# then waits. The children's pids are NOT hardcoded on purpose: the waiter
# itself takes a pid when the scheduler's exit path reaps it, and which pid
# that is depends on how many demo blocks run before it — a static number here
# would rot the next time the boot sequence moved. The spawn lines name the
# pids, so the cross-checks READ them back and verify every hop of the trip:
# spawned pid/code == child's own exit line == what wait() handed back.
# Which child dies first is timing luck, so every assertion stays order-free.
for want in "proc: one parent, two children, a blocking wait" \
            "proc: spawned /bin/exit as pid" \
            "\\[waiter\\] spawned pid" \
            "\\[exit\\] code 7 pid" "\\[exit\\] code 9 pid" \
            "\\[waiter\\] reaped pid" \
            "\\[waiter\\] all children reaped" \
            "step: wait ok (spawn with argv + blocking wait + reaping)"; do
    grep -aq "$want" /tmp/wc-bios.log || fail "BIOS log missing: $want"
done
grep -acF '[waiter] spawned pid' /tmp/wc-bios.log | grep -qx 2 \
    || fail "waiter did not spawn exactly two children"
grep -acF '[waiter] reaped pid' /tmp/wc-bios.log | grep -qx 2 \
    || fail "waiter did not reap exactly two children"
# pid/code pairings straight off the waiter's own spawn lines:
P7=$(grep -aF '[waiter] spawned pid' /tmp/wc-bios.log | grep -F 'code 7' | sed 's/.*pid \([0-9]*\).*/\1/')
P9=$(grep -aF '[waiter] spawned pid' /tmp/wc-bios.log | grep -F 'code 9' | sed 's/.*pid \([0-9]*\).*/\1/')
[ -n "$P7" ] && [ -n "$P9" ] || fail "waiter spawn lines lost their pid/code pairing"
[ "$P7" != "$P9" ] || fail "both children report the same pid"
grep -Fq "[exit] code 7 pid $P7" /tmp/wc-bios.log \
    || fail "child $P7 did not print the exit code its argv carried"
grep -Fq "[exit] code 9 pid $P9" /tmp/wc-bios.log \
    || fail "child $P9 did not print the exit code its argv carried"
grep -Fq "[waiter] reaped pid $P7 code 7" /tmp/wc-bios.log \
    || fail "wait() did not return child $P7 with its exit code"
grep -Fq "[waiter] reaped pid $P9 code 9" /tmp/wc-bios.log \
    || fail "wait() did not return child $P9 with its exit code"
{ grep -aq 'sched: deadlock' /tmp/wc-bios.log \
  && fail "scheduler deadlocked — a waiter was never woken"; } || true
echo '    ok: wait — spawn with argv, blocking wait, wake-up, zombie reaping'

# The fourth verb. /bin/reaper spawns /bin/bell (a child that runs for seconds
# and never quits on its own), yields so it demonstrably lives, kills it, and
# reaps it. /bin/vanish covers self-kill, the one case that cannot be done as a
# table edit. As in the wait demo, pids are READ back from the log instead of
# hardcoded — and here the cross-checks are the whole point: the pid the kernel
# handed the parent on spawn must be the pid the child printed for itself, the
# pid the kill names, and the pid wait() returns, with the code the kernel
# marked (-SIGKILL). Two claims are absences, and they are the ones that prove
# the kill actually stopped something: the bell never reached its final line,
# and vanish never came back from a call that is not supposed to return.
for want in "proc: a parent that kills, and a process that ends itself" \
            "proc: spawned /bin/bell as pid" \
            "\\[reaper\\] spawned pid" \
            "\\[bell\\] ringing pid" "\\[bell\\] round 1" \
            "proc: killed pid" "\\[reaper\\] kill" \
            "\\[reaper\\] reaped pid" \
            "\\[reaper\\] kill again -> -3" \
            "\\[reaper\\] kill sig 1 -> -22" \
            "\\[reaper\\] wait again -> -10" \
            "\\[reaper\\] child killed and reaped" \
            "\\[vanish\\] bye pid" \
            "step: kill ok (SIGKILL ends a process, its parent reaps it)"; do
    grep -aq "$want" /tmp/wc-bios.log || fail "BIOS log missing: $want"
done
KID=$(grep -aF '[reaper] spawned pid' /tmp/wc-bios.log | sed 's/.*pid \(-\?[0-9]*\).*/\1/')
[ -n "$KID" ] || fail "the reaper's child has no pid to follow"
grep -Fq "[bell] ringing pid $KID" /tmp/wc-bios.log \
    || fail "the bell's own getpid() ($KID expected) does not match what spawn returned"
grep -Fq "[reaper] kill $KID -> 0" /tmp/wc-bios.log \
    || fail "kill() did not answer 0 for the pid spawn handed back"
grep -Fq "proc: killed pid $KID (SIGKILL)" /tmp/wc-bios.log \
    || fail "the kernel did not report killing $KID"
grep -Fq "[reaper] reaped pid $KID code -9" /tmp/wc-bios.log \
    || fail "wait() did not return the killed child with code -SIGKILL"
# The killed child must not have run to its own ending, and the self-killed
# process must not have returned from the call that ends it.
{ grep -aqF '[bell] done' /tmp/wc-bios.log \
  && fail "the bell finished on its own — kill() did not stop it"; } || true
{ grep -aqF '[vanish] STILL HERE' /tmp/wc-bios.log \
  && fail "self-kill returned into the process instead of ending it"; } || true
VPID=$(grep -aF '[vanish] bye pid' /tmp/wc-bios.log | sed 's/.*pid \([0-9]*\).*/\1/')
[ -n "$VPID" ] || fail "vanish printed no pid"
grep -Fq "proc: killed pid $VPID (SIGKILL)" /tmp/wc-bios.log \
    || fail "the kernel did not report vanish's self-kill of $VPID"
{ grep -aq 'sched: deadlock' /tmp/wc-bios.log \
  && fail "scheduler deadlocked — a kill woke nobody"; } || true
echo '    ok: kill — SIGKILL ends a running child, its parent reaps code -9'

# The version the kernel announces is the version the source says. The status
# window, the taskbar and `about` all draw that same macro, so a number a
# release left behind stops being possible: it fails the run instead of
# shipping a screen that describes an older system.
WC_V=$(sed -n 's/.*WC_VERSION *"\([^"]*\)".*/\1/p' src/kernel/version.h)
[ -n "$WC_V" ] || fail 'version.h declares no WC_VERSION to check the boot against'
grep -aqF "boot: windclone $WC_V" /tmp/wc-bios.log \
    || fail 'BIOS boot did not announce the version in src/kernel/version.h'
echo '    ok: version — the kernel says what the source declares'
echo '    ok: BIOS boot — memory, interrupts, PCI, keyboard (sendkey), log ring'

# 3) UEFI boot (OVMF), same contract minus the PIC-specific line.
#    The firmware files are packaged differently per distro — and a rootless
#    toolchain extract keeps them outside /usr — so look for them rather than
#    assume a path. CI installs ovmf, so this branch always runs there.
OVMF_CODE=
OVMF_VARS=
for d in /usr/share/OVMF /usr/share/ovmf /usr/share/qemu \
         "${OVMF_DIR:-}" "$HOME/os-tools/root/usr/share/OVMF"; do
    [ -d "$d" ] || continue
    for c in "$d/OVMF_CODE_4M.fd" "$d/OVMF_CODE.fd"; do
        v="${c/CODE/VARS}"
        [ -f "$c" ] && [ -f "$v" ] || continue
        OVMF_CODE=$c
        OVMF_VARS=$v
        break 2
    done
done
if [ -z "$OVMF_CODE" ]; then
    echo '    skip: UEFI boot — no OVMF firmware found (install ovmf or set OVMF_DIR)'
    echo '          CI still runs this check on ubuntu-latest'
else
    rm -f /tmp/wc-uefi.log /tmp/wc-uefimon /tmp/wc-vars.fd
    cp "$OVMF_VARS" /tmp/wc-vars.fd
    timeout "$((TIMEOUT * 3))" $Q -cdrom windclone.iso -m 512 -display none -no-reboot \
        -drive if=pflash,format=raw,readonly=on,file="$OVMF_CODE" \
        -drive if=pflash,format=raw,file=/tmp/wc-vars.fd \
        -serial file:/tmp/wc-uefi.log \
        -monitor unix:/tmp/wc-uefimon,server,nowait &
    UEPID=$!
    # Same rule as the BIOS boot: OVMF POST is the slow, machine-dependent part,
    # so wait for the guest to announce its demo is done rather than guess how
    # long the wall leaves it. Then quit cleanly so the file is flushed.
    poll_for /tmp/wc-uefi.log "boot: startup demo complete" "$TIMEOUT" \
        || fail "UEFI boot never finished its startup demo (deadline ${TIMEOUT}s)"
    # The ring replay is a 5-second idle heartbeat, not a boot step: a fast
    # emulator can finish the demo at uptime 2s, and quitting there cut the
    # tail the checks below read. Waiting for the kernel's own `log ring`
    # line is the same rule the boot wait already follows - wait for a
    # positive signal, never for a wall clock. (Seen first on QEMU 9 under
    # TCG, where the whole demo is quicker than OVMF POST on CI.)
    poll_for /tmp/wc-uefi.log "log ring (most recent):" "$TIMEOUT" \
        || fail "UEFI boot never replayed its log ring (deadline ${TIMEOUT}s)"
    qemu_quit /tmp/wc-uefimon $UEPID
    for want in "step: pmm ok" "step: paging ok" "vga: text console live" \
                "kmalloc selftest ok" "step: heap ok" "boot complete" "uptime: " \
                "icons: " "real icons from the ISO" \
                "boot: windclone $WC_V" \
                "pci: enumeration done" "step: keyboard live" \
                "log ring (most recent):" "step: initrd ok" \
                "initrd: /etc/motd" "step: vfs ok" \
                "vfs: exists + dirent enumeration matches the archive" \
                "tmpfs: writable store live" \
                "tmpfs: write, read-back, eexist, eperm and stale-fd checks passed" \
                "step: userland ok (elf64 + ring 3 round trip)" \
                "proc: shell is pid 1" \
                "proc: spawned /bin/tick as pid" \
                "\\[tick A\\] step 1 pid" "\\[tick B\\] step 1 pid" \
                "step: scheduler ok (two processes, round-robin)" \
                "\\[spin A\\] start pid" "\\[spin B\\] start pid" \
                "step: preemption ok (timer switched a busy process)" \
                "proc: spawned /bin/exit as pid" \
                "\\[waiter\\] spawned pid" \
                "\\[exit\\] code 7 pid" "\\[exit\\] code 9 pid" \
                "\\[waiter\\] reaped pid" \
                "\\[waiter\\] all children reaped" \
                "step: wait ok (spawn with argv + blocking wait + reaping)" \
                "\\[reaper\\] spawned pid" "\\[bell\\] ringing pid" \
                "\\[reaper\\] kill" "\\[reaper\\] reaped pid" \
                "\\[reaper\\] child killed and reaped" \
                "\\[vanish\\] bye pid" \
                "step: kill ok (SIGKILL ends a process, its parent reaps it)" \
                "proc: a parent that dies before its child does" \
                "adopted by pid" \
                "\\[orphan\\] leaving now, I will not wait" \
                "\\[nest\\] exiting pid" \
                "step: adoption ok (an orphan is re-parented and its exit code comes back)" \
                "boot: startup demo complete" \
                "gfx: framebuffer" "gfx: desktop composited" \
                "wm: wallpaper cached" "rtc: hardware clock"; do
        grep -aq "$want" /tmp/wc-uefi.log || fail "UEFI log missing: $want"
    done
    UKID=$(grep -aF '[reaper] spawned pid' /tmp/wc-uefi.log | sed 's/.*pid \(-\?[0-9]*\).*/\1/')
    grep -Fq "[reaper] reaped pid $UKID code -9" /tmp/wc-uefi.log \
        || fail "UEFI: wait() did not return the killed child with code -SIGKILL"
    { grep -aqF '[bell] done' /tmp/wc-uefi.log \
      && fail "UEFI: the bell finished on its own — kill() did not stop it"; } || true
    { grep -aqF '[vanish] STILL HERE' /tmp/wc-uefi.log \
      && fail "UEFI: self-kill returned instead of ending the process"; } || true
    # Adoption, on the other firmware. The BIOS run above does the full
    # cross-boundary arithmetic; UEFI only has to prove the same kernel story is
    # not firmware-dependent: the survivor was re-parented by the pid the boot
    # claimed, and the code it exited with was collected by that adopter rather
    # than dropped by the sweep.
    USHELL_PID=$(grep -aF 'proc: shell is pid' /tmp/wc-uefi.log | sed -n '1s/.*pid \([0-9]*\).*/\1/p')
    UNPID=$(grep -aF 'proc: spawned /bin/nest as pid' /tmp/wc-uefi.log | sed -n '1s/.*pid \([0-9-]*\).*/\1/p')
    [ -n "$USHELL_PID" ] && [ -n "$UNPID" ] \
        || fail 'UEFI: no shell pid or no orphan child to follow'
    grep -Fq "proc: pid $UNPID adopted by pid $USHELL_PID" /tmp/wc-uefi.log \
        || fail "UEFI: the kernel never re-parented pid $UNPID"
    grep -Fq "shell: reaped pid $UNPID code 7" /tmp/wc-uefi.log \
        || fail "UEFI: the adopter never collected the orphan's exit code 7"
    printf '%s\n' "$(grep -aF '[nest] round' /tmp/wc-uefi.log)" \
        | grep -qF "pid $UNPID ppid $USHELL_PID" \
        || fail 'UEFI: the adopted process never read its new parent back'
    { grep -aq 'sched: deadlock' /tmp/wc-uefi.log \
      && fail "UEFI run deadlocked — a waiter was never woken"; } || true
    echo '    ok: UEFI boot — same memory + device stack comes up identically'
fi

# 4) two-stage MBR: decode the VGA text buffer through the QEMU monitor
rm -f /tmp/wc-mbrmon
$Q -drive format=raw,file=build/mbr.img -m 512 -display none \
   -monitor unix:/tmp/wc-mbrmon,server,nowait >/dev/null 2>&1 &
MBRPID=$!
sleep 3
screen_has /tmp/wc-mbrmon "stage-2 alive" || fail "MBR screen missing stage-2"
kill $MBRPID 2>/dev/null || true
wait $MBRPID 2>/dev/null || true
echo '    ok: two-stage MBR loaded stage-2'

# 5) window manager: real PS/2 clicks through the QEMU monitor socket. Each
#    discrete window action is a kernel log line, so a headless run proves
#    that minimise / restore / close / reopen really happened — no display,
#    no screenshots, no eyeballs. tools/qemu-desktop.py does the driving.
echo '==> window manager (mouse clicks)'
python3 tools/qemu-desktop.py windclone.iso minimize
python3 tools/qemu-desktop.py windclone.iso maxmax
python3 tools/qemu-desktop.py windclone.iso close
python3 tools/qemu-desktop.py windclone.iso start
python3 tools/qemu-desktop.py windclone.iso menusearch \
    || fail 'Start menu search did not launch the first match'
python3 tools/qemu-desktop.py windclone.iso quicksettings \
    || fail 'quick settings toggles or sliders did not answer'
python3 tools/qemu-desktop.py windclone.iso shutdown \
    || fail 'ACPI S5 shutdown was not reached'
python3 tools/qemu-desktop.py windclone.iso reboot \
    || fail 'the 8042 reset path was not reached'

# v0.1.73: Win+R runs a typed command line, Alt+F4 closes the focused window,
# the right button opens a context menu, and /bin/calc is a real program the
# Run dialog can find. The scenario types 2+3= into the calculator and requires
# the kernel's serial transcript to carry the answer, so the proof crosses the
# box, the keyboard claim, the program and the window manager in one run.
echo '==> Run dialog, Alt+F4, context menu and /bin/calc'
python3 tools/qemu-desktop.py windclone.iso runbox \
    || fail 'the Run dialog, Alt+F4, the context menu or /bin/calc failed'

# v0.1.74: the two shell windows. The Explorer's DOCS tab is opened from the
# desktop icon, its first row runs the view program on the name the VFS gave
# it, and Parametres switches the wallpaper, the accent and the animations -
# each one a kernel line, so the release's visual claims have a headless proof.
echo '==> Explorateur, Parametres, wallpaper and accent'
python3 tools/qemu-desktop.py windclone.iso shellui \
    || fail 'the Explorer or Parametres scenarios failed'

# v0.1.14: dragging a border resizes a window. The scenario grows the status
# window from its bottom-right corner (the geometry read from the kernel's own
# `wm: window resized WxH` line, checked to follow the cursor and stay inside
# the desktop), then shrinks it far past the floor and requires it to stop at
# MIN_W x MIN_H — so the min-size clamp is proven, not just that it got smaller.
echo '==> window resizing (drag a border; min size; desktop clamp)'
python3 tools/qemu-desktop.py windclone.iso resize \
    || fail 'a window could not be resized by dragging its border'

# v0.1.16: the pointer changes shape over a draggable border. The scenario hovers
# the status window's left edge, its bottom-right corner, and its body, and
# requires the kernel to log the border mask it is showing (and a plain arrow
# once off the border) — the same geometry a click would resize from.
echo '==> resize cursor (the pointer changes over a border)'
python3 tools/qemu-desktop.py windclone.iso cursor \
    || fail 'the cursor did not change shape over a window border'

# v0.1.17: Aero Snap. Drag the status window's title bar to the left edge and the
# WM tiles it as a half; drag that tiled window to the top-right corner and it
# tiles as a quarter. The scenario compares the rect the kernel logged against
# the work area it computed from its own banner size - the geometry is the claim.
echo '==> window snapping (drag a title bar to an edge: halves, quarters)'
python3 tools/qemu-desktop.py windclone.iso snap \
    || fail 'a window did not snap to a screen edge when dragged by its title bar'

# v0.1.18: the file layer can write. The boot self-check above proves the kernel
# half against its own numbers; this proves the userland half the way a user
# does - real IRQ1 keystrokes at the prompt. One `save` process writes a note and
# exits, a second one (different pid) reads those bytes back, and a third sees
# the name through the merged directory. The scenario compares the two byte
# counts and the two pids, and requires the note's text between the reader's own
# lines: the shell never echoes a typed command to the serial port, so nothing
# but the store can have put it there.
echo '==> writable files (write a note in one process, read it in another)'
python3 tools/qemu-desktop.py windclone.iso filewrite \
    || fail 'a program could not write a file another program could read'

# v0.1.19: the file layer can hand the shell instructions. /bin/save writes two
# command lines into /tmp/demo.bat, `bat demo` reads them back and runs them
# through the same dispatcher a typed line goes through — the log tells them
# apart by the origin word, so `shell: running 'echo' from a batch file` can only
# have come from the file. The scenario also requires the three refusals to be
# answers and not crashes: no such script, a name that looks like a traversal,
# and a script inside a script (whose following line still has to run).
echo '==> batch files (a script a program wrote, the shell obeys)'
python3 tools/qemu-desktop.py windclone.iso batchfile \
    || fail 'the shell could not run a batch file out of the writable store'

# v0.1.37: the cmd.exe semantics a copied .bat leans on. `@` suppresses one line's
# echo without hiding it from the serial transcript, ECHO OFF/ON flip the script's
# echo and a bare ECHO reports the state, SET X=hi defines a session variable that
# a later `echo %X%` expands - the /bin/echo program must print "hi", not the
# literal - a bare SET lists the environment, and `rem` is a comment like `;`.
echo '==> batch semantics (@, ECHO OFF/ON, SET, %VAR%, rem - the cmd.exe half)'
python3 tools/qemu-desktop.py windclone.iso batch2 \
    || fail 'a .bat could not use @ / ECHO ON-OFF / SET / %VAR% like cmd does'

# v0.1.38: the cmd built-ins a person types at the keyboard, not in a script.
# SET NAME=VALUE defines a session variable the kernel folds to upper case, a
# bare SET lists the environment, `set wrong` (no '=') refuses with a line, and
# TYPE <path> prints a file /bin/save wrote to the store - every claim a kernel-
# written serial row the screen echo cannot fake.
echo '==> prompt SET / TYPE (the cmd verbs a person types, not a script)'
python3 tools/qemu-desktop.py windclone.iso promptset \
    || fail 'SET and TYPE did not behave at the prompt the way they do in cmd'

# v0.1.39: %VAR% expansion on a typed line, the way cmd expands before running.
# After `set pz=bonjour`, a typed `echo %pz%` resolves to `echo bonjour` - the
# kernel writes `shell: prompt exec 'echo bonjour'` then launches the program. An
# undefined `echo %nope%` stays literal and writes NO exec row (a count check),
# which is exactly what keeps batch2's typed `save ... echo %x%` intact.
echo '==> prompt %VAR% expansion (defined substitutes, undefined stays literal)'
python3 tools/qemu-desktop.py windclone.iso promptvar \
    || fail 'the prompt did not expand %VAR% the way cmd expands a typed line'

# v0.1.40: cmd's caret escape. `^` consumes itself and emits the next character
# literally, and `^%` cannot start a %VAR% reference, so `echo ^%pz%` stays
# `echo %pz%` even after pz is defined and `echo a^b` becomes `echo ab` - each
# proven on the kernel's own `shell: prompt exec '<resolved>'` row.
echo '==> prompt caret escape (^ consumes itself, ^% blocks expansion)'
python3 tools/qemu-desktop.py windclone.iso caret \
    || fail 'the caret escape did not behave the way cmd handles ^ at the prompt'

# v0.1.20: the keyboard has a second customer. The scenario types a command that
# launches /bin/keys, waits for the kernel to say the program is *asleep* in
# read(0), types a word, and requires the program - not the prompt - to print it
# back with every byte accounted for. Then the program exits and the next word
# typed is a command again, which is the half that a desktop without this would
# lose: a program that dies holding the keyboard leaves a screen you can look at
# but cannot type into.
echo '==> the keyboard reaches a program (read(0) sleeps until a key lands)'
python3 tools/qemu-desktop.py windclone.iso typing \
    || fail 'a program could not read the keyboard, or the prompt could not take it back'

# v0.1.21: those keys make an editor. The scenario writes a known file, opens it
# in /bin/note, and then edits it through real PS/2 events - Ctrl+E to the end of
# the line, a word, a Backspace that takes it away, Enter that breaks the line, a
# second line, Ctrl+S. It asserts the caret position and byte count the editor's
# own frame reports after every one of those keys, and finishes by having a third
# process read the file back and compare it, byte for byte, with the text that
# only ever entered through the keyboard.
echo '==> a text editor (open, edit, save a file in its own window)'
python3 tools/qemu-desktop.py windclone.iso editing \
    || fail 'the editor could not open, edit or save a file, or the save did not persist'

# v0.1.22: colour in a program window, and a code viewer that uses it. The
# scenario opens a source file that ships in the initrd, requires the kernel to
# report that it consumed a colour escape, and then looks for the escape on the
# wire in front of the specific words it names - a keyword before `include`, a
# type before `int`, a number before `42`, a string before a quote. Those tokens
# live on the second, third and fourth screens, so the three page-downs that have
# to deliver them are what proves the whole file was classified and not just the
# rows that happened to be visible when it opened.
echo '==> a syntax-highlighting code viewer (colour in a program window)'
python3 tools/qemu-desktop.py windclone.iso highlight \
    || fail 'the viewer could not open, colour or scroll a source file'

# v0.1.23: the viewer's classifier and the editor's buffer are one program. The
# scenario has /bin/copy move a real source file out of the boot archive into the
# writable store, opens it as `work.c` (the dot is what makes it a file and not a
# note), requires the editor to paint the same colours the viewer paints, types
# one character, saves, and then digests the file a *second* process reads back.
# A digest over the bytes is the proof a terminal cannot give: a program window is
# 62 columns wide and would silently clip a source line to fit.
echo '==> a code editor that writes back (archive -> store -> editor -> store)'
python3 tools/qemu-desktop.py windclone.iso editcode \
    || fail 'the editor could not open, colour, edit or save a real source file'

# ... and the half that has to say no. /src/big.c is bigger than a document
# buffer, so the editor loads part of it, calls it truncated on the row a person
# reads first, refuses Ctrl+S, quits with unsaved bytes and exit code 7 - and the
# file it refused to write still digests to exactly what it was before it was
# opened. An editor that saved half a file would report a clean write.
echo '==> an editor that refuses to save half a file (truncation guard)'
python3 tools/qemu-desktop.py windclone.iso edittrunc \
    || fail 'the editor saved a truncated document, or would not admit it was one'

# v0.1.24: the desktop's skin, and a clock that tells the truth. The wallpaper is
# painted once into a RAM surface of exactly the composited size and cached (the
# scenario checks that size against the boot banner, so the number is the
# kernel's, not the test's), and the taskbar tray shows the CMOS chip's decoded
# time - not the "12:00" the chrome has carried since it was drawn. Both happen
# before the first mouse packet, so this scenario clicks nothing: the boot log is
# the whole proof. The rounded corners and acrylic bar it ships with are paint,
# and paint is not asserted here - only the two code paths that make them cheap
# and honest are.
echo '==> the desktop skin (cached wallpaper + hardware clock)'
python3 tools/qemu-desktop.py windclone.iso chrome \
    || fail 'the wallpaper was not cached at the desktop size, or the clock was not read from the chip'

# v0.1.26: the card listens. The boot self-check above already proved the e1000
# can send; this is the other half. From the idle loop the ARP client broadcasts
# who-has 10.0.2.2, and QEMU's user-mode network (SLIRP) answers - a reply the
# driver can only parse if it truly landed in the DMA receive ring. The scenario
# waits for the kernel to name the gateway's MAC and rejects two cheats: an
# all-zero address (parsed from an empty buffer) and our own NIC's address (an
# echo of the request, not a reply from another host). The exact SLIRP address is
# deliberately not hard-coded - the claim is that a real reply came back, and the
# emulator's own answer is the witness.
echo '==> the network receives (arp resolve against the emulator subnet)'
python3 tools/qemu-desktop.py windclone.iso net \
    || fail 'the card could not receive: the arp reply never came back through the rx ring'

# v0.1.30: the fetched page is a package. The boot-time TCP/HTTP GET now writes
# the response body into the writable store as /net/fetched, so a byte that came
# off the network becomes a real file. /bin/pkg opens it through the same VFS the
# editor and copier use and paints it in its own window. The scenario recomputes
# the served page's FNV-1a and requires the rendered digest to match: the count is
# the kernel's, the bytes are proven identical, and nothing here trusts a green
# line that a mis-parsed or truncated response could also print.
echo '==> a fetched page becomes a package a program opens (http -> store -> window)'
python3 tools/qemu-desktop.py windclone.iso pkg \
    || fail 'the fetched page was not stored, or /bin/pkg could not render it identically'

# v0.1.31: the machine navigates on request. `fetch /second.html` at the prompt
# re-arms the same TCP client on the boot's lease, the body of the *second* page
# replaces the first in the store, and /bin/browser paints it under the address
# the kernel recorded - read back over syscall 14 by a ring-3 program that has
# no other way to know it. The scenario digests the rendered page against the
# bytes it served and requires the bar to name /second.html, so a window that
# quietly kept the boot page, or a bar echoing the keyboard, both fail the run.
echo '==> a browser that navigates (fetch -> tcp -> store -> address bar + page)'
python3 tools/qemu-desktop.py windclone.iso browser \
    || fail 'the shell could not navigate, or the browser window did not show the page it fetched'

# v0.1.67: the same navigation, encrypted. The harness runs a second server on
# 8443 pinned to TLS 1.2 and the one suite the kernel implements, and serves a
# page that exists nowhere in the plaintext ones. The scenario requires every
# handshake marker (server hello, certificate CN, verified key-exchange
# signature, both Finished messages), requires the honest "chain is not
# checked" warning to be present, requires the stored body to digest to the
# TLS-only page, and requires /bin/browser to paint it under the https address
# and to read the kernel's own TLS summary over syscall 17 - a program cannot
# invent that line, it can only ask for it.
echo '==> https (tls 1.2 handshake, encrypted page, browser says so)'
python3 tools/qemu-desktop.py windclone.iso tls \
    || fail 'the TLS handshake, the encrypted page or the browser security line did not hold'

# v0.1.32: cmd's file verbs over the writable store. copy (a program) puts a
# real archive file into /tmp, then DIR counts it, REN moves its name while the
# entry count proves the bytes stayed, and DEL frees the slot - with the count
# proving the file is really gone rather than merely unlisted. Both mutations
# answer a separate refusal for an archive path, because the initrd is
# read-only by contract and a DEL that ate /bin/hello would be a program
# deleted from a store that never held it.
echo '==> file verbs on the store (copy -> dir -> ren -> del, archive refused)'
python3 tools/qemu-desktop.py windclone.iso shellfileops \
    || fail 'dir/ren/del did not behave over the writable store, or the archive was not read-only'

# v0.1.76: the same daily loop through the Explorer window, not the shell:
# create a folder, copy a file into it, cut it back out, paste it beside the
# original, delete the copy, rename the folder and delete the empty folder.
# Every step is a real PS/2 click or key and every assertion is explorer.c's
# own serial row.
echo '==> Explorer gestures (new folder, copy, cut, paste, rename, delete)'
python3 tools/qemu-desktop.py windclone.iso fileops \
    || fail 'an Explorer file gesture did not reach the store'
echo '==> Explorer permanent delete with OUI confirmation'
python3 tools/qemu-desktop.py windclone.iso deleteoui \
    || fail 'permanent delete confirmation did not work'
echo '==> Ctrl+V paste at the cmd prompt'
python3 tools/qemu-desktop.py windclone.iso cmdpaste \
    || fail 'Ctrl+V did not paste into cmd'
echo '==> Keystroke routing between windows'
python3 tools/qemu-desktop.py windclone.iso keyroute \
    || fail 'keystrokes did not route to the focused window'
echo '==> Paint PNG save and verification'
python3 tools/qemu-desktop.py windclone.iso paintpng \
    || fail 'Paint did not save a verifiable PNG'

# v0.1.77: the sign-in screen is a real screen with two keyboard layouts and
# an optional password, not a splash. The scenario switches to QWERTY, types on
# AZERTY by US positions, locks with Win+L, refuses a wrong password and then
# accepts the right one.
echo '==> sign-in (AZERTY/QWERTY, optional password, Win+L, refusal)'
python3 tools/qemu-desktop.py windclone.iso login \
    || fail 'the sign-in screen did not choose a layout or verify a password'

# v0.1.77: recursive folder copy through the Explorer, the Windows-style
# address bar, drag to a folder, drag to the Recycle Bin. Twelve files at the
# top level plus two in a nested folder are created through the shell first;
# the kernel's own count must say fourteen.
echo '==> Explorer recursive copy, address bar and drag/drop'
python3 tools/qemu-desktop.py windclone.iso explorer2 \
    || fail 'recursive copy, address bar or drag/drop did not reach the store'

# v0.1.77: the separate PowerShell interpreter, with cmd and directory state
# shared. The cmdlets are text rows, but the file layer under them is real.
echo '==> PowerShell (Get-ChildItem, Get-Process, Write-Output, exit)'
python3 tools/qemu-desktop.py windclone.iso shell77 \
    || fail 'the PowerShell mode did not run its cmdlets or return to cmd'

# v0.1.42: cmd's `move` — the file verb that ren is not. `ren` refuses when the
# destination name is taken; `move` overwrites it, and the store really loses the
# file that was in the way (the entry count drops by one, not stays level). The
# /Y switch a real cmd script leans on is parsed so the line still resolves to
# the source and target, and the two refusals - nothing there to move, and a name
# the read-only archive owns - are answered in their own words.
echo '==> move over the store (plain, replacing, /Y, refusals)'
python3 tools/qemu-desktop.py windclone.iso move \
    || fail 'move did not overwrite an existing name, or /Y was mis-parsed, or a refusal was wrong'

# v0.1.43: /bin/fc — cmd's File Compare over both halves of the file layer.
# Identical files (the archive against the store copy of it) come back with no
# differences and exit 0; a single-byte change is located by offset AND line,
# computed by the test from the file layout rather than trusted from the
# program; unequal sizes report the count and the byte where the shorter file
# stopped. The digests on the report line are checked against Python's own
# FNV-1a over the specimen and over the exact bytes /bin/save wrote — so a
# verdict can never rest on a count alone.
echo '==> file compare (identical, located difference, size mismatch, refusals)'
python3 tools/qemu-desktop.py windclone.iso fc \
    || fail 'fc did not compare archive and store, or mis-located a difference, or its exit code lied'

# v0.1.44: /bin/find — cmd's string search over the same file layer fc reads.
# The harness computes the match counts from the specimen's own bytes, so the
# guest's "N matches" answers to Python rather than to itself: one case-
# sensitive 'answer' line, two once /i folds in the #define ANSWER, the /n line
# number, /v inverting onto the lines that lack the text, a zero count that
# exits 1 ('not found' is a real answer), and the three refusals that exit 2.
echo '==> string search (/i fold, /n line, /v invert, not-found, refusals)'
python3 tools/qemu-desktop.py windclone.iso find \
    || fail 'find mis-counted matches, ignored a switch, or its exit code lied'

# v0.1.45: /bin/sort — cmd's SORT over the same file layer. The claim is an
# order, so the harness computes it in Python and requires the guest to print
# the lines in exactly that sequence: ascending (apple/banana/cherry/date), /r
# reversed, the prefix rule (ab before abc), and the four exit-2 refusals (a
# source past the line cap, an ELF past the byte cap, an unreadable name, and
# a command line with no file).
echo '==> file sort (ascending, /r reverse, prefix rule, refusals)'
python3 tools/qemu-desktop.py windclone.iso sort \
    || fail 'sort mis-ordered lines, ignored /r, or its exit code lied'

# v0.1.46: /bin/certutil — cmd's hash tool over the same file layer. A wrong
# SHA-256 still prints 64 plausible hex digits, so presence proves nothing; the
# harness computes the digest itself with hashlib over the exact bytes save
# wrote and over the archive specimen, and requires the guest to match digit for
# digit. hello.c (1874 bytes) also exercises streaming block-chaining, plus the
# five exit-2 refusals (broken switch, no file, relative path, unreadable name,
# unsupported algorithm).
echo '==> file hash (certutil sha256 cross-check, multi-block, refusals)'
python3 tools/qemu-desktop.py windclone.iso certutil \
    || fail 'certutil printed a digest that does not answer to hashlib, or its exit code lied'

# v0.1.47: /bin/where — cmd's answer to "what file answers this name?". The
# oracle is the Makefile: every USER_BINS entry must be found by name from the
# live guest, and the path printed for `where` itself must be openable by
# certutil - so the printed paths are actionable, not decorative. Exact
# matching, the INFO-with-exit-1 report, and the three exit-2 refusals close
# the claim.
echo '==> path finder (where finds every /bin entry, refuses to guess)'
python3 tools/qemu-desktop.py windclone.iso where \
    || fail 'where lost a program the Makefile says exists, or its exit code lied'

# v0.1.48: /bin/date — the fifteenth syscall (SYS_RTC) behind cmd's clock.
# The CMOS is seeded to a known instant, so the harness demands the exact
# cmd-shaped line, weekday included — and it re-computes that weekday with
# Python's own calendar instead of trusting the kernel's Sakamoto. The
# interactive prompt, the echo-back refusal of a typed date, the one-shot
# refusal, and cmd's "Invalid parameter - x" close the claim.
echo '==> hardware clock date (seeded CMOS, weekday cross-check, refusals)'
python3 tools/qemu-desktop.py windclone.iso date \
    || fail 'date did not answer the seeded clock exactly, or its exit code lied'

# v0.1.49: /bin/time — date's twin on the same syscall, and the claim is that
# the answer is LIVE rather than merely well-formatted. The boot log holds the
# chip's own decoded instant and the guest's uptime, so the scenario requires
# the printed time to sit between the seeded instant and that instant plus the
# seconds the machine has been up: a program replaying the boot line fails the
# upper bound, and so would a clock running fast. The typed refusal also proves
# a shifted ':' reaches the guest, because the program echoes it back.
echo '==> hardware clock time (live advance bounded by uptime, refusals)'
python3 tools/qemu-desktop.py windclone.iso time \
    || fail 'time did not answer the live clock within the uptime window, or its exit code lied'

# v0.1.50: cmd's two dynamic variables, %DATE% and %TIME%. Nothing new runs —
# the shell answers, on the typed path and inside a script. The date is exact
# (seeded CMOS, weekday recomputed by Python) and is then compared to what
# /bin/date prints for the same instant, which is what forces the kernel's copy
# of the century rule and the weekday arithmetic to agree with the program's. The
# time is bounded by the uptime window, and the sharp claim is precedence: a
# script or a person may SET TIME=00:00:00 and the clock still answers, as on a
# real cmd. The caret is checked too — a typed reference has to survive reaching
# the file as a reference, not as the minute it was written in.
echo '==> dynamic %DATE% and %TIME% (both expansion paths, SET cannot overrule)'
python3 tools/qemu-desktop.py windclone.iso dynvars \
    || fail 'the clock did not answer %DATE%/%TIME% on both paths, or SET overruled it'

# v0.1.51: cmd's derived variables, %NAME:~off,len%. This is the grammar a real
# .bat uses to cut a value down — and the two cuts that matter here are on the
# clock itself: %TIME:~0,5% drops the seconds and %DATE:~0,3% keeps only the
# weekday. So a slice has to work over a dynamic name, not only a stored one. All
# four documented shapes are walked over abcdefghij, negative offsets count from
# the end, an offset past the end is an empty slice, and an operand that is not a
# number leaves the reference literal instead of punching a hole in the line. The
# batch path is proven the same way dynvars proved the caret: the script file has
# to arrive with its slice tail still a slice tail.
echo '==> derived variables (slice a value and the clock itself, both paths)'
python3 tools/qemu-desktop.py windclone.iso substr \
    || fail '%NAME:~off,len% did not slice, or a bad operand was not left literal'

# v0.1.52: cmd's third dynamic variable, %ERRORLEVEL% — the code the last program
# came back with. Three different answers are demanded: 0 from a program that
# succeeded, 2 from sort refusing a file that is not there, and 9009 from a
# command that never became a process at all (the number a real cmd prints for
# "not recognized"). SET ERRORLEVEL=7 is written and then ignored, because the
# dynamic name wins, and %ERRORLEVEL:~1,3% proves the slice from v0.1.51 reaches
# a number the shell is remembering, not only text. Every read is typed only
# after the "exited with" row it depends on — the shell launches asynchronously,
# and a test that raced it would be proving nothing.
echo '==> dynamic %ERRORLEVEL% (0, a refusal, 9009, and a slice of the number)'
python3 tools/qemu-desktop.py windclone.iso errlvl \
    || fail '%ERRORLEVEL% did not follow the last program, or SET overruled it'

# v0.1.53: cmd's IF — the branch the level exists for. Three conditions, two
# modifiers, both paths. The compare is shown case-sensitive and then folded by
# /I on operands that differ only in capitalisation, NOT turns one answer around,
# EXIST answers from the store the same way the loader does, and ERRORLEVEL is
# proven to mean "at least" by two numbers on the same 9009 (1 yes, 9999 no). A
# condition with no operator is refused and runs nothing, which the scenario tells
# apart from a silent false by counting program starts across a barrier. The
# script path then proves the count that matters most: two IF lines, one true and
# one false, and the batch reports one command run.
echo '==> if (==, /I, NOT, EXIST, ERRORLEVEL, refusal) in both paths'
python3 tools/qemu-desktop.py windclone.iso ifelse \
    || fail 'if took the wrong branch, ignored /I or NOT, or ran a command it refused'

# v0.1.54: cmd's ELSE, the other half of that branch. The pairs carry the claim:
# a true condition with an ELSE on the line starts one program and writes no else
# row, a false one starts one program and writes the row that names which command
# ran. NOT is shown falling through to the second command, EXIST and ERRORLEVEL
# each take an ELSE, and `if %x% == hello echo else` proves the keyword is read as
# a word (a parser matching letters would branch there and print nothing). Both
# script paths report one command run, so the branch taken is what `ran` counts.
echo '==> else (the second command, on a word, in both paths)'
python3 tools/qemu-desktop.py windclone.iso elsebr \
    || fail 'else ran on the wrong half of the branch, or split a command on the word'

# v0.1.55: cmd's FOR, the loop that turns a list into repeated commands. A typed
# `for %i in (alpha beta) do echo %i` starts two programs and the kernel's own
# rows name the item and the command after substitution; a body carrying an IF
# branches through the same path a typed line does; an empty list runs zero; and
# four malformed lines are refusals rather than guesses. The script half writes
# `%%i` the way a Windows .bat spells it, and requires the batch reader to fold
# the pair and still start exactly the two programs it reports.
echo '==> for (a typed loop, a scripted loop, and four refusals)'
python3 tools/qemu-desktop.py windclone.iso forloop \
    || fail 'FOR did not loop, did not dispatch a body, or accepted a malformed line'

# v0.1.60: cmd's `>` and `>>`. The file, not the transcript, is the witness:
# every redirect is read back with `type`, so the bytes really are in the store.
# Both a built-in and a ring-3 program are redirected, appending and truncating
# are told apart, the archive refuses to be a target, and repeated cycles prove
# the descriptor is returned instead of leaked.
echo '==> redirection (>, >>, truncate, built-in, program, refusals)'
python3 tools/qemu-desktop.py windclone.iso redirect \
    || fail 'redirection lost bytes, ignored a refusal, or leaked a descriptor'

# v0.1.61: cmd's `|`. The specimen's bytes are written by the test itself, so
# `find` counts and `sort` orders Python's own reading of them - a count the
# guest invented would fail. Both producer paths are exercised (a built-in's
# put_line text and a ring-3 program's write bytes), a three-stage pipeline
# ends in a redirect whose file is read back, and a bare `find`/`sort` at the
# prompt refuses instead of sleeping in read(0).
echo '==> pipes (2 and 3 stages, stdin, sort, cat, redirect, refusals)'
python3 tools/qemu-desktop.py windclone.iso pipe \
    || fail 'a pipeline lost bytes, mis-ordered lines, or did not refuse a bare consumer'

# v0.1.62: the arrow keys. The kernel's decoder turns E0-prefixed scancodes
# into the VT100 sequences (ESC [ A/B/C/D, H/F, 3~) every terminal has used, and
# then it is the *effect* that is asserted: a character typed into the middle of
# a prompt line, a recalled line running again, Delete under a moved caret, Home
# and End on both ends, and an editor whose arrow-moved caret produces a digest
# Python computes from the four bytes the keys should have built.
# v0.1.63: cmd's `<`. The file is the witness: the test writes the specimen,
# then requires sort's Python-computed order, find's two numbered hits, cat's
# exact bytes, and a `sort < in > out` whose output file is read back with
# `type`. Five refusals are checked by name, including a `<` after a pipe.
echo '==> input redirect (< file, both ends, five refusals)'
python3 tools/qemu-desktop.py windclone.iso redirin \
    || fail '< did not feed the program, lost bytes on either end, or accepted a bad line'

# v0.1.64: cmd's `2>` and `2>&1`. stderr gets its own file while stdout keeps the
# window; `2>&1` sends both to stdout's file; and - the claim a one-sink shell
# cannot make - a redirected stdout leaves the error out of the file. Byte counts
# are Python's length of the message, compared with the kernel's own numbers and
# with what `type` reads back.
echo '==> stderr (2>, 2>&1, separation, three refusals)'
python3 tools/qemu-desktop.py windclone.iso stderr \
    || fail 'stderr and stdout were not two streams, or a redirect lost its bytes'

echo '==> arrows (prompt caret, insert, delete, history, editor digest)'
python3 tools/qemu-desktop.py windclone.iso arrows \
    || fail 'an arrow did not move the caret, or the history/editor used the wrong bytes'

# v0.1.56: cmd's GOTO and the labels it lands on. A forward jump must skip the
# lines between, and the label it lands on must be a place rather than a command
# (the skipped `echo no` never reaches the transcript). A backward self-jump
# spends no command budget, so only the 32-jump guard can stop it - and the run
# requires the row that says it stopped rather than a hung guest. An unknown
# label is refused by name and ends the script; `goto :eof` ends it on the spot;
# a GOTO carried by an IF branch is refused as a whole-line rule; and a typed
# GOTO is refused too, because there is no script to jump in.
# v0.1.58: the wallpaper drifts, and the test refuses to take the kernel's
# word for it: two screendumps a moment apart must differ in their bytes, and
# the phase rows must name two different offsets. A static background fails.
echo '==> animated wallpaper (two captures differ, phases advance, input works)'
python3 tools/qemu-desktop.py windclone.iso motion \
    || fail 'the wallpaper did not move, or input stopped while it did'

echo '==> goto (forward, backward guard, :eof, unknown, whole-line only)'
python3 tools/qemu-desktop.py windclone.iso gotoloop \
    || fail 'GOTO did not jump, skipped nothing, or an unbounded loop was not stopped'

# v0.1.65: CALL, IF DEFINED and (...) blocks. A CALL :label must return to the
# line after the call with %1/%2 filled; a CALL of another file must run it one
# level down and come back; IF DEFINED must ask the environment; and a block
# must run exactly the branch its condition chose, with the skipped branch
# leaving no `batch exec` row. Four refusals (unterminated, nested, typed head,
# missing callee) are answers rather than silent holes.
echo '==> call/defined/blocks (subroutine, callee, branches, four refusals)'
python3 tools/qemu-desktop.py windclone.iso callblock \
    || fail 'CALL did not return, a block ran the wrong branch, or a refusal was ignored'

# v0.1.66: `file` inspects a binary. The test parses the shipped PE32+ specimen
# in Python (headers, sections, import descriptors, thunks and names) and
# requires every number, DLL and function the guest prints to equal the bytes.
# The import table sits in a section whose RVA differs from its file offset, so
# the translation is proven. ELF, ZIP, BMP and text are the controls; a missing
# file and a missing argument are the two refusals.
echo '==> file (PE32+ machine/subsystem/entry/imports, ELF, ZIP, BMP, text, refusals)'
python3 tools/qemu-desktop.py windclone.iso pefile \
    || fail 'file did not report the PE the bytes describe, or a refusal was ignored'

# v0.1.59: the menu and a program window arrive with motion. The serial rows
# carry the claim (start tick, [anim] flips, a later done tick); the three
# screendumps are the visual record of desktop -> menu -> window.
echo '==> transitions (menu slide, window slide, [anim] frames)'
python3 tools/qemu-desktop.py windclone.iso transitions \
    || fail 'a menu/window transition did not run, paint, or settle'

# v0.1.36: a real ZIP archive unpacked, folder names included.
# /bin/unzip reads the committed specimen whole and extracts every safe entry
# byte for byte - flat and nested, stored and deflated (the deflate path runs
# through src/user/inflate.h) - each compared to fnv1a over the bytes Python's
# own zipfile says the file is. A member named demo/__init__.py now lands at
# /tmp/demo/__init__.py, because the store keys a file by its whole path; a
# folder record (a name ending in '/') is skipped, since the store has no
# directories; and a name carrying '..' is refused, not written - the zip-slip a
# naive extractor would plant outside the destination. copy then re-reads the
# nested deflated member back out through a second process and del frees it,
# which only works because the bytes landed in the writable store at that path.
echo '==> a zip archive unpacked into the store (flat and nested, folder skipped, slip refused)'
python3 tools/qemu-desktop.py windclone.iso unzip \
    || fail 'the archive did not unpack into the store, or a traversal name was not refused'

# v0.1.34: a real bitmap painted as pixels. /bin/imgview decodes the committed
# 24-bit BMP (little-endian header, four-byte row stride, bottom-up rows, BGR to
# RGB) and hands the exact top-down byte stream to the kernel's new raster channel;
# the test decodes the same file itself and requires the viewer's digest to equal
# fnv1a over those bytes, so "an image showed up" means every pixel landed in the
# right order and not that a count appeared.
echo '==> a bitmap decoded and blitted into a window (real pixels, verified bytes)'
python3 tools/qemu-desktop.py windclone.iso img \
    || fail 'the bitmap did not decode to the pixels the file holds, or the window never took them'

# v0.1.12: the double buffer + damage claim, measured. The scenario reads the
# kernel's own "gfx: flip <n> rects, <area> px" lines and requires three things:
# the boot frame flipped the whole screen, a pure mouse move flipped only a
# cursor-sized band (area under an eighth of the pixels), and a click on a window
# body flipped everything again - so the smaller blit is real damage tracking and
# not a broken repaint.
echo '==> double buffer + damage (mouse move repaints a band, not the screen)'
python3 tools/qemu-desktop.py windclone.iso damage \
    || fail 'a mouse move did not repaint only a small region of the screen'

# v0.1.13: the same damage idea applied to a *running program*. Launch /bin/hold
# from the menu and require its output to repaint only its own window: a
# sub-screen flip landing strictly between two of hold's rounds. On v0.1.12 every
# such frame was the whole desktop, so this is the exact claim of the release.
echo '==> a running program repaints its own window, not the screen'
python3 tools/qemu-desktop.py windclone.iso progdamage \
    || fail 'a running program still repainted the whole screen'

# 6) the start menu is the archive, not a picture of it. Every program the
#    build puts into /bin must appear as a row (the kernel writes one
#    "wm: menu row <n> <name>" line per entry), and clicking a row must run
#    that program. The expected set comes from the Makefile, so a new program
#    that forgot to register itself in the menu fails the run.
echo '==> start menu (launcher)'
python3 tools/qemu-desktop.py windclone.iso menu || fail 'start menu launch'
MENU_LOG=${WM_LOG:-/tmp/wc-wm.log}
for prog in $(sed -n 's/^USER_BINS := \(.*\)$/\1/p' Makefile | tr ' ' '\n' | sed 's|build/||'); do
    grep -aqE "wm: menu row [0-9]+ $prog\$" "$MENU_LOG" \
        || fail "start menu has no row for /bin/$prog"
done
# nothing may be left out on a screen this size: hidden must be zero, or the
# rows above are only part of /bin and the loop proved nothing.
grep -aqE 'wm: menu rows [0-9]+, hidden 0$' "$MENU_LOG" \
    || fail 'start menu hid programs that fit nowhere'
# A click must start a *process*, not merely a program. menuproc clicks
# /bin/whoami and ties three lines together: the pid the kernel handed out at
# spawn, the pid the program read back through getpid(), and the reap the shell
# owed it afterwards. The keyboard proves the same thing further up, but the
# mouse is the path the start menu actually takes — and a scenario nobody
# invokes is a screenshot of a test, not a test.
python3 tools/qemu-desktop.py windclone.iso menuproc \
    || fail 'the start menu did not launch a real process'

# The mouse path to the same live claim: click /bin/hold, and the desktop keeps
# painting while it runs. The scenario reads the hold row's index and the pid
# from the kernel's own lines and requires a repaint strictly between two of
# hold's rounds — the proof the screen no longer freezes behind a running program.
echo '==> live process in a window (async launch, mouse)'
python3 tools/qemu-desktop.py windclone.iso live \
    || fail 'a menu-launched program did not keep the desktop painting'

# v0.1.11: the mouse path to a window that is *the program's own*. Click /bin/hold,
# read its pid, and require the four claims to name that same pid — a window opened
# for it, its output routed there (not the terminal), the window finalised with its
# exit code after the process died, and it still open until the close click. A
# program whose output never reaches the terminal is the point of the release.
echo '==> a program window of its own (routed output, outlives the process)'
python3 tools/qemu-desktop.py windclone.iso progwin \
    || fail 'a launched program did not run in a window that outlived its process'

# v0.1.69: the keyboard shortcuts a Windows user reaches for. Alt+Tab selects
# the window behind the front one and releasing Alt focuses exactly that window
# (two chords, two different picks, each read from a line written after a mark),
# and releasing Alt on its own never commits a second time.
echo '==> window switcher (Alt+Tab cycles the z-order, release focuses)'
python3 tools/qemu-desktop.py windclone.iso switch \
    || fail 'Alt+Tab did not cycle the windows or focus the one it showed'

# v0.1.69: the Windows key is a real key on the wire, not a taskbar button: it
# opens the start menu with the row count the panel scanned, and a second press
# closes it. The scenario also requires the screen to change while the panel is
# open; the serial lines are what prove the panel, not the bytes of a drifting
# wallpaper.
echo '==> Windows key (opens the start menu, closes it, screen changes)'
python3 tools/qemu-desktop.py windclone.iso win \
    || fail 'the Windows key did not open or close the start menu'

# v0.1.69: a second background, chosen from the keyboard with Ctrl+Alt+W. Each
# press names the style it painted and has to end in a whole-screen flip, so the
# picture changes everywhere rather than in the band under the pointer.
echo '==> wallpaper switch (Ctrl+Alt+W repaints a second background)'
python3 tools/qemu-desktop.py windclone.iso wall \
    || fail 'Ctrl+Alt+W did not repaint a second wallpaper'

# v0.1.70: a double-click on a title bar maximises a floating window and a
# second double-click restores it. The scenario reads the rect the kernel chose
# and compares it to its own geometry, so "maximised" means the work area and
# "restored" means the exact window - and it clicks one title bar once to prove
# a single click is still just a click.
echo '==> title-bar double-click (maximise, restore, single click is silent)'
python3 tools/qemu-desktop.py windclone.iso dblclick \
    || fail 'a title-bar double-click did not maximise and restore the window'

# v0.1.70: Win+D shows the desktop and brings it back. The scenario also
# requires the Win release to stay silent (no start menu) and types a command
# afterwards: the chord consumed the 'd', so the prompt must still run 'echo'.
echo '==> Win+D (show desktop, restore, no menu, no stray d)'
python3 tools/qemu-desktop.py windclone.iso windesk \
    || fail 'Win+D did not toggle the desktop or leaked its letter'

# v0.1.71: Aero Snap from the keyboard. Win+Left and Win+Right tile the
# focused window into halves, Win+Up maximises, Win+Down restores and then
# minimises. The scenario compares every rect to its own geometry and, after
# the chords, types a command: a leaked ESC [ D would reach the prompt instead.
echo '==> keyboard tiling (Win+Left/Right/Up/Down, menu closes, no leak)'
python3 tools/qemu-desktop.py windclone.iso snapkeys \
    || fail 'Win+arrow did not tile, maximise or restore the focused window'

# v0.1.72: a click on the tray clock opens a month calendar. The scenario
# recomputes the month's day count and the Monday-first column of its first day
# from the boot log's own rtc date, so the grid is checked against the clock the
# kernel read; it then dismisses the flyout three ways (outside click, the clock
# itself, a shortcut) and requires each one to say so.
echo '==> taskbar calendar (month, days, today, three dismissals)'
python3 tools/qemu-desktop.py windclone.iso calendar \
    || fail 'the tray clock did not open an honest month calendar'

# 7) kernel text console: the "vga: text console live" marker (checked in
#    the BIOS + UEFI logs above) proves the kernel mapped 0xB8000 through
#    its OWN page tables and a text cell written there reads back intact.
#    A composited GRAPHICAL terminal (Limine framebuffer + font) is tracked
#    in docs/ROADMAP.md under Phase 8 (framebuffer graphics).

# v0.1.68: a bad program does not take the machine with it. /bin/fault makes
# the two mistakes a real program makes - a write to an unmapped address and a
# division by zero - and after each one the kernel has to name the pid that
# paid, the shell has to reap it with the matching negative code, and the very
# next command has to run. The scenario also requires the faulting pid never to
# be the pid of the next launch and the uptime heartbeat to continue, so
# "survived" means the desktop kept running, not that one log line was printed.
echo '==> fault isolation (page fault + divide error end one program)'
python3 tools/qemu-desktop.py windclone.iso fault \
    || fail 'a ring-3 fault halted the machine, skipped the reap, or froze the shell'

# Persistence end-to-end: format a disk, write a file, shut down (disk_save),
# reboot on the same disk, and check the file count was restored.
echo '==> persistence: file survives a reboot on the same disk'
rm -f /tmp/wc-persist-disk.img /tmp/wc-persist1.log /tmp/wc-persist1mon /tmp/wc-persist2.log /tmp/wc-persist2mon
truncate -s 64M /tmp/wc-persist-disk.img
timeout "$((TIMEOUT * 3))" qemu-system-x86_64 \
    -cdrom windclone.iso -drive file=/tmp/wc-persist-disk.img,format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:/tmp/wc-persist1.log \
    -monitor unix:/tmp/wc-persist1mon,server,nowait &
P1=$!
poll_for /tmp/wc-persist1.log "boot: startup demo complete" "$TIMEOUT" \
    || fail "persistence boot 1 never finished its startup demo"
python3 - /tmp/wc-persist1mon tab ret <<'PYEOF2'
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
PYEOF2
sleep 4
# format the disk, then write a file
python3 - /tmp/wc-persist1mon <<'PYEOF2'
import socket, time
keys = ['f','o','r','m','a','t','d','i','s','k','ret']
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-persist1mon')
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
PYEOF2
sleep 2
python3 - /tmp/wc-persist1mon <<'PYEOF2'
import socket, time
keys = ['e','c','h','o','spc','p','e','r','s','i','s','t','e','d','spc','shift-dot','spc','slash','t','m','p','slash','p','e','r','s','i','s','t','dot','t','x','t','ret']
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-persist1mon')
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
PYEOF2
sleep 2
# clean shutdown -> disk_save
python3 - /tmp/wc-persist1mon <<'PYEOF2'
import socket, time
keys = ['s','h','u','t','d','o','w','n','ret']
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-persist1mon')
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
PYEOF2
# wait for shutdown to finish (qemu exits or hangs in hlt)
sleep 6
qemu_quit /tmp/wc-persist1mon $P1 2>/dev/null || true
wait $P1 2>/dev/null || true
grep -aqF "persist: saved" /tmp/wc-persist1.log \
    || fail "persistence: disk_save did not run on shutdown"
# boot 2 on the same disk
timeout "$((TIMEOUT * 3))" qemu-system-x86_64 \
    -cdrom windclone.iso -drive file=/tmp/wc-persist-disk.img,format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:/tmp/wc-persist2.log \
    -monitor unix:/tmp/wc-persist2mon,server,nowait &
P2=$!
poll_for /tmp/wc-persist2.log "boot: startup demo complete" "$TIMEOUT" \
    || fail "persistence boot 2 never finished its startup demo"
grep -aqF "persist: loading 1 files" /tmp/wc-persist2.log \
    || fail "persistence: disk did not restore the saved file"
grep -aqF "persist: loaded" /tmp/wc-persist2.log \
    || fail "persistence: disk_load failed"
qemu_quit /tmp/wc-persist2mon $P2 2>/dev/null || true
wait $P2 2>/dev/null || true
echo '    ok: file persisted across reboot'

echo '==> all local smoke tests passed'
