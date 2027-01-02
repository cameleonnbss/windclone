/* Lot messages de fenetre 0.1.953 : etat d'invalidation par fenetre,
 * BeginPaint/EndPaint reels, boucle GetMessage/PeekMessage/DispatchMessage
 * avec WM_PAINT, WM_COMMAND, WM_NOTIFY, SendMessage/PostMessage entre
 * fenetres, SetTimer/KillTimer et TIMERPROC via DispatchMessage.
 * Inclus par win32.c apres win32_core.inc. SPDX-License-Identifier: MIT */
#define MSG_WM_PAINT   0x000F
#define MSG_WM_NOTIFY  0x004E
#define MSG_WM_COMMAND 0x0111
#define MSG_WM_TIMER   0x0113
#define MSG_WM_QUIT    0x0012
#define MSG_WM_APP     0x8000
#define MSG_MAX_WSTATE 48
#define MSG_MAX_NS     16

struct msg_wstate {
    int used;
    uint64_t hwnd;
    int invalid, erase;
    int l, t, r, b;
    int ever_painted;
};
struct msg_nstate { int used; uint64_t hwnd; int last; };

static struct msg_wstate msg_ws[MSG_MAX_WSTATE];
static struct msg_nstate msg_ns[MSG_MAX_NS];

static void msg_reset(void)
{
    memset(msg_ws, 0, sizeof msg_ws);
    memset(msg_ns, 0, sizeof msg_ns);
    memset(st.timers, 0, sizeof st.timers);
}

static int msg_client_h(struct win32_window *w)
{
    int h = w->h - (w->is_child ? 0 : w->client_dy);
    return h > 0 ? h : 0;
}

static struct msg_wstate *msg_wstate_for(struct win32_window *w, int create)
{
    if (w == NULL)
        return NULL;
    for (unsigned i = 0; i < MSG_MAX_WSTATE; i++)
        if (msg_ws[i].used && msg_ws[i].hwnd == w->hwnd)
            return &msg_ws[i];
    if (!create)
        return NULL;
    for (unsigned i = 0; i < MSG_MAX_WSTATE; i++) {
        if (!msg_ws[i].used) {
            struct msg_wstate *s = &msg_ws[i];
            memset(s, 0, sizeof *s);
            s->used = 1;
            s->hwnd = w->hwnd;
            s->invalid = 1;
            s->erase = 1;
            s->l = 0;
            s->t = 0;
            s->r = w->w;
            s->b = msg_client_h(w);
            return s;
        }
    }
    return NULL;
}

static int msg_ws_invalid(struct win32_window *w)
{
    struct msg_wstate *s = msg_wstate_for(w, 1);
    return s != NULL && s->invalid;
}

/* --- WM_PAINT : zone invalide par fenetre, BeginPaint / EndPaint reels --- */
static int64_t msg_invalidate(uint64_t hwnd, uint64_t rect, int erase)
{
    int any = 0;
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *w = &st.wins[i];
        if (!w->used || w->is_child)
            continue;
        if (hwnd != 0 && w->hwnd != hwnd)
            continue;
        struct msg_wstate *s = msg_wstate_for(w, 1);
        if (s == NULL)
            continue;
        int cl = 0, ct = 0, cr = w->w, cb = msg_client_h(w);
        int l = cl, t = ct, r = cr, b = cb;
        if (rect != 0) {
            int32_t rc[4];
            if (!u_read(rect, rc, 16))
                return 0;
            l = rc[0];
            t = rc[1];
            r = rc[2];
            b = rc[3];
            if (l < cl) l = cl;
            if (t < ct) t = ct;
            if (r > cr) r = cr;
            if (b > cb) b = cb;
        }
        if (r <= l || b <= t)
            continue;
        if (s->invalid) {
            if (l < s->l) s->l = l;
            if (t < s->t) s->t = t;
            if (r > s->r) s->r = r;
            if (b > s->b) s->b = b;
        } else {
            s->l = l;
            s->t = t;
            s->r = r;
            s->b = b;
            s->invalid = 1;
        }
        if (erase)
            s->erase = 1;
        any = 1;
        serial_write("win32: InvalidateRect hwnd ");
        serial_write_hex(w->hwnd);
        serial_write(" rect ");
        serial_write_dec((uint64_t)s->l);
        serial_write(",");
        serial_write_dec((uint64_t)s->t);
        serial_write(",");
        serial_write_dec((uint64_t)s->r);
        serial_write(",");
        serial_write_dec((uint64_t)s->b);
        serial_write(erase ? " erase=1\n" : " erase=0\n");
    }
    return any ? 1 : 0;
}

static int64_t msg_begin_paint(uint64_t hwnd, uint64_t psptr)
{
    struct win32_window *w = win_for(hwnd);
    if (w == NULL || psptr == 0)
        return 0;
    struct msg_wstate *s = msg_wstate_for(w, 1);
    uint8_t ps[72];
    memset(ps, 0, sizeof ps);
    uint64_t hdc = 0x8000 | w->hwnd;
    memcpy(ps, &hdc, 8);
    int32_t erase = s != NULL && s->erase ? 1 : 0;
    int32_t rc[4] = { 0, 0, 0, 0 };
    if (s != NULL && s->invalid) {
        rc[0] = s->l;
        rc[1] = s->t;
        rc[2] = s->r;
        rc[3] = s->b;
    }
    memcpy(ps + 8, &erase, 4);
    memcpy(ps + 12, rc, 16);
    if (!u_write(psptr, ps, sizeof ps))
        return 0;
    if (s != NULL) {
        s->invalid = 0;
        s->erase = 0;
        s->ever_painted = 1;
    }
    serial_write("win32: BeginPaint hwnd ");
    serial_write_hex(w->hwnd);
    serial_write(" rect ");
    serial_write_dec((uint64_t)rc[0]);
    serial_write(",");
    serial_write_dec((uint64_t)rc[1]);
    serial_write(",");
    serial_write_dec((uint64_t)rc[2]);
    serial_write(",");
    serial_write_dec((uint64_t)rc[3]);
    serial_write(" erase ");
    serial_write_dec(erase ? 1 : 0);
    serial_write("\n");
    return (int64_t)hdc;
}

static int64_t msg_end_paint(uint64_t hwnd, uint64_t psptr)
{
    (void)psptr;
    struct win32_window *w = win_for(hwnd);
    if (w == NULL)
        return 0;
    present_window(w);
    serial_write("win32: EndPaint hwnd ");
    serial_write_hex(w->hwnd);
    serial_write("\n");
    return 1;
}

static int64_t msg_update_window(struct syscall_frame *f, uint64_t hwnd,
                                 int *upcalled)
{
    struct win32_window *w = win_for(hwnd);
    if (w == NULL)
        return 0;
    struct msg_wstate *s = msg_wstate_for(w, 1);
    if (s == NULL || !s->invalid)
        return 1;
    serial_write("win32: WM_PAINT hwnd ");
    serial_write_hex(w->hwnd);
    serial_write("\n");
    if (w->proc == 0) {
        s->invalid = 0;
        s->erase = 0;
        return 1;
    }
    if (!prepare_upcall(f, w->proc, w->hwnd, MSG_WM_PAINT, 0, 0, CB_DISPATCH)) {
        serial_write("win32: upcall refused\n");
        return 1;
    }
    *upcalled = 1;
    return 0;
}

/* --- boucle de messages -------------------------------------------------- */
static void msg_wait_tick(void)
{
    uint64_t t0 = timer_ticks();
    unsigned long fl;
    __asm__ volatile("pushfq; pop %0" : "=r"(fl));
    __asm__ volatile("sti");
    while (timer_ticks() == t0)
        __asm__ volatile("pause");
    if (!(fl & 0x200))
        __asm__ volatile("cli");
}

static void msg_fill_user(uint8_t *msg, const struct win32_pmsg *m)
{
    memset(msg, 0, 48);
    uint32_t message = m->msg;
    memcpy(msg, &m->hwnd, 8);
    memcpy(msg + 8, &message, 4);
    memcpy(msg + 16, &m->wparam, 8);
    memcpy(msg + 24, &m->lparam, 8);
    uint32_t t = (uint32_t)(timer_ticks() * 10);
    memcpy(msg + 32, &t, 4);
}

static int msg_has_paint(uint64_t hwnd)
{
    for (int i = 0; i < st.msg_count; i++)
        if (st.msgs[i].msg == MSG_WM_PAINT && st.msgs[i].hwnd == hwnd)
            return 1;
    return 0;
}

static int msg_pop(struct win32_pmsg *out, int remove)
{
    if (st.msg_count > 0) {
        *out = st.msgs[0];
        if (remove) {
            for (int i = 1; i < st.msg_count; i++)
                st.msgs[i - 1] = st.msgs[i];
            st.msg_count--;
        }
        return 1;
    }
    uint64_t now = timer_ticks();
    for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++) {
        struct win32_timer *t = &st.timers[i];
        if (t->used && t->interval > 0 && now >= t->due) {
            out->msg = MSG_WM_TIMER;
            out->hwnd = t->hwnd;
            out->wparam = t->id;
            out->lparam = t->proc;
            if (remove)
                t->due = now + (t->interval + 9) / 10;
            serial_write("win32: WM_TIMER hwnd ");
            serial_write_hex(t->hwnd);
            serial_write(" id ");
            serial_write_dec(t->id);
            serial_write(" proc ");
            serial_write_hex(t->proc);
            serial_write("\n");
            return 1;
        }
    }
    if (remove && !st.quit_posted) {
        struct win32_window *pick = NULL;
        if (st.last_win >= 0 && st.wins[st.last_win].used &&
            !st.wins[st.last_win].is_child &&
            msg_ws_invalid(&st.wins[st.last_win]))
            pick = &st.wins[st.last_win];
        if (pick == NULL) {
            for (int i = WIN32_MAX_WINDOWS - 1; i >= 0; i--) {
                struct win32_window *w = &st.wins[i];
                if (!w->used || w->is_child)
                    continue;
                if (msg_ws_invalid(w)) {
                    pick = w;
                    break;
                }
            }
        }
        if (pick != NULL && !msg_has_paint(pick->hwnd)) {
            out->msg = MSG_WM_PAINT;
            out->hwnd = pick->hwnd;
            out->wparam = 0;
            out->lparam = 0;
            return 1;
        }
    }
    return 0;
}

static void msg_notify_listview(struct win32_window *c, int sel)
{
    uint64_t h = heap_alloc_user(24, 1);
    if (h == 0)
        return;
    uint64_t from = c->hwnd;
    uint64_t id = c->ctrl_id & 0xFFFF;
    uint32_t code = 0xFFFFFF9Bu;       /* LVN_ITEMCHANGED (UINT)-101 */
    u_write(h, &from, 8);
    u_write(h + 8, &id, 8);
    u_write(h + 16, &code, 4);
    serial_write("win32: WM_NOTIFY parent ");
    serial_write_hex(c->parent);
    serial_write(" from ");
    serial_write_hex(c->hwnd);
    serial_write(" id ");
    serial_write_dec(id);
    serial_write(" code ");
    serial_write_signed(-101);
    serial_write(" sel ");
    serial_write_dec((uint64_t)(sel < 0 ? 0 : sel));
    serial_write("\n");
    gui_post_message(c->parent, MSG_WM_NOTIFY, id, h);
}

/* Compare la selection courante de chaque LISTVIEW a la derniere notifiee :
 * un clic, une fleche ou LVM_SETITEMSTATE qui change la selection envoie un
 * WM_NOTIFY avec NMHDR (hwndFrom, idFrom, code) vers la fenetre parente. */
static void msg_notify_check(void)
{
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        struct win32_window *c = &st.wins[i];
        if (!c->used || !c->is_child || c->ctrl != 8)
            continue;
        struct win32_lview *lv = gui_lview_for(c);
        if (lv == NULL)
            continue;
        struct msg_nstate *ns = NULL;
        for (unsigned k = 0; k < MSG_MAX_NS; k++)
            if (msg_ns[k].used && msg_ns[k].hwnd == c->hwnd) {
                ns = &msg_ns[k];
                break;
            }
        if (ns == NULL) {
            for (unsigned k = 0; k < MSG_MAX_NS; k++)
                if (!msg_ns[k].used) {
                    ns = &msg_ns[k];
                    ns->used = 1;
                    ns->hwnd = c->hwnd;
                    ns->last = -1;
                    break;
                }
        }
        if (ns == NULL)
            continue;
        if (lv->sel != ns->last) {
            ns->last = lv->sel;
            if (lv->sel >= 0)
                msg_notify_listview(c, lv->sel);
        }
    }
}

static int msg_get_message(struct syscall_frame *f, uint64_t ptr, int wide)
{
    (void)f;
    (void)wide;
    uint8_t msg[48];
    if (ptr == 0 || !u_ok(ptr, sizeof msg, 1))
        return -1;
    struct win32_pmsg m;
    uint64_t idle_since = timer_ticks();
    for (;;) {
        memset(&m, 0, sizeof m);
        gui_alt_f4();
        win32_pump_keys();
        gui_pump_mouse();
        msg_notify_check();
        if (msg_pop(&m, 1)) {
            msg_fill_user(msg, &m);
            if (!u_write(ptr, msg, sizeof msg))
                return -1;
            return 1;
        }
        if (st.quit_posted)
            break;
        if (st.interactive && st.last_win >= 0 &&
            st.wins[st.last_win].used &&
            gui_surface_gone(&st.wins[st.last_win])) {
            st.quit_posted = 1;
            break;
        }
        msg_wait_tick();
        shell_program_pump();
        if (desktop_wants_frame() || shell_program_dirty_any()) {
            desktop_frame();
            shell_program_clear_dirty_all();
        }
        int timers_active = 0;
        for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
            if (st.timers[i].used)
                timers_active = 1;
        int has_children = 0;
        for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++)
            if (st.wins[i].used && st.wins[i].is_child)
                has_children = 1;
        if (!timers_active && !has_children &&
            timer_ticks() - idle_since >= 100)
            break;
    }
    memset(msg, 0, sizeof msg);
    uint32_t message = MSG_WM_QUIT;
    memcpy(msg + 8, &message, 4);
    if (!u_write(ptr, msg, sizeof msg))
        return -1;
    return 0;
}

static int msg_peek_message(struct syscall_frame *f, uint64_t ptr, int remove,
                            int wide)
{
    (void)f;
    (void)wide;
    uint8_t msg[48];
    struct win32_pmsg m;
    if (ptr == 0)
        return 0;
    gui_alt_f4();
    win32_pump_keys();
    gui_pump_mouse();
    msg_notify_check();
    if (!msg_pop(&m, remove ? 1 : 0)) {
        if (!remove)
            return 0;
        msg_wait_tick();
        win32_pump_desktop();
        win32_pump_keys();
        gui_pump_mouse();
        msg_notify_check();
        if (!msg_pop(&m, 1))
            return 0;
    }
    msg_fill_user(msg, &m);
    if (!u_write(ptr, msg, sizeof msg))
        return 0;
    return 1;
}

static int64_t msg_dispatch_message(struct syscall_frame *f, uint64_t ptr,
                                    int wide, int *upcalled)
{
    uint8_t mb[48];
    if (ptr == 0 || !u_read(ptr, mb, sizeof mb))
        return 0;
    uint64_t hwnd = 0, wparam = 0, lparam = 0;
    uint32_t message = 0;
    memcpy(&hwnd, mb, 8);
    memcpy(&message, mb + 8, 4);
    memcpy(&wparam, mb + 16, 8);
    memcpy(&lparam, mb + 24, 8);
    if (message == MSG_WM_TIMER && lparam != 0) {
        uint32_t tick = (uint32_t)(timer_ticks() * 10);
        serial_write("win32: DispatchMessage WM_TIMER proc ");
        serial_write_hex(lparam);
        serial_write(" id ");
        serial_write_dec(wparam);
        serial_write("\n");
        if (prepare_upcall(f, lparam, hwnd, message, wparam, tick,
                           CB_DISPATCH)) {
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
    struct win32_window *w = win_for(hwnd);
    if (w == NULL)
        return 0;
    if (message == MSG_WM_PAINT) {
        serial_write("win32: WM_PAINT hwnd ");
        serial_write_hex(hwnd);
        serial_write("\n");
    } else if (message == MSG_WM_COMMAND) {
        serial_write("win32: DispatchMessage WM_COMMAND id ");
        serial_write_dec(wparam & 0xFFFF);
        serial_write(" hwnd ");
        serial_write_hex(hwnd);
        serial_write("\n");
    } else if (message == MSG_WM_NOTIFY) {
        serial_write("win32: DispatchMessage WM_NOTIFY id ");
        serial_write_dec(wparam & 0xFFFF);
        serial_write(" lparam ");
        serial_write_hex(lparam);
        serial_write("\n");
    }
    if (w->is_child && w->ctrl != 0 && w->proc == 0) {
        int save = gui_wide;
        gui_wide = wide ? 1 : 0;
        int64_t r = gui_control_proc(w, message, wparam, lparam);
        gui_wide = save;
        msg_notify_check();
        return r;
    }
    if (w->proc != 0) {
        if (prepare_upcall(f, w->proc, w->hwnd, message, wparam, lparam,
                           CB_DISPATCH)) {
            *upcalled = 1;
            return 0;
        }
    }
    return gui_def_window_proc(w, message, wparam, lparam);
}

/* --- SendMessage / PostMessage ------------------------------------------- */
static int64_t msg_post(uint64_t hwnd, uint32_t msg, uint64_t wp, uint64_t lp)
{
    if (hwnd != 0 && win_for(hwnd) == NULL)
        return 0;
    if (msg >= MSG_WM_APP) {
        serial_write("win32: PostMessage hwnd ");
        serial_write_hex(hwnd);
        serial_write(" msg ");
        serial_write_dec(msg);
        serial_write(" w ");
        serial_write_dec(wp);
        serial_write(" l ");
        serial_write_dec(lp);
        serial_write("\n");
    }
    return gui_post_message(hwnd, msg, wp, lp);
}

static int64_t msg_send_message(struct syscall_frame *f, uint64_t hwnd,
                                uint32_t msg, uint64_t wp, uint64_t lp,
                                int wide, int *upcalled)
{
    struct win32_window *w = win_for(hwnd);
    if (w == NULL)
        return 0;
    if (msg >= MSG_WM_APP) {
        serial_write("win32: SendMessage hwnd ");
        serial_write_hex(hwnd);
        serial_write(" msg ");
        serial_write_dec(msg);
        serial_write(" w ");
        serial_write_dec(wp);
        serial_write(" l ");
        serial_write_dec(lp);
        serial_write("\n");
    }
    if (w->is_child && w->ctrl == 1 && msg == 0x00F5) { /* BM_CLICK */
        serial_write("win32: SendMessage hwnd ");
        serial_write_hex(hwnd);
        serial_write(" BM_CLICK\n");
        if (w->parent != 0) {
            uint64_t id = w->ctrl_id & 0xFFFF;
            serial_write("win32: button click id ");
            serial_write_dec(id);
            serial_write("\n");
            gui_post_message(w->parent, MSG_WM_COMMAND, id, w->hwnd);
        }
        return 1;
    }
    int64_t r = gui_send_message(f, hwnd, msg, wp, lp, wide, upcalled);
    if (!*upcalled)
        msg_notify_check();
    return r;
}

/* --- timers -------------------------------------------------------------- */
static int64_t msg_set_timer(uint64_t hwnd, uint64_t id, uint32_t interval,
                             uint64_t proc)
{
    if (hwnd != 0 && win_for(hwnd) == NULL)
        return 0;
    unsigned slot = WIN32_MAX_TIMERS;
    for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
        if (!st.timers[i].used) {
            slot = i;
            break;
        }
    if (slot == WIN32_MAX_TIMERS)
        return 0;
    if (id == 0) {
        id = 1;
        while (id < 100) {
            int used = 0;
            for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++)
                if (st.timers[i].used && st.timers[i].id == id)
                    used = 1;
            if (!used)
                break;
            id++;
        }
    }
    struct win32_timer *t = &st.timers[slot];
    t->used = 1;
    t->hwnd = hwnd;
    t->id = id;
    t->interval = interval;
    t->proc = proc;
    t->due = timer_ticks() + (interval + 9) / 10;
    if (t->due == timer_ticks())
        t->due++;
    serial_write("win32: SetTimer hwnd ");
    serial_write_hex(hwnd);
    serial_write(" id ");
    serial_write_dec(id);
    serial_write(" every ");
    serial_write_dec(interval);
    serial_write(" ms proc ");
    serial_write_hex(proc);
    serial_write("\n");
    return (int64_t)id;
}

static int64_t msg_kill_timer(uint64_t hwnd, uint64_t id)
{
    for (unsigned i = 0; i < WIN32_MAX_TIMERS; i++) {
        if (st.timers[i].used && st.timers[i].hwnd == hwnd &&
            st.timers[i].id == id) {
            st.timers[i].used = 0;
            serial_write("win32: KillTimer hwnd ");
            serial_write_hex(hwnd);
            serial_write(" id ");
            serial_write_dec(id);
            serial_write("\n");
            return 1;
        }
    }
    serial_write("win32: KillTimer miss hwnd ");
    serial_write_hex(hwnd);
    serial_write(" id ");
    serial_write_dec(id);
    serial_write("\n");
    return 0;
}

/* --- point d'entree SYS_WIN32 -------------------------------------------- */
static int64_t win32_msg_syscall(struct syscall_frame *f)
{
    unsigned id = (unsigned)f->r10;
    uint64_t a1 = f->rcx, a2 = f->rdx, a3 = f->r8, a4 = f->r9;
    int upcalled = 0;
    int64_t r = 0;
    switch (id) {
    case WIN32_API_GetMessageA:
        r = msg_get_message(f, a1, 0);
        break;
    case WIN32_API_GetMessageW:
        r = msg_get_message(f, a1, 1);
        break;
    case WIN32_API_PeekMessageA:
        r = msg_peek_message(f, a1, (int)arg_on_stack(f, 5) == 1, 0);
        break;
    case WIN32_API_PeekMessageW:
        r = msg_peek_message(f, a1, (int)arg_on_stack(f, 5) == 1, 1);
        break;
    case WIN32_API_DispatchMessageA:
        r = msg_dispatch_message(f, a1, 0, &upcalled);
        break;
    case WIN32_API_DispatchMessageW:
        r = msg_dispatch_message(f, a1, 1, &upcalled);
        break;
    case WIN32_API_PostQuitMessage:
        st.quit_posted = 1;
        serial_write("win32: PostQuitMessage\n");
        r = 0;
        break;
    case WIN32_API_UpdateWindow:
        r = msg_update_window(f, a1, &upcalled);
        break;
    case WIN32_API_BeginPaint:
        r = msg_begin_paint(a1, a2);
        break;
    case WIN32_API_EndPaint:
        r = msg_end_paint(a1, a2);
        break;
    case WIN32_API_InvalidateRect:
        r = msg_invalidate(a1, a2, (int)a3);
        break;
    case WIN32_API_PostMessageA:
    case WIN32_API_PostMessageW:
        r = msg_post(a1, (uint32_t)a2, a3, a4);
        break;
    case WIN32_API_SendMessageA:
        r = msg_send_message(f, a1, (uint32_t)a2, a3, a4, 0, &upcalled);
        break;
    case WIN32_API_SendMessageW:
        r = msg_send_message(f, a1, (uint32_t)a2, a3, a4, 1, &upcalled);
        break;
    case WIN32_API_SetTimer:
        r = msg_set_timer(a1, a2, (uint32_t)a3, a4);
        break;
    case WIN32_API_KillTimer:
        r = msg_kill_timer(a1, a2);
        break;
    default:
        return win32_core_syscall(f);
    }
    if (upcalled)
        return (int64_t)f->rax;
    return r;
}
