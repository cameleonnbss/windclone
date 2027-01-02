/* Lot jeux et compatibilite .exe 0.1.913 : GDI alpha par pixel et copies
 * entre DC quelconques, inclus par win32.c. SPDX-License-Identifier: MIT
 */
static uint32_t gui_898_gt_get(struct gdi_t *t, int x, int y)
{
    y += t->oy;
    if (x < 0 || y < 0 || x >= t->wpx || y >= t->hpx)
        return 0xFFFFFFFFu;
    if (t->w != NULL)
        return wraster()[y * t->wpx + x];
    if (t->bits == NULL || (t->bpp != 24 && t->bpp != 32))
        return 0;
    int row = t->topdown ? y : (t->hpx - 1 - y);
    uint8_t *p = t->bits + (size_t)row * (size_t)t->stride +
                 (size_t)x * (size_t)(t->bpp / 8);
    if (t->bpp == 32)
        return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
               ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static int gui_898_gdi_blit(uint64_t dst_dc, int xd, int yd, int dw, int dh,
                        uint64_t src_dc, int xs, int ys, int sw, int sh,
                        int mode, uint32_t alpha, uint32_t transp, uint32_t rop,
                        int srcalpha)
{
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0)
        return 0;
    struct gdi_t ts, td;
    if (!gdi_begin_dc(src_dc, &ts) || !gdi_begin_dc(dst_dc, &td))
        return 0;
    int same = (src_dc == dst_dc);
    uint32_t *tmp = NULL;
    if (same) {
        tmp = (uint32_t *)kmalloc((size_t)dw * (size_t)dh * 4);
        if (tmp == NULL)
            return 0;
    }
    for (int y = 0; y < dh; y++) {
        int sy = ys + (int)((long long)y * sh / dh);
        if (sy < 0) sy = 0;
        if (sy >= ts.hpx) sy = ts.hpx - 1;
        for (int x = 0; x < dw; x++) {
            int sx = xs + (int)((long long)x * sw / dw);
            if (sx < 0) sx = 0;
            if (sx >= ts.wpx) sx = ts.wpx - 1;
            uint32_t raw = gui_898_gt_get(&ts, sx, sy);
            uint32_t sp = raw & 0xFFFFFFu;
            if (mode == 3 && (sp & 0xFFFFFFu) == (transp & 0xFFFFFFu))
                continue;
            if (mode == 1 || mode == 3) {
                if (rop == 0x00330008u) /* NOTSRCCOPY */
                    sp = (~sp) & 0xFFFFFFu;
                else if (rop == 0x42u) /* BLACKNESS */
                    sp = 0;
                else if (rop == 0xFF0062u) /* WHITENESS */
                    sp = 0xFFFFFFu;
            }
            uint32_t out = sp;
            if (mode == 2) {
                uint32_t dp = gui_898_gt_get(&td, xd + x, yd + y) & 0xFFFFFFu;
                uint32_t sa = alpha;
                if (srcalpha)
                    sa = (((raw >> 24) & 0xFFu) * alpha) / 255u;
                if (sa == 0) {
                    out = dp;
                } else if (sa < 255) {
                    uint32_t sr = (sp >> 16) & 0xFF, sg = (sp >> 8) & 0xFF, sb = sp & 0xFF;
                    uint32_t dr = (dp >> 16) & 0xFF, dg = (dp >> 8) & 0xFF, db = dp & 0xFF;
                    uint32_t orr = (dr * (255 - sa) + sr * sa) / 255;
                    uint32_t og = (dg * (255 - sa) + sg * sa) / 255;
                    uint32_t ob = (db * (255 - sa) + sb * sa) / 255;
                    out = (orr << 16) | (og << 8) | ob;
                }
            }
            if (same)
                tmp[y * dw + x] = out;
            else
                gt_px(&td, xd + x, yd + y, out);
        }
    }
    if (same) {
        for (int y = 0; y < dh; y++)
            for (int x = 0; x < dw; x++)
                gt_px(&td, xd + x, yd + y, tmp[y * dw + x]);
        kfree(tmp);
    }
    return 1;
}
