/* WindClone — DirectInput8 + precise timer example (v0.1.709), mingw-w64.
 *
 * HelloInput.exe drives the minimal DirectInput8 surface of the Win32
 * runtime the way a game does:
 *   - DirectInput8Create + IDirectInput8::CreateDevice for the system
 *     keyboard and the system mouse;
 *   - SetDataFormat / SetCooperativeLevel / Acquire;
 *   - GetDeviceState on the keyboard (DIK_F12 = 0x58 must read 0x80 while the
 *     key is held) and on the mouse (lX, lY, lZ wheel, button bytes);
 *   - GetDeviceData on the mouse (DIDEVICEOBJECTDATA for axes and buttons);
 *   - timeGetTime and GetTickCount64 must advance with millisecond
 *     resolution, not just once per 10 ms kernel tick.
 * Each step waits for the QEMU harness (tools/tests/test-pe-seh.py section [5])
 * to inject the matching input event, prints one `pe-input:` line per step,
 * and ends with `pe-input: OK input`.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_out;

void mainCRTStartup(void);

/* One absolute pointer keeps a .reloc directory in the image (the loader
 * needs one because it maps the exe away from its preferred base). */
void *input_reloc_anchor = (void *)&mainCRTStartup;

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void say(const char *s)
{
    DWORD w = 0;
    WriteConsoleA(g_out, s, slen(s), &w, 0);
}

static void say_hex(unsigned long long v)
{
    static const char hex[] = "0123456789abcdef";
    char b[19];
    int n = 0;
    for (int shift = 60; shift >= 0; shift -= 4)
        b[n++] = hex[(v >> shift) & 0xF];
    b[n] = '\0';
    say(b);
}

static void say_dec(long long v)
{
    char b[24];
    int n = 0;
    if (v < 0) {
        say("-");
        v = -v;
    }
    if (v == 0)
        b[n++] = '0';
    while (v > 0) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) {
        char c = b[--n];
        WriteConsoleA(g_out, &c, 1, 0, 0);
    }
}

typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } MYGUID;

static const MYGUID GUID_SysKeyboard = {
    0x6F1D2B61u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};
static const MYGUID GUID_SysMouse = {
    0x6F1D2B60u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};
static const MYGUID IID_IDirectInput8A = {
    0xBF798030u, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 }
};

extern long DirectInput8Create(void *hinst, unsigned long version, const void *riid,
                               void **out, void *outer);
extern unsigned long timeGetTime(void);

static void zero_mem(void *p, unsigned n)
{
    unsigned char *b = p;
    for (unsigned i = 0; i < n; i++)
        b[i] = 0;
}

/* COM calls: object -> vtable -> slot. */
#define VT(d, i) (((void **)(((void **)(d))[0]))[i])

static long dinput_create_device(void *di, const void *guid, void **dev, void *outer)
{
    typedef long (*fn_t)(void *, const void *, void **, void *);
    return ((fn_t)VT(di, 3))(di, guid, dev, outer);
}

static long dev_release(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 2))(dev);
}

static long dev_set_format(void *dev, const void *fmt)
{
    typedef long (*fn_t)(void *, const void *);
    return ((fn_t)VT(dev, 11))(dev, fmt);
}

static long dev_set_coop(void *dev, void *hwnd, unsigned long flags)
{
    typedef long (*fn_t)(void *, void *, unsigned long);
    return ((fn_t)VT(dev, 13))(dev, hwnd, flags);
}

static long dev_acquire(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 7))(dev);
}

static long dev_unacquire(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 8))(dev);
}

static long dev_poll(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 25))(dev);
}

static long dev_state(void *dev, unsigned long cb, void *data)
{
    typedef long (*fn_t)(void *, unsigned long, void *);
    return ((fn_t)VT(dev, 9))(dev, cb, data);
}

typedef struct {
    unsigned long ofs;
    long data;
    unsigned long ts;
    unsigned long seq;
} DIDATA;

static long dev_data(void *dev, unsigned long cb, DIDATA *buf, unsigned long *count,
                     unsigned long flags)
{
    typedef long (*fn_t)(void *, unsigned long, void *, unsigned long *, unsigned long);
    return ((fn_t)VT(dev, 10))(dev, cb, buf, count, flags);
}

static int g_ok = 1;

static void fail_line(const char *what)
{
    g_ok = 0;
    say("pe-input: FAIL ");
    say(what);
    say("\r\n");
}

void mainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-input: start\r\n");

    void *di = 0, *kb = 0, *mouse = 0;
    long hr = DirectInput8Create(0, 0x0800, &IID_IDirectInput8A, &di, 0);
    say("pe-input: dinput hr=");
    say_dec(hr);
    say(" obj=0x");
    say_hex((unsigned long long)(ULONG_PTR)di);
    say("\r\n");
    if (hr != 0 || di == 0) {
        fail_line("dinput");
        ExitProcess(1);
    }

    hr = dinput_create_device(di, &GUID_SysKeyboard, &kb, 0);
    say("pe-input: kbd hr=");
    say_dec(hr);
    say(" obj=0x");
    say_hex((unsigned long long)(ULONG_PTR)kb);
    say("\r\n");
    if (hr != 0 || kb == 0) {
        fail_line("kbd create");
        ExitProcess(1);
    }
    hr = dinput_create_device(di, &GUID_SysMouse, &mouse, 0);
    say("pe-input: mouse hr=");
    say_dec(hr);
    say(" obj=0x");
    say_hex((unsigned long long)(ULONG_PTR)mouse);
    say("\r\n");
    if (hr != 0 || mouse == 0) {
        fail_line("mouse create");
        ExitProcess(1);
    }

    dev_set_format(kb, 0);
    dev_set_format(mouse, 0);
    dev_set_coop(kb, 0, 5);
    dev_set_coop(mouse, 0, 5);
    long ak = dev_acquire(kb), am = dev_acquire(mouse);
    say("pe-input: acquire kbd=");
    say_dec(ak);
    say(" mouse=");
    say_dec(am);
    say("\r\n");

    /* --- precise timers: timeGetTime must tick faster than the 10 ms
     * kernel tick. Sample both clocks while waiting for GetTickCount64 to
     * advance by 2 ms; timeGetTime should take several distinct values. */
    {
        unsigned long long b0 = 0;
        long distinct = 1;
        long long delta = 0;
        /* A timer/scheduler preemption between b0 and the first timeGetTime
         * call can leave the 2 ms window with a single sample; retry a few
         * times before declaring the sub-tick clock broken. */
        for (int attempt = 0; attempt < 5; attempt++) {
            b0 = GetTickCount64();
            unsigned long prev = timeGetTime();
            distinct = 1;
            long guard = 0;
            while ((long long)(GetTickCount64() - b0) < 2 && guard < 2000000) {
                unsigned long now = timeGetTime();
                if (now != prev) {
                    distinct++;
                    prev = now;
                }
                guard++;
            }
            delta = (long long)(GetTickCount64() - b0);
            if (distinct >= 2 && delta >= 1 && delta <= 50)
                break;
        }
        say("pe-input: timer delta_ms=");
        say_dec(delta);
        say(" distinct=");
        say_dec(distinct);
        say("\r\n");
        if (distinct < 2 || delta < 1 || delta > 50)
            fail_line("timer");
    }

    /* --- keyboard: wait for DIK_F12 (0x58) to read 0x80, then wait for the
     * release so the state goes back to zero. */
    {
        unsigned char ks[256];
        int down = 0, up = 0;
        say("pe-input: waiting key F12\r\n");
        unsigned long long t0 = GetTickCount64();
        while ((long long)(GetTickCount64() - t0) < 4000) {
            dev_poll(kb);
            dev_state(kb, sizeof ks, ks);
            if (ks[0x58] & 0x80) {
                down = 1;
                break;
            }
            Sleep(5);
        }
        say(down ? "pe-input: key F12 down\r\n" : "pe-input: key F12 down-miss\r\n");
        if (!down)
            fail_line("key down");
        if (down) {
            t0 = GetTickCount64();
            while ((long long)(GetTickCount64() - t0) < 4000) {
                dev_state(kb, sizeof ks, ks);
                if (!(ks[0x58] & 0x80)) {
                    up = 1;
                    break;
                }
                Sleep(5);
            }
        }
        say(up ? "pe-input: key F12 up\r\n" : "pe-input: key F12 up-miss\r\n");
        if (!up)
            fail_line("key up");
    }

    /* --- mouse state: relative X/Y, then left button, then the wheel. */
    {
        struct { long x, y, z; unsigned char btn[4]; } ms;
        long tx = 0, ty = 0;
        int moved = 0;
        say("pe-input: waiting mouse move\r\n");
        unsigned long long t0 = GetTickCount64();
        while ((long long)(GetTickCount64() - t0) < 4000) {
            zero_mem(&ms, sizeof ms);
            dev_state(mouse, sizeof ms, &ms);
            tx += ms.x;
            ty += ms.y;
            if (tx != 0 && ty != 0) {
                moved = 1;
                break;
            }
            Sleep(5);
        }
        say("pe-input: mouse moved dx=");
        say_dec(tx);
        say(" dy=");
        say_dec(ty);
        say("\r\n");
        if (!moved)
            fail_line("mouse move");

        int bd = 0, bu = 0;
        say("pe-input: waiting button\r\n");
        t0 = GetTickCount64();
        while ((long long)(GetTickCount64() - t0) < 4000) {
            zero_mem(&ms, sizeof ms);
            dev_state(mouse, sizeof ms, &ms);
            if (ms.btn[0] & 0x80) {
                bd = 1;
                break;
            }
            Sleep(5);
        }
        say(bd ? "pe-input: mouse button left down\r\n"
               : "pe-input: mouse button left down-miss\r\n");
        if (!bd)
            fail_line("button down");
        if (bd) {
            t0 = GetTickCount64();
            while ((long long)(GetTickCount64() - t0) < 4000) {
                dev_state(mouse, sizeof ms, &ms);
                if (!(ms.btn[0] & 0x80)) {
                    bu = 1;
                    break;
                }
                Sleep(5);
            }
        }
        say(bu ? "pe-input: mouse button left up\r\n"
               : "pe-input: mouse button left up-miss\r\n");
        if (!bu)
            fail_line("button up");

        long wz = 0;
        int wheeled = 0;
        say("pe-input: waiting wheel\r\n");
        t0 = GetTickCount64();
        while ((long long)(GetTickCount64() - t0) < 3000) {
            zero_mem(&ms, sizeof ms);
            dev_state(mouse, sizeof ms, &ms);
            if (ms.z != 0) {
                wz = ms.z;
                wheeled = 1;
                break;
            }
            Sleep(5);
        }
        say("pe-input: mouse wheel lz=");
        say_dec(wz);
        say("\r\n");
        if (!wheeled || wz != 120)
            fail_line("wheel");
    }

    /* --- mouse buffered data: GetDeviceData must report the relative move
     * and both button transitions as DIDEVICEOBJECTDATA entries. */
    {
        DIDATA ev[16];
        long tx = 0, ty = 0, tz = 0, buttons = 0;
        int got = 0;
        say("pe-input: waiting data\r\n");
        unsigned long long t0 = GetTickCount64();
        while ((long long)(GetTickCount64() - t0) < 5000) {
            unsigned long n = 16;
            long hr2 = dev_data(mouse, sizeof(DIDATA), ev, &n, 0);
            if (hr2 != 0) {
                fail_line("data hr");
                break;
            }
            for (unsigned long i = 0; i < n; i++) {
                if (ev[i].ofs == 0)
                    tx += ev[i].data;
                else if (ev[i].ofs == 4)
                    ty += ev[i].data;
                else if (ev[i].ofs == 8)
                    tz += ev[i].data;
                else if (ev[i].ofs >= 12 && ev[i].ofs <= 14)
                    buttons++;
            }
            if (tx != 0 && ty != 0 && buttons >= 2) {
                got = 1;
                break;
            }
            Sleep(5);
        }
        say("pe-input: data x=");
        say_dec(tx);
        say(" y=");
        say_dec(ty);
        say(" z=");
        say_dec(tz);
        say(" buttons=");
        say_dec(buttons);
        say("\r\n");
        if (!got || tx != 40 || ty != -20 || tz != 0 || buttons != 2)
            fail_line("data");
    }

    dev_unacquire(mouse);
    dev_unacquire(kb);
    dev_release(mouse);
    dev_release(kb);
    say(g_ok ? "pe-input: OK input\r\n" : "pe-input: FAIL summary\r\n");
    ExitProcess(g_ok ? 0 : 1);
}
