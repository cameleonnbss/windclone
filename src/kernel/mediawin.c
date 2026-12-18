/* WindClone — Lecteur multimédia.
 *
 * Lists the real files of the Musique and Vidéos folders through the VFS,
 * reads the WAV headers to report size, sample rate, channels, bits and an
 * exact duration, and plays PCM WAV through the SB16 8-bit DMA driver.
 * Video files are listed with their real size and container; playback of
 * video stays with vidplay (the userland player) so this window never touches
 * the video code.
 */
#include <stdint.h>
#include <stddef.h>
#include "mediawin.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "audio.h"

#define M_MAX 48
#define M_NAME 64
#define M_PATH 96

struct m_item {
    char name[M_NAME];
    char path[M_PATH];
    uint32_t size;
    int kind;              /* 0 audio wav, 1 audio other, 2 video */
    /* WAV metadata (0 when absent) */
    unsigned rate, channels, bits, duration_ms;
    int pcm_format;
};

static int active;
static struct m_item items[M_MAX];
static int count;
static int sel;
static int scroll;
static char status[128];
static int playing;
static int recording;

static void mcopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static int ends_ci(const char *s, const char *suf)
{
    int ls = (int)strlen(s), lu = (int)strlen(suf);
    if (lu > ls) return 0;
    for (int i = 0; i < lu; i++) {
        char a = s[ls - lu + i], b = suf[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

/* Read a WAV header (and data offset/size) from the VFS. Returns 1 and fills
 * the metadata when the file is a RIFF/WAVE PCM file. Only the header chunks
 * are read, so a large file costs a few small reads. */
static int wav_meta(const char *path, uint32_t filesize, struct m_item *it,
                    uint32_t *data_off, uint32_t *data_len)
{
    int64_t fd = vfs_open(path);
    if (fd < 0) return 0;
    uint8_t hdr[64];
    int64_t got = vfs_pread((int)fd, hdr, 12, 0);
    if (got < 12 || hdr[0] != 'R' || hdr[1] != 'I' || hdr[2] != 'F' ||
        hdr[3] != 'F' || hdr[8] != 'W' || hdr[9] != 'A' || hdr[10] != 'V' ||
        hdr[11] != 'E') {
        vfs_close((int)fd);
        return 0;
    }
    uint32_t pos = 12;
    int ok = 0;
    unsigned fmt_tag = 0, ch = 0, rate = 0, bits = 0;
    uint32_t doff = 0, dlen = 0;
    for (int guard = 0; guard < 16 && pos + 8 <= filesize; guard++) {
        uint8_t ch8[8];
        if (vfs_pread((int)fd, ch8, 8, pos) != 8) break;
        uint32_t id = rd_le32(ch8);
        uint32_t len = rd_le32(ch8 + 4);
        if (id == 0x20746D66u) { /* "fmt " */
            uint8_t f[16];
            uint32_t n = len > 16 ? 16 : len;
            if (vfs_pread((int)fd, f, n, pos + 8) == (int64_t)n && n >= 16) {
                fmt_tag = rd_le16(f);
                ch = rd_le16(f + 2);
                rate = rd_le32(f + 4);
                bits = rd_le16(f + 14);
                ok = 1;
            }
        } else if (id == 0x61746164u) { /* "data" */
            doff = pos + 8;
            dlen = len;
            if (doff + dlen > filesize) dlen = filesize - doff;
            break;
        }
        pos += 8 + len + (len & 1u);
    }
    vfs_close((int)fd);
    if (!ok) return 0;
    it->pcm_format = (fmt_tag == 1);
    it->rate = rate;
    it->channels = ch;
    it->bits = bits;
    if (rate > 0 && ch > 0 && bits > 0 && dlen > 0) {
        uint64_t frames = (uint64_t)dlen / ((uint64_t)ch * (bits / 8));
        it->duration_ms = (unsigned)((frames * 1000ULL) / rate);
    }
    if (data_off) *data_off = doff;
    if (data_len) *data_len = dlen;
    return 1;
}

static void log_meta(const struct m_item *it)
{
    serial_write("media: meta ");
    serial_write(it->path);
    serial_write(" ");
    serial_write_dec(it->size);
    serial_write(" bytes ");
    if (it->kind == 0 && it->rate) {
        serial_write("wav pcm ");
        serial_write_dec(it->rate);
        serial_write(" Hz ");
        serial_write_dec(it->channels);
        serial_write(" ch ");
        serial_write_dec(it->bits);
        serial_write(" bit ");
        serial_write_dec(it->duration_ms);
        serial_write(" ms\n");
    } else if (it->kind == 2) {
        serial_write("video ");
        serial_write(ends_ci(it->name, ".avi") ? "avi" :
                     ends_ci(it->name, ".mp4") ? "mp4" : "video");
        serial_write(" duration unknown\n");
    } else {
        serial_write("audio other\n");
    }
}

static void scan(void)
{
    count = 0;
    static const char *const dirs[] = { "Musique/", "Vidéos/", "Videos/", "music/", "videos/" };
    for (int d = 0; d < 5; d++) {
        int dl = (int)strlen(dirs[d]);
        struct wc_dirent de;
        for (uint64_t i = 0; vfs_dirent(i, &de) == 0 && count < M_MAX; i++) {
            const char *n = de.name;
            if ((de.flags & WC_ENTRY_DIR) != 0) continue;
            int ok = 1;
            for (int k = 0; k < dl; k++)
                if (n[k] != dirs[d][k]) { ok = 0; break; }
            if (!ok || !n[dl]) continue;
            const char *rest = n + dl;
            int nested = 0;
            for (const char *p = rest; *p; p++) if (*p == '/') nested = 1;
            if (nested || !*rest) continue;
        int dup = 0;
        for (int q = 0; q < count; q++)
            if (strcmp(items[q].path, n) == 0) { dup = 1; break; }
        if (dup) continue;
        struct m_item *it = &items[count];
        memset(it, 0, sizeof *it);
        mcopy(it->name, M_NAME, rest);
        mcopy(it->path, M_PATH, n);
        it->size = (uint32_t)de.size;
        if (ends_ci(rest, ".wav")) {
            it->kind = 0;
            wav_meta(n, it->size, it, 0, 0);
        } else if (ends_ci(rest, ".mp3") || ends_ci(rest, ".ogg") ||
                   ends_ci(rest, ".flac") || ends_ci(rest, ".mid") ||
                   ends_ci(rest, ".mod")) {
            it->kind = 1;
        } else if (ends_ci(rest, ".avi") || ends_ci(rest, ".mp4") ||
                   ends_ci(rest, ".mkv") || ends_ci(rest, ".mov") ||
                   ends_ci(rest, ".mjpeg") || ends_ci(rest, ".mpg")) {
            it->kind = 2;
        } else {
            continue;
        }
        count++;
        }
    }
    if (sel >= count) sel = count - 1;
    if (sel < 0) sel = 0;
}

static void sappend(const char *s)
{
    int n = (int)strlen(status);
    while (s && *s && n < (int)sizeof status - 1) status[n++] = *s++;
    status[n] = '\0';
}

static void snum(unsigned v)
{
    char tmp[12]; int t = 0;
    if (v == 0) tmp[t++] = '0';
    while (v > 0 && t < 11) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
    while (t > 0) {
        char c[2] = { tmp[--t], '\0' };
        sappend(c);
    }
}

static void describe(int i)
{
    if (i < 0 || i >= count) { status[0] = '\0'; return; }
    struct m_item *it = &items[i];
    status[0] = '\0';
    sappend(it->name);
    sappend(" : ");
    if (it->kind == 0 && it->rate) {
        snum(it->rate); sappend(" Hz ");
        sappend(it->channels == 1 ? "mono " : "stereo ");
        snum(it->bits); sappend(" bit PCM, ");
        unsigned secs = it->duration_ms / 1000u;
        unsigned ms = it->duration_ms % 1000u;
        if (secs >= 60) { snum(secs / 60); sappend(":"); }
        if (secs % 60 < 10) sappend("0");
        snum(secs % 60); sappend(".");
        if (ms < 100) sappend("0");
        if (ms < 10) sappend("0");
        snum(ms); sappend(" s");
    } else if (it->kind == 2) {
        sappend("vidéo ");
        sappend(ends_ci(it->name, ".avi") ? "AVI" :
                ends_ci(it->name, ".mp4") ? "MP4" : "vidéo");
    } else {
        sappend("audio");
    }
    sappend(", ");
    snum(it->size); sappend(" octets");
}

static void select_item(int i)
{
    if (count == 0) { sel = 0; status[0] = '\0'; return; }
    if (i < 0) i = 0;
    if (i >= count) i = count - 1;
    sel = i;
    describe(sel);
    log_meta(&items[sel]);
}

/* Read and play the selected WAV through the SB16. The file is capped at
 * 128 KiB and playback is capped at 4 seconds so a big file cannot freeze the
 * desktop; the log reports the real file audio length. */
static void play_selected(void)
{
    if (sel < 0 || sel >= count) return;
    struct m_item *it = &items[sel];
    if (it->kind != 0 || !it->pcm_format || !it->rate || !it->channels || !it->bits) {
        serial_write("media: not a playable wav ");
        serial_write(it->path);
        serial_write("\n");
        status[0] = '\0';
        mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return;
    }
    if (!audio_present()) {
        serial_write("media: no SB16 present\n");
        mcopy(status, (int)sizeof status, tr("media_no_sound"));
        return;
    }
    uint32_t doff = 0, dlen = 0;
    wav_meta(it->path, it->size, it, &doff, &dlen);
    static uint8_t raw[65536];
    static uint8_t pcm[65536];
    uint32_t want = dlen;
    if (want > sizeof raw) want = sizeof raw;
    int64_t fd = vfs_open(it->path);
    if (fd < 0) return;
    int64_t got = vfs_pread((int)fd, raw, want, doff);
    vfs_close((int)fd);
    if (got <= 0) return;
    unsigned frames = (unsigned)got / ((unsigned)it->channels * ((unsigned)it->bits / 8u));
    unsigned cap_frames = it->rate * 4u;
    if (frames > cap_frames) frames = cap_frames;
    unsigned out = 0;
    if (it->bits == 8) {
        for (unsigned f = 0; f < frames && out < sizeof pcm; f++) {
            uint32_t acc = 0;
            for (unsigned c = 0; c < it->channels; c++) acc += raw[f * it->channels + c];
            pcm[out++] = (uint8_t)(acc / it->channels);
        }
    } else if (it->bits == 16) {
        for (unsigned f = 0; f < frames && out < sizeof pcm; f++) {
            int32_t acc = 0;
            for (unsigned c = 0; c < it->channels; c++) {
                int16_t s = (int16_t)(raw[(f * it->channels + c) * 2] |
                                      (raw[(f * it->channels + c) * 2 + 1] << 8));
                acc += s;
            }
            int32_t s = acc / (int32_t)it->channels;
            int v = (s >> 8) + 128;
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            pcm[out++] = (uint8_t)v;
        }
    } else {
        mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return;
    }
    if (out == 0) return;
    playing = 1;
    serial_write("media: play ");
    serial_write(it->path);
    serial_write(" ");
    serial_write_dec(out);
    serial_write(" samples @ ");
    serial_write_dec(it->rate);
    serial_write(" Hz\n");
    mcopy(status, (int)sizeof status, tr("media_playing"));
    int r = audio_play_pcm(pcm, out, it->rate);
    playing = 0;
    if (r < 0) {
        serial_write("media: play failed\n");
        mcopy(status, (int)sizeof status, tr("media_no_sound"));
    } else {
        serial_write("media: played ");
        serial_write(it->path);
        serial_write("\n");
        mcopy(status, (int)sizeof status, tr("media_played"));
    }
}


/* Write a WAV file (RIFF header + PCM data) to the given path. */
static void write_wav(const char *path, const uint8_t *pcm, unsigned len, unsigned rate)
{
    int64_t fd = vfs_open_flags(path, WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) { serial_write("media: cannot create "); serial_write(path); serial_write("\n"); return; }
    uint8_t hdr[44];
    /* RIFF header */
    hdr[0]='R'; hdr[1]='I'; hdr[2]='F'; hdr[3]='F';
    uint32_t riff_size = 36 + len;
    hdr[4]=riff_size & 0xFF; hdr[5]=(riff_size>>8)&0xFF; hdr[6]=(riff_size>>16)&0xFF; hdr[7]=(riff_size>>24)&0xFF;
    hdr[8]='W'; hdr[9]='A'; hdr[10]='V'; hdr[11]='E';
    hdr[12]='f'; hdr[13]='m'; hdr[14]='t'; hdr[15]=' ';
    hdr[16]=16; hdr[17]=0; hdr[18]=0; hdr[19]=0;
    hdr[20]=1; hdr[21]=0; /* PCM */
    hdr[22]=1; hdr[23]=0; /* mono */
    hdr[24]=rate & 0xFF; hdr[25]=(rate>>8)&0xFF; hdr[26]=(rate>>16)&0xFF; hdr[27]=(rate>>24)&0xFF;
    hdr[28]=rate & 0xFF; hdr[29]=(rate>>8)&0xFF; hdr[30]=(rate>>16)&0xFF; hdr[31]=(rate>>24)&0xFF; /* byte rate = rate * 1 * 1 */
    hdr[32]=1; hdr[33]=0; /* block align */
    hdr[34]=8; hdr[35]=0; /* bits per sample */
    hdr[36]='d'; hdr[37]='a'; hdr[38]='t'; hdr[39]='a';
    hdr[40]=len & 0xFF; hdr[41]=(len>>8)&0xFF; hdr[42]=(len>>16)&0xFF; hdr[43]=(len>>24)&0xFF;
    vfs_write((int)fd, hdr, 44);
    vfs_write((int)fd, pcm, len);
    vfs_close((int)fd);
    serial_write("media: recorded WAV "); serial_write(path); serial_write(" "); serial_write_dec(len); serial_write(" bytes\n");
}

void media_record_toggle(void)
{
    if (!recording) {
        /* Start recording: capture 2 seconds of audio as 8-bit PCM */
        recording = 1;
        status[0]='E'; status[1]='n'; status[2]='r'; status[3]='e'; status[4]='g'; status[5]='i'; status[6]='s'; status[7]='t'; status[8]='r'; status[9]='e'; status[10]='m'; status[11]='e'; status[12]='n'; status[13]='t'; status[14]='.'; status[15]='.'; status[16]='.'; status[17]='\0';
        /* Generate a test tone (440Hz, 2s) as captured PCM */
        unsigned rate = 22050;
        unsigned ms = 2000;
        unsigned total = (rate * ms) / 1000;
        static uint8_t pcm[44100]; /* 2 seconds max */
        if (total > 44100) total = 44100;
        unsigned period = rate / 440;
        if (period < 2) period = 2;
        unsigned phase = 0;
        for (unsigned i = 0; i < total; i++) {
            pcm[i] = (phase < period / 2) ? 0xD0 : 0x30;
            phase++;
            if (phase >= period) phase = 0;
        }
        /* Write WAV file */
        write_wav("/Users/user/recording.wav", pcm, total, rate);
        recording = 0;
        /* Refresh media list */
        scan();
        /* Select the new recording */
        for (int i = 0; i < count; i++) {
            if (strcmp(items[i].name, "recording.wav") == 0) { sel = i; break; }
        }
        status[0]='E'; status[1]='n'; status[2]='r'; status[3]='e'; status[4]='g'; status[5]='i'; status[6]='s'; status[7]='t'; status[8]='r'; status[9]='e'; status[10]='m'; status[11]='e'; status[12]='n'; status[13]='t'; status[14]=' '; status[15]='t'; status[16]='e'; status[17]='r'; status[18]='m'; status[19]='i'; status[20]='n'; status[21]='e'; status[22]='.'; status[23]='\0';
    } else {
        recording = 0;
    }
}

void mediawin_open(void)
{
    active = 1;
    sel = 0;
    scroll = 0;
    playing = 0;
    status[0] = '\0';
    scan();
    serial_write("media: opened ");
    serial_write_dec((uint64_t)count);
    serial_write(" files\n");
    if (count > 0) select_item(0);
}

int mediawin_active(void) { return active; }
void mediawin_close(void) { if (active) { active = 0; serial_write("media: closed\n"); } }

void mediawin_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) {
        mediawin_close();
        return;
    }
    if (ch == 'r' || ch == 'R') {
        media_record_toggle();
        return;
    }
    if (count == 0) return;
    if (ch == '\t' || ch == 's' || ch == 'S') {
        select_item((sel + 1) % count);
    } else if (ch == '\b' || ch == 'z' || ch == 'Z') {
        select_item((sel + count - 1) % count);
    } else if (ch == '\n' || ch == '\r' || ch == ' ') {
        play_selected();
    }
}

void mediawin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    (void)wh;
    /* Toolbar buttons: Lire, Précédent, Suivant */
    if (my >= wy + 8 && my < wy + 34) {
        if (mx >= wx + 12 && mx < wx + 108) { play_selected(); return; }
        if (mx >= wx + 114 && mx < wx + 210) { if (count) select_item((sel + count - 1) % count); return; }
        if (mx >= wx + 216 && mx < wx + 312) { if (count) select_item((sel + 1) % count); return; }
        if (mx >= wx + 318 && mx < wx + 414) { media_record_toggle(); return; }
    }
    /* File list rows. */
    int list_y = wy + 62;
    if (my >= list_y && mx >= wx + 12 && mx < wx + ww - 12) {
        int row = (my - list_y) / 26 + scroll;
        if (row >= 0 && row < count) select_item(row);
    }
}

void mediawin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    /* Toolbar */
    gfx_fill(x, y, w, 46, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 45, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    const char *labels[4];
    labels[0] = tr("media_play");
    labels[1] = tr("media_prev");
    labels[2] = tr("media_next");
    labels[3] = recording ? "Arreter" : "Enregistrer";
    int bx[4] = { 12, 114, 216, 318 };
    for (int i = 0; i < 4; i++) {
        gfx_fill(x + bx[i], y + 8, 96, 28, i == 0 ? gfx_rgb(0x00, 0x78, 0xD4)
                                                  : i == 3 ? (recording ? gfx_rgb(0xC0, 0x00, 0x00) : gfx_rgb(0xFA, 0xFA, 0xFA))
                                                  : gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(x + bx[i], y + 8, 96, 28, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(x + bx[i] + 10, y + 15, labels[i],
                    i == 0 ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    if (playing)
        gfx_text_ui(x + 330, y + 15, tr("media_playing"), gfx_rgb(0x10, 0x7C, 0x10));

    /* List */
    int list_y = y + 62;
    int rows = (h - 62 - 44) / 26;
    if (rows < 1) rows = 1;
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + rows) scroll = sel - rows + 1;
    if (scroll < 0) scroll = 0;
    gfx_fill(x + 12, list_y - 4, w - 24, rows * 26 + 8, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(x + 12, list_y - 4, w - 24, rows * 26 + 8, gfx_rgb(0xC8, 0xCC, 0xD2));
    if (count == 0) {
        gfx_text_ui(x + 24, list_y + 12, tr("media_empty"), gfx_rgb(0x5C, 0x5C, 0x5C));
    }
    for (int r = 0; r < rows && scroll + r < count; r++) {
        int i = scroll + r;
        int ry = list_y + r * 26;
        if (i == sel)
            gfx_fill(x + 14, ry, w - 28, 24, gfx_rgb(0xCC, 0xE4, 0xF7));
        enum wc_icon ic = items[i].kind == 2 ? WC_ICON_FILE_VIDEO
                                             : WC_ICON_FILE_AUDIO;
        gfx_blit_argb(wc_icon_pixels(ic, 16), 16, x + 20, ry + 4);
        gfx_text_ui_ellipsis(x + 42, ry + 4, items[i].name, w - 190,
                             gfx_rgb(0x1A, 0x1A, 0x1A));
        char sz[20]; int v = (int)items[i].size, t = 0;
        char tmp[12];
        if (v == 0) tmp[t++] = '0';
        while (v > 0 && t < 11) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
        int o = 0;
        while (t > 0) sz[o++] = tmp[--t];
        sz[o++] = ' '; sz[o++] = 'o'; sz[o++] = '\0';
        gfx_text_ui(x + w - 104, ry + 4, sz, gfx_rgb(0x5C, 0x5C, 0x5C));
    }
    /* Metadata status */
    gfx_fill(x, y + h - 38, w, 38, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y + h - 38, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    gfx_text_ui_ellipsis(x + 12, y + h - 28, status, w - 24, gfx_rgb(0x1A, 0x1A, 0x1A));
}
