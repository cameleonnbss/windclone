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
    tests/usb_gamepad.py); the pad is then unplugged (server drops the
    usbredir connection, QEMU reconnects with reconnect=1), the game sees
    DIERR_INPUTLOST and the kernel re-enumerates the pad on replug.
  * /apps/DoomWad.exe (v0.1.732) — loads /games/freedoom1.wad, builds E1M1
    with real 64x64 wall textures from TEXTURE1/PNAMES/patches and raycasts
    it into a GDI window with a HEALTH/AMMO HUD; W/S/A/D and LEFT/RIGHT
    arrow keys plus the mouse come from DirectInput8, F12 quits.
  * /apps/Tetris.exe (v0.1.732) — playable 10x20 Tetris in a GDI window,
    driven by the arrow keys and Space through DirectInput8.
  * /apps/Solitaire.exe (v0.1.732) — Klondike solitaire: mouse clicks and
    keyboard both move cards, the score is saved to /tmp/solitaire.hsc and
    reloaded on the next launch.

The real QEMU screenshots go to captures/pe-seh-01.png,
captures/pe-unwind-01.png, captures/pe-prop-01.png, captures/pe-input-01.png,
captures/pe-pad-01.png, captures/pe-doom-01.png, captures/pe-doom-02.png,
captures/pe-tetris-01.png, captures/pe-sol-01.png and captures/pe-sol-02.png.

Usage: python3 tests/test-pe-seh.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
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
    raise SystemExit("test-pe-seh: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, tail))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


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


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-seh: missing ISO %s (run make first)" % ISO)
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    # v0.1.716: the virtual USB gamepad server (QEMU usb-redir connects to
    # this Unix socket) must be listening before QEMU starts.
    pad_srv = GamepadServer(PAD, log=lambda s: print("  " + s)).start()
    args = ["qemu-system-x86_64", "-m", "512", "-display", "none",
            "-no-reboot", "-accel", "tcg,thread=multi",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-cdrom", ISO,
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
        qd = h.load_qd()
        mon = qd.Monitor(MON, LOG)
        mon.qmp = qd.Qmp(QMP)

        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=180.0,
                    what="desktop up")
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
        require(r"win32: exception code=0xc0000094 vector=0 rip=0x[0-9a-f]+ cr2=0x0",
                start=mark, what="divide error reported to Win32 runtime")
        require(r"win32: seh veh call 0x[0-9a-f]+", start=mark,
                what="vectored handler upcall")
        require(r"pe-seh: veh caught divide by zero", start=mark,
                what="vectored handler saw the divide error")
        require(r"win32: seh veh continued rip=0x[0-9a-f]+", start=mark,
                what="CONTINUE_EXECUTION resumed the context")
        require(r"pe-seh: veh result=0x0*5a5a", start=mark,
                what="vectored handler fixed RAX/RIP")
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
        require(r"pe-seh: veh removed=1 veh seen=5 filters=3", start=mark,
                what="vectored handler removed, counters right")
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

        print("[7] perun /apps/DoomWad.exe (WAD E1M1 raycast, DirectInput keyboard+mouse)")
        # Park the pointer in the terminal; DoomWad captures the mouse itself
        # and turns with the relative motion.
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/DoomWad.exe\n")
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
        require(r"pe-doom: window 480x300", start=mark, timeout=30.0,
                what="GDI window created")
        require(r"pe-doom: OK doom", start=mark, timeout=60.0,
                what="first raycaster frame rendered")
        require(r"pe-doom: hud health=100 ammo=50", start=mark, timeout=10.0,
                what="GDI HUD shows HEALTH 100 and AMMO 50")
        require(r"pe-doom: pos x=-416 y=256 angle=0 frame=\d+", start=mark,
                timeout=30.0, what="player at the E1M1 start")
        time.sleep(1.0)
        mon.wait_frames(3, timeout=10)
        # Raise the Doom window (title bar click) so the capture shows the
        # game. The click is global for DirectInput: it also fires one round.
        mon.click(400, 74)
        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-01.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.qmp.key_event("w", True)
        require(r"pe-doom: key W down", start=mark, timeout=10.0,
                what="DirectInput keyboard saw W pressed")
        time.sleep(1.6)
        mon.qmp.key_event("w", False)
        require(r"pe-doom: key W up", start=mark, timeout=10.0,
                what="DirectInput keyboard saw W released")
        m = re.search(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=(\d+)",
                      log_text()[mark:])
        moved = False
        for mm in re.finditer(r"pe-doom: pos x=(-?\d+) y=(-?\d+) angle=(-?\d+) frame=(\d+)",
                              log_text()[mark:]):
            if int(mm.group(1)) != -416 or int(mm.group(2)) != 256:
                moved = True
                break
        if not moved:
            raise SystemExit("test-pe-seh: DoomWad player did not move with W")
        print("  ok  W moved the camera (pos x/y changed)")
        angles = re.findall(r"pe-doom: pos x=-?\d+ y=-?\d+ angle=(-?\d+) frame=\d+",
                            log_text()[mark:])
        a0 = int(angles[-1]) if angles else 0
        mon.qmp.key_event("d", True)
        require(r"pe-doom: key D down", start=mark, timeout=10.0,
                what="DirectInput keyboard saw D (strafe) pressed")
        time.sleep(0.9)
        mon.qmp.key_event("d", False)
        require(r"pe-doom: key D up", start=mark, timeout=10.0,
                what="D released")
        mstart = len(log_text())
        hud_ammo = re.findall(r"pe-doom: hud health=100 ammo=(\d+)", log_text()[mark:])
        ammo_before = int(hud_ammo[-1]) if hud_ammo else 50
        mon.move_rel(35, 0)
        require(r"pe-doom: mouse dx=\d+", start=mstart, timeout=10.0,
                what="DirectInput mouse turned the camera")
        mon.qmp.button("left", True)
        require(r"pe-doom: fire ammo=%d\b" % (ammo_before - 1), start=mstart,
                timeout=10.0, what="left click fired and spent one round (ammo %d -> %d)"
                % (ammo_before, ammo_before - 1))
        require(r"pe-doom: hud health=100 ammo=%d\b" % (ammo_before - 1), start=mstart,
                timeout=10.0, what="GDI HUD ammo count went down by one")
        mon.qmp.button("left", False)
        turned = False
        deadline = time.time() + 8.0
        while time.time() < deadline and not turned:
            for mm in re.finditer(r"pe-doom: pos x=-?\d+ y=-?\d+ angle=(-?\d+) frame=\d+",
                                  log_text()[mstart:]):
                if int(mm.group(1)) != a0:
                    turned = True
                    break
            if not turned:
                time.sleep(0.2)
        if not turned:
            raise SystemExit("test-pe-seh: DoomWad angle did not change with the mouse")
        print("  ok  mouse turned the camera (angle %d -> new)" % a0)
        time.sleep(0.3)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-doom-02.png"),
                          130, 44, 560, 420)
            print("  cap captures/pe-doom-02.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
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
            deadline = time.time() + 8.0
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
        mon.qmp.key_event("f12", True)
        require(r"pe-doom: key F12 down", start=mark, timeout=10.0,
                what="F12 pressed")
        mon.qmp.key_event("f12", False)
        require(r"pe-doom: exit frames=\d+ x=-?\d+ y=-?\d+ angle=-?\d+", start=mark,
                timeout=15.0, what="DoomWad exited on F12 with its final position")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="DoomWad exit=0")
        if re.search(r"pe-doom: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: DoomWad printed FAIL")

        # The kernel keyboard decoder also feeds the terminal's character
        # ring, so keys pressed in a game can leave stray characters on the
        # shell line once the game exits: flush that line with an Enter.
        def flush_shell():
            time.sleep(0.4)
            mon.qmp.key_event("ret", True)
            time.sleep(0.1)
            mon.qmp.key_event("ret", False)
            time.sleep(0.6)

        print("[8] perun /apps/Tetris.exe (Tetris clavier: fleches + espace)")
        flush_shell()
        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/Tetris.exe\n")
        require(r"pe-tetris: start", start=mark, timeout=40.0,
                what="Tetris started")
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
        require(r"pe-tetris: exit frames=\d+ score=\d+ lines=\d+", start=mark,
                timeout=15.0, what="Tetris exited on F12 with its final score")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Tetris exit=0")
        if re.search(r"pe-tetris: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Tetris printed FAIL")

        print("[9] perun /apps/Solitaire.exe (Klondike souris + clavier, meilleurs scores)")
        flush_shell()
        def lclick():
            mon.qmp.button("left", True)
            time.sleep(0.12)
            mon.qmp.button("left", False)
            time.sleep(0.3)

        mon.move_to(tx + tw // 2, ty + qd.TERM_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/Solitaire.exe\n")
        require(r"pe-sol: start", start=mark, timeout=40.0,
                what="Solitaire started")
        require(r"pe-sol: highscores file /tmp/solitaire\.hsc", start=mark,
                timeout=10.0, what="high-scores file path chosen")
        require(r"pe-sol: highscores loaded n=0 best=0", start=mark, timeout=10.0,
                what="no high score yet on the first launch")
        require(r"pe-sol: deal seed=12345 stock=24 waste=0 foundations=0", start=mark,
                timeout=10.0, what="deterministic deal (seed 12345, 24 stock cards)")
        require(r"pe-sol: window 512x298", start=mark, timeout=10.0,
                what="Solitaire window created")
        require(r"pe-sol: OK solitaire", start=mark, timeout=30.0,
                what="first Solitaire frame drawn")
        time.sleep(0.5)
        # Real deterministic deal (seed 12345, suits S,H,D,C): tableau tops
        # QD, 3C, 7C, 6S, JH, 4C, JD; stock 24, first draws 6C, 5C, 5H, 7H, 6D.
        # (a) three draws with the keyboard (D): 6C, 5C, 5H (5H can go on 6S)
        def press_draw():
            mon.qmp.key_event("d", True)
            time.sleep(0.08)
            mon.qmp.key_event("d", False)
            time.sleep(0.25)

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

        vmark = len(log_text())
        mon.move_rel(-151, -104)
        if not sol_wait_vxy(105, 56, vmark):
            raise SystemExit("test-pe-seh: Solitaire virtual pointer did not reach (105,56)")
        print("  ok  mouse moved the game pointer to waste (105,56)")
        cstart = len(log_text())
        lclick()
        require(r"pe-sol: click x=105 y=56", start=cstart, timeout=10.0,
                what="left click on the waste recorded at (105,56)")
        require(r"pe-sol: select waste", start=cstart, timeout=10.0,
                what="waste top card (5H) selected with the mouse")
        vmark = len(log_text())
        mon.move_rel(144, 83)
        if not sol_wait_vxy(249, 139, vmark):
            raise SystemExit("test-pe-seh: Solitaire virtual pointer did not reach (249,139)")
        cstart = len(log_text())
        lclick()
        require(r"pe-sol: click x=249 y=139", start=cstart, timeout=10.0,
                what="left click on tableau 4 recorded at (249,139)")
        require(r"pe-sol: move waste -> tableau4 score=5 moves=1", start=cstart,
                timeout=10.0, what="mouse moved 5H onto the 6S of tableau 4 (+5)")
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
        # puts the red 6 on the black 7 (+5 -> score 8).
        kstart = len(log_text())
        mon.qmp.key_event("right", True)
        time.sleep(0.08)
        mon.qmp.key_event("right", False)
        time.sleep(0.2)
        require(r"pe-sol: key RIGHT down", start=kstart, timeout=10.0,
                what="RIGHT arrow moved the Solitaire cursor to the waste")
        mon.qmp.key_event("ret", True)
        time.sleep(0.08)
        mon.qmp.key_event("ret", False)
        time.sleep(0.2)
        require(r"pe-sol: key ENTER down", start=kstart, timeout=10.0,
                what="ENTER pressed")
        require(r"pe-sol: select waste", start=kstart, timeout=10.0,
                what="keyboard selected the 6D in the waste")
        for _ in range(7):
            mon.qmp.key_event("right", True)
            time.sleep(0.06)
            mon.qmp.key_event("right", False)
            time.sleep(0.12)
        require(r"pe-sol: key RIGHT up", start=kstart, timeout=10.0,
                what="RIGHT arrow moved the cursor to tableau 3")
        mon.qmp.key_event("ret", True)
        time.sleep(0.08)
        mon.qmp.key_event("ret", False)
        time.sleep(0.3)
        require(r"pe-sol: move waste -> tableau3 score=8 moves=2", start=kstart,
                timeout=10.0, what="keyboard moved 6D onto the 7C of tableau 3 (+5)")
        time.sleep(0.6)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-sol-01.png"),
                          195, 106, 520, 360)
            print("  cap captures/pe-sol-01.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.qmp.key_event("f12", True)
        require(r"pe-sol: key F12 down", start=mark, timeout=10.0,
                what="F12 pressed in Solitaire")
        mon.qmp.key_event("f12", False)
        require(r"pe-sol: highscore new score=8 rank=1", start=mark, timeout=15.0,
                what="score 8 entered the high-score list at rank 1")
        require(r"pe-sol: highscores saved n=1 best=8", start=mark, timeout=15.0,
                what="high scores written to /tmp/solitaire.hsc")
        require(r"pe-sol: exit score=8 moves=2", start=mark, timeout=15.0,
                what="Solitaire exited on F12 with score 8, 2 moves")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="Solitaire exit=0")
        if re.search(r"pe-sol: FAIL", log_text()[mark:]):
            raise SystemExit("test-pe-seh: Solitaire printed FAIL")

        print("[9b] perun /apps/Solitaire.exe (rechargement des meilleurs scores)")
        flush_shell()
        mark2 = len(log_text())
        mon.type_text("perun /apps/Solitaire.exe\n")
        require(r"pe-sol: start", start=mark2, timeout=40.0,
                what="Solitaire started a second time")
        require(r"pe-sol: highscores loaded n=1 best=8", start=mark2, timeout=10.0,
                what="high scores reloaded from /tmp/solitaire.hsc: n=1 best=8")
        require(r"pe-sol: deal seed=12345 stock=24 waste=0 foundations=0", start=mark2,
                timeout=10.0, what="second deal")
        require(r"pe-sol: OK solitaire", start=mark2, timeout=30.0,
                what="first frame of the second Solitaire run drawn")
        time.sleep(0.7)
        mon.wait_frames(3, timeout=10)
        try:
            shot_crop_png(mon, os.path.join(ROOT, "captures", "pe-sol-02.png"),
                          215, 118, 530, 350)
            print("  cap captures/pe-sol-02.png")
        except Exception as e:  # noqa: BLE001
            print("  (capture failed: %s)" % e)
        mon.qmp.key_event("d", True)
        require(r"pe-sol: key D down", start=mark2, timeout=10.0,
                what="D pressed in the second run")
        require(r"pe-sol: draw waste=1 stock=23 score=0", start=mark2, timeout=10.0,
                what="second run drew one card")
        mon.qmp.key_event("d", False)
        require(r"pe-sol: key D up", start=mark2, timeout=10.0, what="D released")
        mon.qmp.key_event("f12", True)
        require(r"pe-sol: key F12 down", start=mark2, timeout=10.0,
                what="F12 pressed in the second run")
        mon.qmp.key_event("f12", False)
        require(r"pe-sol: exit score=0 moves=0", start=mark2, timeout=15.0,
                what="second run exited with score 0")
        require(r"pe-sol: highscores saved n=1 best=8", start=mark2, timeout=15.0,
                what="high-score list unchanged (n=1 best=8)")
        require(r"pe: exit=0", start=mark2, timeout=40.0, what="second Solitaire exit=0")
        if re.search(r"pe-sol: FAIL", log_text()[mark2:]):
            raise SystemExit("test-pe-seh: Solitaire printed FAIL on the second run")

        print("TEST-PE-SEH OK: vectored handlers, __try/__except scope tables, "
              "unhandled filter, clean end on unhandled fault, machine alive, "
              "__try/__finally, RtlUnwind/RtlUnwindEx chain walk, filter CONTINUE, "
              "RtlUnwindEx from a filter + CONTINUE_EXECUTION, fault propagation "
              "to caller frames, DirectInput8 + precise timers, USB HID gamepad "
              "enumeration/state/POV/hotplug, playable Doom WAD raycast game with "
              "real wall textures, arrows and HUD, Tetris, Solitaire with persisted "
              "high scores")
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


if __name__ == "__main__":
    main()
