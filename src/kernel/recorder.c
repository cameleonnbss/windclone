/* WindClone — Magnétophone.
 *
 * Records unsigned 8-bit mono PCM from the Sound Blaster 16 ADC (microphone or
 * line input) through the 8237 DMA channel, shows the captured waveform, plays
 * it back through the same card and saves a real RIFF/WAVE file in /tmp.
 */
#include <stdint.h>
#include <stddef.h>
#include "recorder.h"
#include "gfx.h"
#include "icons.h"
#include "i18n.h"
#include "serial.h"
#include "string.h"
#include "vfs.h"
#include "audio.h"
#include "state.h"

#define REC_RATE 8000u
#define REC_MS   2000u
#define REC_MAX  16000u

static int active;
static uint8_t pcm[REC_MAX];
static unsigned pcm_len;
static int playing;
static char status[128];
static char saved_path[96];
static char wav_buf[44 + REC_MAX];

static void scopy(char *d, int cap, const char *s)
{
    int i = 0;
    while (s && s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

static void snum(char *d, int cap, int *n, unsigned v)
{
    char t[12]; int ti = 0;
    if (v == 0) t[ti++] = '0';
    while (v > 0 && ti < 11) { t[ti++] = (char)('0' + v % 10); v /= 10; }
    while (ti > 0 && *n < cap - 1) d[(*n)++] = t[--ti];
    d[*n] = '\0';
}

static void put_le16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
}
static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void do_record(void)
{
    if (!audio_present()) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        serial_write("recorder: no SB16 present\n");
        return;
    }
    scopy(status, (int)sizeof status, tr("recorder_recording"));
    pcm_len = 0;
    while (pcm_len < REC_MAX) {
        int n = audio_record_pcm(pcm + pcm_len, REC_MAX - pcm_len, REC_RATE, REC_MS);
        if (n <= 0) break;
        pcm_len += (unsigned)n;
        if ((unsigned)n < 4096u) break;
    }
    if (pcm_len == 0) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        serial_write("recorder: capture failed\n");
        return;
    }
    serial_write("recorder: recorded ");
    serial_write_dec(pcm_len);
    serial_write(" samples @ ");
    serial_write_dec(REC_RATE);
    serial_write(" Hz\n");
    status[0] = '\0';
    int k = 0;
    scopy(status, (int)sizeof status, tr("recorder_recorded"));
    k = (int)strlen(status);
    status[k++] = ' ';
    snum(status, (int)sizeof status, &k, pcm_len / REC_RATE);
    status[k++] = '.';
    unsigned ms = (pcm_len % REC_RATE) * 1000u / REC_RATE;
    if (ms < 100) status[k++] = '0';
    if (ms < 10) status[k++] = '0';
    snum(status, (int)sizeof status, &k, ms);
    status[k++] = ' '; status[k++] = 's'; status[k] = '\0';
}

static void do_play(void)
{
    if (pcm_len == 0) {
        scopy(status, (int)sizeof status, tr("recorder_empty"));
        return;
    }
    if (!audio_present()) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        return;
    }
    playing = 1;
    serial_write("recorder: play ");
    serial_write_dec(pcm_len);
    serial_write(" samples\n");
    int r = audio_play_pcm(pcm, pcm_len, REC_RATE);
    playing = 0;
    if (r < 0) {
        scopy(status, (int)sizeof status, tr("recorder_no_sound"));
        serial_write("recorder: play failed\n");
    } else {
        serial_write("recorder: played\n");
        scopy(status, (int)sizeof status, tr("recorder_played"));
    }
}

static void do_save(void)
{
    if (pcm_len == 0) {
        scopy(status, (int)sizeof status, tr("recorder_empty"));
        return;
    }
    const char *path = "/tmp/enregistrement.wav";
    uint8_t hdr[44];
    uint32_t data = pcm_len;
    uint32_t riff = 36u + data;
    memcpy(hdr, "RIFF", 4); put_le32(hdr + 4, riff);
    memcpy(hdr + 8, "WAVEfmt ", 8); put_le32(hdr + 16, 16);
    put_le16(hdr + 20, 1); put_le16(hdr + 22, 1);
    put_le32(hdr + 24, REC_RATE); put_le32(hdr + 28, REC_RATE);
    put_le16(hdr + 32, 1); put_le16(hdr + 34, 8);
    memcpy(hdr + 36, "data", 4); put_le32(hdr + 40, data);
    memcpy(wav_buf, hdr, 44);
    memcpy(wav_buf + 44, pcm, pcm_len);
    if (state_save(path, wav_buf, (int)(44 + pcm_len)) != 0) {
        scopy(status, (int)sizeof status, tr("recorder_save_failed"));
        serial_write("recorder: save failed\n");
        return;
    }
    scopy(saved_path, (int)sizeof saved_path, path);
    serial_write("recorder: saved ");
    serial_write(path);
    serial_write(" ");
    serial_write_dec(44u + pcm_len);
    serial_write(" bytes\n");
    scopy(status, (int)sizeof status, tr("recorder_saved"));
}

void recorder_open(void)
{
    active = 1;
    pcm_len = 0;
    playing = 0;
    status[0] = '\0';
    saved_path[0] = '\0';
    {
        const char *path = "/tmp/enregistrement.wav";
        int got = state_load(path, wav_buf, (int)sizeof wav_buf);
        if (got > 44 && wav_buf[0] == 'R' && wav_buf[1] == 'I' &&
            wav_buf[2] == 'F' && wav_buf[3] == 'F' &&
            wav_buf[8] == 'W' && wav_buf[9] == 'A' && wav_buf[10] == 'V' &&
            wav_buf[11] == 'E') {
            unsigned dlen = (unsigned)(got - 44);
            if (dlen > REC_MAX) dlen = REC_MAX;
            memcpy(pcm, wav_buf + 44, dlen);
            pcm_len = dlen;
            scopy(saved_path, (int)sizeof saved_path, path);
            scopy(status, (int)sizeof status, tr("recorder_recorded"));
            int k = (int)strlen(status);
            status[k++] = ' ';
            snum(status, (int)sizeof status, &k, pcm_len / REC_RATE);
            status[k++] = '.';
            unsigned ms = (pcm_len % REC_RATE) * 1000u / REC_RATE;
            if (ms < 100) status[k++] = '0';
            if (ms < 10) status[k++] = '0';
            snum(status, (int)sizeof status, &k, ms);
            status[k++] = ' '; status[k++] = 's'; status[k] = '\0';
            serial_write("recorder: loaded ");
            serial_write(path);
            serial_write(" ");
            serial_write_dec(pcm_len);
            serial_write(" samples\n");
        }
    }
    serial_write("recorder: opened\n");
}

int recorder_active(void) { return active; }
void recorder_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("recorder: closed\n");
}

void recorder_key(int ch)
{
    if (!active) return;
    if (ch == 'q' || ch == 'Q' || ch == 27) { recorder_close(); return; }
    if (ch == 'r' || ch == 'R') { do_record(); return; }
    if (ch == 'p' || ch == 'P' || ch == ' ') { do_play(); return; }
    if (ch == 's' || ch == 'S') { do_save(); return; }
}

void recorder_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    (void)ww; (void)wh;
    if (my >= wy + 8 && my < wy + 36) {
        if (mx >= wx + 12 && mx < wx + 124) { do_record(); return; }
        if (mx >= wx + 132 && mx < wx + 244) { do_play(); return; }
        if (mx >= wx + 252 && mx < wx + 364) { do_save(); return; }
    }
}

void recorder_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF3, 0xF3, 0xF3));
    gfx_fill(x, y, w, 46, gfx_rgb(0xE6, 0xE9, 0xEE));
    gfx_fill(x, y + 45, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    const char *labels[3];
    labels[0] = tr("recorder_record");
    labels[1] = tr("recorder_play");
    labels[2] = tr("recorder_save");
    int bx[3] = { 12, 132, 252 };
    for (int i = 0; i < 3; i++) {
        gfx_fill(x + bx[i], y + 8, 112, 28, i == 0 ? gfx_rgb(0xC4, 0x2B, 0x1C)
                                                   : gfx_rgb(0xFA, 0xFA, 0xFA));
        gfx_frame(x + bx[i], y + 8, 112, 28, gfx_rgb(0x80, 0x80, 0x80));
        gfx_text_ui(x + bx[i] + 10, y + 15, labels[i],
                    i == 0 ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A));
    }
    if (playing)
        gfx_text_ui(x + 380, y + 15, tr("recorder_playing"), gfx_rgb(0x10, 0x7C, 0x10));

    /* Waveform panel */
    int px = x + 12, py = y + 62, pw = w - 24, ph = h - 62 - 44;
    if (ph < 40) ph = 40;
    gfx_fill(px, py, pw, ph, gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_frame(px, py, pw, ph, gfx_rgb(0xC8, 0xCC, 0xD2));
    int mid = py + ph / 2;
    gfx_fill(px + 1, mid, pw - 2, 1, gfx_rgb(0xE0, 0xE0, 0xE0));
    if (pcm_len == 0) {
        gfx_text_ui(px + 12, py + 12, tr("recorder_empty"), gfx_rgb(0x5C, 0x5C, 0x5C));
    } else {
        int cols = pw - 8;
        if (cols < 1) cols = 1;
        for (int c = 0; c < cols; c++) {
            unsigned i0 = (unsigned)((uint64_t)c * pcm_len / (unsigned)cols);
            unsigned i1 = (unsigned)((uint64_t)(c + 1) * pcm_len / (unsigned)cols);
            if (i1 <= i0) i1 = i0 + 1;
            if (i1 > pcm_len) i1 = pcm_len;
            int lo = 255, hi = 0;
            for (unsigned i = i0; i < i1; i++) {
                int v = pcm[i];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
            }
            int y0 = mid + ((lo - 128) * (ph / 2 - 4)) / 128;
            int y1 = mid + ((hi - 128) * (ph / 2 - 4)) / 128;
            if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
            if (y1 - y0 < 1) y1 = y0 + 1;
            if (y0 < py + 2) y0 = py + 2;
            if (y1 > py + ph - 2) y1 = py + ph - 2;
            gfx_fill(px + 4 + c, y0, 1, y1 - y0, gfx_rgb(0x00, 0x78, 0xD4));
        }
    }
    /* Status bar */
    gfx_fill(x, y + h - 38, w, 38, gfx_rgb(0xE9, 0xEC, 0xF0));
    gfx_fill(x, y + h - 38, w, 1, gfx_rgb(0xC8, 0xCC, 0xD2));
    gfx_text_ui_ellipsis(x + 12, y + h - 28, status, w - 24, gfx_rgb(0x1A, 0x1A, 0x1A));
    if (saved_path[0])
        gfx_text_ui_ellipsis(x + 12, y + h - 14, saved_path, w - 24, gfx_rgb(0x5C, 0x5C, 0x5C));
}
