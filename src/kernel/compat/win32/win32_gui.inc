/* WindClone - Win32 GUI layer, surcouche lot presse-papiers 0.1.952.
 *
 * Le coeur historique reste dans win32_gui_core.inc, inclus tel quel. Cette
 * surcouche remplace les stubs du presse-papiers par un stockage reel partage
 * avec le bureau : CF_TEXT (1), CF_UNICODETEXT (13) et CF_DIB (8), enumeration
 * des formats et conversion reciproque, sans perdre les autres formats.
 * SPDX-License-Identifier: MIT
 */
#define win32_gui_call win32_gui_core_call
#include "win32_gui_core.inc"
#undef win32_gui_call

#define CLIP_DIB_MAX  32768
#define CLIP_WIDE_MAX 1024

static int clip_open;
static int clip_dib_valid;
static uint32_t clip_dib_size;
static uint8_t clip_dib[CLIP_DIB_MAX];
static int clip_wide_valid;
static uint32_t clip_wide_len;         /* octets, NUL compris */
static uint16_t clip_wide[CLIP_WIDE_MAX];
static uint8_t clip_buf[CLIP_DIB_MAX + 4096];
static uint8_t clip_out[CLIP_DIB_MAX + 4096];

/* Instantane de wc_clip : detecte une copie faite par une appli du bureau. */
static char clip_seen[2048];
static int clip_seen_len;
static int clip_seen_valid;

static void clip_mark_text(void)
{
    int n = wc_clip_len;
    if (n < 0) n = 0;
    if (n > 2047) n = 2047;
    memcpy(clip_seen, wc_clip, (size_t)n);
    clip_seen[n] = '\0';
    clip_seen_len = n;
    clip_seen_valid = 1;
}

/* Si le bureau a copie ou vide son texte, son contenu devient le nouveau
 * presse-papiers : les formats propres a l'ancien contenu Win32 sont oublies
 * pour qu'aucun cote ne garde de donnees perimees. */
static void clip_sync_desktop(void)
{
    if (!clip_seen_valid) {
        clip_mark_text();
        return;
    }
    int changed;
    if (wc_clip_len != clip_seen_len)
        changed = 1;
    else
        changed = memcmp(wc_clip, clip_seen, (size_t)clip_seen_len) != 0;
    if (!changed)
        return;
    clip_wide_valid = 0;
    clip_wide_len = 0;
    clip_dib_valid = 0;
    clip_dib_size = 0;
    clip_mark_text();
}

static void clip_store_ansi(const uint8_t *src, uint32_t n)
{
    unsigned o = 0;
    for (uint32_t i = 0; i < n && o < 2047; i++) {
        if (src[i] == 0)
            break;
        wc_clip[o++] = (char)src[i];
    }
    wc_clip[o] = '\0';
    wc_clip_len = (int)o;
    clip_mark_text();
    clip_wide_valid = 0;
    clip_wide_len = 0;
    if (o > 0)
        desktop_clipboard_history_push(wc_clip, wc_clip_len);
}

static void clip_store_wide(const uint8_t *src, uint32_t n)
{
    unsigned count = 0;
    while (count + 1 < CLIP_WIDE_MAX && (count * 2 + 1) < n) {
        uint16_t w = (uint16_t)src[count * 2] |
                     ((uint16_t)src[count * 2 + 1] << 8);
        clip_wide[count++] = w;
        if (w == 0)
            break;
    }
    if (count == 0 || clip_wide[count - 1] != 0) {
        if (count < CLIP_WIDE_MAX)
            clip_wide[count++] = 0;
        else
            clip_wide[CLIP_WIDE_MAX - 1] = 0;
    }
    clip_wide_len = count * 2;
    clip_wide_valid = 1;
    /* Reflet ANSI pour les applis du bureau (Bloc-notes, WordPad). */
    unsigned a = 0;
    for (unsigned i = 0; i < count && clip_wide[i] != 0 && a < 2047; i++)
        wc_clip[a++] = clip_wide[i] < 0x80 ? (char)clip_wide[i] : '?';
    wc_clip[a] = '\0';
    wc_clip_len = (int)a;
    clip_mark_text();
    if (a > 0)
        desktop_clipboard_history_push(wc_clip, wc_clip_len);
}

static void clip_clear_all(void)
{
    wc_clip_len = 0;
    wc_clip[0] = '\0';
    clip_mark_text();
    clip_wide_valid = 0;
    clip_wide_len = 0;
    clip_dib_valid = 0;
    clip_dib_size = 0;
}

static int clip_format_ok(uint64_t fmt)
{
    if (fmt == 1 || fmt == 13)
        return 1;
    if (fmt == 8)
        return 1;
    return 0;
}

static int clip_available_now(uint64_t fmt)
{
    if (fmt == 1)
        return wc_clip_len > 0;
    if (fmt == 13)
        return wc_clip_len > 0 || clip_wide_valid;
    if (fmt == 8)
        return clip_dib_valid && clip_dib_size > 0;
    return 0;
}

static int64_t clip_set(uint64_t fmt, uint64_t hmem)
{
    if (!clip_open || hmem == 0 || !clip_format_ok(fmt))
        return 0;
    clip_sync_desktop();
    uint64_t sz = wheap_size(hmem);
    if (sz == 0 || sz > sizeof clip_buf)
        return 0;
    if (!u_read(hmem, clip_buf, sz))
        return 0;
    if (fmt == 1) {
        clip_store_ansi(clip_buf, (uint32_t)sz);
    } else if (fmt == 13) {
        clip_store_wide(clip_buf, (uint32_t)sz);
    } else {
        if (sz < 40 || sz > CLIP_DIB_MAX)
            return 0;
        uint32_t hdr = (uint32_t)clip_buf[0] | ((uint32_t)clip_buf[1] << 8) |
                       ((uint32_t)clip_buf[2] << 16) |
                       ((uint32_t)clip_buf[3] << 24);
        if (hdr < 40)
            return 0;
        memcpy(clip_dib, clip_buf, (size_t)sz);
        clip_dib_size = (uint32_t)sz;
        clip_dib_valid = 1;
    }
    serial_write("win32: SetClipboardData fmt ");
    serial_write_dec(fmt);
    serial_write(" bytes ");
    serial_write_dec(sz);
    serial_write("\n");
    return (int64_t)hmem;
}

static int64_t clip_get(uint64_t fmt)
{
    if (!clip_open || !clip_format_ok(fmt))
        return 0;
    clip_sync_desktop();
    uint32_t n = 0;
    if (fmt == 1) {
        if (wc_clip_len <= 0)
            return 0;
        n = (uint32_t)wc_clip_len + 1;
        for (int i = 0; i < wc_clip_len; i++)
            clip_out[i] = (uint8_t)wc_clip[i];
        clip_out[wc_clip_len] = 0;
    } else if (fmt == 13) {
        if (clip_wide_valid && clip_wide_len >= 2) {
            n = clip_wide_len;
            for (uint32_t i = 0; i < n; i++)
                clip_out[i] = (uint8_t)((clip_wide[i / 2] >> ((i & 1) * 8)) & 0xFF);
        } else if (wc_clip_len > 0) {
            unsigned o = 0;
            for (int i = 0; i < wc_clip_len && o + 2 < sizeof clip_out; i++) {
                clip_out[o++] = (uint8_t)wc_clip[i];
                clip_out[o++] = 0;
            }
            clip_out[o++] = 0;
            clip_out[o++] = 0;
            n = o;
        } else {
            return 0;
        }
    } else {
        if (!clip_dib_valid || clip_dib_size == 0)
            return 0;
        n = clip_dib_size;
        memcpy(clip_out, clip_dib, (size_t)n);
    }
    uint64_t h = heap_alloc_user(n, 1);
    if (h == 0)
        return 0;
    if (!u_write(h, clip_out, n))
        return 0;
    serial_write("win32: GetClipboardData fmt ");
    serial_write_dec(fmt);
    serial_write(" bytes ");
    serial_write_dec(n);
    serial_write("\n");
    return (int64_t)h;
}

static int64_t clip_available(uint64_t fmt)
{
    clip_sync_desktop();
    int ok = clip_available_now(fmt);
    serial_write("win32: IsClipboardFormatAvailable fmt ");
    serial_write_dec(fmt);
    serial_write(" -> ");
    serial_write_dec(ok ? 1 : 0);
    serial_write("\n");
    return ok ? 1 : 0;
}

static int64_t clip_enum(uint64_t prev)
{
    clip_sync_desktop();
    static const uint64_t order[3] = { 1, 8, 13 };
    uint64_t r = 0;
    for (unsigned i = 0; i < 3; i++) {
        if (order[i] > prev && clip_available_now(order[i])) {
            r = order[i];
            break;
        }
    }
    serial_write("win32: EnumClipboardFormats after ");
    serial_write_dec(prev);
    serial_write(" -> ");
    serial_write_dec(r);
    serial_write("\n");
    return (int64_t)r;
}

#include "pe.h"

/* --- version.dll : GetFileVersionInfo*, VerQueryValue* (0.1.964) ------- */
static int ver_file_block(uint64_t upath, int wide, uint8_t **out, uint32_t *size)
{
    char raw[200], path[200];
    if (wide) {
        if (u_wstr_ascii(upath, raw, sizeof raw) < 0)
            return 0;
    } else if (u_cstr(upath, raw, sizeof raw) < 0) {
        return 0;
    }
    if (win32_normalize_path(raw, path, sizeof path) != 0)
        return 0;
    return pe_file_version_resource(path, out, size);
}

static int64_t ver_info_size(uint64_t upath, uint64_t phandle, int wide)
{
    uint32_t zero = 0;
    if (phandle != 0)
        u_write(phandle, &zero, 4);
    uint8_t *block = NULL;
    uint32_t size = 0;
    if (!ver_file_block(upath, wide, &block, &size)) {
        st.last_error = 1813;           /* ERROR_RESOURCE_TYPE_NOT_FOUND */
        return 0;
    }
    kfree(block);
    return (int64_t)size;
}

static int64_t ver_info_copy(uint64_t upath, uint64_t handle, uint64_t ulen,
                             uint64_t udata, int wide)
{
    (void)handle;
    if (udata == 0 || ulen == 0) {
        st.last_error = 87;
        return 0;
    }
    uint8_t *block = NULL;
    uint32_t size = 0;
    if (!ver_file_block(upath, wide, &block, &size)) {
        st.last_error = 1813;
        return 0;
    }
    if (ulen < size || !u_write(udata, block, size)) {
        kfree(block);
        st.last_error = 122;            /* ERROR_INSUFFICIENT_BUFFER */
        return 0;
    }
    kfree(block);
    return 1;
}

static int64_t ver_query(uint64_t ublock, uint64_t usub, uint64_t upout,
                         uint64_t ulenout, int wide)
{
    if (ublock == 0 || usub == 0 || upout == 0) {
        st.last_error = 87;
        return 0;
    }
    char sub[160];
    if (wide) {
        if (u_wstr_ascii(usub, sub, sizeof sub) < 0)
            return 0;
    } else if (u_cstr(usub, sub, sizeof sub) < 0) {
        return 0;
    }
    uint8_t hdr[6];
    if (!u_read(ublock, hdr, 6)) {
        st.last_error = 87;
        return 0;
    }
    uint32_t bsize = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8);
    if (bsize < 6 || bsize > (1u << 20)) {
        st.last_error = 1812;           /* ERROR_RESOURCE_DATA_NOT_FOUND */
        return 0;
    }
    uint8_t *tmp = (uint8_t *)kmalloc(bsize);
    if (tmp == NULL)
        return 0;
    if (!u_read(ublock, tmp, bsize)) {
        kfree(tmp);
        st.last_error = 87;
        return 0;
    }
    uint32_t off = 0, len = 0;
    int is_string = 0;
    if (!pe_version_block_query(tmp, bsize, sub, &off, &len, &is_string)) {
        kfree(tmp);
        st.last_error = 1812;
        return 0;
    }
    uint64_t ptr = ublock + off;
    uint32_t outlen = len;
    if (!wide && is_string) {
        char abuf[512];
        wtext_to_ascii((const uint16_t *)(const void *)(tmp + off), abuf,
                       sizeof abuf);
        uint32_t n = 0;
        while (abuf[n] && n + 1 < sizeof abuf)
            n++;
        uint64_t p = heap_alloc_user((uint64_t)n + 1, 0);
        if (p == 0 || !u_write(p, abuf, (uint64_t)n + 1)) {
            kfree(tmp);
            st.last_error = 8;
            return 0;
        }
        ptr = p;
        outlen = n + 1;
    }
    kfree(tmp);
    if (!u_write(upout, &ptr, 8)) {
        st.last_error = 87;
        return 0;
    }
    if (ulenout != 0 && !u_write(ulenout, &outlen, 4)) {
        st.last_error = 87;
        return 0;
    }
    return 1;
}

static int64_t win32_gui_call(struct syscall_frame *f, unsigned id,
                              uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                              int *upcalled)
{
    switch (id) {
    case WIN32_API_OpenClipboard:
        clip_open = 1;
        clip_sync_desktop();
        serial_write("win32: OpenClipboard\n");
        return 1;
    case WIN32_API_EmptyClipboard:
        if (!clip_open)
            return 0;
        clip_clear_all();
        serial_write("win32: EmptyClipboard\n");
        return 1;
    case WIN32_API_CloseClipboard:
        clip_open = 0;
        serial_write("win32: CloseClipboard\n");
        return 1;
    case WIN32_API_SetClipboardData:
        return clip_set(a1, a2);
    case WIN32_API_GetClipboardData:
        return clip_get(a1);
    case WIN32_API_IsClipboardFormatAvailable:
        return clip_available(a1);
    case WIN32_API_EnumClipboardFormats:
        return clip_enum(a1);
    case WIN32_API_GetFileVersionInfoSizeA:
        return ver_info_size(a1, a2, 0);
    case WIN32_API_GetFileVersionInfoSizeW:
        return ver_info_size(a1, a2, 1);
    case WIN32_API_GetFileVersionInfoA:
        return ver_info_copy(a1, a2, a3, a4, 0);
    case WIN32_API_GetFileVersionInfoW:
        return ver_info_copy(a1, a2, a3, a4, 1);
    case WIN32_API_VerQueryValueA:
        return ver_query(a1, a2, a3, a4, 0);
    case WIN32_API_VerQueryValueW:
        return ver_query(a1, a2, a3, a4, 1);
    case WIN32_API_GetFileVersionInfoSizeExA:
        return ver_info_size(a2, a3, 0);
    case WIN32_API_GetFileVersionInfoSizeExW:
        return ver_info_size(a2, a3, 1);
    case WIN32_API_GetFileVersionInfoExA:
        return ver_info_copy(a2, a3, a4, arg_on_stack(f, 5), 0);
    case WIN32_API_GetFileVersionInfoExW:
        return ver_info_copy(a2, a3, a4, arg_on_stack(f, 5), 1);
    default:
        break;
    }
    return win32_gui_core_call(f, id, a1, a2, a3, a4, upcalled);
}
