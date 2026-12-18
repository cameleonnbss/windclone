/* WindClone — /bin/note: the first program that edits a file.
 *
 * Three releases built the parts this needs and none of them was an editor.
 * v0.1.18 gave write() somewhere to go, so a byte a program made could outlive
 * the program. v0.1.20 gave a program the keyboard, so a byte a person made
 * could reach a program. And the form feed below gives a program a *screen*
 * instead of an ever-scrolling list of everything it has ever printed. Note is
 * what you get when those three are wired together: a window you can type into,
 * text that changes as you type, and a file that says the change really landed.
 *
 * What it is now. A Windows-style editor needs a buffer, a caret that moves in
 * two dimensions, insert and delete, a dirty flag, a save, and a file — and,
 * since this release, an Open/Save As dialog with a full path, an encoding,
 * and an overwrite question. The PS/2 decoder puts letters, punctuation, space,
 * Enter, Backspace, Tab and the Ctrl letters on the wire; v0.1.62 added the
 * arrows as ESC [ A/B/C/D (with Home, End and Delete beside them). This editor
 * translates both spellings into the same motion codes, so the caret behaves
 * the same whichever key the user reaches for. There is still no mouse-driven
 * selection: the dialog is keyboard-driven because a program window has no hit
 * test it can call. That limit is stated rather than hidden.
 *
 * How the screen is drawn. Every edit repaints the whole frame: one write()
 * starting with \f, of a title row, twelve body rows, a status row and a key
 * row. One write per frame is what makes the window change in one step instead
 * of showing half an old line and half a new one, and \f is what keeps twelve
 * repaints from becoming 200 lines of scrollback. This is also why the caret is
 * drawn as a '|' inside the text: a program window has no hardware cursor of
 * its own, and a caret that is part of the frame is part of what the log can
 * prove was on the screen.
 *
 * The words the frame shows are French, because the screen the rest of this OS
 * draws is French. The lines it logs are English, because they are the same log
 * the kernel, the shell and every other program here write for CI to grep, and
 * one vocabulary for machine-readable lines is worth more than a bilingual one.
 * Those log lines are the observable contract: one syscall each, so a tick
 * cannot tear one across another process's output.
 *
 * The editor now has what a person expects from Notepad rather than from a
 * demo: a full path in the title, Ctrl+S to write it, Ctrl+Y for Save As with
 * a real file dialog, Ctrl+O for Open, an overwrite question, and a visible
 * encoding (UTF-8, UTF-16LE with BOM, or ANSI/Latin-1). A file can carry any
 * extension; a bare name still means /tmp/<name>.txt, so `note demo` keeps its
 * old meaning. The prefilled path in a dialog is selected: the first letter
 * replaces it, and Backspace clears it.
 *
 * And with that came a hazard a note never had: holding less than the file
 * holds. A 512-byte buffer could not meet a big source file; a 2048-byte one
 * can. So a document that did not fit says (TRONQUE) on the row a person reads
 * first, and its save is refused. Writing half a file back over a whole one is
 * the one failure an editor is not allowed to have, and it is the kind of
 * failure that looks like success — the store would report a clean write,
 * because it would be telling the truth about the bytes it was given.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "highlight.h"

#define NOTE_DIR         "/tmp/"
#define NOTE_EXT         ".txt"
#define NOTE_PATH_MAX    128            /* a full path, not a 12-byte nickname */
#define NOTE_ENTRY_MAX   64             /* one getdirent name                   */
#define NOTE_LIST_MAX    6              /* files the dialog can show at once    */
#define NOTE_OUT_MAX     (NOTE_DOC_MAX * 2 + 4)
/* One document, in RAM. 2048 because that is what /bin/view already holds, and
 * an editor whose buffer is smaller than its viewer is an editor that cannot
 * open the files it claims to edit. It is *not* the store's limit: TMPFS_FILE_MAX
 * is 4096, so a file too big for this buffer is a real thing, and load() below
 * notices rather than quietly showing half of it. */
#define NOTE_DOC_MAX     2048

/* The frame is the surface a program window paints: 17 rows, and the kernel
 * wraps anything longer than 62 columns. Rows are capped at 56 so a document
 * line can never wrap itself into the next row and eat a row of the layout. */
#define NOTE_ROWS        17
#define NOTE_BODY_ROWS   12
#define NOTE_LINE_MAX    56
/* Worst case, and the reason it grew with the colour: a row of 56 cells can
 * change ink on every cell, and an escape is two bytes that cost no cell — so
 * 3 bytes per column, 168 a row, 12 rows of body, plus title, status, keys and
 * the blanks. NOTE_FRAME_MAX is 3072 with room to spare, and the caps in
 * f_addc()/f_esc() enforce it rather than the arithmetic proving it. */
#define NOTE_FRAME_MAX   3072

/* What the decoder hands a program when Ctrl is held with a letter: the byte
 * that letter names, exactly as every PC keyboard has meant it since the IBM
 * XT. These are the editor's commands, and they are the reason the arrow keys
 * not being on the wire is an inconvenience rather than a blocker. */
#define K_HOME   1    /* Ctrl+A — start of the line          */
#define K_LEFT   2    /* Ctrl+B — one character back         */
#define K_DEL    4    /* Ctrl+D — delete under the caret     */
#define K_END    5    /* Ctrl+E — end of the line            */
#define K_RIGHT  6    /* Ctrl+F — one character forward      */
#define K_BS     8    /* Backspace — delete before the caret */
#define K_TAB    9    /* a literal tab: the one whitespace a decoder
                       * can reach that is not a space       */
#define K_LF    10    /* Enter — break a line at the caret   */
#define K_DOWN  14    /* Ctrl+N — one line down              */
#define K_UP    16    /* Ctrl+P — one line up                */
#define K_QUIT  17    /* Ctrl+Q — close the editor           */
#define K_SAVE  19    /* Ctrl+S — write the document out     */
#define K_OPEN  15    /* Ctrl+O — open a file                */
#define K_SAVEAS 25   /* Ctrl+Y — save as (Ctrl+Shift+S reaches
                       * the wire as Ctrl+S, so this editor has an
                       * honest, reachable second spelling)  */
#define K_ENC   20    /* Ctrl+T — cycle the write encoding   */
#define K_COPY  3     /* Ctrl+C — copy the document to clipboard */
#define K_CUT   24    /* Ctrl+X — cut the document to clipboard  */
#define K_PASTE 22    /* Ctrl+V — paste clipboard into document */

/* One exit code per way this program can end, because the window outlives the
 * process and the "EXIT n" the compositor paints under the last frame is the
 * only thing left saying why it stopped. */
#define NOTE_EXIT_OK      0
#define NOTE_EXIT_SAVE    1   /* a save was asked for and did not happen */
#define NOTE_EXIT_USAGE   2   /* a name that cannot be a file, or an open that failed */
#define NOTE_EXIT_READ    3   /* read(0) answered an error */
#define NOTE_EXIT_LOST    4   /* another window took the keyboard */
#define NOTE_EXIT_DIRTY   7   /* quit with edits nobody saved */

static char doc[NOTE_DOC_MAX];
static unsigned dlen;             /* bytes of document           */
static unsigned dpos;             /* the caret, 0..dlen          */
static unsigned dtop;             /* first document line shown   */
static int dirty;                 /* 1 = the edits are not in the file */
static int truncated;             /* 1 = the file is bigger than doc[] */
static int colour;                /* 1 = this name is source, paint it */
static unsigned nkey;             /* keyword tokens in the document    */

/* One palette index per byte of the document, filled by highlight.h on every
 * repaint. It is a separate array and not a spare field in the character,
 * because a byte of text has no room for a colour and a colour must not cost a
 * byte of text: the document keeps its exact bytes, which is what lets a save
 * write back the file it read plus the keys typed into it and nothing else. */
static unsigned char cls[NOTE_DOC_MAX];

static char path[NOTE_PATH_MAX];
static char line[64];             /* one log line's worth */
static char scratch[4096];
static char frame[NOTE_FRAME_MAX];
static unsigned fn;
static char probe[64];            /* the load() overflow read, see truncated */

/* What a file is made of, and what the dialog is doing. The editor keeps its
text in UTF-8 in RAM; the encoding is only the form it reads from and writes
to the store. UTF-16LE is written with a BOM, as Notepad does; ANSI here means
Latin-1, not a Windows code page, and every character it cannot hold is
replaced with '?' and counted in the log instead of disappearing quietly. */
enum { ENC_UTF8, ENC_UTF16LE, ENC_ANSI };
enum { DLG_NONE, DLG_OPEN, DLG_SAVEAS, DLG_CONFIRM, DLG_DISCARD };

static unsigned char raw[NOTE_DOC_MAX + 1];  /* bytes as the store returned them */
static char outbuf[NOTE_OUT_MAX];            /* bytes as the store will receive them */
static int enc;
static int untitled;
static int dlg_kind, dlg_sel, dlg_n, dlg_fresh;
static char dlg_path[NOTE_PATH_MAX];
static unsigned dlg_len;
static char dlg_files[NOTE_LIST_MAX][NOTE_ENTRY_MAX];
static char dlg_msg[64];
static char pending_path[NOTE_PATH_MAX];
static int pending_enc;
static int last_lossy;

static void draw_dialog(void);
static const char *enc_name(int e);
static void dialog_key(int ch, long pid);

/* The extended-key parser's state, carried across read() calls: an arrow
 * arrives as ESC, '[', then a letter, and the kernel's rings can hand those
 * three bytes over in one read or in three. 0 = typing, 1 = after ESC,
 * 2 = after ESC [, 3 = after ESC [ 3 (Delete's sequence needs its '~'). */
static int esc_state;

/* --- log lines --------------------------------------------------------
 * One line, one write(), the rule every program here follows: a switch cannot
 * happen inside a syscall, so a line written in one call is a line a test can
 * find whole. wcstr.h's appenders cap at 56 bytes, so a path that is somehow
 * longer than its own budget cannot overrun `line` — it gets cut, and the cut
 * is visible in the log as a name that stops short. */
static void say_len(unsigned n)
{
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void say(const char *s)
{
    say_len(wc_app_str(line, 0, s));
}

/* Close a line with the pid that is saying it. Every program in /bin ends its
 * lines this way: a window can hold a finished process and a live one with the
 * same name, and the pid is the only thing that says which wrote this. */
static void say_pid(unsigned n, long pid)
{
    n = wc_app_str(line, n, " pid ");
    n = wc_app_dec(line, n, (unsigned long)pid);
    say_len(n);
}

/* --- the document's geometry ------------------------------------------ */

static unsigned line_start_of(unsigned p)
{
    while (p > 0 && doc[p - 1] != '\n')
        p--;
    return p;
}

static unsigned line_end_of(unsigned p)
{
    unsigned i = p;
    while (i < dlen && doc[i] != '\n')
        i++;
    return i;
}

static unsigned caret_line(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < dpos; i++)
        if (doc[i] == '\n')
            n++;
    return n;
}

static unsigned caret_col(void)
{
    return dpos - line_start_of(dpos);
}

/* Lines in the document: a line is what lies between two newlines, and a file
 * that ends with one has no empty line after it. The same rule /bin/view counts
 * by, so the two programs say one number about the same bytes rather than two
 * that a test would have to reconcile. */
static unsigned doc_lines(void)
{
    unsigned n = 1;

    if (dlen == 0)
        return 0;
    for (unsigned i = 0; i < dlen; i++)
        if (doc[i] == '\n')
            n++;
    return n;
}

/* Keep the caret inside the twelve rows the frame can show. The view follows
 * the cursor rather than the other way round because a document longer than a
 * screen is the normal case, and scrolling a window with the mouse is not
 * something a program can ask the compositor for yet. */
static void reveal_caret(void)
{
    unsigned l = caret_line();

    if (l < dtop)
        dtop = l;
    else if (l >= dtop + NOTE_BODY_ROWS)
        dtop = l - NOTE_BODY_ROWS + 1;
}

/* --- the frame --------------------------------------------------------
 * Built in one buffer and written in one syscall. A row is bounded by
 * NOTE_LINE_MAX so a 512-byte line cannot wrap into the status row, and the
 * whole buffer is bounded, which is what makes those caps facts rather than
 * hopes. */
static unsigned row_len;

static void f_begin(void)
{
    row_len = 0;
}

/* An ink change, in the two bytes the kernel's surface parser eats and the zero
 * cells it counts. Separate from f_addc for exactly that reason: a row whose
 * escapes were charged to its 56-cell budget would be a row that lost the ends
 * of long lines to the highlighter. */
static void f_esc(int a)
{
    if (fn + 2 >= NOTE_FRAME_MAX)
        return;
    frame[fn++] = (char)HL_ESC;
    frame[fn++] = (char)('0' + a);
}

static void f_addc(char c)
{
    if (row_len >= NOTE_LINE_MAX || fn + 1 >= NOTE_FRAME_MAX)
        return;
    frame[fn++] = c;
    row_len++;
}

static void f_add(const char *s)
{
    while (*s)
        f_addc(*s++);
}

static void f_addn(unsigned long v)
{
    char d[24];
    unsigned n = 0;

    if (v == 0)
        d[n++] = '0';
    while (v > 0 && n < sizeof d) {
        d[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0)
        f_addc(d[--n]);
}

static void f_end(void)
{
    if (fn + 1 < NOTE_FRAME_MAX)
        frame[fn++] = '\n';
}

/* What a byte of the document looks like. A NUL would cut the row short and
 * any other control byte has no glyph in the 5x7 font, so both show as the
 * blank they would be anyway; the file's own bytes are never touched, this is
 * only what a human can see. */
static char show_byte(char c)
{
    if (c == '\n')
        return ' ';
    if (c >= 32 || c == '\t')
        return c;
    return ' ';
}

/* One document line, with the caret drawn into it.
 *
 * `cur` carries the pen from cell to cell, so a run of the same ink costs no
 * bytes at all: an escape goes on the wire when the class *changes* and not on
 * every character, which is why a coloured frame is barely larger than the
 * plain one it replaces. It starts at -1 for each row rather than keeping the
 * previous row's value, because the kernel's pen does survive from one write to
 * the next — a row that inherited its first cell's colour from the row above
 * would be showing a colour the classifier never asked for.
 *
 * With `colour` off — any name that is not source — put_byte() is exactly what
 * this function used to do, byte for byte: the same keys, the same caret, and
 * not one escape on the wire. That is not a compatibility note for the .txt
 * tests, it is the proof that highlighting is paint and not structure. */
static int cur;

static void put_byte(unsigned p)
{
    if (colour) {
        int a = cls[p];
        if (a != cur) {
            f_esc(a);
            cur = a;
        }
    }
    f_addc(show_byte(doc[p]));
}

static void f_doc_row(unsigned start, unsigned end, int caret_here)
{
    unsigned p = start;

    cur = -1;
    f_begin();
    while (p < end && (caret_here == 0 || p < dpos))
        put_byte(p++);
    if (caret_here)
        f_addc('|');
    while (p < end)
        put_byte(p++);
    f_end();
}

static void draw(void)
{
    unsigned i, shown, ln;
    int caret_shown;

    if (dlg_kind != DLG_NONE) {
        draw_dialog();
        return;
    }

    /* Repaint means re-decide. The document changed between one frame and the
     * next — that is the only reason an editor repaints — so the classes are
     * recomputed over the whole buffer here rather than kept from the open: a
     * letter typed in front of `int` turns it into `oint`, and a highlighter
     * that still called it a type would be showing what the file used to be.
     * Two thousand bytes of byte-at-a-time scan per keypress is what a machine
     * with no cache to invalidate can afford, and the frame is written once. */
    if (colour)
        nkey = hl_scan(doc, dlen, cls);

    fn = 0;
    f_addc('\f');                     /* a screen, not another line, and not a
                                       * row either: the title goes on row 0 */

    /* Row 0: which file, and whether what is on screen is in it. A truncated
     * document says so here, in the row a person reads first, because the
     * alternative is a file that looks complete. */
    f_begin();
    f_add((wc_lang() ? "NOTEPAD - " : "BLOC-NOTES - "));
    f_add(path);
    if (truncated)
        f_add(dirty ? "  (TRONQUE MODIFIE)" : "  (TRONQUE)");
    else if (dirty)
        f_add("  (MODIFIE)");
    else if (untitled)
        f_add("  (NOUVEAU)");
    else
        f_add("  (SAUVE)");
    f_end();

    f_begin();
    f_end();

    /* Walk to the first line the view shows. */
    for (ln = 0, i = 0; ln < dtop && i < dlen; ln++) {
        while (i < dlen && doc[i] != '\n')
            i++;
        if (i < dlen)
            i++;                      /* step over that newline */
    }

    shown = 0;
    caret_shown = 0;
    while (shown < NOTE_BODY_ROWS && i < dlen) {
        unsigned start = i;
        unsigned here;

        while (i < dlen && doc[i] != '\n')
            i++;
        here = (dpos >= start && dpos <= i);
        f_doc_row(start, i, (int)here);
        if (here)
            caret_shown = 1;
        shown++;
        if (i < dlen)
            i++;
    }

    /* A caret with no line left to sit on: an empty document, or the empty line
     * after a trailing newline. `dpos <= end` above already counts the end of a
     * real line as inside it, so the caret the last row drew is not owed a second
     * row - and drawing one anyway put a stray `|` under the very first character
     * typed into a one-line document. */
    if (!caret_shown && shown < NOTE_BODY_ROWS) {
        f_doc_row(dlen, dlen, 1);
        shown++;
    }

    while (shown < NOTE_BODY_ROWS) {   /* keep every frame exactly 17 rows */
        f_begin();
        f_end();
        shown++;
    }

    f_begin();
    f_end();

    f_begin();
    f_add("LN ");
    f_addn(caret_line() + 1);
    f_add(" COL ");
    f_addn(caret_col() + 1);
    f_add("  ");
    f_addn(dlen);
    f_add(" OCTETS");
    if (colour) {
        /* The same count the viewer's status row carries, from the same scan.
         * On a text file this row is byte for byte what it has always been. */
        f_add("  ");
        f_addn(nkey);
        f_add(" MOTS-CLES");
    }
    f_end();

    f_begin();
    f_add((wc_lang() ? "S:SAVE Y:AS O:OPEN Q:QUIT " : "S:ECRIRE Y:SOUS O:OUVRIR Q:QUITTER "));
    f_add(enc_name(enc));
    f_end();

    wc_write(STDOUT_FILENO, frame, fn);
}

/* --- editing ---------------------------------------------------------- */

static void insert_char(char c)
{
    if (dlen + 1 >= NOTE_DOC_MAX)
        return;                       /* full: the status row already says so */
    for (unsigned p = dlen; p > dpos; p--)
        doc[p] = doc[p - 1];
    doc[dpos++] = c;
    dlen++;
    dirty = 1;
    reveal_caret();
}

static void erase_at(unsigned p)
{
    if (p >= dlen)
        return;
    for (unsigned q = p; q + 1 < dlen; q++)
        doc[q] = doc[q + 1];
    dlen--;
    dirty = 1;
}

/* Up and down keep the column the caret had, clamped to the line it lands on:
 * the reason a cursor can be moved at all is that a document is a flat run of
 * bytes and a line is only where the newlines are. */
static void move_line(int down)
{
    unsigned start = line_start_of(dpos);
    unsigned col = dpos - start;

    if (down) {
        unsigned end = line_end_of(dpos);
        unsigned next, nend;

        if (end >= dlen)
            return;                   /* already the last line */
        next = end + 1;
        nend = line_end_of(next);
        dpos = next + (col < nend - next ? col : nend - next);
    } else {
        unsigned prev, pend;

        if (start == 0)
            return;                   /* already the first line */
        prev = line_start_of(start - 1);
        pend = line_end_of(prev);
        dpos = prev + (col < pend - prev ? col : pend - prev);
    }
    reveal_caret();
}

/* Moving the caret is not an edit: nothing becomes dirty, but the view still
 * has to follow or the caret walks off the twelve rows on screen. */
static void caret_to(unsigned p)
{
    dpos = p;
    reveal_caret();
}

static void obey(int c)
{
    if (c == K_LF || c == K_TAB || (c >= 32 && c < 127)) {
        insert_char((char)c);
        return;
    }
    switch (c) {
    case K_BS:
        if (dpos > 0) {
            erase_at(dpos - 1);
            dpos--;
            reveal_caret();
        }
        return;
    case K_DEL:
        erase_at(dpos);
        return;
    case K_LEFT:
        if (dpos > 0)
            caret_to(dpos - 1);
        return;
    case K_RIGHT:
        if (dpos < dlen)
            caret_to(dpos + 1);
        return;
    case K_HOME:
        caret_to(line_start_of(dpos));
        return;
    case K_END:
        caret_to(line_end_of(dpos));
        return;
    case K_UP:
        move_line(0);
        return;
    case K_DOWN:
        move_line(1);
        return;
    default:
        return;                       /* any other control byte: nothing at all */
    }
}

/* --- the file --------------------------------------------------------- */

/* Compose "/tmp/<name>", adding ".txt" only when the name carries no extension,
 * and refuse anything that is not a readable word.
 *
 * The dot is new and it is the whole difference between "a note" and "a file":
 * `note work.c` has to open the file /bin/copy just put in the store, under the
 * name the person typed, and not the /tmp/work.c.txt a name-forcing editor
 * would have invented. The rules stay tight for it — letters, digits and _ as
 * before, at most one '.', and never first or last — so `..`, `.c` and `a..b`
 * are refused rather than cleverly interpreted. The store is flat and the
 * archive is searched first, so nothing here could actually be fooled; a name
 * that cannot be a traversal is a name a person can read back, and this is the
 * program's own filter rather than the kernel's. */
/* Turn what a person typed into a path the VFS can open. A bare name is still
a note in /tmp and still gets .txt when it has no extension, which is what the
old editor did and what `note demo` promises. A name with a dot keeps its
extension. Anything starting with '/' is a path, used exactly: `/tmp/a.md`
stays `/tmp/a.md`, and `/src/hello.c` can be opened read-only. `..`, empty
components and trailing slashes are refused rather than resolved cleverly:
the flat store has no parent traversal, and pretending otherwise is how an
editor writes outside the directory the user saw. */
/* A path whose parent is a file is impossible, not a request to invent a
 * directory. The store is flat, so this is the one check that catches a typed
 * `/tmp/note.txt/other.md` before it becomes a name no Explorer can show. */
static int parent_is_file(const char *p)
{
    int slash = -1, i;
    char parent[NOTE_PATH_MAX];

    for (i = 0; p[i] != '\0'; i++)
        if (p[i] == '/')
            slash = i;
    if (slash <= 0)
        return 0;
    for (i = 0; i < slash - 1 && i < NOTE_PATH_MAX - 1; i++)
        parent[i] = p[i + 1];       /* no leading slash in the store */
    parent[i] = '\0';
    if (parent[0] == '\0' || wc_streq(parent, "tmp"))
        return 0;                   /* the virtual /tmp root */
    for (uint64_t k = 0; ; k++) {
        struct wc_dirent de;
        if (wc_getdirent(k, &de) < 0)
            break;
        if (de.namelen == (uint64_t)wc_strlen(parent) &&
            wc_streq(de.name, parent) && (de.flags & WC_ENTRY_DIR) == 0)
            return 1;
    }
    return 0;
}

static int resolve_path(const char *name, char *out, int cap)
{
    unsigned long l = wc_strlen(name);
    int n = 0, has_slash = 0, has_dot = 0;

    if (l == 0 || l >= (unsigned long)cap)
        return 0;
    if (name[0] != '/') {
        for (const char *p = NOTE_DIR; *p != '\0' && n < cap - 1; p++)
            out[n++] = *p;
        for (unsigned long i = 0; i < l; i++)
            if (name[i] == '.')
                has_dot = 1;
    } else {
        has_slash = 1;
    }

    for (unsigned long i = 0; i < l; i++) {
        char c = name[i];
        if ((unsigned char)c < 32 || c == 127 || c == '\\')
            return 0;                 /* control bytes and Windows separators */
        if (c == '/' && i > 0 && name[i - 1] == '/')
            return 0;                 /* an empty component */
        if (n >= cap - 1)
            return 0;
        out[n++] = c;
    }
    if (n == 0 || out[n - 1] == '/')
        return 0;

    /* Reject a `.` or `..` component, at the start or after a slash. */
    for (int i = 0; i < n; i++) {
        if (out[i] != '.')
            continue;
        int start = (i == 0 || out[i - 1] == '/');
        int dot2 = (i + 1 < n && out[i + 1] == '.');
        int end1 = (i + 1 == n || out[i + 1] == '/');
        int end2 = (i + 2 == n || out[i + 2] == '/');
        if (start && (end1 || (dot2 && end2)))
            return 0;
    }

    if (!has_slash && !has_dot) {
        for (const char *p = NOTE_EXT; *p != '\0' && n < cap - 1; p++)
            out[n++] = *p;
    }
    out[n] = '\0';
    return n < cap && !parent_is_file(out);
}

static int build_path(const char *name)
{
    return resolve_path(name, path, (int)sizeof path);
}

static const char *enc_name(int e)
{
    return e == ENC_UTF16LE ? "utf-16le" : e == ENC_ANSI ? "latin1" : "utf-8";
}

static const char *enc_label(int e)
{
    return e == ENC_UTF16LE ? "UTF-16 LE (BOM)" :
           e == ENC_ANSI ? "ANSI (Latin-1)" : "UTF-8";
}

static int path_exists(const char *p)
{
    long fd = wc_open(p);
    if (fd < 0)
        return 0;
    wc_close(fd);
    return 1;
}

/* Append one Unicode scalar as UTF-8. The document is UTF-8 in RAM whatever
 * the file encoding is, so both decoders below meet here. A buffer that fills
 * stops the conversion; the caller has already marked the document truncated
 * if that matters for a save. */
static void put_utf8(char *dst, unsigned *n, unsigned cap, unsigned cp)
{
    if (cp < 0x80) {
        if (*n < cap) dst[(*n)++] = (char)cp;
    } else if (cp < 0x800) {
        if (*n + 1 < cap) {
            dst[(*n)++] = (char)(0xC0 | (cp >> 6));
            dst[(*n)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (cp < 0x10000) {
        if (*n + 2 < cap) {
            dst[(*n)++] = (char)(0xE0 | (cp >> 12));
            dst[(*n)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            dst[(*n)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (*n + 3 < cap) {
        dst[(*n)++] = (char)(0xF0 | (cp >> 18));
        dst[(*n)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        dst[(*n)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[(*n)++] = (char)(0x80 | (cp & 0x3F));
    }
}

/* Read one UTF-8 scalar, or -1 for malformed input. Used by the encoder and
 * the validity test; keeping one implementation means a character that loaded
 * as UTF-8 cannot fail to save as UTF-8 for a reason nobody can see. */
static long get_utf8(const char *s, unsigned n, unsigned *used)
{
    unsigned char a = (unsigned char)s[0];

    if (a < 0x80) { *used = 1; return a; }
    if ((a & 0xE0) == 0xC0 && n >= 2 &&
        ((unsigned char)s[1] & 0xC0) == 0x80) {
        *used = 2;
        return ((long)(a & 0x1F) << 6) | ((unsigned char)s[1] & 0x3F);
    }
    if ((a & 0xF0) == 0xE0 && n >= 3 &&
        ((unsigned char)s[1] & 0xC0) == 0x80 &&
        ((unsigned char)s[2] & 0xC0) == 0x80) {
        *used = 3;
        return ((long)(a & 0x0F) << 12) |
               ((long)((unsigned char)s[1] & 0x3F) << 6) |
               ((unsigned char)s[2] & 0x3F);
    }
    if ((a & 0xF8) == 0xF0 && n >= 4 &&
        ((unsigned char)s[1] & 0xC0) == 0x80 &&
        ((unsigned char)s[2] & 0xC0) == 0x80 &&
        ((unsigned char)s[3] & 0xC0) == 0x80) {
        *used = 4;
        return ((long)(a & 0x07) << 18) |
               ((long)((unsigned char)s[1] & 0x3F) << 12) |
               ((long)((unsigned char)s[2] & 0x3F) << 6) |
               ((unsigned char)s[3] & 0x3F);
    }
    return -1;
}

static int valid_utf8(const unsigned char *s, unsigned n)
{
    for (unsigned i = 0; i < n; ) {
        unsigned used;
        long cp = get_utf8((const char *)s + i, n - i, &used);
        if (cp < 0)
            return 0;
        i += used;
    }
    return 1;
}

/* Does this name hold source? Colour goes on the wire only then. A note about a
 * shopping list has no keywords in it, and painting every byte of one in the
 * default ink would put an escape in front of text that means nothing — and
 * would make the plain-text frames the .txt tests already depend on depend on
 * the highlighter as well. */
static int name_is_source(void)
{
    unsigned long l = wc_strlen(path);

    if (l < 2)
        return 0;
    if (path[l - 1] != 'c' && path[l - 1] != 'h')
        return 0;
    return path[l - 2] == '.';
}

/* Read the whole file into the document. Returns 0 when the editor should open
 * (empty or full) and 1 when the store answered something that is not "no such
 * file". */
static void reset_doc(void)
{
    dlen = dpos = dtop = 0;
    dirty = truncated = 0;
    last_lossy = 0;
    enc = ENC_UTF8;
    doc[0] = '\0';
}

/* Is this a UTF-16LE stream with no BOM? A Windows editor can write one, and
 * treating its zero high bytes as real text would show a NUL between every
 * letter. The test is deliberately conservative: every high byte must be
 * zero, which is true of Latin text and false of a normal ASCII file. */
static int looks_utf16le(unsigned n)
{
    if (n < 4 || (n & 1))
        return 0;
    for (unsigned i = 1; i < n; i += 2)
        if (raw[i] != 0)
            return 0;
    return 1;
}

/* Convert the bytes in raw[] into the editor's UTF-8 document. Returns the
 * number of characters that could not be represented (a broken sequence or a
 * NUL in Latin-1), which is a number the log can show instead of a silent
 * replacement. */
static unsigned decode_raw(unsigned rawlen)
{
    unsigned out = 0, lossy = 0;

    if (rawlen >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {
        enc = ENC_UTF16LE;
        for (unsigned i = 2; i + 1 < rawlen; i += 2) {
            unsigned cp = (unsigned)raw[i] | ((unsigned)raw[i + 1] << 8);
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < rawlen) {
                unsigned lo = (unsigned)raw[i + 2] |
                              ((unsigned)raw[i + 3] << 8);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    i += 2;
                } else {
                    cp = '?';
                    lossy++;
                }
            } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                cp = '?';
                lossy++;
            }
            put_utf8(doc, &out, NOTE_DOC_MAX - 1, cp);
        }
    } else if (rawlen >= 3 && raw[0] == 0xEF && raw[1] == 0xBB &&
               raw[2] == 0xBF) {
        enc = ENC_UTF8;
        for (unsigned i = 3; i < rawlen && out < NOTE_DOC_MAX - 1; i++)
            doc[out++] = (char)raw[i];
        if (!valid_utf8((const unsigned char *)doc, out))
            lossy++;
    } else if (looks_utf16le(rawlen)) {
        enc = ENC_UTF16LE;
        for (unsigned i = 0; i + 1 < rawlen; i += 2)
            put_utf8(doc, &out, NOTE_DOC_MAX - 1,
                     (unsigned)raw[i] | ((unsigned)raw[i + 1] << 8));
    } else if (valid_utf8(raw, rawlen)) {
        enc = ENC_UTF8;
        for (unsigned i = 0; i < rawlen && out < NOTE_DOC_MAX - 1; i++)
            doc[out++] = (char)raw[i];
    } else {
        /* The bytes are not valid UTF-8. Latin-1 is the only other encoding
         * this editor can name honestly, and every byte maps to one scalar, so
         * opening the file and saving it back as ANSI preserves it. */
        enc = ENC_ANSI;
        for (unsigned i = 0; i < rawlen; i++) {
            unsigned cp = raw[i];
            if (cp == 0)
                { cp = '?'; lossy++; }
            put_utf8(doc, &out, NOTE_DOC_MAX - 1, cp);
        }
    }
    dlen = out;
    doc[dlen] = '\0';
    return lossy;
}

/* Read a file into the document. Returns 0 when the editor should open (empty
 * or full) and 1 when the store answered something that is not "no such file". */
static int load(long pid)
{
    long fd;
    unsigned rawlen = 0;
    unsigned long extra = 0;

    fd = wc_open(path);

    /* WC_* macros are already negative (wcabi.h), so the number the kernel
     * hands back for "no such file" is WC_ENOENT itself and not its negation —
     * the difference between opening an empty buffer to write a new note and
     * quitting with an error on a first-time filename. */
    if (fd == WC_ENOENT) {
        unsigned n = wc_app_str(line, 0, "note: no file at ");
        n = wc_app_str(line, n, path);
        n = wc_app_str(line, n, " yet, a new one");
        say_pid(n, pid);
        return 0;
    }
    if (fd < 0) {
        unsigned n = wc_app_str(line, 0, "note: cannot open ");
        n = wc_app_str(line, n, path);
        n = wc_app_str(line, n, ", error ");
        n = wc_app_signed(line, n, fd);
        say_pid(n, pid);
        return 1;
    }

    while (rawlen + 1 < NOTE_DOC_MAX) {
        long got = wc_read(fd, raw + rawlen, NOTE_DOC_MAX - 1 - rawlen);
        if (got <= 0)
            break;
        rawlen += (unsigned)got;
    }

    /* A buffer that filled up is not a file that ended. Read on and count what
     * is left: the difference between "loaded 2047 bytes" and "2047 of 2400" is
     * the difference between an editor and a lie, and it is the second number
     * that makes the refusal in save_file() mean something to whoever reads
     * this log afterwards. */
    if (rawlen + 1 >= NOTE_DOC_MAX) {
        long more;

        while ((more = wc_read(fd, probe, sizeof probe)) > 0)
            extra += (unsigned long)more;
        if (more < 0) {
            wc_close(fd);
            unsigned n = wc_app_str(line, 0, "note: read failed on ");
            n = wc_app_str(line, n, path);
            n = wc_app_str(line, n, ", error ");
            n = wc_app_signed(line, n, more);
            say_pid(n, pid);
            return 1;
        }
    }
    wc_close(fd);
    last_lossy = (int)decode_raw(rawlen);

    {
        unsigned n = wc_app_str(line, 0, "note: loaded ");
        n = wc_app_dec(line, n, dlen);
        n = wc_app_str(line, n, " bytes from ");
        n = wc_app_str(line, n, path);
        say_pid(n, pid);
    }
    {
        unsigned n = wc_app_str(line, 0, "note: encoding ");
        n = wc_app_str(line, n, enc_name(enc));
        say_pid(n, pid);
    }
    if (last_lossy > 0) {
        unsigned n = wc_app_str(line, 0, "note: lossy ");
        n = wc_app_dec(line, n, (unsigned long)last_lossy);
        n = wc_app_str(line, n, " characters on load");
        say_pid(n, pid);
    }
    if (extra > 0) {
        unsigned n;

        truncated = 1;
        n = wc_app_str(line, 0, "note: truncated ");
        n = wc_app_dec(line, n, dlen);
        n = wc_app_str(line, n, " of ");
        n = wc_app_dec(line, n, dlen + extra);
        n = wc_app_str(line, n, " bytes");
        say_pid(n, pid);
    }
    /* The document as it came out of the store, before anybody typed a key.
     * /bin/copy prints the same number for the same bytes from the other side
     * of the archive boundary, and a test can put the two next to each other. */
    {
        unsigned n = wc_app_str(line, 0, "note: digest 0x");
        n = wc_app_hex(line, n, wc_fnv1a(doc, dlen));
        say_pid(n, pid);
    }
    return 0;
}

/* Encode the UTF-8 document into the file's bytes. This is the only place a
 * character can be lost, so it returns the count: ANSI is Latin-1 and writes
 * '?' for anything above U+00FF; UTF-16LE writes a BOM and real surrogate
 * pairs. A buffer that overflows stops; the caller refuses the save rather
 * than writing a prefix, because half a document is not a saved document. */
static unsigned encode_doc(int e, int *lossy)
{
    unsigned n = 0;

    if (e == ENC_UTF16LE) {
        outbuf[n++] = (char)0xFF;
        outbuf[n++] = (char)0xFE;
    }
    for (unsigned i = 0; i < dlen; ) {
        unsigned used = 0;
        long cp = get_utf8(doc + i, dlen - i, &used);

        if (cp < 0) {
            cp = '?';
            used = 1;
            (*lossy)++;
        }
        if (e == ENC_UTF8) {
            if (n + used > NOTE_OUT_MAX)
                return NOTE_OUT_MAX + 1;
            for (unsigned k = 0; k < used; k++)
                outbuf[n++] = doc[i + k];
        } else if (e == ENC_ANSI) {
            if (cp > 0xFF) {
                cp = '?';
                (*lossy)++;
            }
            if (n + 1 > NOTE_OUT_MAX)
                return NOTE_OUT_MAX + 1;
            outbuf[n++] = (char)cp;
        } else {
            if (cp > 0xFFFF) {
                unsigned v = (unsigned)cp - 0x10000;
                if (n + 4 > NOTE_OUT_MAX)
                    return NOTE_OUT_MAX + 1;
                outbuf[n++] = (char)(0xD8 | (v >> 18));
                outbuf[n++] = (char)((v >> 10) & 0xFF);
                outbuf[n++] = (char)(0xDC | ((v >> 8) & 0x03));
                outbuf[n++] = (char)(v & 0xFF);
            } else {
                if (n + 2 > NOTE_OUT_MAX)
                    return NOTE_OUT_MAX + 1;
                outbuf[n++] = (char)((unsigned)cp & 0xFF);
                outbuf[n++] = (char)(((unsigned)cp >> 8) & 0xFF);
            }
        }
        i += used;
    }
    return n;
}

static int save_to(long pid, const char *target, int use_enc)
{
    long fd;
    long wrote;
    unsigned n, olen;
    int lossy = 0;

    /* The one thing an editor must never do. Half a file written back over a
     * whole one is not a save with a bug in it, it is a deletion wearing the
     * face of success — and the store would report it as a clean write, because
     * it would be telling the truth about the bytes it was handed. So the
     * document that is not the whole file does not go into the file, and the
     * answer is said out loud. The caller keeps running: what is on screen is
     * still worth reading, and Ctrl+Q will still report the edits as unsaved. */
    if (truncated) {
        n = wc_app_str(line, 0, "note: refused to save a truncated document");
        say_pid(n, pid);
        return 0;
    }

    olen = encode_doc(use_enc, &lossy);
    if (olen > 4096 || olen > NOTE_OUT_MAX) {
        n = wc_app_str(line, 0, "note: encoding too large to save");
        say_pid(n, pid);
        return 1;
    }
    if (lossy > 0) {
        n = wc_app_str(line, 0, "note: lossy ");
        n = wc_app_dec(line, n, (unsigned long)lossy);
        n = wc_app_str(line, n, " characters on save");
        say_pid(n, pid);
    }

    fd = wc_open_flags(target, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) {
        n = wc_app_str(line, 0, "note: open to write failed on ");
        n = wc_app_str(line, n, target);
        n = wc_app_str(line, n, ", error ");
        n = wc_app_signed(line, n, fd);
        say_pid(n, pid);
        return 1;
    }

    wrote = wc_write(fd, outbuf, olen);
    wc_close(fd);

    if (wrote != (long)olen) {
        n = wc_app_str(line, 0, "note: wrote ");
        n = wc_app_dec(line, n, (unsigned long)(wrote < 0 ? 0 : wrote));
        n = wc_app_str(line, n, " of ");
        n = wc_app_dec(line, n, olen);
        n = wc_app_str(line, n, " bytes");
        say_pid(n, pid);
        return 1;
    }

    /* The title follows the file that was really written, even after Save As. */
    {
        int i = 0;
        while (target[i] != '\0' && i < NOTE_PATH_MAX - 1) {
            path[i] = target[i];
            i++;
        }
        path[i] = '\0';
    }
    enc = use_enc;
    untitled = 0;
    dirty = 0;
    /* The count here is what the store reported back rather than what the
     * program holds, so "saved" is the file's word and not the program's hope. */
    n = wc_app_str(line, 0, "note: saved ");
    n = wc_app_dec(line, n, olen);
    n = wc_app_str(line, n, " bytes to ");
    n = wc_app_str(line, n, path);
    say_pid(n, pid);
    /* And the bytes behind the count. A length can be matched by the wrong
     * content; this number, printed by /bin/copy over the file read back from
     * another process, cannot be matched by a document that lost one. */
    {
        unsigned m = wc_app_str(line, 0, "note: digest 0x");
        m = wc_app_hex(line, m, wc_fnv1a(doc, dlen));
        say_pid(m, pid);
    }
    return 0;
}

static int save_file(long pid)
{
    return save_to(pid, path, enc);
}

/* --- the file dialog --------------------------------------------------
 * A real second screen in the same window, not a prompt printed over the
text: it lists /tmp, takes a full path, shows the encoding it will write, and
*asks before replacing a file. It is keyboard-driven because a program window
has no mouse hit test it can call; every key it uses is one the decoder sends. */
static void copy_text(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src[i] != '\0' && i < cap - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void msg_set(const char *s)
{
    copy_text(dlg_msg, (int)sizeof dlg_msg, s);
}

static void dialog_collect(void)
{
    dlg_n = 0;
    for (uint64_t i = 0; ; i++) {
        struct wc_dirent de;
        const char *name;
        int nested = 0;

        if (wc_getdirent(i, &de) < 0)
            break;
        if (de.namelen < 5 || de.name[0] != 't' || de.name[1] != 'm' ||
            de.name[2] != 'p' || de.name[3] != '/')
            continue;
        if ((de.flags & WC_ENTRY_DIR) != 0)
            continue;
        name = de.name + 4;
        for (const char *p = name; *p != '\0'; p++)
            if (*p == '/')
                { nested = 1; break; }
        if (nested || dlg_n >= NOTE_LIST_MAX)
            continue;
        {
            int k = 0;
            while (name[k] != '\0' && k < NOTE_ENTRY_MAX - 1) {
                dlg_files[dlg_n][k] = name[k];
                k++;
            }
            dlg_files[dlg_n][k] = '\0';
            dlg_n++;
        }
    }
}

static void dialog_open(int kind, long pid)
{
    dlg_kind = kind;
    dlg_sel = 0;
    dlg_fresh = 1;                 /* the prefilled path is a selection: a
                                    * letter replaces it, as Save As does */
    dlg_msg[0] = '\0';
    dialog_collect();
    if (kind == DLG_SAVEAS) {
        copy_text(dlg_path, (int)sizeof dlg_path,
                  untitled ? "/tmp/sans_titre.txt" : path);
        dlg_len = (unsigned)wc_strlen(dlg_path);
        say_pid(wc_app_str(line, 0, "note: save as dialog"), pid);
    } else {
        copy_text(dlg_path, (int)sizeof dlg_path, path);
        dlg_len = (unsigned)wc_strlen(dlg_path);
        say_pid(wc_app_str(line, 0, "note: open dialog"), pid);
    }
}

static void dialog_close(void)
{
    dlg_kind = DLG_NONE;
    dlg_msg[0] = '\0';
}

static void dialog_open_file(long pid)
{
    char target[NOTE_PATH_MAX];

    if (!resolve_path(dlg_path, target, (int)sizeof target)) {
        msg_set("Chemin invalide");
        return;
    }
    if (!path_exists(target)) {
        msg_set((wc_lang() ? "File not found" : "Fichier introuvable"));
        say_pid(wc_app_str(line, 0, "note: open missing"), pid);
        return;
    }
    if (dirty) {
        copy_text(pending_path, (int)sizeof pending_path, target);
        dlg_kind = DLG_DISCARD;
        say_pid(wc_app_str(line, 0, "note: discard confirm"), pid);
        return;
    }
    char old_path[NOTE_PATH_MAX];
    copy_text(old_path, (int)sizeof old_path, path);
    copy_text(path, (int)sizeof path, target);
    reset_doc();
    colour = name_is_source();
    if (load(pid) != 0) {
        copy_text(path, (int)sizeof path, old_path);
        colour = name_is_source();
        msg_set("Ouverture impossible");
        return;
    }
    dialog_close();
}

static void dialog_commit(long pid)
{
    char target[NOTE_PATH_MAX];

    if (!resolve_path(dlg_path, target, (int)sizeof target)) {
        msg_set("Chemin invalide");
        say_pid(wc_app_str(line, 0, "note: invalid path"), pid);
        return;
    }

    if (dlg_kind == DLG_OPEN) {
        dialog_open_file(pid);
        return;
    }

    if (path_exists(target) && wc_streq(target, path) == 0) {
        copy_text(pending_path, (int)sizeof pending_path, target);
        pending_enc = enc;
        dlg_kind = DLG_CONFIRM;
        say_pid(wc_app_str(line, 0, "note: overwrite confirm"), pid);
        return;
    }

    if (save_to(pid, target, enc) != 0) {
        msg_set("Enregistrement impossible");
        return;
    }
    dialog_close();
}

static void dialog_key(int ch, long pid)
{
    if (dlg_kind == DLG_CONFIRM || dlg_kind == DLG_DISCARD) {
        if (ch == '\n' || ch == 'y' || ch == 'Y') {
            if (dlg_kind == DLG_CONFIRM) {
                if (save_to(pid, pending_path, pending_enc) == 0)
                    dialog_close();
                else
                    dlg_kind = DLG_SAVEAS;
            } else {
                copy_text(path, (int)sizeof path, pending_path);
                reset_doc();
                colour = name_is_source();
                if (load(pid) == 0)
                    dialog_close();
                else
                    dlg_kind = DLG_OPEN;
            }
            return;
        }
        if (ch == 27 || ch == 'n' || ch == 'N') {
            dlg_kind = dlg_kind == DLG_DISCARD ? DLG_OPEN : DLG_SAVEAS;
            dlg_msg[0] = '\0';
            say_pid(wc_app_str(line, 0, "note: overwrite cancelled"), pid);
            return;
        }
        return;
    }

    if (ch == 27) {
        dialog_close();
        say_pid(wc_app_str(line, 0, "note: dialog cancelled"), pid);
        return;
    }
    if (ch == '\t' && dlg_kind == DLG_SAVEAS) {
        enc = (enc + 1) % 3;
        dlg_msg[0] = '\0';
        {
            unsigned n = wc_app_str(line, 0, "note: encoding ");
            n = wc_app_str(line, n, enc_name(enc));
            say_pid(n, pid);
        }
        return;
    }
    if (ch == '\n') {
        dialog_commit(pid);
        return;
    }
    if (ch == K_UP || ch == K_DOWN) {
        if (dlg_n > 0) {
            if (ch == K_UP)
                dlg_sel = dlg_sel > 0 ? dlg_sel - 1 : dlg_n - 1;
            else
                dlg_sel = dlg_sel + 1 < dlg_n ? dlg_sel + 1 : 0;
            {
                int i = 0;
                for (const char *p = "/tmp/"; *p; p++)
                    dlg_path[i++] = *p;
                for (const char *p = dlg_files[dlg_sel]; *p && i < NOTE_PATH_MAX - 1; p++)
                    dlg_path[i++] = *p;
                dlg_path[i] = '\0';
                dlg_len = (unsigned)i;
                dlg_fresh = 0;
            }
        }
        return;
    }
    if (ch == '\b') {
        if (dlg_fresh) {
            dlg_len = 0;
            dlg_path[0] = '\0';
            dlg_fresh = 0;
        } else if (dlg_len > 0) {
            dlg_path[--dlg_len] = '\0';
        }
        dlg_msg[0] = '\0';
        return;
    }
    if (ch >= 32 && ch < 127 && dlg_len < NOTE_PATH_MAX - 1) {
        if (dlg_fresh) {
            dlg_len = 0;
            dlg_path[0] = '\0';
            dlg_fresh = 0;
        }
        dlg_path[dlg_len++] = (char)ch;
        dlg_path[dlg_len] = '\0';
        dlg_msg[0] = '\0';
    }
}

static void dialog_row_path(void)
{
    unsigned start = 0;

    f_begin();
    f_add("> ");
    if (dlg_len > 49) {
        f_add("...");
        start = dlg_len - 46;
    }
    for (unsigned i = start; i < dlg_len; i++)
        f_addc(dlg_path[i]);
    f_addc('|');
    f_end();
}

static void draw_dialog(void)
{
    fn = 0;
    f_addc('\f');

    f_begin();
    f_add(dlg_kind == DLG_OPEN ? (wc_lang() ? "NOTEPAD - OPEN" : "BLOC-NOTES - OUVRIR") :
          dlg_kind == DLG_SAVEAS ? (wc_lang() ? "NOTEPAD - SAVE AS" : "BLOC-NOTES - ENREGISTRER SOUS") :
          dlg_kind == DLG_DISCARD ? (wc_lang() ? "NOTEPAD - CHANGES" : "BLOC-NOTES - MODIFICATIONS") :
          (wc_lang() ? "NOTEPAD - CONFIRM" : "BLOC-NOTES - CONFIRMER"));
    f_end();
    f_begin();
    f_end();

    if (dlg_kind == DLG_CONFIRM || dlg_kind == DLG_DISCARD) {
        f_begin();
        f_add(dlg_kind == DLG_CONFIRM ? (wc_lang() ? "FILE ALREADY EXISTS:" : "CE FICHIER EXISTE DEJA :") :
              "MODIFICATIONS NON ENREGISTREES :");
        f_end();
        f_begin();
        f_add(dlg_kind == DLG_CONFIRM ? pending_path : (wc_lang() ? "Open another file?" : "Ouvrir un autre fichier ?"));
        f_end();
        f_begin();
        f_end();
        f_begin();
        f_add(dlg_kind == DLG_CONFIRM ? "LE REMPLACER ?" : "CONTINUER SANS ENREGISTRER ?");
        f_end();
        f_begin();
        f_end();
        f_begin();
        f_add("ENTREE OU Y : OUI    ECHAP OU N : NON");
        f_end();
        for (int r = 8; r < NOTE_ROWS; r++) {
            f_begin();
            f_end();
        }
        wc_write(STDOUT_FILENO, frame, fn);
        return;
    }

    f_begin();
    f_add("CHEMIN COMPLET - ENTREE POUR VALIDER");
    f_end();
    dialog_row_path();
    f_begin();
    f_add("ENCODAGE : ");
    f_add(enc_label(enc));
    if (dlg_kind == DLG_SAVEAS)
        f_add("   TAB CHANGER");
    f_end();
    f_begin();
    f_end();
    f_begin();
    f_add((wc_lang() ? "FILES IN /TMP" : "FICHIERS DE /TMP"));
    f_end();

    for (int i = 0; i < NOTE_LIST_MAX; i++) {
        f_begin();
        if (i < dlg_n) {
            f_addc(i == dlg_sel ? '>' : ' ');
            f_addc(' ');
            f_add(dlg_files[i]);
        }
        f_end();
    }
    f_begin();
    f_end();
    f_begin();
    f_add(dlg_msg[0] ? dlg_msg : "ENTREE VALIDER   ECHAP ANNULER");
    f_end();
    f_begin();
    f_end();
    f_begin();
    f_add((wc_lang() ? "CTRL+S SAVE  CTRL+Y AS  CTRL+O OPEN  CTRL+Q" : "CTRL+S ECRIRE  CTRL+Y SOUS  CTRL+O OUVRIR  CTRL+Q"));
    f_end();
    wc_write(STDOUT_FILENO, frame, fn);
}

void _start(int argc, char **argv)
{
    long me = wc_getpid();
    int quit;

    reset_doc();
    if (argc >= 2) {
        if (!build_path(argv[1])) {
            unsigned n = wc_app_str(line, 0, "note: bad path ");
            n = wc_app_bytes(line, n, argv[1], wc_strnlen(argv[1], 32));
            say_len(n);
            say("note: use a name or an absolute path");
            wc_exit(NOTE_EXIT_USAGE);
        }
        untitled = 0;
    } else {
        copy_text(path, (int)sizeof path, "/tmp/sans_titre.txt");
        untitled = 1;
    }
    colour = name_is_source();

    if (argc >= 2 && load(me) != 0)
        wc_exit(NOTE_EXIT_USAGE);

    reveal_caret();
    draw();
    if (colour) {
        /* Said after the first frame, because the first frame is what computed
         * it: the count and the colours a test is about to grep came out of the
         * same scan of the same bytes. */
        unsigned n = wc_app_str(line, 0, "note: highlighted ");
        n = wc_app_dec(line, n, nkey);
        n = wc_app_str(line, n, " keywords in ");
        n = wc_app_dec(line, n, doc_lines());
        n = wc_app_str(line, n, " lines");
        say_pid(n, me);
    }
    {
        unsigned n = wc_app_str(line, 0, "note: editing ");
        n = wc_app_str(line, n, path);
        say_pid(n, me);
    }

    for (;;) {
        char chunk[32];
        long got = wc_read(STDIN_FILENO, chunk, sizeof chunk);

        if (got < 0) {
            unsigned n = wc_app_str(line, 0, "note: keyboard read failed ");
            n = wc_app_signed(line, n, got);
            say_pid(n, me);
            wc_exit(NOTE_EXIT_READ);
        }
        if (got == 0) {
            /* Zero bytes back from a blocked read means the window manager no
             * longer says this program is the one on top, so the keys belong to
             * somebody else now. Stop rather than take them back. */
            say_pid(wc_app_str(line, 0, "note: lost the keyboard"), me);
            wc_exit(NOTE_EXIT_LOST);
        }

        quit = 0;
        for (long i = 0; i < got; i++) {
            int c = (unsigned char)chunk[i];

            /* In a dialog ESC means cancel immediately. While editing it is the
             * first byte of an arrow sequence and must be collected. */
            if (dlg_kind != DLG_NONE && c == 0x1b) {
                esc_state = 0;
                dialog_key(27, me);
                continue;
            }

            /* The arrows, spelled the way keyboard.c's kb_extended() spells
             * them. Nothing between the ESC and its final letter is ever typed
             * into the document: a sequence is either completed or spent. */
            if (esc_state != 0) {
                int state = esc_state;
                int key = 0;

                esc_state = 0;
                if (state == 1) {
                    if (c == '[')
                        esc_state = 2;
                    continue;
                }
                if (state == 2) {
                    switch (c) {
                    case 'A': key = K_UP; break;
                    case 'B': key = K_DOWN; break;
                    case 'C': key = K_RIGHT; break;
                    case 'D': key = K_LEFT; break;
                    case 'H': key = K_HOME; break;
                    case 'F': key = K_END; break;
                    case '3': esc_state = 3; break;
                    case '5':
                    case '6': esc_state = 4; break;
                    default: break;
                    }
                    if (key != 0) {
                        if (dlg_kind != DLG_NONE)
                            dialog_key(key, me);
                        else
                            obey(key);
                    }
                    continue;
                }
                if (state == 3) {
                    if (c == '~') {
                        if (dlg_kind != DLG_NONE)
                            dialog_key(K_DEL, me);
                        else
                            obey(K_DEL);
                    }
                    continue;
                }
                continue;         /* state 4: Page Up/Down, nowhere to go here */
            }
            if (c == 0x1b) {
                esc_state = 1;
                continue;
            }

            if (dlg_kind != DLG_NONE) {
                if (c == K_QUIT) {
                    quit = 1;
                    break;
                }
                if (c != K_SAVE)
                    dialog_key(c, me);
                continue;
            }

            if (c == K_SAVE) {
                if (untitled)
                    dialog_open(DLG_SAVEAS, me);
                else if (save_file(me) != 0)
                    wc_exit(NOTE_EXIT_SAVE);
                continue;
            }
            if (c == K_SAVEAS) {
                dialog_open(DLG_SAVEAS, me);
                continue;
            }
            if (c == K_OPEN) {
                dialog_open(DLG_OPEN, me);
                continue;
            }
            if (c == K_ENC) {
                enc = (enc + 1) % 3;
                {
                    unsigned n = wc_app_str(line, 0, "note: encoding ");
                    n = wc_app_str(line, n, enc_name(enc));
                    say_pid(n, me);
                }
                continue;
            }
            if (c == K_COPY) {
                wc_clipboard_set(doc, dlen);
                say_pid(wc_app_str(line, 0, "note: copied"), me);
                continue;
            }
            if (c == K_CUT) {
                wc_clipboard_set(doc, dlen);
                dlen = 0; doc[0] = '\0'; dirty = 1;
                say_pid(wc_app_str(line, 0, "note: cut"), me);
                continue;
            }
            if (c == K_PASTE) {
                long got = wc_clipboard_get(scratch, sizeof scratch - 1);
                if (got > 0) {
                    scratch[got] = '\0';
                    /* append to document */
                    for (long i = 0; i < got && dlen + 1 < NOTE_DOC_MAX; i++)
                        doc[dlen++] = scratch[i];
                    doc[dlen] = '\0';
                    dirty = 1;
                }
                say_pid(wc_app_str(line, 0, "note: pasted"), me);
                continue;
            }
            if (c == K_QUIT) {
                quit = 1;
                break;
            }
            obey(c);
        }

        if (quit) {
            if (dirty) {
                unsigned n = wc_app_str(line, 0, "note: quit with ");
                n = wc_app_dec(line, n, dlen);
                n = wc_app_str(line, n, " unsaved bytes");
                say_pid(n, me);
                wc_exit(NOTE_EXIT_DIRTY);
            }
            say_pid(wc_app_str(line, 0, "note: quit"), me);
            wc_exit(NOTE_EXIT_OK);
        }

        draw();
    }
}
