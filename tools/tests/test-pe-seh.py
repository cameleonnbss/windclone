#!/usr/bin/env python3
"""WindClone SEH QEMU scenario (v0.1.692, issue #110).

Boots the live ISO, opens the terminal and runs the two SEH examples built by
`make test-pe-seh`:

  * /apps/HelloSeh.exe — vectored handler (AddVectoredExceptionHandler) fixes a
    divide error through CONTEXT, __try/__except scope tables catch a divide by
    zero and a write at 0x10, SetUnhandledExceptionFilter fixes another divide
    error, RemoveVectoredExceptionHandler removes the handler;
  * /apps/HelloSehCrash.exe — the unhandled filter declines: the program ends
    cleanly with `pe: exception unhandled`, then perun runs HelloConsole.exe
    again (exit=7), proving the machine is alive.
  * /apps/HelloUnwind.exe (v0.1.702) — __try/__finally on the normal path and
    during an exception, RtlUnwind (2 frames) and RtlUnwindEx (3 frames)
    walking the stack and calling each __finally, CONTINUE_EXECUTION from a
    filter resuming at the faulting instruction.
  * /apps/HelloPropagate.exe (v0.1.709) — a fault in a function without
    __except climbs to its caller frames via .pdata/.xdata, CONTINUE_SEARCH is
    propagated, the traversed __finally blocks run in order, and the caller's
    __except filter receives the fault context and runs its handler.
  * /apps/HelloUnwind.exe (v0.1.716) — additionally: RtlUnwindEx called FROM
    the filter itself unwinds the intermediate frames (their __finally run
    once), hands the staged CONTEXT back to the filter, the filter replaces
    RDX and resumes with EXCEPTION_CONTINUE_EXECUTION at the landing pad.
  * /apps/HelloInput.exe (v0.1.709) — DirectInput8Create, CreateDevice for the
    system keyboard and mouse, GetDeviceState, GetDeviceData, timeGetTime and
    GetTickCount64, driven by QEMU key/mouse/button/wheel events.
  * /apps/HelloPad.exe (v0.1.732) — EnumDevices with a real callback for the
    "Gamepad" device, CreateDevice(GUID_Joystick), GetCapabilities (6 axes,
    12 buttons, 1 POV), GetDeviceState (DIJOYSTATE axes, buttons and the
    D-pad hat) driven by real USB HID input reports from a virtual USB
    gamepad (QEMU usb-redir + the kernel's UHCI/HID driver, served by
    tools/tests/usb_gamepad.py); the pad is then unplugged (server drops the
    usbredir connection, QEMU reconnects with reconnect=1), the game sees
    DIERR_INPUTLOST and the kernel re-enumerates the pad on replug.
  * /apps/DoomWad.exe (v0.1.732, monsters/doors/sounds/flats 0.1.733,
    chase/death/ammo/sector-height doors 0.1.740) — loads
    /games/freedoom1.wad, builds E1M1 with real 64x64 wall textures from
    TEXTURE1/PNAMES/patches and textured floors/ceilings from the F_START..
    F_END flats, and raycasts it into a GDI window with a GDI HUD
    HEALTH/AMMO/SCORE/HI.  18 imps throw fireballs (health drops by 10 per
    hit), the left click hitscans (3 shots kill an imp, +100 score), SPACE
    opens the nearby door, WAD DS* lumps are played through winmm PlaySoundA
    on the SB16 (QEMU -device sb16) where two sounds overlap in a 2-voice
    software mix (audio: pcm mix voices=2), the high score is saved to
    D:/scores.ini; W/S/A/D and LEFT/RIGHT arrow keys plus the mouse come from
    DirectInput8, F12 quits.  0.1.740: imps that see the player walk toward
    them (~70 u/s, stop at walls), block the player at contact and leave a
    corpse when killed; the player can die for real (YOU DIED death screen,
    then the scene restarts in place with health 100 and ammo 50); limited
    ammo (start 50, max 200) with 3 ammo clips to walk over (+10 each);
    doors are a leaf sliding up with the room visible under it (the player
    passes under once h >= 56, the door closes again after ~4 s).  0.1.779:
    medikit/stimpack/armor pickups with HUD counters (HEALTH ARMOR AMMO
    SHELLS SCORE HI + weapon), armor absorbs 1/3 of the damage, the shotgun
    (THINGS 2001) is a second weapon with its own shells (7 pellets per
    blast) switched both ways with keys 1/2, and the real E1M1 exit switch
    (linedef 407, special 11) loads E1M2 from the WAD (pe-doom: exit E1M1 ->
    E1M2, level E1M2 ...) keeping the player's health/armor/ammo/score.
    0.1.801 (lot 10): three monster kinds in E1M2/E1M3 and normal play:
    imps (fireball, dmg 10), soldiers (one bullet, dmg 4) and sergeants
    (3-pellet spread, dmg 3), each with its own sprite and HUD kill log;
    `--test-imps` keeps E1M1 imp-only for the old [7]/[7b]/[10c] runs;
    the E1M2 exit switch (linedef 737, special 11) loads E1M3.
  * /apps/Setup.exe (v0.1.779, tests/pe/setup.c) — a Windows-style GUI
    installer: copies /apps/Tetris.exe to /Program Files/tetris.exe (the
    Program Files alias of /bin), writes the uninstall entry
    `tetris 1.0 bin/tetris.exe` into /var/lib/winget/installed.db, clears
    any /uninstalled.ini mark and creates the desktop shortcut
    /Bureau/Tetris.lnk; the app then shows in `winget list`, in Settings >
    Applications and in the Start menu, `winget uninstall tetris` really
    removes it, and a reinstall survives the reboot (store saved to disk).
  * /apps/Tetris.exe (v0.1.732, disk scores + resume 0.1.733) — playable
    10x20 Tetris in a GDI window driven by the arrow keys and Space through
    DirectInput8; best score in D:/scores.ini (key tetris, HUD BEST), the
    exact position is saved to D:/tetris.sav on F12 and resumed at the next
    launch (HUD, piece, board, score, lines).
  * /apps/Solitaire.exe (v0.1.732, disk score 0.1.733, save/resume 0.1.740) —
    Klondike solitaire: mouse clicks and keyboard both move cards, the best
    score is written to D:/scores.ini (key solitaire) as soon as it is beaten
    and reloaded on the next launch; the game in progress is saved to
    D:/solitaire.sav (magic WCS1: stock, waste, foundations, tableau, score,
    moves) after every move and on F12, and resumed exactly at the next
    launch (pe-sol: resume ...) instead of dealing a new game (N deals).
    0.1.779: key U undoes the last move (snapshot stack in RAM, 64 levels):
    the card goes back to its exact place, score and moves are restored, the
    save file is rewritten (`pe-sol: undo score=... moves=... stock=...
    waste=...`, `pe-sol: undo none` when empty or after a resume).
  * [7] Doom: textured flats, sound, an imp chases the player to contact and
    blocks W (blocked imp), the imp kills the player (dead, death screen,
    capture pe-doom-03), the scene restarts with health 100/ammo 50, the
    chasing imp is killed from range (corpse, +100 score, capture
    pe-doom-05), then the door: shot + SPACE overlap DSPISTOL/DSDOROPN
    (audio: pcm mix voices=2), capture pe-doom-04 of the rising leaf, the
    player passes under it, the door closes after ~4 s (door closing, door
    closed); SPACE at the spawn (no door in range) logs door none.  [7b]
    lot 9, second fresh run (medikit 32,480 picked up in [7] after the first
    hurt, and (464,1232) on the way): corridor imp killed from range, main
    door, shotgun picked up past it (816,624), keys 2/1/2 switch
    shotgun/pistol/shotgun, door 48: green armor (516,712) gives armor 100,
    shell box (472,712) +20 shells, one shotgun blast into the wall (shells
    20 -> 19), the imps that follow into the room and block the door are
    killed with the shotgun (score 100 -> 200 or 300), doors 34 and 64, armor
    bonus (32,1440), exit switch line 407: exit E1M1 -> E1M2, E1M2 loaded
    (42 imps, 26 soldiers, 28 sergeants), capture pe-doom-08.png; lot 10:
    soldiers and sergeants fire (dmg 4 / dmg 3), imps present, capture
    pe-doom-09.png, three E1M2 doors opened with SPACE, exit switch line 737:
    exit E1M2 -> E1M3 (54 imps, 38 soldiers, 49 sergeants), capture
    pe-doom-10.png, F12 (score saved when it beats the high score).  [7c]
    Setup.exe: install, winget list, ls /Bureau,
    Settings > Applications (`settings: app tetris.exe`), captures
    pe-setup-01/02.png, winget uninstall tetris (list empty), reinstall.
  * [10] second boot on the same FAT16 disk image: the scores.ini written and
    the tetris.sav / solitaire.sav saved during the first boot (Doom high score,
    Tetris resumed position, Solitaire resumed game and best 8) are read back
    after a full VM reboot; Doom's ammo clip pickup is exercised in this
    second boot: corridor imp killed (3 shots, ammo 50 -> 47), door opened
    with SPACE, sprint to the clip (608,992) in the guarded room beyond
    (+10 -> ammo 57, capture pe-doom-07), F12; a host-side check
    confirms the bytes (solitaire=8, tetris=, doom=<high score>, WCT1, WCS1) are in
    the image.
  * [11] lot 10 (v0.1.801), after the Solitaire runs: Lot10Child.exe
    (cmdline, exit 3); Lot10Parent.exe (CreateProcessA bare name from the exe
    directory, WaitForSingleObject, GetExitCodeProcess 7/9/11, missing program
    FALSE + error 2, detached child STILL_ACTIVE 259 run by the idle loop);
    Lot10DllProbe.exe copied to /tmp next to Lot10Side.dll (LoadLibraryA by
    name, export by ordinal 7, NONAME export error 127, missing DLL error
    126, FreeLibrary, LoadLibraryW, /apps fallback); Lot10MapProbe.exe
    (CreateFileMappingA, MapViewOfFile write, 8192 bytes flushed to disk on
    unmap, read-only view, CloseHandle on the mapping); `start
    /apps/Lot10Child.exe` queued by the shell and run by the idle loop.

Both boots attach a fresh 16 MiB FAT16 superfloppy (mounted D: by the kernel)
and a Sound Blaster 16 (-device sb16); the BIOS boots the CD first
(-boot order=d) because the FAT16 image carries a 0x55AA boot signature.
The same script runs on the GitHub runners in the `jeux` job of
.github/workflows/build.yml (artifact `jeux-captures`).

The real QEMU screenshots go to captures/pe-seh-01.png,
captures/pe-unwind-01.png, captures/pe-prop-01.png, captures/pe-input-01.png,
captures/pe-pad-01.png, pe-doom-01.png (start corridor, imp ahead, textured
flats), pe-doom-02.png (imp chasing at contact), pe-doom-03.png (YOU DIED
death screen), pe-doom-04.png (door leaf half raised, room visible under it),
pe-doom-05.png (corpse, SCORE 100 HI 100), pe-doom-06.png (second boot, HUD
HI 200), pe-doom-07.png (second boot, ammo clip picked up, AMMO 57),
pe-doom-08.png (E1M2 after the exit switch, DOOM - E1M2 title), pe-doom-09.png
(E1M2 fight: soldiers and sergeants shooting), pe-doom-10.png (E1M3 start),
captures/pe-tetris-01.png, pe-tetris-02.png (resumed after reboot),
captures/pe-sol-01.png, pe-sol-02.png (resumed game in the same boot),
pe-sol-04.png (resumed after reboot, BEST 8), pe-setup-01.png (Setup window
and winget list) and pe-setup-02.png (Settings > Applications, tetris.exe).

Usage: python3 tools/tests/test-pe-seh.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import math
import os
import re
import struct
import subprocess
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as h  # noqa: E402
from usb_gamepad import GamepadServer  # noqa: E402

ROOT = h.ROOT
ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = "/tmp/wc-pe-seh.log"
MON = "/tmp/wc-pe-seh-mon"
QMP = "/tmp/wc-pe-seh-qmp"
PAD = "/tmp/wc-usbpad.sock"
DISK = "/tmp/wc-pe-seh-disk.img"
INT_LOG = "/tmp/wc-pe-seh-int.log"
# WindClone data disk (MBR, one partition type 0x99 = persistent store of the
# RAM root: /var/lib/winget/installed.db, desktop state, ...). Attached to BOTH
# boots so the second boot proves the store survives a reboot.
DATA_DISK = "/tmp/wc-pe-seh-data.img"


def make_wc_data_disk(path, sectors=40960, part_start=2048):
    """20 MiB raw disk: MBR with one type 0x99 partition, zero-filled."""
    img = bytearray(sectors * 512)
    mbr = img
    p = 446
    mbr[p + 4] = 0x99                       # partition type: WindClone data
    mbr[p + 8:p + 12] = part_start.to_bytes(4, "little")
    mbr[p + 12:p + 16] = (sectors - part_start).to_bytes(4, "little")
    mbr[510:512] = b"\x55\xAA"
    with open(path, "wb") as fh:
        fh.write(img)
WALK = {"step": 85.0, "dt": 0.5}   # per 5-frame position log (units, seconds)
LOG2 = "/tmp/wc-pe-seh2.log"
MON2 = "/tmp/wc-pe-seh2-mon"
QMP2 = "/tmp/wc-pe-seh2-qmp"
PAD2 = "/tmp/wc-usbpad2.sock"
SAVED = {}


def log_text():
    try:
        with open(LOG, "r", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pat, start=0, timeout=30.0):
    rx = re.compile(pat)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(log_text(), start)
        if m:
            return m
        time.sleep(0.1)
    tail = log_text()[-1200:]
    trace = os.path.join(ROOT, "captures", "test-pe-seh-failure.log")
    try:
        os.makedirs(os.path.dirname(trace), exist_ok=True)
        with open(trace, "w", encoding="utf-8") as fh:
            fh.write("test-pe-seh failure %s\nwaiting for: %r\n\n"
                     % (time.strftime("%Y-%m-%dT%H:%M:%S"), pat))
            fh.write(log_text())
    except OSError:
        pass
    raise SystemExit("test-pe-seh: timed out waiting for %r\n--- serial tail ---\n%s\n--- trace ---\n%s"
                     % (pat, tail, trace))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def _doom_pos_count():
    """Number of position lines logged so far (one per 5 game frames)."""
    return len(re.findall(r"pe-doom: pos x=-?\d+ y=-?\d+ angle=-?\d+ frame=\d+",
                          log_text()))


def click_left_until(mon, pat, start=0, timeout=20.0, hold=2.5, what=None,
                     tries=3, settle=0.15):
    """Hold the left button until the guest logs `pat`, then release.

    DirectInput only sees the button state when the game polls once per
    frame. On a slow TCG host a short press+release can fall entirely between
    two frames, so the click is lost. Holding until the guest log answers
    (and retrying if needed) makes single shots reliable. Worse, the pistol
    and the shotgun are edge-triggered (`fire && !g_fire_down` in
    tests/pe/doomwad.c): if the button is released and pressed again before the
    next guest poll, g_fire_down never returns to 0 and the second shot is
    silently swallowed. After every release wait for a fresh `pe-doom: pos`
    line, which proves at least one frame polled the button up, before the
    next click or retry."""
    rx = re.compile(pat)
    for _ in range(tries):
        seq0 = _doom_pos_count()
        mon.qmp.button("left", True)
        found = None
        found_seq = seq0
        deadline = time.time() + max(0.8, min(timeout, max(hold, 3.5)))
        try:
            while time.time() < deadline:
                m = rx.search(log_text(), start)
                if m:
                    found = m
                    found_seq = _doom_pos_count()
                    break
                time.sleep(0.04)
        finally:
            mon.qmp.button("left", False)
        if found:
            deadline = time.time() + 8.0
            while time.time() < deadline and _doom_pos_count() <= found_seq:
                time.sleep(0.04)
            print("  ok  %s" % (what or pat))
            if settle > 0:
                time.sleep(settle)
            return found
        deadline = time.time() + 4.0
        while time.time() < deadline and _doom_pos_count() <= seq0:
            time.sleep(0.04)
        time.sleep(0.35)
    raise SystemExit("test-pe-seh: timed out waiting for %r (left button held, "
                     "%d tries); serial log kept in captures/test-pe-seh-failure.log"
                     % (pat, tries))


def shot_crop_png(mon, path, cx, cy, cw, ch):
    """QEMU screendump cropped to the interesting area, as a small PNG."""
    tmp = "/tmp/wc-pe-seh.ppm"
    mon.shot(tmp)
    with open(tmp, "rb") as fh:
        data = fh.read()
    try:
        os.remove(tmp)
    except OSError:
        pass
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while data[pos:pos + 1] in b" \t\r\n":
            pos += 1
        if data[pos:pos + 1] == b"#":
            while data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while data[pos:pos + 1] not in b" \t\r\n":
            pos += 1
        tokens.append(data[start:pos])
    fw, fh_ = int(tokens[1]), int(tokens[2])
    pos += 1
    raw = data[pos:pos + fw * fh_ * 3]
    x0, y0 = max(0, cx), max(0, cy)
    x1, y1 = min(fw, cx + cw), min(fh_, cy + ch)
    w, h = x1 - x0, y1 - y0
    stride = w * 3
    rows = [raw[((y0 + y) * fw + x0) * 3:((y0 + y) * fw + x1) * 3] for y in range(h)]
    buckets = {}
    for r in rows:
        for x in range(0, stride, 3):
            k = (r[x] >> 3, r[x + 1] >> 3, r[x + 2] >> 3)
            buckets[k] = buckets.get(k, 0) + 1
    top = sorted(buckets, key=lambda k: -buckets[k])[:256]
    pal = bytes(v for k in top for v in ((k[0] << 3) | 4, (k[1] << 3) | 4, (k[2] << 3) | 4))
    index = {k: i for i, k in enumerate(top)}

    def nearest(k):
        best, bd = 0, 1 << 30
        for j, t in enumerate(top):
            d = (t[0] - k[0]) ** 2 + (t[1] - k[1]) ** 2 + (t[2] - k[2]) ** 2
            if d < bd:
                bd, best = d, j
        return best

    cache = {}
    out = bytearray()
    for r in rows:
        out.append(0)
        for x in range(0, stride, 3):
            k = (r[x] >> 3, r[x + 1] >> 3, r[x + 2] >> 3)
            v = cache.get(k)
            if v is None:
                v = cache[k] = index.get(k, nearest(k))
            out.append(v)

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload +
                struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff))

    with open(path, "wb") as fh:
        fh.write(b"\x89PNG\r\n\x1a\n")
        fh.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 3, 0, 0, 0)))
        fh.write(chunk(b"PLTE", pal))
        fh.write(chunk(b"IDAT", zlib.compress(bytes(out), 9)))
        fh.write(chunk(b"IEND", b""))



def run_second_boot(iso, disk):
    """Second VM boot on the SAME disk image: the scores and the Tetris save
    written during the first boot must be read back from D:/scores.ini and
    D:/tetris.sav after the reboot."""
    global LOG, MON, QMP, PAD
    LOG, MON, QMP, PAD = LOG2, MON2, QMP2, PAD2
    for f in (LOG, MON, QMP, PAD):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    print("[10] second boot on the same disk (D:/scores.ini + D:/tetris.sav)")
    pad_srv = GamepadServer(PAD, log=lambda s: print("  " + s)).start()
    qd = h.load_qd()
    args = ["qemu-system-x86_64", "-m", "512", "-display", "none",
            "-accel", "tcg,thread=multi",
            "-d", "int,cpu_reset", "-D", INT_LOG,
            "-rtc", "base=2026-08-21T06:12:00,clock=vm",
            "-boot", "order=d",
            "-cdrom", iso,
            "-drive", "file=%s,format=raw,if=ide,index=0" % disk,
            "-drive", "file=%s,format=raw,if=ide,index=1" % DATA_DISK,
            "-device", "sb16",
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
            "-device", "piix3-usb-uhci",
            "-chardev", "socket,id=usbpad,path=%s,reconnect=1" % PAD,
            "-device", "usb-redir,chardev=usbpad,id=pad",
            "-serial", "file:%s" % LOG,
            "-monitor", "unix:%s,server,nowait" % MON,
            "-qmp", "unix:%s,server,nowait" % QMP]
    qd_data = os.environ.get("QEMU_DATA_DIR", "")
    if qd_data:
        args[1:1] = ["-L", qd_data]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 10.0
        while time.time() < deadline and not os.path.exists(MON):
            time.sleep(0.05)
        mon = qd.Monitor(MON, LOG)
        mon.qmp = qd.Qmp(QMP)
        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=180.0,
                    what="desktop up on the second boot")
        W, H = int(m.group(1)), int(m.group(2))
        require(r'vol: D: FAT16 "BOOTFAST" 16777216 bytes, free \d+ bytes, ata=0',
                timeout=5.0,
                what="the FAT16 disk is still mounted as D: after the reboot")
        require(r"disk: present, sectors=40960 on ata 1",
                timeout=5.0,
                what="the WindClone data disk (0x99 partition) is attached on the second boot")
        require(r"disk: data partition start=2048 sectors=38912 type=0x99",
                timeout=5.0,
                what="the data partition 0x99 is mounted as the persistent store")
        require(r"persist: loading \d+ files",
                timeout=5.0,
                what="the persistent store was read back at boot")
        if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
            mon.key("ret")
            require(r"wm: oobe complete", timeout=60.0, what="OOBE skipped")
        if "wm: login ready" in log_text():
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            for _ in range(4):
                mon.click(lx + 455, ly + 175)
                time.sleep(0.4)
                if "wm: login layout qwerty" in log_text():
                    break
            mon.key("ret")
            require(r"wm: login session", timeout=60.0, what="desktop session")
        require(r"boot: startup demo complete", timeout=90.0, what="boot complete")
        require(r"usb: ready gamepads=1", timeout=30.0,
                what="USB HID gamepad enumerated")
        time.sleep(0.8)
        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)

        def flush():
            time.sleep(0.4)
            mon.qmp.key_event("ret", True)
            time.sleep(0.1)
            mon.qmp.key_event("ret", False)
            time.sleep(0.6)

        # (a) Solitaire: best score 8 read back from D:/scores.ini.
        print("[10a] Solitaire: best score reloaded from D:/scores.ini after reboot")
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/Solitaire.exe\n")
        require(r"pe-sol: start", start=mark, timeout=40.0,
                what="Solitaire started")
        require(r"pe-sol: scores file D:/scores\.ini", start=mark, timeout=10.0,
                what="scores.ini opened on D: after the reboot")
        require(r"pe-sol: scores loaded solitaire=8\b", start=mark, timeout=10.0,
                what="Solitaire best score 8 read back from the disk")
        require(r"pe-sol: save file D:/solitaire\.sav", start=mark, timeout=10.0,
                what="game in progress read back from D:/solitaire.sav")
        require(r"pe-sol: resume " + SAVED["sol_resume"], start=mark, timeout=10.0,
                what="game resumed exactly after reboot (%s)" % SAVED["sol_resume"])
        if re.search(r"pe-sol: deal ", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Solitaire dealt after the reboot "
                             "instead of resuming D:/solitaire.sav")
        require(r"pe-sol: OK solitaire", start=mark, timeout=30.0,
                what="first frame drawn")
        time.sleep(0.7)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-sol-04.png"),
                          165, 92, 580, 400)
            print("  cap captures/pe-sol-04.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        f12mark = len(log_text())
        mon.qmp.key_event("f12", True)
        require(r"pe-sol: key F12 down", start=f12mark, timeout=10.0,
                what="F12 pressed")
        mon.qmp.key_event("f12", False)
        require(r"pe-sol: save " + SAVED["sol_resume"], start=f12mark,
                timeout=15.0, what="resumed game saved again on F12")
        require(r"pe-sol: exit score=0 moves=0", start=mark, timeout=15.0,
                what="Solitaire exited without playing")
        require(r"pe-sol: scores saved solitaire=8 file D:/scores\.ini", start=mark,
                timeout=15.0, what="best score 8 kept in D:/scores.ini")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Solitaire exit=0")
        if re.search(r"pe-sol: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Solitaire printed FAIL on the second boot")

        # (b) Tetris: exact position resumed from D:/tetris.sav.
        print("[10b] Tetris: position resumed from D:/tetris.sav after reboot")
        flush()
        mark = len(log_text())
        mon.type_text("perun /apps/Tetris.exe\n")
        require(r"pe-tetris: start", start=mark, timeout=40.0,
                what="Tetris started")
        require(r"pe-tetris: scores file D:/scores\.ini", start=mark, timeout=10.0,
                what="scores.ini opened on D:")
        require(r"pe-tetris: scores loaded tetris=(\d+)", start=mark, timeout=10.0,
                what="Tetris best score read back from the disk")
        require(r"pe-tetris: save file D:/tetris\.sav", start=mark, timeout=10.0,
                what="D:/tetris.sav read back after the reboot")
        tb, ts, tl, tp = SAVED["tetris"]
        m = require(r"pe-tetris: resume board=(\d+) score=(\d+) lines=(\d+) "
                    r"piece=([IOJTSZL]) x=(-?\d+) y=(-?\d+)", start=mark, timeout=10.0,
                    what="Tetris resumed the saved position")
        if (int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4)) != \
                (tb, ts, tl, tp):
            raise SystemExit("test-pe-seh: Tetris resumed a different position "
                             "(board=%s score=%s lines=%s piece=%s, saved "
                             "board=%d score=%d lines=%d piece=%s)"
                             % (m.group(1), m.group(2), m.group(3), m.group(4),
                                tb, ts, tl, tp))
        print("  ok  resumed board=%d score=%d lines=%d piece=%s x=%s y=%s"
              % (tb, ts, tl, tp, m.group(5), m.group(6)))
        require(r"pe-tetris: OK tetris", start=mark, timeout=30.0,
                what="first frame of the resumed game drawn")
        time.sleep(0.5)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-tetris-02.png"),
                          120, 60, 500, 480)
            print("  cap captures/pe-tetris-02.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.qmp.key_event("f12", True)
        require(r"pe-tetris: key F12 down", start=mark, timeout=10.0,
                what="F12 pressed in the resumed game")
        mon.qmp.key_event("f12", False)
        ms = require(r"pe-tetris: save board=(\d+) score=(\d+) lines=(\d+) piece=([IOJTSZL])",
                     start=mark, timeout=15.0,
                     what="resumed position saved again on F12")
        if (int(ms.group(1)), int(ms.group(3)), ms.group(4)) != (tb, tl, tp) or \
                int(ms.group(2)) < ts:
            raise SystemExit("test-pe-seh: resumed game saved an unexpected state "
                             "(board=%s score=%s lines=%s piece=%s, resumed "
                             "board=%d score=%d lines=%d piece=%s)"
                             % (ms.group(1), ms.group(2), ms.group(3), ms.group(4),
                                tb, ts, tl, tp))
        print("  ok  resumed game saved board=%s score=%s lines=%s piece=%s "
              "(gravity added %d point(s))"
              % (ms.group(1), ms.group(2), ms.group(3), ms.group(4),
                 int(ms.group(2)) - ts))
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Tetris exit=0")
        if re.search(r"pe-tetris: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Tetris printed FAIL on the second boot")

        # (c) Doom: high score 100 in the HUD reloaded from D:/scores.ini, and
        # the limited ammo refilled by walking over an ammo clip (+10).
        print("[10c] Doom: high score reloaded, ammo clip pickup")
        flush()
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe --test-lot10b\n")
        require(r"pe-doom: start", start=mark, timeout=40.0, what="Doom started")
        require(r"pe-doom: scores file D:/scores\.ini", start=mark, timeout=20.0,
                what="scores.ini opened on D: after the reboot")
        hi_exp = SAVED.get("doom_hi", 100)
        mh = require(r"pe-doom: scores loaded doom=(\d+)\b", start=mark, timeout=10.0,
                     what="Doom high score read back from the disk")
        if int(mh.group(1)) != hi_exp:
            raise SystemExit("test-pe-seh: Doom reloaded high score %s after the "
                             "reboot, expected %d" % (mh.group(1), hi_exp))
        require(r"pe-doom: pickups clips=3\b", start=mark, timeout=10.0,
                what="3 ammo clips loaded from the E1M1 THINGS")
        require(r"pe-doom: OK doom", start=mark, timeout=60.0,
                what="first Doom frame drawn")
        require(r"pe-doom: hud health=100 armor=0 ammo=50\b", start=mark, timeout=10.0,
                what="HUD starts at HEALTH 100 AMMO 50 (HI %d)" % hi_exp)
        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-06.png"),
                          110, 40, 620, 470)
            print("  cap captures/pe-doom-06.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)

        def doom_pos(since=None):
            xs = re.findall(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=\d+",
                            log_text()[mark if since is None else since:])
            if not xs:
                return None
            x, y, a = xs[-1]
            return int(x), int(y), int(a)

        def doom_turn(target):
            # Turn the camera to `target` degrees. The mouse is clamped to 20
            # units per frame (12.5 deg) and its events can lag; the arrow keys
            # turn at ~200 deg/s. Coarse turns use a short arrow burst, the
            # residual is trimmed with mouse steps; each move waits for two
            # new position lines with the same angle (settled).
            prx = r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=(\d+)"
            gain = 0.63
            ps = re.findall(prx, log_text())
            if ps:
                a0 = int(ps[-1][2])
                d0 = ((target - a0 + 180) % 360) - 180
                if abs(d0) > 60:
                    kname = "right" if d0 > 0 else "left"
                    mon.qmp.key_event(kname, True)
                    t0 = time.time()
                    while time.time() - t0 < 3.0:
                        time.sleep(0.03)
                        qs = re.findall(prx, log_text())
                        if not qs:
                            continue
                        a2 = int(qs[-1][2])
                        d2 = ((target - a2 + 180) % 360) - 180
                        if abs(d2) <= 15 or (d2 > 0) != (d0 > 0):
                            break
                    mon.qmp.key_event(kname, False)
                    time.sleep(0.15)
            for _ in range(16):
                ps = re.findall(prx, log_text())
                if not ps:
                    time.sleep(0.1)
                    continue
                x, y, a, f0 = map(int, ps[-1])
                delta = ((target - a + 180) % 360) - 180
                if abs(delta) <= 4:
                    return x, y, a
                dx = int(round(delta / gain))
                dx = max(-20, min(20, dx))
                if dx == 0:
                    dx = 1 if delta > 0 else -1
                mon.move_rel(dx, 0)
                q = None
                last_a = None
                last_f = f0
                deadline = time.time() + 2.0
                while time.time() < deadline:
                    time.sleep(0.05)
                    qs = re.findall(prx, log_text())
                    if not qs:
                        continue
                    qx, qy, qa, qf = map(int, qs[-1])
                    if qf <= last_f:
                        continue
                    last_f = qf
                    if last_a is not None and qa == last_a:
                        q = (qx, qy, qa)
                        break
                    last_a = qa
                if q is None:
                    continue
                got = ((q[2] - a + 180) % 360) - 180
                if got != 0 and (got > 0) == (dx > 0) and abs(got) < 90:
                    g = abs(got) / abs(dx)
                    if 0.05 < g < 5.0:
                        gain = 0.5 * gain + 0.5 * g
            return doom_pos()

        def doom_key_w(hold_s, what):
            ks = len(log_text())
            mon.qmp.key_event("w", True)
            require(r"pe-doom: key W down", start=ks, timeout=10.0,
                    what="W pressed (%s)" % what)
            time.sleep(hold_s)
            mon.qmp.key_event("w", False)
            require(r"pe-doom: key W up", start=ks, timeout=10.0,
                    what="W released (%s)" % what)

        def doom_walk_to(wx, wy, stop=16.0, what="waypoint", max_rounds=10,
                         speed=200.0):
            # Closed loop: face the waypoint, hold W, and poll the logged
            # position until we are within `stop` (or clearly blocked). TCG
            # can run the guest several times slower than real time, so wall
            # time alone never decides that the player is blocked.
            prx = re.compile(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=(\d+)")
            def pos4():
                ps = prx.findall(log_text()[mark:])
                return tuple(int(v) for v in ps[-1]) if ps else None
            for _ in range(max_rounds):
                p = doom_pos()
                if p is None:
                    raise SystemExit("test-pe-seh: DoomWad printed no position")
                dist = math.hypot(wx - p[0], wy - p[1])
                if dist <= stop:
                    return p
                doom_turn(math.degrees(math.atan2(wy - p[1], wx - p[0])))
                p0 = pos4()
                if p0 is None:
                    return doom_pos()
                # The log can catch up while doom_turn() runs: use the latest
                # 4-field reading for the decision, or a stale distance would
                # make the fine tap walk past the waypoint by another step.
                cdist = math.hypot(wx - p0[0], wy - p0[1])
                if cdist <= stop:
                    return (p0[0], p0[1], p0[2])
                dist = cdist
                f0 = p0[3]
                ks = len(log_text())
                mon.qmp.key_event("w", True)
                require(r"pe-doom: key W down", start=ks, timeout=20.0,
                        what="DirectInput keyboard saw W pressed (%s)" % what)
                # The position log is written only every 5 frames (about 90
                # units at TCG speed), so stop as soon as we are near the
                # waypoint OR when a fresh line shows we passed the closest
                # point: holding W any longer would run past it to the wall.
                near = (max(stop + 8.0, 30.0) if stop < 20.0
                        else max(stop + 10.0, 50.0))
                step = max(25.0, WALK["step"])
                lead = stop + 1.9 * step
                hold = min(3.5, max(0.4, (dist - stop) / speed))
                deadline = time.time() + min(14.0, max(3.5, hold * 7.0))
                last_f = f0
                last_xy = (p0[0], p0[1])
                moved = False
                stalled = 0
                reached = False
                best = dist
                t_prev = None
                f_prev = f0
                if dist <= lead:
                    # Fine approach: tap W for a calibrated wall duration and
                    # release it BEFORE reading the next position line, so the
                    # (slow) serial log latency does not add a 180-unit drift.
                    tap = max(1.5 * WALK["dt"] / 5.0,
                              min(1.2, WALK["dt"] *
                                  max(0.0, dist - 0.5 * stop) / step))
                    mon.qmp.key_event("w", True)
                    time.sleep(tap)
                    mon.qmp.key_event("w", False)
                    require(r"pe-doom: key W up", start=ks, timeout=20.0,
                            what="DirectInput keyboard saw W released (%s)" % what)
                    settle = time.time() + 2.0
                    while time.time() < settle:
                        q = pos4()
                        if q is not None and q[3] > f0:
                            moved_now = math.hypot(q[0] - p0[0], q[1] - p0[1])
                            df = max(1, q[3] - f0)
                            if moved_now > 5.0:
                                WALK["step"] = max(30.0, moved_now * 5.0 / df)
                                WALK["dt"] = max(0.08, min(2.0, WALK["dt"] * 0.8))
                            break
                        time.sleep(0.04)
                    time.sleep(0.1)
                    q4 = pos4()
                    if q4 is not None and math.hypot(wx - q4[0], wy - q4[1]) <= near:
                        return (q4[0], q4[1], q4[2])
                    continue
                try:
                    while time.time() < deadline:
                        q = pos4()
                        if q is not None and q[3] > last_f:
                            now = time.time()
                            if t_prev is not None:
                                df = q[3] - f_prev
                                dstep = math.hypot(q[0] - last_xy[0], q[1] - last_xy[1])
                                if df > 0 and dstep > 5.0:
                                    WALK["step"] = max(30.0, min(200.0,
                                        0.6 * WALK["step"] + 0.4 * dstep * 5.0 / df))
                                    WALK["dt"] = max(0.08, min(3.0,
                                        0.6 * WALK["dt"] + 0.4 * (now - t_prev) * 5.0 / df))
                            t_prev = now
                            f_prev = q[3]
                            last_f = q[3]
                            dcur = math.hypot(wx - q[0], wy - q[1])
                            if dcur <= stop + 1.9 * WALK["step"]:
                                reached = True
                                break
                            if dcur > best + 15.0 and best <= lead + 90.0:
                                break
                            if dcur < best:
                                best = dcur
                            d = abs(q[0] - last_xy[0]) + abs(q[1] - last_xy[1])
                            if d < 2:
                                stalled += 1
                                if moved and stalled >= 2:
                                    break
                            else:
                                stalled = 0
                                moved = True
                            last_xy = (q[0], q[1])
                        time.sleep(0.04)
                finally:
                    mon.qmp.key_event("w", False)
                require(r"pe-doom: key W up", start=ks, timeout=20.0,
                        what="DirectInput keyboard saw W released (%s)" % what)
                settle = time.time() + 1.5
                while time.time() < settle:
                    q = pos4()
                    if q is not None and q[3] > last_f:
                        break
                    time.sleep(0.04)
                time.sleep(0.1)
                q = doom_pos()
                if q is not None and math.hypot(wx - q[0], wy - q[1]) <= near:
                    return q
                if reached and q is not None and math.hypot(wx - q[0], wy - q[1]) <= near + 25.0:
                    return q
                if q is not None and abs(q[0] - p[0]) + abs(q[1] - p[1]) < 3:
                    return q          # blocked by a wall, an imp or a door
            return doom_pos()

        def doom_imp(since=None):
            # Last logged position/distance of the nearest living imp.
            xs = re.findall(r"pe-doom: imp x=(-?\d+) y=(-?\d+) d=(\d+)",
                            log_text()[mark if since is None else since:])
            if not xs:
                return None
            x, y, d = xs[-1]
            return int(x), int(y), int(d)

        def doom_aim_at_imp(max_turns=4, tol=1.5):
            # Re-aim at the moving imp from the last logged imp/player lines.
            for _ in range(max_turns):
                p = doom_pos()
                im = doom_imp()
                if p is None or im is None:
                    return p
                ang = math.degrees(math.atan2(im[1] - p[1], im[0] - p[0]))
                doom_turn(ang)
                q = doom_pos()
                if q is None:
                    return p
                cur = math.degrees(math.atan2(im[1] - q[1], im[0] - q[0]))
                if abs(((cur - q[2] + 180) % 360) - 180) <= tol:
                    return q
            return doom_pos()

        # Ammo clip pickup: the 3 clips of E1M1 are in the room beyond the
        # door at (832,512) (one at (608,992) and (608,1056), one at (320,864)).
        # Walk down the corridor, open the door with SPACE, then sprint to the
        # clip at (608,992) with straight legs before the imps of the room can
        # block the way or kill the player (movement is ~200 u/s in TCG).
        # Park the desktop pointer inside the Doom view: the left clicks below
        # are global for DirectInput and a click over the terminal behind
        # would raise it over the game (hiding the HUD in the capture).
        mon.move_to(260, 194)
        time.sleep(0.3)
        doom_turn(0)
        pmark = len(log_text())
        # The corridor imp (800,400) chases the player down the corridor; kill
        # it first (3 shots, as in [7]) so it cannot stand in the doorway and
        # block the sprint to the clip.
        doom_walk_to(222, 256, what="along the corridor")
        deadline = time.time() + 45.0
        while time.time() < deadline:
            im = doom_imp(pmark)
            if im is not None and im[2] <= 550:
                break
            time.sleep(0.25)
        s10 = 0
        kstart = len(log_text())
        for _n in range(3):
            doom_aim_at_imp()
            s10 += 1
            click_left_until(mon, r"pe-doom: fire ammo=%d\b" % (50 - s10),
                             start=kstart, timeout=20.0, hold=2.5,
                             what="shot %d fired at the corridor imp "
                             "(ammo %d -> %d)" % (_n + 1, 51 - s10, 50 - s10))
            time.sleep(0.2)
        require(r"pe-doom: kill imp score=100\b", start=kstart, timeout=15.0,
                what="the corridor imp was killed before the door")
        doom_walk_to(832, 256, what="hallway toward the door")
        doom_turn(90)
        p = doom_walk_to(832, 640, what="against the closed door")
        if p is None or math.hypot(832 - p[0], 512 - p[1]) > 100:
            raise SystemExit("test-pe-seh: DoomWad player is not at the door "
                             "(pos %s)" % (p,))
        ostart = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: door open tag=0", start=ostart, timeout=10.0,
                what="SPACE opened the door to the clip room")
        time.sleep(0.2)
        mon.qmp.key_event("spc", False)

        def doom_sprint_to(wx, wy, boost=14.0):
            # One straight leg at full speed (220 u/s), no pause between legs:
            # the imps of the room are chasing. The turn is skipped when the
            # heading is already within 6 degrees (a mouse turn costs 0.45 s).
            for _h in range(3):
                p = doom_pos()
                if p is None:
                    return
                dist = math.hypot(wx - p[0], wy - p[1])
                if dist < 8:
                    return
                ang = math.degrees(math.atan2(wy - p[1], wx - p[0]))
                if abs(((ang - p[2] + 180) % 360) - 180) > 6.0:
                    doom_turn(ang)
                p = doom_pos()
                if p is None:
                    return
                dist = math.hypot(wx - p[0], wy - p[1])
                if dist < 8:
                    return
                mon.qmp.key_event("w", True)
                time.sleep(max(0.12, min(3.5, (dist + boost) / 220.0)))
                mon.qmp.key_event("w", False)
                time.sleep(0.04)
                q = doom_pos()
                if q is None or math.hypot(wx - q[0], wy - q[1]) >= dist - 4:
                    return              # a wall or an imp stops the leg

        # Straight run: just past the door (786,589), then the diagonal to the
        # clip at (608,992) (clear of the pillar at (627,832)-(639,895)). The
        # pickup radius is 24, so the player does not stop on the clip.
        # When an imp of the room stands in the way, shoot it (3 shots) so
        # the sprint is not stopped by its body; each shot lowers the ammo
        # count expected on the pickup.
        extra = [0]

        def doom_shoot_blocker():
            ks = len(log_text())
            extra[0] += 1
            click_left_until(mon, r"pe-doom: fire ammo=%d\b" % (50 - s10 - extra[0]),
                             start=ks, timeout=20.0, hold=2.0,
                             what="shot %d fired at the imp blocking the clip room"
                             % (s10 + extra[0]))
            time.sleep(0.15)

        def clip_seen():
            return re.search(r"pe-doom: pickup clip", log_text()[pmark:])

        for _round in range(6):
            if clip_seen():
                break
            for wx, wy in ((786, 589), (608, 992)):
                if clip_seen():
                    break
                p0 = doom_pos()
                doom_sprint_to(wx, wy)
                if clip_seen():
                    break
                q0 = doom_pos()
                im0 = doom_imp(pmark)
                # A leg that stops short of the target (more than the 24 u
                # pickup radius) is blocked by an imp or a wall corner. The
                # imp standing in the clip room at (651,927) can stop the
                # sprint at ~47 u from the clip: shoot it even though the leg
                # did make progress, otherwise the loop walks back and forth
                # forever. Cap the blocker shots to keep ammo for the pickup.
                if (q0 is not None
                        and math.hypot(wx - q0[0], wy - q0[1]) > 24.0
                        and (im0 is None or im0[2] <= 140)
                        and extra[0] < 12):
                    for _k in range(4):
                        if clip_seen():
                            break
                        doom_aim_at_imp()
                        doom_shoot_blocker()
                        time.sleep(0.12)
        require(r"pe-doom: door fully open tag=0", start=ostart, timeout=10.0,
                what="door finished opening behind the player")
        m = require(r"pe-doom: pickup clip ammo=(\d+)\b", start=pmark, timeout=10.0,
                    what="walking over the clip picked it up (+10 ammo)")
        exp_ammo = 50 - s10 - extra[0] + 10
        if int(m.group(1)) != exp_ammo:
            raise SystemExit("test-pe-seh: clip pickup gave ammo=%s, expected %d"
                             % (m.group(1), exp_ammo))
        require(r"pe-doom: sound DSITEMUP\b", start=pmark, timeout=5.0,
                what="clip pickup played DSITEMUP from the WAD")
        require(r"pe-doom: hud health=\d+ armor=0 ammo=%d\b" % exp_ammo,
                start=pmark, timeout=10.0,
                what="HUD ammo shows %d after the pickup" % exp_ammo)
        # The imps of the room are shooting: grab the frame right away, before
        # the remaining fireballs can kill the player.
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-07.png"),
                          110, 40, 620, 470)
            print("  cap captures/pe-doom-07.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mstart = len(log_text())
        mon.qmp.key_event("f12", True)
        require(r"pe-doom: key F12 down", start=mstart, timeout=10.0,
                what="F12 pressed")
        mon.qmp.key_event("f12", False)
        require(r"pe-doom: exit frames=\d+ x=-?\d+ y=-?\d+ angle=-?\d+", start=mstart,
                timeout=15.0, what="Doom exited on F12")
        require(r"pe: exit=0", start=mstart, timeout=40.0, what="Doom exit=0")
        if re.search(r"pe-doom: scores saved", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Doom rewrote scores.ini without a new high score")
        if re.search(r"pe-doom: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Doom printed FAIL on the second boot")

        # (d) Setup.exe: the installed app, its uninstall entry and its desktop
        # shortcut survive the reboot (the store is saved to the data disk).
        print("[10d] Setup.exe: tetris.exe, uninstall entry and shortcut after reboot")
        flush()
        mark = len(log_text())
        mon.type_text("winget list\n")
        require(r"shell: running 'winget'", start=mark, timeout=15.0,
                what="winget runs after the reboot")
        require(r"tetris  1\.0", start=mark, timeout=45.0,
                what="winget list shows tetris 1.0 after reboot (installed.db restored from disk)")
        mark = len(log_text())
        mon.type_text("ls /Bureau\n")
        require(r"Tetris\.lnk", start=mark, timeout=15.0,
                what="the desktop shortcut /Bureau/Tetris.lnk survives the reboot")

        # (e) Host-side proof that the bytes really live on the disk image.
        with open(disk, "rb") as fh:
            img = fh.read()
        hi_exp = SAVED.get("doom_hi", 100)
        for needle in (b"solitaire=8", b"tetris=", ("doom=%d" % hi_exp).encode(),
                       b"WCT1", b"WCS1", b"WCD1"):
            if img.find(needle) < 0:
                raise SystemExit("test-pe-seh: %r not found in the disk image %s"
                                 % (needle, disk))
        print("  ok  host image check: solitaire=8, tetris=, doom=%d, WCT1, WCS1 and "
              "WCD1 present in %s" % (hi_exp, disk))
        print("SECOND-BOOT OK: disk scores, Tetris save and Solitaire save survive "
              "the reboot")
    finally:
        try:
            pad_srv.close()
        except Exception:
            pass
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-seh: missing ISO %s (run make first)" % ISO)
    qd = h.load_qd()
    # v0.1.733: fresh 16 MiB FAT16 disk (mounted D: by the kernel) holding the
    # games' scores.ini and tetris.sav. It is NOT wiped between the two boots
    # so the second boot proves the scores and the Tetris save survive a reboot.
    try:
        os.remove(DISK)
    except FileNotFoundError:
        pass
    qd.make_fat16_blank(DISK)
    try:
        os.remove(DATA_DISK)
    except FileNotFoundError:
        pass
    make_wc_data_disk(DATA_DISK)
    for f in (LOG, MON, QMP, PAD):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    # v0.1.716: the virtual USB gamepad server (QEMU usb-redir connects to
    # this Unix socket) must be listening before QEMU starts.
    pad_srv = GamepadServer(PAD, log=lambda s: print("  " + s)).start()
    args = ["qemu-system-x86_64", "-m", "512", "-display", "none",
            "-accel", "tcg,thread=multi",
            "-d", "int,cpu_reset", "-D", INT_LOG,
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-boot", "order=d",
            "-cdrom", ISO,
            "-drive", "file=%s,format=raw,if=ide,index=0" % DISK,
            "-drive", "file=%s,format=raw,if=ide,index=1" % DATA_DISK,
            "-device", "sb16",
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
            "-device", "piix3-usb-uhci",
            "-chardev", "socket,id=usbpad,path=%s,reconnect=1" % PAD,
            "-device", "usb-redir,chardev=usbpad,id=pad",
            "-serial", "file:%s" % LOG,
            "-monitor", "unix:%s,server,nowait" % MON,
            "-qmp", "unix:%s,server,nowait" % QMP]
    qd_data = os.environ.get("QEMU_DATA_DIR", "")
    if qd_data:
        args[1:1] = ["-L", qd_data]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 10.0
        while time.time() < deadline and not os.path.exists(MON):
            time.sleep(0.05)
        mon = qd.Monitor(MON, LOG)
        mon.qmp = qd.Qmp(QMP)

        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=180.0,
                    what="desktop up")
        require(r'vol: D: FAT16 "BOOTFAST" 16777216 bytes, free \d+ bytes, ata=0',
                start=0, timeout=5.0,
                what="fresh FAT16 disk mounted as D: (ata=0)")
        W, H = int(m.group(1)), int(m.group(2))
        if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
            mon.key("ret")
            require(r"wm: oobe complete", timeout=60.0, what="OOBE skipped")
        if "wm: login ready" in log_text():
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            for _ in range(4):
                mon.click(lx + 455, ly + 175)
                time.sleep(0.4)
                if "wm: login layout qwerty" in log_text():
                    break
            mon.key("ret")
            require(r"wm: login session", timeout=60.0, what="desktop session")
        require(r"boot: startup demo complete", timeout=90.0, what="boot complete")
        require(r"usb: ready gamepads=1", timeout=30.0,
                what="USB HID gamepad enumerated by the kernel UHCI driver")
        require(r"usb: HID gamepad ep_in=0x0*81 mps=8 report=8 bytes=69 "
                r"buttons=12 axes=6 interval=10 product='USB HID Gamepad' povs=1",
                start=0, timeout=1.0,
                what="HID report descriptor parsed: 12 buttons, 6 axes, hat switch (POV)")
        time.sleep(0.8)

        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)  # raise the terminal
        time.sleep(0.3)

        print("[1] perun /apps/HelloSeh.exe")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloSeh.exe\n")
        require(r"pe-seh: start", start=mark, timeout=40.0, what="SEH example started")
        require(r"win32: AddVectoredExceptionHandler first=1 handler=0x[0-9a-f]+",
                start=mark, what="AddVectoredExceptionHandler")
        require(r"win32: AddVectoredContinueHandler first=1 handler=0x[0-9a-f]+",
                start=mark, what="AddVectoredContinueHandler registered")
        require(r"win32: seh vch call 0x[0-9a-f]+", start=mark,
                what="continue handler upcall on CONTINUE_EXECUTION")
        require(r"pe-seh: vch called code=0x0*c0000094 count=1", start=mark,
                what="continue handler saw the divide error")
        require(r"win32: seh vch continued rip=0x[0-9a-f]+", start=mark,
                what="continue handler CONTINUE_EXECUTION resumed its context")
        require(r"pe-seh: vch called code=0x0*c0000094 count=2", start=mark,
                what="continue handler called again on the unhandled filter continuation")
        require(r"win32: seh continue resumed rip=0x[0-9a-f]+", start=mark,
                what="continue handler CONTINUE_SEARCH fell through to resume")
        require(r"win32: exception code=0xc0000094 vector=0 rip=0x[0-9a-f]+ cr2=0x0",
                start=mark, what="divide error reported to Win32 runtime")
        require(r"win32: seh veh call 0x[0-9a-f]+", start=mark,
                what="vectored handler upcall")
        require(r"pe-seh: veh caught divide by zero", start=mark,
                what="vectored handler saw the divide error")
        require(r"win32: seh veh continued rip=0x[0-9a-f]+", start=mark,
                what="CONTINUE_EXECUTION resumed the context")
        require(r"pe-seh: veh result=0x0*5a5b", start=mark,
                what="vectored handler fixed RAX/RIP and continue handler edited RAX")
        require(r"win32: seh pdata hit rip=0x[0-9a-f]+ establisher=0x7[0-9a-f]+",
                start=mark, what=".pdata RUNTIME_FUNCTION matched")
        require(r"win32: seh filter call 0x[0-9a-f]+", start=mark,
                what="scope filter upcall")
        require(r"pe-seh: filter code=0x0*c0000094 nparams=0 info0=0 info1=0x0*0 addr=0x[0-9a-f]+ frame=0x[0-9a-f]+",
                start=mark, what="filter saw div-by-zero EXCEPTION_POINTERS + frame")
        require(r"win32: seh except rip=0x[0-9a-f]+ -> 0x[0-9a-f]+ rsp=0x7[0-9a-f]+",
                start=mark, what="EXCEPTION_EXECUTE_HANDLER jumped to JumpTarget")
        require(r"pe-seh: div ret=777 code=0x0*c0000094 frame=0x[0-9a-f]+",
                start=mark, what="__except block ran and returned 777")
        require(r"pe-seh: filter code=0x0*c0000005 nparams=2 info0=1 info1=0x0*10 addr=0x[0-9a-f]+ frame=0x[0-9a-f]+",
                start=mark, what="filter saw access violation with its 2 parameters")
        require(r"pe-seh: av ret=888 code=0x0*c0000005 nparams=2 info0=1 cr2=0x0*10",
                start=mark, what="__except block ran and returned 888")
        require(r"win32: RaiseException code=0x0*e0001234 flags=0 nargs=2 rip=0x[0-9a-f]+",
                start=mark, what="RaiseException delivered to the SEH dispatcher")
        require(r"pe-seh: filter code=0x0*e0001234 nparams=2 info0=4369 info1=0x0*2222 addr=0x[0-9a-f]+ frame=0x[0-9a-f]+",
                start=mark, what="filter saw the software exception and its arguments")
        require(r"pe-seh: raise ret=999 code=0x0*e0001234 nparams=2 info0=0x0*1111 info1=0x0*2222",
                start=mark, what="__except block ran and returned 999 after RaiseException")
        require(r"win32: SetUnhandledExceptionFilter 0x[0-9a-f]+", start=mark,
                what="SetUnhandledExceptionFilter")
        require(r"win32: seh uef call 0x[0-9a-f]+", start=mark,
                what="unhandled filter upcall")
        require(r"pe-seh: uef got code=0x0*c0000094 addr=0x[0-9a-f]+", start=mark,
                what="unhandled filter saw the divide error")
        require(r"win32: seh uef continued rip=0x[0-9a-f]+", start=mark,
                what="unhandled filter CONTINUE_EXECUTION resumed")
        require(r"pe-seh: uef result=0x0*1234 code=0x0*c0000094", start=mark,
                what="unhandled filter fixed RAX/RIP")
        require(r"win32: RemoveVectoredExceptionHandler 1", start=mark,
                what="RemoveVectoredExceptionHandler")
        require(r"pe-seh: veh removed=1 veh seen=5 filters=3 vch removed=1 calls=2 cont=1",
                start=mark, what="vectored handler removed, continue handler ran twice, counters right")
        require(r"pe-seh: OK all handled", start=mark, what="SEH example: all handled")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="SEH example exit=0")
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-seh-01.png"),
                          tx, ty, tw, qd.TERM_H)
            print("  cap captures/pe-seh-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)

        print("[2] perun /apps/HelloSehCrash.exe (declined unhandled fault)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloSehCrash.exe\n")
        require(r"pe-seh: crash start", start=mark, timeout=40.0,
                what="unhandled-crash example started")
        require(r"win32: exception code=0xc0000094 vector=0 rip=0x[0-9a-f]+",
                start=mark, what="unhandled fault reported")
        require(r"win32: seh uef call 0x[0-9a-f]+", start=mark,
                what="unhandled filter called")
        require(r"pe-seh: crash uef decline code=0x0*c0000094", start=mark,
                what="unhandled filter declined")
        require(r"pe: exception unhandled code=0xc0000094 rip=0x[0-9a-f]+",
                start=mark, what="program ended cleanly on unhandled exception")
        require(r"user: faulted - back to ring 0 with code -8", start=mark,
                what="ring-3 task faulted with SIGFPE")
        if re.search(r"pe-seh: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: HelloSehCrash printed FAIL")

        mark = len(log_text())
        mon.type_text("perun /apps/HelloConsole.exe\n")
        require(r"pe: /apps/HelloConsole\.exe PE32\+ console image", start=mark,
                timeout=40.0, what="shell and PE loader alive after unhandled fault")
        require(r"pe: exit=7", start=mark, timeout=40.0, what="next program runs (exit=7)")

        print("[3] perun /apps/HelloUnwind.exe (__finally, RtlUnwind, RtlUnwindEx, CONTINUE)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloUnwind.exe\n")
        require(r"pe-unwind: start", start=mark, timeout=40.0,
                what="unwind example started")
        require(r"pe-unwind: finally F", start=mark,
                what="__finally ran on the normal path")
        require(r"pe-unwind: normal ret=0x0*111 finallys=1", start=mark,
                what="normal __try/__finally returned 0x111")
        require(r"pe-unwind: except filter code=0x0*c0000094 addr=0x[0-9a-f]+ frame=0x[0-9a-f]+",
                start=mark, what="__except filter saw the fault inside the finally scope")
        require(r"win32: seh finally call 0x[0-9a-f]+", start=mark,
                what="runtime called the nested __finally during the exception")
        require(r"win32: seh except rip=0x[0-9a-f]+ -> 0x[0-9a-f]+ rsp=0x7[0-9a-f]+",
                start=mark, what="__except block entered after the nested __finally")
        require(r"pe-unwind: fault ret=0x0*222 finallys=2 mask=0x0*8\b", start=mark,
                what="fault probe returned 0x222 with F run twice")
        require(r"win32: RtlUnwind frame=0x7[0-9a-f]+ ip=0x[0-9a-f]+ val=0x0*44",
                start=mark, what="RtlUnwind accepted the target frame and IP")
        require(r"pe-unwind: finally SB", start=mark,
                what="RtlUnwind ran the inner frame __finally")
        require(r"pe-unwind: finally SA", start=mark,
                what="RtlUnwind ran the target frame finally path")
        require(r"win32: seh unwind done rip=0x[0-9a-f]+ rsp=0x7[0-9a-f]+ rax=0x0*44",
                start=mark, what="RtlUnwind landed on TargetIp with TargetFrame/ReturnValue")
        require(r"pe-unwind: rtlu ret=0x0*5555 finallys=4 mask=0x0*38", start=mark,
                what="RtlUnwind probe returned 0x5555, two more finallys")
        require(r"win32: RtlUnwindEx frame=0x7[0-9a-f]+ ip=0x[0-9a-f]+ val=0x0*333",
                start=mark, what="RtlUnwindEx accepted the frame chain")
        require(r"pe-unwind: finally C", start=mark,
                what="RtlUnwindEx ran chain_c's __finally")
        require(r"pe-unwind: finally B", start=mark,
                what="RtlUnwindEx walked to chain_b and ran its __finally")
        require(r"pe-unwind: finally A", start=mark,
                what="RtlUnwindEx reached the target frame and its finally path")
        require(r"pe-unwind: chain ret=0x0*aaaa finallys=7 mask=0x0*3f", start=mark,
                what="three-frame RtlUnwindEx probe returned 0xAAAA")
        require(r"pe-unwind: cont filter rcx=7 rax=100", start=mark,
                what="filter fixed RCX/RAX and asked CONTINUE_EXECUTION")
        require(r"win32: seh filter continued rip=0x[0-9a-f]+", start=mark,
                what="CONTINUE_EXECUTION from a filter resumed the fault context")
        require(r"pe-unwind: cont ret=14 filters=1", start=mark,
                what="resumed at the faulting div (100/7=14), __except never entered")
        require(r"win32: RtlUnwindEx in filter frame=0x7[0-9a-f]+ ip=0x[0-9a-f]+ val=0x0*99",
                start=mark, what="RtlUnwindEx accepted from inside the filter")
        require(r"pe-unwind: finally RUIN", start=mark,
                what="inner traversed frame __finally ran once during the filter unwind")
        require(r"pe-unwind: finally RUMID", start=mark,
                what="outer traversed frame __finally ran once during the filter unwind")
        require(r"win32: RtlUnwindEx filter done frame=0x7[0-9a-f]+ ip=0x[0-9a-f]+",
                start=mark, what="unwind returned to the filter frame with the staged CONTEXT")
        require(r"pe-unwind: ru filter ctx ok finallys=9", start=mark,
                what="filter got RIP=landing pad, RSP=frame, RAX=0x99, finallys ran exactly once")
        require(r"pe-unwind: ru landed rdx=0x0*1234", start=mark,
                what="CONTINUE_EXECUTION resumed at the landing pad with the filter's RDX")
        require(r"pe-unwind: ru ret=0x0*999 filters=1 finallys=9", start=mark,
                what="RtlUnwindEx-from-filter probe returned 0x999, 1 filter, 9 finallys")
        require(r"pe-unwind: OK unwound", start=mark, what="unwind example: all checks passed")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="unwind example exit=0")
        if re.search(r"pe-unwind: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: HelloUnwind printed FAIL")
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-unwind-01.png"),
                          tx, ty, tw, qd.TERM_H)
            print("  cap captures/pe-unwind-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)

        print("[4] perun /apps/HelloPropagate.exe (fault propagation to callers)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloPropagate.exe\n")
        require(r"pe-prop: start", start=mark, timeout=40.0,
                what="propagation example started")
        require(r"win32: exception code=0xc0000094 vector=0 rip=0x[0-9a-f]+",
                start=mark, what="fault reported in the inner frame")
        require(r"pe-prop: mid filter continue", start=mark,
                what="inner caller filter saw the fault and continued the search")
        require(r"win32: seh walk caller rip=0x[0-9a-f]+ rsp=0x7[0-9a-f]+",
                start=mark, what="runtime climbed to the caller frames")
        require(r"win32: seh pdata outer rip=0x[0-9a-f]+ establisher=0x7[0-9a-f]+",
                start=mark, what=".pdata/.xdata of a caller frame opened")
        require(r"pe-prop: outer search filter continue", start=mark,
                what="outer search filter answered CONTINUE_SEARCH")
        require(r"pe-prop: catch filter code=0x0*c0000094 rip=0x[0-9a-f]+ frame=0x[0-9a-f]+ ctx=ok",
                start=mark, what="catching filter got the fault context (RIP = prop_fault)")
        require(r"win32: seh catch outer frame=0x7[0-9a-f]+ target=0x[0-9a-f]+",
                start=mark, what="outer __except selected as the catching scope")
        require(r"pe-prop: finally inner", start=mark,
                what="inner __finally ran first during the unwind")
        require(r"pe-prop: finally mid", start=mark,
                what="mid __finally ran second")
        require(r"pe-prop: finally outer", start=mark,
                what="outer nested __finally ran before the handler")
        require(r"win32: seh except outer rip=0x[0-9a-f]+ -> 0x[0-9a-f]+ rsp=0x7[0-9a-f]+",
                start=mark, what="jumped to the caller's __except target with the caller frame")
        require(r"pe-prop: ret=0x0*777 search=2 catch=1 finallys=3 mask=0x0*7 ctx=1",
                start=mark, what="caller's __except returned 0x777, counters and order right")
        require(r"pe-prop: OK propagated", start=mark,
                what="propagation example: all checks passed")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="propagation example exit=0")
        if re.search(r"pe-prop: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: HelloPropagate printed FAIL")
        time.sleep(0.6)
        mon.wait_frames(2, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-prop-01.png"),
                          tx, ty, tw, qd.TERM_H)
            print("  cap captures/pe-prop-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)

        print("[5] perun /apps/HelloInput.exe (DirectInput8 clavier/souris + timers)")
        # Park the pointer in the middle of the terminal: the relative moves
        # and left clicks of this section must stay over its text area so the
        # terminal window is still there for the screenshot (Acquire resets
        # the relative deltas, so this warp is invisible to the program).
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/HelloInput.exe\n")
        require(r"pe-input: start", start=mark, timeout=40.0,
                what="input example started")
        require(r"win32: DirectInput8Create version=0x0*800 obj=0x[0-9a-f]+",
                start=mark, what="DirectInput8Create returned an IDirectInput8")
        require(r"win32: dinput CreateDevice kbd obj=0x[0-9a-f]+", start=mark,
                what="CreateDevice for GUID_SysKeyboard")
        require(r"win32: dinput CreateDevice mouse obj=0x[0-9a-f]+", start=mark,
                what="CreateDevice for GUID_SysMouse")
        require(r"pe-input: acquire kbd=0 mouse=0", start=mark,
                what="keyboard and mouse acquired")
        require(r"pe-input: timer delta_ms=\d+ distinct=\d+", start=mark,
                what="timeGetTime/GetTickCount64 sampled")
        require(r"pe-input: waiting key F12", start=mark, what="keyboard wait started")
        mon.qmp.key_event("f12", True)
        require(r"pe-input: key F12 down", start=mark, timeout=10.0,
                what="GetDeviceState saw DIK_F12 pressed (0x80)")
        mon.qmp.key_event("f12", False)
        require(r"pe-input: key F12 up", start=mark, timeout=10.0,
                what="GetDeviceState saw DIK_F12 released")
        require(r"pe-input: waiting mouse move", start=mark,
                what="mouse move wait started")
        mon.move_rel(30, 12)
        require(r"pe-input: mouse moved dx=30 dy=12", start=mark, timeout=10.0,
                what="GetDeviceState saw mouse relative motion")
        require(r"pe-input: waiting button", start=mark,
                what="button wait started")
        mon.qmp.button("left", True)
        require(r"pe-input: mouse button left down", start=mark, timeout=10.0,
                what="GetDeviceState saw left button down")
        mon.qmp.button("left", False)
        require(r"pe-input: mouse button left up", start=mark, timeout=10.0,
                what="GetDeviceState saw left button up")
        require(r"pe-input: waiting wheel", start=mark, what="wheel wait started")
        mon.wheel(-1)
        require(r"pe-input: mouse wheel lz=120", start=mark, timeout=10.0,
                what="GetDeviceState saw one wheel notch up (lZ=120)")
        require(r"pe-input: waiting data", start=mark,
                what="buffered data wait started")
        time.sleep(0.1)
        mon.move_rel(40, -20)
        time.sleep(0.05)
        mon.qmp.button("left", True)
        time.sleep(0.15)
        mon.qmp.button("left", False)
        require(r"pe-input: data x=40 y=-20 z=0 buttons=2", start=mark, timeout=10.0,
                what="GetDeviceData reported the move and the two button transitions")
        require(r"pe-input: OK input", start=mark, timeout=40.0,
                what="input example: all checks passed")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="input example exit=0")
        if re.search(r"pe-input: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: HelloInput printed FAIL")
        time.sleep(0.8)
        mon.wait_frames(3, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-input-01.png"),
                          tx, ty, tw, qd.TERM_H)
            print("  cap captures/pe-input-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)

        print("[6] perun /apps/HelloPad.exe (manette USB HID: POV + debranchement/rebranchement)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloPad.exe\n")
        require(r"pe-pad: start", start=mark, timeout=40.0,
                what="gamepad example started")
        require(r"win32: dinput EnumDevices gamepad idx=\d+ vid=0x0*1209 pid=0x0*1 obj=0x[0-9a-f]+",
                start=mark, what="EnumDevices callback invoked for the USB HID gamepad")
        require(r"pe-pad: enum size=560 type=0x0*14 guid=0x0*6f1d2b70 name=Manette USB HID "
                r"product=Manette USB HID \(UHCI\) ref=4660", start=mark,
                what="DIDEVICEINSTANCEA: DI8DEVTYPE_GAMEPAD, GUID_Joystick, UTF-16 names, ref")
        require(r"pe-pad: enum hr=0 calls=1 ok=1", start=mark,
                what="test callback returned, enumeration completed")
        require(r"win32: dinput CreateDevice gamepad obj=0x[0-9a-f]+", start=mark,
                what="CreateDevice(GUID_Joystick) backed by the USB HID gamepad")
        require(r"pe-pad: create hr=0 obj=0x[0-9a-f]+", start=mark,
                what="gamepad device created")
        require(r"pe-pad: caps hr=0 axes=6 buttons=12 devtype=0x0*14 povs=1", start=mark,
                what="GetCapabilities: 6 axes, 12 buttons, 1 POV, gamepad")
        require(r"pe-pad: acquire hr=0", start=mark, what="gamepad acquired")
        require(r"pe-pad: waiting report 1", start=mark, what="report 1 wait")
        pad_srv.set_input([255, 0, 128, 130, 128, 128], 0x005, 0)
        require(r"usb: gamepad report x=255 y=0 z=128 rx=130 ry=128 rz=128 buttons=0x0*5 pov=0",
                start=mark, timeout=10.0,
                what="kernel HID driver parsed report 1: 6 axes, buttons, hat=POV up")
        require(r"win32: dinput gamepad state x=255 y=0 z=128 rx=130 ry=128 rz=128 buttons=0x0*5 pov=0",
                start=mark, timeout=10.0,
                what="DirectInput state: axes, buttons 1+3 and POV up (0)")
        require(r"pe-pad: state x=65535 y=0 z=32896 rx=33410 ry=32896 rz=32896 buttons=5 pov=0",
                start=mark, timeout=10.0,
                what="GetDeviceState(DIJOYSTATE): axes scaled to 0..65535, 12 buttons, rgdwPOV[0]=0")
        require(r"pe-pad: report 1 ok", start=mark, what="report 1 ok")
        require(r"pe-pad: waiting report 2", start=mark, what="report 2 wait")
        pad_srv.set_input([0, 255, 64, 255, 0, 32], 0x801, 2)
        require(r"win32: dinput gamepad state x=0 y=255 z=64 rx=255 ry=0 rz=32 buttons=0x0*801 pov=9000",
                start=mark, timeout=10.0,
                what="DirectInput state: other axes, buttons 1+12 and POV east (9000)")
        require(r"pe-pad: state x=0 y=65535 z=16448 rx=65535 ry=0 rz=8224 buttons=2049 pov=9000",
                start=mark, timeout=10.0,
                what="GetDeviceState(DIJOYSTATE) followed report 2 including the hat")
        require(r"pe-pad: report 2 ok", start=mark, what="report 2 ok")
        # Unplug: the virtual pad drops the usbredir connection, QEMU's
        # usb-redir device detaches from the guest port, the game's
        # GetDeviceState returns DIERR_INPUTLOST, then QEMU reconnects
        # (chardev reconnect=1) and the kernel re-enumerates the pad.
        require(r"pe-pad: waiting unplug", start=mark, what="unplug wait")
        time.sleep(0.3)
        pad_srv.drop()
        require(r"usb: disconnect port 1 addr=1", start=mark, timeout=15.0,
                what="kernel saw the gamepad unplug on the UHCI port")
        require(r"win32: dinput gamepad lost", start=mark, timeout=15.0,
                what="DirectInput reported the lost gamepad")
        require(r"pe-pad: lost hr=0x0*8007001e", start=mark, timeout=15.0,
                what="GetDeviceState returned DIERR_INPUTLOST while unplugged")
        require(r"usb: port 1 connected", start=mark, timeout=25.0,
                what="kernel saw the gamepad plugged back in")
        require(r"usb: HID gamepad ep_in=0x0*81 .*product='USB HID Gamepad' povs=1",
                start=mark, timeout=25.0,
                what="kernel re-enumerated the HID gamepad after replug")
        require(r"win32: dinput gamepad back", start=mark, timeout=15.0,
                what="DirectInput saw the gamepad come back")
        require(r"pe-pad: pad back", start=mark, timeout=15.0,
                what="GetDeviceState returned DI_OK again")
        pad_srv.set_input([10, 20, 30, 40, 50, 60], 0x100, 8)
        require(r"win32: dinput gamepad state x=10 y=20 z=30 rx=40 ry=50 rz=60 buttons=0x0*100 pov=-1",
                start=mark, timeout=10.0,
                what="DirectInput state after replug: new axes, button 9, hat centered")
        require(r"pe-pad: state x=2570 y=5140 z=7710 rx=10280 ry=12850 rz=15420 buttons=256 pov=-1",
                start=mark, timeout=10.0,
                what="GetDeviceState(DIJOYSTATE) after replug")
        require(r"pe-pad: report 3 ok", start=mark, what="report 3 ok")
        require(r"pe-pad: OK pad", start=mark, timeout=20.0,
                what="gamepad example: all checks passed")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="gamepad example exit=0")
        if re.search(r"pe-pad: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: HelloPad printed FAIL")
        time.sleep(0.8)
        mon.wait_frames(3, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-pad-01.png"),
                          tx, ty, tw, qd.TERM_H)
            print("  cap captures/pe-pad-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)

        print("[7] perun /apps/DoomWad.exe (E1M1 texturé, imps, portes, sons SB16, score)")
        # Park the pointer in the terminal; DoomWad captures the mouse itself
        # and turns with the relative motion.
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe --test-invulnerable --test-imps\n")
        require(r"pe-doom: start", start=mark, timeout=40.0,
                what="Doom WAD example started")
        require(r"pe-doom: wad /games/freedoom1\.wad size=28795076 lumps=3163",
                start=mark, timeout=90.0,
                what="real Freedoom1 WAD read through CreateFileA/ReadFile")
        require(r"pe-doom: map E1M1 vertices=1196 linedefs=1175 sidedefs=1829 "
                r"sectors=182 start=-416,256,0", start=mark, timeout=90.0,
                what="E1M1 lumps parsed: vertices/linedefs/sidedefs/sectors")
        m = require(r"pe-doom: textures patches=(\d+) real=(\d+) fallback=(\d+)",
                    start=mark, timeout=60.0,
                    what="wall textures composed from TEXTURE1/PNAMES/patches")
        if int(m.group(2)) < 10:
            raise SystemExit("test-pe-seh: DoomWad used too few real wall textures (%s)"
                             % m.group(2))
        print("  ok  real wall textures=%s patches=%s fallback=%s"
              % (m.group(2), m.group(1), m.group(3)))
        m = require(r"pe-doom: flats real=(\d+) fallback=(\d+)", start=mark,
                    timeout=60.0,
                    what="floors and ceilings textured from the WAD F_START..F_END flats")
        if int(m.group(1)) < 4:
            raise SystemExit("test-pe-seh: DoomWad used too few real flats (%s)"
                             % m.group(1))
        print("  ok  textured flats real=%s fallback=%s" % (m.group(1), m.group(2)))
        require(r"pe-doom: doors n=20", start=mark, timeout=10.0,
                what="20 closed door sectors found in E1M1")
        require(r"pe-doom: monsters imps=18", start=mark, timeout=10.0,
                what="18 imps (THINGS type 3001) loaded from E1M1")
        require(r"pe-doom: pickups clips=3", start=mark, timeout=10.0,
                what="3 ammo clips (THINGS type 2007) loaded from E1M1")
        require(r"pe-doom: scores file none", start=mark, timeout=10.0,
                what="no scores.ini on the blank disk yet")
        require(r"pe-doom: scores loaded doom=0", start=mark, timeout=10.0,
                what="Doom high score starts at 0")
        require(r"audio: SB16 DSP \d+\.\d+ ready at 0x220", start=0, timeout=5.0,
                what="SB16 DSP ready at 0x220 (QEMU -device sb16)")
        require(r"pe-doom: window 480x300", start=mark, timeout=30.0,
                what="GDI window created")
        require(r"pe-doom: OK doom", start=mark, timeout=60.0,
                what="first raycaster frame rendered")
        require(r"pe-doom: hud health=100 armor=0 ammo=50", start=mark, timeout=10.0,
                what="GDI HUD shows HEALTH 100 and AMMO 50")
        require(r"pe-doom: pos x=-416 y=256 angle=0 frame=\d+", start=mark,
                timeout=30.0, what="player at the E1M1 start")

        def doom_pos(since=None):
            # Last logged player position/angle (x, y, angle degrees).
            xs = re.findall(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=\d+",
                            log_text()[mark if since is None else since:])
            if not xs:
                return None
            x, y, a = xs[-1]
            return int(x), int(y), int(a)

        _pos_rx = re.compile(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=(\d+)")

        def doom_turn(target):
            # Turn the camera to `target` degrees using the logged angle.
            # The position log comes every 5 frames: wait for a fresh line
            # after each move, and settle (angle unchanged for 0.3 s) because
            # QEMU splits one relative move into several events. Steps are
            # capped at 20 mouse units; the gain (degrees per unit) is
            # learned from the observed turns.
            gain = 0.63
            ps0 = _pos_rx.findall(log_text()[mark:])
            if ps0:
                a0 = int(ps0[-1][2])
                d0 = ((target - a0 + 180) % 360) - 180
                if abs(d0) > 20:
                    # Coarse turn with the LEFT/RIGHT arrow keys: the mouse
                    # is clamped to 20 units per frame, the keys are not.
                    kname = "right" if d0 > 0 else "left"
                    mon.qmp.key_event(kname, True)
                    t0 = time.time()
                    while time.time() - t0 < 4.0:
                        time.sleep(0.1)
                        qs = _pos_rx.findall(log_text()[mark:])
                        if not qs:
                            continue
                        a2 = int(qs[-1][2])
                        d2 = ((target - a2 + 180) % 360) - 180
                        if abs(d2) <= 10 or (d2 > 0) != (d0 > 0):
                            break
                    mon.qmp.key_event(kname, False)
                    time.sleep(0.2)
            for _ in range(18):
                ps = _pos_rx.findall(log_text()[mark:])
                if not ps:
                    time.sleep(0.2)
                    continue
                x, y, a, f0 = map(int, ps[-1])
                delta = ((target - a + 180) % 360) - 180
                if abs(delta) <= 1:
                    return x, y, a
                dx = int(round(delta / gain))
                if dx > 20:
                    dx = 20
                if dx < -20:
                    dx = -20
                if dx == 0:
                    dx = 1 if delta > 0 else -1
                mon.move_rel(dx, 0)
                q = None
                last_a = None
                last_f = f0
                deadline = time.time() + 2.5
                while time.time() < deadline:
                    time.sleep(0.12)
                    qs = _pos_rx.findall(log_text()[mark:])
                    if not qs:
                        continue
                    qx, qy, qa, qf = map(int, qs[-1])
                    if qf <= last_f:
                        continue
                    last_f = qf
                    if last_a is not None and qa == last_a:
                        q = (qx, qy, qa)
                        break
                    last_a = qa
                if q is None:
                    continue
                got = ((q[2] - a + 180) % 360) - 180
                if got != 0 and (got > 0) == (dx > 0) and abs(got) < 90:
                    g = abs(got) / abs(dx)
                    if 0.05 < g < 5.0:
                        gain = 0.5 * gain + 0.5 * g
            p = doom_pos()
            if p is None or abs(((target - p[2] + 180) % 360) - 180) > 2:
                raise SystemExit("test-pe-seh: DoomWad could not turn to %d deg "
                                 "(stuck at %s)" % (target, p))
            return p

        def doom_key_w(hold_s, what):
            ks = len(log_text())
            mon.qmp.key_event("w", True)
            require(r"pe-doom: key W down", start=ks, timeout=10.0,
                    what="DirectInput keyboard saw W pressed (%s)" % what)
            time.sleep(hold_s)
            mon.qmp.key_event("w", False)
            require(r"pe-doom: key W up", start=ks, timeout=10.0,
                    what="DirectInput keyboard saw W released (%s)" % what)

        def doom_walk_to(wx, wy, stop=16.0, what="waypoint", max_rounds=10,
                         speed=200.0):
            # Closed loop like the first Doom run: poll fresh position frames
            # while W is held so slow TCG frames never look like a block.
            prx = re.compile(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=(\d+)")
            def pos4():
                ps = prx.findall(log_text()[mark:])
                return tuple(int(v) for v in ps[-1]) if ps else None
            for _ in range(max_rounds):
                p = doom_pos()
                if p is None:
                    raise SystemExit("test-pe-seh: DoomWad printed no position")
                dist = math.hypot(wx - p[0], wy - p[1])
                if dist <= stop:
                    return p
                doom_turn(math.degrees(math.atan2(wy - p[1], wx - p[0])))
                p0 = pos4()
                if p0 is None:
                    return doom_pos()
                # The log can catch up while doom_turn() runs: use the latest
                # 4-field reading for the decision, or a stale distance would
                # make the fine tap walk past the waypoint by another step.
                cdist = math.hypot(wx - p0[0], wy - p0[1])
                if cdist <= stop:
                    return (p0[0], p0[1], p0[2])
                dist = cdist
                f0 = p0[3]
                ks = len(log_text())
                mon.qmp.key_event("w", True)
                require(r"pe-doom: key W down", start=ks, timeout=20.0,
                        what="DirectInput keyboard saw W pressed (%s)" % what)
                # The position log is written only every 5 frames (about 90
                # units at TCG speed), so stop as soon as we are near the
                # waypoint OR when a fresh line shows we passed the closest
                # point: holding W any longer would run past it to the wall.
                near = (max(stop + 8.0, 30.0) if stop < 20.0
                        else max(stop + 10.0, 50.0))
                step = max(25.0, WALK["step"])
                lead = stop + 1.9 * step
                hold = min(3.5, max(0.4, (dist - stop) / speed))
                deadline = time.time() + min(14.0, max(3.5, hold * 7.0))
                last_f = f0
                last_xy = (p0[0], p0[1])
                moved = False
                stalled = 0
                reached = False
                best = dist
                t_prev = None
                f_prev = f0
                if dist <= lead:
                    # Fine approach: tap W for a calibrated wall duration and
                    # release it BEFORE reading the next position line, so the
                    # (slow) serial log latency does not add a 180-unit drift.
                    tap = max(1.5 * WALK["dt"] / 5.0,
                              min(1.2, WALK["dt"] *
                                  max(0.0, dist - 0.5 * stop) / step))
                    mon.qmp.key_event("w", True)
                    time.sleep(tap)
                    mon.qmp.key_event("w", False)
                    require(r"pe-doom: key W up", start=ks, timeout=20.0,
                            what="DirectInput keyboard saw W released (%s)" % what)
                    settle = time.time() + 2.0
                    while time.time() < settle:
                        q = pos4()
                        if q is not None and q[3] > f0:
                            moved_now = math.hypot(q[0] - p0[0], q[1] - p0[1])
                            df = max(1, q[3] - f0)
                            if moved_now > 5.0:
                                WALK["step"] = max(30.0, moved_now * 5.0 / df)
                                WALK["dt"] = max(0.08, min(2.0, WALK["dt"] * 0.8))
                            break
                        time.sleep(0.04)
                    time.sleep(0.1)
                    q4 = pos4()
                    if q4 is not None and math.hypot(wx - q4[0], wy - q4[1]) <= near:
                        return (q4[0], q4[1], q4[2])
                    continue
                try:
                    while time.time() < deadline:
                        q = pos4()
                        if q is not None and q[3] > last_f:
                            now = time.time()
                            if t_prev is not None:
                                df = q[3] - f_prev
                                dstep = math.hypot(q[0] - last_xy[0], q[1] - last_xy[1])
                                if df > 0 and dstep > 5.0:
                                    WALK["step"] = max(30.0, min(200.0,
                                        0.6 * WALK["step"] + 0.4 * dstep * 5.0 / df))
                                    WALK["dt"] = max(0.08, min(3.0,
                                        0.6 * WALK["dt"] + 0.4 * (now - t_prev) * 5.0 / df))
                            t_prev = now
                            f_prev = q[3]
                            last_f = q[3]
                            dcur = math.hypot(wx - q[0], wy - q[1])
                            if dcur <= stop + 1.9 * WALK["step"]:
                                reached = True
                                break
                            if dcur > best + 15.0 and best <= lead + 90.0:
                                break
                            if dcur < best:
                                best = dcur
                            d = abs(q[0] - last_xy[0]) + abs(q[1] - last_xy[1])
                            if d < 2:
                                stalled += 1
                                if moved and stalled >= 2:
                                    break
                            else:
                                stalled = 0
                                moved = True
                            last_xy = (q[0], q[1])
                        time.sleep(0.04)
                finally:
                    mon.qmp.key_event("w", False)
                require(r"pe-doom: key W up", start=ks, timeout=20.0,
                        what="DirectInput keyboard saw W released (%s)" % what)
                settle = time.time() + 1.5
                while time.time() < settle:
                    q = pos4()
                    if q is not None and q[3] > last_f:
                        break
                    time.sleep(0.04)
                time.sleep(0.1)
                q = doom_pos()
                if q is not None and math.hypot(wx - q[0], wy - q[1]) <= near:
                    return q
                if reached and q is not None and math.hypot(wx - q[0], wy - q[1]) <= near + 25.0:
                    return q
                if q is not None and abs(q[0] - p[0]) + abs(q[1] - p[1]) < 3:
                    return q          # blocked by a wall, an imp or a door
            return doom_pos()

        def doom_goto(wx, wy, stop=20.0, what="waypoint", tries=5):
            # Closed-loop walk to a waypoint: doom_walk_to stops early when a
            # wall or an imp blocks the leg, so retry with a fresh reading.
            for _ in range(tries):
                p = doom_walk_to(wx, wy, stop=stop, what=what)
                if p is not None and math.hypot(wx - p[0], wy - p[1]) <= stop + 12:
                    return p
                time.sleep(0.25)
            raise SystemExit("test-pe-seh: DoomWad did not reach (%d,%d) (%s, pos %s)"
                             % (wx, wy, what, doom_pos()))

        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        # Raise the Doom window (title bar click) so the capture shows the
        # game. The click is global for DirectInput: it also fires one round
        # and the pointer motion spins the camera, so re-aim before shooting.
        click_left_until(mon, r"pe-doom: fire ammo=49\b", start=mark,
                         timeout=20.0, hold=2.5,
                         what="window-raise click fired one round (ammo 50 -> 49)")
        shots = 1
        require(r"pe-doom: sound DSPISTOL\b", start=mark, timeout=10.0,
                what="firing played the WAD DSPISTOL sound")
        require(r"win32: PlaySoundA memory wav=\d+ rate=\d+", start=mark,
                timeout=10.0, what="winmm PlaySoundA decoded the in-memory WAV")
        require(r"(?s)win32: PlaySoundA memory .{0,240}-> ok", start=mark,
                timeout=10.0, what="winmm PlaySoundA queued it on the SB16")
        require(r"audio: pcm start \d+ bytes at 22050 Hz through SB16 DMA",
                start=mark, timeout=10.0,
                what="SB16 DMA really started the pistol sound")
        # Move the pointer off the title bar and into the game view: two
        # clicks on the title bar are a double-click (maximise) for the WM,
        # and the firing clicks below must land in the client area.
        # Start the log window BEFORE the move: if the camera is already at
        # angle 0 or 1, doom_turn(0) returns without sending another mouse
        # packet and the mouse dx line is the one from this move_rel.
        mstart = len(log_text())
        mon.move_rel(-140, 120)
        time.sleep(0.3)
        doom_turn(0)
        require(r"pe-doom: mouse dx=", start=mstart, timeout=10.0,
                what="DirectInput mouse turned the camera back to angle 0")
        print("  ok  mouse turned the camera (pos x=%d y=%d angle=%d)"
              % doom_pos()[:3])
        time.sleep(0.3)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-01.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # No door near the spawn: SPACE logs door none.
        zstart = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=zstart, timeout=10.0,
                what="SPACE pressed at the spawn (no door nearby)")
        require(r"pe-doom: door none", start=zstart, timeout=10.0,
                what="SPACE away from any door logs door none")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=zstart, timeout=10.0,
                what="SPACE released")

        def doom_imp(since=None):
            # Last logged position/distance of the nearest living imp.
            xs = re.findall(r"pe-doom: imp x=(-?\d+) y=(-?\d+) d=(\d+)",
                            log_text()[mark if since is None else since:])
            if not xs:
                return None
            x, y, d = xs[-1]
            return int(x), int(y), int(d)

        def doom_aim_at_imp(max_turns=4, tol=1.5):
            # Re-aim at the moving imp from the last logged imp/player lines.
            for _ in range(max_turns):
                p = doom_pos()
                im = doom_imp()
                if p is None or im is None:
                    return p
                ang = math.degrees(math.atan2(im[1] - p[1], im[0] - p[0]))
                doom_turn(ang)
                q = doom_pos()
                if q is None:
                    return p
                cur = math.degrees(math.atan2(im[1] - q[1], im[0] - q[0]))
                if abs(((cur - q[2] + 180) % 360) - 180) <= tol:
                    return q
            return doom_pos()

        # Walk down the start corridor: the imp at (800,400) sees the player
        # and chases them (~70 u/s, simple steer toward the player); the
        # nearest-imp log shows the distance shrinking until it is adjacent.
        doom_walk_to(222, 256, what="toward the first imp")
        deadline = time.time() + 50.0
        shot_chase = False
        while time.time() < deadline:
            im = doom_imp(mark)
            if im is not None and im[2] <= 180 and not shot_chase:
                shot_chase = True
                try:
                    shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-02.png"),
                                  130, 44, 560, 420)
                    print("  cap captures/pe-doom-02.png")
                except Exception as e:  # noqa: BLE001
                    print("  (capture failed: %s)" % e)
                continue
            if im is not None and im[2] <= 40:
                break
            time.sleep(0.25)
        vals = [int(d) for d in re.findall(
            r"pe-doom: imp x=-?\d+ y=-?\d+ d=(\d+)", log_text()[mark:])]
        # The imp walks straight at the player until it is adjacent (d = 30):
        # stop at the first arrival, then keep the descent that leads to it
        # (once adjacent the imp circles, so the samples bounce 30, 52, 30).
        first = next((i for i, v in enumerate(vals) if v <= 40), None)
        # The imp circles once adjacent, and a slow TCG frame can bounce the
        # distance while the player is still closing in: accept any sequence
        # of at least 8 samples that fell from 200+ units to adjacency.
        if (first is None or first < 7
                or max(vals[:first + 1]) < vals[first] + 200):
            raise SystemExit("test-pe-seh: DoomWad imp did not chase the player "
                             "(d %s)" % vals[-10:])
        print("  ok  an imp chased the player: nearest imp distance %d -> %d "
              "(%d samples)" % (vals[0], vals[first], first + 1))
        require(r"pe-doom: imp fire", start=mark, timeout=10.0,
                what="an imp in line of sight threw a fireball")
        require(r"pe-doom: sound DSFIRSHT\b", start=mark, timeout=5.0,
                what="imp attack played DSFIRSHT from the WAD")
        m = require(r"pe-doom: hurt dmg=10 health=(\d+)", start=mark,
                    timeout=30.0, what="an imp fireball hit the player and lowered health")
        health_hit = int(m.group(1))
        if health_hit >= 100:
            raise SystemExit("test-pe-seh: DoomWad health did not drop (%d)" % health_hit)
        require(r"pe-doom: hud health=%d armor=0 ammo=49\b" % health_hit, start=mark,
                timeout=10.0, what="GDI HUD health follows the damage (%d)" % health_hit)
        require(r"pe-doom: sound DSPLPAIN\b", start=mark, timeout=10.0,
                what="player pain sound DSPLPAIN from the WAD")
        # The imp is adjacent (d <= 40): walking into it is blocked.
        bstart = len(log_text())
        for _ in range(4):
            p = doom_pos()
            im = doom_imp()
            if p is None or im is None:
                break
            doom_turn(math.degrees(math.atan2(im[1] - p[1], im[0] - p[0])))
            doom_key_w(0.5, "into the adjacent imp")
            if re.search(r"pe-doom: blocked imp", log_text()[bstart:]):
                break
        require(r"pe-doom: blocked imp", start=bstart, timeout=5.0,
                what="the adjacent imp blocks the player's movement (idle imp stops W)")
        # Medikit (THINGS 2012 at (32,480), in the alcove north of the start
        # corridor): only picked up when health is below 100, so run to it now
        # while the imp's fireball has lowered health. The imp follows slowly.
        mstart_med = len(log_text())
        doom_goto(20, 256, stop=30.0, what="back down the corridor to the alcove")
        # The imp can reach the alcove first and stand between the player and
        # (32,472) (adjacent, d=30, "blocked imp"): the medikit is picked up
        # from within 24 of (32,480), so being 22 from the waypoint is enough.
        doom_goto(32, 472, stop=14.0, what="the medikit alcove")
        mm = require(r"pe-doom: pickup medikit health=(\d+)\b", start=mstart_med,
                     timeout=12.0,
                     what="the medikit at (32,480) was picked up (health < 100)")
        med_health = int(mm.group(1))
        if med_health > 100 or med_health < health_hit - 60:
            raise SystemExit("test-pe-seh: medikit gave health=%d (was %d before)"
                             % (med_health, health_hit))
        require(r"pe-doom: hud health=%d armor=0 ammo=49\b" % med_health,
                start=mstart_med, timeout=10.0,
                what="HUD shows HEALTH %d after the medikit (+25, capped at 100)" % med_health)
        print("  ok  medikit picked up: health %d -> %d" % (health_hit, med_health))
        # The imp followed the player to the alcove (it blocks the exit) and
        # keeps firing: stand still without firing until it kills the player
        # for real (10 hits of 10), the death screen is drawn, then the scene
        # restarts at the start.
        dmark = len(log_text())
        require(r"pe-doom: dead score=0\b", start=dmark, timeout=150.0,
                what="the imp killed the player (health 0 -> dead score=0)")
        require(r"pe-doom: death screen score=0 hi=0\b", start=dmark, timeout=10.0,
                what="death screen drawn with SCORE 0 and HI 0")
        # Let the guest paint the death frame before the screendump.
        time.sleep(0.15)
        mon.wait_frames(2, timeout=3)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-03.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-03.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        require(r"pe-doom: restart health=100 ammo=50\b", start=dmark, timeout=15.0,
                what="scene restarted in place after the death screen (health 100, ammo 50)")
        require(r"pe-doom: hud health=100 armor=0 ammo=50\b", start=dmark, timeout=10.0,
                what="HUD back to HEALTH 100 AMMO 50 after the restart")
        require(r"pe-doom: pos x=-416 y=256 angle=0 frame=\d+", start=dmark,
                timeout=15.0, what="player back at the E1M1 start after the restart")
        rmark = len(log_text())
        shots = 0                      # the restart refilled the ammo to 50
        # After the restart: walk down the corridor again and kill the chasing
        # imp from range (25 damage per shot, 60 hp): it leaves a corpse and
        # +100 score.
        doom_walk_to(222, 256, what="toward the chasing imp")
        deadline = time.time() + 90.0
        while time.time() < deadline:
            im = doom_imp(dmark)
            if im is not None and im[2] <= 550:
                break
            time.sleep(0.25)
        im = doom_imp(dmark)
        if im is None or im[2] > 550:
            raise SystemExit("test-pe-seh: DoomWad imp did not chase after the "
                             "restart (imp %s)" % (im,))
        print("  ok  imp chasing again after the restart (imp %s)" % (im,))
        time.sleep(0.2)
        doom_aim_at_imp()
        print("  ok  aimed at the chasing imp (now %s, imp %s)"
              % (doom_pos(), doom_imp()))
        mstart = len(log_text())
        for n in range(3):
            doom_aim_at_imp()
            shots += 1
            click_left_until(mon, r"pe-doom: fire ammo=%d\b" % (50 - shots),
                             start=mstart, timeout=20.0, hold=2.5,
                             what="shot %d fired (ammo %d -> %d)"
                             % (n + 1, 51 - shots, 50 - shots))
            time.sleep(0.2)
        require(r"pe-doom: hit imp hp=35\b", start=mstart, timeout=10.0,
                what="first shot hit the imp (hp 60 -> 35)")
        require(r"pe-doom: hit imp hp=10\b", start=mstart, timeout=10.0,
                what="second shot hit the imp (hp 35 -> 10)")
        require(r"pe-doom: kill imp score=100\b", start=mstart, timeout=10.0,
                what="third shot killed the imp (+100 score)")
        require(r"pe-doom: corpse x=-?\d+ y=-?\d+", start=mstart, timeout=10.0,
                what="the dead imp left a corpse in the level")
        require(r"pe-doom: sound DSPODTH1\b", start=mstart, timeout=10.0,
                what="imp death sound DSPODTH1 from the WAD")
        require(r"pe-doom: score 100 hi 100\b", start=mstart, timeout=10.0,
                what="score 100 became the high score (HI 100)")
        time.sleep(0.4)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-05.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-05.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # Door: walk to (832,256), turn +90 deg (+y) and walk up to the closed
        # door leaf at y=512 (midpoint (832,512), texture AQDOOR02). Firing a
        # shot and pressing SPACE right away overlaps DSPISTOL and DSDOROPN on
        # the SB16 (audio: pcm mix voices=2: one DMA stream, two voices mixed).
        doom_walk_to(832, 256, what="hallway toward the door")
        doom_turn(90)
        # Stop ~50 units before the door (still within the 80 units the SPACE
        # open needs) so the capture shows the whole leaf and the room under it.
        p = doom_goto(832, 464, stop=18.0, what="near the closed door")
        if p is None or math.hypot(832 - p[0], 512 - p[1]) > 80:
            raise SystemExit("test-pe-seh: DoomWad player is not within range of "
                             "the door (pos %s)" % (p,))
        print("  ok  standing at the closed door (pos x=%d y=%d)" % p[:2])
        # Arrow keys (E0-prefixed PS/2 scancodes -> DIK_LEFT 0xCB /
        # DIK_RIGHT 0xCD through DirectInput8): turn the camera.
        def doom_last_angle(since):
            aa = re.findall(r"pe-doom: pos x=-?\d+ y=-?\d+ angle=(-?\d+) frame=\d+",
                            log_text()[since:])
            return int(aa[-1]) if aa else None

        for keyname, want_sign in (("left", 1), ("right", -1)):
            a_before = doom_last_angle(mark)
            kstart = len(log_text())
            mon.qmp.key_event(keyname, True)
            require(r"pe-doom: key %s down" % keyname.upper(), start=kstart,
                    timeout=10.0, what="DirectInput keyboard saw %s pressed"
                    % keyname.upper())
            time.sleep(0.8)
            mon.qmp.key_event(keyname, False)
            require(r"pe-doom: key %s up" % keyname.upper(), start=kstart,
                    timeout=10.0, what="%s released" % keyname.upper())
            turned_arrow = False
            deadline = time.time() + 15.0
            while time.time() < deadline and not turned_arrow:
                a_now = doom_last_angle(kstart)
                if a_now is not None and a_before is not None and a_now != a_before:
                    turned_arrow = True
                    break
                time.sleep(0.2)
            if not turned_arrow:
                raise SystemExit("test-pe-seh: DoomWad angle did not change with %s arrow"
                                 % keyname.upper())
            print("  ok  %s arrow turned the camera (angle %d -> %s)"
                  % (keyname.upper(), a_before, doom_last_angle(kstart)))
        dstart = len(log_text())
        shots += 1
        click_left_until(mon, r"pe-doom: fire ammo=%d\b" % (50 - shots),
                         start=dstart, timeout=20.0, hold=2.5, settle=0.03,
                         what="one shot fired at the door (ammo %d -> %d)"
                         % (51 - shots, 50 - shots))
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=dstart, timeout=10.0,
                what="DirectInput keyboard saw SPACE pressed")
        require(r"pe-doom: door open tag=0", start=dstart, timeout=10.0,
                what="SPACE started opening the nearby door (tag 0)")
        require(r"pe-doom: sound DSDOROPN\b", start=dstart, timeout=5.0,
                what="door opening played DSDOROPN from the WAD")
        require(r"audio: pcm mix voices=2 len=\d+ rate=\d+ left=\d+ out_rate=\d+",
                start=dstart, timeout=5.0,
                what="DSDOROPN mixed with the still-playing pistol shot (2 voices on the SB16)")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=dstart, timeout=10.0,
                what="SPACE released")
        time.sleep(0.1)
        mon.wait_frames(1, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-04.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-04.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # The leaf slides up from the floor: the player passes under it as soon
        # as the opening is high enough (h >= 56, ~0.3 s after SPACE), before
        # the fully-open log at 0.8 s.
        p = doom_walk_to(832, 620, what="under the rising door")
        require(r"pe-doom: door fully open tag=0", start=dstart, timeout=10.0,
                what="door finished opening (0.8 s)")
        if p is None or p[1] < 560:
            raise SystemExit("test-pe-seh: DoomWad player did not walk under the "
                             "opened door (pos %s)" % (p,))
        through = False
        deadline = time.time() + 8.0
        while time.time() < deadline and not through:
            for mm in re.finditer(r"pe-doom: pos x=-?\d+ y=(-?\d+) angle=-?\d+ frame=\d+",
                                  log_text()[dstart:]):
                if int(mm.group(1)) >= 550:
                    through = True
                    break
            if not through:
                time.sleep(0.2)
        if not through:
            raise SystemExit("test-pe-seh: DoomWad player did not walk through the "
                             "opened door (pos %s)" % (doom_pos(),))
        print("  ok  player walked under the opened door (pos x=%d y=%d)"
              % doom_pos()[:2])
        # Straight back under the door and down the corridor, far from the
        # doorway: the north room imps reach the doorway in about 5 s, and the
        # door closes behind the player once out of the doorway.
        doom_walk_to(832, 300, what="back down the corridor under the door")
        # Close after the hold delay (~4 s + 0.8 s): the door closes again once
        # the player is out of the doorway.
        require(r"pe-doom: door closing tag=0", start=dstart, timeout=35.0,
                what="door started closing after the open hold delay (~4 s)")
        require(r"pe-doom: sound DSDORCLS\b", start=dstart, timeout=5.0,
                what="door closing played DSDORCLS from the WAD")
        require(r"pe-doom: door closed tag=0", start=dstart, timeout=10.0,
                what="door fully closed again (leaf back at the floor)")
        if re.search(r"pe-doom: dead score=", log_text()[rmark:]):
            raise SystemExit("test-pe-seh: DoomWad player died again after the restart")

        mstart = len(log_text())
        mon.qmp.key_event("f12", True)
        require(r"pe-doom: key F12 down", start=mstart, timeout=10.0,
                what="F12 pressed")
        mon.qmp.key_event("f12", False)
        require(r"pe-doom: scores saved doom=100\b", start=mstart, timeout=15.0,
                what="high score 100 written to D:/scores.ini")
        require(r"pe-doom: exit frames=\d+ x=-?\d+ y=-?\d+ angle=-?\d+", start=mstart,
                timeout=15.0, what="DoomWad exited on F12 with its final position")
        require(r"pe: exit=0", start=mstart, timeout=40.0, what="DoomWad exit=0")
        if re.search(r"pe-doom: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad printed FAIL")
        SAVED["doom"] = 100

        # The kernel keyboard decoder also feeds the terminal's character
        # ring, so keys pressed in a game can leave stray characters on the
        # shell line once the game exits: flush that line with an Enter.
        def flush_shell():
            time.sleep(0.4)
            mon.qmp.key_event("ret", True)
            time.sleep(0.1)
            mon.qmp.key_event("ret", False)
            time.sleep(0.6)

        print("[7b] perun /apps/DoomWad.exe (lot 9 : fusil a pompe, 1/2, cartouches, armure, medikit, sortie E1M1 -> E1M2)")
        flush_shell()
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe --test-lot10a\n")
        require(r"pe-doom: start", start=mark, timeout=40.0,
                what="DoomWad started for the lot 9 run")
        require(r"pe-doom: wad /games/freedoom1\.wad size=28795076 lumps=3163", start=mark,
                timeout=90.0, what="Freedoom1 WAD read again")
        require(r"pe-doom: map E1M1 vertices=1196 linedefs=1175 sidedefs=1829 "
                r"sectors=182 start=-416,256,0", start=mark, timeout=90.0,
                what="fresh E1M1 loaded")
        require(r"pe-doom: pickups clips=3 medikits=5 stimpacks=6 armors=24 shotguns=4 shells=23",
                start=mark, timeout=30.0,
                what="E1M1 pickups: 3 clips, 5 medikits, 6 stimpacks, 24 armors, 4 shotguns, 23 shells")
        require(r"pe-doom: scores loaded doom=100\b", start=mark, timeout=10.0,
                what="high score 100 reloaded from D:/scores.ini")
        require(r"pe-doom: OK doom", start=mark, timeout=60.0,
                what="first frame of the lot 9 run")
        require(r"pe-doom: hud health=100 armor=0 ammo=50 shells=0 weapon=pistol score=0 hi=100\b",
                start=mark, timeout=10.0,
                what="HUD starts at HEALTH 100 ARMOR 0 AMMO 50 SHELLS 0 PISTOL SCORE 0 HI 100")

        def doom_fetch(wx, wy, rx, since, what, tries=6):
            # Walk over an item; success is the pickup log line (the logged
            # position is up to 5 frames old, so the walker may stop a little
            # past the item or be blocked by an imp, then it tries again).
            for _ in range(tries):
                if re.search(rx, log_text()[since:]):
                    return
                doom_walk_to(wx, wy, stop=10.0, what=what)
                time.sleep(0.3)
            if re.search(rx, log_text()[since:]):
                return
            raise SystemExit("test-pe-seh: DoomWad did not pick up %s (pos %s)"
                             % (what, doom_pos()))

        def doom_kills():
            # Imps killed since the start of this run (each one gives +100).
            return len(re.findall(r"pe-doom: kill imp score=\d+", log_text()[mark:]))

        def doom_pistol_kill(since, ammo, what, wait_s, timeout=15.0):
            # The [7] kill from range: the nearest imp is at 550 or less, then
            # 3 aimed pistol shots (25 damage against 60 hp). Aiming works at
            # range because the imp walks straight at the player and the
            # 0.5 s old position log still points inside the 6 degree cone.
            t0 = time.time()
            im = None
            while time.time() - t0 < wait_s:
                im = doom_imp(since)
                if im is not None and im[2] <= 550:
                    break
                time.sleep(0.2)
            im = doom_imp(since)
            if im is None or im[2] > 550:
                return ammo, False
            kb = doom_kills()
            k0 = len(log_text())
            for n in range(3):
                doom_aim_at_imp()
                ammo += 1
                click_left_until(mon, r"pe-doom: fire ammo=%d\b" % (50 - ammo),
                                 start=k0, timeout=20.0, hold=2.5,
                                 what="pistol shot %d fired at %s (ammo %d -> %d, "
                                 "imp d=%d)" % (n + 1, what, 51 - ammo, 50 - ammo,
                                                im[2]))
                time.sleep(0.2)
            require(r"pe-doom: kill imp score=%d\b" % (100 * (kb + 1)), start=k0,
                    timeout=timeout,
                    what="%s was killed by the 3 pistol shots (+100 score -> %d)"
                    % (what, 100 * (kb + 1)))
            return ammo, True

        # Park the pointer in the Doom view: left clicks are global for
        # DirectInput and fire one shot.
        mon.move_to(260, 194)
        time.sleep(0.3)
        doom_turn(0)
        # Bookkeeping for the whole lot 9 run: every pistol round and every
        # shotgun shell fired (the HUD counters follow them exactly) and the
        # weapon in hand.
        state = {"pistol": 0, "shells": 0, "armed": "pistol"}

        def doom_shoot(since, what):
            # Aim at the nearest logged imp and fire one round of the weapon
            # in hand (pistol: 25 damage, 1 round; shotgun: 7 pellets of 8).
            im = doom_imp(since)
            if im is None:
                return False
            doom_aim_at_imp()
            k = len(log_text())
            if state["armed"] == "pistol":
                state["pistol"] += 1
                click_left_until(mon, r"pe-doom: fire ammo=%d\b"
                                 % (50 - ammo9 - state["pistol"]),
                                 start=k, timeout=20.0, hold=2.5,
                                 what="%s (pistol shot at d=%d, ammo %d -> %d)"
                                 % (what, im[2], 51 - ammo9 - state["pistol"],
                                    50 - ammo9 - state["pistol"]))
            else:
                state["shells"] += 1
                click_left_until(mon, r"pe-doom: fire shotgun shells=%d\b"
                                 % (20 - state["shells"]),
                                 start=k, timeout=20.0, hold=2.5,
                                 what="%s (shotgun blast %d at d=%d, shells %d -> %d)"
                                 % (what, state["shells"], im[2], 21 - state["shells"],
                                    20 - state["shells"]))
            time.sleep(0.2)
            return True

        def doom_sweep(rng=200.0):
            # Shoot the imps that come within rng while travelling: an imp
            # that reaches the player blocks the walker and kills him at
            # point blank, so it is shot before it gets there.
            im = doom_imp()
            if im is None or im[2] > rng:
                return
            if state["armed"] != "pistol" and 20 - state["shells"] <= 2:
                return
            if state["armed"] == "pistol" and im[2] <= 150:
                return                  # close imps: the shotgun loop handles them
            doom_shoot(None, "an imp in the way")

        def doom_run(wx, wy, what, stop=12.0, rounds=18):
            # Closed-loop travel: walk toward the waypoint; when an imp stands
            # in the way the walker stops, the sweep shoots it, then go on.
            for _ in range(rounds):
                p = doom_pos()
                if p is not None and math.hypot(wx - p[0], wy - p[1]) <= stop + 12:
                    return p
                if re.search(r"pe-doom: dead score=", log_text()[mark:]):
                    raise SystemExit("test-pe-seh: DoomWad player died during the "
                                     "lot 9 run (%s)" % what)
                doom_sweep()
                doom_walk_to(wx, wy, stop=stop, what=what, max_rounds=2)
                time.sleep(0.15)
            raise SystemExit("test-pe-seh: DoomWad did not reach (%d,%d) (%s, pos %s)"
                             % (wx, wy, what, doom_pos()))

        def doom_fetch_run(wx, wy, rx, since, what, tries=10):
            # Like doom_fetch, with the sweep: imps that come close while
            # walking over an item are shot first.
            for _ in range(tries):
                if re.search(rx, log_text()[since:]):
                    return
                doom_sweep()
                doom_walk_to(wx, wy, stop=10.0, what=what, max_rounds=2)
                time.sleep(0.3)
            if re.search(rx, log_text()[since:]):
                return
            raise SystemExit("test-pe-seh: DoomWad did not pick up %s (pos %s)"
                             % (what, doom_pos()))

        def doom_health():
            hs = re.findall(r"pe-doom: hud health=(\d+) armor=\d+ ammo=\d+",
                            log_text()[mark:])
            return int(hs[-1]) if hs else 100

        # 1. Corridor imp (800,400): killed from range (ammo 50 -> 47).
        pmark = len(log_text())
        doom_goto(222, 256, stop=20.0, what="toward the corridor imp")
        ammo9, ok = doom_pistol_kill(pmark, 0, "the corridor imp", 40.0)
        if not ok:
            raise SystemExit("test-pe-seh: DoomWad corridor imp did not show up (imp %s)"
                             % (doom_imp(pmark),))
        # 1b. Before the armor room: if the corridor imp hurt the player, go
        # back to the medikit of the alcove (32,480) and come back to 100.
        if doom_health() < 100:
            mmed = len(log_text())
            doom_goto(20, 256, stop=24.0, what="back down the corridor to the alcove")
            doom_goto(32, 472, stop=14.0, what="the medikit alcove")
            require(r"pe-doom: pickup medikit health=100\b", start=mmed, timeout=10.0,
                    what="the medikit at (32,480) raised health back to 100")
            require(r"pe-doom: hud health=100 armor=0 ammo=%d\b" % (50 - ammo9), start=mmed,
                    timeout=10.0, what="HUD health 100 after the medikit (before the armor room)")
            print("  ok  health back to 100 with the medikit before the armor room")
            doom_goto(20, 256, stop=24.0, what="back to the start corridor")
        # 2. Main door, then the shotgun (816,624) just past it.
        doom_goto(832, 256, what="hallway toward the door")
        doom_turn(90)
        doom_goto(832, 455, stop=14.0, what="at the closed main door")
        def doom_door(tag_pat, name, pts, tries=3):
            """SPACE on a door; if the game says none is in range, step closer
            and retry (up to `tries`), logging each attempt."""
            for k in range(tries):
                zs = len(log_text())
                mon.qmp.key_event("spc", True)
                require(r"pe-doom: key SPACE down", start=zs, timeout=10.0,
                        what="SPACE at %s (try %d)" % (name, k + 1))
                mon.qmp.key_event("spc", False)
                require(r"pe-doom: key SPACE up", start=zs, timeout=10.0, what="SPACE released")
                end = time.time() + 4.0
                while time.time() < end:
                    t = log_text()[zs:]
                    if re.search(r"pe-doom: door open tag=" + tag_pat, t):
                        print("  ok  %s opened (try %d)" % (name, k + 1))
                        return zs
                    if re.search(r"pe-doom: door none", t):
                        break
                    time.sleep(0.1)
                if k + 1 < tries:
                    nx, ny = pts[k + 1]
                    print("  note: %s not in range on try %d, stepping to (%d,%d)"
                          % (name, k + 1, nx, ny))
                    doom_goto(nx, ny, stop=4.0, what="closer to %s" % name)
            raise SystemExit("test-pe-seh: %s did not open after %d tries" % (name, tries))
        zs = doom_door(r"0", "the main door", [(832, 455), (832, 462), (832, 468)])
        time.sleep(0.35)               # leaf high enough to walk under
        doom_fetch_run(816, 624, r"pe-doom: pickup shotgun", pmark,
                       "the shotgun at (816,624) past the door")
        require(r"pe-doom: pickup shotgun", start=pmark, timeout=8.0,
                what="the shotgun at (816,624) was picked up just past the door")
        ok = False   # no fight in the open: straight to door 48 below
        # 3. Armor door 48 (midpoints (560,712)/(544,712)): the green armor
        # (516,712) sets armor to 100, the shell box (472,712) gives 20 shells.
        doom_run(600, 728, "in front of the armor door", stop=10.0)
        zs = doom_door(r"\d+", "the armor door", [(600, 728), (584, 720), (570, 714)])
        time.sleep(0.40)
        # No line of sight from the door to the imp at (544,804): the room is
        # cleaned from inside, with the shotgun (step 6), never with the
        # pistol at close range (aim on a 0.5 s old log misses a moving imp).
        doom_fetch_run(516, 712, r"pe-doom: pickup armor armor=100\b", pmark,
                       "the green armor at (516,712)")
        ma = require(r"pe-doom: pickup armor armor=(\d+)\b", start=pmark, timeout=8.0,
                     what="the green armor at (516,712) was picked up")
        if int(ma.group(1)) != 100:
            raise SystemExit("test-pe-seh: green armor gave armor=%s, expected 100"
                             % ma.group(1))
        require(r"pe-doom: hud health=\d+ armor=100 ammo=%d shells=0 weapon=pistol\b"
                % (50 - ammo9 - state["pistol"]), start=pmark, timeout=10.0,
                what="HUD shows ARMOR 100")
        doom_fetch_run(472, 712, r"pe-doom: pickup shells shells=", pmark,
                       "the shell box at (472,712)")
        ms = require(r"pe-doom: pickup shells shells=(\d+)\b", start=pmark, timeout=8.0,
                     what="the shell box at (472,712) was picked up")
        if int(ms.group(1)) != 20:
            raise SystemExit("test-pe-seh: shell box gave shells=%s, expected 20"
                             % ms.group(1))
        require(r"pe-doom: hud health=\d+ armor=\d+ ammo=%d shells=20 weapon=pistol\b"
                % (50 - ammo9 - state["pistol"]), start=pmark, timeout=10.0,
                what="HUD shows SHELLS 20")
        # 4. Weapon switch 3 -> 1 -> 3: both ways, the HUD follows.
        kstart = len(log_text())
        mon.qmp.key_event("3", True)
        require(r"pe-doom: key 3 down", start=kstart, timeout=10.0, what="3 pressed")
        require(r"pe-doom: weapon shotgun", start=kstart, timeout=10.0,
                what="key 3 selected the shotgun")
        state["armed"] = "shotgun"
        require(r"pe-doom: hud health=\d+ armor=\d+ ammo=%d shells=20 weapon=shotgun\b"
                % (50 - ammo9 - state["pistol"]), start=kstart, timeout=10.0,
                what="HUD shows weapon=shotgun after key 3")
        mon.qmp.key_event("3", False)
        require(r"pe-doom: key 3 up", start=kstart, timeout=10.0, what="3 released")
        kstart = len(log_text())
        mon.qmp.key_event("1", True)
        require(r"pe-doom: key 1 down", start=kstart, timeout=10.0, what="1 pressed")
        require(r"pe-doom: weapon pistol", start=kstart, timeout=10.0,
                what="key 1 selected the pistol (switch back the other way)")
        state["armed"] = "pistol"
        require(r"pe-doom: hud health=\d+ armor=\d+ ammo=%d shells=20 weapon=pistol\b"
                % (50 - ammo9 - state["pistol"]), start=kstart, timeout=10.0,
                what="HUD shows weapon=pistol after key 1")
        mon.qmp.key_event("1", False)
        require(r"pe-doom: key 1 up", start=kstart, timeout=10.0, what="1 released")
        kstart = len(log_text())
        mon.qmp.key_event("3", True)
        require(r"pe-doom: key 3 down", start=kstart, timeout=10.0, what="3 pressed again")
        require(r"pe-doom: weapon shotgun", start=kstart, timeout=10.0,
                what="key 3 selected the shotgun again")
        state["armed"] = "shotgun"
        mon.qmp.key_event("3", False)
        require(r"pe-doom: key 3 up", start=kstart, timeout=10.0, what="3 released again")
        # 5. One shotgun blast into the room wall (facing west): 7 pellets, 1 shell.
        doom_turn(180)
        fstart = len(log_text())
        state["shells"] += 1
        click_left_until(mon, r"pe-doom: fire shotgun shells=%d\b"
                         % (20 - state["shells"]),
                         start=fstart, timeout=20.0, hold=2.5, settle=0.03,
                         what="shotgun blast spent one shell (20 -> 19)")
        # 6. Imps that followed the player into the armor room block the way
        # out: shoot the ones that come close (d <= 110) with the shotgun
        # (7 pellets of 8 damage against 60 hp: two blasts each), then wait
        # 2.5 s without a close imp.
        kval = len(log_text())
        quiet = time.time()
        while state["shells"] < 7:
            im = doom_imp(kval)
            if im is not None and im[2] <= 110:
                quiet = time.time()
                doom_shoot(kval, "an imp in the armor room")
            elif time.time() - quiet > 2.5:
                break
            else:
                time.sleep(0.1)
        if re.search(r"pe-doom: dead score=", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad player died during the lot 9 run")
        # 7. Open the armor door again from the west side and run for the
        # exit: door 34 (midpoints (560,1024)/(528,1024)), the west corridor
        # (medikit (464,1232) on the way) and the armor bonus (32,1440).
        zs = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=zs, timeout=10.0,
                what="SPACE at door 48 from the west side")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=zs, timeout=10.0, what="SPACE released")
        time.sleep(0.55)
        # Route from the WAD map: south of the north room, door 34 (two leaves
        # at (528,960..1088)/(560,960..1088)) crossed westwards at y ~ 996, the
        # west corridor down to the south corridor.
        for wx, wy, ww in ((564, 716, "through door 48 back east"),
                           (612, 796, "south of the north room"),
                           (676, 860, "south of the north room"),
                           (620, 932, "toward door 34"),
                           (590, 1010, "in front of door 34")):
            doom_run(wx, wy, ww)
        zs = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=zs, timeout=10.0, what="SPACE at door 34")
        require(r"pe-doom: door open tag=\d+", start=zs, timeout=10.0,
                what="SPACE opened door 34")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=zs, timeout=10.0, what="SPACE released")
        time.sleep(0.55)
        for wx, wy, ww in ((500, 996, "through door 34"), (460, 996, "west corridor"),
                           (364, 996, "west corridor"), (268, 996, "west corridor"),
                           (228, 1084, "west wall"), (228, 1180, "west wall"),
                           (228, 1276, "west wall"), (228, 1372, "south west wall"),
                           (228, 1468, "south west wall"), (140, 1508, "south corridor"),
                           (44, 1508, "near the armor bonus")):
            doom_run(wx, wy, ww)
        doom_fetch_run(32, 1440, r"pe-doom: pickup armor bonus armor=", pmark,
                       "the armor bonus at (32,1440)")
        mb = require(r"pe-doom: pickup armor bonus armor=(\d+)\b", start=pmark,
                     timeout=8.0, what="the armor bonus at (32,1440) raised armor")
        bonus_armor = int(mb.group(1))
        # Tolerance: the imps of the route chip the armor on the way, so check
        # the +1 of the bonus against the armor before the pickup (the last HUD
        # line logged before it), not an absolute value.
        _txt = log_text()
        _pos = _txt.find("pe-doom: pickup armor bonus armor=", pmark)
        _pa = (re.findall(r"pe-doom: hud health=\d+ armor=(\d+) ammo=\d+", _txt[pmark:_pos])
               if _pos >= 0 else [])
        pre_armor = int(_pa[-1]) if _pa else None
        if pre_armor is not None:
            if bonus_armor != min(200, pre_armor + 1):
                raise SystemExit("test-pe-seh: armor bonus gave armor=%d (armor was %d "
                                 "before the pickup, expected +1)" % (bonus_armor, pre_armor))
        elif bonus_armor < 1 or bonus_armor > 101:
            raise SystemExit("test-pe-seh: armor bonus gave armor=%d (expected 1..101)"
                             % bonus_armor)
        # 8. Door 64 (midpoints (-224,1400)/(-224,1392)) then the E1M1 exit
        # switch line 407 (special 11 S1 at (-400,1296)).
        for wx, wy, ww in ((44, 1508, "back from the armor bonus"),
                           (-52, 1508, "south corridor"), (-148, 1508, "south corridor"),
                           (-228, 1460, "toward door 64")):
            doom_run(wx, wy, ww)
        doom_run(-228, 1436, "in front of door 64", stop=6.0)
        zs = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=zs, timeout=10.0, what="SPACE at door 64")
        require(r"pe-doom: door open tag=\d+", start=zs, timeout=10.0,
                what="SPACE opened door 64 (the exit door)")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=zs, timeout=10.0, what="SPACE released")
        time.sleep(0.55)
        doom_run(-228, 1364, "through door 64")
        doom_run(-316, 1340, "exit corridor")
        p = doom_run(-356, 1308, "in front of the exit switch", stop=10.0)
        if math.hypot(-400 - p[0], 1296 - p[1]) > 80:
            raise SystemExit("test-pe-seh: DoomWad player is not within range of "
                             "the exit switch (pos %s)" % (p,))
        doom_turn(180)
        # Final counters of the E1M1 run: every round spent ammo, every blast
        # spent a shell, every imp killed (corridor + armor room + on the way
        # out) gives +100.
        kills = doom_kills()
        sc = 100 * kills
        hi = sc if sc > 100 else 100
        sh = 20 - state["shells"]
        # The route out crosses a clip box: ammo is read from the last HUD
        # line logged before the exit, not from a fixed formula.
        huds = re.findall(r"pe-doom: hud health=(\d+) armor=(\d+) ammo=(\d+) "
                          r"shells=(\d+) weapon=shotgun score=(\d+) hi=(\d+)",
                          log_text()[mark:])
        if not huds:
            raise SystemExit("test-pe-seh: no shotgun HUD line logged during the lot 9 run")
        am = int(huds[-1][2])
        if int(huds[-1][3]) != sh:
            raise SystemExit("test-pe-seh: HUD shows shells=%s, expected %d"
                             % (huds[-1][3], sh))
        if int(huds[-1][4]) != sc or int(huds[-1][5]) != hi:
            raise SystemExit("test-pe-seh: HUD shows score=%s hi=%s, expected %d/%d"
                             % (huds[-1][4], huds[-1][5], sc, hi))
        # The disk still holds the previous best (100 from the first boot);
        # DoomWad writes this run record only at the final F12 exit.
        SAVED["doom_hi_run"] = hi
        print("  ok  E1M1 run: %d pistol round(s) and %d shotgun blast(s) fired, "
              "%d imp(s) killed, ammo %d shells %d, score %d hi %d"
              % (state["pistol"], state["shells"], kills - 1 - (1 if ok else 0),
                 am, sh, sc, hi))
        if state["shells"] > 0 and not ok:
            # (the HUD line of a blast is logged before its pellets land, so the
            # score of the last kill follows on the kill line only)
            require(r"pe-doom: hud health=\d+ armor=\d+ ammo=%d shells=%d weapon=shotgun "
                    % (am, sh), start=kval, timeout=10.0,
                    what="HUD after the shotgun fight: ammo %d, shells %d, weapon=shotgun"
                    % (am, sh))
        if re.search(r"pe-doom: dead score=", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad player died during the lot 9 run")
        mstart = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=mstart, timeout=10.0,
                what="SPACE pressed on the exit switch")
        require(r"pe-doom: exit E1M1 -> E1M2", start=mstart, timeout=10.0,
                what="the E1M1 exit switch (linedef 407, special 11) exited to E1M2")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=mstart, timeout=10.0, what="SPACE released")
        require(r"pe-doom: level E1M2 verts=2231 lines=2290 sectors=380 start=608,48,270",
                start=mstart, timeout=20.0,
                what="E1M2 loaded from the WAD: 2231 verts, 2290 lines, 380 sectors, start 608,48,270")
        require(r"pe-doom: level E1M2 textures real=\d+ fallback=\d+", start=mstart,
                timeout=20.0, what="E1M2 wall textures composed")
        require(r"pe-doom: level E1M2 flats real=\d+ fallback=\d+", start=mstart,
                timeout=20.0, what="E1M2 flats loaded")
        require(r"pe-doom: level E1M2 ready imps=42 clips=12 doors=31 soldiers=26 sergeants=28",
                start=mstart, timeout=20.0,
                what="E1M2 ready: 42 imps, 12 clips, 31 doors, 26 soldiers, 28 sergeants")
        require(r"pe-doom: pos x=608 y=48 angle=(?:270|-90) frame=\d+", start=mstart,
                timeout=20.0, what="player at the E1M2 start (608,48,270)")
        mh = require(r"pe-doom: hud health=(\d+) armor=(\d+) ammo=%d shells=%d weapon=shotgun score=%d hi=%d\b"
                     % (am, sh, sc, hi), start=mstart, timeout=10.0,
                     what="HUD after the level change: same ammo, shells %d, shotgun, "
                     "score %d, hi %d" % (sh, sc, hi))
        print("  ok  E1M2 start: health=%s armor=%s ammo=%d shells=%d shotgun score=%d hi=%d"
              % (mh.group(1), mh.group(2), am, sh, sc, hi))
        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-08.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-08.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # --- lot 10: three monster kinds in E1M2, exit E1M2 -> E1M3 ----------
        m2start = len(log_text())
        # (the E1M2 ready line above already counted the three kinds: 42 imps,
        # 26 soldiers, 28 sergeants)

        def doom_mon(since=m2start):
            # Nearest living monster of any kind (the trace logs all three).
            xs = re.findall(r"pe-doom: mon kind=(imp|soldier|sergeant) "
                            r"x=(-?\d+) y=(-?\d+) d=(\d+)", log_text()[since:])
            if not xs:
                return None
            k, x, y, d = xs[-1]
            return k, int(x), int(y), int(d)

        def doom_aim_at_mon():
            for _ in range(4):
                p = doom_pos()
                mn = doom_mon()
                if p is None or mn is None:
                    return p
                ang = math.degrees(math.atan2(mn[2] - p[1], mn[1] - p[0]))
                doom_turn(ang)
                q = doom_pos()
                if q is None:
                    return p
                cur = math.degrees(math.atan2(mn[2] - q[1], mn[1] - q[0]))
                if abs(((cur - q[2] + 180) % 360) - 180) <= 1.5:
                    return q
            return doom_pos()

        dead_seen = [False]

        def doom_e2_dead():
            t = log_text()[m2start:]
            d = t.rfind("pe-doom: dead score=")
            if d < 0:
                return False
            return t.rfind("pe-doom: restart health=100") < d

        def doom_e2_shoot(what):
            # One shot (pistol round or shotgun blast) at the nearest monster,
            # then check that the weapon spent ammo and the HUD follows.
            doom_aim_at_mon()
            k0 = len(log_text())
            mon.qmp.button("left", True)
            deadline = time.time() + 2.5
            try:
                while time.time() < deadline and not re.search(
                        r"pe-doom: fire (?:ammo|shotgun shells)=", log_text()[k0:]):
                    time.sleep(0.04)
            finally:
                mon.qmp.button("left", False)
            time.sleep(0.2)
            seg = log_text()[k0:]
            mf = re.search(r"pe-doom: fire (ammo|shotgun shells)=(\d+)", seg)
            if not mf:
                return False
            val = mf.group(2)
            if mf.group(1) == "ammo":
                require(r"pe-doom: hud health=\d+ armor=\d+ ammo=%s " % val,
                        start=k0, timeout=8.0,
                        what="HUD ammo %s after the pistol shot (%s)" % (val, what))
            else:
                require(r"pe-doom: hud health=\d+ armor=\d+ ammo=\d+ shells=%s " % val,
                        start=k0, timeout=8.0,
                        what="HUD shells %s after the shotgun blast (%s)" % (val, what))
            return True

        def doom_e2_tap():
            # A short SPACE tap: opens the nearest door if it is closed or
            # closing, and simply holds it open when it already is.
            ks = len(log_text())
            mon.qmp.key_event("spc", True)
            require(r"pe-doom: key SPACE down", start=ks, timeout=10.0,
                    what="SPACE tapped near an E1M2 door")
            time.sleep(0.1)
            mon.qmp.key_event("spc", False)
            require(r"pe-doom: key SPACE up", start=ks, timeout=10.0,
                    what="SPACE released (E1M2 door)")
            time.sleep(0.1)

        e2doors = ((1224, -128), (1536, -176), (1840, 952))

        def doom_e2_status():
            # (ammo, shells, weapon) from the last HUD line of the run.
            hs = re.findall(r"pe-doom: hud health=\d+ armor=\d+ ammo=(\d+) "
                            r"shells=(\d+) weapon=(\w+)", log_text()[m2start:])
            if not hs:
                return 50, 0, "pistol"
            a, s, w = hs[-1]
            return int(a), int(s), w

        def doom_run2(wx, wy, what, stop=12.0, rounds=45):
            # Like doom_run, but a death in E1M2 restarts the scene in place
            # (restart health=100 ammo=50, doors closed): wait for the
            # restart, then walk on. Within 76 units of any of the three
            # E1M2 doors SPACE is tapped again on every round so a door that
            # closed (hold delay, or after a restart) reopens at once.
            # Ammo is kept for the monsters that really block the way: a
            # shot is fired only when the walk was blocked by a monster.
            for _ in range(rounds):
                p = doom_pos()
                if p is not None and math.hypot(wx - p[0], wy - p[1]) <= stop + 12:
                    return p
                if doom_e2_dead():
                    dead_seen[0] = True
                    time.sleep(0.5)
                    continue
                if p is not None and any(math.hypot(d[0] - p[0], d[1] - p[1]) <= 76
                                         for d in e2doors):
                    doom_e2_tap()
                l0 = len(log_text())
                doom_walk_to(wx, wy, stop=stop, what=what, max_rounds=2)
                q = doom_pos()
                seg = log_text()[l0:]
                stuck = (p is not None and q is not None and
                         abs(q[0] - p[0]) + abs(q[1] - p[1]) < 3)
                mn = doom_mon()
                if mn is not None and ("pe-doom: blocked imp" in seg or
                                       (stuck and mn[3] <= 120)):
                    ammo, shells, wpn = doom_e2_status()
                    if (wpn == "shotgun" and shells == 0 and ammo > 0) or \
                       (wpn == "pistol" and ammo == 0 and shells > 0):
                        key = "1" if wpn == "shotgun" else "2"
                        want = "pistol" if key == "1" else "shotgun"
                        ks = len(log_text())
                        mon.qmp.key_event(key, True)
                        require(r"pe-doom: weapon %s" % want, start=ks,
                                timeout=10.0,
                                what="key %s selected the %s in E1M2"
                                % (key, want))
                        time.sleep(0.1)
                        mon.qmp.key_event(key, False)
                        time.sleep(0.1)
                    if ammo > 0 or shells > 0:
                        doom_e2_shoot("a %s in the way" % mn[0])
                time.sleep(0.15)
            raise SystemExit("test-pe-seh: DoomWad did not reach (%d,%d) in E1M2 "
                             "(%s, pos %s)" % (wx, wy, what, doom_pos()))

        # 1. The two new ranged shooters fire at the player from the start
        # room: soldiers (one bullet, dmg 4) and sergeants (3 pellets, dmg 3);
        # imps (fireball, dmg 10, already shot in [7]) are part of the level.
        require(r"pe-doom: soldier fire", start=m2start, timeout=30.0,
                what="a soldier fired a bullet at the player in E1M2")
        require(r"pe-doom: sergeant fire", start=m2start, timeout=30.0,
                what="a sergeant fired its 3-pellet spread at the player in E1M2")
        require(r"pe-doom: hurt dmg=4 health=\d+ armor=\d+", start=m2start,
                timeout=30.0, what="a soldier bullet hit the player (dmg=4)")
        require(r"pe-doom: hurt dmg=3 health=\d+ armor=\d+", start=m2start,
                timeout=30.0, what="a sergeant pellet hit the player (dmg=3)")
        require(r"pe-doom: imp x=-?\d+ y=-?\d+ d=\d+", start=m2start, timeout=10.0,
                what="an imp is logged among the E1M2 monsters")
        print("  ok  E1M2: soldiers and sergeants shoot (dmg 4 / dmg 3), imps present")
        time.sleep(0.4)
        mon.wait_frames(2, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-09.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-09.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # 2. Route to the E1M2 exit switch (linedef 737, special 11, midpoint
        # 1840,1248): waypoints from the WAD geometry, three door groups
        # opened with SPACE (near 1224,-120; 1551,-110; 1832,900).
        # Each door is opened by the SPACE taps of doom_run2 near its
        # midpoint; the door log is checked once the player is past it.
        seg = len(log_text())
        for wx, wy in ((670, 31), (793, -2), (916, -36), (1039, -70),
                       (1162, -103), (1224, -120)):
            doom_run2(wx, wy, "E1M2 toward the first door")
        doom_e2_tap()
        doom_run2(1289, -113, "E1M2 through the first door", stop=16.0)
        require(r"pe-doom: door (?:open|fully open) tag=\d+", start=seg, timeout=5.0,
                what="the first E1M2 door opened with SPACE near (1224,-120)")
        print("  ok  E1M2 first door opened with SPACE")
        seg = len(log_text())
        for wx, wy in ((1355, -107), (1485, -93), (1512, -112)):
            doom_run2(wx, wy, "E1M2 toward the second door")
        doom_e2_tap()
        doom_run2(1545, -135, "E1M2 through the second door", stop=14.0)
        require(r"pe-doom: door (?:open|fully open) tag=\d+", start=seg, timeout=5.0,
                what="the second E1M2 door (near 1512,-112) opened with SPACE")
        print("  ok  E1M2 second door opened with SPACE")
        seg = len(log_text())
        for wx, wy in ((1616, -100), (1655, 39), (1694, 158), (1733, 277),
                       (1760, 400), (1784, 592), (1808, 784), (1832, 900)):
            doom_run2(wx, wy, "E1M2 corridor toward the exit door")
        doom_e2_tap()
        doom_run2(1832, 1040, "E1M2 through the exit door", stop=16.0)
        require(r"pe-doom: door (?:open|fully open) tag=\d+", start=seg, timeout=5.0,
                what="the exit door (near 1832,900) opened with SPACE")
        print("  ok  E1M2 exit door opened with SPACE")
        for wx, wy in ((1832, 1144), (1832, 1200)):
            doom_run2(wx, wy, "E1M2 toward the exit switch")
        p = doom_pos()
        if p is None or math.hypot(1840 - p[0], 1248 - p[1]) > 80:
            raise SystemExit("test-pe-seh: DoomWad player is not within range of "
                             "the E1M2 exit switch (pos %s)" % (p,))
        mstart = len(log_text())
        mon.qmp.key_event("spc", True)
        require(r"pe-doom: key SPACE down", start=mstart, timeout=10.0,
                what="SPACE pressed on the E1M2 exit switch")
        require(r"pe-doom: exit E1M2 -> E1M3", start=mstart, timeout=10.0,
                what="the E1M2 exit switch (linedef 737, special 11) exited to E1M3")
        mon.qmp.key_event("spc", False)
        require(r"pe-doom: key SPACE up", start=mstart, timeout=10.0, what="SPACE released")
        require(r"pe-doom: level E1M3 verts=1976 lines=2169 sectors=330 start=-788,-216,90",
                start=mstart, timeout=20.0,
                what="E1M3 loaded from the WAD: 1976 verts, 2169 lines, 330 sectors, "
                "start -788,-216,90")
        require(r"pe-doom: level E1M3 textures real=\d+ fallback=\d+", start=mstart,
                timeout=20.0, what="E1M3 wall textures composed")
        require(r"pe-doom: level E1M3 flats real=\d+ fallback=\d+", start=mstart,
                timeout=20.0, what="E1M3 flats loaded")
        require(r"pe-doom: level E1M3 ready imps=54 clips=9 doors=\d+ soldiers=38 sergeants=49",
                start=mstart, timeout=20.0,
                what="E1M3 ready: 54 imps, 9 clips, 38 soldiers, 49 sergeants")
        require(r"pe-doom: pos x=-788 y=-216 angle=(?:90|-270) frame=\d+", start=mstart,
                timeout=20.0, what="player at the E1M3 start (-788,-216,90)")
        print("  ok  E1M3 start: 54 imps, 38 soldiers, 49 sergeants, pos -788,-216,90")
        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-10.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-10.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # Final F12: the best score may have moved during E1M2 (kills raise it,
        # a death saves it and restarts the scene at score 0).
        saved_hi = SAVED.get("doom_hi", 100)   # high score stored on disk
        for ms in re.finditer(r"pe-doom: scores saved doom=(\d+)\b", log_text()[m2start:]):
            saved_hi = max(saved_hi, int(ms.group(1)))
        hud_hi = re.findall(r"pe-doom: hud health=\d+ armor=\d+ ammo=\d+ "
                            r"shells=\d+ weapon=\w+ score=(\d+) hi=(\d+)\b",
                            log_text()[m2start:])
        final_hi = int(hud_hi[-1][1]) if hud_hi else saved_hi
        mstart = len(log_text())
        mon.qmp.key_event("f12", True)
        require(r"pe-doom: key F12 down", start=mstart, timeout=10.0, what="F12 pressed in E1M3")
        mon.qmp.key_event("f12", False)
        require(r"pe-doom: exit frames=\d+ x=-?\d+ y=-?\d+ angle=-?\d+", start=mstart,
                timeout=15.0, what="DoomWad (lot 10 run) exited on F12 with its final position")
        if final_hi > saved_hi:
            require(r"pe-doom: scores saved doom=%d\b" % final_hi, start=mstart,
                    timeout=10.0,
                    what="score %d was saved as the new high score in D:/scores.ini"
                    % final_hi)
        saves_after = [int(x) for x in re.findall(
            r"pe-doom: scores saved doom=(\d+)\b", log_text()[mstart:])]
        if saves_after:
            if max(saves_after) <= saved_hi:
                raise SystemExit("test-pe-seh: DoomWad rewrote scores.ini without "
                                 "a new high score")
            final_hi = max(final_hi, max(saves_after))
        SAVED["doom_hi"] = max(saved_hi, final_hi)
        require(r"pe: exit=0", start=mstart, timeout=40.0, what="DoomWad (lot 10 run) exit=0")
        if dead_seen[0]:
            print("  note: the player died in E1M2 and the scene restarted in place")
        if re.search(r"pe-doom: dead score=", log_text()[mark:m2start]):
            raise SystemExit("test-pe-seh: DoomWad player died during the lot 9 run")
        if re.search(r"pe-doom: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad printed FAIL during the lot 10 run")

        print("[7c] perun /apps/Setup.exe (installateur .exe : /Program Files, desinstallation, raccourci)")
        def cap_setup(name):
            try:
                shot_crop_png(mon, os.path.join(ROOT, "captures", name), 0, 0, W, H)
            except Exception as e:  # noqa: BLE001
                print("  (capture failed: %s)" % e)
        flush_shell()
        cap_setup("pe-setup-00-before.png")
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)  # title bar, not the text area
        time.sleep(0.4)
        cap_setup("pe-setup-01-click.png")
        mark = len(log_text())
        mon.type_text("perun /apps/Setup.exe\n")
        time.sleep(1.5)
        cap_setup("pe-setup-02-enter.png")
        if not re.search(r"shell: term saved", log_text()[mark:]):
            print("  [7c] retry: title bar click again and retype")
            mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
            time.sleep(0.4)
            mon.qmp.key_event("ret", True)
            time.sleep(0.1)
            mon.qmp.key_event("ret", False)
            time.sleep(0.4)
            mon.type_text("perun /apps/Setup.exe\n")
        require(r"shell: term saved", start=mark, timeout=10.0, what="terminal focused, shell accepted the command")
        require(r"pe-setup: start", start=mark, timeout=40.0, what="Setup.exe started")
        require(r"pe-setup: window 460x230", start=mark, timeout=20.0,
                what="Setup window created")
        require(r"pe-setup: copy /apps/Tetris\.exe -> /Program Files/tetris\.exe bytes=(\d+)",
                start=mark, timeout=30.0,
                what="Setup copied /apps/Tetris.exe to /Program Files/tetris.exe")
        require(r"pe-setup: uninstall entry tetris 1\.0 file=bin/tetris\.exe", start=mark,
                timeout=20.0,
                what="uninstall entry written to /var/lib/winget/installed.db")
        require(r"pe-setup: shortcut /Bureau/Tetris\.lnk -> /bin/tetris\.exe", start=mark,
                timeout=20.0, what="desktop shortcut /Bureau/Tetris.lnk created")
        require(r"pe-setup: installed tetris 1\.0", start=mark, timeout=20.0,
                what="Setup reports tetris 1.0 installed")
        require(r"pe-setup: OK setup", start=mark, timeout=20.0,
                what="Setup finished: OK setup")
        time.sleep(0.5)
        mon.wait_frames(2, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-setup-01.png"),
                          100, 44, 880, 650)
            print("  cap captures/pe-setup-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.qmp.key_event("ret", True)
        time.sleep(0.1)
        mon.qmp.key_event("ret", False)
        require(r"pe-setup: exit", start=mark, timeout=15.0,
                what="Setup window closed on Enter")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Setup exit=0")
        if re.search(r"pe-setup: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Setup.exe printed FAIL")
        # The installed app appears in `winget list`; its desktop shortcut is a
        # real file in /Bureau (the desktop folder).
        wmark = len(log_text())
        mon.type_text("winget list\n")
        require(r"shell: running 'winget'", start=wmark, timeout=15.0,
                what="winget runs in the terminal")
        require(r"tetris  1\.0", start=wmark, timeout=15.0,
                what="winget list shows the installed package tetris 1.0")
        lmark = len(log_text())
        mon.type_text("ls /Bureau\n")
        require(r"Tetris\.lnk", start=lmark, timeout=15.0,
                what="the desktop shortcut /Bureau/Tetris.lnk exists on the desktop")
        # Settings > Applications lists tetris.exe (the copied app).
        smark = len(log_text())
        mon.right_click(512, 24)
        require(r"wm: context menu desktop", start=smark, timeout=15.0,
                what="desktop context menu opened")
        qd._desk_menu_click(mon, 512, 24, 7)
        require(r"wm: desktop personalize", start=smark, timeout=15.0,
                what="Personnaliser opened Settings")
        time.sleep(0.7)
        # Rail de Parametres 0.1.853+ : la hauteur et le pas des lignes ont
        # change (nav_y(y, i) = y + 104 + i * 29) et la fenetre peut etre
        # placee differemment. On balaie le rail (pas de 29 px pour des
        # lignes de 36 px) jusqu'a ce que la page Applications s'ouvre.
        for cy in range(250, 480, 29):
            mon.click(191, cy)
            time.sleep(0.3)
            if "settings: page applications" in log_text()[smark:]:
                break
        require(r"settings: page applications", start=smark, timeout=15.0,
                what="Settings opened its Applications page")
        require(r"settings: apps count=\d+", start=smark, timeout=10.0,
                what="Settings listed the installed apps")
        require(r"settings: app tetris\.exe size=\d+ system=0", start=smark,
                timeout=10.0,
                what="Settings shows tetris.exe in the installed apps list")
        time.sleep(0.6)
        mon.wait_frames(2, timeout=8)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-setup-02.png"),
                          90, 50, 830, 680)
            print("  cap captures/pe-setup-02.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # Real uninstall from Settings > Applications (lot 0.1.894): read the
        # order the page logged, go to the page that holds tetris.exe, click
        # its Desinstaller button, confirm, then prove the file is gone and
        # the list changed (count - 1, no tetris.exe line).
        seg = log_text()[smark:]
        acount = re.search(r"settings: apps count=(\d+)", seg)
        if not acount:
            raise SystemExit("test-pe-seh: Settings did not log its apps count")
        acount = int(acount.group(1))
        apps = re.findall(r"settings: app (\S+) size=", seg)
        if "tetris.exe" not in apps:
            raise SystemExit("test-pe-seh: tetris.exe not in the Settings apps list")
        aidx = apps.index("tetris.exe")
        apage, tro = aidx // 26, aidx % 26
        acol, arow = tro // 13, tro % 13
        for want in range(1, apage + 1):
            pmark = len(log_text())
            mon.click(833, 596)         # Suivant button
            require(r"settings: app page %d\b" % want, start=pmark, timeout=10.0,
                    what="Settings apps Suivant -> page %d" % (want + 1))
            time.sleep(0.35)
        umark = len(log_text())
        mon.click(556 + acol * 259, 226 + arow * 26)
        require(r"settings: uninstall confirm tetris\.exe", start=umark, timeout=10.0,
                what="Desinstaller opens the confirmation for tetris.exe")
        time.sleep(0.35)
        umark = len(log_text())
        mon.click(700, 429)             # Desinstaller in the modal
        require(r"settings: app package removed tetris files=1", start=umark, timeout=10.0,
                what="Settings uninstall removed the tetris package record")
        require(r"settings: app file removed /bin/tetris\.exe", start=umark, timeout=10.0,
                what="Settings uninstall removed /bin/tetris.exe from disk")
        require(r"settings: app uninstalled tetris\.exe", start=umark, timeout=10.0,
                what="Settings reports tetris.exe uninstalled")
        require(r"settings: app menu entry removed tetris\.exe", start=umark, timeout=10.0,
                what="Settings removed the app menu entry")
        time.sleep(0.5)
        after = log_text()[umark:]
        cm = re.search(r"settings: apps count=(\d+)", after)
        if not cm or int(cm.group(1)) != acount - 1:
            raise SystemExit("test-pe-seh: Settings apps count did not drop "
                             "after uninstall (%s -> %s)"
                             % (acount, cm.group(1) if cm else "none"))
        if "settings: app tetris.exe size=" in after:
            raise SystemExit("test-pe-seh: tetris.exe still listed after Settings uninstall")
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-setup-03-uninstalled.png"),
                          90, 50, 830, 680)
            print("  cap captures/pe-setup-03-uninstalled.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.click(886, 72)          # close Settings (X button)
        time.sleep(0.9)
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        fmark = len(log_text())
        mon.type_text("ls /bin/tetris.exe\n")
        require(r"ls: cannot access '", start=fmark, timeout=15.0,
                what="ls reports /bin/tetris.exe cannot be accessed")
        require(r"shell: ls exited with 1", start=fmark, timeout=15.0,
                what="ls failed (exit 1): /bin/tetris.exe is really gone from disk")
        if "tetris.exe" not in log_text()[fmark:]:
            raise SystemExit("test-pe-seh: ls output did not name tetris.exe")
        if "shell: ls exited with 0" in log_text()[fmark:]:
            raise SystemExit("test-pe-seh: ls succeeded after Settings uninstall")
        # Reinstall with Setup.exe so the winget uninstall below has its package.
        rmark = len(log_text())
        mon.type_text("perun /apps/Setup.exe\n")
        require(r"pe-setup: OK setup", start=rmark, timeout=40.0,
                what="Setup.exe reinstalled tetris after the Settings uninstall")
        time.sleep(0.3)
        mon.qmp.key_event("ret", True)
        time.sleep(0.1)
        mon.qmp.key_event("ret", False)
        require(r"pe: exit=0", start=rmark, timeout=40.0,
                what="Setup reinstall after Settings uninstall exit=0")
        # Real uninstall: winget uninstall removes /bin/tetris.exe and the record.
        umark = len(log_text())
        mon.type_text("winget uninstall tetris\n")
        require(r"winget: uninstalled tetris 1\.0", start=umark, timeout=20.0,
                what="winget uninstall removed tetris 1.0 (file and database record)")
        wmark = len(log_text())
        mon.type_text("winget list\n")
        require(r"winget: no packages installed", start=wmark, timeout=15.0,
                what="winget list is empty again after the uninstall")
        # Install once more: the second boot proves the install survives a reboot.
        mark = len(log_text())
        mon.type_text("perun /apps/Setup.exe\n")
        require(r"pe-setup: OK setup", start=mark, timeout=40.0,
                what="Setup.exe installed tetris again (repeatable)")
        time.sleep(0.3)
        mon.qmp.key_event("ret", True)
        time.sleep(0.1)
        mon.qmp.key_event("ret", False)
        require(r"pe: exit=0", start=mark, timeout=40.0, what="second Setup run exit=0")
        if re.search(r"pe-setup: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Setup.exe printed FAIL on the second run")

        print("[8] perun /apps/Tetris.exe (Tetris clavier: fleches + espace)")
        flush_shell()
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/Tetris.exe\n")
        require(r"pe-tetris: start", start=mark, timeout=40.0,
                what="Tetris started")
        require(r"pe-tetris: scores file D:/scores\.ini", start=mark, timeout=10.0,
                what="scores.ini created by Doom found on the FAT disk D:")
        require(r"pe-tetris: scores loaded tetris=0", start=mark, timeout=10.0,
                what="no Tetris best score in it yet (tetris=0)")
        require(r"pe-tetris: window 300x440", start=mark, timeout=20.0,
                what="Tetris window created")
        require(r"pe-tetris: piece I x=3 y=0", start=mark, timeout=20.0,
                what="first deterministic piece I spawned at x=3 y=0")
        require(r"pe-tetris: OK tetris", start=mark, timeout=30.0,
                what="first Tetris frame drawn")
        time.sleep(0.15)
        mon.qmp.key_event("left", True)
        require(r"pe-tetris: key LEFT down", start=mark, timeout=10.0,
                what="DirectInput keyboard saw LEFT pressed")
        require(r"pe-tetris: moved x=2", start=mark, timeout=10.0,
                what="LEFT moved the falling piece from x=3 to x=2")
        mon.qmp.key_event("left", False)
        require(r"pe-tetris: key LEFT up", start=mark, timeout=10.0,
                what="LEFT released")
        mon.qmp.key_event("right", True)
        require(r"pe-tetris: key RIGHT down", start=mark, timeout=10.0,
                what="RIGHT pressed")
        require(r"pe-tetris: moved x=3", start=mark, timeout=10.0,
                what="RIGHT moved the piece back to x=3")
        mon.qmp.key_event("right", False)
        require(r"pe-tetris: key RIGHT up", start=mark, timeout=10.0,
                what="RIGHT released")
        mon.qmp.key_event("up", True)
        require(r"pe-tetris: key UP down", start=mark, timeout=10.0,
                what="UP pressed")
        require(r"pe-tetris: rotated", start=mark, timeout=10.0,
                what="UP rotated the piece")
        mon.qmp.key_event("up", False)
        require(r"pe-tetris: key UP up", start=mark, timeout=10.0,
                what="UP released")
        mon.qmp.key_event("down", True)
        require(r"pe-tetris: key DOWN down", start=mark, timeout=10.0,
                what="DOWN pressed (soft drop)")
        time.sleep(0.35)
        mon.qmp.key_event("down", False)
        require(r"pe-tetris: key DOWN up", start=mark, timeout=10.0,
                what="DOWN released")
        mon.qmp.key_event("spc", True)
        require(r"pe-tetris: key SPACE down", start=mark, timeout=10.0,
                what="SPACE pressed")
        require(r"pe-tetris: hard drop cells=\d+ score=\d+ lines=\d+", start=mark,
                timeout=10.0, what="SPACE hard-dropped the piece and scored it")
        require(r"pe-tetris: locked score=\d+ lines=\d+ board=\d+", start=mark,
                timeout=10.0, what="the dropped piece locked on the board")
        mon.qmp.key_event("spc", False)
        require(r"pe-tetris: key SPACE up", start=mark, timeout=10.0,
                what="SPACE released")
        # Drop two more pieces so the capture shows a real stack in the well.
        def tetris_pieces():
            return len(re.findall(r"pe-tetris: piece [IOJTSZL] x=\d+ y=\d+",
                                  log_text()[mark:]))

        for want in (2, 3):
            deadline = time.time() + 15.0
            while time.time() < deadline and tetris_pieces() < want:
                time.sleep(0.1)
            if tetris_pieces() < want:
                raise SystemExit("test-pe-seh: Tetris did not spawn piece %d" % want)
            time.sleep(0.1)
            smark = len(log_text())
            mon.qmp.key_event("spc", True)
            require(r"pe-tetris: hard drop cells=\d+ score=\d+ lines=\d+",
                    start=smark, timeout=10.0,
                    what="hard drop of piece %d" % want)
            time.sleep(0.08)
            mon.qmp.key_event("spc", False)
            time.sleep(0.15)
        time.sleep(0.4)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-tetris-01.png"),
                          150, 72, 450, 450)
            print("  cap captures/pe-tetris-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.qmp.key_event("f12", True)
        require(r"pe-tetris: key F12 down", start=mark, timeout=10.0,
                what="F12 pressed in Tetris")
        mon.qmp.key_event("f12", False)
        require(r"pe-tetris: scores saved tetris=(\d+) file D:/scores\.ini", start=mark,
                timeout=15.0, what="Tetris best score written to D:/scores.ini")
        require(r"pe-tetris: save file D:/tetris\.sav", start=mark, timeout=10.0,
                what="Tetris position written to D:/tetris.sav on F12")
        ms = require(r"pe-tetris: save board=(\d+) score=(\d+) lines=(\d+) piece=([IOJTSZL])",
                     start=mark, timeout=10.0,
                     what="Tetris saved board, score, lines and current piece")
        SAVED["tetris"] = (int(ms.group(1)), int(ms.group(2)), int(ms.group(3)),
                           ms.group(4))
        require(r"pe-tetris: exit frames=\d+ score=\d+ lines=\d+", start=mark,
                timeout=15.0, what="Tetris exited on F12 with its final score")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Tetris exit=0")
        if re.search(r"pe-tetris: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Tetris printed FAIL")

        print("[9] perun /apps/Solitaire.exe (Klondike souris + clavier, meilleurs scores)")
        flush_shell()
        def sol_click(pat, tries=6):
            # A short press can fall between two polls under TCG: press until
            # the game logged `pat`, waiting >1 s after each release so a
            # click that was received is not sent twice (a second click would
            # toggle the selection).
            rx = re.compile(pat)
            for _ in range(tries):
                since = len(log_text())
                mon.qmp.button("left", True)
                time.sleep(0.18)
                mon.qmp.button("left", False)
                t0 = time.time()
                while time.time() - t0 < 1.3:
                    if rx.search(log_text()[since:]):
                        return True
                    time.sleep(0.08)
            return False

        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/Solitaire.exe\n")
        require(r"pe-sol: start", start=mark, timeout=40.0,
                what="Solitaire started")
        require(r"pe-sol: scores file D:/scores\.ini", start=mark, timeout=10.0,
                what="scores.ini already on the FAT disk D: (doom=200, tetris=..)")
        require(r"pe-sol: scores loaded solitaire=0", start=mark, timeout=10.0,
                what="no Solitaire high score in it yet (solitaire=0)")
        require(r"pe-sol: deal seed=12345 stock=24 waste=0 foundations=0", start=mark,
                timeout=10.0, what="deterministic deal (seed 12345, 24 stock cards)")
        require(r"pe-sol: save file D:/solitaire\.sav", start=mark, timeout=10.0,
                what="current game saved to D:/solitaire.sav on the FAT disk")
        require(r"pe-sol: save score=0 moves=0 stock=24 waste=0", start=mark,
                timeout=10.0, what="fresh deal saved (score 0, moves 0, stock 24, waste 0)")
        require(r"pe-sol: window 512x298", start=mark, timeout=10.0,
                what="Solitaire window created")
        require(r"pe-sol: OK solitaire", start=mark, timeout=30.0,
                what="first Solitaire frame drawn")
        time.sleep(0.5)
        # Real deterministic deal (seed 12345, suits S,H,D,C): tableau tops
        # QD, 3C, 7C, 6S, JH, 4C, JD; stock 24, first draws 6C, 5C, 5H, 7H, 6D.
        # (a) three draws with the keyboard (D): 6C, 5C, 5H (5H can go on 6S)
        def press_draw():
            # Each draw rewrites D:/solitaire.sav on the FAT disk, which can
            # delay the guest a little: retry if the draw was not seen.
            for _ in range(4):
                since = len(log_text())
                mon.qmp.key_event("d", True)
                time.sleep(0.12)
                mon.qmp.key_event("d", False)
                time.sleep(0.3)
                if re.search(r"pe-sol: draw ", log_text()[since:]):
                    return

        dstart = len(log_text())
        press_draw()
        require(r"pe-sol: key D down", start=dstart, timeout=10.0,
                what="DirectInput keyboard saw D pressed")
        require(r"pe-sol: draw waste=1 stock=23 score=0", start=dstart, timeout=10.0,
                what="D drew 6C from the stock into the waste")
        require(r"pe-sol: key D up", start=dstart, timeout=10.0, what="D released")
        dstart = len(log_text())
        press_draw()
        require(r"pe-sol: draw waste=2 stock=22 score=0", start=dstart, timeout=10.0,
                what="second draw: 5C, score still 0 (floor)")
        dstart = len(log_text())
        press_draw()
        require(r"pe-sol: draw waste=3 stock=21 score=0", start=dstart, timeout=10.0,
                what="third draw: 5H, score still 0")
        # (b) mouse: click the waste (virtual pointer 256,160 -> 105,56), then
        # click the 6S top card of tableau 4 (249,139): 5H goes down (+5).
        def sol_wait_vxy(vx, vy, since):
            rx = re.compile(r"pe-sol: mouse dx=-?\d+ dy=-?\d+ vx=%d vy=%d\b" % (vx, vy))
            deadline = time.time() + 8.0
            while time.time() < deadline:
                if rx.search(log_text()[since:]):
                    return True
                time.sleep(0.1)
            return False

        def sol_move_to(vx, vy, dx, dy):
            # QEMU can drop or merge relative mouse events under load: send
            # small steps, read the virtual pointer from the new log lines,
            # and resend the residual until the target is reached.
            rx = re.compile(r"pe-sol: mouse dx=-?\d+ dy=-?\d+ vx=(\d+) vy=(\d+)")
            time.sleep(0.4)             # let the previous click up drain
            for _ in range(8):
                t0 = len(log_text())
                cx, cy = None, None
                xs = rx.findall(log_text())
                if xs:
                    cx, cy = int(xs[-1][0]), int(xs[-1][1])
                if cx is not None and (cx, cy) == (vx, vy):
                    return True
                if cx is not None:
                    dx, dy = vx - cx, vy - cy
                steps = 0
                while (dx or dy) and steps < 8:
                    sx = max(-60, min(60, dx))
                    sy = max(-60, min(60, dy))
                    mon.move_rel(sx, sy)
                    dx -= sx
                    dy -= sy
                    steps += 1
                    time.sleep(0.25)
                    xs = rx.findall(log_text()[t0:])
                    if xs:
                        cx, cy = int(xs[-1][0]), int(xs[-1][1])
                        if (cx, cy) == (vx, vy):
                            return True
                        # recompute? keep draining the planned steps
                deadline = time.time() + 0.8
                while time.time() < deadline:
                    time.sleep(0.1)
                    xs = rx.findall(log_text()[t0:])
                    if xs:
                        cx, cy = int(xs[-1][0]), int(xs[-1][1])
                        if (cx, cy) == (vx, vy):
                            return True
            return False

        if not sol_move_to(105, 56, -151, -104):
            raise SystemExit("test-pe-seh: Solitaire virtual pointer did not reach (105,56)")
        print("  ok  mouse moved the game pointer to waste (105,56)")
        cstart = len(log_text())
        if not sol_click(r"pe-sol: click x=105 y=56"):
            raise SystemExit("test-pe-seh: Solitaire did not see the click on "
                             "the waste (105,56)")
        require(r"pe-sol: click x=105 y=56", start=cstart, timeout=10.0,
                what="left click on the waste recorded at (105,56)")
        require(r"pe-sol: select waste", start=cstart, timeout=10.0,
                what="waste top card (5H) selected with the mouse")
        if not sol_move_to(249, 139, 144, 83):
            raise SystemExit("test-pe-seh: Solitaire virtual pointer did not reach (249,139)")
        cstart = len(log_text())
        if not sol_click(r"pe-sol: click x=249 y=139"):
            raise SystemExit("test-pe-seh: Solitaire did not see the click on "
                             "tableau 4 (249,139)")
        require(r"pe-sol: click x=249 y=139", start=cstart, timeout=10.0,
                what="left click on tableau 4 recorded at (249,139)")
        require(r"pe-sol: move waste -> tableau4 score=5 moves=1", start=cstart,
                timeout=10.0, what="mouse moved 5H onto the 6S of tableau 4 (+5)")
        require(r"pe-sol: highscore new score=5", start=cstart, timeout=10.0,
                what="first move (+5) became the new best score")
        require(r"pe-sol: scores saved solitaire=5 file D:/scores\.ini", start=cstart,
                timeout=10.0, what="score 5 persisted in D:/scores.ini on the FAT disk")
        # (b2) UNDO: U restores the exact position before the mouse move: the
        # 5H goes back to the waste top, score 5 -> 0, moves 1 -> 0, and the
        # save file is rewritten with the restored position.
        umark = len(log_text())
        mon.qmp.key_event("u", True)
        require(r"pe-sol: key U down", start=umark, timeout=10.0,
                what="DirectInput keyboard saw U pressed (undo)")
        require(r"pe-sol: undo score=0 moves=0 stock=21 waste=3", start=umark,
                timeout=10.0,
                what="U undid the mouse move: score 5 -> 0, moves 1 -> 0, waste 2 -> 3")
        require(r"pe-sol: save score=0 moves=0 stock=21 waste=3", start=umark,
                timeout=10.0,
                what="the restored position was saved over D:/solitaire.sav")
        mon.qmp.key_event("u", False)
        require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        # Replay the same mouse move: the 5H is back on the waste at (105,56).
        if not sol_move_to(105, 56, -144, -83):
            raise SystemExit("test-pe-seh: Solitaire pointer did not go back to "
                             "the waste (105,56)")
        cstart = len(log_text())
        if not sol_click(r"pe-sol: click x=105 y=56"):
            raise SystemExit("test-pe-seh: Solitaire did not see the click on the "
                             "waste after undo")
        require(r"pe-sol: select waste", start=cstart, timeout=10.0,
                what="the 5H came back to the waste top after undo (selected again)")
        if not sol_move_to(249, 139, 144, 83):
            raise SystemExit("test-pe-seh: Solitaire pointer did not go back to "
                             "tableau 4 (249,139)")
        cstart = len(log_text())
        if not sol_click(r"pe-sol: click x=249 y=139"):
            raise SystemExit("test-pe-seh: Solitaire did not see the click on "
                             "tableau 4 after undo")
        require(r"pe-sol: move waste -> tableau4 score=5 moves=1", start=cstart,
                timeout=10.0,
                what="the same move was replayed: 5H back on the 6S (+5, move 1)")
        require(r"pe-sol: save score=5 moves=1 stock=21 waste=2", start=cstart,
                timeout=10.0,
                what="the replayed move saved score 5, moves 1, stock 21, waste 2")
        # (c) two more draws: 7H (score 5->4) then 6D (score 4->3)
        dstart = len(log_text())
        press_draw()
        require(r"pe-sol: draw waste=3 stock=20 score=4", start=dstart, timeout=10.0,
                what="fourth draw: 7H, one point spent (waste back to 3)")
        dstart = len(log_text())
        press_draw()
        require(r"pe-sol: draw waste=4 stock=19 score=3", start=dstart, timeout=10.0,
                what="fifth draw: 6D, one more point spent")
        # (d) keyboard: RIGHT moves the cursor 0 (stock) -> 1 (waste), ENTER
        # selects the 6D; RIGHT x7 moves 1 -> 8 (tableau 3, top 7C), ENTER
        # puts the red 6 on the black 7 (+5 -> score 8).  Each key is held
        # until the game logged the down edge, then released and waited for
        # the up edge: under TCG a frame can be slower than a short tap, and a
        # missed tap is simply pressed again (cursor moves by one per edge).
        def sol_tap(qname, kname, tries=8, hold=0.2):
            for _ in range(tries):
                since = len(log_text())
                mon.qmp.key_event(qname, True)
                time.sleep(hold)
                mon.qmp.key_event(qname, False)
                t0 = time.time()
                if not wait_ok(r"pe-sol: key %s down" % kname, since, 1.5):
                    time.sleep(0.3)
                    continue
                t0 = time.time()
                wait_ok(r"pe-sol: key %s up" % kname, since, 2.0)
                time.sleep(0.15)
                return True
            return False

        def wait_ok(pat, since, limit):
            rx = re.compile(pat)
            t0 = time.time()
            while time.time() - t0 < limit:
                if rx.search(log_text()[since:]):
                    return True
                time.sleep(0.08)
            return False

        kstart = len(log_text())
        if not sol_tap("right", "RIGHT"):
            raise SystemExit("test-pe-seh: Solitaire did not see RIGHT pressed")
        require(r"pe-sol: key RIGHT down", start=kstart, timeout=10.0,
                what="RIGHT arrow moved the Solitaire cursor to the waste")
        require(r"pe-sol: key RIGHT up", start=kstart, timeout=10.0,
                what="RIGHT arrow released")
        if not sol_tap("ret", "ENTER"):
            raise SystemExit("test-pe-seh: Solitaire did not see ENTER pressed")
        require(r"pe-sol: key ENTER down", start=kstart, timeout=10.0,
                what="ENTER pressed")
        require(r"pe-sol: select waste", start=kstart, timeout=10.0,
                what="keyboard selected the 6D in the waste")
        for _ in range(7):
            if not sol_tap("right", "RIGHT"):
                raise SystemExit("test-pe-seh: Solitaire missed a RIGHT press "
                                 "while moving to tableau 3")
        require(r"pe-sol: key RIGHT down", start=kstart, timeout=10.0,
                what="RIGHT arrow moved the cursor to tableau 3")
        if not sol_tap("ret", "ENTER"):
            raise SystemExit("test-pe-seh: Solitaire did not see the second ENTER")
        require(r"pe-sol: key ENTER down", start=kstart, timeout=10.0,
                what="second ENTER pressed")
        require(r"pe-sol: move waste -> tableau3 score=8 moves=2", start=kstart,
                timeout=10.0, what="keyboard moved 6D onto the 7C of tableau 3 (+5)")
        require(r"pe-sol: save score=8 moves=2 stock=19 waste=3", start=kstart,
                timeout=10.0, what="game saved after the move (score 8, moves 2, stock 19, waste 3)")
        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-sol-01.png"),
                          195, 106, 520, 360)
            print("  cap captures/pe-sol-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        f12mark = len(log_text())
        mon.qmp.key_event("f12", True)
        require(r"pe-sol: key F12 down", start=f12mark, timeout=10.0,
                what="F12 pressed in Solitaire")
        mon.qmp.key_event("f12", False)
        require(r"pe-sol: save score=8 moves=2 stock=19 waste=3", start=f12mark,
                timeout=15.0, what="F12 saved the game state to D:/solitaire.sav")
        require(r"pe-sol: highscore new score=8", start=mark, timeout=15.0,
                what="score 8 became the new best score")
        require(r"pe-sol: scores saved solitaire=8 file D:/scores\.ini", start=mark,
                timeout=15.0, what="best score 8 written to D:/scores.ini")
        require(r"pe-sol: exit score=8 moves=2", start=mark, timeout=15.0,
                what="Solitaire exited on F12 with score 8, 2 moves")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Solitaire exit=0")
        if re.search(r"pe-sol: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Solitaire printed FAIL")

        print("[9b] perun /apps/Solitaire.exe (reprise de la partie sauvegardee)")
        flush_shell()
        mark2 = len(log_text())
        mon.type_text("perun /apps/Solitaire.exe\n")
        require(r"pe-sol: start", start=mark2, timeout=40.0,
                what="Solitaire started a second time")
        require(r"pe-sol: scores file D:/scores\.ini", start=mark2, timeout=10.0,
                what="scores.ini found on the FAT disk D:")
        require(r"pe-sol: scores loaded solitaire=8", start=mark2, timeout=10.0,
                what="best score 8 reloaded from D:/scores.ini")
        mt = require(r"pe-sol: save file D:/solitaire\.sav", start=mark2, timeout=10.0,
                     what="D:/solitaire.sav read back from the FAT disk")
        mr = require(r"pe-sol: resume score=8 moves=2 stock=19 waste=3", start=mt.end(),
                     timeout=10.0,
                     what="exact game resumed: score 8, 2 moves, stock 19, waste 3")
        if re.search(r"pe-sol: deal ", log_text()[mark2:mark2 + mr.start()]):
            raise SystemExit("test-pe-seh: Solitaire dealt a new game instead of "
                             "resuming the saved one")
        require(r"pe-sol: OK solitaire", start=mark2, timeout=30.0,
                what="first frame of the resumed Solitaire game drawn")
        time.sleep(0.7)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-sol-02.png"),
                          215, 118, 530, 350)
            print("  cap captures/pe-sol-02.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        # The undo stack lives in RAM only: it is empty right after a resume.
        umark = len(log_text())
        mon.qmp.key_event("u", True)
        require(r"pe-sol: key U down", start=umark, timeout=10.0,
                what="U pressed right after the resume")
        require(r"pe-sol: undo none", start=umark, timeout=10.0,
                what="no undo available after a resume (undo none)")
        mon.qmp.key_event("u", False)
        require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        # N deals a fresh deterministic game (and saves it), D draws one card.
        nstart = len(log_text())
        for _ in range(4):
            mon.qmp.key_event("n", True)
            time.sleep(0.12)
            mon.qmp.key_event("n", False)
            time.sleep(0.3)
            if re.search(r"pe-sol: deal ", log_text()[nstart:]):
                break
        require(r"pe-sol: key N down", start=nstart, timeout=10.0,
                what="N pressed for a new deal")
        require(r"pe-sol: deal seed=12345 stock=24 waste=0 foundations=0", start=nstart,
                timeout=10.0, what="N dealt the deterministic fresh game")
        require(r"pe-sol: save score=0 moves=0 stock=24 waste=0", start=nstart,
                timeout=10.0, what="new deal saved over D:/solitaire.sav")
        require(r"pe-sol: key N up", start=nstart, timeout=10.0, what="N released")
        def sol_draw(want):
            for _ in range(5):
                since = len(log_text())
                mon.qmp.key_event("d", True)
                time.sleep(0.12)
                mon.qmp.key_event("d", False)
                time.sleep(0.3)
                if re.search(want, log_text()[since:]):
                    return True
            return False
        dmark = len(log_text())
        if not sol_draw(r"pe-sol: draw waste=1 stock=23 score=0"):
            raise SystemExit("test-pe-seh: Solitaire did not draw the first card")
        require(r"pe-sol: key D down", start=dmark, timeout=10.0,
                what="D pressed in the second run")
        require(r"pe-sol: draw waste=1 stock=23 score=0", start=dmark, timeout=10.0,
                what="second run drew one card after the new deal")
        require(r"pe-sol: save score=0 moves=0 stock=23 waste=1", start=dmark,
                timeout=10.0, what="one-card draw saved (score 0, moves 0, stock 23, waste 1)")
        require(r"pe-sol: key D up", start=dmark, timeout=10.0, what="D released")
        if not sol_draw(r"pe-sol: draw waste=2 stock=22 score=0"):
            raise SystemExit("test-pe-seh: Solitaire did not draw the second card")
        if not sol_draw(r"pe-sol: draw waste=3 stock=21 score=0"):
            raise SystemExit("test-pe-seh: Solitaire did not draw the third card")
        # U undoes the third draw: the 5H card returns to the stock (waste 3 -> 2).
        umark = len(log_text())
        mon.qmp.key_event("u", True)
        require(r"pe-sol: key U down", start=umark, timeout=10.0,
                what="U pressed (undo the third draw)")
        require(r"pe-sol: undo score=0 moves=0 stock=22 waste=2", start=umark,
                timeout=10.0, what="undo restored stock 22 waste 2 (waste 3 -> 2)")
        require(r"pe-sol: save score=0 moves=0 stock=22 waste=2", start=umark,
                timeout=10.0, what="undo re-saved the restored position to D:/solitaire.sav")
        mon.qmp.key_event("u", False)
        require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        # D draws again: the same card (5H) comes back from the stock (waste 2 -> 3).
        if not sol_draw(r"pe-sol: draw waste=3 stock=21 score=0"):
            raise SystemExit("test-pe-seh: the card undone from the waste was not drawn back")
        # Two more undos walk the game back draw by draw: waste 3 -> 2 -> 1.
        umark = len(log_text())
        mon.qmp.key_event("u", True)
        require(r"pe-sol: undo score=0 moves=0 stock=22 waste=2", start=umark,
                timeout=10.0, what="undo the redrawn card (stock 22 waste 2)")
        mon.qmp.key_event("u", False)
        time.sleep(0.5)
        require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        umark = len(log_text())
        mon.qmp.key_event("u", True)
        require(r"pe-sol: key U down", start=umark, timeout=10.0,
                what="U pressed again (second undo)")
        require(r"pe-sol: undo score=0 moves=0 stock=23 waste=1", start=umark,
                timeout=10.0,
                what="second undo (stock 23 waste 1): back to the one-card state")
        mon.qmp.key_event("u", False)
        time.sleep(0.5)
        require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        # (e) lot 11: real drag and drop of the 5H waste card onto the 6S of
        # tableau 4 (slot 9): press at (105,56), move with the button held,
        # release at (249,139).  Draw 5C then 5H first (waste 1 -> 3), then the
        # move is played on release (+5), saved, and U undoes it (the move and
        # its two draws) so the resumed state stays stock 23 waste 1.
        if not sol_draw(r"pe-sol: draw waste=2 stock=22 score=0"):
            raise SystemExit("test-pe-seh: Solitaire did not draw 5C before the drag")
        if not sol_draw(r"pe-sol: draw waste=3 stock=21 score=0"):
            raise SystemExit("test-pe-seh: Solitaire did not draw 5H before the drag")
        if not sol_move_to(105, 56, 0, 0):
            raise SystemExit("test-pe-seh: pointer did not reach the waste for the drag")
        dmark = len(log_text())
        mon.qmp.button("left", True)
        time.sleep(0.3)
        if not sol_move_to(180, 100, 0, 0):
            raise SystemExit("test-pe-seh: pointer did not move while dragging")
        if not sol_move_to(249, 139, 0, 0):
            raise SystemExit("test-pe-seh: pointer did not reach tableau 4 while dragging")
        time.sleep(0.3)
        mon.qmp.button("left", False)
        require(r"pe-sol: drag begin slot=1", start=dmark, timeout=10.0,
                what="drag started on the waste card (button pressed)")
        require(r"pe-sol: drop slot=9", start=dmark, timeout=10.0,
                what="the dragged card was dropped on tableau 4 (slot 9)")
        require(r"pe-sol: move waste -> tableau4 score=5 moves=1", start=dmark,
                timeout=10.0, what="drag and drop moved the 5H onto the 6S (+5)")
        require(r"pe-sol: save score=5 moves=1 stock=21 waste=2", start=dmark,
                timeout=10.0, what="drag move saved to D:/solitaire.sav")
        umark = len(log_text())
        mon.qmp.key_event("u", True)
        require(r"pe-sol: undo score=0 moves=0 stock=21 waste=3", start=umark,
                timeout=10.0, what="U undid the drag move: 5H back to waste 3")
        mon.qmp.key_event("u", False)
        require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        for want in (r"pe-sol: undo score=0 moves=0 stock=22 waste=2",
                     r"pe-sol: undo score=0 moves=0 stock=23 waste=1"):
            umark = len(log_text())
            for _ in range(4):
                mon.qmp.key_event("u", True)
                time.sleep(0.12)
                mon.qmp.key_event("u", False)
                time.sleep(0.3)
                if re.search(want, log_text()[umark:]):
                    break
            require(want, start=umark, timeout=10.0,
                    what="U undid the draws back to stock 23 waste 1")
            require(r"pe-sol: key U up", start=umark, timeout=10.0, what="U released")
        require(r"pe-sol: save score=0 moves=0 stock=23 waste=1", start=umark,
                timeout=10.0, what="undo re-saved stock 23 waste 1")
        print("  ok  Solitaire drag and drop: waste -> tableau 4 on button release")
        f12mark = len(log_text())
        mon.qmp.key_event("f12", True)
        require(r"pe-sol: key F12 down", start=f12mark, timeout=10.0,
                what="F12 pressed in the second run")
        mon.qmp.key_event("f12", False)
        require(r"pe-sol: save score=0 moves=0 stock=23 waste=1", start=f12mark,
                timeout=15.0, what="F12 saved the one-card game")
        require(r"pe-sol: exit score=0 moves=0", start=mark2, timeout=15.0,
                what="second run exited with score 0")
        require(r"pe-sol: scores saved solitaire=8 file D:/scores\.ini", start=mark2,
                timeout=15.0, what="best score 8 kept in D:/scores.ini")
        require(r"pe: exit=0", start=mark2, timeout=40.0, what="second Solitaire exit=0")
        if re.search(r"pe-sol: FAIL", log_text()[mark2:]):
            raise SystemExit("test-pe-seh: Solitaire printed FAIL on the second run")

        SAVED["solitaire"] = 8
        SAVED["sol_resume"] = "score=0 moves=0 stock=23 waste=1"

        # --- lot 10: real .exe programs -----------------------------------
        print("[11] lot 10 : CreateProcess, DLL voisine, file mapping, start")
        flush_shell()
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        # (a) a standalone .exe run by perun with arguments and an exit code
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10Child.exe --tag solo --code 3\n")
        require(r"pe-child: running cmd=.*--tag solo --code 3", start=mark, timeout=40.0,
                what="Lot10Child.exe ran and saw its command line")
        require(r"pe: exit=3", start=mark, timeout=20.0, what="Lot10Child.exe exit=3")
        print("  ok  Lot10Child.exe: cmdline and exit code 3")
        # (b) CreateProcessA/W, WaitForSingleObject, GetExitCodeProcess, the
        # exe-directory search for a bare name and the detached queue
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10Parent.exe\n")
        require(r"pe-proc: CreateProcessA bare ok", start=mark, timeout=30.0,
                what="CreateProcessA with a bare exe name (found in the exe directory)")
        require(r"win32: child run '/apps/Lot10Child\.exe'", start=mark, timeout=20.0,
                what="the parent ran its child .exe")
        require(r"pe-child: running cmd=Lot10Child\.exe --tag first --code 7", start=mark,
                timeout=20.0, what="the child saw its command line")
        require(r"win32: WaitForSingleObject process 0x4000 signalled exit 7", start=mark,
                timeout=20.0, what="WaitForSingleObject returned when the child exited 7")
        require(r"pe-proc: exit code=7 ok", start=mark, timeout=10.0,
                what="GetExitCodeProcess returned 7")
        require(r"pe-proc: CreateProcessW ok", start=mark, timeout=20.0,
                what="CreateProcessW launched a child")
        require(r"pe-proc: exit code=9 ok", start=mark, timeout=10.0,
                what="the wide child exited 9")
        require(r"pe-proc: CreateProcessA null app ok", start=mark, timeout=20.0,
                what="CreateProcessA with lpApplicationName NULL and the path in the command line")
        require(r"pe-proc: exit code=11 ok", start=mark, timeout=10.0,
                what="the lpApplicationName NULL child exited 11")
        require(r"pe-proc: missing program null ok", start=mark, timeout=10.0,
                what="CreateProcessA on a missing program returned FALSE")
        require(r"pe-proc: missing program error=2 ok", start=mark, timeout=10.0,
                what="GetLastError is ERROR_FILE_NOT_FOUND (2)")
        require(r"pe-proc: CreateProcessA detached ok", start=mark, timeout=20.0,
                what="CreateProcessA without waiting queued a detached child")
        require(r"pe-proc: GetExitCodeProcess active ok", start=mark, timeout=10.0,
                what="GetExitCodeProcess returns STILL_ACTIVE (259) before the child runs")
        require(r"pe-proc: done all ok", start=mark, timeout=10.0,
                what="all the process probes passed")
        require(r"pe: exit=0", start=mark, timeout=20.0, what="Lot10Parent.exe exit=0")
        require(r"pe-child: running cmd=Lot10Child\.exe --tag detached --code 5", start=mark,
                timeout=20.0, what="the detached child ran from the idle loop after the parent exited")
        require(r"win32: child done '/apps/Lot10Child\.exe' exit 5", start=mark,
                timeout=20.0, what="the detached child exited 5")
        print("  ok  CreateProcessA/W, WaitForSingleObject, GetExitCodeProcess, detached child")
        # (c) a DLL next to the exe: exports by name and ordinal, FreeLibrary,
        # LoadLibraryW, missing export (127) and missing DLL (126)
        mark = len(log_text())
        mon.type_text("cp /apps/Lot10DllProbe.exe /tmp/pe-probe.exe\n")
        require(r"shell: copied /apps/Lot10DllProbe\.exe -> /tmp/pe-probe\.exe \(\d+ bytes\)",
                start=mark, timeout=20.0, what="the DLL probe was copied to /tmp")
        mark = len(log_text())
        mon.type_text("cp /tests/Lot10Side.dll /tmp/Lot10Side.dll\n")
        require(r"shell: copied /tests/Lot10Side\.dll -> /tmp/Lot10Side\.dll \(\d+ bytes\)",
                start=mark, timeout=20.0, what="the DLL was copied next to the probe in /tmp")
        mark = len(log_text())
        mon.type_text("perun /tmp/pe-probe.exe\n")
        require(r"pe: /tmp/pe-probe\.exe PE32\+", start=mark, timeout=30.0,
                what="the copied probe .exe started from /tmp")
        require(r"pe-dll: sibling load ok", start=mark, timeout=20.0,
                what="LoadLibraryA found Lot10Side.dll next to the exe")
        require(r"pe-dll: SideAdd\(2,3\) name=105 ok", start=mark, timeout=10.0,
                what="GetProcAddress by name: SideAdd(2,3)=105")
        require(r"pe-dll: SideOrd by name error=127 ok", start=mark, timeout=10.0,
                what="a NONAME export is not found by name (ERROR_PROC_NOT_FOUND 127)")
        require(r"pe-dll: ordinal 7 SideOrd\(4\)=12 ok", start=mark, timeout=10.0,
                what="GetProcAddress by ordinal 7: SideOrd(4)=12")
        require(r"pe-dll: missing export error=127 ok", start=mark, timeout=10.0,
                what="a missing export returns NULL with error 127")
        require(r"pe-dll: FreeLibrary sibling ok", start=mark, timeout=10.0,
                what="FreeLibrary unloaded the DLL")
        require(r"pe-dll: LoadLibraryW sibling ok", start=mark, timeout=20.0,
                what="LoadLibraryW loaded the sibling DLL")
        require(r"pe-dll: missing DLL error=126 ok", start=mark, timeout=10.0,
                what="a missing DLL returns NULL with ERROR_MOD_NOT_FOUND (126)")
        require(r"pe-dll: apps DLL fallback ok", start=mark, timeout=20.0,
                what="a bare DLL name falls back to /apps")
        require(r"pe-dll: done all ok", start=mark, timeout=10.0,
                what="all the DLL probes passed")
        require(r"pe: exit=0", start=mark, timeout=20.0, what="DLL probe exit=0")
        print("  ok  DLL next to the exe: name, ordinal, NONAME 127, missing DLL 126")
        # (d) CreateFileMappingA / MapViewOfFile read+write: the writes are
        # visible on disk when the view is released
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10MapProbe.exe\n")
        require(r"pe-map: CreateFileMappingA rw ok", start=mark, timeout=30.0,
                what="CreateFileMappingA created a read/write section")
        require(r"pe-map: MapViewOfFile write ok", start=mark, timeout=10.0,
                what="MapViewOfFile mapped a writable view")
        require(r"win32: flushed file mapping '/tmp/lot10_map\.bin' 8192 bytes",
                start=mark, timeout=10.0,
                what="UnmapViewOfFile flushed the 8192 bytes to disk")
        require(r"pe-map: UnmapViewOfFile rw ok", start=mark, timeout=10.0,
                what="the writable view was released")
        require(r"pe-map: disk read head ok", start=mark, timeout=10.0,
                what="the file on disk has the first written bytes")
        require(r"pe-map: disk read tail ok", start=mark, timeout=10.0,
                what="the file on disk has the last written bytes")
        require(r"pe-map: read head ok", start=mark, timeout=10.0,
                what="a read-only view sees the first bytes")
        require(r"pe-map: read tail ok", start=mark, timeout=10.0,
                what="a read-only view sees the last bytes")
        require(r"pe-map: done all ok", start=mark, timeout=10.0,
                what="all the file mapping probes passed (CloseHandle on a mapping)")
        require(r"pe: exit=0", start=mark, timeout=20.0, what="mapping probe exit=0")
        print("  ok  file mapping read/write: 8192 bytes flushed to disk on unmap")
        # (e) the shell START command queues an .exe (CreateProcess-like, no
        # wait); the idle loop runs it and the shell is usable at once
        mark = len(log_text())
        mon.type_text("start /apps/Lot10Child.exe --tag started --code 4\n")
        require(r"shell: start queued /apps/Lot10Child\.exe", start=mark, timeout=15.0,
                what="START queued Lot10Child.exe without waiting")
        require(r"pe-child: running cmd=.*--tag started --code 4", start=mark,
                timeout=20.0, what="the queued child ran from the idle loop with its arguments")
        require(r"win32: child done '/apps/Lot10Child\.exe' exit 4", start=mark,
                timeout=20.0, what="the started child exited 4")
        if re.search(r"pe-proc: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: a lot 10 process probe printed FAIL")
        if re.search(r"pe-dll: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: a lot 10 DLL probe printed FAIL")
        if re.search(r"pe-map: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: a lot 10 mapping probe printed FAIL")
        print("  ok  START queued an .exe, run by the idle loop")
        # (f) 0.1.813: mapped file larger than the file, view flushed on unmap
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10GrowMap.exe\n")
        require(r"pe-grow: create empty file ok", start=mark, timeout=30.0,
                what="Lot10GrowMap created an empty file")
        require(r"win32: CreateFileMappingA grows file to 12288 bytes",
                start=mark, timeout=10.0,
                what="CreateFileMappingA grew the empty file to 12288 bytes")
        require(r"pe-grow: MapViewOfFile grown view ok", start=mark, timeout=10.0,
                what="MapViewOfFile mapped the grown file")
        require(r"win32: flushed file mapping '/tmp/lot10_grow\.bin' 12288 bytes",
                start=mark, timeout=10.0,
                what="the 12288-byte grown view was flushed to disk")
        require(r"pe-grow: grown disk head ok", start=mark, timeout=10.0,
                what="the grown file has the head bytes on disk")
        require(r"pe-grow: grown disk tail ok", start=mark, timeout=10.0,
                what="the grown file has the tail bytes on disk")
        require(r"pe-grow: old bytes kept ok", start=mark, timeout=10.0,
                what="growing an existing 4096-byte file kept its old bytes")
        require(r"pe-grow: new tail zeroed ok", start=mark, timeout=10.0,
                what="the new tail of the grown view reads as zero")
        require(r"pe-grow: existing grown tail ok", start=mark, timeout=10.0,
                what="a write past the old EOF reached the grown file on disk")
        require(r"pe-grow: done all ok", start=mark, timeout=10.0,
                what="all the mapped file growth probes passed")
        require(r"pe: exit=0", start=mark, timeout=20.0, what="Lot10GrowMap exit=0")
        print("  ok  mapped file growth: empty and 4096-byte files grown and flushed")
        # (g) unhandled fault while a view is open: win32_end flushes the view
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10FaultMap.exe\n")
        require(r"pe-fault: wrote view, faulting now", start=mark, timeout=30.0,
                what="Lot10FaultMap wrote through the view and faulted")
        require(r"win32: exception code=0xc0000005", start=mark, timeout=10.0,
                what="the null write raised an access violation")
        require(r"win32: flushed file mapping '/tmp/lot10_fault\.bin' 4096 bytes",
                start=mark, timeout=10.0,
                what="win32_end flushed the view although the process faulted")
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10GrowMap.exe --check-fault\n")
        require(r"pe-grow: fault flush bytes on disk ok", start=mark,
                timeout=30.0,
                what="the bytes written before the fault are on disk")
        require(r"pe-grow: check-fault ok", start=mark, timeout=10.0,
                what="the fault flush check passed")
        require(r"pe: exit=0", start=mark, timeout=20.0,
                what="Lot10GrowMap --check-fault exit=0")
        print("  ok  fault during mapped view: flushed to disk on process end")
        # (h) named events/mutex/semaphore shared with a cooperative child,
        # Open* APIs, WaitForMultipleObjects wait-any/wait-all/timeout, threads
        mark = len(log_text())
        mon.type_text("perun /apps/Lot10SyncProbe.exe\n")
        require(r"pe-sync: create named objects ok", start=mark, timeout=30.0,
                what="Lot10SyncProbe created named event/mutex/semaphore")
        require(r"pe-sync: OpenEventA missing error=2 ok", start=mark,
                timeout=10.0,
                what="OpenEventA on a missing name returns error 2")
        require(r"win32: child run '/apps/Lot10SyncChild\.exe'", start=mark,
                timeout=20.0, what="WaitForMultipleObjects ran the queued child")
        require(r"pe-sync-child: OpenEventA evt ok", start=mark, timeout=10.0,
                what="the child opened the named event")
        require(r"pe-sync-child: OpenSemaphoreA sem ok", start=mark, timeout=10.0,
                what="the child opened the named semaphore")
        require(r"pe-sync-child: OpenMutexA mtx ok", start=mark, timeout=10.0,
                what="the child opened the named mutex")
        require(r"pe-sync-child: done ok", start=mark, timeout=10.0,
                what="the child used the shared objects and exited 0")
        require(r"pe-sync: wait-any child event index=0 ok", start=mark,
                timeout=10.0, what="wait-any returned index 0 for the child's event")
        require(r"pe-sync: wait-all=0 ok", start=mark, timeout=10.0,
                what="wait-all returned WAIT_OBJECT_0 on the set handles")
        require(r"pe-sync: semaphore consumed=258 ok", start=mark, timeout=10.0,
                what="wait-all consumed the semaphore token")
        require(r"pe-sync: wait-any index=1 ok", start=mark, timeout=10.0,
                what="wait-any returned the signalled handle index")
        require(r"pe-sync: wait timeout=258 ok", start=mark, timeout=10.0,
                what="WaitForMultipleObjects returned WAIT_TIMEOUT")
        require(r"win32: WaitForMultipleObjects blocks tid 1", start=mark,
                timeout=10.0, what="the main thread blocked in WaitForMultipleObjects")
        require(r"pe-sync: thread wake index=1 ok", start=mark, timeout=10.0,
                what="the worker thread woke the blocked wait with index 1")
        require(r"pe-sync: take named mutex ok", start=mark, timeout=10.0,
                what="the named mutex could be taken and released")
        require(r"pe-sync: done all ok", start=mark, timeout=10.0,
                what="all the sync object probes passed")
        require(r"pe: exit=0", start=mark, timeout=20.0, what="Lot10SyncProbe exit=0")
        if re.search(r"pe-sync: FAIL", log_text()[mark:]) or \
           re.search(r"pe-sync-child: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: a lot 0.1.813 sync probe printed FAIL")
        print("  ok  named Event/Mutex/Semaphore shared with a child, WTM any/all/timeout")

        # --- lot 11: Doom bestiary, chaingun, disk save, 8 children ----------
        print("[12] lot 11 : Doom cacodemon/lost soul/baron/demon, chaingun, D:/doom.sav")
        flush_shell()
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        # Park the pointer inside the DoomWad window (40,40 480x300) before
        # the run so the shooting clicks never land on a desktop icon.
        mon.move_to(240, 180)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe --test-lot11\n")
        require(r"pe-doom: start", start=mark, timeout=40.0,
                what="DoomWad lot 11 run started")
        require(r"pe-doom: test-lot11", start=mark, timeout=10.0,
                what="lot 11 test flag seen")
        require(r"pe-doom: test-start-map E2M1", start=mark, timeout=10.0,
                what="E2M1 loaded for the bestiary")
        require(r"pe-doom: monsters imps=32 soldiers=34 sergeants=16 demons=1 "
                r"barons=1 cacos=3 losts=10", start=mark, timeout=90.0,
                what="WAD monsters: demon, baron, cacodemon and lost soul counted")
        require(r"pe-doom: pickup shotgun", start=mark, timeout=20.0,
                what="shotgun picked up at the start")
        require(r"pe-doom: pickup chaingun", start=mark, timeout=20.0,
                what="chaingun picked up at the start")
        require(r"pe-doom: pickup shells shells=20", start=mark, timeout=20.0,
                what="shell box picked up (20 shells)")
        require(r"pe-doom: hud .*arms=3/3", start=mark, timeout=20.0,
                what="weapon counter followed the shotgun and chaingun pickups (arms=3/3)")
        require(r"pe-doom: OK doom", start=mark, timeout=30.0,
                what="DoomWad E2M1 first frame drawn")
        print("  ok  WAD bestiary parsed on E2M1: demon, baron, cacodemon, lost soul")
        for pat, what in [
            (r"pe-doom: caco fire", "cacodemon threw its plasma ball"),
            (r"pe-doom: lost charge", "lost soul charged the player"),
            (r"pe-doom: baron fire", "baron threw its big fireball"),
            (r"pe-doom: demon bite", "demon bit the player"),
        ]:
            require(pat, start=mark, timeout=35.0, what=what)
        print("  ok  cacodemon, lost soul, baron and demon attacked with their own moves")
        # One pistol click: gunshot noise alerts the four new monsters, the
        # bullet hits the nearest one in the line of fire.
        fstart = len(log_text())
        click_left_until(mon, r"pe-doom: fire ammo=\d+", start=fstart,
                         timeout=20.0, hold=2.5, what="pistol fired once")
        for nm in ("demon", "caco", "lost", "baron"):
            require(r"pe-doom: alert " + nm + r" ", start=fstart, timeout=10.0,
                    what="gunshot noise alerted the " + nm)
        require(r"pe-doom: hit (?:demon|caco|lost|baron|imp|soldier|sergeant) hp=",
                start=fstart, timeout=10.0, what="the pistol bullet hit a monster")
        print("  ok  gunshot noise alerted demon, cacodemon, lost soul and baron")
        # Kill the 150 hp demon: the nearest monsters (the lost soul charges
        # closer) fall first, then the demon; a corpse stays on the floor.
        for _ in range(40):
            if re.search(r"pe-doom: kill demon ", log_text()[fstart:]):
                break
            k = len(log_text())
            mon.qmp.button("left", True)
            heard = False
            deadline = time.time() + 1.5
            try:
                while time.time() < deadline:
                    if re.search(r"pe-doom: fire ammo=\d+", log_text()[k:]):
                        heard = True
                        break
                    time.sleep(0.04)
            finally:
                mon.qmp.button("left", False)
            time.sleep(0.25 if heard else 0.1)
        km = require(r"pe-doom: kill demon score=(\d+)", start=fstart, timeout=20.0,
                     what="demon killed")
        if int(km.group(1)) < 100:
            raise SystemExit("test-pe-seh: demon kill did not add score (%s)" % km.group(1))
        require(r"pe-doom: corpse x=-?\d+ y=-?\d+", start=fstart, timeout=10.0,
                what="a demon corpse stays on the floor")
        print("  ok  demon killed (150 hp), score=%s, corpse left on the floor"
              % km.group(1))
        # Keyboard 3 = shotgun, 4 = chaingun; wheel cycles owned weapons.
        kstart = len(log_text())
        mon.qmp.key_event("3", True)
        time.sleep(0.15)
        mon.qmp.key_event("3", False)
        require(r"pe-doom: key 3 down", start=kstart, timeout=10.0,
                what="key 3 pressed")
        require(r"pe-doom: weapon shotgun", start=kstart, timeout=10.0,
                what="key 3 selected the shotgun")
        require(r"pe-doom: hud .*weapon=shotgun", start=kstart, timeout=10.0,
                what="HUD shows the shotgun")
        fstart = len(log_text())
        click_left_until(mon, r"pe-doom: fire shotgun shells=19", start=fstart,
                         timeout=20.0, hold=2.5,
                         what="shotgun used one shell (20 -> 19)")
        require(r"pe-doom: sound DSSHOTGN vol=100", start=fstart, timeout=15.0,
                what="shotgun fired the WAD DSSHOTGN sound")
        kstart = len(log_text())
        mon.qmp.key_event("4", True)
        time.sleep(0.15)
        mon.qmp.key_event("4", False)
        require(r"pe-doom: key 4 down", start=kstart, timeout=10.0,
                what="key 4 pressed")
        require(r"pe-doom: weapon chaingun", start=kstart, timeout=10.0,
                what="key 4 selected the chaingun")
        require(r"pe-doom: hud .*weapon=chaingun", start=kstart, timeout=10.0,
                what="HUD shows the chaingun")
        cg_rx = r"pe-doom: fire chaingun ammo=(\d+) spread=(-?\d+)"
        cstart = len(log_text())
        cg = []
        for attempt in range(3):
            # A single PS/2 mouse packet sent at the same instant as the
            # key 4 release can be lost by the 8042 output buffer. Wait for
            # the keyboard traffic to drain, and retry a lost press after a
            # frame has seen the button up.
            time.sleep(0.4 if attempt == 0 else 0.25)
            cstart = len(log_text())
            mon.qmp.button("left", True)
            try:
                # Keep the trigger held until the slow guest has logged at
                # least four shots (a fixed wall-time hold can yield fewer
                # under TCG).
                deadline = time.time() + 12.0
                while time.time() < deadline:
                    cg = re.findall(cg_rx, log_text()[cstart:])
                    if len(cg) >= 4:
                        break
                    time.sleep(0.05)
                time.sleep(0.4)
            finally:
                mon.qmp.button("left", False)
            if len(cg) >= 4:
                break
            ps0 = _doom_pos_count()
            deadline = time.time() + 4.0
            while time.time() < deadline and _doom_pos_count() <= ps0:
                time.sleep(0.05)
        time.sleep(0.25)
        cg = re.findall(cg_rx, log_text()[cstart:])
        if len(cg) < 4:
            raise SystemExit("test-pe-seh: chaingun fired %d shots while held "
                             "(want >= 4)" % len(cg))
        ammos = [int(a) for a, _ in cg]
        if any(ammos[i] - ammos[i + 1] != 1 for i in range(len(ammos) - 1)):
            raise SystemExit("test-pe-seh: chaingun ammo did not drop by one per "
                             "shot (%s)" % ammos)
        spreads = sorted(set(int(s) for _, s in cg))
        if len(spreads) < 2:
            raise SystemExit("test-pe-seh: chaingun dispersion never changed (%s)"
                             % spreads)
        require(r"pe-doom: sound DSSAWFUL vol=100", start=cstart, timeout=10.0,
                what="chaingun fired the WAD DSSAWFUL sound")
        print("  ok  chaingun: %d shots while held, spread %s, ammo %d -> %d"
              % (len(cg), spreads, ammos[0], ammos[-1]))
        # In-game volume keys: '-' lowers by 10, '=' raises it back.
        vstart = len(log_text())
        mon.qmp.key_event("minus", True)
        time.sleep(0.15)
        mon.qmp.key_event("minus", False)
        require(r"pe-doom: volume=90", start=vstart, timeout=10.0,
                what="key - lowered the in-game volume to 90")
        mon.qmp.key_event("equal", True)
        time.sleep(0.15)
        mon.qmp.key_event("equal", False)
        require(r"pe-doom: volume=100", start=vstart, timeout=10.0,
                what="key = raised the in-game volume back to 100")
        print("  ok  in-game volume keys -/= (90 -> 100)")
        # The PS/2 wheel packet can be lost under load: send the notch again
        # (after a short pause) until the guest logs it.
        def wheel_notch(dz, what):
            pattern = r"pe-doom: wheel dz=(-?120) weapon=(pistol|shotgun|chaingun)"
            for _ in range(6):
                # One notch at a time: wait for its log line before sending
                # another, so a delayed packet is never counted twice.
                wstart = len(log_text())
                mon.wheel(dz)
                deadline = time.time() + 3.0
                while time.time() < deadline:
                    m = re.search(pattern, log_text()[wstart:])
                    if m:
                        return m
                    time.sleep(0.1)
            raise SystemExit("test-pe-seh: timed out waiting for %s" % what)
        mw = wheel_notch(-1, "the mouse wheel to leave the chaingun")
        w1 = mw.group(2)
        if w1 == "chaingun":
            raise SystemExit("test-pe-seh: mouse wheel did not leave the chaingun")
        mw2 = wheel_notch(1, "the mouse wheel to come back to the chaingun")
        if mw2.group(2) != "chaingun":
            raise SystemExit("test-pe-seh: mouse wheel did not come back to the "
                             "chaingun (%s)" % mw2.group(2))
        print("  ok  mouse wheel cycled chaingun -> %s -> chaingun" % w1)
        # F5 saves the exact game to D:/doom.sav, F9 reloads it.
        sstart = len(log_text())
        mon.qmp.key_event("f5", True)
        time.sleep(0.25)
        mon.qmp.key_event("f5", False)
        require(r"pe-doom: key F5 down", start=sstart, timeout=10.0,
                what="F5 pressed")
        ms = require(r"pe-doom: save file D:/doom\.sav map E2M1 x=(-?\d+) y=(-?\d+) "
                     r"angle=(\d+) health=(\d+) armor=(\d+) ammo=(\d+) shells=(\d+) "
                     r"weapon=chaingun sector=(\d+) monsters=(\d+) corpses=(\d+)",
                     start=sstart, timeout=10.0,
                     what="F5 saved position, angle, health, armor, ammo, weapon, "
                          "sector and monsters to D:/doom.sav")
        sx, sy, sang, shp, sarm, sammo, ssh, ssec, smon, scorps = ms.groups()
        if int(sammo) != ammos[-1]:
            raise SystemExit("test-pe-seh: save ammo %s does not match the last "
                             "chaingun shot (%d)" % (sammo, ammos[-1]))
        save_rx = (r"pe-doom: load file D:/doom\.sav map E2M1 x=%s y=%s angle=%s "
                   r"health=%s armor=%s ammo=%s shells=%s weapon=chaingun sector=%s "
                   r"sector_now=%s monsters=%s corpses=%s resumed" %
                   (sx, sy, sang, shp, sarm, sammo, ssh, ssec, ssec, smon, scorps))
        kstart = len(log_text())
        mon.qmp.key_event("1", True)
        time.sleep(0.15)
        mon.qmp.key_event("1", False)
        require(r"pe-doom: weapon pistol", start=kstart, timeout=10.0,
                what="key 1 selected the pistol before the reload")
        lstart = len(log_text())
        mon.qmp.key_event("f9", True)
        time.sleep(0.25)
        mon.qmp.key_event("f9", False)
        require(r"pe-doom: key F9 down", start=lstart, timeout=10.0,
                what="F9 pressed")
        require(save_rx, start=lstart, timeout=10.0,
                what="F9 restored x, y, angle, health, armor, ammo, shells, "
                     "weapon, sector and monsters exactly")
        require(r"pe-doom: hud .*ammo=%s shells=%s weapon=chaingun" % (sammo, ssh),
                start=lstart, timeout=10.0, what="HUD after F9 shows the saved state")
        print("  ok  F5/F9: exact reload at (%s,%s) angle=%s sector=%s monsters=%s"
              % (sx, sy, sang, ssec, smon))
        xmark = len(log_text())
        mon.qmp.key_event("f12", True)
        time.sleep(0.2)
        mon.qmp.key_event("f12", False)
        require(r"pe-doom: exit frames=", start=xmark, timeout=15.0,
                what="DoomWad exited on F12")
        require(r"pe: exit=0", start=xmark, timeout=30.0, what="DoomWad exit=0")
        # A fresh run reloads the same D:/doom.sav from the disk with F9.
        # Give the keyboard focus back to the terminal (flush with ENTER,
        # click its title) and park the pointer in the DoomWad window again.
        time.sleep(0.4)
        mon.qmp.key_event("ret", True)
        time.sleep(0.1)
        mon.qmp.key_event("ret", False)
        time.sleep(0.6)
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        mon.move_to(240, 180)
        time.sleep(0.3)
        mark2 = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe --test-lot11\n")
        require(r"pe-doom: OK doom", start=mark2, timeout=90.0,
                what="DoomWad started again for the disk reload")
        lstart = len(log_text())
        mon.qmp.key_event("f9", True)
        time.sleep(0.25)
        mon.qmp.key_event("f9", False)
        require(save_rx, start=lstart, timeout=10.0,
                what="F9 on a fresh run reloaded D:/doom.sav from the disk")
        require(r"pe-doom: hud .*health=%s armor=%s ammo=%s shells=%s weapon=chaingun"
                % (shp, sarm, sammo, ssh), start=lstart, timeout=10.0,
                what="HUD after the disk reload shows the saved state")
        print("  ok  fresh run: F9 reloaded D:/doom.sav from the FAT disk")
        xmark = len(log_text())
        mon.qmp.key_event("f12", True)
        time.sleep(0.2)
        mon.qmp.key_event("f12", False)
        require(r"pe: exit=0", start=xmark, timeout=30.0,
                what="second DoomWad exit=0")
        if re.search(r"pe-doom: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad printed FAIL in the lot 11 run")
        # ---- 13. Lot 0.1.836: preemptive threads + named shared memory ----
        print("[13] perun /apps/Lot11Threads.exe (3 fils, memoire partagee nommee, "
              "second processus Lot11SharedReader.exe)")
        mark = len(log_text())
        mon.type_text("perun /apps/Lot11Threads.exe\n")
        require(r"pe-threads: create named mapping ok", start=mark,
                timeout=30.0, what="CreateFileMappingA(INVALID_HANDLE_VALUE, WC_Lot11Shared)")
        require(r"pe-threads: map named mapping ok", start=mark,
                what="MapViewOfFile on the named section")
        require(r"pe-threads: CreateThread worker A ok", start=mark,
                what="CreateThread worker A (pure compute spin)")
        require(r"pe-threads: _beginthreadex worker B ok", start=mark,
                what="_beginthreadex worker B")
        require(r"pe-threads: CreateThread worker C ok", start=mark,
                what="CreateThread worker C")
        require(r"pe-threads: distinct thread ids ok", start=mark,
                what="the three workers have distinct thread ids")
        require(r"pe-threads: mixed timeout=258 ok", start=mark, timeout=10.0,
                what="WaitForMultipleObjects({event, thread}) timed out")
        require(r"pe-threads: mixed wait-all=0 ok", start=mark, timeout=15.0,
                what="WaitForMultipleObjects wait-all on event + 3 threads returned 0")
        require(r"pe-threads: mixed wait-all prompt \(< 2000 ms\) ok", start=mark,
                timeout=5.0, what="wait-all woke on the 200 ms worker, not on the 5 s timeout")
        require(r"pe-threads: wait single A=0 ok", start=mark,
                what="WaitForSingleObject on thread A")
        require(r"pe-threads: exit code A=41 ok", start=mark,
                what="GetExitCodeThread A = 41")
        require(r"pe-threads: exit code B=42 ok", start=mark,
                what="GetExitCodeThread B = 42 (_endthreadex)")
        require(r"pe-threads: exit code C=43 ok", start=mark,
                what="GetExitCodeThread C = 43")
        require(r"pe-threads: counter=3000 ok", start=mark,
                what="the three workers incremented the shared counter to 3000")
        require(r"win32: child run '/apps/Lot11SharedReader\.exe'", start=mark,
                timeout=20.0, what="CreateProcessA ran the reader child")
        require(r"win32: OpenFileMappingA 'WC_Lot11Shared' -> handle 0x[0-9a-f]+",
                start=mark, timeout=10.0,
                what="the child opened the same named section with OpenFileMappingA")
        require(r"pe-shared-child: read count=3000 ok", start=mark, timeout=10.0,
                what="the second process read counter=3000 from shared memory")
        require(r"pe-shared-child: done ok", start=mark, timeout=10.0,
                what="the reader child exited 0")
        require(r"pe-threads: child read counter=3000 ok", start=mark,
                what="the parent saw child_seen=3000 in the shared page")
        require(r"pe-threads: reopen after unmap ok", start=mark,
                what="UnmapViewOfFile alone keeps the object alive while a handle is open")
        require(r"pe-threads: released after last handle ok", start=mark,
                what="OpenFileMappingA fails after the last handle is closed")
        require(r"pe-threads: released error=2 ok", start=mark,
                what="GetLastError is ERROR_FILE_NOT_FOUND after release")
        require(r"pe-threads: done all ok", start=mark,
                what="all the thread/shared-memory probes passed")
        require(r"pe: exit=0", start=mark, timeout=20.0,
                what="Lot11Threads exit=0")
        if re.search(r"pe-threads: FAIL", log_text()[mark:]) or \
           re.search(r"pe-shared-child: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: a lot 0.1.832 probe printed FAIL")
        print("  ok  3 preemptive threads, WTM mixed, named shared memory across processes")

        # ---- lot 12 : sons DS*, maps E1M2-E1M4, Solitaire victoire ----
        print("[14] lot 12 : Doom E1M2-E1M4 monsters, DS* sounds, volume, arms")
        flush_shell()
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe --test-lot12\n")
        require(r"pe-doom: start", start=mark, timeout=40.0,
                what="DoomWad lot 12 run started")
        require(r"pe-doom: test-lot12", start=mark, timeout=10.0,
                what="lot 12 test flag seen")
        for mp, imp, sol, sgt, dem in [("E1M2", 42, 26, 28, 21),
                                       ("E1M3", 54, 38, 49, 8),
                                       ("E1M4", 51, 63, 49, 13)]:
            require(r"pe-doom: lot12 map %s imps=%d soldiers=%d sergeants=%d "
                    r"demons=%d barons=0 cacos=0 losts=0" % (mp, imp, sol, sgt, dem),
                    start=mark, timeout=30.0,
                    what="%s monster counts match the WAD THINGS" % mp)
        for kind, hp, spd, spr in [("imp", 60, 70, 1), ("soldier", 20, 60, 2),
                                   ("sergeant", 30, 55, 3), ("demon", 150, 110, 4),
                                   ("baron", 1000, 75, 5), ("caco", 400, 85, 6),
                                   ("lost", 100, 150, 7)]:
            require(r"pe-doom: lot12 monster %s hp=%d speed=%d sprite=%d"
                    % (kind, hp, spd, spr), start=mark, timeout=10.0,
                    what="%s has its own hp, speed and sprite" % kind)
        require(r"pe-doom: sound DSITEMUP vol=100", start=mark, timeout=15.0,
                what="item pickup played DSITEMUP from freedoom1.wad")
        require(r"pe-doom: sound DSPISTOL vol=100", start=mark, timeout=10.0,
                what="pistol shot played DSPISTOL")
        require(r"pe-doom: sound DSSHOTGN vol=100", start=mark, timeout=10.0,
                what="shotgun shot played DSSHOTGN")
        require(r"pe-doom: sound DSSAWFUL vol=100", start=mark, timeout=10.0,
                what="chaingun shot played DSSAWFUL")
        require(r"pe-doom: sound DSPODTH1 vol=100", start=mark, timeout=10.0,
                what="monster hit and killed played DSPODTH1")
        require(r"pe-doom: sound DSPLPAIN vol=100", start=mark, timeout=10.0,
                what="player hit played DSPLPAIN")
        require(r"pe-doom: volume=60", start=mark, timeout=10.0,
                what="in-game volume set to 60")
        require(r"pe-doom: sound DSPISTOL vol=60", start=mark, timeout=10.0,
                what="sound played at volume 60")
        require(r"pe-doom: volume=100", start=mark, timeout=10.0,
                what="in-game volume set back to 100")
        require(r"pe-doom: sound DSOOF vol=100", start=mark, timeout=10.0,
                what="player death played DSOOF")
        require(r"(?s)win32: PlaySoundA memory .{0,600}-> ok", start=mark,
                timeout=15.0, what="the audio engine queued the WAD sounds on the SB16")
        require(r"pe-doom: test-lot12 done", start=mark, timeout=15.0,
                what="lot 12 Doom self-test finished")
        require(r"pe-doom: OK doom", start=mark, timeout=40.0,
                what="DoomWad first frame drawn")
        xmark = len(log_text())
        mon.qmp.key_event("f12", True)
        time.sleep(0.2)
        mon.qmp.key_event("f12", False)
        require(r"pe: exit=0", start=xmark, timeout=30.0, what="DoomWad exit=0")
        if re.search(r"pe-doom: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad printed FAIL in the lot 12 run")
        print("  ok  E1M2-E1M4 WAD monsters, 7 DS* sounds, volume 60, arms 3/3")

        print("[15] lot 12 : Solitaire double-clic fondation, victoire, meilleur score")
        flush_shell()
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/Solitaire.exe --test-lot12\n")
        require(r"pe-sol: start", start=mark, timeout=40.0,
                what="Solitaire lot 12 run started")
        require(r"pe-sol: test-lot12", start=mark, timeout=10.0,
                what="lot 12 test flag seen")
        require(r"pe-sol: lot12 board foundations=3 full", start=mark,
                timeout=10.0, what="near-win board set up")
        require(r"pe-sol: double click no foundation", start=mark,
                timeout=10.0, what="double click on an impossible card logs no foundation")
        require(r"pe-sol: lot12 impossible kept waste=1 score=0 moves=0", start=mark,
                timeout=10.0, what="impossible double click left the card in place")
        require(r"pe-sol: double click waste -> foundation4", start=mark,
                timeout=10.0, what="double click sent the king to foundation 4")
        require(r"pe-sol: move waste -> foundation4 score=10 moves=1", start=mark,
                timeout=10.0, what="the double-click move scored +10 in 1 move")
        require(r"pe-sol: win moves=1 score=10", start=mark, timeout=10.0,
                what="all 4 foundations complete: game won")
        require(r"pe-sol: highscore new score=10", start=mark, timeout=10.0,
                what="winning score became the new best score")
        require(r"pe-sol: win message YOU WIN", start=mark, timeout=10.0,
                what="victory message shown")
        require(r"pe-sol: test-lot12 done won=1", start=mark, timeout=10.0,
                what="lot 12 Solitaire self-test passed")
        require(r"pe-sol: OK solitaire", start=mark, timeout=30.0,
                what="Solitaire first frame drawn")
        require(r"pe-sol: victory banner drawn", start=mark, timeout=30.0,
                what="victory banner YOU WIN! drawn on screen")
        require(r"pe-sol: highscore banner drawn score=10", start=mark, timeout=30.0,
                what="NEW BEST score 10 drawn on screen when the record was beaten")
        xmark = len(log_text())
        mon.qmp.key_event("f12", True)
        time.sleep(0.2)
        mon.qmp.key_event("f12", False)
        require(r"pe-sol: exit score=10 moves=1", start=mark, timeout=15.0,
                what="Solitaire exited on F12 with score 10, 1 move")
        require(r"pe: exit=0", start=xmark, timeout=30.0,
                what="Solitaire exit=0")
        if re.search(r"pe-sol: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Solitaire printed FAIL in the lot 12 run")
        print("  ok  double click impossible left in place, double click to foundation, "
              "4 founds = win, YOU WIN, NEW BEST 10 drawn, best score 10")

        print("TEST-PE-SEH OK: vectored handlers, __try/__except scope tables, "
              "unhandled filter, clean end on unhandled fault, machine alive, "
              "__try/__finally, RtlUnwind/RtlUnwindEx chain walk, filter CONTINUE, "
              "RtlUnwindEx from a filter + CONTINUE_EXECUTION, fault propagation "
              "to caller frames, DirectInput8 + precise timers, USB HID gamepad "
              "enumeration/state/POV/hotplug, Doom WAD raycast game with real wall "
              "textures and flats, imps that shoot and die, doors opened with "
              "SPACE, WAD sounds through winmm PlaySoundA on the SB16, high score "
              "in the HUD, Tetris with save/resume, Solitaire, and disk scores "
              "surviving a reboot, E1M2 with imps/soldiers/sergeants and the "
              "E1M2 -> E1M3 exit, CreateProcessA/W, DLL next to the exe, file "
              "mapping read/write, the shell START command, mapped file growth "
              "and fault flush, named Event/Mutex/Semaphore shared between "
              "processes with WaitForMultipleObjects any/all/timeout, and three "
              "preemptive threads summing a named shared counter read by a "
              "second process")
    finally:
        try:
            pad_srv.close()
        except Exception:
            pass
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()
    run_second_boot(ISO, DISK)


if __name__ == "__main__":
    try:
        main()
    except BaseException as exc:
        trace = os.path.join(ROOT, "captures", "test-pe-seh-failure.log")
        try:
            os.makedirs(os.path.dirname(trace), exist_ok=True)
            with open(trace, "w", encoding="utf-8") as fh:
                fh.write("test-pe-seh stopped %s\n%r\n\n"
                         % (time.strftime("%Y-%m-%dT%H:%M:%S"), exc))
                fh.write(log_text())
            sys.stderr.write("test-pe-seh: trace ecrite dans %s\n" % trace)
        except OSError:
            pass
        raise
