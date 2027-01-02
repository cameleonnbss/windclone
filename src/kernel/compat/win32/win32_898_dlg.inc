/* Lot jeux et compatibilite .exe 0.1.913 : dialogues sur ressource RT_DIALOG
 * (DLGTEMPLATE ANSI et DLGTEMPLATEEX Unicode), inclus par win32.c.
 * SPDX-License-Identifier: MIT
 */
static int gui_dlg_wstr_ord(uint64_t *pp, uint64_t end, char *out, unsigned cap,
                            int *ord_out)
{
    if (ord_out != NULL) *ord_out = -1;
    if (cap) out[0] = '\0';
    uint16_t w = 0;
    if (*pp + 2 > end || !u_read(*pp, &w, 2)) return -1;
    *pp += 2;
    if (w == 0) return 0;
    if (w == 0xFFFF) {
        uint16_t o = 0;
        if (*pp + 2 > end || !u_read(*pp, &o, 2)) return -1;
        *pp += 2;
        if (ord_out != NULL) *ord_out = (int)o;
        return 0;
    }
    unsigned o = 0;
    for (;;) {
        if (cap && o + 1 < cap) out[o++] = w < 0x80 ? (char)w : '?';
        if (*pp + 2 > end || !u_read(*pp, &w, 2)) break;
        *pp += 2;
        if (w == 0) break;
    }
    if (cap) out[o < cap ? o : cap - 1] = '\0';
    return 0;
}

static int gui_dlg_ctrl_of(const char *cls, int ord)
{
    if (ord >= 0) {
        unsigned low = (unsigned)ord & 0xFF;
        if (low == 0x80) return 1;
        if (low == 0x81) return 3;
        if (low == 0x82) return 2;
        if (low == 0x83) return 7;
        return 2;
    }
    if (lcase_eq(cls, "button")) return 1;
    if (lcase_eq(cls, "edit")) return 3;
    if (lcase_eq(cls, "listbox")) return 7;
    return 2;
}

static int64_t gui_898_begin_ex(struct syscall_frame *f, uint64_t tmpl,
                                   uint64_t size, uint64_t dlgproc,
                                   uint64_t initparam, int *upcalled,
                                   const char *src)
{
    uint64_t end = tmpl + size;
    uint16_t hdr[13];
    if (size < 26 || !u_read(tmpl, hdr, sizeof hdr))
        return 0;
    uint32_t style = (uint32_t)hdr[6] | ((uint32_t)hdr[7] << 16);
    uint16_t cdit = hdr[8];
    int16_t dcx = (int16_t)hdr[11], dcy = (int16_t)hdr[12];
    uint64_t p = tmpl + 26;
    char tmp[128];
    gui_dlg_wstr_ord(&p, end, tmp, sizeof tmp, NULL);   /* menu */
    gui_dlg_wstr_ord(&p, end, tmp, sizeof tmp, NULL);   /* classe */
    char title[64];
    gui_dlg_wstr_ord(&p, end, title, sizeof title, NULL);
    if (style & 0x40) {            /* DS_SETFONT : taille, poids, italique, jeu, police */
        p += 2 + 2 + 1 + 1;
        gui_dlg_wstr_ord(&p, end, tmp, sizeof tmp, NULL);
    }
    int ww = dcx * 2;
    int hh = dcy * 2;
    if (ww < 200) ww = 320;
    if (ww > 800) ww = 800;
    if (hh < 100) hh = 180;
    if (hh > WIN32_MAX_H) hh = WIN32_MAX_H;
    int idx = gui_modal_open(title, ww, hh, dlgproc);
    if (idx < 0)
        return 0;
    struct win32_window *dlg = &st.wins[idx];
    dlg->style = style;
    st.dlg_hwnd = (int)dlg->hwnd;
    st.dlg_done = 0;
    st.dlg_result = 0;
    serial_write("win32: ");
    serial_write(src);
    serial_write(" hwnd ");
    serial_write_hex(dlg->hwnd);
    serial_write(" title '");
    serial_write(title);
    serial_write("' items ");
    serial_write_dec((uint64_t)cdit);
    serial_write("\n");
    for (uint16_t it = 0; it < cdit && p + 22 <= end; it++) {
        p = (p + 3) & ~3ULL;
        uint16_t ih[11];
        if (!u_read(p, ih, sizeof ih))
            break;
        uint32_t istyle = (uint32_t)ih[4] | ((uint32_t)ih[5] << 16);
        int16_t ix = (int16_t)ih[6], iy = (int16_t)ih[7];
        int16_t icx = (int16_t)ih[8], icy = (int16_t)ih[9];
        int id = (int)ih[10];
        p += 22;
        p = (p + 3) & ~3ULL;       /* classe alignee sur DWORD dans DLGTEMPLATEEX */
        char cls[32];
        int ord = -1;
        gui_dlg_wstr_ord(&p, end, cls, sizeof cls, &ord);
        int ctrl = gui_dlg_ctrl_of(cls, ord);
        char text[128];
        gui_dlg_wstr_ord(&p, end, text, sizeof text, NULL);
        uint16_t extra = 0;
        if (p + 2 <= end)
            u_read(p, &extra, 2);
        p += 2 + (uint64_t)extra;
        int cw_px = icx * 2;
        int ch_px = icy * 2;
        if (cw_px < 16) cw_px = 16;
        if (ch_px < 12) ch_px = 12;
        gui_dialog_add_child(dlg, ctrl, id, ix * 2 + 8, iy * 2 + 8,
                             cw_px, ch_px, text, istyle);
    }
    present_window(dlg);
    if (!prepare_upcall(f, dlgproc, dlg->hwnd, 0x0110, 0, initparam, CB_DIALOG)) {
        gui_modal_close(idx);
        st.dlg_hwnd = 0;
        return 0;
    }
    *upcalled = 1;
    return 0;
}

static int64_t gui_898_begin_sz(struct syscall_frame *f, uint64_t tmpl,
                                   uint64_t size, uint64_t dlgproc,
                                   uint64_t initparam, int *upcalled,
                                   const char *src)
{
    if (tmpl == 0 || dlgproc == 0)
        return 0;
    if (size < 18)
        size = 2048;
    uint16_t exsig[2] = { 0, 0 };
    if (u_read(tmpl, exsig, 4) && exsig[0] == 1 && exsig[1] == 0xFFFF)
        return gui_898_begin_ex(f, tmpl, size, dlgproc, initparam, upcalled, src);
    uint64_t end = tmpl + size;
    uint16_t hdr[9];
    if (!u_read(tmpl, hdr, sizeof hdr))
        return 0;
    uint32_t style = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 16);
    uint16_t cdit = hdr[4];
    int16_t dcx = (int16_t)hdr[7], dcy = (int16_t)hdr[8];
    uint64_t p = tmpl + 18;
    char tmp[128];
    gui_dlg_string(&p, end, tmp, sizeof tmp);       /* menu */
    gui_dlg_string(&p, end, tmp, sizeof tmp);       /* classe */
    char title[64];
    gui_dlg_string(&p, end, title, sizeof title);
    if (style & 0x40) {            /* DS_SETFONT : taille puis police ANSI */
        p += 2;
        gui_dlg_string(&p, end, tmp, sizeof tmp);
    }
    int ww = dcx * 2;
    int hh = dcy * 2;
    if (ww < 200) ww = 320;
    if (ww > 800) ww = 800;
    if (hh < 100) hh = 180;
    if (hh > WIN32_MAX_H) hh = WIN32_MAX_H;
    int idx = gui_modal_open(title, ww, hh, dlgproc);
    if (idx < 0)
        return 0;
    struct win32_window *dlg = &st.wins[idx];
    dlg->style = style;
    st.dlg_hwnd = (int)dlg->hwnd;
    st.dlg_done = 0;
    st.dlg_result = 0;
    serial_write("win32: ");
    serial_write(src);
    serial_write(" hwnd ");
    serial_write_hex(dlg->hwnd);
    serial_write(" title '");
    serial_write(title);
    serial_write("' items ");
    serial_write_dec((uint64_t)cdit);
    serial_write("\n");
    for (uint16_t it = 0; it < cdit && p + 18 <= end; it++) {
        p = (p + 3) & ~3ULL;
        uint16_t ih[9];
        if (!u_read(p, ih, sizeof ih))
            break;
        uint32_t istyle = (uint32_t)ih[0] | ((uint32_t)ih[1] << 16);
        int16_t ix = (int16_t)ih[4], iy = (int16_t)ih[5];
        int16_t icx = (int16_t)ih[6], icy = (int16_t)ih[7];
        int id = (int)ih[8];
        p += 18;
        char cls[32];
        cls[0] = '\0';
        uint64_t cp = p;
        uint16_t cw = 0;
        if (!u_read(cp, &cw, 2)) break;
        int ctrl = 2;
        if (cw == 0xFFFF) {
            uint16_t ord = 0;
            u_read(cp + 2, &ord, 2);
            p = cp + 4;
            ctrl = gui_dlg_ctrl_of(cls, (int)ord);
        } else {
            gui_dlg_string(&p, end, cls, sizeof cls);
            ctrl = gui_dlg_ctrl_of(cls, -1);
        }
        char text[128];
        gui_dlg_string(&p, end, text, sizeof text);
        uint16_t extra = 0;
        if (p + 2 <= end)
            u_read(p, &extra, 2);
        p += 2 + (uint64_t)extra;
        int cw_px = icx * 2;
        int ch_px = icy * 2;
        if (cw_px < 16) cw_px = 16;
        if (ch_px < 12) ch_px = 12;
        gui_dialog_add_child(dlg, ctrl, id, ix * 2 + 8, iy * 2 + 8,
                             cw_px, ch_px, text, istyle);
    }
    present_window(dlg);
    if (!prepare_upcall(f, dlgproc, dlg->hwnd, 0x0110, 0, initparam, CB_DIALOG)) {
        gui_modal_close(idx);
        st.dlg_hwnd = 0;
        return 0;
    }
    *upcalled = 1;
    return 0;
}

/* DialogBoxParamA/W : modele DLGTEMPLATE[EX] lu dans les ressources (type
 * RT_DIALOG = 5) du module hInstance. */
static int64_t gui_898_resource(struct syscall_frame *f, uint64_t hinst,
                                   uint64_t name, uint64_t dlgproc,
                                   uint64_t initparam, int *upcalled, int wide)
{
    uint16_t nbuf[128];
    uint32_t nid = 0;
    const uint16_t *nstr = NULL;
    if ((name >> 16) == 0) {
        nid = (uint32_t)name;
    } else if (wide) {
        if (u_wstr_exact(name, nbuf, 128) < 0) {
            st.last_error = 1813;
            return 0;
        }
        nstr = nbuf;
    } else {
        char tmpn[128];
        if (u_cstr(name, tmpn, sizeof tmpn) < 0) {
            st.last_error = 1813;
            return 0;
        }
        ascii_to_wtext(tmpn, nbuf, 128);
        nstr = nbuf;
    }
    if (hinst == 0)
        hinst = st.exe_base;
    uint64_t hrsrc = 0, data = 0;
    uint32_t size = 0;
    int rc = pe_find_resource(hinst, 5, NULL, nid, nstr, 0, &hrsrc, &data, &size);
    if (rc != 0) {
        st.last_error = (uint32_t)(rc == -1 ? 1813 : 1814);
        serial_write("win32: DialogBoxParam resource not found\n");
        return 0;
    }
    serial_write("win32: DialogBoxParam res bytes ");
    serial_write_dec((uint64_t)size);
    serial_write("\n");
    return gui_898_begin_sz(f, data, (uint64_t)size, dlgproc, initparam,
                               upcalled, "DialogBoxParam");
}
