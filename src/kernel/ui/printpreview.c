/* WindClone — shared print-preview file writer. */
#include <stdint.h>
#include <stddef.h>
#include "printpreview.h"
#include "rtc.h"
#include "serial.h"
#include "vfs.h"
#include "wcabi.h"

static void pp_copy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void pp_append(char *d, int cap, int *n, const char *s)
{
    while (s && *s && *n < cap - 1) d[(*n)++] = *s++;
    d[*n] = '\0';
}

static void pp_append_int(char *d, int cap, int *n, int v, int width)
{
    char tmp[24];
    int t = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    if (u == 0) tmp[t++] = '0';
    while (u > 0 && t < 20) { tmp[t++] = (char)('0' + (u % 10)); u /= 10; }
    int pad = width - t;
    while (pad-- > 0 && *n < cap - 1) d[(*n)++] = '0';
    while (t > 0 && *n < cap - 1) d[(*n)++] = tmp[--t];
    d[*n] = '\0';
}

/* Keep only the final path component, drop its extension and invalid chars. */
static void pp_stem(const char *base, char *out, int cap)
{
    const char *s = base ? base : "";
    const char *last = s;
    for (const char *p = s; *p; p++) if (*p == '/' || *p == '\\') last = p + 1;
    int end = 0;
    while (last[end] && last[end] != '.') end++;
    if (end == 0) {
        const char *def = "document";
        int i = 0;
        while (def[i] && i < cap - 1) { out[i] = def[i]; i++; }
        out[i] = '\0';
        return;
    }
    int o = 0;
    for (int i = 0; i < end && o < cap - 1; i++) {
        char c = last[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.')
            out[o++] = c;
        else
            out[o++] = '_';
    }
    out[o] = '\0';
}

int printpreview_emit(const char *kind, const char *base,
                      const char *body, int len,
                      char *out_path, int path_cap, int *out_bytes)
{
    (void)kind;
    char stem[72];
    pp_stem(base, stem, (int)sizeof stem);
    int d = 0, mo = 0, yr = 0;
    if (!rtc_today(&d, &mo, &yr)) { d = 1; mo = 1; yr = 2026; }
    int hh = 0, mm = 0, ss = 0;
    rtc_now(&hh, &mm, &ss);
    if (hh < 0 || hh > 23) hh = 0;
    if (mm < 0 || mm > 59) mm = 0;

    char path[160];
    int n = 0;
    pp_append(path, (int)sizeof path, &n, "/Impression/");
    pp_append(path, (int)sizeof path, &n, stem);
    pp_append(path, (int)sizeof path, &n, "-");
    pp_append_int(path, (int)sizeof path, &n, yr, 4);
    pp_append_int(path, (int)sizeof path, &n, mo, 2);
    pp_append_int(path, (int)sizeof path, &n, d, 2);
    pp_append(path, (int)sizeof path, &n, "-");
    pp_append_int(path, (int)sizeof path, &n, hh, 2);
    pp_append_int(path, (int)sizeof path, &n, mm, 2);
    pp_append(path, (int)sizeof path, &n, ".txt");

    /* The folder may already exist from a previous print. */
    int64_t mk = vfs_mkdir("/Impression");
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        serial_write("printpreview: open failed ");
        serial_write_dec((uint64_t)(-fd));
        serial_write(" mkdir=");
        serial_write_dec((uint64_t)mk);
        serial_write(" path=");
        serial_write(path);
        serial_write("\n");
        return -1;
    }
    int64_t w = vfs_write(fd, body ? body : "", (uint64_t)(len > 0 ? len : 0));
    vfs_close((int)fd);
    if (w != (int64_t)(len > 0 ? len : 0)) {
        serial_write("printpreview: write failed ");
        serial_write_dec((uint64_t)w);
        serial_write(" len=");
        serial_write_dec((uint64_t)(len > 0 ? len : 0));
        serial_write(" path=");
        serial_write(path);
        serial_write("\n");
        return -1;
    }

    if (out_path && path_cap > 0) pp_copy(out_path, path_cap, path);
    if (out_bytes) *out_bytes = len > 0 ? len : 0;
    return 0;
}
