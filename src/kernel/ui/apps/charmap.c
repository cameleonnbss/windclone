/* charmap.c — Editeur de caracteres Windows 11.
 *
 * Grille de 256 glyphes U+0020..U+011F dessines avec le moteur de texte du
 * systeme (gfx_text_ui). Navigation au clavier avec les fleches, champ de
 * recherche par nom ou par code (hexadecimal U+0041, 0041, ou decimal 65),
 * selection a la souris, apercu agrandi, nom et code U+XXXX du caractere
 * selectionne. La copie ecrit les octets UTF-8 dans le presse-papiers du
 * bureau (wc_clip / wc_clip_len, le meme que Ctrl+C du Bloc-notes), alimente
 * l'historique Win+V, puis relit le presse-papiers pour verifier.
 */
#include <stdint.h>
#include <stddef.h>
#include "charmap.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "desktop.h"
#include "syscall.h"

#define CM_FIRST 0x20
#define CM_COUNT 256
#define CM_COLS  16
#define CM_CELL  28
#define CM_QUERY_MAX 40

static int cm_active;
static int cm_sel = 0x41 - CM_FIRST;
static char cm_query[CM_QUERY_MAX];
static int cm_qlen;
static int cm_sel_by_click;
static int cm_rows[CM_COUNT];
static int cm_nmatch;
static int cm_csi;

static const char *const cm_names[CM_COUNT] = {
    /* U+0020..U+007E : ASCII imprimable */
    "espace space", "point d'exclamation exclam", "guillemet double quot", "diese numero numbersign",
    "dollar dollar", "pourcent percent", "et commercial ampersand", "apostrophe quotesingle",
    "parenthese ouvrante lparen", "parenthese fermante rparen", "asterisque asterisk", "plus plus",
    "virgule comma", "moins hyphen", "point period", "barre oblique slash",
    "chiffre zero 0", "chiffre un 1", "chiffre deux 2", "chiffre trois 3", "chiffre quatre 4",
    "chiffre cinq 5", "chiffre six 6", "chiffre sept 7", "chiffre huit 8", "chiffre neuf 9",
    "deux points colon", "point-virgule semicolon", "plus petit less", "egal equal",
    "plus grand greater", "point d'interrogation question", "arobase at",
    "A majuscule", "B majuscule", "C majuscule", "D majuscule", "E majuscule", "F majuscule",
    "G majuscule", "H majuscule", "I majuscule", "J majuscule", "K majuscule", "L majuscule",
    "M majuscule", "N majuscule", "O majuscule", "P majuscule", "Q majuscule", "R majuscule",
    "S majuscule", "T majuscule", "U majuscule", "V majuscule", "W majuscule", "X majuscule",
    "Y majuscule", "Z majuscule",
    "crochet ouvrant bracketleft", "barre oblique inverse backslash", "crochet fermant bracketright",
    "circonflexe asciicircum", "souligne underscore", "accent grave grave",
    "a minuscule", "b minuscule", "c minuscule", "d minuscule", "e minuscule", "f minuscule",
    "g minuscule", "h minuscule", "i minuscule", "j minuscule", "k minuscule", "l minuscule",
    "m minuscule", "n minuscule", "o minuscule", "p minuscule", "q minuscule", "r minuscule",
    "s minuscule", "t minuscule", "u minuscule", "v minuscule", "w minuscule", "x minuscule",
    "y minuscule", "z minuscule",
    "accolade ouvrante braceleft", "barre verticale bar", "accolade fermante braceright",
    "tilde asciitilde",
    /* U+007F..U+009F : controles */
    "controle DEL", "controle C1 128", "controle C1 129", "controle C1 130", "controle C1 131",
    "controle C1 132", "controle C1 133", "controle C1 134", "controle C1 135", "controle C1 136",
    "controle C1 137", "controle C1 138", "controle C1 139", "controle C1 140", "controle C1 141",
    "controle C1 142", "controle C1 143", "controle C1 144", "controle C1 145", "controle C1 146",
    "controle C1 147", "controle C1 148", "controle C1 149", "controle C1 150", "controle C1 151",
    "controle C1 152", "controle C1 153", "controle C1 154", "controle C1 155", "controle C1 156",
    "controle C1 157", "controle C1 158", "controle C1 159",
    /* U+00A0..U+00FF : Latin-1 Supplement */
    "espace insecable nbsp", "point d'exclamation inverse iexcl", "centime cent",
    "livre sterling pound", "signe monetaire curren", "yen yen",
    "barre verticale cassee brvbar", "section sect", "trema diaeresis uml",
    "copyright copy", "ordre feminin ordf", "guillemet ouvrant laquo",
    "negation not", "trait d'union conditionnel shy", "marque deposee reg", "macron macr",
    "degre deg", "plus ou moins plusmn", "exposant deux sup2", "exposant trois sup3",
    "accent aigu acute", "micro micro", "paragraphe para", "point median middot",
    "cedille cedil", "exposant un sup1", "ordre masculin ordm", "guillemet fermant raquo",
    "quart frac14", "demi frac12", "trois quarts frac34", "point interrogation inverse iquest",
    "A majuscule accent grave Agrave", "A majuscule accent aigu Aacute",
    "A majuscule accent circonflexe Acirc", "A majuscule tilde Atilde",
    "A majuscule trema Auml", "A majuscule rond Aring", "AE majuscule AElig",
    "C cedille majuscule Ccedil", "E majuscule accent grave Egrave",
    "E majuscule accent aigu Eacute", "E majuscule accent circonflexe Ecirc",
    "E majuscule trema Euml", "I majuscule accent grave Igrave",
    "I majuscule accent aigu Iacute", "I majuscule accent circonflexe Icirc",
    "I majuscule trema Iuml", "ETH majuscule ETH", "N tilde majuscule Ntilde",
    "O majuscule accent grave Ograve", "O majuscule accent aigu Oacute",
    "O majuscule accent circonflexe Ocirc", "O majuscule tilde Otilde",
    "O majuscule trema Ouml", "multiplication times", "O barre majuscule Oslash",
    "U majuscule accent grave Ugrave", "U majuscule accent aigu Uacute",
    "U majuscule accent circonflexe Ucirc", "U majuscule trema Uuml",
    "Y accent aigu majuscule Yacute", "THORN majuscule THORN", "ss allemand szlig",
    "a minuscule accent grave agrave", "a minuscule accent aigu aacute",
    "a minuscule accent circonflexe acirc", "a minuscule tilde atilde",
    "a minuscule trema auml", "a minuscule rond aring", "ae minuscule aelig",
    "c cedille minuscule ccedil", "e minuscule accent grave egrave",
    "e minuscule accent aigu eacute", "e minuscule accent circonflexe ecirc",
    "e minuscule trema euml", "i minuscule accent grave igrave",
    "i minuscule accent aigu iacute", "i minuscule accent circonflexe icirc",
    "i minuscule trema iuml", "eth minuscule eth", "n tilde minuscule ntilde",
    "o minuscule accent grave ograve", "o minuscule accent aigu oacute",
    "o minuscule accent circonflexe ocirc", "o minuscule tilde otilde",
    "o minuscule trema ouml", "division divide", "o barre minuscule oslash",
    "u minuscule accent grave ugrave", "u minuscule accent aigu uacute",
    "u minuscule accent circonflexe ucirc", "u minuscule trema uuml",
    "y accent aigu minuscule yacute", "thorn minuscule thorn", "y trema yuml",
    /* U+0100..U+011F : Latin Extended-A */
    "A macron", "a macron", "A breve", "a breve", "A ogonek", "a ogonek",
    "C accent aigu", "c accent aigu", "C circonflexe", "c circonflexe",
    "C point", "c point", "C caron", "c caron", "D caron", "d caron",
    "D barre", "d barre", "E macron", "e macron", "E breve", "e breve",
    "E point", "e point", "E ogonek", "e ogonek", "G circonflexe", "g circonflexe",
    "G breve", "g breve", "G point", "g point"
};

static const uint32_t CM_BG    = 0x00F3F3F3;
static const uint32_t CM_BAR   = 0x00E8E8E8;
static const uint32_t CM_PANEL = 0x00FFFFFF;
static const uint32_t CM_EDGE  = 0x00C8CCD2;
static const uint32_t CM_INK   = 0x001A1A1A;
static const uint32_t CM_MUTED = 0x00666666;
static const uint32_t CM_ACC   = 0x000078D4;
static const uint32_t CM_SELBG = 0x00CCE4F7;

static char cm_lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

static int cm_contains(const char *hay, const char *needle, int ci)
{
    if (!needle[0]) return 1;
    int nl = (int)strlen(needle);
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (j < nl && hay[i + j] &&
               (ci ? cm_lc(hay[i + j]) == cm_lc(needle[j]) : hay[i + j] == needle[j])) j++;
        if (j == nl) return 1;
    }
    return 0;
}

static int cm_append_num(char *b, int n, int cap, uint64_t v)
{
    char r[16]; int ri = 0;
    if (v == 0) r[ri++] = '0';
    while (v > 0 && ri < 16) { r[ri++] = (char)('0' + (int)(v % 10)); v /= 10; }
    while (ri > 0 && n < cap - 1) b[n++] = r[--ri];
    b[n] = '\0';
    return n;
}

static void cm_code_hex(uint32_t code, char *out)
{
    const char *hex = "0123456789ABCDEF";
    out[0] = hex[(code >> 12) & 15];
    out[1] = hex[(code >> 8) & 15];
    out[2] = hex[(code >> 4) & 15];
    out[3] = hex[code & 15];
    out[4] = '\0';
}

static void cm_log_code(const char *prefix, uint32_t code)
{
    char h[8];
    serial_write(prefix);
    serial_write("U+");
    cm_code_hex(code, h);
    serial_write(h);
}

static void cm_log_selected(void)
{
    if (cm_sel < 0 || cm_sel >= CM_COUNT) return;
    cm_log_code("charmap: selected ", (uint32_t)(CM_FIRST + cm_sel));
    serial_write("\n");
}

static int cm_match(int idx, int ci)
{
    if (cm_qlen == 0) return 1;
    char q[CM_QUERY_MAX + 1];
    for (int i = 0; i < cm_qlen; i++) q[i] = cm_lc(cm_query[i]);
    q[cm_qlen] = '\0';
    if (cm_contains(cm_names[idx], q, ci ? 1 : 0)) return 1;
    uint32_t code = (uint32_t)(CM_FIRST + idx);
    char h[16]; int n = 0;
    const char *hex = "0123456789abcdef";
    h[n++] = 'u'; h[n++] = '+';
    h[n++] = hex[(code >> 12) & 15]; h[n++] = hex[(code >> 8) & 15];
    h[n++] = hex[(code >> 4) & 15]; h[n++] = hex[code & 15];
    h[n] = '\0';
    if (cm_contains(h, q, 1)) return 1;
    if (cm_contains(h + 2, q, 1)) return 1;
    h[0] = '\0'; n = 0;
    n = cm_append_num(h, n, (int)sizeof h, code);
    if (cm_contains(h, q, 1)) return 1;
    return 0;
}

static int cm_first_match(void)
{
    for (int i = 0; i < CM_COUNT; i++) if (cm_rows[i]) return i;
    return -1;
}

static void cm_log_query(void)
{
    serial_write("charmap: search '");
    serial_write(cm_query);
    serial_write("' matches=");
    serial_write_dec((uint64_t)cm_nmatch);
    serial_write(" sel=");
    if (cm_sel >= 0) cm_log_code("", (uint32_t)(CM_FIRST + cm_sel));
    else serial_write("none");
    serial_write("\n");
}

static void cm_recompute(int keep_sel)
{
    int prev = cm_sel;
    cm_nmatch = 0;
    /* Correspondance exacte (casse comprise) d'abord, puis insensible a la
     * casse a defaut : "eacute" designe U+00E9, "A" designe U+0041. */
    for (int pass = 0; pass < 2 && cm_nmatch == 0; pass++) {
        for (int i = 0; i < CM_COUNT; i++) {
            cm_rows[i] = cm_qlen == 0 ? 1 : cm_match(i, pass);
            if (cm_rows[i]) cm_nmatch++;
        }
    }
    if (!keep_sel || cm_sel < 0 || cm_sel >= CM_COUNT || !cm_rows[cm_sel])
        cm_sel = cm_first_match();
    if (cm_sel >= 0 && cm_sel != prev) cm_log_selected();
}

static int cm_utf8(uint32_t code, char *out)
{
    if (code < 0x80) { out[0] = (char)code; out[1] = '\0'; return 1; }
    if (code < 0x800) {
        out[0] = (char)(0xC0 | (code >> 6));
        out[1] = (char)(0x80 | (code & 0x3F));
        out[2] = '\0';
        return 2;
    }
    out[0] = (char)(0xE0 | (code >> 12));
    out[1] = (char)(0x80 | ((code >> 6) & 0x3F));
    out[2] = (char)(0x80 | (code & 0x3F));
    out[3] = '\0';
    return 3;
}

static void cm_copy(void)
{
    if (cm_sel < 0 || cm_sel >= CM_COUNT) {
        serial_write("charmap: copy none\n");
        return;
    }
    uint32_t code = (uint32_t)(CM_FIRST + cm_sel);
    char u[4];
    int n = cm_utf8(code, u);
    if (n > 2047) n = 2047;
    for (int i = 0; i < n; i++) wc_clip[i] = u[i];
    wc_clip[n] = '\0';
    wc_clip_len = n;
    desktop_clipboard_history_push(wc_clip, wc_clip_len);
    cm_log_code("charmap: copy char ", code);
    serial_write(" bytes=");
    serial_write_dec((uint64_t)n);
    serial_write("\n");
    char rb[64];
    int rn = clipboard_get_kernel(rb, (int)sizeof rb);
    serial_write("charmap: clipboard readback bytes=");
    serial_write_dec((uint64_t)rn);
    serial_write(" hex=");
    const char *hx = "0123456789ABCDEF";
    for (int i = 0; i < rn && i < 16; i++) {
        unsigned char c = (unsigned char)rb[i];
        char h[3]; h[0] = hx[(c >> 4) & 15]; h[1] = hx[c & 15]; h[2] = '\0';
        serial_write(h);
    }
    serial_write("\n");
}

static void cm_select(int idx, int from_click)
{
    if (idx < 0 || idx >= CM_COUNT) return;
    if (cm_rows[idx] == 0) return;
    cm_sel = idx;
    cm_sel_by_click = from_click;
    cm_log_selected();
}

static int cm_move(int step)
{
    int start = cm_sel;
    if (start < 0) start = 0;
    for (int k = 1; k <= CM_COUNT; k++) {
        int idx = start + step * k;
        if (idx < 0 || idx >= CM_COUNT) break;
        if (cm_rows[idx]) {
            cm_sel = idx;
            cm_sel_by_click = 0;
            cm_log_selected();
            return 1;
        }
    }
    return 0;
}

void charmap_open(void)
{
    cm_active = 1;
    cm_query[0] = '\0';
    cm_qlen = 0;
    cm_sel_by_click = 0;
    cm_csi = 0;
    cm_sel = 0x41 - CM_FIRST;
    cm_recompute(1);
    serial_write("charmap: opened glyphs=");
    serial_write_dec((uint64_t)CM_COUNT);
    serial_write(" range=U+0020-U+011F\n");
    cm_log_selected();
}

void charmap_close(void)
{
    if (!cm_active) return;
    cm_active = 0;
    serial_write("charmap: closed\n");
}

int charmap_active(void) { return cm_active; }

void charmap_key(int ch)
{
    if (!cm_active) return;
    if (cm_csi) {
        if (cm_csi == 1) { cm_csi = (ch == '[') ? 2 : 0; return; }
        if (cm_csi == 2) {
            if (ch == 'A') { cm_move(-CM_COLS); cm_csi = 0; return; }
            if (ch == 'B') { cm_move(CM_COLS); cm_csi = 0; return; }
            if (ch == 'C') { cm_move(1); cm_csi = 0; return; }
            if (ch == 'D') { cm_move(-1); cm_csi = 0; return; }
            if ((ch >= '0' && ch <= '9') || ch == ';') { cm_csi = 3; return; }
            cm_csi = 0;
            return;
        }
        if (cm_csi == 3) {
            if (ch == 'A') { cm_move(-CM_COLS); cm_csi = 0; }
            else if (ch == 'B') { cm_move(CM_COLS); cm_csi = 0; }
            else if (ch == 'C') { cm_move(1); cm_csi = 0; }
            else if (ch == 'D') { cm_move(-1); cm_csi = 0; }
            else if (!((ch >= '0' && ch <= '9') || ch == ';')) cm_csi = 0;
            return;
        }
        cm_csi = 0;
    }
    if (ch == 27) { cm_csi = 1; return; }
    if (ch == '\r' || ch == '\n') { cm_copy(); return; }
    if (ch == '\b' || ch == 127) {
        if (cm_qlen > 0) {
            cm_query[--cm_qlen] = '\0';
            cm_sel_by_click = 0;
            cm_recompute(0);
            cm_log_query();
        }
        return;
    }
    if (ch >= 32 && ch < 127 && cm_qlen < CM_QUERY_MAX - 1) {
        cm_query[cm_qlen++] = (char)ch;
        cm_query[cm_qlen] = '\0';
        cm_sel_by_click = 0;
        cm_recompute(0);
        cm_log_query();
    }
}

static void cm_grid_geom(int cx, int cy, int *gx, int *gy)
{
    *gx = cx + 10;
    *gy = cy + 42;
}

static void cm_copy_btn(int cx, int cy, int w, int h, int *bx, int *by, int *bw, int *bh)
{
    (void)h;
    *bx = cx + 468;
    *by = cy + 42 + 216;
    *bw = w - 478;
    if (*bw < 120) *bw = 120;
    *bh = 30;
}

void charmap_click(int mx, int my, int x, int y, int w, int h)
{
    int gx, gy;
    cm_grid_geom(x, y, &gx, &gy);
    if (mx >= gx && mx < gx + CM_COLS * CM_CELL &&
        my >= gy && my < gy + 16 * CM_CELL) {
        int col = (mx - gx) / CM_CELL;
        int row = (my - gy) / CM_CELL;
        cm_select(row * CM_COLS + col, 1);
        return;
    }
    int bx, by, bw, bh;
    cm_copy_btn(x, y, w, h, &bx, &by, &bw, &bh);
    if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
        serial_write("charmap: copy click\n");
        cm_copy();
    }
}

void charmap_draw(int x, int y, int w, int h)
{
    if (!cm_active) return;
    gfx_fill(x, y, w, h, CM_BG);
    gfx_fill(x, y, w, 38, CM_BAR);
    gfx_text_ui_bold(x + 10, y + 10, "Editeur de caracteres", CM_INK);
    int qx = x + 190, qy = y + 8, qw = 280, qh = 24;
    gfx_fill(qx, qy, qw, qh, CM_PANEL);
    gfx_frame(qx, qy, qw, qh, CM_ACC);
    char qb[CM_QUERY_MAX + 8]; int n = 0;
    const char *ph = "Rechercher un nom ou un code...";
    if (cm_qlen == 0) {
        for (int i = 0; ph[i] && n < CM_QUERY_MAX; i++) qb[n++] = ph[i];
    } else {
        for (int i = 0; i < cm_qlen && n < CM_QUERY_MAX; i++) qb[n++] = cm_query[i];
        qb[n++] = '_';
    }
    qb[n] = '\0';
    gfx_text_ui(qx + 8, qy + 5, qb, cm_qlen ? CM_INK : CM_MUTED);
    {
        char b[80]; int bn = 0;
        const char *m = "Glyphes : 256   Correspondances : ";
        for (int i = 0; m[i] && bn < 60; i++) b[bn++] = m[i];
        bn = cm_append_num(b, bn, (int)sizeof b, (uint64_t)cm_nmatch);
        b[bn] = '\0';
        gfx_text_ui(x + 482, qy + 5, b, CM_MUTED);
    }
    int gx, gy;
    cm_grid_geom(x, y, &gx, &gy);
    for (int i = 0; i < CM_COUNT; i++) {
        int col = i % CM_COLS, row = i / CM_COLS;
        int cx = gx + col * CM_CELL, cy = gy + row * CM_CELL;
        int match = cm_rows[i];
        uint32_t bg = (i == cm_sel) ? CM_SELBG : (match ? CM_PANEL : CM_BG);
        uint32_t fg = match ? CM_INK : 0x00B0B4BA;
        gfx_fill(cx + 1, cy + 1, CM_CELL - 2, CM_CELL - 2, bg);
        gfx_frame(cx + 1, cy + 1, CM_CELL - 2, CM_CELL - 2, (i == cm_sel) ? CM_ACC : CM_EDGE);
        uint32_t code = (uint32_t)(CM_FIRST + i);
        char u[4];
        const char *s = u;
        if (code < 0x20 || (code >= 0x7F && code < 0xA0)) {
            s = ".";
        } else {
            cm_utf8(code, u);
        }
        int tw = gfx_text_ui_width(s);
        gfx_text_ui(cx + (CM_CELL - tw) / 2, cy + 10, s, fg);
    }
    /* panneau de details a droite */
    int px = x + 468, py = y + 42, pw = w - 478;
    if (pw < 140) pw = 140;
    gfx_fill(px, py, pw, 150, CM_PANEL);
    gfx_frame(px, py, pw, 150, CM_EDGE);
    if (cm_sel >= 0 && cm_sel < CM_COUNT) {
        uint32_t code = (uint32_t)(CM_FIRST + cm_sel);
        char u[4]; int un = cm_utf8(code, u);
        gfx_fill(px + 8, py + 8, 64, 64, CM_BG);
        gfx_frame(px + 8, py + 8, 64, 64, CM_ACC);
        int tw = gfx_text_ui_big_width(u);
        gfx_text_ui_big(px + 8 + (64 - tw) / 2, py + 24, u, CM_INK);
        char line[64]; int ln = 0;
        const char *p2 = "U+";
        for (int i = 0; p2[i]; i++) line[ln++] = p2[i];
        char chx[8]; cm_code_hex(code, chx);
        for (int i = 0; chx[i]; i++) line[ln++] = chx[i];
        line[ln] = '\0';
        gfx_text_ui_bold(px + 82, py + 10, line, CM_INK);
        ln = 0;
        const char *p3 = "Decimal : ";
        for (int i = 0; p3[i]; i++) line[ln++] = p3[i];
        ln = cm_append_num(line, ln, (int)sizeof line, code);
        gfx_text_ui(px + 82, py + 28, line, CM_MUTED);
        ln = 0;
        const char *p4 = "UTF-8 : ";
        for (int i = 0; p4[i]; i++) line[ln++] = p4[i];
        ln = cm_append_num(line, ln, (int)sizeof line, (uint64_t)un);
        const char *p5 = " octet(s)";
        for (int i = 0; p5[i] && ln < 60; i++) line[ln++] = p5[i];
        line[ln] = '\0';
        gfx_text_ui(px + 82, py + 44, line, CM_MUTED);
        gfx_text_ui(px + 8, py + 78, "Nom :", CM_MUTED);
        gfx_text_ui_ellipsis(px + 8, py + 96, cm_names[cm_sel], pw - 16, CM_INK);
        gfx_text_ui(px + 8, py + 114, "Fleches : naviguer  Entree : copier", CM_MUTED);
        gfx_text_ui(px + 8, py + 132, "Recherche : nom ou code U+XXXX", CM_MUTED);
    }
    int bx, by, bw, bh;
    cm_copy_btn(x, y, w, h, &bx, &by, &bw, &bh);
    gfx_fill(bx, by, bw, bh, CM_ACC);
    gfx_text_ui(bx + 14, by + 8, "Copier (Entree)", CM_PANEL);
    gfx_fill(px, py + 162, pw, 300, CM_PANEL);
    gfx_frame(px, py + 162, pw, 300, CM_EDGE);
    gfx_text_ui(px + 10, py + 174, "256 glyphes U+0020 a U+011F", CM_INK);
    gfx_text_ui(px + 10, py + 196, "Recherche : nom ou code", CM_INK);
    gfx_text_ui(px + 10, py + 214, "  U+0041, 0041, 65,", CM_MUTED);
    gfx_text_ui(px + 10, py + 232, "  majuscule, eacute...", CM_MUTED);
    gfx_text_ui(px + 10, py + 258, "Clavier :", CM_INK);
    gfx_text_ui(px + 10, py + 276, "  Lettres : recherche", CM_MUTED);
    gfx_text_ui(px + 10, py + 294, "  Retour arriere : effacer", CM_MUTED);
    gfx_text_ui(px + 10, py + 312, "  Fleches : selectionner", CM_MUTED);
    gfx_text_ui(px + 10, py + 330, "  Entree : copier", CM_MUTED);
    gfx_text_ui(px + 10, py + 356, "Presse-papiers du bureau :", CM_INK);
    gfx_text_ui(px + 10, py + 374, "memes donnees que Ctrl+C,", CM_MUTED);
    gfx_text_ui(px + 10, py + 392, "historique Win+V inclus.", CM_MUTED);
    gfx_text_ui(px + 10, py + 422, "Copie UTF-8 reelle et relue.", CM_MUTED);
    (void)cm_sel_by_click; (void)h;
}
