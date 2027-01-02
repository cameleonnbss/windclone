/* WindClone - Win32 GUI layer, surcouche lot user32 0.1.950.
 *
 * Le coeur historique reste dans win32_gui_core.inc, inclus tel quel. Cette
 * surcouche repond aux fonctions user32 ajoutees (classe de fenetre, etat des
 * fenetres, introspection des menus, conversion de coordonnees).
 * SPDX-License-Identifier: MIT
 */
#define win32_gui_call win32_gui_core_call
#include "win32_gui_core.inc"
#undef win32_gui_call

#define EXT_MAX_CLASSES 128
#define EXT_MAX_MSTATE  256

struct ext_class_entry {
    uint64_t hwnd;
    char name[64];
};

struct ext_menu_state {
    uint64_t menu;
    int index;
    int checked;
    int disabled;
    int used;
};

static struct ext_class_entry ext_classes[EXT_MAX_CLASSES];
static struct ext_menu_state ext_mstates[EXT_MAX_MSTATE];

static void ext_copy(char *dst, unsigned cap, const char *src)
{
    unsigned i = 0;
    if (cap == 0) return;
    while (src[i] && i + 1 < cap) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static unsigned ext_len(const char *s)
{
    unsigned n = 0;
    while (s[n]) n++;
    return n;
}

static void ext_class_store(uint64_t hwnd, const char *name)
{
    if (hwnd == 0 || name[0] == 0) return;
    for (unsigned i = 0; i < EXT_MAX_CLASSES; i++) {
        if (ext_classes[i].hwnd == hwnd || ext_classes[i].hwnd == 0) {
            ext_classes[i].hwnd = hwnd;
            ext_copy(ext_classes[i].name, sizeof ext_classes[i].name, name);
            return;
        }
    }
    ext_classes[0].hwnd = hwnd;
    ext_copy(ext_classes[0].name, sizeof ext_classes[0].name, name);
}

static const char *ext_class_name(struct win32_window *w, char *buf, unsigned cap)
{
    for (unsigned i = 0; i < EXT_MAX_CLASSES; i++) {
        if (ext_classes[i].hwnd == w->hwnd && ext_classes[i].name[0]) {
            ext_copy(buf, cap, ext_classes[i].name);
            return buf;
        }
    }
    switch (w->ctrl) {
    case 1: return "Button";
    case 2: return "Static";
    case 3: return "Edit";
    case 4: return "SysTabControl32";
    case 5: return "msctls_statusbar32";
    case 7: return "ListBox";
    case 8: return "SysListView32";
    default: return "Window";
    }
}

static int ext_menu_index(struct win32_menu *m, uint64_t item, int bypos)
{
    if (bypos) {
        if (item < (uint64_t)m->n) return (int)item;
        return -1;
    }
    for (int i = 0; i < m->n; i++)
        if (!m->items[i].sep && !m->items[i].popup &&
            (uint32_t)m->items[i].id == (uint32_t)item)
            return i;
    return -1;
}

static struct ext_menu_state *ext_mstate(uint64_t menu, int index, int create)
{
    for (int i = 0; i < EXT_MAX_MSTATE; i++) {
        if (ext_mstates[i].used && ext_mstates[i].menu == menu &&
            ext_mstates[i].index == index)
            return &ext_mstates[i];
    }
    if (!create) return NULL;
    for (int i = 0; i < EXT_MAX_MSTATE; i++) {
        if (!ext_mstates[i].used) {
            memset(&ext_mstates[i], 0, sizeof ext_mstates[i]);
            ext_mstates[i].used = 1;
            ext_mstates[i].menu = menu;
            ext_mstates[i].index = index;
            return &ext_mstates[i];
        }
    }
    return NULL;
}

static uint64_t ext_window_next(struct win32_window *w, int prev)
{
    int idx = -1;
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (&st.wins[i] == w) { idx = (int)i; break; }
    }
    if (idx < 0) return 0;
    if (prev) {
        for (int i = idx - 1; i >= 0; i--)
            if (st.wins[i].used && st.wins[i].is_child == w->is_child &&
                st.wins[i].parent == w->parent)
                return st.wins[i].hwnd;
    } else {
        for (unsigned i = (unsigned)idx + 1; i < WIN32_MAX_WINDOWS; i++)
            if (st.wins[i].used && st.wins[i].is_child == w->is_child &&
                st.wins[i].parent == w->parent)
                return st.wins[i].hwnd;
    }
    return 0;
}

static uint64_t ext_window_sibling(struct win32_window *w, int last)
{
    int found = 0;
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++) {
        if (st.wins[i].used && st.wins[i].is_child == w->is_child &&
            st.wins[i].parent == w->parent) {
            found = (int)(st.wins[i].hwnd & 0xFFFFFFFFu);
            if (!last) return found;
        }
    }
    return found;
}

static uint64_t ext_window_child(struct win32_window *w)
{
    for (unsigned i = 0; i < WIN32_MAX_WINDOWS; i++)
        if (st.wins[i].used && st.wins[i].is_child &&
            st.wins[i].parent == w->hwnd)
            return st.wins[i].hwnd;
    return 0;
}

static void ext_origin(struct win32_window *w, int *ox, int *oy)
{
    int depth = 0;
    int x = 0, y = 0;
    while (w != NULL && depth++ < 8) {
        x += w->x;
        y += w->y;
        if (!w->is_child) {
            y += w->client_dy;
            break;
        }
        w = win_for(w->parent);
    }
    *ox = x;
    *oy = y;
}

static int64_t ext_user32_call(unsigned id, uint64_t a1, uint64_t a2,
                               uint64_t a3, uint64_t a4, uint64_t flags)
{
    switch (id) {
    case WIN32_API_GetClassNameW:
    case WIN32_API_GetClassNameA: {
        int wide = (id == WIN32_API_GetClassNameW);
        struct win32_window *w = win_for(a1);
        if (w == NULL || a2 == 0) return 0;
        char tmp[64];
        const char *name = ext_class_name(w, tmp, sizeof tmp);
        unsigned n = ext_len(name);
        unsigned cap = (unsigned)a3;
        if (wide) {
            unsigned i = 0;
            for (; i < n && i + 1 < cap; i++) {
                uint16_t ch = (uint8_t)name[i];
                if (!u_write(a2 + (uint64_t)i * 2, &ch, 2)) return 0;
            }
            uint16_t z = 0;
            u_write(a2 + (uint64_t)i * 2, &z, 2);
        } else {
            unsigned i = 0;
            for (; i < n && i + 1 < cap; i++)
                if (!u_write(a2 + i, name + i, 1)) return 0;
            char z = 0;
            u_write(a2 + i, &z, 1);
        }
        serial_write("win32: user32 GetClassName=");
        serial_write(name);
        serial_write("\n");
        return (int64_t)n;
    }
    case WIN32_API_IsWindow: {
        int r = win_for(a1) != NULL;
        serial_write("win32: user32 IsWindow hwnd ");
        serial_write_hex(a1);
        serial_write(r ? " -> true\n" : " -> false\n");
        return r;
    }
    case WIN32_API_GetWindow: {
        struct win32_window *w = win_for(a1);
        if (w == NULL) return 0;
        uint64_t r = 0;
        switch ((unsigned)a2) {
        case 0: r = ext_window_sibling(w, 0); break;       /* GW_HWNDFIRST */
        case 1: r = ext_window_sibling(w, 1); break;       /* GW_HWNDLAST */
        case 2: r = ext_window_next(w, 0); break;          /* GW_HWNDNEXT */
        case 3: r = ext_window_next(w, 1); break;          /* GW_HWNDPREV */
        case 4: r = 0; break;                              /* GW_OWNER */
        case 5: r = ext_window_child(w); break;            /* GW_CHILD */
        default: r = 0; break;
        }
        serial_write("win32: user32 GetWindow cmd=");
        serial_write_dec(a2);
        serial_write(" -> ");
        serial_write_hex(r);
        serial_write("\n");
        return (int64_t)r;
    }
    case WIN32_API_GetDlgCtrlID: {
        struct win32_window *w = win_for(a1);
        int r = w ? (int)(int32_t)w->ctrl_id : 0;
        serial_write("win32: user32 GetDlgCtrlID=");
        serial_write_dec((uint64_t)(uint32_t)r);
        serial_write("\n");
        return r;
    }
    case WIN32_API_GetMenuItemCount: {
        struct win32_menu *m = gui_menu_for(a1);
        int n = m ? m->n : 0;
        serial_write("win32: user32 GetMenuItemCount=");
        serial_write_dec((uint64_t)n);
        serial_write("\n");
        return n;
    }
    case WIN32_API_GetMenuItemID: {
        struct win32_menu *m = gui_menu_for(a1);
        int r = -1;
        if (m != NULL && a2 < (uint64_t)m->n) {
            struct win32_menu_item *it = &m->items[a2];
            if (!it->sep && !it->popup) r = it->id;
        }
        return r;
    }
    case WIN32_API_GetMenuStringW:
    case WIN32_API_GetMenuStringA: {
        int wide = (id == WIN32_API_GetMenuStringW);
        struct win32_menu *m = gui_menu_for(a1);
        if (m == NULL) return 0;
        int idx = ext_menu_index(m, a2, ((unsigned)flags & 0x400u) != 0);
        if (idx < 0) return 0;
        const char *label = m->items[idx].sep ? "" : m->items[idx].label;
        unsigned n = ext_len(label);
        unsigned cap = (unsigned)a4;
        if (a3 != 0 && a4 != 0) {
            if (wide) {
                unsigned i = 0;
                for (; i < n && i + 1 < cap; i++) {
                    uint16_t ch = (uint8_t)label[i];
                    if (!u_write(a3 + (uint64_t)i * 2, &ch, 2)) return 0;
                }
                uint16_t z = 0;
                u_write(a3 + (uint64_t)i * 2, &z, 2);
            } else {
                unsigned i = 0;
                for (; i < n && i + 1 < cap; i++)
                    if (!u_write(a3 + i, label + i, 1)) return 0;
                char z = 0;
                u_write(a3 + i, &z, 1);
            }
        }
        unsigned ret = n;
        if (cap > 0 && ret >= cap) ret = cap - 1;
        serial_write("win32: user32 GetMenuString=");
        serial_write(label);
        serial_write("\n");
        return (int64_t)ret;
    }
    case WIN32_API_GetMenuState: {
        struct win32_menu *m = gui_menu_for(a1);
        if (m == NULL) return -1;
        int bypos = ((unsigned)a3 & 0x400u) != 0;
        int idx = ext_menu_index(m, a2, bypos);
        if (idx < 0) return -1;
        struct win32_menu_item *it = &m->items[idx];
        int flags = 0;
        if (it->sep) flags |= 0x800;   /* MF_SEPARATOR */
        if (it->popup) flags |= 0x10;  /* MF_POPUP */
        struct ext_menu_state *ms = ext_mstate(a1, idx, 0);
        if (ms != NULL) {
            if (ms->checked) flags |= 0x8;          /* MF_CHECKED */
            if (ms->disabled) flags |= 0x1 | 0x2;   /* MF_GRAYED|MF_DISABLED */
        }
        serial_write("win32: user32 GetMenuState flags=");
        serial_write_dec((uint64_t)(uint32_t)flags);
        serial_write("\n");
        return flags;
    }
    case WIN32_API_MapWindowPoints: {
        if (a3 == 0 || a4 == 0) return 0;
        struct win32_window *wf = win_for(a1);
        struct win32_window *wt = win_for(a2);
        int fx = 0, fy = 0, tx = 0, ty = 0;
        if (wf != NULL) ext_origin(wf, &fx, &fy);
        if (wt != NULL) ext_origin(wt, &tx, &ty);
        uint32_t n = (uint32_t)a4;
        if (n > 64) n = 64;
        for (uint32_t i = 0; i < n; i++) {
            int32_t xy[2];
            if (!u_read(a3 + (uint64_t)i * 8, xy, 8)) return 0;
            xy[0] += fx - tx;
            xy[1] += fy - ty;
            if (!u_write(a3 + (uint64_t)i * 8, xy, 8)) return 0;
        }
        serial_write("win32: user32 MapWindowPoints count=");
        serial_write_dec(a4);
        serial_write("\n");
        return 1;
    }
    default:
        return 0;
    }
}

static int64_t win32_gui_call(struct syscall_frame *f, unsigned id,
                              uint64_t a1, uint64_t a2, uint64_t a3,
                              uint64_t a4, int *upcalled)
{
    int64_t r = win32_gui_core_call(f, id, a1, a2, a3, a4, upcalled);

    if (id == WIN32_API_CreateWindowExW && r != 0) {
        char cls[64];
        cls[0] = 0;
        if (a2 != 0 && a2 < 0x10000) {
            struct win32_class *c = class_for(a2);
            if (c != NULL) ext_copy(cls, sizeof cls, c->name);
        } else if (a2 != 0) {
            if (u_wstr_ascii(a2, cls, sizeof cls) < 0) cls[0] = 0;
        }
        if (cls[0] != 0) ext_class_store((uint64_t)r, cls);
    }

    if (id == WIN32_API_GetSubMenu) {
        struct win32_menu *m = gui_menu_for(a1);
        if (m != NULL && a2 < (uint64_t)m->n && m->items[a2].popup != 0)
            return (int64_t)(uint64_t)(uint32_t)m->items[a2].popup;
        return 0;
    }

    if (id == WIN32_API_CheckMenuItem || id == WIN32_API_EnableMenuItem) {
        struct win32_menu *m = gui_menu_for(a1);
        if (m != NULL) {
            int bypos = ((unsigned)a3 & 0x400u) != 0;
            int idx = ext_menu_index(m, a2, bypos);
            if (idx >= 0) {
                struct ext_menu_state *ms = ext_mstate(a1, idx, 1);
                if (ms != NULL) {
                    if (id == WIN32_API_CheckMenuItem) {
                        int old = ms->checked ? 0x8 : 0;
                        ms->checked = ((unsigned)a3 & 0x8) != 0;
                        serial_write("win32: user32 CheckMenuItem index=");
                        serial_write_dec((uint64_t)idx);
                        serial_write(ms->checked ? " checked\n" : " unchecked\n");
                        return old;
                    } else {
                        int old = ms->disabled ? (0x1 | 0x2) : 0;
                        unsigned fl = (unsigned)a3;
                        ms->disabled = (fl & 0x3) != 0;
                        return old;
                    }
                }
            }
        }
        return 0;
    }

    if (id >= WIN32_API_GetClassNameW && id <= WIN32_API_MapWindowPoints) {
        uint64_t flags = 0;
        if (id == WIN32_API_GetMenuStringW || id == WIN32_API_GetMenuStringA)
            flags = arg_on_stack(f, 5);
        return ext_user32_call(id, a1, a2, a3, a4, flags);
    }

    return r;
}
