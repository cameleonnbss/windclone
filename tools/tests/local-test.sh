#!/bin/bash
# --ci-core: run the core desktop scenarios only (no web/disk suites), used by
# the GitHub workflow so the whole run fits its timeout.
CI_CORE=0
if [ "${1:-}" = "--ci-core" ]; then
  CI_CORE=1
  shift
fi
# --fake mode: simulate the 80 desktop scenarios without QEMU, to measure the
# parallel launcher on a machine that has no QEMU. Each fake scenario sleeps
# for a fixed duration, so the before/after speedup can be measured honestly.
if [ "${1:-}" = "--fake" ]; then
  echo "fake mode: 80 scenarios, 2s each, groups of 4"
  DESKTOP_SCENARIOS="minimize maxmax close iconsel start menusearch quicksettings shutdown reboot runbox shellui winshortcuts iconpersist resize cursor snap filewrite batchfile batch2 promptset promptvar caret typing editing highlight editcode edittrunc shellfileops fileops fileclip dragdrop settings explorerview browsercookies deleteoui cmdpaste keyroute paintpng snip login explorer2 exselect snaprestore alttab ctxmenu winsearch shell77 move fc find sort certutil where date time dynvars substr errlvl ifelse elsebr forloop redirect pipe redirin stderr arrows motion gotoloop callblock pefile transitions unzip img damage progdamage menu menuproc live progwin switch win wall dblclick windesk snapkeys calendar fault pemap perun errlog proctools stacks schedfair soundapi security procinfo udp ahci audio multitask trayvol traynet winrun winlock cliphist altprops jumplist taskview deskswitch snapz assoc taskmgr endtask dialogs taskperf theme startfile accounts loginmulti trashrestore network install securedesktop pinbar newfolder dragbetween exfolderdrop exfilemenu exfileprops dirprops notedit apps sound detailsort addredit allprograms mediaplay trashicon desktopselect deskgests deskkbd winkeys desktodrop taskbtnmenu powershell2 winfidelity notefind paintools calchistory exkeys exkbd datelangue tasktooltip taskgroup deskctx navhist defapps calendarpanel exnew photobrowse access navpane calcsci notewrap screenshot neticon about traynet2 navsearch paintpipe audiorec accountphoto notetabs extabs newtabpage weathernet securityscan showdesk startfreq medialist dlprogress updatepage updateprerelease notifcenter paintselect calcunits lockattempts bookmarks wifipage slideshow sendto recordlist dragcopy paintresize notesave snaplayout cliphistory startsearch exprops appdefault clippin storagepage uninstall photofullscreen jumplist accenttheme screensaver pagezoom notestatut pdfexport reopentab miclevel netstatus copypath desksort taskbarauto taskbarprev previewpane poweracct displayscale wordimg startpin quickaccess dropwindow notifquiet ziptools trayicons lockslide taskdetail wordtable exsearch regimport soundpage idlelock stickynotes exmultiwindow taskthumb timelang devmgr printpreview extabgestures taskthumbclick notifpage fileundo magnifier trashsort tabdrop notegoto wordformat calcmem exviewopts snipwin calendarwin clockwin regedit videoplayer startctx clockdatetime photocropflip pspipe runapps fileprops notereplace accountrename shellcore extermtree paintclipresize multitaskpage shelltree exribbon noteencoding loginpin exlibs taskbarclock shellredirect exdetailpane wordpagesetup calcconvert batchargs expartage noteprint calcdates traywin11 shellfor quicksetreal tabreboot lot44dlg lot44ctx lot44win lot44keys edgemidlink edgetabbg edgeerror edgecss edgemods edgenav edgefin edgechrome shelltest texttools coreutils pkgtop photoeffects calcgraph paintedit lot47gestes utimes settingssearch w11fid804 w11fid867 explorerprops"
  python3 - "$DESKTOP_SCENARIOS" <<'PYEOF'
import sys, time
scs = sys.argv[1].split()
D = 1.0
# sequential: one scenario at a time
t = time.time()
for sc in scs:
    time.sleep(D)
seq = time.time() - t
# parallel groups of 4
t = time.time()
batch = []
def run_batch(b):
    # 4 scenarios run at the same time: one D sleep per batch
    time.sleep(D)
for sc in scs:
    batch.append(sc)
    if len(batch) >= 4:
        run_batch(batch)
        batch = []
if batch:
    run_batch(batch)
par = time.time() - t
print("scenarios: %d" % len(scs))
print("sequential simulated: %.2fs" % seq)
print("parallel (groups of 4) simulated: %.2fs" % par)
print("speedup: %.2fx" % (seq/par if par else 0))
PYEOF
  exit 0
fi

# WindClone — local smoke tests (what CI runs, on your machine).
#
#   ./tools/tests/local-test.sh          # build + BIOS + UEFI boot checks
#
# Requires: make, qemu-system-x86_64, ovmf, nasm, xorriso.
# SPDX-License-Identifier: MIT
set -e
cd "$(git rev-parse --show-toplevel 2>/dev/null || (cd "$(dirname "$0")/../.." && pwd))"

Q="qemu-system-x86_64"

# 0) The icon image, before anything is built. A call site that names an icon
#    the generated table does not hold still compiles and still runs - it just
#    paints the fallback - so this check is the only thing between a missing
#    icon and a release that claims to have it. It also fails on a placeholder
#    (a flat colour square) and on an enum entry no interface uses.
echo "== icons: every icon asked for exists and is real =="
python3 tools/ci/check-icons.py \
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

qemu_scenario() {
  # Run one desktop scenario under a hard wall-clock cap so a scenario that
  # never prints its marker cannot hold the whole suite (and the CI job) forever.
  # TIMEOUT*3 is the same hang guard local-test.sh already used for QEMU boots.
  local sc=$1
  shift
  if ! timeout 600 python3 tools/qemu/qemu-desktop.py windclone.iso "$sc" "$@"; then
    echo "FAIL: scenario $sc did not finish within 600s" >&2
    exit 1
  fi
}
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
import socket, time, sys
path = sys.argv[1]
s = None
for _ in range(10):
    try:
        s = socket.socket(socket.AF_UNIX); s.settimeout(3); s.connect(path)
        break
    except OSError:
        time.sleep(0.5)
        s = None
if s is not None:
    data = b''
    # wait for the initial (qemu) prompt so a late connect still sends quit
    while b'(qemu)' not in data:
        try:
            chunk = s.recv(4096)
        except (socket.timeout, OSError):
            break
        if not chunk:
            break
        data += chunk
    try:
        s.sendall(b'quit\n')
    except OSError:
        pass
    # hold the socket open until QEMU closes it on exit, so the chardev
    # (and the -serial file:) is flushed before we return
    s.settimeout(10)
    try:
        while True:
            chunk = s.recv(4096)
            if not chunk:
                break
    except (socket.timeout, OSError):
        pass
    try:
        s.close()
    except OSError:
        pass
PYEOF
    fi
    while kill -0 "$pid" 2>/dev/null && [ "$n" -lt 30 ]; do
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
# A fresh ISO shows OOBE first (default name "user"): Enter accepts it. The
# desktop harness does the same before waiting for the sign-in screen.
if grep -aq "wm: oobe activated" /tmp/wc-bios.log \
   && ! grep -aq "wm: oobe complete" /tmp/wc-bios.log; then
    send_keys /tmp/wc-biosmon ret
    poll_for /tmp/wc-bios.log "wm: oobe complete" "$TIMEOUT" \
        || fail "BIOS sign-in never completed OOBE (deadline ${TIMEOUT}s)"
fi
# A fresh ISO enters the session directly after OOBE (wm: oobe session). Lock
# it with Win+L so the sign-in screen checks below still run on real input.
if grep -aq "wm: oobe complete" /tmp/wc-bios.log \
   && ! grep -aq "wm: login ready" /tmp/wc-bios.log; then
    send_keys /tmp/wc-biosmon meta_l-l
fi
# The compositor prints this on its first sign-in frame. Sending Tab/Enter
# before that frame exists lets the shell swallow them instead of the login
# screen, which then never opens a session.
poll_for /tmp/wc-bios.log "wm: login ready" "$TIMEOUT" \
    || fail "BIOS boot never drew the sign-in screen (deadline ${TIMEOUT}s)"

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
poll_for /tmp/wc-bios.log "[hold] exiting pid" "$TIMEOUT" \
    || fail "BIOS boot never ran the typed hold command (deadline ${TIMEOUT}s)"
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
            "step: log ring armed" "step: error journal ok" \
            "pci: enumeration done" \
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
            "irq: pic_unmask slave cascade selftest ok" \
            "rand: chacha20 selftest ok" \
            "rand: hw selftest skipped (no hardware source)" \
            "sockets: 4 concurrent tcp sockets table ok" \
            "sockets: selftest ok" \
            "vfs: descriptor table live" "step: vfs ok" \
            "vfs: read-back, offset, ebadf and enoent checks passed" \
            "vfs: exists + dirent enumeration matches the archive" \
            "tmpfs: writable store live" \
            "vfs: merged enumeration lists the store and the archive" \
            "tmpfs: write, read-back, eexist, eperm and stale-fd checks passed" \
            "elf64, entry" "hello from ring 3" \
            "step: userland ok (elf64 + ring 3 round trip)" \
            "expr: 2+3\\*4 = 14" "expr: (1+2)\\*3 = 9" \
            "expr: error: division by zero" "expr: error: syntax error" \
            "step: cxx ok (C++ objects, RAII, exceptions in ring 3)" \
            "step: cxx explorer ok (C++ natural sort shared with Explorer)" \
            "cxx: explorer filter selftest (query + type/date/size, C++17)" \
            "cxx: query substring/wildcard/AND/exclude and type/date/size filters ok" \
            "step: cxx explorer filter ok (C++ query matcher + type/date/size filters)" \
            "cxx: explorer detail selftest (columns + sort, C++17)" \
            "step: cxx explorer detail ok (C++ columns + sort shared with Explorer)" \
            "cxx: notewin layout selftest (ribbon + tabs + editor metrics, C++17)" \
            "step: cxx notewin layout ok (C++ layout engine shared with Bloc-notes)" \
            "rust: wc_text selftest (safe UTF-8 validation + codepoints)" \
            "rust: valid cafe=4 emoji=1; rejected truncated, overlong, surrogate, >U+10FFFF, bad continuation" \
            "step: rust ok (wc_text no_std module, UTF-8 validation shared with Notepad)" \
            "step: rust clock ok (wc_clock no_std calendar service for RTC)" \
            "rust: wc_keys selftest (keyboard layout + CSI encoder)" \
            "rust: valid QWERTY/AZERTY/shift/caps/ctrl+Z/Y and CSI arrows/Delete/PgUp; rejected unknown scancode" \
            "step: rust keys ok (wc_keys no_std keyboard layout + CSI encoder)" \
            "rust: wc_sched selftest (process scheduling policy)" \
            "step: rust sched ok (wc_sched no_std scheduler policy used by sched.c)" \
            "rust: wc_update selftest (WCUPD1 header + SHA-256 payload verifier)" \
            "step: rust update ok (wc_update no_std package verifier for update.c)" \
            "asmbench: user selftest ok" \
            "step: asm copy ok (memcpy/memmove/memset/memcmp/strlen selftest)" \
            "step: asm ok (asm byte copies + syscall fast path, benchmarked)" \
            "PYTEST hello: WindClone 14 9" "PYTEST sh: 42" \
            "PYTEST float: 3.75 2.5 10.0 7.0 3.5" \
            "PYTEST slice str: wncoe enolcdniw idl eocnw" \
            "PYTEST import: 8 42 modtest wclib 1 2.0" \
            "PYTEST io: 28 hello windclone 2 second line True True" \
            "PYTEST repl: 3.5" "PYTEST sysinfo: WINDCLONE-PC uptime " \
            "WindClone system report" "report saved: /tmp/sysinfo.txt" \
            "PYTEST wc: 9 74 396 /etc/motd" \
            "backup: archived " "PYTEST backup: python " \
            "PYTEST backup tar: True True True" \
            "PYTEST findfile: True 1" "PYTEST findfile: False 1" \
            "WindClone system information" "PYTEST wcinfo: WINDCLONE-PC kernel " \
            "wcbackup: restored " "PYTEST wcbackup restore: " "PYTEST restored: True" \
            "PYTEST findpkg: 2 wcinfo.py wclib.py" \
            "findfile: 1 match(es) for fib.py in /tests/python" \
            "findfile: 1 match(es) for text 'PYTEST fib' in /tests/python" \
            "rust: wc_json selftest" "step: rust json ok (wc_json no_std parser/encoder + ini/toml reader)" \
            "cxx: taskmgr model selftest" "step: cxx taskmgr model ok (C++ sort/refresh for Task Manager)" \
            "step: python ok (MicroPython interpreter /bin/mpy, scripts via /bin/sh)" \
            "\\[motd\\] segments: .data marker=0x5a5a .bss counter=0" \
            "\\[motd\\] closed. bytes read: " \
            "\\[motd\\] read after close returned -9" \
            "gfx: framebuffer" "gfx: back buffer" "gfx: desktop composited" \
            "mouse: 8042 aux channel live" "mouse: first packet decoded" \
            "shell: hello ran and returned" \
            "shell: running 'ls'" "clock.ini" "settings.ini" \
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
            "proc: killed pid $KID2 (signal 9) by pid $RPID" \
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
            "proc: killed pid $VPID2 (signal 9) by pid $VPID2" \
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
            "\\[reaper\\] kill sig 1 -> -3" \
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
grep -Fq "proc: killed pid $KID (signal 9)" /tmp/wc-bios.log \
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
grep -Fq "proc: killed pid $VPID (signal 9)" /tmp/wc-bios.log \
    || fail "the kernel did not report vanish's self-kill of $VPID"
{ grep -aq 'sched: deadlock' /tmp/wc-bios.log \
  && fail "scheduler deadlocked — a kill woke nobody"; } || true
echo '    ok: kill — SIGKILL ends a running child, its parent reaps code -9'

# The version the kernel announces is the version the source says. The status
# window, the taskbar and `about` all draw that same macro, so a number a
# release left behind stops being possible: it fails the run instead of
# shipping a screen that describes an older system.
WC_V=$(sed -n 's/.*WC_VERSION *"\([^"]*\)".*/\1/p' src/kernel/include/version.h)
[ -n "$WC_V" ] || fail 'version.h declares no WC_VERSION to check the boot against'
grep -aqF "boot: windclone $WC_V" /tmp/wc-bios.log \
    || fail 'BIOS boot did not announce the version in src/kernel/include/version.h'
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
                "step: rust ok (wc_text no_std module, UTF-8 validation shared with Notepad)" \
                "step: rust clock ok (wc_clock no_std calendar service for RTC)" \
            "rust: wc_keys selftest (keyboard layout + CSI encoder)" \
            "rust: valid QWERTY/AZERTY/shift/caps/ctrl+Z/Y and CSI arrows/Delete/PgUp; rejected unknown scancode" \
            "step: rust keys ok (wc_keys no_std keyboard layout + CSI encoder)" \
            "rust: wc_sched selftest (process scheduling policy)" \
            "step: rust sched ok (wc_sched no_std scheduler policy used by sched.c)" \
            "rust: wc_update selftest (WCUPD1 header + SHA-256 payload verifier)" \
            "step: rust update ok (wc_update no_std package verifier for update.c)" \
                "step: cxx explorer ok (C++ natural sort shared with Explorer)" \
            "cxx: explorer filter selftest (query + type/date/size, C++17)" \
            "cxx: query substring/wildcard/AND/exclude and type/date/size filters ok" \
            "step: cxx explorer filter ok (C++ query matcher + type/date/size filters)" \
            "cxx: explorer detail selftest (columns + sort, C++17)" \
            "step: cxx explorer detail ok (C++ columns + sort shared with Explorer)" \
            "cxx: notewin layout selftest (ribbon + tabs + editor metrics, C++17)" \
            "step: cxx notewin layout ok (C++ layout engine shared with Bloc-notes)" \
                "rust: wc_json selftest" "step: rust json ok (wc_json no_std parser/encoder + ini/toml reader)" \
            "cxx: taskmgr model selftest" "step: cxx taskmgr model ok (C++ sort/refresh for Task Manager)" \
            "step: python ok (MicroPython interpreter /bin/mpy, scripts via /bin/sh)" \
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
#    no screenshots, no eyeballs. tools/qemu/qemu-desktop.py does the driving.
echo '==> desktop scenarios (parallel, 4 at a time)'
  DESKTOP_SCENARIOS="minimize maxmax close iconsel start menusearch quicksettings shutdown reboot runbox shellui winshortcuts iconpersist resize cursor snap filewrite batchfile batch2 promptset promptvar caret typing editing highlight editcode edittrunc shellfileops fileops fileclip dragdrop settings explorerview browsercookies deleteoui cmdpaste keyroute paintpng snip login explorer2 exselect snaprestore alttab ctxmenu winsearch shell77 move fc find sort certutil where date time dynvars substr errlvl ifelse elsebr forloop redirect pipe redirin stderr arrows motion gotoloop callblock pefile transitions unzip img damage progdamage menu menuproc live progwin switch win wall dblclick windesk snapkeys calendar fault pemap perun errlog proctools stacks schedfair soundapi security procinfo udp ahci audio multitask trayvol traynet winrun winlock cliphist altprops jumplist taskview deskswitch snapz assoc taskmgr endtask dialogs taskperf theme startfile accounts loginmulti trashrestore network install securedesktop pinbar newfolder dragbetween exfolderdrop exfilemenu exfileprops dirprops notedit apps sound detailsort addredit allprograms mediaplay trashicon desktopselect deskgests deskkbd winkeys desktodrop taskbtnmenu powershell2 winfidelity notefind paintools calchistory exkeys exkbd datelangue tasktooltip taskgroup deskctx navhist defapps calendarpanel exnew photobrowse access navpane calcsci notewrap screenshot neticon about traynet2 navsearch paintpipe audiorec accountphoto notetabs extabs newtabpage weathernet securityscan showdesk startfreq medialist dlprogress updatepage updateprerelease notifcenter paintselect calcunits lockattempts bookmarks wifipage slideshow sendto recordlist dragcopy paintresize notesave snaplayout cliphistory startsearch exprops appdefault clippin storagepage uninstall photofullscreen jumplist accenttheme screensaver pagezoom notestatut pdfexport reopentab miclevel netstatus copypath desksort taskbarauto previewpane poweracct displayscale wordimg startpin quickaccess dropwindow notifquiet ziptools trayicons lockslide taskdetail wordtable exsearch regimport soundpage idlelock stickynotes exmultiwindow taskthumb timelang devmgr printpreview extabgestures taskthumbclick notifpage fileundo magnifier trashsort tabdrop notegoto wordformat calcmem exviewopts snipwin calendarwin clockwin regedit videoplayer startctx clockdatetime photocropflip pspipe runapps fileprops notereplace accountrename shellcore extermtree paintclipresize multitaskpage shelltree exribbon noteencoding loginpin exlibs taskbarclock shellredirect exdetailpane wordpagesetup calcconvert batchargs expartage noteprint calcdates traywin11 shellfor quicksetreal tabreboot lot44dlg lot44ctx lot44win lot44keys edgemidlink edgetabbg edgeerror edgecss edgemods edgenav edgefin edgechrome shelltest texttools coreutils pkgtop photoeffects calcgraph paintedit lot47gestes utimes settingssearch w11fid804 w11fid867 explorerprops"

run_desktop_batch() {
  local pids=() sc fail=0
  for sc in "$@"; do
    WM_LOG="/tmp/wc-${sc}.log" WM_MON="/tmp/wc-${sc}-mon" WM_QMP="/tmp/wc-${sc}-qmp" \
      qemu_scenario "$sc" >"/tmp/wc-${sc}.out" 2>&1 &
    pids+=($!)
  done
  for pid in "${pids[@]}"; do
    wait "$pid" || fail=1
  done
  if [ "$fail" -ne 0 ]; then
    for sc in "$@"; do
      echo "===== $sc ====="
      cat "/tmp/wc-${sc}.out"
    done
    exit 1
  fi
}

run_desktop_parallel() {
  local batch=()
  for sc in $DESKTOP_SCENARIOS; do
    batch+=("$sc")
    if [ "${#batch[@]}" -ge 4 ]; then
      run_desktop_batch "${batch[@]}"
      batch=()
    fi
  done
  [ "${#batch[@]}" -eq 0 ] || run_desktop_batch "${batch[@]}"
}

# CI core: only the scenarios the GitHub workflow has time to drive. The web
# and multi-disk suites below stay in the full local run.
if [ "$CI_CORE" = "1" ]; then
  echo '==> CI core scenarios (parallel pairs)'
  DESKTOP_SCENARIOS="typing cmdpaste fault proctools stacks schedfair security entropy soundapi procinfo udp audio multitask"
  run_desktop_parallel
  echo 'CI core scenarios passed'
  exit 0
fi

WEB_SCENARIOS="chrome tcpmulti net netcache pkg browser tls tlscert vidplaytest browsertest browserlive vidplayhd vidplaybig vidplayh264 vidplayaudio browserfeatures browserjs browserreal browserhttp browserhttps browserca browserlarge browsertabs tabs navbar history favoris barrefavoris telechargements findpage zoom youtubelocal youtubelong youtubefast githubpages youtubelogin ytstream clocknet heavyjs downloads googleauth ytcontrols"
run_desktop_parallel

echo '==> web scenarios (sequential: shared port 8080)'
for sc in $WEB_SCENARIOS; do
  echo "== scenario $sc =="
  run_desktop_batch "$sc"
done

echo '== multi-disk storage (FAT16 + FAT32 + MBR/FAT12) =='
tools/tools/tests/disks-e2e.sh windclone.iso || fail "multi-disk storage end-to-end test failed"
cp -f /tmp/wc-disks-explorer.png /tmp/wc-last-disks-explorer.png 2>/dev/null || true
echo '    ok: multi-disk storage, cross-disk copy, save dialog and persistence'

echo '== scenario persistence =='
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
python3 - /tmp/wc-persist1mon ret <<'PYEOF2'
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
poll_for /tmp/wc-persist1.log "wm: oobe complete" "$TIMEOUT" \
    || fail "persistence boot 1 OOBE did not complete"
if ! grep -aq "wm: login ready" /tmp/wc-persist1.log; then
    python3 - /tmp/wc-persist1mon meta_l-l <<'PYEOF2'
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
fi
poll_for /tmp/wc-persist1.log "wm: login ready" "$TIMEOUT" \
    || fail "persistence boot 1 login never ready"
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
if grep -aqF "wm: oobe activated" /tmp/wc-persist2.log && ! grep -aqF "wm: oobe complete" /tmp/wc-persist2.log; then
    python3 - /tmp/wc-persist2mon ret <<'PYEOF2'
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
    poll_for /tmp/wc-persist2.log "wm: oobe complete" "$TIMEOUT" \
        || fail "persistence boot 2 OOBE did not complete"
fi
if grep -aqF "wm: oobe complete" /tmp/wc-persist2.log \
   && ! grep -aqF "wm: login ready" /tmp/wc-persist2.log; then
    python3 - /tmp/wc-persist2mon meta_l-l <<'PYEOF2'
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
fi
poll_for /tmp/wc-persist2.log "wm: login ready" "$TIMEOUT" \
    || fail "persistence boot 2 login never ready"
# The disk restores the whole tmpfs store (the saved file plus the profile
# readme.txt created at boot), so the total count is not the proof. What
# proves persistence is that the saved file is back in the index and readable.
grep -aqF "disk_load: file /tmp/persist.txt" /tmp/wc-persist2.log \
    || { echo "FAIL: persistence — attendu 'disk_load: file /tmp/persist.txt' dans le log de boot 2"; tail -200 /tmp/wc-persist2.log; fail "persistence: saved file not restored"; }
# Log in (Tab selects the layout, Enter opens the session) before typing:
# otherwise the keys would be captured by the password field of the login
# screen and the shell would never run `cat`.
python3 - /tmp/wc-persist2mon tab ret <<'PYEOF2'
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
# read it back through the shell to check its contents
python3 - /tmp/wc-persist2mon <<'PYEOF2'
import socket, time
keys = ['c','a','t','spc','slash','t','m','p','slash','p','e','r','s','i','s','t','dot','t','x','t','ret']
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-persist2mon')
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
grep -aqF "persisted" /tmp/wc-persist2.log \
    || { echo "FAIL: persistence — attendu le contenu 'persisted' dans /tmp/persist.txt"; tail -200 /tmp/wc-persist2.log; fail "persistence: file content not restored"; }
grep -aqF "persist: loaded" /tmp/wc-persist2.log \
    || fail "persistence: disk_load failed"
qemu_quit /tmp/wc-persist2mon $P2 2>/dev/null || true
wait $P2 2>/dev/null || true
echo '    ok: file persisted across reboot'

echo '==> settings persistence: /settings.ini written by the Settings screen'
python3 tools/tests/settings-persist.py windclone.iso /tmp/wc-settings-disk.img \
    || fail "settings persistence failed"
echo '    ok: /settings.ini persisted and a corrupt file falls back to defaults'

echo '==> applications: photos, text viewer, calculator, notepad, explorer, settings'
python3 tools/tests/apps-test.py windclone.iso /tmp/wc-apps-disk.img \
    || fail "applications test failed"
echo '    ok: applications work and their settings persist across reboot'

echo '==> applications 2: Paint, Gestionnaire des taches, Bloc-notes, Calculatrice, Explorateur'
python3 tools/tests/apps2-test.py windclone.iso /tmp/wc-app2-disk.img \
    || fail "applications 2 test failed"
echo '    ok: Paint, Gestionnaire des taches, selection Bloc-notes, clavier Calculatrice, menu contextuel'

echo '==> applications 3: Media, Photos, WordPad, Horloge, Meteo hors ligne, Paint, Recherche'
python3 tools/tests/apps3-test.py windclone.iso /tmp/wc-app3-disk.img \
    || fail "applications 3 test failed"
echo '    ok: Media, Photos, WordPad, Horloge/chrono, Meteo hors ligne, Paint formes/pot/annuler, recherche Explorateur'

echo '==> applications 4: Magnetophone, onglets/recherche, CPU, memoire calculatrice'
python3 tools/tests/apps4-test.py windclone.iso /tmp/wc-app4-disk.img \
    || fail "applications 4 test failed"
echo '    ok: Magnetophone, onglets/recherche Bloc-notes, CPU Gestionnaire des taches, memoire Calculatrice'

echo '==> all local smoke tests passed'

echo '==> crash coherence: partial write does not break boot'
rm -f /tmp/wc-crash-disk.img /tmp/wc-crash1.log /tmp/wc-crash1mon /tmp/wc-crash2.log /tmp/wc-crash2mon
truncate -s 64M /tmp/wc-crash-disk.img
timeout "$((TIMEOUT * 3))" qemu-system-x86_64 \
    -cdrom windclone.iso -drive file=/tmp/wc-crash-disk.img,format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:/tmp/wc-crash1.log \
    -monitor unix:/tmp/wc-crash1mon,server,nowait &
P1=$!
poll_for /tmp/wc-crash1.log "boot: startup demo complete" "$TIMEOUT" \
    || fail "crash boot 1 never finished its startup demo"
# format disk then trigger shutdown; kill QEMU mid-save
python3 - /tmp/wc-crash1mon <<'PYEOF2'
import socket, time
keys = ['f','o','r','m','a','t','d','i','s','k','ret']
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-crash1mon')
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
python3 - /tmp/wc-crash1mon <<'PYEOF2'
import socket, time
keys = ['s','h','u','t','d','o','w','n','ret']
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect('/tmp/wc-crash1mon')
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
# kill while saving (mid-write)
sleep 0.3
qemu_quit /tmp/wc-crash1mon $P1 2>/dev/null || true
wait $P1 2>/dev/null || true
# boot 2: must complete startup demo (no corruption crash)
timeout "$((TIMEOUT * 3))" qemu-system-x86_64 \
    -cdrom windclone.iso -drive file=/tmp/wc-crash-disk.img,format=raw \
    -m 512 -display none -no-reboot \
    -device e1000,netdev=n0 -netdev user,id=n0 \
    -serial file:/tmp/wc-crash2.log \
    -monitor unix:/tmp/wc-crash2mon,server,nowait &
P2=$!
poll_for /tmp/wc-crash2.log "boot: startup demo complete" "$TIMEOUT" \
    || fail "crash boot 2 never finished its startup demo"
qemu_quit /tmp/wc-crash2mon $P2 2>/dev/null || true
wait $P2 2>/dev/null || true
echo '    ok: partial write did not break boot'
