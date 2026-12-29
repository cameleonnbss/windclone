/* WindClone — Contacts.
 *
 * Liste Fluent avec avatars (initiales ou photo BMP réelle), fiche détaillée,
 * création, édition (nom, téléphone, e-mail, groupe, photo) et suppression.
 * Plus de 12 contacts, défilement souris/clavier, persistance dans
 * /Users/<user>/contacts.txt. Le journal d'appels est partagé avec Téléphone.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "contacts.h"
#include "win11.h"
#include "gfx.h"
#include "serial.h"
#include "state.h"
#include "vfs.h"
#include "rtc.h"
#include "settings.h"
#include "string.h"

#define CONTACT_MAX 64
#define CONTACT_FIELDS 5
#define CALL_MAX    32

struct contact_rec {
    char name[32];
    char phone[24];
    char email[48];
    char role[24];
    char photo[64];
};
struct call_rec {
    char name[32];
    char number[24];
    char when[8];
    int duration;
    int outgoing;
};

static struct contact_rec contacts[CONTACT_MAX];
static int contact_n;
static int contacts_loaded;

static struct call_rec calls[CALL_MAX];
static int call_n;
static int calls_loaded;

static int active;
static int selected;

static void txt(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }
static void bold(int x, int y, const char *s, uint32_t c) { gfx_text_ui_bold(x, y, s, c); }

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void sdec(char *out, int *o, int v, int width)
{
    char tmp[12];
    int n = 0;
    if (v < 0) v = 0;
    if (v == 0) tmp[n++] = '0';
    while (v > 0 && n < 11) { tmp[n++] = (char)('0' + v % 10); v /= 10; }
    while (n < width && n < 11) tmp[n++] = '0';
    while (n > 0) out[(*o)++] = tmp[--n];
}

void contacts_user_path(char *out, int cap, const char *leaf)
{
    const char *u = settings_display_name();
    if (!u || !u[0]) u = "user";
    char clean[32];
    int cn = 0;
    for (int i = 0; u[i] && cn < 31; i++) {
        char c = u[i];
        if (c == '/' || c == '\\' || c == ':') continue;
        clean[cn++] = c;
    }
    if (cn == 0) { clean[0] = 'u'; clean[1] = 's'; clean[2] = 'e'; clean[3] = 'r'; cn = 4; }
    clean[cn] = '\0';
    int o = 0;
    const char *pre = "/Users";
    for (int i = 0; pre[i] && o < cap - 1; i++) out[o++] = pre[i];
    vfs_mkdir("/Users");
    if (o < cap - 1) out[o++] = '/';
    for (int i = 0; clean[i] && o < cap - 1; i++) out[o++] = clean[i];
    char dir[64];
    int d = 0;
    for (int i = 0; i < o && d < 63; i++) dir[d++] = out[i];
    dir[d] = '\0';
    vfs_mkdir(dir);
    if (leaf && leaf[0]) {
        if (o < cap - 1) out[o++] = '/';
        for (int i = 0; leaf[i] && o < cap - 1; i++) out[o++] = leaf[i];
    }
    out[o] = '\0';
}

static void contacts_seed(void)
{
    static const struct contact_rec defs[5] = {
        { "Amina Diallo",  "+33 6 12 34 56 78", "amina.diallo@exemple.fr",  "Famille", "" },
        { "Camille Martin", "+33 6 24 55 10 09", "camille.martin@exemple.fr", "Travail", "" },
        { "Hugo Bernard",  "+33 7 08 77 62 41", "hugo.bernard@exemple.fr",   "Ami", "" },
        { "Lea Moreau",    "+33 6 45 90 33 17", "lea.moreau@exemple.fr",     "Travail", "" },
        { "Sam Petit",     "+33 7 61 22 84 05", "sam.petit@exemple.fr",      "Famille", "" },
    };
    contact_n = 5;
    for (int i = 0; i < contact_n; i++) contacts[i] = defs[i];
}

static void contacts_save(void)
{
    static char buf[16384];
    int o = 0;
    for (int i = 0; i < contact_n; i++) {
        const char *parts[CONTACT_FIELDS] = { contacts[i].name, contacts[i].phone,
                                              contacts[i].email, contacts[i].role,
                                              contacts[i].photo };
        int last = 3;
        if (contacts[i].photo[0]) last = 4;   /* old 4-field lines stay readable */
        for (int p = 0; p <= last; p++) {
            if (p && o < 16300) buf[o++] = '|';
            for (int k = 0; parts[p][k] && o < 16300; k++) buf[o++] = parts[p][k];
        }
        if (o < 16300) buf[o++] = '\n';
    }
    buf[o] = '\0';
    char path[96];
    contacts_user_path(path, (int)sizeof path, "contacts.txt");
    if (state_save(path, buf, o) == 0) {
        serial_write("contacts: saved ");
        serial_write_dec((uint64_t)contact_n);
        serial_write(" contacts in ");
        serial_write(path);
        serial_write("\n");
    } else {
        serial_write("contacts: save failed\n");
    }
}

void contacts_store_load(void)
{
    if (contacts_loaded) return;
    contacts_loaded = 1;
    contact_n = 0;
    char path[96];
    contacts_user_path(path, (int)sizeof path, "contacts.txt");
    static char buf[16384];
    int n = state_load(path, buf, (int)sizeof buf);
    if (n > 0) {
        int i = 0;
        while (i < n && contact_n < CONTACT_MAX) {
            struct contact_rec r;
            memset(&r, 0, sizeof r);
            int f = 0, o = 0;
            char *fields[CONTACT_FIELDS] = { r.name, r.phone, r.email, r.role, r.photo };
            int caps[CONTACT_FIELDS] = { 32, 24, 48, 24, 64 };
            while (i <= n && f < CONTACT_FIELDS) {
                char c = i < n ? buf[i] : '\n';
                if (c == '\n' || c == '|') {
                    fields[f][o < caps[f] - 1 ? o : caps[f] - 1] = '\0';
                    o = 0;
                    f++;
                    if (c == '\n') { i++; break; }
                    if (f >= CONTACT_FIELDS) {
                        while (i < n && buf[i] != '\n') i++;
                        if (i < n) i++;
                        break;
                    }
                } else if (f < CONTACT_FIELDS) {
                    if (o < caps[f] - 1) fields[f][o++] = c;
                }
                i++;
            }
            if (f >= 4 && r.name[0]) contacts[contact_n++] = r;
        }
    }
    if (contact_n <= 0) {
        contacts_seed();
        contacts_save();
        serial_write("contacts: seeded defaults in ");
        serial_write(path);
        serial_write("\n");
    } else {
        serial_write("contacts: loaded ");
        serial_write_dec((uint64_t)contact_n);
        serial_write(" contacts from ");
        serial_write(path);
        serial_write("\n");
    }
}

int contacts_store_count(void) { contacts_store_load(); return contact_n; }
const char *contacts_store_name(int i) { contacts_store_load(); return (i >= 0 && i < contact_n) ? contacts[i].name : ""; }
const char *contacts_store_phone(int i) { contacts_store_load(); return (i >= 0 && i < contact_n) ? contacts[i].phone : ""; }
const char *contacts_store_email(int i) { contacts_store_load(); return (i >= 0 && i < contact_n) ? contacts[i].email : ""; }
const char *contacts_store_role(int i) { contacts_store_load(); return (i >= 0 && i < contact_n) ? contacts[i].role : ""; }
const char *contacts_store_photo(int i) { contacts_store_load(); return (i >= 0 && i < contact_n) ? contacts[i].photo : ""; }

static void calls_save(void)
{
    char buf[3072];
    int o = 0;
    for (int i = 0; i < call_n; i++) {
        const char *parts[3] = { calls[i].name, calls[i].number, calls[i].when };
        for (int p = 0; p < 3; p++) {
            for (int k = 0; parts[p][k] && o < 3050; k++) buf[o++] = parts[p][k];
            if (o < 3050) buf[o++] = '|';
        }
        sdec(buf, &o, calls[i].duration, 1);
        if (o < 3050) buf[o++] = '|';
        sdec(buf, &o, calls[i].outgoing, 1);
        if (o < 3050) buf[o++] = '\n';
    }
    buf[o] = '\0';
    char path[96];
    contacts_user_path(path, (int)sizeof path, "calls.txt");
    if (state_save(path, buf, o) == 0) {
        serial_write("calllog: saved ");
        serial_write_dec((uint64_t)call_n);
        serial_write(" calls in ");
        serial_write(path);
        serial_write("\n");
    } else {
        serial_write("calllog: save failed\n");
    }
}

void calls_store_load(void)
{
    if (calls_loaded) return;
    calls_loaded = 1;
    call_n = 0;
    char path[96];
    contacts_user_path(path, (int)sizeof path, "calls.txt");
    char buf[3072];
    int n = state_load(path, buf, (int)sizeof buf);
    if (n > 0) {
        int i = 0;
        while (i < n && call_n < CALL_MAX) {
            struct call_rec r;
            int f = 0, o = 0;
            char *fields[5] = { r.name, r.number, r.when, NULL, NULL };
            int caps[3] = { 32, 24, 8 };
            int nums[2] = { 0, 0 };
            r.duration = 0;
            r.outgoing = 0;
            while (i <= n) {
                char c = i < n ? buf[i] : '\n';
                if (c == '\n' || c == '|') {
                    if (f < 3) fields[f][o < caps[f] - 1 ? o : caps[f] - 1] = '\0';
                    else if (f == 3) nums[0] = o;
                    else if (f == 4) nums[1] = o;
                    o = 0;
                    f++;
                    if (c == '\n') { i++; break; }
                } else if (f < 3) {
                    if (o < caps[f] - 1) fields[f][o++] = c;
                } else {
                    if (c >= '0' && c <= '9') {
                        if (f == 3) nums[0] = nums[0] * 10 + (c - '0');
                        else if (f == 4) nums[1] = nums[1] * 10 + (c - '0');
                    }
                }
                i++;
            }
            r.duration = nums[0];
            r.outgoing = nums[1];
            if (f >= 5 && r.name[0]) calls[call_n++] = r;
        }
    }
    serial_write("calllog: loaded ");
    serial_write_dec((uint64_t)call_n);
    serial_write(" calls from ");
    serial_write(path);
    serial_write("\n");
}

void calls_store_add(const char *name, const char *number, int duration, int outgoing)
{
    calls_store_load();
    if (call_n >= CALL_MAX) {
        for (int i = 1; i < call_n; i++) calls[i - 1] = calls[i];
        call_n = CALL_MAX - 1;
    }
    struct call_rec *r = &calls[call_n++];
    scopy(r->name, (int)sizeof r->name, name);
    scopy(r->number, (int)sizeof r->number, number);
    int hh = 0, mm = 0, ss = 0;
    rtc_now(&hh, &mm, &ss);
    if (hh < 0 || hh > 23) hh = 0;
    if (mm < 0 || mm > 59) mm = 0;
    r->when[0] = (char)('0' + hh / 10);
    r->when[1] = (char)('0' + hh % 10);
    r->when[2] = ':';
    r->when[3] = (char)('0' + mm / 10);
    r->when[4] = (char)('0' + mm % 10);
    r->when[5] = '\0';
    r->duration = duration < 0 ? 0 : duration;
    r->outgoing = outgoing ? 1 : 0;
    calls_save();
    serial_write("calllog: added ");
    serial_write(r->name);
    serial_write(" duration=");
    serial_write_dec((uint64_t)r->duration);
    serial_write("s outgoing=");
    serial_write_dec((uint64_t)r->outgoing);
    serial_write(" calls=");
    serial_write_dec((uint64_t)call_n);
    serial_write("\n");
}

int calls_store_count(void) { calls_store_load(); return call_n; }
const char *calls_store_name(int i) { calls_store_load(); return (i >= 0 && i < call_n) ? calls[i].name : ""; }
const char *calls_store_number(int i) { calls_store_load(); return (i >= 0 && i < call_n) ? calls[i].number : ""; }
const char *calls_store_when(int i) { calls_store_load(); return (i >= 0 && i < call_n) ? calls[i].when : ""; }
int calls_store_duration(int i) { calls_store_load(); return (i >= 0 && i < call_n) ? calls[i].duration : 0; }
int calls_store_outgoing(int i) { calls_store_load(); return (i >= 0 && i < call_n) ? calls[i].outgoing : 0; }

/* --- photo BMP reelle (24/32 bits non compressee) ----------------------- */
static uint8_t photo_file[131072];
static uint32_t photo_thumb[72 * 72];
static char photo_cached_path[80];
static int photo_cached_ok;

static int bmp_u16(const uint8_t *p) { return (int)p[0] | ((int)p[1] << 8); }
static int bmp_u32(const uint8_t *p)
{
    return (int)p[0] | ((int)p[1] << 8) | ((int)p[2] << 16) | ((int)p[3] << 24);
}

/* Load a BMP path once into a 72x72 thumbnail. Returns 1 when the image is a
 * readable uncompressed 24/32-bit BMP; false otherwise (caller draws initials). */
static int photo_load_thumb(const char *path)
{
    if (!path || !path[0]) return 0;
    if (photo_cached_ok && strcmp(photo_cached_path, path) == 0) return 1;
    photo_cached_ok = 0;
    int64_t fd = vfs_open(path);
    if (fd < 0) return 0;
    int n = 0;
    for (;;) {
        if (n >= (int)sizeof photo_file) break;
        int64_t r = vfs_read((int)fd, photo_file + n, (uint64_t)((int)sizeof photo_file - n));
        if (r <= 0) break;
        n += (int)r;
    }
    vfs_close((int)fd);
    if (n < 54 || photo_file[0] != 'B' || photo_file[1] != 'M') return 0;
    int off = bmp_u32(photo_file + 10);
    int w = bmp_u32(photo_file + 18);
    int h = bmp_u32(photo_file + 22);
    int bpp = bmp_u16(photo_file + 28);
    int comp = bmp_u32(photo_file + 30);
    int topdown = 0;
    if (h < 0) { h = -h; topdown = 1; }
    if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || (bpp != 24 && bpp != 32) || comp != 0)
        return 0;
    int stride = ((w * bpp + 31) / 32) * 4;
    if (off + stride * h > n) return 0;
    for (int oy = 0; oy < 72; oy++) {
        int sy = (int)((long)oy * h / 72);
        int row = topdown ? sy : (h - 1 - sy);
        const uint8_t *rp = photo_file + off + row * stride;
        for (int ox = 0; ox < 72; ox++) {
            int sx = (int)((long)ox * w / 72);
            const uint8_t *q = rp + sx * (bpp / 8);
            photo_thumb[oy * 72 + ox] = ((uint32_t)q[2] << 16) | ((uint32_t)q[1] << 8) | q[0];
        }
    }
    scopy(photo_cached_path, (int)sizeof photo_cached_path, path);
    photo_cached_ok = 1;
    serial_write("contacts: photo loaded path=");
    serial_write(path);
    serial_write(" size=");
    serial_write_dec((uint64_t)w);
    serial_write("x");
    serial_write_dec((uint64_t)h);
    serial_write("\n");
    return 1;
}

/* Dessine les initiales d'un contact dans une pastille. */
static void draw_avatar(int x, int y, int size, const char *name, uint32_t bg, uint32_t ink)
{
    gfx_round_rect(x, y, size, size, size / 2, bg);
    char in[3];
    int n = 0;
    for (int i = 0; name[i] && n < 2; i++) {
        if (name[i] == ' ') continue;
        if (name[i] >= 'a' && name[i] <= 'z' && n == 0) in[n++] = (char)(name[i] - 'a' + 'A');
        else if (name[i] != ' ') {
            if (i > 0 && name[i - 1] != ' ') continue;
            in[n++] = name[i];
        }
    }
    in[n] = '\0';
    int tw = gfx_text_ui_bold_width(in);
    gfx_text_ui_bold(x + (size - tw) / 2, y + (size - 14) / 2, in, ink);
}

static void draw_contact_avatar(int x, int y, int size, int idx, int is_sel)
{
    const struct contact_rec *c = &contacts[idx];
    if (c->photo[0] && size == 72 && photo_load_thumb(c->photo)) {
        gfx_round_rect(x - 1, y - 1, size + 2, size + 2, size / 2, is_sel ? w11_accent() : w11_border());
        gfx_blit_surface(photo_thumb, x, y, 72, 72, 72);
        return;
    }
    draw_avatar(x, y, size, c->name, is_sel ? w11_accent() : w11_card(),
                is_sel ? w11_white() : w11_accent());
}

/* --- recherche, formulaire creation/edition et defilement --- */
static char search_q[32];
static int search_len;
static int search_focus;
static int form_mode;          /* 0 ferme, 1 nouveau, 2 edition */
static int form_idx = -1;
static int form_field;
static char form_buf[CONTACT_FIELDS][64];
static int form_len[CONTACT_FIELDS];
static const int form_caps[CONTACT_FIELDS] = { 31, 23, 47, 23, 63 };
static const char *const form_labels[CONTACT_FIELDS] = {
    "Nom", "Téléphone", "E-mail", "Groupe", "Photo (chemin BMP)"
};
static int list_scroll;
static int key_seq, key_num;

static char lower_ch(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

static int ci_contains(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    if (!hay) return 0;
    for (int i = 0; hay[i]; i++) {
        int k = 0;
        while (needle[k] && hay[i + k] && lower_ch(hay[i + k]) == lower_ch(needle[k])) k++;
        if (!needle[k]) return 1;
    }
    return 0;
}

static int contact_matches(int i)
{
    if (i < 0 || i >= contact_n) return 0;
    const struct contact_rec *c = &contacts[i];
    if (!search_q[0]) return 1;
    return ci_contains(c->name, search_q) || ci_contains(c->phone, search_q) ||
           ci_contains(c->email, search_q) || ci_contains(c->role, search_q);
}

static int visible_count(void)
{
    int n = 0;
    for (int i = 0; i < contact_n; i++) if (contact_matches(i)) n++;
    return n;
}

static int visible_at(int k)
{
    int n = 0;
    for (int i = 0; i < contact_n; i++) {
        if (!contact_matches(i)) continue;
        if (n == k) return i;
        n++;
    }
    return -1;
}

static int visible_rank(int idx)
{
    int n = 0;
    for (int i = 0; i < contact_n; i++) {
        if (!contact_matches(i)) continue;
        if (i == idx) return n;
        n++;
    }
    return -1;
}

static void contacts_log_fiche(int i)
{
    if (i < 0 || i >= contact_n) return;
    serial_write("contacts: fiche ");
    serial_write(contacts[i].name);
    serial_write(" phone=");
    serial_write(contacts[i].phone);
    serial_write(" email=");
    serial_write(contacts[i].email);
    serial_write(" photo=");
    serial_write(contacts[i].photo[0] ? contacts[i].photo : "(aucune)");
    serial_write("\n");
}

static void contacts_log_search(void)
{
    serial_write("contacts: search q=");
    serial_write(search_q[0] ? search_q : "(vide)");
    serial_write(" results=");
    serial_write_dec((uint64_t)visible_count());
    serial_write("\n");
}

/* shared list geometry */
static int row_h(void) { return 56; }
static int row_y(int y, int row) { return y + 88 + row * row_h(); }
static int search_y(int y) { return y + 46; }
static int rows_visible(int y, int h)
{
    int n = (y + h - 8 - row_y(y, 0)) / row_h();
    if (n < 1) n = 1;
    return n;
}
static void scroll_clamp(int y, int h)
{
    int rv = rows_visible(y, h);
    int maxs = visible_count() - rv;
    if (maxs < 0) maxs = 0;
    if (list_scroll > maxs) list_scroll = maxs;
    if (list_scroll < 0) list_scroll = 0;
}
static void scroll_to_selected(int y, int h)
{
    int rk = visible_rank(selected);
    if (rk < 0) return;
    int rv = rows_visible(y, h);
    if (rk < list_scroll) list_scroll = rk;
    if (rk >= list_scroll + rv) list_scroll = rk - rv + 1;
    scroll_clamp(y, h);
}

static void log_scroll(void)
{
    serial_write("contacts: scroll offset=");
    serial_write_dec((uint64_t)list_scroll);
    serial_write(" selected=");
    serial_write_dec((uint64_t)selected);
    serial_write("\n");
}

static void form_reset(void)
{
    for (int i = 0; i < CONTACT_FIELDS; i++) { form_len[i] = 0; form_buf[i][0] = '\0'; }
    form_field = 0;
    search_focus = 0;
}

static void form_open_new(void)
{
    form_mode = 1;
    form_idx = -1;
    form_reset();
    serial_write("contacts: new focus field=nom\n");
}

static void form_open_edit(int i)
{
    if (i < 0 || i >= contact_n) return;
    form_mode = 2;
    form_idx = i;
    form_reset();
    const char *parts[CONTACT_FIELDS] = { contacts[i].name, contacts[i].phone,
                                          contacts[i].email, contacts[i].role,
                                          contacts[i].photo };
    for (int f = 0; f < CONTACT_FIELDS; f++) {
        scopy(form_buf[f], (int)sizeof form_buf[f], parts[f]);
        form_len[f] = (int)strlen(form_buf[f]);
    }
    serial_write("contacts: edit ");
    serial_write(contacts[i].name);
    serial_write(" focus field=nom\n");
}

/* h is needed to clamp the page; kept static so key and wheel share it. */
static int view_h = 480;

static void form_save(void)
{
    form_buf[0][form_len[0]] = '\0';
    if (form_len[0] <= 0) {
        serial_write("contacts: new refused empty name\n");
        form_field = 0;
        return;
    }
    if (form_mode == 1) {
        if (contact_n >= CONTACT_MAX) {
            serial_write("contacts: new refused list full\n");
            form_mode = 0;
            return;
        }
        struct contact_rec *c = &contacts[contact_n];
        memset(c, 0, sizeof *c);
        scopy(c->name, (int)sizeof c->name, form_buf[0]);
        scopy(c->phone, (int)sizeof c->phone, form_buf[1]);
        scopy(c->email, (int)sizeof c->email, form_buf[2]);
        scopy(c->role, (int)sizeof c->role, form_buf[3][0] ? form_buf[3] : "Autre");
        scopy(c->photo, (int)sizeof c->photo, form_buf[4]);
        contact_n++;
        selected = contact_n - 1;
        form_mode = 0;
        search_q[0] = '\0';
        search_len = 0;
        contacts_save();
        serial_write("contacts: new saved ");
        serial_write(c->name);
        serial_write(" total=");
        serial_write_dec((uint64_t)contact_n);
        serial_write("\n");
        list_scroll = 0;
        scroll_to_selected(0, view_h);
        contacts_log_fiche(selected);
        return;
    }
    if (form_mode == 2 && form_idx >= 0 && form_idx < contact_n) {
        struct contact_rec *c = &contacts[form_idx];
        scopy(c->name, (int)sizeof c->name, form_buf[0]);
        scopy(c->phone, (int)sizeof c->phone, form_buf[1]);
        scopy(c->email, (int)sizeof c->email, form_buf[2]);
        scopy(c->role, (int)sizeof c->role, form_buf[3][0] ? form_buf[3] : "Autre");
        scopy(c->photo, (int)sizeof c->photo, form_buf[4]);
        selected = form_idx;
        form_mode = 0;
        contacts_save();
        serial_write("contacts: edited ");
        serial_write(c->name);
        serial_write(" phone=");
        serial_write(c->phone);
        serial_write(" email=");
        serial_write(c->email);
        serial_write(" photo=");
        serial_write(c->photo[0] ? c->photo : "(aucune)");
        serial_write(" total=");
        serial_write_dec((uint64_t)contact_n);
        serial_write("\n");
        contacts_log_fiche(selected);
        return;
    }
    form_mode = 0;
}

static void contact_delete(int i)
{
    if (i < 0 || i >= contact_n) return;
    char nm[32];
    scopy(nm, (int)sizeof nm, contacts[i].name);
    for (int k = i; k + 1 < contact_n; k++) contacts[k] = contacts[k + 1];
    contact_n--;
    if (contact_n < 0) contact_n = 0;
    if (selected >= contact_n) selected = contact_n - 1;
    if (selected < 0) selected = 0;
    form_mode = 0;
    contacts_save();
    serial_write("contacts: deleted ");
    serial_write(nm);
    serial_write(" remaining=");
    serial_write_dec((uint64_t)contact_n);
    serial_write("\n");
    if (contact_n > 0) contacts_log_fiche(selected);
}

void contactswin_open(void)
{
    active = 1;
    form_mode = 0;
    search_focus = 0;
    key_seq = 0;
    contacts_store_load();
    if (selected < 0 || selected >= contact_n) selected = 0;
    list_scroll = 0;
    serial_write("contacts: opened\n");
    contacts_log_fiche(selected);
}

int contactswin_active(void) { return active; }

void contactswin_close(void)
{
    if (!active) return;
    active = 0;
    form_mode = 0;
    search_focus = 0;
    serial_write("contacts: closed\n");
}

static int add_btn_y(int dy, int dh) { return dy + dh - 50; }

void contactswin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    view_h = h;
    gfx_fill(x, y, w, h, w11_bg());
    int sw = 246;
    gfx_fill(x, y, sw, h, w11_side());
    gfx_fill(x + sw, y, 1, h, w11_border());
    bold(x + 18, y + 16, "Contacts", w11_ink());
    char cnt[24];
    int o = 0;
    sdec(cnt, &o, contact_n, 1);
    const char *lbl = " contacts";
    for (int i = 0; lbl[i]; i++) cnt[o++] = lbl[i];
    cnt[o] = '\0';
    txt(x + 18 + gfx_text_ui_bold_width("Contacts") + 12, y + 17, cnt, w11_muted());

    /* Champ de recherche */
    int sy = search_y(y), sx = x + 14, sww = sw - 28;
    w11_box(sx, sy, sww, 30, 6, w11_card(), search_focus ? w11_accent() : w11_border());
    if (search_q[0]) txt(sx + 10, sy + 8, search_q, w11_ink());
    else txt(sx + 10, sy + 8, "Rechercher (F)", w11_muted());
    if (search_focus) {
        int cxp = sx + 10 + gfx_text_ui_width(search_q);
        gfx_fill(cxp + 1, sy + 7, 1, 16, w11_ink());
    }

    /* Liste filtree, defilement et barre de defilement */
    int rv = rows_visible(y, h);
    scroll_clamp(y, h);
    int vc = visible_count();
    for (int row = 0; row < rv; row++) {
        int rk = list_scroll + row;
        if (rk >= vc) break;
        int i = visible_at(rk);
        if (i < 0) break;
        int ry = row_y(y, row);
        if (i == selected)
            w11_box(x + 8, ry, sw - 22, row_h() - 4, 6, w11_accent_soft(), w11_border());
        const struct contact_rec *c = &contacts[i];
        if (c->photo[0] && photo_load_thumb(c->photo)) {
            gfx_round_rect(x + 18, ry + 8, 36, 36, 18, i == selected ? w11_accent() : w11_border());
            gfx_blit_surface_scaled(photo_thumb, 72, 72, x + 18, ry + 8, 36, 36);
        } else {
            draw_avatar(x + 18, ry + 8, 36, c->name,
                        i == selected ? w11_accent() : w11_card(),
                        i == selected ? w11_white() : w11_accent());
        }
        gfx_text_ui_ellipsis(x + 64, ry + 10, c->name, sw - 90, w11_ink());
        txt(x + 64, ry + 28, c->role, w11_muted());
    }
    if (vc == 0)
        txt(x + 18, row_y(y, 0) + 12, search_q[0] ? "Aucun résultat" : "Aucun contact", w11_muted());
    if (vc > rv) {
        int track_x = x + sw - 12, track_y = row_y(y, 0), track_h = rv * row_h() - 8;
        gfx_round_rect(track_x, track_y, 4, track_h, 2, w11_layer());
        int thumb_h = track_h * rv / vc;
        if (thumb_h < 20) thumb_h = 20;
        int maxs = vc - rv;
        int thumb_y = track_y + (track_h - thumb_h) * list_scroll / (maxs > 0 ? maxs : 1);
        gfx_round_rect(track_x, thumb_y, 4, thumb_h, 2, w11_muted());
    }

    /* Panneau droit : fiche, edition ou nouveau contact */
    int dx = x + sw + 24, dy = y + 20, dw = w - sw - 48, dh = h - 40;
    w11_panel(dx, dy, dw, dh, 10);
    if (form_mode) {
        gfx_text_ui_big(dx + 24, dy + 20, form_mode == 2 ? "Modifier le contact" : "Nouveau contact", w11_ink());
        for (int i = 0; i < CONTACT_FIELDS; i++) {
            int fy = dy + 54 + i * 58;
            txt(dx + 26, fy, form_labels[i], w11_muted());
            w11_box(dx + 24, fy + 16, dw - 48, 32, 6, w11_card(),
                    (i == form_field) ? w11_accent() : w11_border());
            txt(dx + 34, fy + 24, form_buf[i], w11_ink());
            if (i == form_field) {
                int cxp = dx + 34 + gfx_text_ui_width(form_buf[i]);
                gfx_fill(cxp + 1, fy + 23, 1, 17, w11_ink());
            }
        }
        int by = add_btn_y(dy, dh);
        w11_button(dx + 24, by, 148, 36, form_mode == 2 ? "Enregistrer" : "Enregistrer", 0, 1, 1);
        w11_button(dx + 184, by, 100, 36, "Annuler", 0, 0, 0);
        txt(dx + 296, by + 11, "Tab : champ suivant  Entrée : enregistrer", w11_muted());
    } else {
        if (selected >= 0 && selected < contact_n) {
            const struct contact_rec *c = &contacts[selected];
            draw_contact_avatar(dx + 24, dy + 22, 72, selected, 0);
            gfx_text_ui_big(dx + 112, dy + 30, c->name, w11_ink());
            txt(dx + 112, dy + 60, c->role, w11_muted());
            if (c->photo[0]) {
                gfx_text_ui_ellipsis(dx + 112, dy + 76, c->photo, dw - 136, w11_muted());
            }
            w11_separator(dx + 24, dy + 112, dw - 48);
            const char *labels[5] = { "Téléphone", "E-mail", "Groupe", "Photo", "" };
            const char *vals[5] = { c->phone, c->email, c->role,
                                    c->photo[0] ? c->photo : "Initiales", "" };
            for (int i = 0; i < 4; i++) {
                int ry = dy + 128 + i * 52;
                txt(dx + 28, ry, labels[i], w11_muted());
                gfx_text_ui_bold(dx + 28, ry + 17, vals[i], w11_ink());
                if (i < 3) w11_separator(dx + 24, ry + 42, dw - 48);
            }
            int bx = dx + 24, by = add_btn_y(dy, dh);
            w11_button(bx, by, 132, 36, "Appeler", 0, 1, 1);
            w11_button(dx + 174, by, 152, 36, "Modifier", 0, 0, 0);
            w11_button(dx + 336, by, 110, 36, "Supprimer", 0, 0, 0);
            txt(bx, by - 20, "E : modifier   X : supprimer   C : appeler   N : nouveau   F : rechercher", w11_muted());
        } else {
            txt(dx + 24, dy + 28, "Aucun contact", w11_muted());
            int by = add_btn_y(dy, dh);
            w11_button(dx + 24, by, 160, 36, "Nouveau contact", 0, 1, 1);
        }
    }
    txt(x + sw + 24, y + h - 20,
        form_mode ? "Tapez les champs, Tab/Entrée pour avancer, Échap pour annuler"
                  : "Clic : sélectionner   Molette / PgPréc-PgSuiv : défiler   E : modifier   X : supprimer",
        w11_muted());
}

static void contacts_call(int i)
{
    if (i < 0 || i >= contact_n) return;
    contacts_store_load();
    calls_store_load();
    serial_write("contacts: call ");
    serial_write(contacts[i].name);
    serial_write(" ");
    serial_write(contacts[i].phone);
    serial_write("\n");
    calls_store_add(contacts[i].name, contacts[i].phone, 0, 1);
    serial_write("contacts: journal ");
    serial_write_dec((uint64_t)calls_store_count());
    serial_write(" calls\n");
}

static void contacts_search_commit(void)
{
    search_q[search_len] = '\0';
    contacts_log_search();
    search_focus = 0;
    list_scroll = 0;
    int first = visible_at(0);
    if (first >= 0) {
        selected = first;
        contacts_log_fiche(selected);
    }
}

void contactswin_wheel(int delta)
{
    if (!active || form_mode) return;
    if (delta == 0) return;
    list_scroll -= delta > 0 ? 1 : -1;
    scroll_clamp(0, view_h);
    log_scroll();
}

static void contact_nav(int code)
{
    int y = 0;
    scroll_clamp(y, view_h);
    int rv = rows_visible(y, view_h);
    int vc = visible_count();
    if (vc <= 0) return;
    int rk = visible_rank(selected);
    if (rk < 0) rk = 0;
    if (code == 0) rk--;                 /* up */
    else if (code == 1) rk++;            /* down */
    else if (code == 2) rk -= rv;        /* page up */
    else if (code == 3) rk += rv;        /* page down */
    else if (code == 4) rk = 0;          /* home */
    else if (code == 5) rk = vc - 1;     /* end */
    if (rk < 0) rk = 0;
    if (rk >= vc) rk = vc - 1;
    int ni = visible_at(rk);
    if (ni >= 0) {
        selected = ni;
        scroll_to_selected(y, view_h);
        log_scroll();
        serial_write("contacts: select ");
        serial_write(contacts[ni].name);
        serial_write("\n");
        contacts_log_fiche(ni);
    }
}

void contactswin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    view_h = h;
    contacts_store_load();
    int sw = 246;
    int sy = search_y(y), sx = x + 14, sww = sw - 28;
    if (mx >= sx && mx < sx + sww && my >= sy && my < sy + 30) {
        form_mode = 0;
        search_focus = 1;
        serial_write("contacts: search focus\n");
        return;
    }
    if (mx >= x && mx < x + sw) {
        search_focus = 0;
        if (form_mode) return;
        int rv = rows_visible(y, h);
        scroll_clamp(y, h);
        if (mx >= x + sw - 16 && mx < x + sw - 4) {
            if (my < y + h / 2 && list_scroll > 0) { list_scroll--; log_scroll(); }
            else if (my >= y + h / 2 && list_scroll < visible_count() - rv) { list_scroll++; log_scroll(); }
            return;
        }
        for (int row = 0; row < rv; row++) {
            int i = visible_at(list_scroll + row);
            if (i < 0) break;
            int ry = row_y(y, row);
            if (my >= ry && my < ry + row_h() - 4) {
                selected = i;
                serial_write("contacts: select ");
                serial_write(contacts[i].name);
                serial_write("\n");
                contacts_log_fiche(i);
                return;
            }
        }
        return;
    }
    search_focus = 0;
    int dx = x + sw + 24, dy = y + 20, dw = w - sw - 48, dh = h - 40;
    if (form_mode) {
        int by = add_btn_y(dy, dh);
        if (mx >= dx + 24 && mx < dx + 172 && my >= by && my < by + 36) {
            form_save();
            return;
        }
        if (mx >= dx + 184 && mx < dx + 284 && my >= by && my < by + 36) {
            form_mode = 0;
            serial_write("contacts: new cancel\n");
            return;
        }
        for (int i = 0; i < CONTACT_FIELDS; i++) {
            int fy = dy + 54 + i * 58 + 16;
            if (mx >= dx + 24 && mx < dx + dw - 24 && my >= fy && my < fy + 32) {
                form_field = i;
                serial_write("contacts: new focus field=");
                serial_write(form_labels[i]);
                serial_write("\n");
                return;
            }
        }
        return;
    }
    int by = add_btn_y(dy, dh);
    if (selected >= 0 && selected < contact_n) {
        if (mx >= dx + 24 && mx < dx + 156 && my >= by && my < by + 36) {
            contacts_call(selected);
            return;
        }
        if (mx >= dx + 174 && mx < dx + 326 && my >= by && my < by + 36) {
            form_open_edit(selected);
            return;
        }
        if (mx >= dx + 336 && mx < dx + 446 && my >= by && my < by + 36) {
            contact_delete(selected);
            return;
        }
    }
    if (mx >= dx + 24 && mx < dx + 184 && my >= by && my < by + 36) {
        form_open_new();
        return;
    }
}

void contactswin_key(int ch)
{
    if (!active) return;
    contacts_store_load();
    if (form_mode) {
        if (ch == 27) {
            form_mode = 0;
            serial_write("contacts: new cancel\n");
            return;
        }
        if (ch == '\t' || ch == '\n' || ch == '\r') {
            if (ch != '\t' && form_field >= 3) {
                form_save();
                return;
            }
            form_field = (form_field + 1) % CONTACT_FIELDS;
            serial_write("contacts: new focus field=");
            serial_write(form_labels[form_field]);
            serial_write("\n");
            return;
        }
        if (ch == 8 || ch == 127) {
            if (form_len[form_field] > 0) {
                form_len[form_field]--;
                form_buf[form_field][form_len[form_field]] = '\0';
            }
            return;
        }
        if (ch >= 32 && ch < 127 && form_len[form_field] < form_caps[form_field]) {
            form_buf[form_field][form_len[form_field]++] = (char)ch;
            form_buf[form_field][form_len[form_field]] = '\0';
        }
        return;
    }
    if (search_focus) {
        if (ch == 27 || ch == '\t') {
            search_focus = 0;
            if (ch == 27) {
                search_len = 0;
                search_q[0] = '\0';
                serial_write("contacts: search cleared\n");
            }
            return;
        }
        if (ch == '\n' || ch == '\r') {
            contacts_search_commit();
            return;
        }
        if (ch == 8 || ch == 127) {
            if (search_len > 0) {
                search_len--;
                search_q[search_len] = '\0';
            }
            contacts_log_search();
            return;
        }
        if (ch >= 32 && ch < 127 && search_len < (int)sizeof search_q - 1) {
            search_q[search_len++] = (char)ch;
            search_q[search_len] = '\0';
            contacts_log_search();
        }
        return;
    }
    /* CSI sequences for arrows, Home/End, PageUp/PageDown and Delete. */
    if (key_seq == 1) {
        if (ch == '[') { key_seq = 2; key_num = 0; return; }
        key_seq = 0;
    } else if (key_seq == 2) {
        if (ch >= '0' && ch <= '9') { key_seq = 3; key_num = ch - '0'; return; }
        key_seq = 0;
        if (ch == 'A') { contact_nav(0); return; }
        if (ch == 'B') { contact_nav(1); return; }
        if (ch == 'H') { contact_nav(4); return; }
        if (ch == 'F') { contact_nav(5); return; }
    } else if (key_seq == 3) {
        if (ch >= '0' && ch <= '9') { key_num = key_num * 10 + (ch - '0'); return; }
        key_seq = 0;
        if (ch == '~') {
            if (key_num == 1 || key_num == 7) { contact_nav(4); return; }
            if (key_num == 4 || key_num == 8) { contact_nav(5); return; }
            if (key_num == 5) { contact_nav(2); return; }
            if (key_num == 6) { contact_nav(3); return; }
            if (key_num == 3) { contact_delete(selected); return; }
        }
    }
    if (ch == 27) { key_seq = 1; return; }
    if (ch == 'f' || ch == 'F' || ch == '/') {
        search_focus = 1;
        serial_write("contacts: search focus\n");
        return;
    }
    if (ch == 'n' || ch == 'N') {
        form_open_new();
        return;
    }
    if (ch == 'e' || ch == 'E') {
        form_open_edit(selected);
        return;
    }
    if (ch == 'x' || ch == 'X') {
        contact_delete(selected);
        return;
    }
    if (ch == '+' || ch == ']') { contact_nav(3); return; }
    if (ch == '-' || ch == '[') { contact_nav(2); return; }
    int vc = visible_count();
    if (ch == '\t') {
        if (vc > 0) {
            int rk = visible_rank(selected);
            rk = (rk + 1) % vc;
            int ni = visible_at(rk);
            if (ni >= 0) {
                selected = ni;
                scroll_to_selected(0, view_h);
                serial_write("contacts: select ");
                serial_write(contacts[ni].name);
                serial_write("\n");
                contacts_log_fiche(ni);
            }
        }
    } else if (ch == 'c' || ch == 'C') {
        contacts_call(selected);
    } else if (ch >= '1' && ch <= '9') {
        int ni = visible_at(ch - '1');
        if (ni >= 0) {
            selected = ni;
            scroll_to_selected(0, view_h);
            serial_write("contacts: select ");
            serial_write(contacts[ni].name);
            serial_write("\n");
            contacts_log_fiche(ni);
        }
    }
}
