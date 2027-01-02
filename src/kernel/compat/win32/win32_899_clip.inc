/* Lot jeux et compatibilite .exe 0.1.914 : presse-papiers Win32 reel
 * (CF_TEXT et CF_UNICODETEXT, partage avec wc_clip du bureau).
 * Inclus par win32.c. SPDX-License-Identifier: MIT */
static int clip899_open;
static int clip899_has;
static uint32_t clip899_fmt;
static uint8_t clip899_bytes[4096];
static uint32_t clip899_len;

/* Converts text to wc_clip (ASCII/Latin-1 bytes, truncated to 2047). */
static void clip899_publish(const uint8_t *src, uint32_t n, int wide)
{
    int o = 0;
    if (wide) {
        for (uint32_t i = 0; i + 1 < n && o < 2047; i += 2) {
            uint16_t w = (uint16_t)src[i] | ((uint16_t)src[i + 1] << 8);
            if (w == 0) break;
            wc_clip[o++] = w < 0x80 ? (char)w : '?';
        }
    } else {
        for (uint32_t i = 0; i < n && o < 2047; i++) {
            if (src[i] == 0) break;
            wc_clip[o++] = (char)src[i];
        }
    }
    wc_clip[o] = 0;
    wc_clip_len = o;
    if (o > 0)
        desktop_clipboard_history_push(wc_clip, wc_clip_len);
}

static int64_t clip899_set(uint64_t fmt, uint64_t hmem)
{
    if (!clip899_open)
        return 0;
    if (fmt != 1 && fmt != 13)
        return 0;
    if (hmem == 0)
        return 0;
    uint64_t sz = wheap_size(hmem);
    if (sz == 0 || sz > sizeof clip899_bytes)
        return 0;
    if (!u_read(hmem, clip899_bytes, sz))
        return 0;
    clip899_fmt = (uint32_t)fmt;
    clip899_len = (uint32_t)sz;
    clip899_has = 1;
    clip899_publish(clip899_bytes, clip899_len, fmt == 13);
    serial_write("win32: SetClipboardData fmt ");
    serial_write_dec(fmt);
    serial_write(" bytes ");
    serial_write_dec(sz);
    serial_write("\n");
    return (int64_t)hmem;
}

static int64_t clip899_get(uint64_t fmt)
{
    if (!clip899_open || !clip899_has)
        return 0;
    if (fmt != 1 && fmt != 13)
        return 0;
    if (fmt != clip899_fmt && clip899_fmt != 1 && clip899_fmt != 13)
        return 0;
    static uint8_t cvt[4100];
    uint32_t n = 0;
    if (clip899_fmt == 13 && fmt == 1) {
        for (uint32_t i = 0; i + 1 < clip899_len && n < 2047; i += 2) {
            uint16_t w = (uint16_t)clip899_bytes[i] |
                         ((uint16_t)clip899_bytes[i + 1] << 8);
            if (w == 0) break;
            cvt[n++] = w < 0x80 ? (uint8_t)w : (uint8_t)'?';
        }
        cvt[n++] = 0;
    } else if (clip899_fmt == 1 && fmt == 13) {
        for (uint32_t i = 0; i < clip899_len && n + 2 <= 4096; i++) {
            cvt[n++] = clip899_bytes[i];
            cvt[n++] = 0;
            if (clip899_bytes[i] == 0) break;
        }
        if (n == 0) { cvt[0] = 0; cvt[1] = 0; n = 2; }
    } else {
        if (clip899_len > sizeof cvt) return 0;
        for (uint32_t i = 0; i < clip899_len; i++)
            cvt[n++] = clip899_bytes[i];
        if (n == 0) cvt[n++] = 0;
    }
    uint64_t h = heap_alloc_user(n, 1);
    if (h == 0)
        return 0;
    if (!u_write(h, cvt, n))
        return 0;
    serial_write("win32: GetClipboardData fmt ");
    serial_write_dec(fmt);
    serial_write(" bytes ");
    serial_write_dec(n);
    serial_write("\n");
    return (int64_t)h;
}

static int win32_899_clip_dispatch(unsigned id, uint64_t a1, uint64_t a2,
                                   int64_t *out)
{
    switch (id) {
    case WIN32_API_OpenClipboard:
        clip899_open = 1;
        serial_write("win32: OpenClipboard\n");
        *out = 1;
        return 1;
    case WIN32_API_EmptyClipboard:
        if (!clip899_open) { *out = 0; return 1; }
        clip899_has = 0;
        clip899_len = 0;
        clip899_fmt = 0;
        wc_clip_len = 0;
        wc_clip[0] = 0;
        serial_write("win32: EmptyClipboard\n");
        *out = 1;
        return 1;
    case WIN32_API_CloseClipboard:
        clip899_open = 0;
        serial_write("win32: CloseClipboard\n");
        *out = 1;
        return 1;
    case WIN32_API_SetClipboardData:
        *out = clip899_set(a1, a2);
        return 1;
    case WIN32_API_GetClipboardData:
        *out = clip899_get(a1);
        return 1;
    case WIN32_API_IsClipboardFormatAvailable: {
        int ok = clip899_has &&
                 (a1 == clip899_fmt ||
                  ((a1 == 1 || a1 == 13) &&
                   (clip899_fmt == 1 || clip899_fmt == 13)));
        *out = ok ? 1 : 0;
        return 1;
    }
    default:
        return 0;
    }
}
