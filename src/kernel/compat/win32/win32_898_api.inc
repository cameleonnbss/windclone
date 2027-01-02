/* Lot 0.1.913 : reponse aux entrees ajoutees, avant l'aiguillage historique. */

static int64_t win32_898_alpha_blend(struct syscall_frame *f, uint64_t a1)
{
    int xd = (int32_t)f->rdx, yd = (int32_t)f->r8, wd = (int32_t)f->r9;
    int hd = (int32_t)arg_on_stack(f, 5);
    uint64_t src = arg_on_stack(f, 6);
    int xs = (int32_t)arg_on_stack(f, 7), ys = (int32_t)arg_on_stack(f, 8);
    int ws = (int32_t)arg_on_stack(f, 9), hs = (int32_t)arg_on_stack(f, 10);
    uint32_t blend = (uint32_t)arg_on_stack(f, 11);
    uint32_t alpha = (blend >> 16) & 0xFF;
    int srcalpha = ((blend >> 24) & 0xFF) == 1; /* AC_SRC_ALPHA */
    int ok = gui_898_gdi_blit(a1, xd, yd, wd, hd, src, xs, ys, ws, hs,
                              2, alpha, 0, 0x00CC0020u, srcalpha);
    serial_write("win32: AlphaBlend alpha ");
    serial_write_dec(alpha);
    if (srcalpha)
        serial_write(" srcalpha=1");
    serial_write("\n");
    struct win32_window *dw = win_for_dc(a1);
    if (dw && dw->slot >= 0)
        present_window(dw);
    return ok;
}

static int64_t win32_898_bitblt(struct syscall_frame *f, uint64_t a1)
{
    int xd = (int32_t)f->rdx, yd = (int32_t)f->r8, wd = (int32_t)f->r9;
    int hd = (int32_t)arg_on_stack(f, 5);
    uint64_t src = arg_on_stack(f, 6);
    int xs = (int32_t)arg_on_stack(f, 7), ys = (int32_t)arg_on_stack(f, 8);
    if (wd <= 0 || hd <= 0 || wd > WIN32_MAX_W || hd > WIN32_MAX_H)
        return 0;
    int ok = gui_898_gdi_blit(a1, xd, yd, wd, hd, src, xs, ys, wd, hd,
                              1, 0, 0, 0x00CC0020u, 0);
    if (ok) {
        serial_write("win32: BitBlt cross-dc ");
        serial_write_dec((uint64_t)wd);
        serial_write("x");
        serial_write_dec((uint64_t)hd);
        serial_write("\n");
    }
    struct win32_window *dw = win_for_dc(a1);
    if (dw && dw->slot >= 0)
        present_window(dw);
    return ok;
}

int64_t win32_syscall(struct syscall_frame *f)
{
    unsigned id = (unsigned)f->r10;
    uint64_t a1 = f->rcx, a2 = f->rdx, a3 = f->r8, a4 = f->r9;
    int upcalled = 0;
    int64_t r, c899;
    if (win32_899_clip_dispatch(id, a1, a2, &c899))
        return c899;
    switch (id) {
    case WIN32_API___stdio_common_vfwprintf:
        return ucrt_vfwprintf(a2, a3, arg_on_stack(f, 5));
    case WIN32_API___stdio_common_vswprintf:
        return ucrt_vswprintf(a2, a3, a4, arg_on_stack(f, 6));
    case WIN32_API_DialogBoxIndirectParamW:
    case WIN32_API_DialogBoxIndirectParamA:
        r = gui_898_begin_sz(f, a2, 2048, a4, arg_on_stack(f, 5), &upcalled,
                             "DialogBoxIndirectParam");
        break;
    case WIN32_API_DialogBoxParamW:
    case WIN32_API_DialogBoxParamA:
        r = gui_898_resource(f, a1, a2, a4, arg_on_stack(f, 5), &upcalled,
                             id == WIN32_API_DialogBoxParamW);
        break;
    case WIN32_API_AlphaBlend:
        return win32_898_alpha_blend(f, a1);
    case WIN32_API_BitBlt: {
        uint64_t src = arg_on_stack(f, 6);
        int old_handles = (memdc_for(src) != NULL) ||
            (memdc_for(a1) == NULL && win_for_dc(a1) != NULL &&
             win_for_dc(src) == win_for_dc(a1));
        if (!old_handles)
            return win32_898_bitblt(f, a1);
        break;
    }
    default:
        break;
    }
    if (id == WIN32_API___stdio_common_vfwprintf ||
        id == WIN32_API___stdio_common_vswprintf ||
        id == WIN32_API_DialogBoxIndirectParamW ||
        id == WIN32_API_DialogBoxIndirectParamA ||
        id == WIN32_API_DialogBoxParamW || id == WIN32_API_DialogBoxParamA) {
        if (upcalled)
            return (int64_t)f->rax;
        return r;
    }
    r = win32_898_old_syscall(f);
    return r;
}
