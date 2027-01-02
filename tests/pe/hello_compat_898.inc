/* Lot jeux et compatibilite .exe 0.1.913 : modes ucrtwide, resdlg, gdi3.
 * SPDX-License-Identifier: MIT
 */

/* --- 0.1.898 : UCRT large, dialogues sur ressources, GDI alpha par pixel -- */
extern void * __cdecl __acrt_iob_func(unsigned);
extern int __cdecl __stdio_common_vfwprintf(unsigned __int64, void *,
                                            const WCHAR *, void *, va_list);
extern int __cdecl __stdio_common_vswprintf(unsigned __int64, WCHAR *,
                                            size_t, const WCHAR *, void *, va_list);

static int compat_vfwprintf(void *stream, const WCHAR *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = __stdio_common_vfwprintf(0, stream, fmt, 0, ap);
    va_end(ap);
    return n;
}

static int compat_vswprintf(WCHAR *buf, size_t count, const WCHAR *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = __stdio_common_vswprintf(0, buf, count, fmt, 0, ap);
    va_end(ap);
    return n;
}

static void test_ucrtwide(void)
{
    void *out = __acrt_iob_func(1);
    int n1 = compat_vfwprintf(out, L"pe-compat: ucrtwide ligne %ls %d %04x %.1f\n",
                              L"bonjour", 42, 0xBEEF, 2.5);
    WCHAR wb[64];
    ZeroMemory(wb, sizeof wb);
    int n2 = compat_vswprintf(wb, 64, L"SW %ls=%d", L"valeur", 7);
    char asc[64];
    int k = 0;
    for (; k < 62 && wb[k]; k++)
        asc[k] = (char)(wb[k] & 0x7F);
    asc[k] = 0;
    int ok = (n1 > 0 && n2 == 11 && streq(asc, "SW valeur=7"));
    say("pe-compat: ucrtwide vswprintf='");
    say(asc);
    say("' n1=");
    say_num((unsigned)n1);
    say(" result=");
    say(ok ? "ok\n" : "FAIL\n");
    say("pe-compat: ucrtwide ");
    say(ok ? "ok\n" : "FAIL\n");
}

static int g_res_a_ok, g_res_w_ok;

static INT_PTR CALLBACK res_a_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w;
    (void)l;
    if (m == WM_INITDIALOG) {
        char buf[64], st[32];
        ZeroMemory(buf, sizeof buf);
        ZeroMemory(st, sizeof st);
        UINT n = GetDlgItemTextA(h, 201, buf, sizeof buf);
        UINT ns = GetDlgItemTextA(h, 202, st, sizeof st);
        BOOL set = SetDlgItemTextA(h, 201, "modifieA");
        UINT n2 = GetDlgItemTextA(h, 201, buf, sizeof buf);
        g_res_a_ok = (n == 0 && ns == 5 && streq(st, "Nom :") && set &&
                      n2 == 8 && streq(buf, "modifieA"));
        EndDialog(h, 42);
        return 1;
    }
    return 0;
}

static INT_PTR CALLBACK res_w_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)w;
    (void)l;
    if (m == WM_INITDIALOG) {
        WCHAR wb[64], wst[32];
        ZeroMemory(wb, sizeof wb);
        ZeroMemory(wst, sizeof wst);
        UINT n = GetDlgItemTextW(h, 201, wb, 64);
        UINT ns = GetDlgItemTextW(h, 202, wst, 32);
        BOOL set = SetDlgItemTextW(h, 201, L"modifieW");
        UINT n2 = GetDlgItemTextW(h, 201, wb, 64);
        g_res_w_ok = (n == 0 && ns == 5 && wst[0] == 'N' && wst[1] == 'o' &&
                      wst[2] == 'm' && wst[3] == ' ' && wst[4] == ':' && set &&
                      n2 == 8 && wb[0] == 'm' && wb[7] == 'W');
        EndDialog(h, 43);
        return 1;
    }
    return 0;
}

static void test_resdlg(void)
{
    HINSTANCE hi = GetModuleHandleA(0);
    g_res_a_ok = 0;
    g_res_w_ok = 0;
    INT_PTR ra = DialogBoxParamA(hi, MAKEINTRESOURCEA(101), 0, res_a_proc, 0);
    INT_PTR rw = DialogBoxParamW(hi, MAKEINTRESOURCEW(102), 0, res_w_proc, 0);
    int ok = (ra == 42 && g_res_a_ok && rw == 43 && g_res_w_ok);
    say("pe-compat: resdlg A=");
    say(g_res_a_ok ? "ok" : "FAIL");
    say(" W=");
    say(g_res_w_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: resdlg ");
    say(ok ? "ok\n" : "FAIL\n");
}

static void test_gdi3(void)
{
    int bit_ok = 0, alpha32_ok = 0;
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = compat_wndproc;
    wc.hbrBackground = GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "CompatGdi3Cls";
    RegisterClassA(&wc);
    HWND h = CreateWindowA("CompatGdi3Cls", "Compat Gdi3",
                           WS_OVERLAPPEDWINDOW, 30, 30, 200, 150,
                           0, 0, 0, 0);
    if (h) {
        HDC wdc = GetDC(h);
        if (wdc) {
            RECT r;
            r.left = 0; r.top = 0; r.right = 40; r.bottom = 40;
            HBRUSH br = CreateSolidBrush(RGB(10, 20, 30));
            if (br) {
                FillRect(wdc, &r, br);
                DeleteObject(br);
            }
            void *bb = 0;
            HBITMAP hb = mk_dib32(wdc, 40, 40, &bb);
            HDC mem = CreateCompatibleDC(wdc);
            if (hb && mem && bb) {
                SelectObject(mem, hb);
                BOOL bbok = BitBlt(mem, 0, 0, 4, 4, wdc, 0, 0, SRCCOPY);
                uint32_t *px = (uint32_t *)bb;
                /* DIB 32 bpp : octets B,G,R,A ; le pixel doit etre (R=10,G=20,B=30) */
                bit_ok = bbok && (px[0] & 0xFF) == 30 &&
                         ((px[0] >> 8) & 0xFF) == 20 &&
                         ((px[0] >> 16) & 0xFF) == 10;
            }
            if (mem) DeleteDC(mem);
            if (hb) DeleteObject(hb);

            void *sa = 0, *da = 0;
            HBITMAP h1 = mk_dib32(wdc, 4, 4, &sa);
            HBITMAP h2 = mk_dib32(wdc, 4, 4, &da);
            HDC m1 = CreateCompatibleDC(wdc);
            HDC m2 = CreateCompatibleDC(wdc);
            if (h1 && h2 && m1 && m2 && sa && da) {
                SelectObject(m1, h1);
                SelectObject(m2, h2);
                uint32_t *sp = (uint32_t *)sa;
                uint32_t *dp = (uint32_t *)da;
                sp[0] = (128u << 24) | (0u << 16) | (0u << 8) | 255u;
                dp[0] = (0u << 24) | (255u << 16) | (0u << 8) | 0u;
                BLENDFUNCTION bf;
                bf.BlendOp = AC_SRC_OVER;
                bf.BlendFlags = 0;
                bf.SourceConstantAlpha = 255;
                bf.AlphaFormat = AC_SRC_ALPHA;
                BOOL ab = AlphaBlend(m2, 0, 0, 4, 4, m1, 0, 0, 4, 4, bf);
                uint32_t o = dp[0] & 0xFFFFFF;
                int orr = (int)(o & 0xFF), og = (int)((o >> 8) & 0xFF);
                int ob = (int)((o >> 16) & 0xFF);
                alpha32_ok = (ab && orr >= 126 && orr <= 130 && og <= 2 &&
                              ob >= 125 && ob <= 129);
            }
            if (m1) DeleteDC(m1);
            if (m2) DeleteDC(m2);
            if (h1) DeleteObject(h1);
            if (h2) DeleteObject(h2);
            ReleaseDC(h, wdc);
        }
        DestroyWindow(h);
    }
    say("pe-compat: gdi3 bitblt=");
    say(bit_ok ? "ok" : "FAIL");
    say(" alpha32=");
    say(alpha32_ok ? "ok" : "FAIL");
    say("\n");
    say("pe-compat: gdi3 ");
    say((bit_ok && alpha32_ok) ? "ok\n" : "FAIL\n");
}

