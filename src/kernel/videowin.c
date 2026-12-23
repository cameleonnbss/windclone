/* WindClone — Lecteur vidéo.
 *
 * Lists the real video files of /Vidéos (and /Videos) through the VFS and
 * launches /bin/vidplay in its own program window with the selected file.
 * Subtitles (.srt), speed (0.5x / 1x / 2x) and fast-forward (+5 s) live in
 * vidplay_embed.c: keys 1, 2, 3 and T while the player is focused.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "videowin.h"
#include "gfx.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "shell.h"

#define VW_MAX 16
struct vid_item { char name[64]; char path[112]; };
static struct vid_item items[VW_MAX];
static int count;
static int sel;
static int active;
static char note[96];

#define C_INK    gfx_rgb(0x1A, 0x1A, 0x1A)
#define C_MUTED  gfx_rgb(0x5C, 0x5C, 0x5C)
#define C_ACCENT gfx_rgb(0x00, 0x67, 0xC0)
#define C_CARD   gfx_rgb(0xFF, 0xFF, 0xFF)
#define C_EDGE   gfx_rgb(0xDD, 0xE1, 0xE6)
#define C_SOFT   gfx_rgb(0xF3, 0xF6, 0xFA)

static void text(int x, int y, const char *s, uint32_t c) { gfx_text_ui(x, y, s, c); }
static int in_rect(int px, int py, int rx, int ry, int rw, int rh)
{
    return px >= rx && px < rx + rw && py >= ry && py < ry + rh;
}
static int ends_ci(const char *s, const char *ext)
{
    int sl = 0, el = 0;
    while (s[sl]) sl++;
    while (ext[el]) el++;
    if (el > sl) return 0;
    for (int i = 0; i < el; i++) {
        char a = s[sl - el + i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}
static void copy_n(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void scan(void)
{
    static const char *const dirs[] = { "Vidéos/", "Videos/", "videos/", "Videos\\" };
    count = 0;
    struct wc_dirent de;
    for (int d = 0; d < 4 && count < VW_MAX; d++) {
        int dl = (int)strlen(dirs[d]);
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && count < VW_MAX; i++) {
            if ((de.flags & WC_ENTRY_DIR) != 0) continue;
            const char *n = de.name;
            int ok = 1;
            for (int k = 0; k < dl; k++)
                if (n[k] != dirs[d][k]) { ok = 0; break; }
            if (!ok || !n[dl]) continue;
            const char *rest = n + dl;
            int nested = 0;
            for (const char *p = rest; *p; p++) if (*p == '/') nested = 1;
            if (nested) continue;
            if (!(ends_ci(rest, ".avi") || ends_ci(rest, ".mp4") || ends_ci(rest, ".mkv") ||
                  ends_ci(rest, ".mov") || ends_ci(rest, ".mjpeg") || ends_ci(rest, ".mpg") ||
                  ends_ci(rest, ".webm"))) continue;
            int dup = 0;
            for (int q = 0; q < count; q++)
                if (strcmp(items[q].name, rest) == 0) { dup = 1; break; }
            if (dup) continue;
            copy_n(items[count].name, (int)sizeof items[count].name, rest);
            char full[112]; int fn = 0;
            full[fn++] = '/';
            for (int k = 0; n[k] && fn < 110; k++) full[fn++] = n[k];
            full[fn] = '\0';
            copy_n(items[count].path, (int)sizeof items[count].path, full);
            count++;
        }
    }
    if (sel >= count) sel = count > 0 ? count - 1 : 0;
    serial_write("video: found ");
    serial_write_dec((uint64_t)count);
    serial_write(" videos\n");
}

static void launch(void)
{
    if (count <= 0 || sel < 0 || sel >= count) {
        serial_write("video: no file selected\n");
        return;
    }
    char cmd[160]; int n = 0;
    const char *bin = "vidplay ";
    while (*bin && n < 150) cmd[n++] = *bin++;
    for (int i = 0; items[sel].path[i] && n < 156; i++) cmd[n++] = items[sel].path[i];
    cmd[n] = '\0';
    serial_write("video: launch ");
    serial_write(items[sel].path);
    serial_write("\n");
    copy_n(note, (int)sizeof note, "Lecture lancee : ");
    int nl = (int)strlen(note);
    for (int i = 0; items[sel].name[i] && nl < 92; i++) note[nl++] = items[sel].name[i];
    note[nl] = '\0';
    shell_exec_line(cmd);
}

void videowin_open(void)
{
    active = 1;
    note[0] = '\0';
    scan();
    serial_write("video: opened\n");
}
int videowin_active(void) { return active; }
void videowin_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("video: closed\n");
}

void videowin_click(int mx, int my, int x, int y, int w, int h)
{
    (void)w; (void)h;
    if (!active) return;
    int cx = mx - x, cy = my - y;
    if (in_rect(cx, cy, 24, 16, 140, 36)) { launch(); return; }
    if (in_rect(cx, cy, 176, 16, 130, 36)) {
        scan();
        note[0] = '\0';
        serial_write("video: refreshed\n");
        return;
    }
    if (cy >= 68 && cy < 348) {
        int row = (cy - 68) / 40;
        if (row >= 0 && row < count) {
            sel = row;
            serial_write("video: selected ");
            serial_write(items[sel].name);
            serial_write("\n");
        }
    }
}

void videowin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q') { videowin_close(); return; }
    if (ch == '\n' || ch == ' ' || ch == 'l' || ch == 'L') { launch(); return; }
    if (ch == 'r' || ch == 'R') { scan(); return; }
    if (ch == 'j' || ch == 'J') {
        if (sel + 1 < count) sel++;
        if (count > 0) {
            serial_write("video: selected ");
            serial_write(items[sel].name);
            serial_write("\n");
        }
        return;
    }
    if (ch == 'k' || ch == 'K') {
        if (sel > 0) sel--;
        if (count > 0) {
            serial_write("video: selected ");
            serial_write(items[sel].name);
            serial_write("\n");
        }
        return;
    }
}

void videowin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, C_SOFT);
    text(x + 24, y + 10, "Lecteur vidéo", C_INK);
    text(x + 24, y + 28, "Sous-titres .srt automatiques, vitesse 0.5x/1x/2x et avance +5 s dans le lecteur.", C_MUTED);
    gfx_round_rect(x + 24, y + 50, 140, 36, 8, C_ACCENT);
    text(x + 68, y + 61, "Lire", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_round_rect(x + 176, y + 50, 130, 36, 8, C_EDGE);
    gfx_round_rect(x + 177, y + 51, 128, 34, 7, C_CARD);
    text(x + 204, y + 61, "Actualiser", C_INK);

    if (count == 0) {
        text(x + 24, y + 108, "Aucune vidéo dans /Vidéos.", C_MUTED);
        return;
    }
    for (int i = 0; i < count && i < 7; i++) {
        int ry = y + 100 + i * 40;
        int s = i == sel;
        gfx_round_rect(x + 24, ry, 570, 34, 8, s ? C_ACCENT : C_EDGE);
        if (!s) gfx_round_rect(x + 25, ry + 1, 568, 32, 7, C_CARD);
        text(x + 38, ry + 10, items[i].name, s ? gfx_rgb(0xFF, 0xFF, 0xFF) : C_INK);
    }
    if (note[0]) text(x + 24, y + h - 46, note, C_ACCENT);
    text(x + 24, y + h - 24,
         "Entrée : lire  J/K : fichier  R : actualiser  Q : fermer  |  Lecteur : 1=0.5x  2=1x  3=2x  T=+5s",
         C_MUTED);
}
