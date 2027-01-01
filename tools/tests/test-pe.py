#!/usr/bin/env python3
"""WindClone PE32+ / Win32 integration test (v0.1.508).

Boots the live ISO in QEMU, drives the real PS/2 keyboard through the QEMU
monitor (the same path the other scenarios use) and runs the two example PE
programs built by `make test-pe`:

  * build/apps/HelloConsole.exe — console PE32+ with imports, base relocations
    and a TLS callback, launched from the terminal with `perun`;
  * build/apps/HelloWindow.exe  — GUI PE32+ that registers a window class,
    creates and paints a window through kernel WM_PAINT upcalls, then quits;
  * HelloConsole.exe launched again through the Explorer file-open path
    (`explorer <file>`, the same handler a double-click uses);
  * build/apps/HelloDynamic.exe — GUI PE32+ that loads build/apps/HelloDll.dll
    at run time (LoadLibraryA), resolves its exports (GetProcAddress), calls
    its code and DllMain, paints the DLL banner, and unloads it (FreeLibrary);
    the real QEMU screenshot goes to captures/pe-dll-01.png.

The assertions read the kernel's serial log, not a screenshot: every marker
below is written by the PE loader, the Win32 runtime or the program's own
WriteConsoleA output, so the test proves the image really ran in ring 3.

Usage: python3 tools/tests/test-pe.py [windclone.iso]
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

ROOT = h.ROOT
ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = os.environ.get("WC_PE_LOG", "/tmp/wc-pe-test.log")
MON = os.environ.get("WC_PE_MON", "/tmp/wc-pe-mon")
QMP = os.environ.get("WC_PE_QMP", "/tmp/wc-pe-qmp")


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
    raise SystemExit("test-pe: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, tail))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def shot_crop_png(mon, path, cx, cy, cw, ch):
    """QEMU screendump, cropped to the interesting area, as a stdlib PNG.

    The full 1024x768 frame is dominated by the wallpaper and weights
    several hundred KiB; the window itself is the evidence and stays small:
    the crop is quantised to a 256-colour palette (5 bits per channel, most
    frequent buckets kept), about 5 KiB instead of 16 KiB.
    """
    tmp = os.environ.get("WC_PE_SHOT", "/tmp/wc-pe-dynamic.ppm")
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
        raise SystemExit("test-pe: missing ISO %s (run make first)" % ISO)

    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    args = ["qemu-system-x86_64", "-m", "512", "-display", "none",
            "-no-reboot", "-accel", "tcg,thread=multi",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-cdrom", ISO,
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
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
        time.sleep(0.8)

        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)  # raise the terminal
        time.sleep(0.3)

        # ---- 1. console PE from the terminal: perun -----------------------
        print("[1] perun /apps/HelloConsole.exe arg1")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloConsole.exe arg1\n")
        require(r"pe: exit=7", start=mark, timeout=40.0, what="pe: exit=7")
        seg = log_text()[mark:]
        m = re.search(r"pe: /apps/HelloConsole\.exe PE32\+ console image (\d+) bytes, (\d+) sections, base 0x([0-9a-f]+), relocations (\d+)", seg)
        if not m:
            raise SystemExit("test-pe: loader summary line missing:\n" + seg[-1500:])
        if int(m.group(3), 16) != 0x40000000:
            raise SystemExit("test-pe: image base is 0x%s, expected 0x40000000" % m.group(3))
        if int(m.group(4)) <= 0:
            raise SystemExit("test-pe: image was not relocated")
        print("  ok  loader mapped %s sections at 0x40000000, %s relocations"
              % (m.group(2), m.group(4)))
        require(r"pe: resolved (\d+) imports from win32\.dll at 0x([0-9a-f]+)", start=mark,
                what="imports bound to win32.dll")
        require(r"pe: tls template 5 bytes, callbacks 1", start=mark,
                what="TLS directory parsed")
        require(r"user: /apps/HelloConsole\.exe pe32\+, entry 0x[0-9a-f]+, entering ring 3 with its own pages",
                start=mark, what="entry in ring 3 with its own pages")
        require(r"pe-console: tls callback attach, template ok", start=mark,
                what="TLS callback ran before entry")
        require(r"pe-console: hello from a PE32\+ program", start=mark,
                what="WriteConsoleA output")
        require(r"pe-console: cmdline=/apps/HelloConsole\.exe arg1", start=mark,
                what="GetCommandLineA")
        require(r"pe-console: relocated pointer ok", start=mark,
                what="DIR64 relocation applied")
        require(r"pe-console: heap ok", start=mark, what="HeapAlloc/HeapFree")
        require(r"pe-console: file write ok", start=mark, what="CreateFileA/WriteFile")
        require(r"pe-console: file read: PE file write", start=mark,
                what="CreateFileA/ReadFile")
        mt = require(r"pe-console: ticks (\d+) ms after Sleep\(30\)", start=mark,
                     what="GetTickCount/Sleep")
        if int(mt.group(1)) < 20:
            raise SystemExit("test-pe: Sleep(30) elapsed only %s ms" % mt.group(1))
        require(r"pe-console: ExitProcess\(7\)", start=mark, what="ExitProcess(7)")
        require(r"win32: ExitProcess code 7", start=mark, what="kernel ExitProcess code 7")

        # ---- 2. GUI PE from the terminal: run -----------------------------
        print("[2] run /apps/HelloWindow.exe")
        mark = len(log_text())
        mon.type_text("run /apps/HelloWindow.exe\n")
        require(r"pe: exit=0", start=mark, timeout=40.0, what="pe: exit=0")
        seg = log_text()[mark:]
        if not re.search(r"pe: /apps/HelloWindow\.exe PE32\+ GUI image", seg):
            raise SystemExit("test-pe: GUI image summary missing:\n" + seg[-1500:])
        print("  ok  loader mapped GUI PE32+ image")
        require(r"win32: RegisterClassA WindClass", start=mark,
                what="RegisterClassA")
        require(r"win32: MessageBoxA 'PE window runtime ready' caption 'WindClone Win32'",
                start=mark, what="MessageBoxA")
        mw = require(r"win32: CreateWindowExA hwnd 0x[0-9a-f]+ (\d+)x(\d+) title 'Hello PE Window'",
                     start=mark, what="CreateWindowExA")
        if int(mw.group(1)) != 320 or int(mw.group(2)) != 200:
            raise SystemExit("test-pe: window is %sx%s, expected 320x200"
                             % (mw.group(1), mw.group(2)))
        require(r"win32: ShowWindow hwnd 0x[0-9a-f]+", start=mark, what="ShowWindow")
        require(r"win32: WM_PAINT hwnd 0x[0-9a-f]+", start=mark,
                what="WM_PAINT callback into ring 3 (BeginPaint/FillRect/TextOutA/EndPaint)")
        if "wm: explorer exe unsupported" in log_text()[mark:]:
            raise SystemExit("test-pe: GUI program reported as unsupported")

        # ---- 3. console PE through the Explorer file-open path ------------
        print("[3] explorer /apps/HelloConsole.exe")
        mark = len(log_text())
        mon.type_text("explorer /apps/HelloConsole.exe\n")
        require(r"wm: explorer pe (?:/)?apps/HelloConsole\.exe", start=mark,
                timeout=40.0, what="Explorer hands MZ file to PE loader")
        require(r"pe-console: ExitProcess\(7\)", start=mark, timeout=40.0,
                what="console ran from Explorer path")
        # Since 0.1.812 Explorer queues a real PE through win32_spawn (the
        # idle loop runs it detached) instead of calling the shell perun
        # path synchronously: the exit code is logged by the Win32 child
        # reaper rather than by the shell 'pe: exit=' line.
        require(r"(?:win32: child done '(?:/)?apps/HelloConsole\.exe' exit 7|pe: exit=7)",
                start=mark, what="Explorer-launched exit=7")

        # ---- 4. dynamic DLL: LoadLibraryA / GetProcAddress / FreeLibrary --
        print("[4] run /apps/HelloDynamic.exe (LoadLibraryA HelloDll.dll)")
        mark = len(log_text())
        mon.type_text("run /apps/HelloDynamic.exe\n")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (dynamic DLL)")
        seg = log_text()[mark:]
        if not re.search(r"pe: /apps/HelloDynamic\.exe PE32\+ GUI image \d+ bytes, "
                         r"\d+ sections, base 0x40000000, relocations [1-9]\d*", seg):
            raise SystemExit("test-pe: dynamic exe summary missing:\n" + seg[-1500:])
        m = require(r"pe: dll /apps/HelloDll\.dll PE32\+ DLL image (\d+) bytes, "
                    r"(\d+) sections, base 0x51000000, relocations (\d+), "
                    r"exports (\d+)", start=mark,
                    what="HelloDll.dll mapped at 0x51000000")
        if int(m.group(3)) <= 0 or int(m.group(4)) != 3:
            raise SystemExit("test-pe: HelloDll relocation/export count wrong: %s"
                             % m.group(0))
        require(r"pe: resolved \d+ imports for /apps/HelloDll\.dll from win32\.dll "
                r"at 0x50000000", start=mark,
                what="HelloDll imports bound to win32.dll")
        require(r"win32: LoadLibraryA 'HelloDll\.dll' -> 0x51000000", start=mark,
                what="LoadLibraryA returns the module base")
        require(r"pe-dll: DllMain attach", start=mark,
                what="DllMain DLL_PROCESS_ATTACH upcall in ring 3")
        require(r"win32: GetProcAddress DllBanner -> 0x51[0-9a-f]+", start=mark,
                what="GetProcAddress DllBanner")
        require(r"win32: GetProcAddress AddNumbers -> 0x51[0-9a-f]+", start=mark,
                what="GetProcAddress AddNumbers")
        require(r"win32: GetProcAddress DllGreet -> 0x51[0-9a-f]+", start=mark,
                what="GetProcAddress DllGreet")
        require(r"pe-dynamic: loaded HelloDll\.dll, AddNumbers\(20, 22\) = 42",
                start=mark, what="code in HelloDll computed 20 + 22 = 42")
        require(r"pe-dll: greeting from HelloDll\.dll", start=mark,
                what="HelloDll's own import WriteFile ran")
        require(r"pe-dynamic: banner: Hello from a dynamically loaded DLL!",
                start=mark, what="relocated pointer inside HelloDll (.data)")
        require(r"win32: RegisterClassA DynClass", start=mark,
                what="RegisterClassA on the dynamic exe")
        require(r"win32: CreateWindowExA hwnd 0x[0-9a-f]+ 320x180 title 'Dynamic DLL PE'",
                start=mark, what="CreateWindowExA 320x180 Dynamic DLL PE")
        require(r"win32: WM_PAINT hwnd 0x[0-9a-f]+", start=mark,
                what="WM_PAINT callback painted the DLL banner")
        require(r"pe-dll: DllMain detach", start=mark,
                what="DllMain DLL_PROCESS_DETACH upcall in ring 3")
        require(r"pe-dynamic: FreeLibrary ok", start=mark, what="FreeLibrary ok")
        require(r"win32: FreeLibrary 0x51000000", start=mark,
                what="FreeLibrary unmapped the DLL")
        require(r"win32: LoadLibraryA failed 'NoSuchDll\.dll'", start=mark,
                what="LoadLibraryA refuses a missing DLL")
        require(r"win32: LoadLibraryA system 'kernel32\.dll' -> 0x50000000", start=mark,
                what="LoadLibraryA returns the WIN32.DLL handle for kernel32.dll")
        require(r"win32: GetProcAddress GetTickCount -> 0x5000[0-9a-f]+", start=mark,
                what="GetProcAddress resolves kernel32!GetTickCount in WIN32.DLL")
        require(r"win32: GetProcAddress ordinal 12 -> 0x5000[0-9a-f]+", start=mark,
                what="GetProcAddress resolves an API number as an ordinal")
        require(r"win32: FreeLibrary system 0x50000000 ignored", start=mark,
                what="FreeLibrary leaves the system DLL mapped")
        require(r"pe-dynamic: last-error set/get ok", start=mark,
                what="SetLastError/GetLastError agree (42)")
        require(r"pe-dynamic: last-error 126 on missing dll", start=mark,
                what="LoadLibraryA failure sets ERROR_MOD_NOT_FOUND (126)")
        require(r"pe-dynamic: system dll kernel32\.dll loaded", start=mark,
                what="LoadLibraryA(kernel32.dll) succeeded in ring 3")
        require(r"pe-dynamic: GetProcAddress kernel32!GetTickCount ok", start=mark,
                what="GetTickCount called through the system handle")
        require(r"pe-dynamic: GetProcAddress ordinal 12 ok", start=mark,
                what="ordinal 12 returns the same GetTickCount address")
        require(r"pe-dynamic: last-error 127 on missing export", start=mark,
                what="GetProcAddress failure sets ERROR_PROC_NOT_FOUND (127)")
        require(r"pe-dynamic: system FreeLibrary ok", start=mark,
                what="FreeLibrary on the system handle returns success")
        require(r"pe-dynamic: last-error 2 on missing file", start=mark,
                what="CreateFileA failure sets ERROR_FILE_NOT_FOUND (2)")
        time.sleep(1.0)
        shot_crop_png(mon, os.path.join(h.CAPTURES, "pe-dll-01.png"),
                      165, 75, 560, 330)
        print("  ok  capture: captures/pe-dll-01.png")

        # ---- 5. Win32 threads: CreateThread/WaitForSingleObject/CRITICAL --
        print("[5] run /apps/HelloThreads.exe (CreateThread, ExitThread, WaitForSingleObject, critical section)")
        mark = len(log_text())
        mon.type_text("run /apps/HelloThreads.exe\n")
        require(r"pe: exit=0", start=mark, timeout=60.0,
                what="pe: exit=0 (threads)")
        seg = log_text()[mark:]
        if not re.search(r"pe: /apps/HelloThreads\.exe PE32\+ GUI image \d+ bytes, "
                         r"\d+ sections, base 0x40000000, relocations [1-9]\d*", seg):
            raise SystemExit("test-pe: threads exe summary missing:\n" + seg[-1500:])
        require(r"win32: thread tid 2 stack 0x7004[0-9a-f]+", start=mark,
                what="thread 1 has its own stack at 0x70040000")
        require(r"win32: thread tid 3 stack 0x7008[0-9a-f]+", start=mark,
                what="thread 2 stack")
        require(r"win32: thread tid 4 stack 0x700c[0-9a-f]+", start=mark,
                what="thread 3 stack")
        require(r"win32: CreateThread start 0x40[0-9a-f]+ param 0x0 -> handle 0x2",
                start=mark, what="CreateThread spinner -> handle 2")
        sp = require(r"pe-threads: spinner counter=(\d+) wait=0", start=mark,
                     timeout=40.0, what="spinner ran while main was in Sleep (real preemption)")
        if int(sp.group(1)) < 50:
            raise SystemExit("test-pe: spinner counter only %s, expected preemption"
                             % sp.group(1))
        require(r"win32: WaitForSingleObject 0x2 blocks tid 1", start=mark,
                what="main blocked in WaitForSingleObject on the spinner")
        require(r"win32: ExitThread tid 2 code 77", start=mark,
                what="spinner ExitThread(77)")
        for n in (1, 2, 3):
            require(r"pe-threads: worker %d in critical section #%d tid=\d+" % (n, n),
                    start=mark, timeout=40.0,
                    what="worker %d entered critical section #%d" % (n, n))
        require(r"win32: EnterCriticalSection blocks tid \d+", start=mark,
                what="EnterCriticalSection blocked a waiter")
        require(r"win32: LeaveCriticalSection wakes waiters", start=mark,
                what="LeaveCriticalSection woke waiters")
        require(r"win32: ExitThread tid 3 code 101", start=mark,
                what="ExitThread code 101")
        require(r"win32: ExitThread tid 4 code 102", start=mark,
                what="ExitThread code 102")
        require(r"win32: ExitThread tid 5 code 103", start=mark,
                what="ExitThread code 103")
        require(r"pe-threads: WaitForSingleObject = 0 0 0, order=1,2,3, seq=3",
                start=mark, what="WaitForSingleObject joined the 3 workers in order")
        require(r"pe-threads: joined 3 workers order=1,2,3", start=mark,
                what="final join line")
        require(r"win32: ExitThread tid 6 code 201", start=mark,
                what="ExitThread contender code 201")
        require(r"win32: ExitThread tid 8 code 203", start=mark,
                what="ExitThread contender code 203")
        require(r"pe-threads: contention ok, 3 contenders serialized", start=mark,
                what="critical section serialized 3 contenders")
        tp = require(r"pe-threads: timer preemption counter=(\d+) wait=0 exitcode=55",
                     start=mark, timeout=40.0,
                     what="pure compute worker preempted by the timer tick, exit code 55")
        if int(tp.group(1)) < 1000:
            raise SystemExit("test-pe: pure compute counter only %s" % tp.group(1))
        require(r"win32: CreateMutexA -> handle 0x3\d+", start=mark, what="CreateMutexA")
        require(r"win32: ReleaseMutex wakes waiters", start=mark, what="ReleaseMutex woke a waiter")
        require(r"win32: CreateEventA -> handle 0x3\d+", start=mark, what="CreateEventA")
        require(r"win32: SetEvent wakes waiters", start=mark, what="SetEvent woke the waiter")
        require(r"win32: CreateSemaphoreA -> handle 0x3\d+", start=mark, what="CreateSemaphoreA")
        require(r"win32: ReleaseSemaphore wakes waiters", start=mark, what="ReleaseSemaphore woke waiters")
        require(r"pe-threads: sync mutex_total=2 event=0,258 sem=0,0,258", start=mark,
                timeout=40.0, what="mutex/event/semaphore and timed waits (258 = WAIT_TIMEOUT)")
        require(r"pe-threads: sync ok", start=mark, what="sync summary ok")
        require(r"win32: CreateWindowExA hwnd 0x[0-9a-f]+ 320x160 title 'Win32 Threads PE'",
                start=mark, what="CreateWindowExA 320x160 Win32 Threads PE")
        require(r"win32: WM_PAINT hwnd 0x[0-9a-f]+", start=mark,
                what="WM_PAINT painted the thread results")
        time.sleep(1.0)
        shot_crop_png(mon, os.path.join(h.CAPTURES, "pe-threads-01.png"),
                      165, 75, 560, 330)
        print("  ok  capture: captures/pe-threads-01.png")

        # ---- 6. delay-load imports (v0.1.591) -----------------------------
        print("[6] perun /apps/HelloDelay.exe (delay-load directory 13)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloDelay.exe\n")
        require(r"pe: delay imports 2 from win32\.dll for /apps/HelloDelay\.exe "
                r"at 0x50000000 \(1 descriptor\)", start=mark, timeout=40.0,
                what="delay-import descriptor parsed, name + ordinal bound")
        require(r"pe: memory protections rx=\d+ rw=\d+ ro=\d+ \(nx=1\)",
                start=mark, what="section protections applied (RX/RW/NX)")
        require(r"pe-delay: delay IAT before call slot0=1 slot1=1", start=mark,
                what="delay IAT filled before entry (no lazy helper needed)")
        require(r"pe-delay: GetTickCount by name ok", start=mark,
                what="delay import by name executed")
        md = require(r"pe-delay: Sleep by ordinal ok, elapsed=(\d+) ms", start=mark,
                     what="delay import by ordinal executed")
        if int(md.group(1)) < 10:
            raise SystemExit("test-pe: delayed Sleep(20) elapsed only %s ms" % md.group(1))
        require(r"pe-delay: done", start=mark, what="delay example done")
        require(r"pe: exit=0", start=mark, what="delay example exit=0")
        shot_crop_png(mon, os.path.join(h.CAPTURES, "pe-delay-01.png"),
                      tx, ty, tw, qd.TERM_H)
        print("  ok  capture: captures/pe-delay-01.png")

        # ---- 7. section protections enforced by the MMU (v0.1.591) --------
        print("[7] perun /apps/HelloProtect.exe (write .text must fault)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloProtect.exe\n")
        mt = require(r"pe-protect: writing \.text at 0x([0-9a-f]+)", start=mark,
                     timeout=40.0, what="program reached the .text write probe")
        target = int(mt.group(1), 16)
        require(r"CPU EXCEPTION: page fault \(ring 3\)", start=mark,
                what="write to RX .text raised a ring-3 page fault")
        mc = require(r"(?:FAULT usermode vector 14 sig 11 cr2|cr2=)0x([0-9a-f]+)",
                     start=mark, what="page fault reports the faulting address")
        cr2 = int(mc.group(1), 16)
        if cr2 != target:
            raise SystemExit("test-pe: write fault cr2 0x%x != .text 0x%x"
                             % (cr2, target))
        require(r"user: faulted - back to ring 0 with code -11", start=mark,
                what="process terminated by signal 11, machine kept running")
        if re.search(r"pe-protect: FAIL \.text write allowed", log_text()[mark:]):
            raise SystemExit("test-pe: .text write unexpectedly succeeded")

        print("[8] perun /apps/HelloNX.exe (execute .data must fault)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloNX.exe\n")
        mt = require(r"pe-nx: data exec at 0x([0-9a-f]+)", start=mark,
                     timeout=40.0, what="program reached the .data exec probe")
        target = int(mt.group(1), 16)
        require(r"CPU EXCEPTION: page fault \(ring 3\)", start=mark,
                what="jump into NX .data raised a ring-3 page fault")
        mc = require(r"(?:FAULT usermode vector 14 sig 11 cr2|cr2=)0x([0-9a-f]+)",
                     start=mark, what="NX fault reports the faulting address")
        cr2 = int(mc.group(1), 16)
        if cr2 != target:
            raise SystemExit("test-pe: exec fault cr2 0x%x != .data 0x%x"
                             % (cr2, target))
        require(r"user: faulted - back to ring 0 with code -11", start=mark,
                what="NX process terminated by signal 11, machine kept running")
        if re.search(r"pe-nx: FAIL \.data execution allowed", log_text()[mark:]):
            raise SystemExit("test-pe: .data execution unexpectedly succeeded")

        # ---- 9. extended Win32 APIs (v0.1.604) ----------------------------
        print("[9] perun /apps/HelloWin32.exe (files, vmem, TLS, GDI, input, winmm)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloWin32.exe\n")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (extended Win32 example)")
        require(r"pe-win32: module /apps/HelloWin32\.exe", start=mark,
                what="GetModuleFileNameA")
        require(r"pe-win32: sysdir C:\\Windows\\System32", start=mark,
                what="GetSystemDirectoryA")
        require(r"pe-win32: modulehandle ok", start=mark, what="GetModuleHandleA")
        require(r"pe-win32: env ok", start=mark, what="GetEnvironmentVariableA")
        require(r"pe-win32: systeminfo page=4096 arch=9", start=mark,
                what="GetSystemInfo AMD64")
        require(r"pe-win32: file write=ok size=13 seek=6 read=ok attr=archive",
                start=mark, what="GetFileSize/SetFilePointer/GetFileAttributesA")
        require(r"pe-win32: find ok move=ok mkdir=ok delete=ok", start=mark,
                what="FindFirstFileA/MoveFileA/CreateDirectoryA/DeleteFileA")
        require(r"pe-win32: cwd / temp=/tmp/ type=2", start=mark,
                what="GetCurrentDirectoryA/GetTempPathA/GetFileType")
        require(r"pe-win32: memmap write=ok protect=ok ro_refused=ok free=ok", start=mark,
                what="VirtualAlloc write/read, PAGE_READONLY refusal, VirtualFree")
        require(r"pe-win32: vmem ok local=ok tls=ok", start=mark,
                what="VirtualAlloc/VirtualProtect/VirtualFree, LocalAlloc, TLS")
        require(r"pe-win32: strings ok wide=ok", start=mark,
                what="lstr* and MultiByteToWideChar/WideCharToMultiByte")
        require(r"wide-ok", start=mark, what="WriteConsoleW")
        require(r"pe-win32: clocks freq=10 advance=ok year=2026 tick=1 timegettime=1",
                start=mark, what="QueryPerformanceCounter/timers/GetSystemTime/timeGetTime")
        require(r"pe-win32: joy numdevs=0 pos=167", start=mark,
                what="winmm joyGetNumDevs/joyGetPosEx (unplugged, honest)")
        require(r"pe-win32: window rect=300x190 text=ok cursor=ok capture=ok "
                r"metrics=1024 focus=(?:ok|idle) keya=0", start=mark,
                what="user32 window/cursor/capture/GetAsyncKeyState")
        require(r"pe-win32: gdi shapes ok", start=mark,
                what="GDI Rectangle/Ellipse/Polygon/LineTo/SetPixel/GetPixel/DrawTextA")
        require(r"pe-win32: gdi dib section ok", start=mark,
                what="CreateDIBSection + BitBlt")
        require(r"pe-win32: gdi stretchdibits ok", start=mark,
                what="StretchDIBits")
        require(r"pe-win32: timer hits=1", start=mark, what="SetTimer/KillTimer/WM_TIMER")
        require(r"pe-win32: done", start=mark, what="extended example finished")

        # ---- 10. jeux/compat .exe (v0.1.764) ------------------------------
        print("[10] perun /apps/HelloCompat.exe writer then reader")
        mark = len(log_text())
        mon.type_text("set WCENVTEST=compat\n")
        require(r"shell: (?:[a-z]+ )?set WCENVTEST=compat", start=mark,
                timeout=20.0, what="shell env WCENVTEST=compat")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe writer\n")
        require(r"pe-compat: mode writer", start=mark, timeout=30.0,
                what="HelloCompat writer mode")
        require(r"ucrt: qsort compare", start=mark, what="qsort comparator upcalls")
        require(r"pe-compat: qsort ok", start=mark, what="qsort sorted 9 ints")
        require(r"ucrt: bsearch compare", start=mark,
                what="bsearch comparator upcalls")
        require(r"pe-compat: bsearch ok", start=mark,
                what="bsearch found 19 and missed 77")
        require(r"ucrt: _stat64 '/tmp' type dir", start=mark,
                what="_stat64 on a directory")
        require(r"pe-compat: stat dir ok", start=mark, what="_stat64 dir mode")
        require(r"ucrt: _stat64 '/tmp/compat_stat\.txt' type file size 15",
                start=mark, what="_stat64 on a file with real size")
        require(r"pe-compat: stat file ok size=15", start=mark,
                what="_stat64 file ok")
        require(r"win32: GetEnvironmentStringsA \d+ entries", start=mark,
                what="GetEnvironmentStringsA real environment")
        require(r"pe-compat: envstrings ok entries=\d+", start=mark,
                what="WCENVTEST=compat in the environment block")
        require(r"win32: CreatePipe read 0x6a000000", start=mark,
                what="CreatePipe anonymous pipe")
        require(r"pe-compat: createpipe ok", start=mark,
                what="WriteFile/ReadFile on the pipe")
        require(r"ucrt: _popen 'echo popen-ro-764' mode 'r' exit 0 bytes",
                start=mark, timeout=40.0,
                what="_popen read ran /bin/sh -c and captured stdout")
        require(r"pe-compat: popen read got 'popen-ro-764", start=mark,
                what="_popen read data")
        require(r"pe-compat: popen read ok", start=mark, what="_popen read ok")
        require(r"ucrt: _pclose 'cat > /tmp/compat_popen_w\.txt' mode 'w' exit 0",
                start=mark, timeout=40.0,
                what="_popen write ran /bin/sh -c at _pclose")
        require(r"pe-compat: popen write file 'popen-wr-764", start=mark,
                what="_popen write fed the child stdin")
        require(r"pe-compat: popen write ok", start=mark, what="_popen write ok")
        require(r"win32: CreateFileMappingA 'WC_COMPAT_SHARE_764' pages 1",
                start=mark, what="CreateFileMappingA named section")
        require(r"win32: MapViewOfFile 'WC_COMPAT_SHARE_764' va 0x68000000",
                start=mark, what="MapViewOfFile mapped the section")
        require(r"win32: UnmapViewOfFile va 0x68000000", start=mark,
                what="UnmapViewOfFile")
        require(r"pe-compat: shm write ok", start=mark, what="shared memory written")
        require(r"win32: CreateDIBSection 48x32 24 bpp", start=mark,
                what="CreateDIBSection 48x32 24bpp")
        require(r"pe-compat: dib draw lit=\d+", start=mark,
                what="GDI drawing on the DIB surface")
        require(r"pe-compat: dib surface ok", start=mark, what="DIB surface ok")
        require(r"pe-compat: done", start=mark, what="HelloCompat writer done")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (HelloCompat writer)")

        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe reader\n")
        require(r"pe-compat: mode reader", start=mark, timeout=30.0,
                what="HelloCompat reader mode")
        require(r"win32: OpenFileMappingA not found 'WC_COMPAT_SHARE_764'",
                start=mark, timeout=40.0,
                what="second process sees the released named section")
        require(r"pe-compat: shm released err=2 ok", start=mark,
                what="OpenFileMappingA fails with ERROR_FILE_NOT_FOUND")
        require(r"pe-compat: shm fresh zero ok", start=mark,
                what="fresh section starts zeroed")
        require(r"pe-compat: shm read ok", start=mark, what="shm read ok")
        require(r"pe-compat: done", start=mark, what="HelloCompat reader done")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (HelloCompat reader)")

        # ---- 11. jeux/compat .exe (v0.1.770) ------------------------------
        print("[11] HelloCompat filemap/fileops/wincreate and /apps/snakeqr.exe")

        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe filemapwrite\n")
        require(r"win32: CreateFileMappingA '/tmp/compat_map\.bin' pages 3 file size 12288",
                start=mark, timeout=30.0,
                what="CreateFileMappingA on a real file")
        require(r"win32: MapViewOfFile '/tmp/compat_map\.bin' va 0x[0-9a-f]+ offset 4096 pages 1",
                start=mark, what="MapViewOfFile at real offset 4096")
        require(r"win32: flushed file mapping '/tmp/compat_map\.bin' 12288 bytes",
                start=mark, what="file-backed section flushed to disk")
        require(r"pe-compat: filemap writer view 'PAGE1-ORIGINAL-768'",
                start=mark, what="writer read the file bytes at offset 4096")
        require(r"pe-compat: filemap write ok", start=mark,
                what="filemap write ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (filemapwrite)")

        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe filemapread\n")
        require(r"win32: CreateFileMappingA '/tmp/compat_map\.bin' pages 3 file size 12288",
                start=mark, timeout=30.0,
                what="second process mapped the same file")
        require(r"win32: MapViewOfFile '/tmp/compat_map\.bin' va 0x[0-9a-f]+ offset 4096 pages 1",
                start=mark, what="second process mapped offset 4096")
        require(r"pe-compat: filemap reader offset 4096 'WRITTEN-AT-4096'",
                start=mark, timeout=30.0,
                what="second process read bytes written at offset 4096")
        require(r"pe-compat: filemap bad offset ok", start=mark,
                what="non page-aligned MapViewOfFile offset refused (87)")
        require(r"pe-compat: filemap read ok", start=mark,
                what="filemap read ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (filemapread)")

        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe fileops\n")
        require(r"win32: GetFileAttributesExA '/tmp/compat_ops/alpha\.txt'",
                start=mark, timeout=30.0,
                what="GetFileAttributesExA")
        require(r"pe-compat: find wildcard=2", start=mark,
                what="FindFirstFileA '*.txt' matched only two .txt files")
        require(r"win32: GetFileTime write \d+", start=mark,
                what="GetFileTime")
        require(r"win32: SetFileTime mtime 1704164645", start=mark,
                what="SetFileTime set 2024-01-02 03:04:05 UTC")
        require(r"pe-compat: file time=ok", start=mark, what="file time ok")
        require(r"win32: SetFileAttributesA '/tmp/compat_ops/beta\.txt'",
                start=mark, what="SetFileAttributesA readonly on/off")
        require(r"pe-compat: file attrs=ok", start=mark, what="file attrs ok")
        require(r"win32: CopyFileA '/tmp/compat_ops/alpha\.txt' -> '/tmp/compat_ops/copy\.txt'",
                start=mark, what="CopyFileA")
        require(r"win32: MoveFileExA '/tmp/compat_ops/moved\.txt' -> '/tmp/compat_ops/copy\.txt' flags 0x1",
                start=mark, what="MoveFileExA with MOVEFILE_REPLACE_EXISTING")
        require(r"pe-compat: copy move=ok", start=mark, what="copy/move ok")
        require(r"win32: GetFullPathNameA '/tmp/compat_ops/alpha\.txt'",
                start=mark, what="GetFullPathNameA resolved '..' segments")
        require(r"pe-compat: fullpath '/tmp/compat_ops/alpha\.txt' ok",
                start=mark, what="full path ok")
        require(r"win32: GetTempFileNameA '/tmp/wct[0-9A-F]{4}\.tmp'",
                start=mark, what="GetTempFileNameA created a unique file")
        require(r"pe-compat: tempfile ok", start=mark, what="temp file ok")
        require(r"win32: RemoveDirectoryA '/tmp/compat_ops'", start=mark,
                what="RemoveDirectoryA")
        require(r"pe-compat: rmdir ok", start=mark, what="rmdir ok")
        require(r"win32: CreateCompatibleBitmap 32x24 32 bpp handle 0x[0-9a-f]+",
                start=mark, what="CreateCompatibleBitmap real 32bpp surface")
        require(r"win32: DrawEdge edge 0x5 flags 0xf", start=mark,
                what="DrawEdge 3D bevel on the bitmap")
        require(r"pe-compat: gdi bitmap=ok", start=mark,
                what="offscreen GDI bitmap + DrawEdge + GetSysColor ok")
        require(r"pe-compat: fileops ok", start=mark, what="fileops all ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (fileops)")

        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe wincreate\n")
        require(r"win32: CreateWindowA hwnd 0x1 320x200 title 'Compat CreateWindowA'",
                start=mark, timeout=30.0, what="CreateWindowA id 473")
        require(r"pe-compat: CreateWindowA ok", start=mark,
                what="CreateWindowA returned a hwnd")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (wincreate)")

        mark = len(log_text())
        mon.type_text("perun /apps/snakeqr.exe\n")
        require(r"pe: /apps/snakeqr\.exe PE32\+ GUI image", start=mark,
                timeout=35.0, what="snakeqr.exe is a real GUI PE32+")
        require(r"win32: RegisterClassA SNAKE", start=mark,
                what="snakeqr.exe registered class SNAKE")
        require(r"win32: CreateWindowExA hwnd 0x1 640x480 title 'SNAKE'",
                start=mark, what="snakeqr.exe created its 640x480 window")
        require(r"win32: SetTimer id 1 every 150 ms", start=mark,
                what="snakeqr.exe timer running")
        require(r"win32: WM_PAINT hwnd 0x1", start=mark,
                what="snakeqr.exe painted through ring-3 WM_PAINT")
        mon.key("right")
        require(r"win32: WM_KEYDOWN 39", start=mark,
                what="snakeqr.exe got VK_RIGHT")
        time.sleep(0.7)
        mon.key("alt-f4")
        require(r"pe: exit=0", start=mark, timeout=20.0,
                what="snakeqr.exe closed and exited 0")
        # ---- 12. PE resources and string tables (v0.1.769) ---------------
        print("[12] perun /apps/HelloResource.exe (FindResourceA/W, LoadResource, LoadStringA/W)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloResource.exe\n")
        require(r"pe-rsrc: module ok", start=mark, what="GetModuleHandleA(0)")
        require(r"pe-rsrc: named type size=18 text=ok", start=mark,
                what="FindResourceA named type CUSTOM + LoadResource/LockResource")
        require(r"pe-rsrc: rcdataW size=25 text=ok", start=mark,
                what="FindResourceW RCDATA + SizeofResource")
        require(r"pe-rsrc: stringA n=16 text=ok", start=mark,
                what="LoadStringA from STRINGTABLE block")
        require(r"pe-rsrc: stringW n=18 text=ok", start=mark,
                what="LoadStringW Unicode string")
        require(r"pe-rsrc: missing name err=1814", start=mark,
                what="FindResource missing name sets ERROR_RESOURCE_NAME_NOT_FOUND")
        require(r"pe-rsrc: missing type err=1813", start=mark,
                what="FindResource missing type sets ERROR_RESOURCE_TYPE_NOT_FOUND")
        require(r"pe: exit=0", start=mark, what="HelloResource.exe exit=0")

        # ---- 13. forwarded and ordinal exports from a home DLL (v0.1.769) --
        print("[13] perun /apps/HelloFwd.exe (GetProcAddress ordinal + forwarded export)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloFwd.exe\n")
        require(r"win32: LoadLibraryA 'HelloFwd\.dll' -> 0x51[0-9a-f]+", start=mark,
                what="LoadLibraryA HelloFwd.dll")
        require(r"pe-fwd: load ok", start=mark, what="home DLL loaded")
        require(r"pe-fwd: ordinal1 AddN=42 ok", start=mark,
                what="GetProcAddress(h, MAKEINTRESOURCE(1)) resolves ordinal export")
        require(r"pe-fwd: name AddN=42 ok", start=mark,
                what="GetProcAddress by name")
        require(r"pe-fwd: forward SleepFwd ok", start=mark,
                what="forwarded export SleepFwd = KERNEL32.Sleep runs")
        require(r"pe-fwd: forward ordinal2 same", start=mark,
                what="forwarded export resolved by ordinal")
        require(r"pe-fwd: missing ", start=mark,
                what="GetProcAddress unknown name starts")
        require(r"win32: GetProcAddress NoSuchExport -> failed[\s\S]*?\nnull\r?\n", start=mark,
                what="GetProcAddress unknown name returns NULL")
        require(r"pe-fwd: done", start=mark, what="forward/ordinal example finished")
        require(r"pe: exit=0", start=mark, what="HelloFwd.exe exit=0")

        # ---- 14. named file-backed mapping across two processes (v0.1.781) --
        print("[14] HelloCompat named file mapping offset 4096, writer then reader")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe filemapnamedwrite\n")
        require(r"win32: CreateFileMappingA 'WC_FILEMAP_NAMED_781' pages 3 file size 12288",
                start=mark, timeout=30.0,
                what="CreateFileMappingA named on a real file")
        require(r"win32: MapViewOfFile 'WC_FILEMAP_NAMED_781' va 0x[0-9a-f]+ offset 4096 pages 1",
                start=mark, what="writer mapped offset 4096")
        require(r"win32: flushed file mapping '/tmp/compat_named\.bin' 12288 bytes",
                start=mark, what="named file mapping flushed to disk")
        require(r"pe-compat: filemap named writer offset 4096 'B{18}'", start=mark,
                what="writer read page 1 at offset 4096")
        require(r"pe-compat: filemap named write ok", start=mark,
                what="writer wrote NAMED-WRITTEN-4096 at offset 4096")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (filemapnamedwrite)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe filemapnamedread\n")
        require(r"win32: OpenFileMappingA not found 'WC_FILEMAP_NAMED_781'",
                start=mark, timeout=30.0,
                what="second process sees the released mapping name")
        require(r"pe-compat: filemap named released ok", start=mark,
                what="previously named mapping is gone")
        require(r"win32: CreateFileMappingA 'WC_FILEMAP_NAMED_781' pages 3 file size 12288",
                start=mark, timeout=30.0,
                what="second process recreated the mapping from the file")
        require(r"win32: MapViewOfFile 'WC_FILEMAP_NAMED_781' va 0x[0-9a-f]+ offset 4096 pages 1",
                start=mark, what="second process mapped offset 4096")
        require(r"pe-compat: filemap named reader offset 4096 'NAMED-WRITTEN-4096'",
                start=mark, timeout=30.0,
                what="second process read bytes written at offset 4096")
        require(r"pe-compat: filemap named read ok", start=mark,
                what="named file mapping read ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (filemapnamedread)")

        # ---- 15. Win32 W APIs and SYSTEMTIME/FILETIME conversions (v0.1.781) --
        print("[15] HelloCompat wideops (SetCurrentDirectoryW, GetTempPathW, attributs W, heures)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe wideops\n")
        require(r"pe-compat: wideops time=ok dir=ok files=ok", start=mark,
                timeout=30.0, what="SYSTEMTIME/FILETIME round trip and W dir/file APIs")
        require(r"pe-compat: wideops ok", start=mark, what="wideops ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (wideops)")

        # ---- 16. Registry store across two processes (v0.1.811) -------------
        print("[16] HelloCompat registry write/read in a second process")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe regwrite\n")
        require(r"pe-compat: registry write=ok", start=mark, timeout=30.0,
                what="registry create/set works")
        require(r"pe-compat: registry write ok", start=mark, what="registry write ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (regwrite)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe regread\n")
        require(r"pe-compat: registry read=ok", start=mark, timeout=30.0,
                what="second process reads registry values and enumerates keys")
        require(r"pe-compat: registry read ok", start=mark, what="registry read ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (regread)")

        # ---- 17. Thread priority, UTC timezone, GDI font/pen (v0.1.811) -----
        print("[17] HelloCompat api801 (thread priority, timezone, CreateFontA, ExtCreatePen)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe api801\n")
        require(r"pe-compat: api801 thread=ok tz=ok font=ok pen=ok heap=ok", start=mark,
                timeout=30.0, what="api801 extras ok")
        require(r"pe-compat: api801 ok", start=mark, what="api801 ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (api801)")

        # ---- 18. ReadFile/WriteFile with OVERLAPPED offsets, incl. > 4 GiB --
        print("[18] HelloCompat overlap (positioned I/O at 16 and 0x100000010)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe overlap\n")
        require(r"pe-compat: overlap16=ok high64=ok size=ok", start=mark,
                timeout=30.0, what="OVERLAPPED offset 16 and high 64-bit offset ok")
        require(r"pe-compat: overlap ok", start=mark, what="overlap ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (overlap)")

        # ---- 19. Async OVERLAPPED completion and offsets (v0.1.854) --------
        print("[19] HelloCompat asyncio (OVERLAPPED pending/completion/offset/EOF)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe asyncio\n")
        require(r"pe-compat: async null=ok pending=ok completion=ok eof=ok overlap2=ok pos=ok high87=ok at4096=ok gap=ok",
                start=mark, timeout=35.0,
                what="async OVERLAPPED pending, completion, EOF, two ops, file position, high-offset 87, offset 4096 and zero gap ok")
        require(r"win32: WriteFile async pending ov 0x[0-9a-f]+ offset 4096 len 8",
                start=mark, what="kernel logged pending async write at offset 4096")
        require(r"win32: WriteFile async pending ov 0x[0-9a-f]+ offset 8 len 6",
                start=mark, what="kernel logged pending async write at offset 8")
        require(r"win32: async IO complete ov 0x[0-9a-f]+ bytes 6 status 0",
                start=mark, what="kernel logged async completion with 6 bytes")
        require(r"pe-compat: asyncio ok", start=mark, what="asyncio ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (asyncio)")

        # ---- 20. Completed Win32 stubs (v0.1.854) --------------------------
        print("[20] HelloCompat stubs (IOCP, locks, info, FlushViewOfFile, AddDllDirectory, VCH)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe stubs\n")
        require(r"pe-compat: stubs iocp=ok lock=ok info=ok flush=ok dll=ok vch=ok notify=ok peek=ok",
                start=mark, timeout=30.0,
                what="IOCP, locks, file info, FlushViewOfFile, AddDllDirectory, VCH and PeekNamedPipe ok")
        require(r"win32: PeekNamedPipe avail 8 read 3", start=mark,
                what="PeekNamedPipe reported 8 buffered bytes and copied 3")
        require(r"win32: GetQueuedCompletionStatusEx port 0x7100 entries 2",
                start=mark, what="IOCP dequeued two posted entries")
        require(r"win32: LockFileEx offset 0 len 10", start=mark,
                what="exclusive lock recorded")
        require(r"win32: FlushViewOfFile va 0x[0-9a-f]+ bytes 4096", start=mark,
                what="FlushViewOfFile flushed the view")
        require(r"win32: AddDllDirectory '/tmp/'", start=mark,
                what="AddDllDirectory stored /tmp")
        require(r"win32: AddVectoredContinueHandler first=1 handler=0x[0-9a-f]+",
                start=mark, what="continue handler registered")
        require(r"pe-compat: stubs ok", start=mark, what="stubs ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (stubs)")

        # ---- 21. LISTBOX/LISTVIEW reels et barres de defilement (v0.1.890) --
        print("[21] HelloCompat guictrl (LISTBOX, LISTVIEW, barres de defilement)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe guictrl\n")
        require(r"win32: listbox select hwnd 0x[0-9a-f]+ idx 2 text 'Gamma'",
                start=mark, timeout=30.0,
                what="LISTBOX clue au clavier selectionne Gamma")
        require(r"win32: SetScrollInfo hwnd 0x[0-9a-f]+ bar 1 pos 25 page 10 range 0\.\.99",
                start=mark, what="SetScrollInfo enregistre position/page/plage")
        require(r"win32: SetScrollPos 40", start=mark,
                what="SetScrollPos enregistre 40")
        require(r"win32: EnableScrollBar flags 3", start=mark,
                what="EnableScrollBar enregistre les drapeaux")
        require(r"pe-compat: ctrl listbox=ok listview=ok scroll=ok", start=mark,
                timeout=30.0,
                what="LISTBOX, LISTVIEW et barres de defilement ok")
        require(r"pe-compat: guictrl ok", start=mark, what="guictrl ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (guictrl)")

        # ---- 22. Dialogues communs Ouvrir A/W (v0.1.890) -------------------
        print("[22] HelloCompat filedlg (GetOpenFileNameA puis W, saisie clavier)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe filedlg\n")
        require(r"win32: GetOpenFileNameA open 'Ouvrir A' dir '/tmp/compat_dlg'",
                start=mark, timeout=30.0,
                what="dialogue Ouvrir A affiche avec la liste du dossier")
        mon.type_text("un.txt\n")
        require(r"win32: GetOpenFileNameA result '/tmp/compat_dlg/un\.txt'",
                start=mark, timeout=20.0,
                what="Ouvrir A renvoie le chemin saisi")
        require(r"win32: GetOpenFileNameW open 'Ouvrir W' dir '/tmp/compat_dlg'",
                start=mark, timeout=15.0,
                what="dialogue Ouvrir W affiche")
        mon.type_text("deux.txt\n")
        require(r"win32: GetOpenFileNameW result '/tmp/compat_dlg/deux\.txt'",
                start=mark, timeout=20.0,
                what="Ouvrir W renvoie le chemin saisi en Unicode")
        require(r"pe-compat: filedlg openA=ok openW=ok", start=mark,
                timeout=15.0, what="dialogues Ouvrir A et W ok")
        require(r"pe-compat: filedlg ok", start=mark, what="filedlg ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (filedlg)")

        # ---- 23. Dialogue commun Enregistrer sous (v0.1.890) ---------------
        print("[23] HelloCompat savedlg (GetSaveFileNameA)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe savedlg\n")
        require(r"win32: GetSaveFileNameA open 'Enregistrer A' dir '/tmp/compat_dlg'",
                start=mark, timeout=30.0,
                what="dialogue Enregistrer sous affiche")
        mon.type_text("sortie.txt\n")
        require(r"win32: GetSaveFileNameA result '/tmp/compat_dlg/sortie\.txt'",
                start=mark, timeout=20.0,
                what="Enregistrer sous renvoie le chemin saisi")
        require(r"pe-compat: savedlg result '/tmp/compat_dlg/sortie\.txt' ok",
                start=mark, timeout=15.0, what="savedlg resultat ok")
        require(r"pe-compat: savedlg ok", start=mark, what="savedlg ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (savedlg)")

        # ---- 24. Dialogues couleur et police (v0.1.890) --------------------
        print("[24] HelloCompat choose (ChooseColor A/W, ChooseFontA)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe choose\n")
        require(r"win32: ChooseColorA open", start=mark, timeout=30.0,
                what="palette ChooseColorA affichee")
        mon.type_text("5\n")
        require(r"win32: ChooseColor rgb=0xff0000", start=mark, timeout=20.0,
                what="ChooseColorA renvoie rouge (case 5)")
        require(r"win32: ChooseColorW open", start=mark, timeout=15.0,
                what="palette ChooseColorW affichee")
        mon.type_text("2\n")
        require(r"win32: ChooseColor rgb=0x800000", start=mark, timeout=20.0,
                what="ChooseColorW renvoie rouge sombre (case 2)")
        require(r"win32: ChooseFontA open", start=mark, timeout=15.0,
                what="liste ChooseFontA affichee")
        mon.type_text("7\n")
        require(r"win32: ChooseFont height 24", start=mark, timeout=20.0,
                what="ChooseFontA renvoie 24 pt")
        require(r"pe-compat: choose color=ok colorW=ok font=ok", start=mark,
                timeout=15.0, what="couleur A/W et police ok")
        require(r"pe-compat: choose ok", start=mark, what="choose ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (choose)")

        # ---- 25. Dialogue enfant DLGTEMPLATE (v0.1.890) --------------------
        print("[25] HelloCompat childdlg (DialogBoxIndirectParamA, EDIT/STATIC enfants)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe childdlg\n")
        require(r"win32: DialogBoxIndirectParam hwnd 0x[0-9a-f]+ title 'Dialogue enfants' items 2",
                start=mark, timeout=30.0,
                what="DLGTEMPLATE lu : titre et 2 controles")
        require(r"win32: dialog control id 101 ctrl 3 hwnd 0x[0-9a-f]+ text 'zone-enfant'",
                start=mark,
                what="controle enfant EDIT cree avec son texte")
        require(r"win32: dialog control id 102 ctrl 2 hwnd 0x[0-9a-f]+ text 'statique'",
                start=mark,
                what="controle enfant STATIC cree")
        require(r"win32: EndDialog 42", start=mark,
                what="EndDialog 42 termine la boucle modale")
        require(r"pe-compat: childdlg result=42 props=ok", start=mark,
                timeout=15.0,
                what="GetDlgItemTextA/SetDlgItemTextA sur controles enfants ok")
        require(r"pe-compat: childdlg ok", start=mark, what="childdlg ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (childdlg)")

        # ---- 26. GDI etendu : double tampon, Stretch/Alpha/Transparent (v0.1.890) --
        print("[26] HelloCompat gdi2 (DIB independants, StretchBlt, AlphaBlend, TransparentBlt, SaveDC)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe gdi2\n")
        require(r"win32: StretchBlt 4x4 -> 8x8", start=mark, timeout=30.0,
                what="StretchBlt reel 4x4 -> 8x8")
        require(r"win32: AlphaBlend alpha 128", start=mark,
                what="AlphaBlend reel alpha 128")
        require(r"win32: TransparentBlt key 0xff0000", start=mark,
                what="TransparentBlt reel cle 0xff0000")
        require(r"win32: SaveDC memdc level 1", start=mark,
                what="SaveDC sur DC memoire")
        require(r"win32: RestoreDC memdc level 0", start=mark,
                what="RestoreDC sur DC memoire")
        require(r"pe-compat: gdi2 stretch=ok alpha=ok transparent=ok save=ok independent=ok",
                start=mark, timeout=20.0,
                what="double tampon et operations GDI avancees ok")
        require(r"pe-compat: gdi2 ok", start=mark, what="gdi2 ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (gdi2)")

        print("TEST-PE OK: console at 0x40000000 with relocs/TLS/imports, "
              "GUI window painted, Explorer launch, dynamic DLL load/call/free, "
              "Win32 threads run/join in order, delay-load name+ordinal, "
              "RX .text / RW+NX .data enforced, extended Win32 APIs "
              "(files/vmem/TLS/GDI/DIB/input/timers/winmm) and games/compat "
              "(qsort/bsearch/_stat64/env/CreatePipe/_popen/shared memory/DIB "
              "drawing), file-backed sections with real offsets, file dates/"
              "attrs/search/copy/move/fullpath/tempfile, offscreen GDI "
              "bitmaps/DrawEdge/syscolors, CreateWindowA and /apps/snakeqr.exe, "
              "PE resources/string tables and forwarded/ordinal exports, "
              "named file-backed mapping reopened at offset 4096 by a second "
              "process, Win32 W directory/file/time APIs, cross-process registry, "
              "thread priority and GDI font/pen stubs, async OVERLAPPED I/O and real IOCP/"
              "locks/file info/flush, all through WIN32.DLL")
    finally:
        try:
            mon.shot  # noqa: B018 - touch nothing; shutdown via monitor below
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
