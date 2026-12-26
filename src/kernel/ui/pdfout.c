/* WindClone — Export PDF.
 *
 * Writes real PDF 1.4 files:
 *  - text documents: Helvetica WinAnsi, 60 wrapped lines per page, with the
 *    file name and date in the header of every page;
 *  - Paint drawings: a full-resolution RGB image XObject encoded as
 *    ASCIIHexDecode (streamed, so no large buffer is needed) plus a text
 *    caption carrying the name and date.
 * The content stream comes before the image stream so the built-in viewer
 * can read the caption even when the whole image lies past its file cap.
 */
#include <stdint.h>
#include <stddef.h>
#include "pdfout.h"
#include "vfs.h"
#include "string.h"

#define PDF_TEXT_MAXPAGES 256
#define PDF_LPP 60
#define PDF_WRAP 88
#define PDF_PAGEBUF 16384
#define PDF_MAX_OBJ 520

struct pdfw {
    int fd;
    int err;
    int pos;
    int xref[PDF_MAX_OBJ];
    int nobj;
};

static void pw_write(struct pdfw *w, const void *data, int n)
{
    if (w->err || n <= 0) return;
    int off = 0;
    const uint8_t *p = (const uint8_t *)data;
    while (off < n) {
        int64_t r = vfs_write(w->fd, p + off, (uint64_t)(n - off));
        if (r <= 0) { w->err = 1; return; }
        off += (int)r;
    }
    w->pos += n;
}

static void pw_str(struct pdfw *w, const char *s)
{
    int n = 0;
    while (s && s[n]) n++;
    pw_write(w, s, n);
}

static void pw_dec(struct pdfw *w, unsigned v)
{
    char t[16];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 15) { t[n++] = (char)('0' + v % 10); v /= 10; }
    char out[16];
    for (int i = 0; i < n; i++) out[i] = t[n - 1 - i];
    pw_write(w, out, n);
}

static void pw_escaped_str(struct pdfw *w, const char *s, int maxn)
{
    const uint8_t *p = (const uint8_t *)s;
    int n = 0;
    while (p && p[n]) n++;
    if (maxn >= 0 && n > maxn) n = maxn;
    for (int i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (c == '(' || c == ')' || c == '\\') {
            char b[2]; b[0] = '\\'; b[1] = (char)c;
            pw_write(w, b, 2);
        } else if (c < 32 || c >= 127) {
            char b = (c >= 127) ? '?' : ' ';
            pw_write(w, &b, 1);
        } else {
            pw_write(w, &c, 1);
        }
    }
}

static void pw_obj_begin(struct pdfw *w, int id)
{
    if (id > 0 && id < PDF_MAX_OBJ) w->xref[id] = w->pos;
    if (id > w->nobj) w->nobj = id;
    pw_dec(w, (unsigned)id);
    pw_str(w, " 0 obj\n");
}

static void pw_obj_end(struct pdfw *w)
{
    pw_str(w, "\nendobj\n");
}

/* UTF-8 to WinAnsi (Latin-1 plus the usual Windows punctuation extras). */
static int cp_winansi(unsigned cp)
{
    if (cp == 0x20AC) return 0x80;
    if (cp == 0x201A) return 0x82;
    if (cp == 0x0192) return 0x83;
    if (cp == 0x201E) return 0x84;
    if (cp == 0x2026) return 0x85;
    if (cp == 0x2020) return 0x86;
    if (cp == 0x2021) return 0x87;
    if (cp == 0x2013) return 0x96;
    if (cp == 0x2014) return 0x97;
    if (cp == 0x2018) return 0x91;
    if (cp == 0x2019) return 0x92;
    if (cp == 0x201C) return 0x93;
    if (cp == 0x201D) return 0x94;
    if (cp == 0x0152) return 0x8C;
    if (cp == 0x0153) return 0x9C;
    if (cp == 0x0178) return 0x9F;
    if (cp >= 0x20 && cp < 0x7F) return (int)cp;
    if (cp >= 0xA0 && cp <= 0xFF) return (int)cp;
    if (cp == '\t') return ' ';
    return '?';
}

static int utf8_next(const uint8_t *s, int n, int *pos, unsigned *cp)
{
    int i = *pos;
    if (i >= n) return 0;
    uint8_t c = s[i++];
    unsigned v;
    if (c < 0x80) {
        v = c;
    } else if ((c & 0xE0) == 0xC0 && i < n && (s[i] & 0xC0) == 0x80) {
        v = ((unsigned)(c & 0x1F) << 6) | (s[i++] & 0x3F);
    } else if ((c & 0xF0) == 0xE0 && i + 1 < n &&
               (s[i] & 0xC0) == 0x80 && (s[i + 1] & 0xC0) == 0x80) {
        v = ((unsigned)(c & 0x0F) << 12) | ((unsigned)(s[i] & 0x3F) << 6) |
            (s[i + 1] & 0x3F);
        i += 2;
    } else if ((c & 0xF8) == 0xF0 && i + 2 < n &&
               (s[i] & 0xC0) == 0x80 && (s[i + 1] & 0xC0) == 0x80 &&
               (s[i + 2] & 0xC0) == 0x80) {
        v = '?';
        i += 3;
    } else {
        v = '?';
    }
    *pos = i;
    *cp = v;
    return 1;
}

/* One wrapped line (WinAnsi bytes) from the UTF-8 text. */
static int next_text_line(const uint8_t *s, int n, int *pos, uint8_t *out, int *outlen)
{
    if (*pos >= n) return 0;
    int len = 0;
    while (*pos < n) {
        unsigned cp = 0;
        if (!utf8_next(s, n, pos, &cp)) break;
        if (cp == '\r') continue;
        if (cp == '\n') { out[len] = '\0'; *outlen = len; return 1; }
        out[len++] = (uint8_t)cp_winansi(cp);
        if (len >= PDF_WRAP) { out[len] = '\0'; *outlen = len; return 1; }
    }
    out[len] = '\0';
    *outlen = len;
    return 1;
}

/* Build one page content stream (header + up to PDF_LPP body lines). */
static int build_page_content(uint8_t *buf, int cap, const char *name,
                              const char *date, const uint8_t *text, int len,
                              int *pos)
{
    int o = 0;
#define PUTS(s) do { const char *_p = (s); while (*_p && o < cap) buf[o++] = (uint8_t)*_p++; } while (0)
#define PUTB(c) do { if (o < cap) buf[o++] = (uint8_t)(c); } while (0)
#define ESC(ch) do { uint8_t _c = (uint8_t)(ch); \
        if (_c == '(' || _c == ')' || _c == '\\') { PUTB('\\'); PUTB(_c); } \
        else if (_c >= 32 || _c == '\t') PUTB(_c); \
        else PUTB(' '); } while (0)
    PUTS("BT\n/F1 14 Tf\n50 800 Td\n(");
    if (name) {
        for (int i = 0; name[i] && i < 90 && o < cap - 4; i++) ESC(name[i]);
    }
    PUTS(" - ");
    if (date) {
        for (int i = 0; date[i] && i < 40 && o < cap - 4; i++) ESC(date[i]);
    }
    PUTS(") Tj\n/F1 11 Tf\n0 -24 Td\n");
    for (int k = 0; k < PDF_LPP; k++) {
        uint8_t line[PDF_WRAP + 2];
        int ll = 0;
        if (!next_text_line(text, len, pos, line, &ll)) break;
        if (k > 0) PUTS("T*\n");
        PUTB('(');
        for (int i = 0; i < ll && o < cap - 6; i++) ESC(line[i]);
        PUTS(") Tj\n");
    }
    PUTS("ET\n");
#undef PUTS
#undef PUTB
#undef ESC
    return o;
}

static int append_text_obj(uint8_t *buf, int o, int cap, const char *s)
{
    while (s && *s && o < cap - 1) buf[o++] = (uint8_t)*s++;
    return o;
}

static int append_uint(uint8_t *buf, int o, int cap, unsigned v)
{
    char t[12]; int n = 0;
    if (v == 0) t[n++] = '0';
    while (v > 0 && n < 11) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n > 0 && o < cap - 1) buf[o++] = (uint8_t)t[--n];
    return o;
}

static void write_xref(struct pdfw *w, int total_obj, int xref_pos)
{
    pw_str(w, "xref\n0 ");
    pw_dec(w, (unsigned)(total_obj + 1));
    pw_str(w, "\n0000000000 65535 f \n");
    for (int i = 1; i <= total_obj; i++) {
        char off[24];
        int n = 0;
        unsigned v = (unsigned)(w->xref[i] < 0 ? 0 : w->xref[i]);
        char t[12]; int tn = 0;
        if (v == 0) t[tn++] = '0';
        while (v > 0) { t[tn++] = (char)('0' + v % 10); v /= 10; }
        int pad = 10 - tn;
        while (pad-- > 0) off[n++] = '0';
        while (tn > 0) off[n++] = t[--tn];
        off[n++] = ' ';
        off[n++] = '0'; off[n++] = '0'; off[n++] = '0'; off[n++] = '0';
        off[n++] = ' '; off[n++] = 'n'; off[n++] = ' '; off[n++] = '\n';
        pw_write(w, off, n);
    }
    pw_str(w, "trailer\n<< /Size ");
    pw_dec(w, (unsigned)(total_obj + 1));
    pw_str(w, " /Root 1 0 R /Info ");
    pw_dec(w, (unsigned)total_obj);
    pw_str(w, " 0 R >>\nstartxref\n");
    pw_dec(w, (unsigned)xref_pos);
    pw_str(w, "\n%%EOF\n");
}

/* Build a real text PDF. Returns 0 or -1. */
int pdfout_write_text(const char *path, const char *name, const char *date,
                      const char *text, int len,
                      int *bytes_out, int *pages_out, int *lines_out)
{
    const uint8_t *s = (const uint8_t *)(text ? text : "");
    if (len < 0) len = 0;
    int total_lines = 0;
    {
        int pos = 0;
        uint8_t tmp[PDF_WRAP + 2];
        int tl = 0;
        while (next_text_line(s, len, &pos, tmp, &tl)) total_lines++;
    }
    int pages = total_lines > 0 ? (total_lines + PDF_LPP - 1) / PDF_LPP : 1;
    if (pages > PDF_TEXT_MAXPAGES) pages = PDF_TEXT_MAXPAGES;

    int fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    struct pdfw w;
    w.fd = fd; w.err = 0; w.pos = 0; w.nobj = 0;
    for (int i = 0; i < PDF_MAX_OBJ; i++) w.xref[i] = 0;

    pw_str(&w, "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");

    int font_id = 3 + pages * 2;
    int info_id = font_id + 1;
    int total_obj = info_id;

    /* 1: Catalog */
    pw_obj_begin(&w, 1);
    pw_str(&w, "<< /Type /Catalog /Pages 2 0 R >>");
    pw_obj_end(&w);

    /* 2: Pages */
    pw_obj_begin(&w, 2);
    pw_str(&w, "<< /Type /Pages /Kids [");
    for (int i = 0; i < pages; i++) {
        pw_dec(&w, (unsigned)(3 + i * 2));
        pw_str(&w, " 0 R");
        if (i + 1 < pages) pw_str(&w, " ");
    }
    pw_str(&w, "] /Count ");
    pw_dec(&w, (unsigned)pages);
    pw_str(&w, " >>");
    pw_obj_end(&w);

    static uint8_t pagebuf[PDF_PAGEBUF];
    int pos = 0;
    for (int p = 0; p < pages; p++) {
        int pid = 3 + p * 2;
        int cid = pid + 1;
        int clen = build_page_content(pagebuf, (int)sizeof pagebuf, name, date,
                                      s, len, &pos);
        pw_obj_begin(&w, pid);
        pw_str(&w, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
                   "/Resources << /Font << /F1 ");
        pw_dec(&w, (unsigned)font_id);
        pw_str(&w, " 0 R >> >> /Contents ");
        pw_dec(&w, (unsigned)cid);
        pw_str(&w, " 0 R >>");
        pw_obj_end(&w);

        pw_obj_begin(&w, cid);
        pw_str(&w, "<< /Length ");
        pw_dec(&w, (unsigned)clen);
        pw_str(&w, " >>\nstream\n");
        pw_write(&w, pagebuf, clen);
        pw_str(&w, "\nendstream");
        pw_obj_end(&w);
    }

    /* Font. */
    pw_obj_begin(&w, font_id);
    pw_str(&w, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica "
               "/Encoding /WinAnsiEncoding >>");
    pw_obj_end(&w);

    /* Info. */
    pw_obj_begin(&w, info_id);
    pw_str(&w, "<< /Title (");
    pw_escaped_str(&w, name ? name : "Document", 90);
    pw_str(&w, ") /Creator (WindClone) /Producer (WindClone PDF) "
               "/CreationDate (D:");
    pw_escaped_str(&w, date ? date : "", 40);
    pw_str(&w, ") >>");
    pw_obj_end(&w);
    write_xref(&w, total_obj, w.pos);
    vfs_close(fd);
    if (w.err) return -1;
    if (bytes_out) *bytes_out = w.pos;
    if (pages_out) *pages_out = pages;
    if (lines_out) *lines_out = total_lines;
    return 0;
}

/* Build an image PDF: page with caption text and a RGB image XObject. */
int pdfout_write_image(const char *path, const char *name, const char *date,
                       const uint32_t *pixels, int stride, int wimg, int himg,
                       int *bytes_out)
{
    if (!pixels || wimg <= 0 || himg <= 0) return -1;
    int fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return -1;
    struct pdfw w;
    w.fd = fd; w.err = 0; w.pos = 0; w.nobj = 0;
    for (int i = 0; i < PDF_MAX_OBJ; i++) w.xref[i] = 0;

    pw_str(&w, "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");

    /* 1: Catalog */
    pw_obj_begin(&w, 1);
    pw_str(&w, "<< /Type /Catalog /Pages 2 0 R >>");
    pw_obj_end(&w);

    /* 2: Pages */
    pw_obj_begin(&w, 2);
    pw_str(&w, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    pw_obj_end(&w);

    /* 3: Page */
    pw_obj_begin(&w, 3);
    pw_str(&w, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
               "/Resources << /Font << /F1 6 0 R >> "
               "/XObject << /Im0 5 0 R >> >> /Contents 4 0 R >>");
    pw_obj_end(&w);

    /* 4: Content stream: caption text then the image. */
    static uint8_t cbuf[1024];
    int co = 0;
    co = append_text_obj(cbuf, co, (int)sizeof cbuf, "BT\n/F1 14 Tf\n50 800 Td\n(");
    {
        const uint8_t *p = (const uint8_t *)(name ? name : "Dessin");
        for (int i = 0; p[i] && i < 70 && co < (int)sizeof cbuf - 8; i++) {
            uint8_t c = p[i];
            if (c == '(' || c == ')' || c == '\\') cbuf[co++] = '\\';
            cbuf[co++] = (c >= 32 && c < 127) ? c : '?';
        }
    }
    co = append_text_obj(cbuf, co, (int)sizeof cbuf, " - ");
    {
        const uint8_t *p = (const uint8_t *)(date ? date : "");
        for (int i = 0; p[i] && i < 40 && co < (int)sizeof cbuf - 8; i++) {
            uint8_t c = p[i];
            if (c == '(' || c == ')' || c == '\\') cbuf[co++] = '\\';
            cbuf[co++] = (c >= 32 && c < 127) ? c : '?';
        }
    }
    co = append_text_obj(cbuf, co, (int)sizeof cbuf,
                         ") Tj\n/F1 10 Tf\n0 -20 Td\n(Image du dessin ");
    co = append_uint(cbuf, co, (int)sizeof cbuf, (unsigned)wimg);
    co = append_text_obj(cbuf, co, (int)sizeof cbuf, "x");
    co = append_uint(cbuf, co, (int)sizeof cbuf, (unsigned)himg);
    co = append_text_obj(cbuf, co, (int)sizeof cbuf, ") Tj\nET\nq\n");
    co = append_uint(cbuf, co, (int)sizeof cbuf, (unsigned)wimg);
    co = append_text_obj(cbuf, co, (int)sizeof cbuf, " 0 0 ");
    co = append_uint(cbuf, co, (int)sizeof cbuf, (unsigned)himg);
    co = append_text_obj(cbuf, co, (int)sizeof cbuf, " 40 420 cm\n/Im0 Do\nQ\n");

    pw_obj_begin(&w, 4);
    pw_str(&w, "<< /Length ");
    pw_dec(&w, (unsigned)co);
    pw_str(&w, " >>\nstream\n");
    pw_write(&w, cbuf, co);
    pw_str(&w, "\nendstream");
    pw_obj_end(&w);

    /* 5: Image XObject, full RGB samples as ASCIIHexDecode. */
    int hexlen = wimg * himg * 3 * 2 + 2;
    pw_obj_begin(&w, 5);
    pw_str(&w, "<< /Type /XObject /Subtype /Image /Width ");
    pw_dec(&w, (unsigned)wimg);
    pw_str(&w, " /Height ");
    pw_dec(&w, (unsigned)himg);
    pw_str(&w, " /ColorSpace /DeviceRGB /BitsPerComponent 8 "
               "/Filter /ASCIIHexDecode /Length ");
    pw_dec(&w, (unsigned)hexlen);
    pw_str(&w, " >>\nstream\n");
    {
        static const char hx[] = "0123456789ABCDEF";
        uint8_t obuf[512];
        int on = 0;
        for (int y = 0; y < himg; y++) {
            for (int x = 0; x < wimg; x++) {
                uint32_t pix = pixels[y * stride + x];
                uint8_t rgb[3];
                rgb[0] = (uint8_t)((pix >> 16) & 0xFF);
                rgb[1] = (uint8_t)((pix >> 8) & 0xFF);
                rgb[2] = (uint8_t)(pix & 0xFF);
                for (int k = 0; k < 3; k++) {
                    obuf[on++] = (uint8_t)hx[(rgb[k] >> 4) & 15];
                    obuf[on++] = (uint8_t)hx[rgb[k] & 15];
                    if (on >= (int)sizeof obuf - 4) {
                        pw_write(&w, obuf, on);
                        on = 0;
                    }
                }
            }
        }
        obuf[on++] = '>';
        obuf[on++] = '\n';
        pw_write(&w, obuf, on);
    }
    pw_str(&w, "endstream");
    pw_obj_end(&w);

    /* 6: Font */
    pw_obj_begin(&w, 6);
    pw_str(&w, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica "
               "/Encoding /WinAnsiEncoding >>");
    pw_obj_end(&w);

    /* 7: Info */
    pw_obj_begin(&w, 7);
    pw_str(&w, "<< /Title (");
    pw_escaped_str(&w, name ? name : "Dessin", 90);
    pw_str(&w, ") /Creator (WindClone) /Producer (WindClone PDF) "
               "/CreationDate (D:");
    pw_escaped_str(&w, date ? date : "", 40);
    pw_str(&w, ") >>");
    pw_obj_end(&w);

    write_xref(&w, 7, w.pos);
    vfs_close(fd);
    if (w.err) return -1;
    if (bytes_out) *bytes_out = w.pos;
    return 0;
}
