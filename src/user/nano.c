/* WindClone — /bin/nano: small full-screen text editor.
 *
 * Usage: nano [-w] [file]
 *   -w  do not wrap long lines on screen (horizontal scroll instead)
 *
 * Keys: printable text and Enter insert; Backspace/Delete erase; arrows move;
 * Ctrl+O writes the file, Ctrl+X exits (asks to save a modified buffer),
 * Ctrl+K cuts the current line, Ctrl+U pastes the cut line (uncut).
 * The bottom two rows hold the status line (file, line/column, modified,
 * wrap mode) and the shortcut line.  UTF-8 sequences are kept intact and
 * counted as one column; tabs expand to 8-column stops.  TUI_PLAIN disables
 * the cursor colour escape for the host tests.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "tui.h"

#define NANO_DOC_MAX    (64 * 1024)
#define NANO_CUT_MAX    4096
#define NANO_STATUS_MAX 256
#define NANO_OUT_MAX    (32 * 1024)
#define NANO_COLOR_ESC  0x1c

static char doc[NANO_DOC_MAX + 1];
static int dlen, dpos;
static char path[UT_PATH_MAX];
static int dirty;
static int opt_nowrap;
static int plain;
static int cols = 62, rows = 17, body_rows = 15;
static int left_col;
static char msg[128];
static char cutbuf[NANO_CUT_MAX];
static int cutlen;
static int prompt_save;             /* 1 = asking Y/N before exit */
static int prompt_file;             /* 1 = asking a file name for Ctrl+O */
static char prompt_in[UT_PATH_MAX];
static int prompt_len;

static char nout[NANO_OUT_MAX];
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
    if (nolen < NANO_OUT_MAX - 1)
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
        out_putc((char)NANO_COLOR_ESC);
        out_putc(digit);
    }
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
    if (dlen + n > NANO_DOC_MAX) {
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
        set_msg("Cannot write file");
        return -1;
    }
    int off = 0;
    while (off < dlen) {
        long r = wc_write(fd, doc + off, (unsigned long)(dlen - off));
        if (r <= 0) {
            wc_close(fd);
            set_msg("Write failed");
            return -1;
        }
        off += (int)r;
    }
    if (dlen > 0 && doc[dlen - 1] != '\n') {
        long r = wc_write(fd, "\n", 1);
        if (r <= 0) {
            wc_close(fd);
            set_msg("Write failed");
            return -1;
        }
    }
    wc_close(fd);
    dirty = 0;
    set_msg("Saved");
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

/* Build one display row from [line_start..line_end), columns [from..from+width).
 * Renders into nout; cursor position (crow, ccol) uses global screen row/col. */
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

static void stat_str(char *line, int *n, int w, const char *s)
{
    for (int i = 0; s[i] != '\0'; i++)
        if (*n < w - 1 && *n < NANO_STATUS_MAX - 1)
            line[(*n)++] = s[i];
}

static void stat_num(char *line, int *n, int w, int v)
{
    char nb[16];
    int nn = 0;
    unsigned u = v < 0 ? (unsigned)(-v) : (unsigned)v;
    if (v < 0)
        stat_str(line, n, w, "-");
    if (u == 0)
        nb[nn++] = '0';
    while (u > 0 && nn < 15) {
        nb[nn++] = (char)('0' + u % 10);
        u /= 10;
    }
    while (nn > 0) {
        char c[2] = { nb[--nn], '\0' };
        stat_str(line, n, w, c);
    }
}

static void render_status(void)
{
    char line[NANO_STATUS_MAX];
    int n = 0;
    stat_str(line, &n, cols, "nano  ");
    if (path[0] != '\0')
        stat_str(line, &n, cols, ut_base(path));
    else
        stat_str(line, &n, cols, "[New File]");
    if (dirty)
        stat_str(line, &n, cols, "  Modified");
    stat_str(line, &n, cols, "  | line ");
    stat_num(line, &n, cols, line_number(dpos));
    stat_str(line, &n, cols, "/");
    stat_num(line, &n, cols, line_count());
    stat_str(line, &n, cols, " col ");
    stat_num(line, &n, cols, display_col(line_start(dpos), dpos) + 1);
    stat_str(line, &n, cols, opt_nowrap ? "  nowrap" : "  wrap");
    if (msg[0] != '\0') {
        stat_str(line, &n, cols, "  ");
        stat_str(line, &n, cols, msg);
    }
    for (int i = 0; i < n; i++)
        out_putc(line[i]);
}

static void render(void)
{
    clamp_cursor();
    int ls = line_start(dpos);
    int ccol = display_col(ls, dpos);
    int width = cols < 8 ? 8 : cols;

    if (opt_nowrap) {
        if (ccol < left_col)
            left_col = ccol;
        if (ccol >= left_col + width)
            left_col = ccol - width + 1;
        if (left_col < 0)
            left_col = 0;
    } else {
        left_col = 0;
    }

    out_reset();
    out_putc('\f');
    int cur_ls = line_start(dpos);
    int cur_seg = 0;
    if (opt_nowrap)
        cur_seg = 0;
    else if (width > 0)
        cur_seg = ccol / width;
    int r = 0;
    int p = 0;
    for (;;) {
        if (r >= body_rows)
            break;
        int e = p;
        while (e < dlen && doc[e] != '\n')
            e++;
        int w = display_col(p, e);
        int segs = opt_nowrap ? 1 : (w + width - 1) / width;
        if (segs < 1)
            segs = 1;
        for (int seg = 0; seg < segs && r < body_rows; seg++) {
            int from = opt_nowrap ? left_col : seg * width;
            int cursor_on = (p == cur_ls && seg == cur_seg);
            int ccol_local = ccol - from;
            if (opt_nowrap)
                ccol_local = ccol - left_col;
            render_text_row(p, e, from, width, cursor_on, ccol_local);
            out_putc('\n');
            r++;
        }
        if (e >= dlen)
            break;
        p = e + 1;
    }
    while (r < body_rows) {
        out_putc('~');
        out_putc('\n');
        r++;
    }
    render_status();
    out_putc('\n');
    int n = 0;
    const char *help = prompt_save ? "Save modified buffer? (y/n)"
                     : prompt_file ? "File Name to Write: "
                     : "^O Write  ^X Exit  ^K Cut  ^U Uncut";
    for (; help[n] != '\0'; n++)
        out_putc(help[n]);
    if (prompt_file) {
        for (int i = 0; i < prompt_len; i++)
            out_putc(prompt_in[i]);
    }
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
        /* Empty last line: nothing to cut. */
        return;
    }
    if (n > NANO_CUT_MAX - 1)
        n = NANO_CUT_MAX - 1;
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
        int pe = ps == ls ? ps : ls - 1;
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
        if (target > pe) target = pe;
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
        if (target > ne) target = ne;
        dpos = target;
    }
}

void _start(int argc, char **argv)
{
    static const char plain_name[] = "TUI_PLAIN";
    char pbuf[8];
    plain = wc_getenv(plain_name, pbuf, sizeof pbuf) == 0 && pbuf[0] != '\0';
    cols = tui_env_int("COLUMNS", 62, 16, 240);
    rows = tui_env_int("LINES", 17, 4, 80);
    body_rows = rows - 2;
    if (body_rows < 1)
        body_rows = 1;

    path[0] = '\0';
    const char *file = NULL;
    int i = 1;
    while (i < argc) {
        if (wc_streq(argv[i], "--")) {
            i++;
            if (i < argc)
                file = argv[i];
            break;
        }
        if (wc_streq(argv[i], "-w")) {
            opt_nowrap = 1;
            i++;
            continue;
        }
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            ut_err("nano: usage: nano [-w] [file]\n");
            wc_exit(2);
        }
        file = argv[i++];
        break;
    }
    if (i < argc) {
        /* extra file arguments are ignored, like a simple one-buffer editor */
    }
    if (file != NULL) {
        int n = 0;
        while (file[n] != '\0' && n < UT_PATH_MAX - 1) {
            path[n] = file[n];
            n++;
        }
        path[n] = '\0';
        long fd = wc_open(path);
        if (fd >= 0) {
            long r;
            while (dlen < NANO_DOC_MAX &&
                   (r = wc_read(fd, doc + dlen, (unsigned long)(NANO_DOC_MAX - dlen))) > 0)
                dlen += (int)r;
            wc_close(fd);
            if (dlen > 0 && doc[dlen - 1] == '\n')
                dlen--;
        }
    }
    dpos = 0;
    dirty = 0;

    for (;;) {
        render();
        int c = tui_getc();
        if (c < 0)
            break;

        if (prompt_save) {
            if (c == 'y' || c == 'Y') {
                prompt_save = 0;
                if (write_file(path) == 0)
                    wc_exit(0);
                continue;
            }
            if (c == 'n' || c == 'N') {
                prompt_save = 0;
                wc_exit(0);
            }
            if (c == TUI_ESC || c == 3) {
                prompt_save = 0;
                set_msg("");
            }
            continue;
        }
        if (prompt_file) {
            if (c == '\n' || c == '\r') {
                prompt_file = 0;
                prompt_in[prompt_len] = '\0';
                if (prompt_len > 0) {
                    int n = 0;
                    while (prompt_in[n] != '\0' && n < UT_PATH_MAX - 1) {
                        path[n] = prompt_in[n];
                        n++;
                    }
                    path[n] = '\0';
                    (void)write_file(path);
                }
                continue;
            }
            if (c == TUI_ESC || c == 3) {
                prompt_file = 0;
                set_msg("");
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

        msg[0] = '\0';
        if (c == 15) {                     /* Ctrl+O: write */
            if (path[0] != '\0') {
                (void)write_file(path);
            } else {
                prompt_file = 1;
                prompt_len = 0;
                prompt_in[0] = '\0';
            }
            continue;
        }
        if (c == 24) {                     /* Ctrl+X: exit */
            if (dirty) {
                prompt_save = 1;
            } else {
                wc_exit(0);
            }
            continue;
        }
        if (c == 11) {                     /* Ctrl+K: cut line */
            cut_line();
            continue;
        }
        if (c == 21) {                     /* Ctrl+U: uncut */
            uncut();
            continue;
        }
        if (c == 19) {                     /* Ctrl+S: write too */
            if (path[0] != '\0')
                (void)write_file(path);
            else {
                prompt_file = 1;
                prompt_len = 0;
                prompt_in[0] = '\0';
            }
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
        if (c == '\t' || (c >= 32 && c < 127) || (c >= 128 && c < 256)) {
            char ch = (char)c;
            insert_bytes(dpos, &ch, 1);
            dpos++;
            dirty = 1;
            continue;
        }
    }
    (void)rows;
    wc_exit(0);
}
