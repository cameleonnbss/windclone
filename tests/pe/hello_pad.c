/* WindClone — USB HID gamepad example (v0.1.732), mingw-w64.
 *
 * HelloPad.exe drives the USB HID gamepad the way a game does:
 *   - IDirectInput8::EnumDevices(DI8DEVCLASS_GAMECTRL, callback, ref, ...)
 *     must invoke the callback for the enumerated "Gamepad" (DIDEVICEINSTANCEA
 *     with dwDevType = DI8DEVTYPE_GAMEPAD, GUID_Joystick, UTF-16 name);
 *   - IDirectInput8::CreateDevice(GUID_Joystick), SetDataFormat,
 *     SetCooperativeLevel, Acquire, Poll, GetCapabilities (6 axes, 12 buttons,
 *     1 POV);
 *   - GetDeviceState returns DIJOYSTATE: the 6 axes (0..65535, from the HID
 *     report bytes 0..255 x 257), the 12 buttons (rgbButtons[0..11],
 *     0x80 = pressed) and the hat switch in rgdwPOV[0] (0..31500 in 1/100
 *     degree, -1 centered);
 *   - v0.1.732: hotplug — when the pad is unplugged GetDeviceState returns
 *     DIERR_INPUTLOST (0x8007001E), then succeeds again once the kernel
 *     re-enumerates the pad (new report 3).
 * The QEMU harness (tools/tests/test-pe-seh.py section [7]) drives the virtual USB
 * gamepad served by tools/tests/usb_gamepad.py (QEMU usb-redir): the reports reach
 * the guest through the real UHCI + USB HID driver of the kernel.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_out;
void mainCRTStartup(void);
void *pad_reloc_anchor = (void *)&mainCRTStartup;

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

typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } MYGUID;

static const MYGUID IID_IDirectInput8A = {
    0xBF798030u, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 }
};
static const MYGUID GUID_Joystick = {
    0x6F1D2B70u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};

extern long DirectInput8Create(void *hinst, unsigned long version, const void *riid,
                               void **out, void *outer);

#define VT(d, i) (((void **)(((void **)(d))[0]))[i])

/* DIDEVICEINSTANCEA: 4 size + 16 + 16 + 4 devtype + 260 name + 260 product
 * = 560 bytes up to guidFFDriver. */
struct DIDEVICEINSTANCE_MY {
    unsigned long dwSize;
    unsigned char guidInstance[16];
    unsigned char guidProduct[16];
    unsigned long dwDevType;
    unsigned short instName[130];   /* CHAR[260] of UTF-16 */
    unsigned short prodName[130];   /* CHAR[260] of UTF-16 */
};

struct DIDEVCAPS_MY {
    unsigned long dwSize;
    unsigned long dwFlags;
    unsigned long dwDevType;
    unsigned long dwAxes;
    unsigned long dwButtons;
    unsigned long dwPOVs;
    unsigned long dwHeaders[5];
};

struct DIJOYSTATE_MY {
    long lX, lY, lZ, lRx, lRy, lRz;
    long rglSlider[2];
    unsigned long rgdwPOV[4];
    unsigned char rgbButtons[32];
};

static int g_enum_calls;
static int g_enum_ok;
static int g_fail;

static void pad_fail(const char *why)
{
    g_fail = 1;
    say("pe-pad: FAIL ");
    say(why);
    say("\r\n");
}

static void wn_to_ascii(const unsigned short *w, char *out, int cap)
{
    int n = 0;
    for (int i = 0; w[i] && i + 1 < cap && i < 64; i++)
        out[n++] = (w[i] >= 32 && w[i] < 127) ? (char)w[i] : '?';
    out[n] = '\0';
}

static int WINAPI enum_cb(struct DIDEVICEINSTANCE_MY *inst, void *ref)
{
    g_enum_calls++;
    char name[80], prod[80];
    wn_to_ascii(inst->instName, name, sizeof name);
    wn_to_ascii(inst->prodName, prod, sizeof prod);
    unsigned long d1 = (unsigned long)inst->guidInstance[0] |
                       ((unsigned long)inst->guidInstance[1] << 8) |
                       ((unsigned long)inst->guidInstance[2] << 16) |
                       ((unsigned long)inst->guidInstance[3] << 24);
    say("pe-pad: enum size=");
    say_dec((long long)inst->dwSize);
    say(" type=0x");
    say_hex(inst->dwDevType);
    say(" guid=0x");
    say_hex(d1);
    say(" name=");
    say(name);
    say(" product=");
    say(prod);
    say(" ref=");
    say_dec((long long)(ULONG_PTR)ref);
    say("\r\n");
    if (inst->dwSize == 560 && inst->dwDevType == 0x14 &&
        d1 == 0x6F1D2B70u && (ULONG_PTR)ref == 0x1234)
        g_enum_ok = 1;
    return 1;                         /* keep enumerating (there is one) */
}

static long pad_release(void *pad)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(pad, 2))(pad);
}

static long pad_set_format(void *pad, const void *fmt)
{
    typedef long (*fn_t)(void *, const void *);
    return ((fn_t)VT(pad, 11))(pad, fmt);
}

static long pad_set_coop(void *pad, void *hwnd, unsigned long flags)
{
    typedef long (*fn_t)(void *, void *, unsigned long);
    return ((fn_t)VT(pad, 13))(pad, hwnd, flags);
}

static long pad_acquire(void *pad)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(pad, 7))(pad);
}

static long pad_unacquire(void *pad)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(pad, 8))(pad);
}

static long pad_poll(void *pad)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(pad, 25))(pad);
}

static long pad_state(void *pad, unsigned long cb, void *data)
{
    typedef long (*fn_t)(void *, unsigned long, void *);
    return ((fn_t)VT(pad, 9))(pad, cb, data);
}

static long pad_caps(void *pad, struct DIDEVCAPS_MY *caps)
{
    typedef long (*fn_t)(void *, void *, unsigned long);
    return ((fn_t)VT(pad, 3))(pad, caps, sizeof *caps);
}

static void zero_mem(void *p, unsigned n)
{
    unsigned char *b = p;
    for (unsigned i = 0; i < n; i++)
        b[i] = 0;
}

/* Wait for one DIJOYSTATE matching the six raw HID axis bytes (0..255), the
 * 12-bit button mask and the POV angle (-1 centered or 0..31500), then print
 * it. Returns 1 when it arrived. */
static int wait_state(void *pad, const int raw[6], unsigned btns, int step,
                      int want_pov)
{
    struct DIJOYSTATE_MY js;
    say("pe-pad: waiting report ");
    say_dec(step);
    say("\r\n");
    unsigned long long t0 = GetTickCount64();
    while ((long long)(GetTickCount64() - t0) < 8000) {
        zero_mem(&js, sizeof js);
        pad_poll(pad);
        pad_state(pad, sizeof js, &js);
        int ok = 1;
        long want[6];
        for (int a = 0; a < 6; a++)
            want[a] = (long)raw[a] * 257;
        if (js.lX != want[0] || js.lY != want[1] || js.lZ != want[2] ||
            js.lRx != want[3] || js.lRy != want[4] || js.lRz != want[5])
            ok = 0;
        for (int b = 0; b < 12; b++) {
            unsigned char wantb = ((btns >> b) & 1u) ? 0x80 : 0;
            if (js.rgbButtons[b] != wantb)
                ok = 0;
        }
        if ((long)(unsigned int)js.rgdwPOV[0] != (long)want_pov)
            ok = 0;
        if (ok) {
            say("pe-pad: state x=");
            say_dec(js.lX);
            say(" y=");
            say_dec(js.lY);
            say(" z=");
            say_dec(js.lZ);
            say(" rx=");
            say_dec(js.lRx);
            say(" ry=");
            say_dec(js.lRy);
            say(" rz=");
            say_dec(js.lRz);
            say(" buttons=");
            say_dec((long long)btns);
            say(" pov=");
            say_dec((long long)want_pov);
            say("\r\n");
            return 1;
        }
        Sleep(5);
    }
    return 0;
}

void mainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-pad: start\r\n");

    void *di = 0;
    long hr = DirectInput8Create(0, 0x0800, &IID_IDirectInput8A, &di, 0);
    say("pe-pad: dinput hr=");
    say_dec(hr);
    say(" obj=0x");
    say_hex((unsigned long long)(ULONG_PTR)di);
    say("\r\n");
    if (hr != 0 || di == 0) {
        pad_fail("dinput");
        ExitProcess(1);
    }

    /* EnumDevices with a real callback: DI8DEVCLASS_GAMECTRL = 4. */
    typedef long (*enum_fn_t)(void *, unsigned long, void *, void *, unsigned long);
    hr = ((enum_fn_t)VT(di, 4))(di, 4, (void *)enum_cb, (void *)0x1234, 0);
    say("pe-pad: enum hr=");
    say_dec(hr);
    say(" calls=");
    say_dec(g_enum_calls);
    say(" ok=");
    say_dec(g_enum_ok);
    say("\r\n");
    if (hr != 0 || g_enum_calls < 1 || !g_enum_ok)
        pad_fail("enum");

    void *pad = 0;
    typedef long (*create_fn_t)(void *, const void *, void **, void *);
    hr = ((create_fn_t)VT(di, 3))(di, &GUID_Joystick, &pad, 0);
    say("pe-pad: create hr=");
    say_dec(hr);
    say(" obj=0x");
    say_hex((unsigned long long)(ULONG_PTR)pad);
    say("\r\n");
    if (hr != 0 || pad == 0) {
        pad_fail("create");
        ExitProcess(1);
    }

    struct DIDEVCAPS_MY caps;
    zero_mem(&caps, sizeof caps);
    caps.dwSize = sizeof caps;
    long hc = pad_caps(pad, &caps);
    say("pe-pad: caps hr=");
    say_dec(hc);
    say(" axes=");
    say_dec(caps.dwAxes);
    say(" buttons=");
    say_dec(caps.dwButtons);
    say(" devtype=0x");
    say_hex(caps.dwDevType);
    say(" povs=");
    say_dec(caps.dwPOVs);
    say("\r\n");
    if (hc != 0 || caps.dwAxes != 6 || caps.dwButtons != 12 ||
        caps.dwDevType != 0x14 || caps.dwPOVs != 1)
        pad_fail("caps");

    pad_set_format(pad, 0);
    pad_set_coop(pad, 0, 5);
    long ac = pad_acquire(pad);
    say("pe-pad: acquire hr=");
    say_dec(ac);
    say("\r\n");
    if (ac != 0)
        pad_fail("acquire");

    /* Report 1: full X, center stick, buttons 1 and 3 (0x005), POV up (0). */
    const int raw1[6] = { 255, 0, 128, 130, 128, 128 };
    if (!wait_state(pad, raw1, 0x005u, 1, 0))
        pad_fail("report 1");
    else
        say("pe-pad: report 1 ok\r\n");

    /* Report 2: inverted stick, buttons 1 and 12 (0x801), POV east (9000). */
    const int raw2[6] = { 0, 255, 64, 255, 0, 32 };
    if (!wait_state(pad, raw2, 0x801u, 2, 9000))
        pad_fail("report 2");
    else
        say("pe-pad: report 2 ok\r\n");

    /* Hotplug: the pad is unplugged; GetDeviceState must fail with
     * DIERR_INPUTLOST (0x8007001E) until the kernel re-enumerates it. */
    if (!g_fail) {
        struct DIJOYSTATE_MY js;
        say("pe-pad: waiting unplug\r\n");
        long lhr = 0;
        unsigned long long t0 = GetTickCount64();
        while ((long long)(GetTickCount64() - t0) < 15000) {
            pad_poll(pad);
            lhr = pad_state(pad, sizeof js, &js);
            if (lhr != 0)
                break;
            Sleep(5);
        }
        if (lhr == 0) {
            pad_fail("unplug");
        } else {
            say("pe-pad: lost hr=0x");
            say_hex((unsigned long long)(unsigned int)lhr);
            say("\r\n");
            long bhr = lhr;
            t0 = GetTickCount64();
            while ((long long)(GetTickCount64() - t0) < 15000) {
                pad_poll(pad);
                bhr = pad_state(pad, sizeof js, &js);
                if (bhr == 0)
                    break;
                Sleep(5);
            }
            if (bhr != 0) {
                pad_fail("replug");
            } else {
                say("pe-pad: pad back\r\n");
                /* Report 3 after re-enumeration: POV centered (-1). */
                const int raw3[6] = { 10, 20, 30, 40, 50, 60 };
                if (!wait_state(pad, raw3, 0x100u, 3, -1))
                    pad_fail("report 3");
                else
                    say("pe-pad: report 3 ok\r\n");
            }
        }
    }

    pad_unacquire(pad);
    pad_release(pad);
    say(g_fail ? "pe-pad: FAIL summary\r\n" : "pe-pad: OK pad\r\n");
    ExitProcess(g_fail ? 1 : 0);
}
