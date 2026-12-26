/* WindClone — Contacts.
 *
 * Liste Fluent avec avatars à initiales et fiche détaillée (téléphone,
 * e-mail, groupe). L'annuaire et le journal d'appels sont partagés avec
 * l'application Téléphone et persistés dans /Users/<user>.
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

#define CONTACT_MAX 12
#define CALL_MAX    32

struct contact_rec {
    char name[32];
    char phone[24];
    char email[48];
    char role[24];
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
        { "Amina Diallo",  "+33 6 12 34 56 78", "amina.diallo@exemple.fr",  "Famille" },
        { "Camille Martin", "+33 6 24 55 10 09", "camille.martin@exemple.fr", "Travail" },
        { "Hugo Bernard",  "+33 7 08 77 62 41", "hugo.bernard@exemple.fr",   "Ami" },
        { "Lea Moreau",    "+33 6 45 90 33 17", "lea.moreau@exemple.fr",     "Travail" },
        { "Sam Petit",     "+33 7 61 22 84 05", "sam.petit@exemple.fr",      "Famille" },
    };
    contact_n = 5;
    for (int i = 0; i < contact_n; i++) contacts[i] = defs[i];
}

static void contacts_save(void)
{
    char buf[2048];
    int o = 0;
    for (int i = 0; i < contact_n; i++) {
        const char *parts[4] = { contacts[i].name, contacts[i].phone,
                                 contacts[i].email, contacts[i].role };
        for (int p = 0; p < 4; p++) {
            if (p && o < 2030) buf[o++] = '|';
            for (int k = 0; parts[p][k] && o < 2030; k++) buf[o++] = parts[p][k];
        }
        if (o < 2030) buf[o++] = '\n';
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
    char buf[2048];
    int n = state_load(path, buf, (int)sizeof buf);
    if (n > 0) {
        int i = 0;
        while (i < n && contact_n < CONTACT_MAX) {
            struct contact_rec r;
            int f = 0, o = 0;
            char *fields[4] = { r.name, r.phone, r.email, r.role };
            int caps[4] = { 32, 24, 48, 24 };
            while (i <= n) {
                char c = i < n ? buf[i] : '\n';
                if (c == '\n' || c == '|') {
                    fields[f][o < caps[f] - 1 ? o : caps[f] - 1] = '\0';
                    o = 0;
                    f++;
                    if (c == '\n') { i++; break; }
                    if (f >= 4) break;
                } else if (f < 4) {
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

static void contacts_log_fiche(int i)
{
    if (i < 0 || i >= contact_n) return;
    serial_write("contacts: fiche ");
    serial_write(contacts[i].name);
    serial_write(" phone=");
    serial_write(contacts[i].phone);
    serial_write(" email=");
    serial_write(contacts[i].email);
    serial_write("\n");
}

void contactswin_open(void)
{
    active = 1;
    contacts_store_load();
    if (selected < 0 || selected >= contact_n) selected = 0;
    serial_write("contacts: opened\n");
    contacts_log_fiche(selected);
}

int contactswin_active(void) { return active; }

void contactswin_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("contacts: closed\n");
}

static int row_h(void) { return 56; }
static int row_y(int y, int i) { return y + 64 + i * row_h(); }

void contactswin_draw(int x, int y, int w, int h)
{
    if (!active) return;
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

    for (int i = 0; i < contact_n; i++) {
        int ry = row_y(y, i);
        if (ry + row_h() > y + h - 6) break;
        if (i == selected)
            w11_box(x + 8, ry, sw - 16, row_h() - 4, 6, w11_accent_soft(), w11_border());
        draw_avatar(x + 18, ry + 8, 36, contacts[i].name,
                    i == selected ? w11_accent() : w11_card(),
                    i == selected ? w11_white() : w11_accent());
        gfx_text_ui_bold(x + 64, ry + 10, contacts[i].name, w11_ink());
        txt(x + 64, ry + 28, contacts[i].role, w11_muted());
    }

    /* Fiche du contact sélectionné */
    int dx = x + sw + 24, dy = y + 20, dw = w - sw - 48, dh = h - 40;
    w11_panel(dx, dy, dw, dh, 10);
    if (selected >= 0 && selected < contact_n) {
        const struct contact_rec *c = &contacts[selected];
        draw_avatar(dx + 24, dy + 24, 72, c->name, w11_accent(), w11_white());
        gfx_text_ui_big(dx + 112, dy + 32, c->name, w11_ink());
        txt(dx + 112, dy + 62, c->role, w11_muted());
        w11_separator(dx + 24, dy + 116, dw - 48);
        const char *labels[3] = { "Téléphone", "E-mail", "Groupe" };
        const char *vals[3] = { c->phone, c->email, c->role };
        for (int i = 0; i < 3; i++) {
            int ry = dy + 136 + i * 62;
            txt(dx + 28, ry, labels[i], w11_muted());
            gfx_text_ui_bold(dx + 28, ry + 18, vals[i], w11_ink());
            if (i < 2) w11_separator(dx + 24, ry + 48, dw - 48);
        }
        int bx = dx + 24, by = dy + dh - 56;
        w11_button(bx, by, 148, 36, "Appeler", 0, 1, 1);
        txt(bx + 170, by + 11, "Ajoute l'appel au journal du Téléphone", w11_muted());
    } else {
        txt(dx + 24, dy + 28, "Aucun contact", w11_muted());
    }
    txt(x + sw + 24, y + h - 22, "Clic : sélectionner   C : appeler   Tab : contact suivant", w11_muted());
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

void contactswin_click(int mx, int my, int x, int y, int w, int h)
{
    if (!active) return;
    (void)w;
    contacts_store_load();
    int sw = 246;
    if (mx >= x && mx < x + sw) {
        for (int i = 0; i < contact_n; i++) {
            int ry = row_y(y, i);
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
    int dx = x + sw + 24, dy = y + 20, dh = h - 40;
    int bx = dx + 24, by = dy + dh - 56;
    if (mx >= bx && mx < bx + 148 && my >= by && my < by + 36) {
        contacts_call(selected);
        return;
    }
}

void contactswin_key(int ch)
{
    if (!active) return;
    contacts_store_load();
    if (ch == '\t' || ch == 'n' || ch == 'N') {
        if (contact_n > 0) {
            selected = (selected + 1) % contact_n;
            serial_write("contacts: select ");
            serial_write(contacts[selected].name);
            serial_write("\n");
            contacts_log_fiche(selected);
        }
    } else if (ch == 'c' || ch == 'C') {
        contacts_call(selected);
    } else if (ch >= '1' && ch <= '9') {
        int i = ch - '1';
        if (i < contact_n) {
            selected = i;
            serial_write("contacts: select ");
            serial_write(contacts[selected].name);
            serial_write("\n");
            contacts_log_fiche(selected);
        }
    }
}
