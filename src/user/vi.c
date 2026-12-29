/* WindClone — /bin/vi: a small full-screen modal editor.
 *
 * Usage: vi [file]
 *
 * Modes: command (the default), insert (i, a, I, A, o, O), and the one-line
 * prompt for :commands and /search.  ESC returns to command mode; tui.h
 * decodes arrows, Home/End/PageUp/PageDown/Delete and a bare ESC.
 *
 * Command mode: h j k l and arrows, 0 ^ $ Home End, w b, g/G, PgUp/PgDn,
 * i a I A o O, x X D C r<char>, dd yy p P, u (single-level undo), /pattern
 * and n, :w [:file], :q, :q!, :wq, :x, :N (line number).
 * Insert mode: printable text, Enter, Backspace, Delete, arrows, ESC.
 *
 * Rendering uses the terminal's in-band escapes: a form feed clears the
 * screen, one '\n' ends a row, and the cursor cell is painted with the
 * FS+palette escape (shell.c's COLOR_ESC 0x1C) because this terminal has no
 * cursor-addressing escape.  TUI_PLAIN in the environment disables that
 * highlight (the host tests use it).
 *
 * Limits: buffer up to 256 KiB; single-level undo; no regex search; no
 * visual mode or registers beyond one line yank; no `:e`, `:set`, `:%s`.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "tui.h"

#define VI_DOC_MAX    (256 * 1024)
#define VI_REG_MAX    1024
#define VI_STATUS_MAX 200
#define VI_MSG_MAX    160
#define VI_OUT_MAX    16384
#define VI_COLOR_ESC  0x1c

static char doc[VI_DOC_MAX];
static int dlen, dpos;
static char undo_doc[VI_DOC_MAX];
static int undo_len, undo_pos, undo_valid;
static char vpath[UT_PATH_MAX];
static int dirty;
static char msg[VI_MSG_MAX];

static int vcols = 62, vrows = 17, body_rows = 15;
static int top_line, left_col;
static int mode_ins;
static int plain;

static char cmdline[160];
static int cmd_active;           /* 1 after ':', 2 after '/' */
static char last_search[128];
static int search_valid;

static char yreg[VI_REG_MAX];
static int ylen = -1;
static int yline;                /* yanked whole line */
static char pending_cmd;

static char vout[VI_OUT_MAX];
static int volen;

/* --- output buffer ---------------------------------------------------- */

static void vo_reset(void)
{
    volen = 0;
}

static void vo_putc(char c)
{
    if (volen < VI_OUT_MAX - 1)
        vout[volen++] = c;
}

static void vo_puts(const char *s)
{
    for (int i = 0; s[i] != '\0'; i++)
        vo_putc(s[i]);
}

static void vo_flush(void)
{
    vo_putc('\0');
    (void)ut_write_all(STDOUT_FILENO, vout, volen - 1);
    volen = 0;
}

static void vi_msg(const char *a, const char *b, const char *c)
{
    int n = 0;
    const char *parts[3] = { a, b, c };
    for (int p = 0; p < 3; p++) {
        if (parts[p] == NULL)
            continue;
        for (int i = 0; parts[p][i] != '\0' && n < VI_MSG_MAX - 1; i++)
            msg[n++] = parts[p][i];
    }
    msg[n] = '\0';
}

/* --- buffer primitives ------------------------------------------------ */

static void vi_copy(char *dst, const char *src, int n)
{
    for (int i = 0; i < n; i++)
        dst[i] = src[i];
}

static int vi_line_start(int p)
{
    while (p > 0 && doc[p - 1] != '\n')
        p--;
    return p;
}

static int vi_line_end(int p)
{
    while (p < dlen && doc[p] != '\n')
        p++;
    return p;
}

static int vi_line_count(void)
{
    int n = 0;
    for (int i = 0; i < dlen; i++)
        if (doc[i] == '\n')
            n++;
    if (dlen == 0)
        return 1;
    if (doc[dlen - 1] != '\n')
        n++;
    return n < 1 ? 1 : n;
}

static int vi_line_start_n(int want)
{
    int line = 0, i = 0;
    while (line < want) {
        while (i < dlen && doc[i] != '\n')
            i++;
        if (i >= dlen)
            break;
        i++;
        line++;
    }
    return i;
}

static int vi_cursor_line(void)
{
    int n = 0, lines = vi_line_count();
    for (int i = 0; i < dpos && i < dlen; i++)
        if (doc[i] == '\n')
            n++;
    if (n >= lines)
        n = lines - 1;
    if (n < 0)
        n = 0;
    return n;
}

static void vi_snapshot(void)
{
    vi_copy(undo_doc, doc, dlen);
    undo_len = dlen;
    undo_pos = dpos;
    undo_valid = 1;
}

static void vi_insert_at(int at, const char *s, int n)
{
    if (at < 0)
        at = 0;
    if (at > dlen)
        at = dlen;
    if (n <= 0)
        return;
    if (dlen + n > VI_DOC_MAX - 1) {
        vi_msg("E: buffer full", NULL, NULL);
        return;
    }
    for (int i = dlen - 1; i >= at; i--)
        doc[i + n] = doc[i];
    for (int i = 0; i < n; i++)
        doc[at + i] = s[i];
    dlen += n;
}

static void vi_delete_at(int a, int b)
{
    if (a < 0)
        a = 0;
    if (b > dlen)
        b = dlen;
    if (a >= b)
        return;
    int n = b - a;
    for (int i = a; i + n < dlen; i++)
        doc[i] = doc[i + n];
    dlen -= n;
}

static void vi_clamp_cursor(void)
{
    if (dpos > dlen)
        dpos = dlen;
    if (dpos < 0)
        dpos = 0;
    if (dlen == 0) {
        dpos = 0;
        return;
    }
    if (mode_ins == 0) {
        if (dpos >= dlen)
            dpos = vi_line_start(dlen - 1);
        else {
            int le = vi_line_end(dpos);
            if (dpos > le)
                dpos = le;
            if (dpos < dlen && doc[dpos] == '\n' &&
                dpos > vi_line_start(dpos))
                dpos--;
        }
    }
}

/* --- movement --------------------------------------------------------- */

static void vi_move_h(void)
{
    int ls = vi_line_start(dpos);
    if (dpos > ls)
        dpos--;
}

static void vi_move_l(void)
{
    int le = vi_line_end(dpos);
    if (dpos < le)
        dpos++;
}

static void vi_move_vertical(int dir)
{
    int lines = vi_line_count();
    int cur = vi_cursor_line();
    int ls = vi_line_start(dpos);
    int col = dpos - ls;
    int target = cur + dir;
    if (target < 0 || target >= lines)
        return;
    int ns = vi_line_start_n(target);
    int ne = vi_line_end(ns);
    if (col > ne - ns)
        col = ne - ns;
    dpos = ns + col;
}

static int vi_is_word(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c >= 128;
}

static int vi_is_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static void vi_move_w(void)
{
    int p = dpos;
    if (p < dlen && !vi_is_space((unsigned char)doc[p])) {
        if (vi_is_word((unsigned char)doc[p])) {
            while (p < dlen && vi_is_word((unsigned char)doc[p]))
                p++;
        } else {
            while (p < dlen && !vi_is_space((unsigned char)doc[p]) &&
                   !vi_is_word((unsigned char)doc[p]))
                p++;
        }
    }
    while (p < dlen && vi_is_space((unsigned char)doc[p]))
        p++;
    if (p >= dlen) {
        int lines = vi_line_count();
        dpos = vi_line_start_n(lines - 1);
    } else {
        dpos = p;
    }
}

static void vi_move_b(void)
{
    int p = dpos;
    if (p > 0)
        p--;
    while (p > 0 && vi_is_space((unsigned char)doc[p]))
        p--;
    while (p > 0) {
        int prev = (unsigned char)doc[p - 1];
        int cur = (unsigned char)doc[p];
        if (vi_is_space(prev))
            break;
        if (vi_is_word(prev) != vi_is_word(cur))
            break;
        p--;
    }
    dpos = p;
}

static void vi_goto_last_line(void)
{
    int lines = vi_line_count();
    dpos = vi_line_start_n(lines - 1);
}

/* --- file I/O --------------------------------------------------------- */

static int vi_write_to(const char *path)
{
    long fd = wc_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        vi_msg("E: cannot write ", ut_base(path), NULL);
        return -1;
    }
    int off = 0;
    while (off < dlen) {
        long r = wc_write(fd, doc + off, (unsigned long)(dlen - off));
        if (r <= 0) {
            wc_close(fd);
            vi_msg("E: write failed", NULL, NULL);
            return -1;
        }
        off += (int)r;
    }
    if (dlen > 0 && doc[dlen - 1] != '\n') {
        long r = wc_write(fd, "\n", 1);
        if (r != 1) {
            wc_close(fd);
            vi_msg("E: write failed", NULL, NULL);
            return -1;
        }
    }
    wc_close(fd);
    return 0;
}

static int vi_path_eq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static void vi_copy_path(const char *src)
{
    int n = 0;
    while (src[n] != '\0' && n < UT_PATH_MAX - 1) {
        vpath[n] = src[n];
        n++;
    }
    vpath[n] = '\0';
}

/* Write the current buffer. `to` empty means vpath. */
static int vi_save(const char *to)
{
    while (to != NULL && *to == ' ')
        to++;
    const char *path = (to != NULL && *to != '\0') ? to : vpath;
    if (path[0] == '\0') {
        vi_msg("E32: No file name", NULL, NULL);
        return -1;
    }
    if (vi_write_to(path) != 0)
        return -1;
    if (vpath[0] == '\0')
        vi_copy_path(path);
    if (vi_path_eq(path, vpath))
        dirty = 0;
    vi_msg("\"", ut_base(path), "\" written");
    return 0;
}

static int vi_load(const char *path)
{
    long fd = wc_open(path);
    if (fd < 0) {
        dlen = 0;
        dpos = 0;
        return 0;                /* new file */
    }
    int n = 0;
    while (n < VI_DOC_MAX - 1) {
        long r = wc_read(fd, doc + n, (unsigned long)(VI_DOC_MAX - 1 - n));
        if (r <= 0)
            break;
        n += (int)r;
    }
    if (n == VI_DOC_MAX - 1) {
        char extra[16];
        if (wc_read(fd, extra, sizeof extra) > 0) {
            wc_close(fd);
            vi_msg("E: file too large (256 KiB max)", NULL, NULL);
            return -1;
        }
    }
    wc_close(fd);
    dlen = n;
    dpos = 0;
    return 0;
}

/* --- editing commands -------------------------------------------------- */

static void vi_enter_insert(void)
{
    mode_ins = 1;
}

static void vi_open_line_below(void)
{
    int le = vi_line_end(dpos);
    vi_snapshot();
    if (le < dlen) {
        vi_insert_at(le, "\n", 1);
    } else {
        vi_insert_at(le, "\n\n", 2);
    }
    dpos = le + 1;
    dirty = 1;
    vi_enter_insert();
}

static void vi_open_line_above(void)
{
    int ls = vi_line_start(dpos);
    vi_snapshot();
    vi_insert_at(ls, "\n", 1);
    dpos = ls;
    dirty = 1;
    vi_enter_insert();
}

static void vi_delete_char(void)
{
    int le = vi_line_end(dpos);
    if (dpos >= le)
        return;
    vi_snapshot();
    vi_delete_at(dpos, dpos + 1);
    dirty = 1;
    int ls = vi_line_start(dpos);
    if (dpos < dlen && doc[dpos] == '\n' && dpos > ls)
        dpos--;
    vi_clamp_cursor();
}

static void vi_delete_before(void)
{
    int ls = vi_line_start(dpos);
    if (dpos <= ls)
        return;
    vi_snapshot();
    vi_delete_at(dpos - 1, dpos);
    dpos--;
    dirty = 1;
    vi_clamp_cursor();
}

static void vi_delete_to_end(void)
{
    int le = vi_line_end(dpos);
    if (dpos >= le)
        return;
    vi_snapshot();
    vi_delete_at(dpos, le);
    dirty = 1;
    vi_clamp_cursor();
}

static void vi_yank_line(void)
{
    int ls = vi_line_start(dpos);
    int le = vi_line_end(ls);
    int n = le - ls;
    if (n > VI_REG_MAX - 1)
        n = VI_REG_MAX - 1;
    vi_copy(yreg, doc + ls, n);
    ylen = n;
    yline = 1;
    vi_msg("yanked line", NULL, NULL);
}

static void vi_delete_line(void)
{
    int ls = vi_line_start(dpos);
    int le = vi_line_end(ls);
    int n = le - ls;
    if (n > VI_REG_MAX - 1)
        n = VI_REG_MAX - 1;
    vi_copy(yreg, doc + ls, n);
    ylen = n;
    yline = 1;
    vi_snapshot();
    int a = ls, b = le;
    if (b < dlen) {
        b++;                     /* the terminating newline */
    } else if (a > 0) {
        a--;                     /* last line: remove the newline before it */
    }
    vi_delete_at(a, b);
    dpos = a;
    dirty = 1;
    vi_clamp_cursor();
}

static void vi_paste_after(void)
{
    if (ylen < 0 || !yline) {
        vi_msg("E: register is empty", NULL, NULL);
        return;
    }
    vi_snapshot();
    int le = vi_line_end(dpos);
    if (le < dlen) {
        int at = le + 1;         /* after the line's newline */
        vi_insert_at(at, yreg, ylen);
        vi_insert_at(at + ylen, "\n", 1);
        dpos = at;
    } else {
        vi_insert_at(le, "\n", 1);
        vi_insert_at(le + 1, yreg, ylen);
        dpos = le + 1;
    }
    dirty = 1;
}

static void vi_paste_before(void)
{
    if (ylen < 0 || !yline) {
        vi_msg("E: register is empty", NULL, NULL);
        return;
    }
    vi_snapshot();
    int ls = vi_line_start(dpos);
    vi_insert_at(ls, yreg, ylen);
    vi_insert_at(ls + ylen, "\n", 1);
    dpos = ls;
    dirty = 1;
}

static void vi_replace_char(char ch)
{
    int le = vi_line_end(dpos);
    if (dpos >= le)
        return;
    vi_snapshot();
    doc[dpos] = ch;
    dirty = 1;
}

static void vi_undo(void)
{
    if (!undo_valid) {
        vi_msg("Already at oldest change", NULL, NULL);
        return;
    }
    vi_copy(doc, undo_doc, undo_len);
    dlen = undo_len;
    dpos = undo_pos;
    undo_valid = 0;
    dirty = 1;
    vi_clamp_cursor();
    vi_msg("undo", NULL, NULL);
}

/* --- search ----------------------------------------------------------- */

static int vi_find_match(const char *pat, int plen, int from)
{
    if (plen <= 0 || dlen < plen)
        return -1;
    for (int k = 0; k < dlen; k++) {
        int pos = from + k;
        if (pos >= dlen)
            pos -= dlen * (pos / dlen);
        int ok = 1;
        for (int j = 0; j < plen; j++) {
            int idx = pos + j;
            if (idx >= dlen)
                idx -= dlen * (idx / dlen);
            if (doc[idx] != pat[j]) {
                ok = 0;
                break;
            }
        }
        if (ok)
            return pos;
    }
    return -1;
}

static void vi_search(const char *pat)
{
    int plen = 0;
    while (pat[plen] != '\0' && plen < (int)sizeof last_search - 1) {
        last_search[plen] = pat[plen];
        plen++;
    }
    last_search[plen] = '\0';
    if (plen == 0)
        return;
    search_valid = 1;
    int start = dpos + 1;
    if (start >= dlen)
        start = 0;
    int hit = vi_find_match(last_search, plen, start);
    if (hit < 0) {
        vi_msg("Pattern not found: ", last_search, NULL);
        return;
    }
    dpos = hit;
    vi_clamp_cursor();
}

/* --- colon commands --------------------------------------------------- */

static int vi_starts(const char *s, const char *pre)
{
    while (*pre != '\0') {
        if (*s != *pre)
            return 0;
        s++;
        pre++;
    }
    return 1;
}

static void vi_run_colon(const char *input)
{
    const char *c = input;
    while (*c == ' ')
        c++;
    if (*c == '\0') {
        vi_msg("E: empty command", NULL, NULL);
        return;
    }
    if (c[0] >= '0' && c[0] <= '9') {
        int v = 0;
        for (int i = 0; c[i] >= '0' && c[i] <= '9'; i++)
            if (v < 1000000)
                v = v * 10 + (c[i] - '0');
        int lines = vi_line_count();
        if (v < 1)
            v = 1;
        if (v > lines)
            v = lines;
        dpos = vi_line_start_n(v - 1);
        return;
    }
    if (vi_starts(c, "q!")) {
        wc_exit(0);
    }
    if (vi_starts(c, "q") && c[1] == '\0') {
        if (dirty) {
            vi_msg("E37: No write since last change (add ! to override)",
                   NULL, NULL);
            return;
        }
        wc_exit(0);
    }
    if ((vi_starts(c, "wq!") && c[3] == '\0') ||
        (vi_starts(c, "wq") && c[2] == '\0') ||
        (vi_starts(c, "x") && c[1] == '\0')) {
        if ((c[0] == 'x' && !dirty) || vi_save(NULL) == 0)
            wc_exit(0);
        return;
    }
    if (vi_starts(c, "w")) {
        const char *arg = c + 1;
        int bang = 0;
        if (*arg == '!') {
            bang = 1;
            arg++;
        }
        (void)bang;
        if (*arg == '\0' || *arg == ' ') {
            while (*arg == ' ')
                arg++;
            if (vi_save(arg) == 0)
                return;
        } else {
            vi_msg("E: unknown command", NULL, NULL);
        }
        return;
    }
    vi_msg("E: unknown command", NULL, NULL);
}

/* --- rendering -------------------------------------------------------- */

static int vi_display_col(int ls, int pos)
{
    int col = 0;
    for (int i = ls; i < pos && i < dlen && doc[i] != '\n'; i++) {
        unsigned char c = (unsigned char)doc[i];
        if (c == '\t')
            col += 8 - (col % 8);
        else if (c != '\r')
            col++;
    }
    return col;
}

static void vo_color(char digit)
{
    vo_putc((char)VI_COLOR_ESC);
    vo_putc(digit);
}

static void vi_render_line(int li, int cursor_line)
{
    int ls = vi_line_start_n(li);
    int le = vi_line_end(ls);
    int cursor_on = (li == cursor_line);
    int at_end = cursor_on && dpos >= le;
    int ccol = cursor_on ? vi_display_col(ls, dpos) : -1;
    int col = 0;
    int outn = 0;
    for (int i = ls; i < le;) {
        unsigned char c = (unsigned char)doc[i];
        int cells = 1;
        char ch;
        if (c == '\t') {
            cells = 8 - (col % 8);
            ch = ' ';
        } else if (c == '\r') {
            i++;
            continue;
        } else {
            ch = (c < 32 || c == 127) ? '?' : (char)c;
        }
        for (int k = 0; k < cells; k++) {
            int cc = col + k;
            if (cc >= left_col && outn < vcols) {
                int is_cursor = !plain && cursor_on && !at_end && cc == ccol;
                if (is_cursor)
                    vo_color('4');
                if (cc == left_col && !plain && cursor_on && at_end &&
                    cc == ccol) {
                    /* end-of-line cursor is handled below */
                }
                vo_putc(ch);
                if (is_cursor)
                    vo_color('0');
                outn++;
            }
        }
        col += cells;
        i++;
    }
    if (cursor_on && at_end && ccol >= left_col && ccol < left_col + vcols) {
        while (outn < ccol - left_col && outn < vcols) {
            vo_putc(' ');
            outn++;
        }
        if (outn == ccol - left_col && outn < vcols) {
            if (!plain)
                vo_color('4');
            vo_putc(' ');
            if (!plain)
                vo_color('0');
        }
    }
}

static int st_add(char *line, int n, int w, char c)
{
    if (n < w && n < VI_STATUS_MAX - 1) {
        line[n] = c;
        return n + 1;
    }
    return n;
}

static int st_str(char *line, int n, int w, const char *s)
{
    for (int i = 0; s[i] != '\0'; i++)
        n = st_add(line, n, w, s[i]);
    return n;
}

static int st_num(char *line, int n, int w, int v)
{
    char nb[16];
    int nn = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    if (v < 0)
        n = st_add(line, n, w, '-');
    if (u == 0)
        nb[nn++] = '0';
    while (u > 0 && nn < 15) {
        nb[nn++] = (char)('0' + u % 10);
        u /= 10;
    }
    while (nn > 0)
        n = st_add(line, n, w, nb[--nn]);
    return n;
}

static void vi_render(void)
{
    int lines = vi_line_count();
    vi_clamp_cursor();
    int cur = vi_cursor_line();
    if (cur < top_line)
        top_line = cur;
    if (cur >= top_line + body_rows)
        top_line = cur - body_rows + 1;
    if (top_line < 0)
        top_line = 0;

    int ls = vi_line_start(dpos);
    int ccol = vi_display_col(ls, dpos);
    if (ccol < left_col)
        left_col = ccol;
    if (ccol >= left_col + vcols)
        left_col = ccol - vcols + 1;
    if (left_col < 0)
        left_col = 0;

    vo_reset();
    vo_putc('\f');
    for (int r = 0; r < body_rows; r++) {
        int li = top_line + r;
        if (li < lines) {
            vi_render_line(li, cur);
        } else {
            vo_putc('~');
        }
        vo_putc('\n');
    }

    char status[VI_STATUS_MAX];
    int n = 0;
    if (vpath[0] != '\0')
        n = st_str(status, n, vcols, ut_base(vpath));
    else
        n = st_str(status, n, vcols, "[No Name]");
    if (dirty)
        n = st_str(status, n, vcols, " [+]");
    n = st_str(status, n, vcols, "  line ");
    n = st_num(status, n, vcols, cur + 1);
    n = st_add(status, n, vcols, '/');
    n = st_num(status, n, vcols, lines);
    n = st_str(status, n, vcols, " col ");
    n = st_num(status, n, vcols, dpos - ls + 1);
    if (mode_ins)
        n = st_str(status, n, vcols, "  INSERT");
    for (int i = 0; i < n; i++)
        vo_putc(status[i]);
    vo_putc('\n');

    if (cmd_active) {
        vo_putc(cmd_active == 1 ? ':' : '/');
        vo_puts(cmdline);
    } else if (msg[0] != '\0') {
        vo_puts(msg);
    } else if (mode_ins) {
        vo_puts("-- INSERT --");
    }
    vo_flush();
}

/* --- key handling ----------------------------------------------------- */

static void vi_cmd_key(int c)
{
    if (pending_cmd != 0) {
        char p = pending_cmd;
        pending_cmd = 0;
        if (p == 'd') {
            if (c == 'd')
                vi_delete_line();
            return;
        }
        if (p == 'y') {
            if (c == 'y')
                vi_yank_line();
            return;
        }
        if (p == 'g') {
            if (c == 'g')
                dpos = 0;
            return;
        }
        if (p == 'r') {
            if (c >= 32 && c < 127)
                vi_replace_char((char)c);
            return;
        }
        return;
    }

    switch (c) {
    case 'h':
    case TUI_LEFT:
        vi_move_h();
        break;
    case 'l':
    case TUI_RIGHT:
        vi_move_l();
        break;
    case 'j':
    case TUI_DOWN:
        vi_move_vertical(1);
        break;
    case 'k':
    case TUI_UP:
        vi_move_vertical(-1);
        break;
    case '0':
    case TUI_HOME:
        dpos = vi_line_start(dpos);
        break;
    case '^': {
        int p = vi_line_start(dpos);
        int le = vi_line_end(p);
        while (p < le && (doc[p] == ' ' || doc[p] == '\t'))
            p++;
        dpos = p;
        break;
    }
    case '$':
    case TUI_END: {
        int ls = vi_line_start(dpos);
        int le = vi_line_end(ls);
        dpos = le > ls ? le - 1 : ls;
        break;
    }
    case 'w':
        vi_move_w();
        break;
    case 'b':
        vi_move_b();
        break;
    case 'G':
        vi_goto_last_line();
        break;
    case 'g':
        pending_cmd = 'g';
        break;
    case TUI_PGUP:
        for (int i = 0; i < body_rows; i++)
            vi_move_vertical(-1);
        break;
    case TUI_PGDN:
        for (int i = 0; i < body_rows; i++)
            vi_move_vertical(1);
        break;
    case 'i':
        vi_snapshot();
        vi_enter_insert();
        break;
    case 'a': {
        int le = vi_line_end(dpos);
        if (dpos < le)
            dpos++;
        vi_snapshot();
        vi_enter_insert();
        break;
    }
    case 'I':
        dpos = vi_line_start(dpos);
        vi_snapshot();
        vi_enter_insert();
        break;
    case 'A':
        dpos = vi_line_end(dpos);
        vi_snapshot();
        vi_enter_insert();
        break;
    case 'o':
        vi_open_line_below();
        break;
    case 'O':
        vi_open_line_above();
        break;
    case 'x':
        vi_delete_char();
        break;
    case 'X':
        vi_delete_before();
        break;
    case 'D':
        vi_delete_to_end();
        break;
    case 'C': {
        int le = vi_line_end(dpos);
        if (dpos < le) {
            vi_snapshot();
            vi_delete_at(dpos, le);
            dirty = 1;
        }
        vi_enter_insert();
        break;
    }
    case 'd':
        pending_cmd = 'd';
        break;
    case 'y':
        pending_cmd = 'y';
        break;
    case 'r':
        pending_cmd = 'r';
        break;
    case 'p':
        vi_paste_after();
        break;
    case 'P':
        vi_paste_before();
        break;
    case 'u':
        vi_undo();
        break;
    case 'n':
        if (!search_valid) {
            vi_msg("No previous search", NULL, NULL);
        } else {
            int plen = 0;
            while (last_search[plen] != '\0')
                plen++;
            int start = dpos + 1;
            if (start >= dlen)
                start = 0;
            int hit = vi_find_match(last_search, plen, start);
            if (hit < 0)
                vi_msg("Pattern not found: ", last_search, NULL);
            else {
                dpos = hit;
                vi_clamp_cursor();
            }
        }
        break;
    case ':':
        cmd_active = 1;
        cmdline[0] = '\0';
        break;
    case '/':
        cmd_active = 2;
        cmdline[0] = '\0';
        break;
    case TUI_ESC:
    case 3:
        pending_cmd = 0;
        break;
    case 12:                     /* Ctrl+L: redraw */
        break;
    default:
        break;
    }
}

static void vi_insert_key(int c)
{
    if (c == TUI_ESC || c == 3) {
        mode_ins = 0;
        int ls = vi_line_start(dpos);
        if (dpos > ls)
            dpos--;
        vi_clamp_cursor();
        return;
    }
    if (c == '\n' || c == '\r') {
        char nl = '\n';
        vi_insert_at(dpos, &nl, 1);
        dpos++;
        dirty = 1;
        return;
    }
    if (c == TUI_BS || c == 8) {
        if (dpos > 0) {
            vi_delete_at(dpos - 1, dpos);
            dpos--;
            dirty = 1;
        }
        return;
    }
    if (c == TUI_DEL) {
        if (dpos < dlen && doc[dpos] != '\n') {
            vi_delete_at(dpos, dpos + 1);
            dirty = 1;
        }
        return;
    }
    if (c == TUI_LEFT) {
        if (dpos > 0)
            dpos--;
        return;
    }
    if (c == TUI_RIGHT) {
        if (dpos < dlen)
            dpos++;
        return;
    }
    if (c == TUI_UP) {
        vi_move_vertical(-1);
        return;
    }
    if (c == TUI_DOWN) {
        vi_move_vertical(1);
        return;
    }
    if (c == TUI_HOME) {
        dpos = vi_line_start(dpos);
        return;
    }
    if (c == TUI_END) {
        dpos = vi_line_end(dpos);
        return;
    }
    if (c == '\t' || (c >= 32 && c < 127) || c >= 128) {
        char ch = (char)c;
        vi_insert_at(dpos, &ch, 1);
        dpos++;
        dirty = 1;
    }
}

static void vi_prompt_key(int c)
{
    if (c == '\n' || c == '\r') {
        int mode = cmd_active;
        cmd_active = 0;
        if (mode == 1)
            vi_run_colon(cmdline);
        else
            vi_search(cmdline);
        cmdline[0] = '\0';
        return;
    }
    if (c == TUI_ESC || c == 3) {
        cmd_active = 0;
        cmdline[0] = '\0';
        return;
    }
    if (c == TUI_BS || c == 8) {
        int n = 0;
        while (cmdline[n] != '\0')
            n++;
        if (n > 0)
            cmdline[n - 1] = '\0';
        return;
    }
    if (c >= 32 && c < 127) {
        int n = 0;
        while (cmdline[n] != '\0')
            n++;
        if (n < (int)sizeof cmdline - 1) {
            cmdline[n] = (char)c;
            cmdline[n + 1] = '\0';
        }
    }
}

void _start(int argc, char **argv)
{
    static const char plain_name[] = "TUI_PLAIN";
    char pbuf[8];
    plain = wc_getenv(plain_name, pbuf, sizeof pbuf) == 0 && pbuf[0] != '\0';
    vcols = tui_env_int("COLUMNS", 62, 16, 240);
    vrows = tui_env_int("LINES", 17, 3, 80);
    body_rows = vrows - 2;
    if (body_rows < 1)
        body_rows = 1;

    const char *file = NULL;
    for (int i = 1; i < argc; i++) {
        if (wc_streq(argv[i], "--")) {
            if (i + 1 < argc)
                file = argv[i + 1];
            break;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0')
            continue;
        file = argv[i];
        break;
    }
    dlen = 0;
    dpos = 0;
    dirty = 0;
    undo_valid = 0;
    if (file != NULL) {
        vi_copy_path(file);
        if (vi_load(file) != 0) {
            ut_err("vi: ");
            ut_err(msg);
            ut_err("\n");
            wc_exit(1);
        }
    }

    for (;;) {
        vi_render();
        int c = tui_getc();
        if (c < 0)
            break;
        msg[0] = '\0';
        if (cmd_active)
            vi_prompt_key(c);
        else if (mode_ins)
            vi_insert_key(c);
        else
            vi_cmd_key(c);
    }
    wc_exit(0);
}
