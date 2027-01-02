/* WindClone — /bin/edit: full-screen text editor (nano-like).
 *
 * Usage: edit [file]
 *
 * Top line: file name, line/column, modified/number markers.
 * Bottom: status/message/prompt row and shortcut bar.
 * Keys: printable text, Enter, Backspace (joins lines at line start),
 * Delete, arrows, Home/End, PageUp/PageDown, Ctrl+O (save with confirm),
 * Ctrl+X (quit, asks to save a modified buffer), Ctrl+W (search),
 * Ctrl+K (cut line), Ctrl+U (paste cut line), Ctrl+L (line numbers),
 * Ctrl+G (shortcut help).  A file is only written after an explicit
 * confirmation, so quitting without saving leaves the original intact.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "tui.h"

#define EDIT_DOC_MAX    (128 * 1024)
#define EDIT_CUT_MAX    4096
#define EDIT_OUT_MAX    (64 * 1024)

static char doc[EDIT_DOC_MAX + 1];
static int dlen, dpos;
static char path[UT_PATH_MAX];
static int dirty;
static int opt_nowrap;
static int plain;
static int cols = 62, rows = 17, body_rows = 14;
static int left_col;
static int top_line;
static int show_numbers;
static int help_mode;
static char msg[160];
static char cutbuf[EDIT_CUT_MAX];
static int cutlen;
static char prompt_in[UT_PATH_MAX];
static int prompt_len;

enum {
    P_NONE = 0,
    P_WRITE_CONFIRM,   /* Save to <file>? (y/n) */
    P_WRITE_NAME,      /* File Name to Write: */
    P_EXIT_CONFIRM,    /* Save modified buffer? (y/n) */
    P_EXIT_NAME,       /* exit after asking a name */
    P_SEARCH           /* Search: */
};
static int prompt_kind;

static char nout[EDIT_OUT_MAX];
static int nolen;

static int utf8_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static void out_reset(void) { nolen = 0; }

static void out_putc(char c)
{
    if (nolen < EDIT_OUT_MAX - 1)
        nout[nolen++] = c;
}

static void out_flush(void)
{
    (void)ut_write_all(STDOUT_FILENO, nout, nolen);
    nolen = 0;
}

static void out_color(char digit)
{
    if (!plain) {
        out_putc((char)0x1c);
        out_putc(digit);
    }
}

static void out_spaces(int n)
{
    while (n-- > 0)
        out_putc(' ');
}

static void out_num_field(int v, int width)
{
    char b[16];
    int n = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    if (v < 0)
        out_putc('-');
    if (u == 0)
        b[n++] = '0';
    while (u > 0 && n < 15) {
        b[n++] = (char)('0' + u % 10);
        u /= 10;
    }
    for (int i = n; i < width; i++)
        out_putc(' ');
    for (int i = n - 1; i >= 0; i--)
        out_putc(b[i]);
}

static void set_msg(const char *s)
{
    int n = 0;
    while (s[n] != '\0' && n < (int)sizeof msg - 1) {
        msg[n] = s[n];
        n++;
    }
    msg[n] = '\0';
}

static void msg_append(const char *s)
{
    int n = 0;
    while (msg[n] != '\0' && n < (int)sizeof msg - 1)
        n++;
    for (int i = 0; s[i] != '\0' && n < (int)sizeof msg - 1; i++)
        msg[n++] = s[i];
    msg[n] = '\0';
}

static const char *err_reason(long e)
{
    if (e == WC_EROFS)
        return "Read-only file system";
    return ut_err_text(e);
}

static int line_start(int pos)
{
    while (pos > 0 && doc[pos - 1] != '\n')
        pos--;
    return pos;
}

static int line_end(int pos)
{
    while (pos < dlen && doc[pos] != '\n')
        pos++;
    return pos;
}

static int line_number(int pos)
{
    int n = 1;
    for (int i = 0; i < pos && i < dlen; i++)
        if (doc[i] == '\n')
            n++;
    return n;
}

static int line_count(void)
{
    int n = 1;
    for (int i = 0; i < dlen; i++)
        if (doc[i] == '\n')
            n++;
    return n;
}

static int line_of_pos(int pos)
{
    return line_number(pos) - 1;
}

static int line_start_by_index(int idx)
{
    int p = 0;
    while (idx > 0 && p < dlen) {
        while (p < dlen && doc[p] != '\n')
            p++;
        if (p < dlen)
            p++;
        idx--;
    }
    return p;
}

static void clamp_cursor(void)
{
    if (dpos < 0) dpos = 0;
    if (dpos > dlen) dpos = dlen;
}

static void insert_bytes(int at, const char *s, int n)
{
    if (at < 0) at = 0;
    if (at > dlen) at = dlen;
    if (n <= 0)
        return;
    if (dlen + n > EDIT_DOC_MAX) {
        set_msg("Buffer full");
        return;
    }
    for (int i = dlen - 1; i >= at; i--)
        doc[i + n] = doc[i];
    for (int i = 0; i < n; i++)
        doc[at + i] = s[i];
    dlen += n;
}

static void delete_range(int a, int b)
{
    if (a < 0) a = 0;
    if (b > dlen) b = dlen;
    if (a >= b)
        return;
    int n = b - a;
    for (int i = a; i + n < dlen; i++)
        doc[i] = doc[i + n];
    dlen -= n;
}

static int write_file(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        set_msg("No file name");
        return -1;
    }
    long fd = wc_open_flags(name, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        set_msg("Cannot write ");
        msg_append(ut_base(name));
        msg_append(": ");
        msg_append(err_reason(fd));
        return -1;
    }
    int off = 0;
    while (off < dlen) {
        long r = wc_write(fd, doc + off, (unsigned long)(dlen - off));
        if (r <= 0) {
            wc_close(fd);
            set_msg("Write failed: ");
            msg_append(err_reason(r < 0 ? r : WC_ENOSPC));
            return -1;
        }
        off += (int)r;
    }
    if (dlen > 0 && doc[dlen - 1] != '\n') {
        long r = wc_write(fd, "\n", 1);
        if (r <= 0) {
            wc_close(fd);
            set_msg("Write failed: ");
            msg_append(err_reason(r < 0 ? r : WC_ENOSPC));
            return -1;
        }
    }
    wc_close(fd);
    dirty = 0;
    set_msg("Saved ");
    msg_append(ut_base(name));
    return 0;
}

/* Display width of doc[ls..pos) in terminal columns. */
static int display_col(int ls, int pos)
{
    int col = 0;
    for (int i = ls; i < pos && i < dlen && doc[i] != '\n';) {
        unsigned char c = (unsigned char)doc[i];
        int l = utf8_len(c);
        if (i + l > pos || c == '\n')
            l = 1;
        if (c == '\t')
            col += 8 - (col % 8);
        else if (c != '\r')
            col++;
        i += l;
    }
    return col;
}

static void render_text_row(int ls, int le, int from, int width,
                            int cursor_on, int cursor_col)
{
    int col = 0;
    int outn = 0;
    int done = 0;
    for (int i = ls; i < le && !done;) {
        unsigned char c = (unsigned char)doc[i];
        if (c == '\r') {
            i++;
            continue;
        }
        if (c == '\t') {
            int stop = 8 - (col % 8);
            for (int k = 0; k < stop; k++) {
                int cc = col + k;
                if (cc >= from && cc < from + width) {
                    int cur = cursor_on && cc == cursor_col;
                    if (cur) out_color('4');
                    out_putc(' ');
                    if (cur) out_color('0');
                    outn++;
                }
            }
            col += stop;
            i++;
            continue;
        }
        int l = utf8_len(c);
        if (i + l > le)
            l = 1;
        if (col >= from && col < from + width) {
            int cur = cursor_on && col == cursor_col;
            if (cur) out_color('4');
            for (int k = 0; k < l; k++)
                out_putc(doc[i + k]);
            if (cur) out_color('0');
            outn++;
        }
        col++;
        i += l;
    }
    if (cursor_on && cursor_col >= from && cursor_col < from + width &&
        cursor_col >= col && outn < width) {
        while (col < cursor_col && outn < width) {
            out_putc(' ');
            col++;
            outn++;
        }
        if (outn < width) {
            out_color('4');
            out_putc(' ');
            out_color('0');
        }
    }
}

static int display_rows_for_line(int p, int e, int width)
{
    if (opt_nowrap)
        return 1;
    if (width < 1)
        return 1;
    return display_col(p, e) / width + 1;
}

static void render_header(void)
{
    char hdr[256];
    int n = 0;
    const char *name = path[0] != '\0' ? ut_base(path) : "[New File]";
    const char *a = "edit  ";
    for (int i = 0; a[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = a[i];
    for (int i = 0; name[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = name[i];
    if (dirty) {
        const char *m = "  [Modified]";
        for (int i = 0; m[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = m[i];
    }
    const char *l = "  | line ";
    for (int i = 0; l[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = l[i];
    char nb[24];
    int nn = 0;
    int v = line_number(dpos);
    unsigned u = (unsigned)v;
    if (u == 0) nb[nn++] = '0';
    while (u > 0 && nn < 20) { nb[nn++] = (char)('0' + u % 10); u /= 10; }
    while (nn > 0 && n < (int)sizeof hdr - 1) hdr[n++] = nb[--nn];
    if (n < (int)sizeof hdr - 1) hdr[n++] = '/';
    nn = 0;
    u = (unsigned)line_count();
    if (u == 0) nb[nn++] = '0';
    while (u > 0 && nn < 20) { nb[nn++] = (char)('0' + u % 10); u /= 10; }
    while (nn > 0 && n < (int)sizeof hdr - 1) hdr[n++] = nb[--nn];
    const char *c = " col ";
    for (int i = 0; c[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = c[i];
    v = display_col(line_start(dpos), dpos) + 1;
    nn = 0;
    u = (unsigned)v;
    if (u == 0) nb[nn++] = '0';
    while (u > 0 && nn < 20) { nb[nn++] = (char)('0' + u % 10); u /= 10; }
    while (nn > 0 && n < (int)sizeof hdr - 1) hdr[n++] = nb[--nn];
    if (show_numbers) {
        const char *m = "  NUM";
        for (int i = 0; m[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = m[i];
    }
    if (opt_nowrap) {
        const char *m = "  nowrap";
        for (int i = 0; m[i] && n < (int)sizeof hdr - 1; i++) hdr[n++] = m[i];
    }
    for (int i = 0; i < n && i < cols; i++)
        out_putc(hdr[i]);
}

static void render_status(void)
{
    char line[320];
    int n = 0;
    if (prompt_kind == P_EXIT_CONFIRM) {
        const char *s = "Save modified buffer? (y/n) ";
        while (s[n] && n < (int)sizeof line - 1) { line[n] = s[n]; n++; }
    } else if (prompt_kind == P_WRITE_CONFIRM) {
        const char *a = "Save to ";
        const char *b = path[0] != '\0' ? ut_base(path) : "[New File]";
        const char *c = "? (y/n) ";
        for (int i = 0; a[i] && n < (int)sizeof line - 1; i++) line[n++] = a[i];
        for (int i = 0; b[i] && n < (int)sizeof line - 1; i++) line[n++] = b[i];
        for (int i = 0; c[i] && n < (int)sizeof line - 1; i++) line[n++] = c[i];
    } else if (prompt_kind == P_WRITE_NAME || prompt_kind == P_EXIT_NAME) {
        const char *s = "File Name to Write: ";
        for (int i = 0; s[i] && n < (int)sizeof line - 1; i++) line[n++] = s[i];
        for (int i = 0; i < prompt_len && n < (int)sizeof line - 1; i++)
            line[n++] = prompt_in[i];
    } else if (prompt_kind == P_SEARCH) {
        const char *s = "Search: ";
        for (int i = 0; s[i] && n < (int)sizeof line - 1; i++) line[n++] = s[i];
        for (int i = 0; i < prompt_len && n < (int)sizeof line - 1; i++)
            line[n++] = prompt_in[i];
    } else {
        for (int i = 0; msg[i] && n < (int)sizeof line - 1; i++)
            line[n++] = msg[i];
    }
    for (int i = 0; i < n && i < cols; i++)
        out_putc(line[i]);
}

static void render_shortcuts(void)
{
    const char *s = "^O Save  ^X Exit  ^W Find  ^K Cut  ^U Paste  ^L Num  ^G Help";
    for (int i = 0; s[i] != '\0' && i < cols; i++)
        out_putc(s[i]);
}

static void render_help(void)
{
    static const char *const help[] = {
        "edit help - keyboard shortcuts",
        "",
        "^O Save      ask confirmation, then write the file",
        "^X Exit      asks to save when the buffer changed",
        "^W Search    find text, cursor on the match",
        "^K Cut       cut the current line",
        "^U Paste     paste the cut line",
        "^L Numbers   toggle line numbers",
        "^G Help      show this help",
        "",
        "Arrows, Home/End, PageUp/PageDown move the cursor.",
        "Enter splits a line; Backspace at line start joins.",
        "Press any key to return to the text."
    };
    int nh = (int)(sizeof help / sizeof help[0]);
    int r = 0;
    for (int i = 0; i < nh && r < body_rows; i++, r++) {
        const char *s = help[i];
        for (int k = 0; s[k] != '\0' && k < cols; k++)
            out_putc(s[k]);
        out_putc('\n');
    }
    while (r < body_rows) {
        out_putc('~');
        out_putc('\n');
        r++;
    }
}

static void render(void)
{
    clamp_cursor();
    int ls = line_start(dpos);
    int ccol = display_col(ls, dpos);
    int numw = show_numbers ? 5 : 0;
    int width = cols - numw;
    if (width < 8)
        width = 8;

    if (!opt_nowrap)
        left_col = 0;
    else {
        if (ccol < left_col)
            left_col = ccol;
        if (ccol >= left_col + width)
            left_col = ccol - width + 1;
        if (left_col < 0)
            left_col = 0;
    }

    if (!help_mode) {
        int cur_line = line_of_pos(dpos);
        int cur_seg = opt_nowrap ? 0 : (width > 0 ? ccol / width : 0);
        if (top_line > cur_line)
            top_line = cur_line;
        if (top_line < 0)
            top_line = 0;
        for (;;) {
            int rows_before = cur_seg;
            int p = line_start_by_index(top_line);
            int l = top_line;
            while (l < cur_line) {
                int e = line_end(p);
                rows_before += display_rows_for_line(p, e, width);
                p = e < dlen ? e + 1 : dlen;
                l++;
            }
            if (rows_before < body_rows || top_line >= cur_line)
                break;
            top_line++;
        }
    }

    out_reset();
    out_putc('\f');
    render_header();
    out_putc('\n');
    if (help_mode) {
        render_help();
    } else {
        int p = line_start_by_index(top_line);
        int line_no = top_line + 1;
        int r = 0;
        int cur_seg = opt_nowrap ? 0 : (width > 0 ? ccol / width : 0);
        for (;;) {
            if (r >= body_rows)
                break;
            int e = line_end(p);
            int segs = opt_nowrap ? 1 : display_rows_for_line(p, e, width);
            if (segs < 1)
                segs = 1;
            for (int seg = 0; seg < segs && r < body_rows; seg++) {
                if (show_numbers) {
                    if (seg == 0)
                        out_num_field(line_no, 4);
                    else
                        out_spaces(4);
                    out_putc(' ');
                }
                int from = opt_nowrap ? left_col : seg * width;
                int cursor_on = (p == ls && seg == cur_seg);
                int ccol_local = opt_nowrap ? ccol - left_col : ccol - from;
                render_text_row(p, e, from, width, cursor_on, ccol_local);
                out_putc('\n');
                r++;
            }
            if (e >= dlen)
                break;
            p = e + 1;
            line_no++;
        }
        while (r < body_rows) {
            if (show_numbers)
                out_spaces(5);
            out_putc('~');
            out_putc('\n');
            r++;
        }
    }
    render_status();
    out_putc('\n');
    render_shortcuts();
    out_putc('\n');
    out_flush();
}

static void cut_line(void)
{
    int ls = line_start(dpos);
    int le = line_end(dpos);
    int end = le < dlen && doc[le] == '\n' ? le + 1 : le;
    int n = end - ls;
    if (n <= 0) {
        set_msg("Nothing to cut");
        return;
    }
    if (n > EDIT_CUT_MAX - 1)
        n = EDIT_CUT_MAX - 1;
    for (int i = 0; i < n; i++)
        cutbuf[i] = doc[ls + i];
    cutlen = n;
    int col = dpos - ls;
    delete_range(ls, end);
    if (ls > dlen)
        ls = dlen;
    int nl = line_end(ls);
    dpos = ls + (col < nl - ls ? col : nl - ls);
    dirty = 1;
    set_msg("Line cut");
}

static void uncut(void)
{
    if (cutlen <= 0) {
        set_msg("Cut buffer empty");
        return;
    }
    int at = dpos;
    insert_bytes(at, cutbuf, cutlen);
    dpos = at + cutlen;
    dirty = 1;
    set_msg("Uncut");
}

static void move_vertical(int dir)
{
    int ls = line_start(dpos);
    int col = display_col(ls, dpos);
    if (dir < 0) {
        if (ls == 0)
            return;
        int ps = line_start(ls - 1);
        int pe = ls - 1;
        int target = ps;
        int c = 0;
        while (target < pe && c < col) {
            unsigned char ch = (unsigned char)doc[target];
            if (ch == '\t')
                c += 8 - (c % 8);
            else
                c++;
            target += utf8_len(ch);
        }
        if (target > pe)
            target = pe;
        dpos = target;
    } else {
        int le = line_end(dpos);
        if (le >= dlen)
            return;
        int ns = le + 1;
        int ne = line_end(ns);
        int target = ns;
        int c = 0;
        while (target < ne && c < col) {
            unsigned char ch = (unsigned char)doc[target];
            if (ch == '\t')
                c += 8 - (c % 8);
            else
                c++;
            target += utf8_len(ch);
        }
        if (target > ne)
            target = ne;
        dpos = target;
    }
}

static void move_page(int dir)
{
    int n = body_rows > 1 ? body_rows - 1 : 1;
    for (int i = 0; i < n; i++)
        move_vertical(dir);
}

static int search_next(const char *needle, int nlen)
{
    if (nlen <= 0 || dlen < nlen)
        return -1;
    int start = dpos;
    for (int i = start; i + nlen <= dlen; i++) {
        int ok = 1;
        for (int k = 0; k < nlen; k++)
            if (doc[i + k] != needle[k]) { ok = 0; break; }
        if (ok)
            return i;
    }
    for (int i = 0; i < start && i + nlen <= dlen; i++) {
        int ok = 1;
        for (int k = 0; k < nlen; k++)
            if (doc[i + k] != needle[k]) { ok = 0; break; }
        if (ok)
            return i;
    }
    return -1;
}

static void start_prompt(int kind)
{
    prompt_kind = kind;
    prompt_len = 0;
    prompt_in[0] = '\0';
    msg[0] = '\0';
}

static void copy_prompt_to_path(void)
{
    int n = 0;
    while (prompt_in[n] != '\0' && n < UT_PATH_MAX - 1) {
        path[n] = prompt_in[n];
        n++;
    }
    path[n] = '\0';
}

void _start(int argc, char **argv)
{
    static const char plain_name[] = "TUI_PLAIN";
    char pbuf[8];
    plain = wc_getenv(plain_name, pbuf, sizeof pbuf) == 0 && pbuf[0] != '\0';
    cols = tui_env_int("COLUMNS", 62, 16, 240);
    rows = tui_env_int("LINES", 17, 4, 80);
    body_rows = rows - 3;
    if (body_rows < 1)
        body_rows = 1;

    path[0] = '\0';
    const char *file = NULL;
    for (int i = 1; i < argc;) {
        if (wc_streq(argv[i], "--")) {
            if (i + 1 < argc)
                file = argv[i + 1];
            break;
        }
        if (wc_streq(argv[i], "-w")) {
            opt_nowrap = 1;
            i++;
            continue;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            ut_err("edit: usage: edit [-w] [file]\n");
            wc_exit(2);
        }
        file = argv[i];
        break;
    }
    if (file != NULL) {
        int n = 0;
        while (file[n] != '\0' && n < UT_PATH_MAX - 1) {
            path[n] = file[n];
            n++;
        }
        path[n] = '\0';
        if (ut_is_dir(path)) {
            ut_err("edit: ");
            ut_err(path);
            ut_err(": Is a directory\n");
            wc_exit(1);
        }
        long fd = wc_open(path);
        if (fd >= 0) {
            for (;;) {
                if (dlen >= EDIT_DOC_MAX) {
                    set_msg("File too large, truncated");
                    break;
                }
                long r = wc_read(fd, doc + dlen,
                                 (unsigned long)(EDIT_DOC_MAX - dlen));
                if (r < 0) {
                    wc_close(fd);
                    ut_err("edit: cannot read ");
                    ut_err(path);
                    ut_err(": ");
                    ut_err(err_reason(r));
                    ut_err("\n");
                    wc_exit(1);
                }
                if (r == 0)
                    break;
                dlen += (int)r;
            }
            wc_close(fd);
            if (dlen > 0 && doc[dlen - 1] == '\n')
                dlen--;
        } else if (fd != WC_ENOENT) {
            ut_err("edit: cannot open ");
            ut_err(path);
            ut_err(": ");
            ut_err(err_reason(fd));
            ut_err("\n");
            wc_exit(1);
        }
    }
    dpos = 0;
    dirty = 0;
    top_line = 0;

    for (;;) {
        render();
        int c = tui_getc();
        if (c < 0)
            break;

        if (help_mode) {
            help_mode = 0;
            continue;
        }

        if (prompt_kind != P_NONE) {
            if (c == TUI_ESC || c == 3) {
                prompt_kind = P_NONE;
                set_msg("Cancelled");
                continue;
            }
            if (prompt_kind == P_EXIT_CONFIRM) {
                if (c == 'y' || c == 'Y') {
                    prompt_kind = P_NONE;
                    if (path[0] == '\0') {
                        start_prompt(P_EXIT_NAME);
                    } else if (write_file(path) == 0) {
                        wc_exit(0);
                    }
                } else if (c == 'n' || c == 'N') {
                    prompt_kind = P_NONE;
                    wc_exit(0);
                }
                continue;
            }
            if (prompt_kind == P_WRITE_CONFIRM) {
                if (c == 'y' || c == 'Y') {
                    prompt_kind = P_NONE;
                    (void)write_file(path);
                } else if (c == 'n' || c == 'N') {
                    prompt_kind = P_NONE;
                    set_msg("Cancelled");
                }
                continue;
            }
            if (prompt_kind == P_WRITE_NAME || prompt_kind == P_EXIT_NAME) {
                int exiting = prompt_kind == P_EXIT_NAME;
                if (c == '\n' || c == '\r') {
                    prompt_in[prompt_len] = '\0';
                    prompt_kind = P_NONE;
                    if (prompt_len > 0) {
                        copy_prompt_to_path();
                        if (exiting) {
                            if (write_file(path) == 0)
                                wc_exit(0);
                        } else {
                            start_prompt(P_WRITE_CONFIRM);
                        }
                    } else {
                        set_msg("Cancelled");
                    }
                    continue;
                }
                if (c == TUI_BS || c == 8) {
                    if (prompt_len > 0)
                        prompt_in[--prompt_len] = '\0';
                    continue;
                }
                if (c >= 32 && c < 127 && prompt_len < UT_PATH_MAX - 1) {
                    prompt_in[prompt_len++] = (char)c;
                    prompt_in[prompt_len] = '\0';
                }
                continue;
            }
            if (prompt_kind == P_SEARCH) {
                if (c == '\n' || c == '\r') {
                    prompt_in[prompt_len] = '\0';
                    prompt_kind = P_NONE;
                    int idx = search_next(prompt_in, prompt_len);
                    if (idx >= 0) {
                        dpos = idx;
                        set_msg("Found");
                    } else {
                        set_msg("Not found: ");
                        msg_append(prompt_in);
                    }
                    continue;
                }
                if (c == TUI_BS || c == 8) {
                    if (prompt_len > 0)
                        prompt_in[--prompt_len] = '\0';
                    continue;
                }
                if (c >= 32 && c < 127 && prompt_len < UT_PATH_MAX - 1) {
                    prompt_in[prompt_len++] = (char)c;
                    prompt_in[prompt_len] = '\0';
                }
                continue;
            }
            continue;
        }

        msg[0] = '\0';
        if (c == 15) {                     /* Ctrl+O: save with confirmation */
            if (path[0] != '\0')
                start_prompt(P_WRITE_CONFIRM);
            else
                start_prompt(P_WRITE_NAME);
            continue;
        }
        if (c == 24) {                     /* Ctrl+X: exit */
            if (dirty)
                start_prompt(P_EXIT_CONFIRM);
            else
                wc_exit(0);
            continue;
        }
        if (c == 23) {                     /* Ctrl+W: search */
            start_prompt(P_SEARCH);
            continue;
        }
        if (c == 7) {                      /* Ctrl+G: help */
            help_mode = 1;
            continue;
        }
        if (c == 12) {                     /* Ctrl+L: toggle line numbers */
            show_numbers = !show_numbers;
            set_msg(show_numbers ? "Line numbers on" : "Line numbers off");
            continue;
        }
        if (c == 11) {                     /* Ctrl+K: cut line */
            cut_line();
            continue;
        }
        if (c == 21) {                     /* Ctrl+U: paste cut line */
            uncut();
            continue;
        }
        if (c == 19) {                     /* Ctrl+S: direct save */
            if (path[0] != '\0')
                (void)write_file(path);
            else
                start_prompt(P_WRITE_NAME);
            continue;
        }
        if (c == '\n' || c == '\r') {
            char nl = '\n';
            insert_bytes(dpos, &nl, 1);
            dpos++;
            dirty = 1;
            continue;
        }
        if (c == TUI_BS || c == 8) {
            if (dpos > 0) {
                int start = dpos - 1;
                while (start > 0 && ((unsigned char)doc[start] & 0xC0) == 0x80)
                    start--;
                delete_range(start, dpos);
                dpos = start;
                dirty = 1;
            }
            continue;
        }
        if (c == TUI_DEL) {
            if (dpos < dlen) {
                int l = utf8_len((unsigned char)doc[dpos]);
                if (dpos + l > dlen)
                    l = dlen - dpos;
                delete_range(dpos, dpos + l);
                dirty = 1;
            }
            continue;
        }
        if (c == TUI_LEFT || c == 2) {
            if (dpos > 0) {
                dpos--;
                while (dpos > 0 && ((unsigned char)doc[dpos] & 0xC0) == 0x80)
                    dpos--;
            }
            continue;
        }
        if (c == TUI_RIGHT || c == 6) {
            if (dpos < dlen) {
                int l = utf8_len((unsigned char)doc[dpos]);
                dpos += l;
                if (dpos > dlen)
                    dpos = dlen;
            }
            continue;
        }
        if (c == TUI_UP || c == 16) {
            move_vertical(-1);
            continue;
        }
        if (c == TUI_DOWN || c == 14) {
            move_vertical(1);
            continue;
        }
        if (c == TUI_HOME || c == 1) {
            dpos = line_start(dpos);
            continue;
        }
        if (c == TUI_END || c == 5) {
            dpos = line_end(dpos);
            continue;
        }
        if (c == TUI_PGUP) {
            move_page(-1);
            continue;
        }
        if (c == TUI_PGDN) {
            move_page(1);
            continue;
        }
        if (c == '\t' || (c >= 32 && c < 127) || (c >= 128 && c < 256)) {
            char ch = (char)c;
            insert_bytes(dpos, &ch, 1);
            dpos++;
            dirty = 1;
            continue;
        }
    }
    wc_exit(0);
}
