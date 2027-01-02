/* WindClone - GDI texte et dessin dans une fenetre reelle (0.1.957).
 *
 * Surcouche de texte GDI : TextOutA/W et DrawTextA/W honorent SetTextColor,
 * SetBkColor et SetBkMode (OPAQUE remplit le fond, TRANSPARENT laisse la
 * surface existante). TextOutW est ajoute a la table des API. Rectangle,
 * MoveToEx/LineTo, SetPixel/GetPixel et CreateCompatibleDC/Bitmap + BitBlt
 * s'appuient sur le coeur GDI de win32_core.inc et peignent dans le raster
 * de la fenetre, presente a l'ecran par EndPaint.
 * Inclus par win32.c apres win32_msg.inc. SPDX-License-Identifier: MIT */
#define DW_OPAQUE 2

static int dw_slen(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void dw_draw_text(struct gdi_t *t, int x, int y, const char *s,
                         int len, uint32_t rgb)
{
    int sc = t->font_h >= 16 ? 2 : 1;
    int cw = 8 * sc, lh = 8 * sc;
    if (t->bkmode != 1 && len > 0)
        gt_fill(t, x, y, x + len * cw, y + lh, t->bk);
    gt_text(t, x, y, s, rgb);
}

static int64_t dw_text_out(uint64_t dc, int32_t x, int32_t y, uint64_t ptr,
                           int wide)
{
    struct gdi_t t;
    if (!gdi_begin_dc(dc, &t)) return 0;
    char text[256];
    if (ptr == 0) return 0;
    if (wide) {
        if (u_wstr_ascii(ptr, text, sizeof text) < 0) return 0;
    } else {
        if (u_cstr(ptr, text, sizeof text) < 0) return 0;
    }
    int len = dw_slen(text);
    dw_draw_text(&t, (int)x, (int)y, text, len, t.text);
    return 1;
}

static int64_t dw_draw_text_call(struct syscall_frame *f, uint64_t dc,
                                 uint64_t tptr, int32_t count, uint64_t rcptr,
                                 int wide)
{
    struct gdi_t t;
    if (!gdi_begin_dc(dc, &t)) return 0;
    int32_t rc[4];
    if (rcptr == 0 || !u_read(rcptr, rc, 16)) return 0;
    uint32_t flags = (uint32_t)arg_on_stack(f, 5);
    char text[256];
    if (tptr == 0) return 0;
    if (wide) {
        if (u_wstr_ascii(tptr, text, sizeof text) < 0) return 0;
    } else if (count < 0) {
        if (u_cstr(tptr, text, sizeof text) < 0) return 0;
    } else {
        int n = count;
        if (n > (int)sizeof text - 1) n = (int)sizeof text - 1;
        if (n > 0 && !u_read(tptr, text, (uint64_t)n)) return 0;
        text[n] = 0;
    }
    int len = dw_slen(text);
    int sc = t.font_h >= 16 ? 2 : 1;
    int cw = 8 * sc, lh = 8 * sc;
    if (t.bkmode != 1)
        gt_fill(&t, rc[0], rc[1], rc[2], rc[3], t.bk);
    int x = rc[0], y = rc[1];
    if (flags & 1) x = (rc[0] + rc[2] - len * cw) / 2;
    if (flags & 2) x = rc[2] - len * cw;
    if (flags & 4) y = (rc[1] + rc[3] - lh) / 2;
    if (flags & 8) y = rc[3] - lh;
    gt_text(&t, x, y, text, t.text);
    return lh;
}

static int64_t dw_syscall(struct syscall_frame *f)
{
    unsigned id = (unsigned)f->r10;
    uint64_t a1 = f->rcx, a2 = f->rdx, a3 = f->r8, a4 = f->r9;
    switch (id) {
    case WIN32_API_TextOutA:
        return dw_text_out(a1, (int32_t)a2, (int32_t)a3, a4, 0);
    case WIN32_API_TextOutW:
        return dw_text_out(a1, (int32_t)a2, (int32_t)a3, a4, 1);
    case WIN32_API_DrawTextA:
        return dw_draw_text_call(f, a1, a2, (int32_t)a3, a4, 0);
    case WIN32_API_DrawTextW:
        return dw_draw_text_call(f, a1, a2, -1, a4, 1);
    default:
        return win32_msg_syscall(f);
    }
}
