/* WindClone — /bin/less: full-screen pager with scrolling and search.
 *
 * Usage: less [-N] [-S] [-i] [+N] [file ...]
 *   -N  number lines   -S  chop long lines (no wrapping)   -i  smart-case search
 *   +N  start at line N
 *
 * Rendering uses the terminal's in-band escapes (see shell.c): a form feed
 * clears the screen and each row is one line ending in '\n'.  That is the
 * whole output contract of this terminal; there is no cursor addressing, so
 * a frame is repainted from the top for every key that changes the view.
 *
 * Keys: q quit, space/f/PgDn page down, b/PgUp page up, j/k/Up/Down one row,
 * d/u half page, g/G/Home/End first/last, /? forward/backward search (POSIX
 * extended regular expressions through src/user/uregex.h), n/N
 * next/previous match, :n/:p next/previous file, :N go to line, h help.
 * ESC is decoded by tui.h.  When stdin is a pipe and no file is named (the
 * usual `cmd | less` inside this system, where there is no /dev/tty), the
 * content is copied to stdout and less exits 0: a pager with no keyboard
 * channel cannot be interactive.
 *
 * The file is never loaded as a whole: load_file() scans it once in 8 KiB
 * chunks and keeps only a compact table of line offsets/lengths, then every
 * repaint, search step and regex test reads just the needed line on demand
 * through lseek+read.  A long single line still works up to the 64 KiB line
 * buffer.  Display width comes from COLUMNS (default 62), height from LINES
 * (default 17); lines longer than the screen wrap by default or are chopped
 * with -S.  Up to 262144 lines are indexed; a longer file is reported
 * truncated in the status line.
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"
#include "tui.h"
#include "uregex.h"

#define LESS_LINE_MAX   65536
#define LESS_READ_CHUNK 8192
#define LESS_MAX_LINES  262144
#define LESS_MAX_FILES  16
#define LESS_OUT_MAX    16384
#define LESS_STATUS_MAX 256

struct less_line {
    long off;
    int len;
};

static char linebuf[LESS_LINE_MAX + 1];
static struct less_line llines[LESS_MAX_LINES];
static int nlines;
static long lfd = -1;
static char lout[LESS_OUT_MAX];
static int olen;

static char lfiles[LESS_MAX_FILES][UT_PATH_MAX];
static int nfiles, fidx;
static int ftruncated;

static int cols = 62, rows = 17, body_rows = 16;
static int opt_number, opt_chop, opt_ignorecase;
static int top_line, top_seg;
static int cur_line;             /* line under the viewer's eye for n/N */
static int first_line = 1;       /* start line requested with +N */

static char lmsg[LESS_STATUS_MAX];
static char search_pat[128];
static int search_valid, search_dir; /* 1 forward, -1 backward */
static char cmdline[160];
static int cmd_mode;             /* 0 none, 1 '/', 2 '?', 3 ':' */

static void less_err(const char *a, const char *b, const char *c)
{
    ut_err("less: ");
    if (a != NULL)
        ut_err(a);
    if (b != NULL)
        ut_err(b);
    if (c != NULL)
        ut_err(c);
    ut_err("\n");
}

static void out_reset(void)
{
    olen = 0;
}

static void out_putc(char c)
{
    if (olen < LESS_OUT_MAX - 1)
        lout[olen++] = c;
}

static void out_puts(const char *s)
{
    while (*s != '\0')
        out_putc(*s++);
}

static void out_flush(void)
{
    out_putc('\0');
    (void)ut_write_all(STDOUT_FILENO, lout, olen - 1);
    olen = 0;
}

static int content_cols(void)
{
    int w = cols - (opt_number ? 7 : 0);
    if (w < 8)
        w = 8;
    return w;
}

static int line_segs(int li)
{
    if (opt_chop)
        return 1;
    int w = content_cols();
    int len = llines[li].len;
    int segs = (len + w - 1) / w;
    return segs < 1 ? 1 : segs;
}

/* Read one indexed line into out (NUL-terminated).  Returns its readable
 * length, capped at cap-1 bytes when the line is longer than the buffer. */
static int read_line(int li, char *out, int cap)
{
    if (li < 0 || li >= nlines || cap <= 0) {
        if (cap > 0)
            out[0] = '\0';
        return 0;
    }
    int len = llines[li].len;
    if (len > cap - 1)
        len = cap - 1;
    if (len <= 0) {
        out[0] = '\0';
        return 0;
    }
    if (wc_lseek(lfd, llines[li].off, WC_SEEK_SET) < 0)
        return 0;
    int got = 0;
    while (got < len) {
        long r = wc_read(lfd, out + got, (unsigned long)(len - got));
        if (r <= 0)
            break;
        got += (int)r;
    }
    out[got] = '\0';
    return got;
}

static int load_file(int idx)
{
    if (lfd >= 0) {
        wc_close(lfd);
        lfd = -1;
    }
    long fd = wc_open(lfiles[idx]);
    if (fd < 0)
        return -1;
    lfd = fd;
    nlines = 0;
    ftruncated = 0;
    long pos = 0, start = 0;
    int cur_len = 0, last = 0;
    char buf[LESS_READ_CHUNK];
    for (;;) {
        long r = wc_read(fd, buf, sizeof buf);
        if (r < 0) {
            wc_close(fd);
            lfd = -1;
            return -1;
        }
        if (r == 0)
            break;
        for (long i = 0; i < r; i++) {
            unsigned char ch = (unsigned char)buf[i];
            if (ch == '\n') {
                int len = cur_len;
                if (len > 0 && last == '\r')
                    len--;
                if (nlines < LESS_MAX_LINES) {
                    llines[nlines].off = start;
                    llines[nlines].len = len;
                    nlines++;
                } else {
                    ftruncated = 1;
                }
                start = pos + i + 1;
                cur_len = 0;
            } else if (cur_len < 0x7ffffffe) {
                cur_len++;
            }
            last = ch;
        }
        pos += r;
    }
    if (cur_len > 0) {
        int len = cur_len;
        if (len > 0 && last == '\r')
            len--;
        if (nlines < LESS_MAX_LINES) {
            llines[nlines].off = start;
            llines[nlines].len = len;
            nlines++;
        } else {
            ftruncated = 1;
        }
    }
    top_line = 0;
    top_seg = 0;
    cur_line = 0;
    if (first_line > 0 && first_line <= nlines) {
        top_line = first_line - 1;
        cur_line = top_line;
    }
    first_line = 1;
    lmsg[0] = '\0';
    return 0;
}

static void advance_pos(int *ln, int *sg, int steps)
{
    while (steps > 0) {
        if (*ln >= nlines)
            return;
        int segs = line_segs(*ln);
        if (*sg + 1 < segs) {
            (*sg)++;
        } else {
            (*ln)++;
            *sg = 0;
        }
        steps--;
    }
}

static void retreat_pos(int *ln, int *sg, int steps)
{
    while (steps > 0) {
        if (*sg > 0) {
            (*sg)--;
        } else if (*ln > 0) {
            (*ln)--;
            *sg = line_segs(*ln) - 1;
        } else {
            return;
        }
        steps--;
    }
}

/* Top position of the last screenful so G shows the tail, not one line. */
static void end_pos(int *ln, int *sg)
{
    if (nlines <= 0) {
        *ln = 0;
        *sg = 0;
        return;
    }
    *ln = nlines - 1;
    *sg = line_segs(*ln) - 1;
    int rem = body_rows - 1;
    while (rem > 0) {
        if (*sg > 0) {
            (*sg)--;
        } else if (*ln > 0) {
            (*ln)--;
            *sg = line_segs(*ln) - 1;
        } else {
            break;
        }
        rem--;
    }
}

static void clamp_top(void)
{
    if (nlines <= 0) {
        top_line = 0;
        top_seg = 0;
        return;
    }
    if (top_line >= nlines) {
        top_line = nlines - 1;
        top_seg = line_segs(top_line) - 1;
    }
    if (top_line < 0) {
        top_line = 0;
        top_seg = 0;
    }
    int maxseg = line_segs(top_line);
    if (top_seg >= maxseg)
        top_seg = maxseg - 1;
    if (top_seg < 0)
        top_seg = 0;
}

/* Build one screen row from line li, wrapped segment sg. */
static void render_row(int li, int sg)
{
    int cw = content_cols();
    if (opt_number) {
        if (sg == 0) {
            char num[16];
            int n = 0, v = li + 1;
            while (v > 0 && n < 8) {
                num[n++] = (char)('0' + v % 10);
                v /= 10;
            }
            int pad = 5 - n;
            while (pad-- > 0)
                out_putc(' ');
            while (n > 0)
                out_putc(num[--n]);
            out_putc(' ');
        } else {
            out_puts("       ");
        }
    }
    if (sg >= line_segs(li))
        return;
    int seg_start = sg * cw;
    int seg_end = seg_start + cw;
    int len = read_line(li, linebuf, (int)sizeof linebuf);
    const char *s = linebuf;
    int col = 0;
    for (int k = 0; k < len && col < seg_end; k++) {
        unsigned char c = (unsigned char)s[k];
        if (c == '\t') {
            int stop = 8 - (col % 8);
            while (stop-- > 0 && col < seg_end) {
                if (col >= seg_start)
                    out_putc(' ');
                col++;
            }
            continue;
        }
        if (c == '\r')
            continue;
        char ch = (c < 32 || c == 127) ? '?' : (char)c;
        if (col >= seg_start)
            out_putc(ch);
        col++;
    }
}

static int st_add(char *line, int n, int w, char c)
{
    if (n < w - 1 && n < LESS_STATUS_MAX - 1) {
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

static void render_status(void)
{
    int w = cols;
    int n = 0;
    char line[LESS_STATUS_MAX];

    if (cmd_mode == 1 || cmd_mode == 2) {
        n = st_add(line, n, w, cmd_mode == 1 ? '/' : '?');
        n = st_str(line, n, w, cmdline);
    } else if (cmd_mode == 3) {
        n = st_add(line, n, w, ':');
        n = st_str(line, n, w, cmdline);
    } else {
        n = st_str(line, n, w, ut_base(lfiles[fidx]));
        if (nfiles > 1) {
            n = st_add(line, n, w, ' ');
            n = st_add(line, n, w, '(');
            n = st_num(line, n, w, fidx + 1);
            n = st_add(line, n, w, '/');
            n = st_num(line, n, w, nfiles);
            n = st_add(line, n, w, ')');
        }
        n = st_add(line, n, w, ' ');
        n = st_num(line, n, w, top_line + 1);
        n = st_add(line, n, w, '/');
        n = st_num(line, n, w, nlines);
        n = st_add(line, n, w, ' ');
        int pct = nlines > 0 ? (top_line * 100 / nlines) : 100;
        n = st_num(line, n, w, pct);
        n = st_add(line, n, w, '%');
        if (lmsg[0] != '\0') {
            n = st_str(line, n, w, "  ");
            n = st_str(line, n, w, lmsg);
        }
    }
    for (int i = 0; i < n; i++)
        out_putc(line[i]);
}

static void render(void)
{
    clamp_top();
    out_reset();
    out_putc('\f');
    int ln = top_line, sg = top_seg;
    for (int r = 0; r < body_rows; r++) {
        int before = olen;
        if (ln < nlines) {
            render_row(ln, sg);
            int segs = line_segs(ln);
            if (sg + 1 < segs) {
                sg++;
            } else {
                ln++;
                sg = 0;
            }
        }
        /* A blank row needs one space to be a row: the terminal only commits
         * a line when it is non-empty, so empty newlines were dropped and the
         * status jumped up under the last text line instead of staying at the
         * bottom of the window. */
        if (olen == before)
            out_putc(' ');
        out_putc('\n');
    }
    render_status();
    /* End the status row with a newline: the terminal commits a row only on
     * '\n' (or wrap), so without it the bottom row stayed pending and never
     * reached the window. */
    out_putc('\n');
    out_flush();
}

/* Does line li match the POSIX extended regex pat?  The shared engine
 * matches basic regexes, so the ERE is converted once by the caller. */
static int line_matches_bre(int li, const char *bre, int ci)
{
    (void)read_line(li, linebuf, (int)sizeof linebuf);
    int ms = 0, me = 0;
    return ur_bre_search(linebuf, bre, ci, 0, &ms, &me);
}

static int search_from(int start, const char *pat, int dir)
{
    if (nlines <= 0)
        return -1;
    int ci = opt_ignorecase;
    int case_smart = ci == 2;
    if (case_smart) {
        ci = 1;
        for (int i = 0; pat[i] != '\0'; i++)
            if (pat[i] >= 'A' && pat[i] <= 'Z')
                ci = 0;
    }
    char bre[UR_PAT_MAX];
    if (ur_ere_to_bre(pat, bre, (int)sizeof bre) <= 0)
        return -1;
    for (int k = 0; k < nlines; k++) {
        int li;
        if (dir > 0)
            li = (start + k) % nlines;
        else
            li = ((start - k) % nlines + nlines) % nlines;
        if (line_matches_bre(li, bre, ci))
            return li;
    }
    return -1;
}

static void do_search(const char *pat, int dir)
{
    if (pat[0] == '\0')
        return;
    int n = 0;
    while (pat[n] != '\0' && n < (int)sizeof search_pat - 1) {
        search_pat[n] = pat[n];
        n++;
    }
    search_pat[n] = '\0';
    search_valid = 1;
    search_dir = dir;
    int start = cur_line + (dir > 0 ? 1 : -1);
    int li = search_from(start, search_pat, dir);
    if (li < 0) {
        char tmp[160];
        int o = 0;
        const char *a = "Pattern not found: ";
        while (a[o] != '\0') { tmp[o] = a[o]; o++; }
        for (int i = 0; search_pat[i] != '\0' && o < 150; i++)
            tmp[o++] = search_pat[i];
        tmp[o] = '\0';
        int m = 0;
        while (tmp[m] != '\0' && m < (int)sizeof lmsg - 1) {
            lmsg[m] = tmp[m];
            m++;
        }
        lmsg[m] = '\0';
        return;
    }
    cur_line = li;
    /* Put the match near the top of the screen. */
    top_line = li;
    top_seg = 0;
    lmsg[0] = '\0';
}

static void goto_line_cmd(int want)
{
    if (nlines <= 0)
        return;
    if (want < 1)
        want = 1;
    if (want > nlines)
        want = nlines;
    top_line = want - 1;
    top_seg = 0;
    cur_line = top_line;
    lmsg[0] = '\0';
}

static void open_file_at(int idx)
{
    if (idx < 0 || idx >= nfiles)
        return;
    fidx = idx;
    if (load_file(fidx) != 0) {
        less_err("cannot open ", lfiles[fidx], NULL);
        char tmp[LESS_STATUS_MAX];
        int o = 0;
        const char *a = "cannot open ";
        while (a[o] != '\0' && o < 100) { tmp[o] = a[o]; o++; }
        for (int i = 0; lfiles[fidx][i] != '\0' && o < (int)sizeof tmp - 2 && i < 120; i++)
            tmp[o++] = lfiles[fidx][i];
        tmp[o] = '\0';
        int m = 0;
        while (tmp[m] != '\0' && m < (int)sizeof lmsg - 1) { lmsg[m] = tmp[m]; m++; }
        lmsg[m] = '\0';
    }
}

static void run_colon_cmd(void)
{
    const char *c = cmdline;
    while (*c == ' ')
        c++;
    if (*c == 'n' && c[1] == '\0') {
        if (fidx + 1 < nfiles)
            open_file_at(fidx + 1);
    } else if (*c == 'p' && c[1] == '\0') {
        if (fidx > 0)
            open_file_at(fidx - 1);
    } else if (*c == 'q' && c[1] == '\0') {
        wc_exit(0);
    } else if (*c >= '0' && *c <= '9') {
        int v = 0;
        for (int i = 0; c[i] >= '0' && c[i] <= '9'; i++)
            if (v < 1000000)
                v = v * 10 + (c[i] - '0');
        goto_line_cmd(v);
    } else {
        const char *h = "unknown command (q, n, p, N)";
        int m = 0;
        while (h[m] != '\0') { lmsg[m] = h[m]; m++; }
        lmsg[m] = '\0';
    }
}

static void copy_lmsg(const char *s)
{
    int m = 0;
    while (s[m] != '\0' && m < (int)sizeof lmsg - 1) {
        lmsg[m] = s[m];
        m++;
    }
    lmsg[m] = '\0';
}

static void help_msg(void)
{
    copy_lmsg("q quit  space/b page  j/k row  / ? regex  n/N next  g/G ends");
}

/* Non-interactive stdin copy: `cmd | less` has no keyboard channel. */
static int dump_stdin(void)
{
    char buf[4096];
    for (;;) {
        long r = wc_read(STDIN_FILENO, buf, sizeof buf);
        if (r <= 0)
            break;
        if (ut_write_all(STDOUT_FILENO, buf, (int)r) != 0)
            return 1;
    }
    return 0;
}

void _start(int argc, char **argv)
{
    int start_arg = 0;
    int i = 1;
    cols = tui_env_int("COLUMNS", 62, 16, 240);
    rows = tui_env_int("LINES", 17, 4, 80);
    body_rows = rows - 1;
    if (body_rows < 1)
        body_rows = 1;

    while (i < argc) {
        const char *a = argv[i];
        if (wc_streq(a, "--")) {
            i++;
            break;
        }
        if (a[0] == '+') {
            int v = 0, any = 0;
            for (int k = 1; a[k] >= '0' && a[k] <= '9'; k++) {
                v = v * 10 + (a[k] - '0');
                any = 1;
            }
            if (any)
                start_arg = v;
            i++;
            continue;
        }
        if (a[0] != '-' || a[1] == '\0')
            break;
        int ok = 1;
        for (int k = 1; a[k] != '\0'; k++) {
            if (a[k] == 'N') opt_number = 1;
            else if (a[k] == 'S') opt_chop = 1;
            else if (a[k] == 'i') opt_ignorecase = 2;
            else if (a[k] == 'I') opt_ignorecase = 1;
            else if (a[k] == 'X' || a[k] == 'R' || a[k] == 'M' || a[k] == 'F') {
                /* accepted for script compatibility, no effect here */
            } else {
                ok = 0;
                break;
            }
        }
        if (!ok)
            break;
        i++;
    }

    nfiles = 0;
    for (; i < argc && nfiles < LESS_MAX_FILES; i++) {
        if (wc_streq(argv[i], "-"))
            continue;
        int n = 0;
        while (argv[i][n] != '\0' && n < UT_PATH_MAX - 1) {
            lfiles[nfiles][n] = argv[i][n];
            n++;
        }
        lfiles[nfiles][n] = '\0';
        nfiles++;
    }

    if (nfiles == 0) {
        if (wc_stdin_piped())
            wc_exit(dump_stdin());
        less_err("no input files, and stdin here is the keyboard", NULL, NULL);
        wc_exit(1);
    }

    first_line = start_arg;
    fidx = 0;
    if (load_file(0) != 0) {
        less_err("cannot open ", lfiles[0], NULL);
        wc_exit(1);
    }
    if (ftruncated)
        copy_lmsg("file truncated at 262144 lines");

    for (;;) {
        render();
        int c = tui_getc();
        if (c < 0)
            break;

        if (cmd_mode != 0) {
            if (c == '\n' || c == '\r') {
                int mode = cmd_mode;
                cmd_mode = 0;
                if (mode == 1 || mode == 2) {
                    do_search(cmdline, mode == 1 ? 1 : -1);
                } else {
                    run_colon_cmd();
                }
                cmdline[0] = '\0';
                continue;
            }
            if (c == TUI_ESC) {
                cmd_mode = 0;
                cmdline[0] = '\0';
                lmsg[0] = '\0';
                continue;
            }
            if (c == TUI_BS || c == 8) {
                int n = 0;
                while (cmdline[n] != '\0')
                    n++;
                if (n > 0)
                    cmdline[n - 1] = '\0';
                continue;
            }
            if (c >= 32 && c < 127) {
                int n = 0;
                while (cmdline[n] != '\0')
                    n++;
                if (n < (int)sizeof cmdline - 1) {
                    cmdline[n] = (char)c;
                    cmdline[n + 1] = '\0';
                }
                continue;
            }
            continue;            /* arrows ignored inside the prompt */
        }

        /* A command other than a plain redraw clears the previous message. */
        if (c != '/' && c != '?' && c != ':' && c != 'n' && c != 'N' &&
            c != 'h')
            lmsg[0] = '\0';

        switch (c) {
        case 'q':
        case 'Q':
            wc_exit(0);
            break;
        case ' ':
        case 'f':
        case TUI_PGDN: {
            int ln = top_line, sg = top_seg;
            advance_pos(&ln, &sg, body_rows);
            if (ln >= nlines) {
                end_pos(&top_line, &top_seg);
            } else {
                top_line = ln;
                top_seg = sg;
            }
            cur_line = top_line;
            break;
        }
        case 'b':
        case TUI_PGUP:
            retreat_pos(&top_line, &top_seg, body_rows);
            cur_line = top_line;
            break;
        case 'j':
        case '\n':
        case '\r':
        case TUI_DOWN: {
            int ln = top_line, sg = top_seg;
            advance_pos(&ln, &sg, 1);
            if (ln < nlines) {
                top_line = ln;
                top_seg = sg;
            }
            cur_line = top_line;
            break;
        }
        case 'k':
        case TUI_UP:
            retreat_pos(&top_line, &top_seg, 1);
            cur_line = top_line;
            break;
        case 'd': {
            int ln = top_line, sg = top_seg;
            advance_pos(&ln, &sg, body_rows / 2 > 0 ? body_rows / 2 : 1);
            if (ln < nlines) {
                top_line = ln;
                top_seg = sg;
            }
            cur_line = top_line;
            break;
        }
        case 'u':
            retreat_pos(&top_line, &top_seg, body_rows / 2 > 0 ? body_rows / 2 : 1);
            cur_line = top_line;
            break;
        case 'g':
        case '<':
        case TUI_HOME:
            top_line = 0;
            top_seg = 0;
            cur_line = 0;
            break;
        case 'G':
        case '>':
        case TUI_END:
            end_pos(&top_line, &top_seg);
            cur_line = top_line;
            break;
        case '/':
        case '?':
            cmd_mode = c == '/' ? 1 : 2;
            cmdline[0] = '\0';
            break;
        case ':':
            cmd_mode = 3;
            cmdline[0] = '\0';
            break;
        case 'n':
        case 'N':
            if (!search_valid) {
                copy_lmsg("no previous search");
            } else {
                int dir = (c == 'n') ? search_dir : -search_dir;
                do_search(search_pat, dir);
            }
            break;
        case 'h':
            help_msg();
            break;
        default:
            break;
        }
    }
    wc_exit(0);
}
