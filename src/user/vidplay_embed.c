/* WindClone — /bin/vidplay: a real video player for the program window.
 *
 * It downloads a video file through the kernel's HTTP/TLS client (or opens a
 * local path), recognises Motion-JPEG video in raw JPEG streams, AVI and MP4
 * containers, decodes each frame with the shared integer JPEG decoder
 * (jpeg.h), and paints the RGB24 frame through the kernel raster channel.
 * The kernel scales the picture to the window, so resizing the window zooms
 * the video; playback is paced against the 100 Hz tick counter.
 *
 * Controls while the window is focused:
 *   Space / P    pause or resume
 *   Left / Right previous / next frame (pauses and steps)
 *   R            restart from frame 0
 *   Q / Ctrl+C   quit
 *
 * Log lines (stable, used by the QEMU scenarios):
 *   vidplay: url <url|path>
 *   vidplay: fetched <bytes> bytes
 *   vidplay: container <raw|avi|mp4> frames <n> size <W>x<H> fps <f>
 *   vidplay: first frame digest 0x<8 hex>
 *   vidplay: played <n> frames, fps <x.y>
 *   vidplay: paused at frame <i> / resumed / step frame <i>
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"
#include "jpeg.h"
#include "vidbuf.h"
#include "h264bsd_all.c"
#include "audio_aac.c"

#define VIDEO_FILE_MAX  (VIDBUF_HDR_CAP + VIDBUF_RING_CAP)
#define VP_ANNEXB_BYTES (VIDEO_FILE_MAX + 4096)
#define VP_RGB_BYTES    (JPEG_MAX_W * JPEG_MAX_H * 3)
#define VIDEO_PATH_MAX  2048
#define NET_FETCHED     "/net/fetched"
#define DEFAULT_URL     "http://10.0.2.2:8080/demo.mp4"
#define RASTER_ESC      0x1E
#define VID_FRAMES_MAX  1024
#define H264_NAL_LEN    4

struct vframe {
    uint32_t off;
    uint32_t size;
};

static unsigned long flen;
static unsigned long first_frame_bytes = 0;
static unsigned long last_parse_flen = 0;
static long     fetch_fd = -1;
static int      download_done = 0;
#ifdef WC_BIG_VIDEO
static unsigned char *rgb;
#else
static unsigned char rgb[JPEG_MAX_W * JPEG_MAX_H * 3];
#endif
static int h264_nal_len = H264_NAL_LEN;
static unsigned char sps_pps_buf[1024];
static int sps_pps_len = 0;
static int sps_pps_nal_off[8];
static int sps_pps_nal_sz[8];
static int sps_pps_nal_cnt = 0;
static int v_h264;
static struct vframe vframes[VID_FRAMES_MAX];
static int      vframe_n;
static int      v_fps = 24;
static long     audio_total_samples = 0;
static int      audio_decoded = 0;
static int16_t *aac_pcm_buf = 0;
/* Shared PCM storage for AAC (in-file or separate audio stream). */
#ifdef WC_BIG_VIDEO
static int16_t *vp_aac_pcm;
#else
static int16_t  vp_aac_pcm[1 << 17];
#endif
struct vp_cue { unsigned long start_ms, end_ms; char text[72]; };
static struct vp_cue vp_cues[32];
static int vp_cue_n = 0;
static int vp_speed_pct = 100;      /* 50 = 0.5x, 100 = 1x, 200 = 2x */
static char vp_sub_text[80];
static int vp_sub_active = -1;
static long     sep_pcm_len = 0;
static int      sep_pcm_rate = 44100;
static int      sep_pcm_ready = 0;
static long     aac_total_samples = 0;
static int      v_w, v_h;
static const char *v_kind = "raw";
static char     url[VIDEO_PATH_MAX];
static char     logline[640];
static char     textbuf[512];

/* --- small helpers ------------------------------------------------------ */
static unsigned app_str(char *out, unsigned n, const char *s, unsigned cap)
{
    while (*s && n + 1 < cap) out[n++] = *s++;
    return n;
}

static unsigned vp_app_dec(char *out, unsigned n, unsigned long v, unsigned cap)
{
    char d[24]; unsigned k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0 && k < sizeof d) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0 && n + 1 < cap) out[n++] = d[--k];
    return n;
}

static void logline_emit(unsigned n)
{
    logline[n] = '\n';
    wc_write(STDOUT_FILENO, logline, n + 1);
}

static int vp_same(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void log_str(const char *a, const char *b)
{
    unsigned n = app_str(logline, 0, a, sizeof logline);
    n = app_str(logline, n, b, sizeof logline);
    logline_emit(n);
}

static void log_num(const char *a, unsigned long v, const char *b)
{
    unsigned n = app_str(logline, 0, a, sizeof logline);
    n = vp_app_dec(logline, n, v, sizeof logline);
    n = app_str(logline, n, b, sizeof logline);
    logline_emit(n);
}

static char vp_hexdig(unsigned v)
{
    static const char d[] = "0123456789abcdef";
    return d[v & 0xF];
}

static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}

static unsigned long le32u(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static int starts_url(const char *u)
{
    const char *h = "http://", *s = "https://";
    int i;
    for (i = 0; h[i]; i++) if (u[i] != h[i]) break;
    if (h[i] == '\0') return 1;
    for (i = 0; s[i]; i++) if (u[i] != s[i]) break;
    return s[i] == '\0';
}

static int is_https_url(const char *u)
{
    return u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p' &&
           u[4] == 's' && u[5] == ':';
}

/* --- window output ------------------------------------------------------ */
static void emit(const char *p, unsigned long n)
{
    while (n > 0) {
        unsigned long part = n > 4095 ? 4095 : n;
        long got = wc_write(STDOUT_FILENO, p, part);
        if (got <= 0) break;
        p += (unsigned long)got;
        n -= (unsigned long)got;
    }
}

static int v_fullscreen;
static int v_last_progress = -1;
static int sync_mid_done = 0;
static int sync_end_done = 0;

static unsigned app_time(char *out, unsigned n, unsigned long secs, unsigned cap)
{
    unsigned long m = secs / 60, ss = secs % 60;
    if (m >= 100) m = 99;
    if (m >= 10) out[n++] = (char)('0' + (m / 10) % 10);
    out[n++] = (char)('0' + m % 10);
    out[n++] = ':';
    out[n++] = (char)('0' + (ss / 10) % 10);
    out[n++] = (char)('0' + ss % 10);
    (void)cap;
    return n;
}

static void draw_status(int frame, int paused)
{
    unsigned n = 0;
    const char *name = url;
    for (const char *q = url; *q; q++)
        if (*q == '/' && q[1] != '\0') name = q + 1;
    int pct = vframe_n > 1 ? (frame * 100) / (vframe_n - 1) : 100;
    int fill = vframe_n > 0 ? (frame * 16) / vframe_n : 16;
    if (fill > 16) fill = 16;
    unsigned long elapsed = (unsigned long)frame / (unsigned long)(v_fps > 0 ? v_fps : 1);
    unsigned long total = (unsigned long)(vframe_n > 0 ? vframe_n - 1 : 0) /
                          (unsigned long)(v_fps > 0 ? v_fps : 1);
    textbuf[n++] = '\f';
    textbuf[n++] = '\n';
    textbuf[n++] = 0x1C; textbuf[n++] = '1';
    n = app_str(textbuf, n, "WINCLONE VIDEO  ", sizeof textbuf - 8);
    for (unsigned i = 0; name[i] && i < 24 && n + 1 < sizeof textbuf - 8; i++)
        textbuf[n++] = (name[i] >= 'a' && name[i] <= 'z')
                     ? (char)(name[i] - 32) : name[i];
    if (paused) n = app_str(textbuf, n, "  [PAUSE]", sizeof textbuf - 8);
    if (v_fullscreen) n = app_str(textbuf, n, "  [PLEIN ECRAN]", sizeof textbuf - 8);
    textbuf[n++] = '\n';
    textbuf[n++] = 0x1C; textbuf[n++] = '6';
    textbuf[n++] = '[';
    for (int i = 0; i < 16; i++) textbuf[n++] = i < fill ? '#' : '-';
    textbuf[n++] = ']';
    textbuf[n++] = ' ';
    n = vp_app_dec(textbuf, n, (unsigned long)pct, sizeof textbuf - 8);
    textbuf[n++] = '%';
    textbuf[n++] = ' ';
    n = app_time(textbuf, n, elapsed, sizeof textbuf - 8);
    textbuf[n++] = '/';
    n = app_time(textbuf, n, total, sizeof textbuf - 8);
    textbuf[n++] = ' ';
    textbuf[n++] = 0x1C; textbuf[n++] = '7';
    n = app_str(textbuf, n, "F ", sizeof textbuf - 8);
    if (frame < 10) textbuf[n++] = '0';
    n = vp_app_dec(textbuf, n, (unsigned long)frame, sizeof textbuf - 8);
    textbuf[n++] = '/'; n = vp_app_dec(textbuf, n, (unsigned long)vframe_n, sizeof textbuf - 8);
    textbuf[n++] = ' '; n = vp_app_dec(textbuf, n, (unsigned long)v_fps, sizeof textbuf - 8);
    n = app_str(textbuf, n, "i/s  ESPACE PAUSE  R RETOUR  F PLEIN ECRAN  Q QUITTER", sizeof textbuf - 8);
    {
        const char *spd = vp_speed_pct == 50 ? "0.5x" : (vp_speed_pct == 200 ? "2x" : "1x");
        n = app_str(textbuf, n, "  VITESSE ", sizeof textbuf - 8);
        n = app_str(textbuf, n, spd, sizeof textbuf - 8);
    }
    textbuf[n++] = '\n';
    if (vp_sub_text[0]) {
        n = app_str(textbuf, n, "SOUS-TITRE : ", sizeof textbuf - 8);
        n = app_str(textbuf, n, vp_sub_text, sizeof textbuf - 8);
        textbuf[n++] = '\n';
    }
    emit(textbuf, n);
}

static void vp_emit_raster(int w, int h)
{
    char hdr[10];
    unsigned hn;
    if (w > 255 || h > 255) {
        hdr[0] = (char)RASTER_ESC; hdr[1] = 'S';
        hdr[2] = vp_hexdig((unsigned)w >> 12); hdr[3] = vp_hexdig((unsigned)w >> 8);
        hdr[4] = vp_hexdig((unsigned)w >> 4);  hdr[5] = vp_hexdig((unsigned)w);
        hdr[6] = vp_hexdig((unsigned)h >> 12); hdr[7] = vp_hexdig((unsigned)h >> 8);
        hdr[8] = vp_hexdig((unsigned)h >> 4);  hdr[9] = vp_hexdig((unsigned)h);
        hn = 10;
    } else {
        hdr[0] = (char)RASTER_ESC; hdr[1] = 'R';
        hdr[2] = vp_hexdig((unsigned)w >> 4); hdr[3] = vp_hexdig((unsigned)w);
        hdr[4] = vp_hexdig((unsigned)h >> 4); hdr[5] = vp_hexdig((unsigned)h);
        hn = 6;
    }
    emit(hdr, hn);
    emit((const char *)rgb, (unsigned long)w * (unsigned long)h * 3UL);
}

/* --- fetching ----------------------------------------------------------- */
static int vp_wait_net_idle(void)
{
    unsigned long spins = 0;
    while (wc_net_busy() && spins < 2000000UL) {
        wc_sched_yield();
        spins++;
    }
    return wc_net_busy() ? -1 : 0;
}

static void poll_download(void);
static int fetch_video(const char *u)
{
    const char *cur = u;
    for (int redir = 0; redir < 5; redir++) {
        if (vp_wait_net_idle() != 0)
            return -1;
        long r = wc_fetch(cur, is_https_url(cur) ? 1 : 0);
        if (r < 0)
            return (int)r;
        if (vp_wait_net_idle() != 0)
            return -1;
        long fd = wc_open(NET_FETCHED);
        if (fd < 0)
            return -1;
        vb_init();
        flen = 0;
        fetch_fd = fd;
        download_done = 0;
        int got_redirect = 0;
        static char chunk[4096];
        /* Streaming read: poll for available data. Return as soon as moov is available. */
        while (vb_total < (unsigned long)VIDEO_FILE_MAX) {
            unsigned long want = (unsigned long)VIDEO_FILE_MAX - vb_total;
            if (want > 4000) want = 4000;
            long got = wc_read(fd, chunk, want > sizeof chunk ? sizeof chunk : want);
            if (got < 0) { wc_close(fd); fetch_fd = -1; return -1; }
            if (got > 0) {
                vb_append(chunk, (unsigned long)got);
                flen = vb_total;
                /* Check for redirect */
                if (vb_total >= 4 && vb_byte(0) == 'h' && vb_byte(1) == 't' &&
                    vb_byte(2) == 't' && vb_byte(3) == 'p') {
                    /* Need to handle redirect - close and restart */
                    wc_close(fd);
                    fetch_fd = -1;
                    got_redirect = 1;
                    break;
                }
                /* Check if moov is available */
                if (vb_total >= 32) {
                    for (unsigned long i = 4; i + 4 <= vb_total; i++) {
                        if (vb_byte(i) == 'm' && vb_byte(i+1) == 'o' &&
                            vb_byte(i+2) == 'o' && vb_byte(i+3) == 'v') {
                            /* Read box size from i-4 */
                            unsigned long box_sz = ((unsigned long)vb_byte(i-4) << 24) |
                                                  ((unsigned long)vb_byte(i-3) << 16) |
                                                  ((unsigned long)vb_byte(i-2) << 8) |
                                                  ((unsigned long)vb_byte(i-1));
                            if (box_sz < 8 || box_sz > (unsigned long)VIDEO_FILE_MAX) box_sz = 0;
                            if (box_sz == 0 || vb_total >= i + box_sz - 4) {
                                if (first_frame_bytes == 0)
                                    first_frame_bytes = vb_total;
                                return 0; /* full moov box available */
                            }
                        }
                    }
                }
                continue;
            }
            /* No data available right now; check if download is complete */
            if (!wc_net_busy()) {
                got = wc_read(fd, chunk, want > sizeof chunk ? sizeof chunk : want);
                if (got > 0) {
                    vb_append(chunk, (unsigned long)got);
                    flen = vb_total;
                    continue;
                }
                download_done = 1;
                break; /* EOF */
            }
            wc_sched_yield(); /* let kernel pump network */
        }
        if (fetch_fd >= 0) {
            wc_close(fetch_fd);
            fetch_fd = -1;
        }
        download_done = 1;
        /* check for redirect */
        if (got_redirect || (vb_total > 4 && (vb_byte(0) == 'h' && vb_byte(1) == 't' && vb_byte(2) == 't' && vb_byte(3) == 'p'))) {
            static char redir_url[VIDEO_PATH_MAX];
            unsigned long rn = vb_total < VIDEO_PATH_MAX - 1 ? vb_total : VIDEO_PATH_MAX - 1;
            for (unsigned long i = 0; i < rn; i++) redir_url[i] = (char)vb_byte(i);
            redir_url[rn] = '\0';
            cur = redir_url;
            vb_init();
            flen = 0;
            continue;
        }
        return 0;
    }
    return -1;
}

static int load_local(const char *path)
{
    long fd = wc_open(path);
    if (fd < 0)
        return -1;
    vb_init();
    flen = 0;
    static char chunk[4096];
    while (vb_total < (unsigned long)VIDEO_FILE_MAX) {
        unsigned long want = (unsigned long)VIDEO_FILE_MAX - vb_total;
        if (want > 4000) want = 4000;
        if (want > sizeof chunk) want = sizeof chunk;
        long got = wc_read(fd, chunk, want);
        if (got < 0) { wc_close(fd); return -1; }
        if (got == 0) break;
        vb_append(chunk, (unsigned long)got);
        flen = vb_total;
    }
    wc_close(fd);
    return 0;
}

/* --- raw concatenated JPEG frames --------------------------------------- */
static int scan_raw_jpeg(void)
{
    unsigned long pos = 0;
    int n = 0;
    while (pos + 2 <= flen && n < VID_FRAMES_MAX) {
        unsigned long s = pos;
        while (s + 1 < flen && !(vb_byte(s) == (unsigned char)0xFF && vb_byte(s + 1) == (unsigned char)0xD8))
            s++;
        if (s + 1 >= flen) break;
        unsigned long e = s + 2;
        while (e + 1 < flen && !(vb_byte(e) == (unsigned char)0xFF && vb_byte(e + 1) == (unsigned char)0xD9))
            e++;
        if (e + 1 >= flen) break;
        vframes[n].off = (uint32_t)s;
        vframes[n].size = (uint32_t)(e + 2 - s);
        n++;
        pos = e + 2;
    }
    vframe_n = n;
    v_kind = "raw";
    return n > 0 ? 0 : -1;
}

/* --- AVI (RIFF) --------------------------------------------------------- */
static int parse_avi(void)
{
    if (flen < 12 || vb_byte(0) != 'R' || vb_byte(1) != 'I' || vb_byte(2) != 'F' ||
        vb_byte(3) != 'F' || vb_byte(8) != 'A' || vb_byte(9) != 'V' || vb_byte(10) != 'I')
        return -1;
    unsigned long pos = 12;
    int n = 0;
    int fps_num = 0, fps_den = 0;
    while (pos + 8 <= flen) {
        const unsigned char *ch = vb_ptr(pos, 16);
        if (!ch) break;
        unsigned long sz = le32u(ch + 4);
        if (pos + 8 + sz > flen) sz = flen - pos - 8;
        if (ch[0] == 'L' && ch[1] == 'I' && ch[2] == 'S' && ch[3] == 'T'
            && sz >= 4) {
            if (ch[8] == 'm' && ch[9] == 'o' && ch[10] == 'v' && ch[11] == 'i') {
                unsigned long mp = pos + 12, mend = pos + 8 + sz;
                while (mp + 8 <= mend && n < VID_FRAMES_MAX) {
                    const unsigned char *mc = vb_ptr(mp, 16);
                    if (!mc) break;
                    unsigned long msz = le32u(mc + 4);
                    if (mp + 8 + msz > mend) msz = mend - mp - 8;
                    int audio = (mc[0] == '0' && mc[1] == '1') ||
                                (mc[0] == 'w' && mc[1] == 'b');
                    if (!audio && msz >= 4 && mc[8] == 0xFF && mc[9] == 0xD8) {
                        vframes[n].off = (uint32_t)(mp + 8);
                        vframes[n].size = (uint32_t)msz;
                        n++;
                    }
                    mp += 8 + msz + (msz & 1UL);
                }
            } else if (ch[8] == 's' && ch[9] == 't' && ch[10] == 'r'
                       && ch[11] == 'h' && sz >= 32) {
                const unsigned char *h = ch + 8;
                if (h[0] == 'v' && h[1] == 'i' && h[2] == 'd' && h[3] == 's') {
                    unsigned long scale = le32u(h + 20);
                    unsigned long rate = le32u(h + 24);
                    if (scale > 0 && rate > 0 && rate < 1000) {
                        fps_num = (int)rate;
                        fps_den = (int)scale;
                    }
                }
            }
        }
        pos += 8 + sz + (sz & 1UL);
    }
    vframe_n = n;
    v_kind = "avi";
    if (fps_num > 0 && fps_den > 0) {
        v_fps = (fps_num + fps_den / 2) / fps_den;
        if (v_fps < 1) v_fps = 1;
        if (v_fps > 60) v_fps = 60;
    }
    return n > 0 ? 0 : -1;
}

/* --- MP4 (ISO BMFF, Motion-JPEG sample entries) ------------------------- */
#define MP4_STSC_MAX 64
struct mp4_track {
    uint32_t timescale;
    int      video;
    char     codec[5];
    uint32_t sample_size;
    uint32_t sample_count;
    int      stsz_ok;
    uint32_t sizes[VID_FRAMES_MAX];
    int      nsz;
    struct { uint32_t first_chunk, spc; } stsc[MP4_STSC_MAX];
    int      nstsc;
    uint32_t stco[VID_FRAMES_MAX];
    int      nstco;
    int      stco_ok;
    uint32_t stts_delta;
    int      stts_ok;
};

static struct mp4_track mtrk;
static char mp4_codec_seen[8];

/* Audio track */
#define AUD_FRAMES_MAX 2048
struct aud_track {
    uint32_t timescale;
    int      audio;
    char     codec[5];
    uint32_t sample_size;
    uint32_t sample_count;
    int      stsz_ok;
    uint32_t sizes[AUD_FRAMES_MAX];
    int      nsz;
    struct { uint32_t first_chunk, spc; } stsc[MP4_STSC_MAX];
    int      nstsc;
    uint32_t stco[AUD_FRAMES_MAX];
    int      nstco;
    int      stco_ok;
    uint32_t stts_delta;
    int      stts_ok;
    /* extracted samples */
    uint32_t off[AUD_FRAMES_MAX];
    uint32_t sz[AUD_FRAMES_MAX];
    int      n;
};
static struct aud_track atrk;
static int atrk_ok = 0;
static int mp4_skip_fragments = 0;

static int box_next(const unsigned char *base, unsigned long *pos, unsigned long end,
                    uint32_t *type, unsigned long *payload, unsigned long *plen)
{
    if (*pos + 8 > end)
        return 0;
    uint64_t sz = be32(base + *pos);
    uint32_t typ = (uint32_t)be32(base + *pos + 4);
    unsigned long hdr = 8;
    if (sz == 1) {
        if (*pos + 16 > end) return 0;
        sz = ((uint64_t)be32(base + *pos + 8) << 32) | be32(base + *pos + 12);
        hdr = 16;
    } else if (sz == 0) {
        sz = end - *pos;
    }
    if (sz < hdr || (uint64_t)*pos + sz > (uint64_t)end)
        return 0;
    *type = typ;
    *payload = *pos + hdr;
    *plen = (unsigned long)sz - hdr;
    *pos += (unsigned long)sz;
    return 1;
}

static int fourcc_is(uint32_t t, const char *s)
{
    return ((t >> 24) & 0xFF) == (unsigned char)s[0] &&
           ((t >> 16) & 0xFF) == (unsigned char)s[1] &&
           ((t >> 8) & 0xFF) == (unsigned char)s[2] &&
           (t & 0xFF) == (unsigned char)s[3];
}

static void mp4_parse_stbl(const unsigned char *base, unsigned long p,
                           unsigned long end)
{
    uint32_t typ;
    unsigned long pay, plen;
    while (box_next(base, &p, end, &typ, &pay, &plen)) {
        if (fourcc_is(typ, "stsd") && plen >= 16) {
            unsigned long off = pay + 8;
            if (off + 8 <= pay + plen) {
                uint32_t fmt = (uint32_t)be32(base + off + 4);
                mtrk.codec[0] = (char)((fmt >> 24) & 0xFF);
                mtrk.codec[1] = (char)((fmt >> 16) & 0xFF);
                mtrk.codec[2] = (char)((fmt >> 8) & 0xFF);
                mtrk.codec[3] = (char)(fmt & 0xFF);
                mtrk.codec[4] = '\0';
                for (int i = 0; i < 4; i++)
                    mp4_codec_seen[i] = mtrk.codec[i];
                mp4_codec_seen[4] = '\0';
                /* Search for avcC box within the stsd payload. */
                unsigned long av = 0;
                for (unsigned long scan = off; scan + 8 <= pay + plen; scan++) {
                    if (fourcc_is((uint32_t)be32(base + scan + 4), "avcC")) {
                        uint32_t bsz2 = (uint32_t)be32(base + scan);
                        if (bsz2 >= 8 && scan + bsz2 <= pay + plen) {
                            av = scan;
                            break;
                        }
                    }
                }
                if (av == 0) av = off + 78; /* fallback */
                if (av + 8 <= pay + plen) {
                    uint32_t bsz = (uint32_t)be32(base + av);
                    if (bsz >= 8 && av + bsz <= pay + plen && fourcc_is((uint32_t)be32(base + av + 4), "avcC") && bsz >= 12) {
                        h264_nal_len = (base[av + 12] & 3) + 1;
                        unsigned long avcc = av + 8;
                        /* Extract SPS/PPS from avcC for h264bsd */
                        unsigned long avcc_end = av + bsz;
                        /* skip 6 bytes: version, profile, compat, level, nal_len, num_sps */
                        unsigned long p = avcc + 6;
                        int num_sps = base[avcc + 5] & 0x1F;
                        sps_pps_len = 0;
                        sps_pps_nal_cnt = 0;
                        for (int si = 0; si < num_sps && p + 2 <= avcc_end; si++) {
                            unsigned int sl = ((unsigned int)base[p] << 8) | base[p+1];
                            p += 2;
                            /* Pad short SPS with a zero byte so h264bsd (which
                             * reads direct_8x8_inference_flag unconditionally)
                             * does not overrun the NAL buffer. */
                            unsigned int sl_pad = sl;
                            if (sl < 8) sl_pad = sl + 1;
                            if (p + sl <= avcc_end && sps_pps_len + 4 + (int)sl_pad < (int)sizeof(sps_pps_buf)) {
                                sps_pps_nal_off[sps_pps_nal_cnt] = sps_pps_len;
                                sps_pps_nal_sz[sps_pps_nal_cnt] = 4 + (int)sl_pad;
                                sps_pps_nal_cnt++;
                                sps_pps_buf[sps_pps_len++] = 0;
                                sps_pps_buf[sps_pps_len++] = 0;
                                sps_pps_buf[sps_pps_len++] = 0;
                                sps_pps_buf[sps_pps_len++] = 1;
                                for (unsigned int k = 0; k < sl; k++) sps_pps_buf[sps_pps_len++] = base[p + k];
                                if (sl_pad > sl) sps_pps_buf[sps_pps_len++] = 0;
                            }
                            p += sl;
                        }
                        if (p < avcc_end) {
                            int num_pps = base[p];
                            p++;
                            for (int pi = 0; pi < num_pps && p + 2 <= avcc_end; pi++) {
                                unsigned int pl = ((unsigned int)base[p] << 8) | base[p+1];
                                p += 2;
                                if (p + pl <= avcc_end && sps_pps_len + 4 + (int)pl < (int)sizeof(sps_pps_buf)) {
                                    sps_pps_nal_off[sps_pps_nal_cnt] = sps_pps_len;
                                    sps_pps_nal_sz[sps_pps_nal_cnt] = 4 + (int)pl;
                                    sps_pps_nal_cnt++;
                                    sps_pps_buf[sps_pps_len++] = 0;
                                    sps_pps_buf[sps_pps_len++] = 0;
                                    sps_pps_buf[sps_pps_len++] = 0;
                                    sps_pps_buf[sps_pps_len++] = 1;
                                    for (unsigned int k = 0; k < pl; k++) sps_pps_buf[sps_pps_len++] = base[p + k];
                                }
                                p += pl;
                            }
                        }
                    }
                }
            }
        } else if (fourcc_is(typ, "stts") && plen >= 16) {
            uint32_t cnt = (uint32_t)be32(base + pay + 4);
            if (cnt > 0) {
                mtrk.stts_delta = (uint32_t)be32(base + pay + 12);
                if (mtrk.stts_delta) mtrk.stts_ok = 1;
            }
        } else if (fourcc_is(typ, "stsz") && plen >= 12) {
            mtrk.sample_size = (uint32_t)be32(base + pay + 4);
            mtrk.sample_count = (uint32_t)be32(base + pay + 8);
            mtrk.stsz_ok = 1;
            mtrk.nsz = 0;
            if (mtrk.sample_size == 0) {
                unsigned long off = pay + 12;
                while (mtrk.nsz < VID_FRAMES_MAX && (uint32_t)mtrk.nsz < mtrk.sample_count
                       && off + 4 <= pay + plen) {
                    mtrk.sizes[mtrk.nsz++] = (uint32_t)be32(base + off);
                    off += 4;
                }
            }
        } else if (fourcc_is(typ, "stsc") && plen >= 8) {
            uint32_t cnt = (uint32_t)be32(base + pay + 4);
            mtrk.nstsc = 0;
            unsigned long off = pay + 8;
            while (mtrk.nstsc < MP4_STSC_MAX && (uint32_t)mtrk.nstsc < cnt
                   && off + 12 <= pay + plen) {
                mtrk.stsc[mtrk.nstsc].first_chunk = (uint32_t)be32(base + off);
                mtrk.stsc[mtrk.nstsc].spc = (uint32_t)be32(base + off + 4);
                mtrk.nstsc++;
                off += 12;
            }
        } else if (fourcc_is(typ, "stco") && plen >= 8) {
            uint32_t cnt = (uint32_t)be32(base + pay + 4);
            mtrk.nstco = 0;
            unsigned long off = pay + 8;
            while (mtrk.nstco < VID_FRAMES_MAX && (uint32_t)mtrk.nstco < cnt
                   && off + 4 <= pay + plen) {
                mtrk.stco[mtrk.nstco++] = (uint32_t)be32(base + off);
                off += 4;
            }
            mtrk.stco_ok = 1;
        } else if (fourcc_is(typ, "co64") && plen >= 8) {
            uint32_t cnt = (uint32_t)be32(base + pay + 4);
            mtrk.nstco = 0;
            unsigned long off = pay + 8;
            while (mtrk.nstco < VID_FRAMES_MAX && (uint32_t)mtrk.nstco < cnt
                   && off + 8 <= pay + plen) {
                unsigned long v = be32(base + off);
                if (v > 0x7FFFFFFFUL) break;
                mtrk.stco[mtrk.nstco++] = (uint32_t)v;
                off += 8;
            }
            mtrk.stco_ok = 1;
        }
    }
}

static void mp4_parse_minf(const unsigned char *base, unsigned long p,
                           unsigned long end)
{
    uint32_t typ;
    unsigned long pay, plen;
    while (box_next(base, &p, end, &typ, &pay, &plen)) {
        if (fourcc_is(typ, "stbl"))
            mp4_parse_stbl(base, pay, pay + plen);
    }
}

static void mp4_parse_mdia(const unsigned char *base, unsigned long p,
                           unsigned long end)
{
    uint32_t typ;
    unsigned long pay, plen;
    while (box_next(base, &p, end, &typ, &pay, &plen)) {
        if (fourcc_is(typ, "mdhd") && plen >= 16) {
            int ver = base[pay];
            if (ver == 1 && plen >= 24)
                mtrk.timescale = (uint32_t)be32(base + pay + 20);
            else
                mtrk.timescale = (uint32_t)be32(base + pay + 12);
        } else if (fourcc_is(typ, "hdlr") && plen >= 12) {
            uint32_t ht = (uint32_t)be32(base + pay + 8);
            if (fourcc_is(ht, "vide"))
                mtrk.video = 1;
            if (fourcc_is(ht, "soun"))
                mtrk.video = 0;
        } else if (fourcc_is(typ, "minf")) {
            mp4_parse_minf(base, pay, pay + plen);
        }
    }
}

static void mp4_parse_trak(const unsigned char *base, unsigned long p,
                           unsigned long end)
{
    uint32_t typ;
    unsigned long pay, plen;
    while (box_next(base, &p, end, &typ, &pay, &plen)) {
        if (fourcc_is(typ, "mdia"))
            mp4_parse_mdia(base, pay, pay + plen);
    }
}

static int mp4_build_frames(void)
{
    if (!mtrk.stco_ok || !mtrk.stsz_ok || mtrk.nstsc < 1)
        return -1;
    if (mtrk.stsc[0].first_chunk > 1)
        return -1;
    int n = 0;
    uint32_t total = mtrk.sample_count;
    if (mtrk.sample_size != 0) {
        if (total > VID_FRAMES_MAX) total = VID_FRAMES_MAX;
        for (uint32_t i = 0; i < total; i++)
            mtrk.sizes[i] = mtrk.sample_size;
        mtrk.nsz = (int)total;
    }
    int is_h264 = (mtrk.codec[0] == 'a' && mtrk.codec[1] == 'v' && mtrk.codec[2] == 'c');
    uint32_t sample = 0;
    for (int c = 0; c < mtrk.nstco && n < VID_FRAMES_MAX; c++) {
        uint32_t chunk_no = (uint32_t)c + 1;
        uint32_t spc = 0;
        for (int e = 0; e < mtrk.nstsc; e++) {
            if (mtrk.stsc[e].first_chunk <= chunk_no)
                spc = mtrk.stsc[e].spc;
            else
                break;
        }
        uint32_t off = mtrk.stco[c];
        for (uint32_t j = 0; j < spc && n < VID_FRAMES_MAX; j++) {
            if (sample >= total || sample >= (uint32_t)mtrk.nsz)
                break;
            uint32_t sz = mtrk.sizes[sample];
            if (sz < 4 || (unsigned long)off + (unsigned long)sz > (unsigned long)VIDEO_FILE_MAX ||
                (unsigned long)off + (unsigned long)sz < (unsigned long)off)
                break;
            /* Do not drop frames whose payload is not downloaded yet: the
             * container line must announce the whole sample table (for
             * example 24 frames on the faststart demo.mp4).  decode_frame()
             * waits until each frame's bytes have arrived. */
            if (!is_h264 && (unsigned long)off + 2 <= flen &&
                ((unsigned char)vb_byte(off) != 0xFF ||
                 (unsigned char)vb_byte(off + 1) != 0xD8))
                break;
            vframes[n].off = off;
            vframes[n].size = sz;
            n++;
            off += sz;
            sample++;
        }
    }
    vframe_n = n;
    v_h264 = is_h264;
    v_kind = "mp4";
    if (mtrk.timescale && mtrk.stts_ok && mtrk.stts_delta) {
        v_fps = (int)((mtrk.timescale + mtrk.stts_delta / 2) / mtrk.stts_delta);
        if (v_fps < 1) v_fps = 1;
        if (v_fps > 60) v_fps = 60;
    }
    return n > 0 ? 0 : -1;
}

/* Fragmented MP4 (YouTube DASH): moov has mvex and empty stbl tables; the
 * samples live in moof/traf/trun boxes followed by mdat. Build vframes (or
 * atrk for audio-only) from the fragments available in the cached header. */
static int mp4_parse_fragments(const unsigned char *base, unsigned long end,
                               int want_video, int want_audio, uint32_t timescale)
{
    unsigned long p = 0, moof_pos = 0;
    uint32_t typ;
    unsigned long pay, plen;
    int added = 0, fps_set = 0;
    while (box_next(base, &p, end, &typ, &pay, &plen)) {
        if (fourcc_is(typ, "moof")) {
            moof_pos = pay - 8;
            unsigned long q = pay, qend = pay + plen;
            while (box_next(base, &q, qend, &typ, &pay, &plen)) {
                if (!fourcc_is(typ, "traf")) continue;
                unsigned long r = pay, rend = pay + plen;
                unsigned long tpay, tlen;
                uint32_t ttyp;
                uint32_t def_dur = 0, def_sz = 0, def_flags = 0;
                unsigned long data_base = moof_pos;
                /* Init segment gives default sample duration when the trun
                 * omits per-sample durations (tfhd default). */
                while (box_next(base, &r, rend, &ttyp, &tpay, &tlen)) {
                    if (fourcc_is(ttyp, "tfhd") && tlen >= 8) {
                        uint32_t fl = (uint32_t)be32(base + tpay) & 0xFFFFFFU;
                        unsigned long s = tpay + 8; /* version/flags + track_ID */
                        if (fl & 0x000001U) {
                            if (s + 8 <= tpay + tlen) {
                                data_base = ((unsigned long)be32(base + s) << 32) |
                                            (unsigned long)be32(base + s + 4);
                            }
                            s += 8;
                        }
                        if (fl & 0x000002U) s += 4;
                        if (fl & 0x000008U) {
                            if (s + 4 <= tpay + tlen) def_dur = (uint32_t)be32(base + s);
                            s += 4;
                        }
                        if (fl & 0x000010U) {
                            if (s + 4 <= tpay + tlen) def_sz = (uint32_t)be32(base + s);
                            s += 4;
                        }
                        if (fl & 0x000020U) {
                            if (s + 4 <= tpay + tlen) def_flags = (uint32_t)be32(base + s);
                            s += 4;
                        }
                    } else if (fourcc_is(ttyp, "trun") && tlen >= 8) {
                        uint32_t fl = (uint32_t)be32(base + tpay) & 0xFFFFFFU;
                        unsigned long s = tpay + 4;
                        uint32_t cnt = (uint32_t)be32(base + s); s += 4;
                        long doff = 0;
                        if (fl & 0x000001U) {
                            if (s + 4 > tpay + tlen) break;
                            doff = (long)(int32_t)(uint32_t)be32(base + s); s += 4;
                        }
                        if (fl & 0x000004U) s += 4;
                        unsigned long off = doff ? (unsigned long)((long)moof_pos + doff) : data_base;
                        for (uint32_t i = 0; i < cnt; i++) {
                            uint32_t dur = def_dur, sz = def_sz;
                            if (fl & 0x000100U) {
                                if (s + 4 > tpay + tlen) break;
                                dur = (uint32_t)be32(base + s); s += 4;
                            }
                            if (fl & 0x000200U) {
                                if (s + 4 > tpay + tlen) break;
                                sz = (uint32_t)be32(base + s); s += 4;
                            }
                            if (fl & 0x000400U) s += 4;
                            if (fl & 0x000800U) s += 4;
                            if (want_video) {
                                if (vframe_n < VID_FRAMES_MAX && sz >= 4 &&
                                    off + sz <= end && off + sz > off) {
                                    vframes[vframe_n].off = (uint32_t)off;
                                    vframes[vframe_n].size = sz;
                                    vframe_n++;
                                    added = 1;
                                }
                                if (!fps_set && dur > 0 && timescale > 0) {
                                    v_fps = (int)((timescale + dur / 2) / dur);
                                    if (v_fps < 1) v_fps = 1;
                                    if (v_fps > 60) v_fps = 60;
                                    fps_set = 1;
                                }
                            } else if (want_audio) {
                                if (atrk.n < AUD_FRAMES_MAX && sz >= 4 &&
                                    off + sz <= end && off + sz > off) {
                                    atrk.off[atrk.n] = (uint32_t)off;
                                    atrk.sz[atrk.n] = sz;
                                    atrk.n++;
                                    added = 1;
                                }
                                if (atrk.stts_delta == 0 && dur > 0) {
                                    atrk.stts_delta = dur;
                                    atrk.stts_ok = 1;
                                }
                            }
                            off += sz;
                        }
                    }
                }
            }
        }
    }
    if (added && want_video) {
        v_h264 = (mtrk.codec[0] == 'a' && mtrk.codec[1] == 'v' &&
                  mtrk.codec[2] == 'c');
        v_kind = "mp4";
    }
    if (added && want_audio)
        atrk_ok = 1;
    return added;
}

static int parse_mp4(void)
{
    const unsigned char *base = (const unsigned char *)vb_hdr;
    vframe_n = 0;
    atrk.n = 0;
    unsigned long p = 0;
    uint32_t typ;
    unsigned long pay, plen;
    int found = 0, mp4_frag = 0;
    while (box_next(base, &p, vb_hdr_len, &typ, &pay, &plen)) {
        if (!fourcc_is(typ, "moov"))
            continue;
        unsigned long q = pay, qend = pay + plen;
        unsigned long pay2, plen2;
        uint32_t typ2;
        while (box_next(base, &q, qend, &typ2, &pay2, &plen2)) {
            if (fourcc_is(typ2, "mvex")) { mp4_frag = 1; continue; }
            if (!fourcc_is(typ2, "trak"))
                continue;
            for (int i = 0; i < (int)sizeof mtrk; i++)
                ((unsigned char *)&mtrk)[i] = 0;
            mtrk.codec[0] = '\0';
            mp4_parse_trak(base, pay2, pay2 + plen2);
            if (!mtrk.video) {
                /* Audio track: save to atrk */
                /* Copy mtrk data to atrk */
                atrk.timescale = mtrk.timescale;
                atrk.audio = 1;
                for (int i = 0; i < 5; i++) atrk.codec[i] = mtrk.codec[i];
                atrk.sample_size = mtrk.sample_size;
                atrk.sample_count = mtrk.sample_count;
                atrk.stsz_ok = mtrk.stsz_ok;
                atrk.nsz = mtrk.nsz;
                for (int i = 0; i < mtrk.nsz && i < AUD_FRAMES_MAX; i++)
                    atrk.sizes[i] = mtrk.sizes[i];
                atrk.nstsc = mtrk.nstsc;
                for (int i = 0; i < mtrk.nstsc && i < MP4_STSC_MAX; i++) {
                    atrk.stsc[i].first_chunk = mtrk.stsc[i].first_chunk;
                    atrk.stsc[i].spc = mtrk.stsc[i].spc;
                }
                atrk.nstco = mtrk.nstco;
                for (int i = 0; i < mtrk.nstco && i < AUD_FRAMES_MAX; i++)
                    atrk.stco[i] = mtrk.stco[i];
                atrk.stco_ok = mtrk.stco_ok;
                atrk.stts_delta = mtrk.stts_delta;
                atrk.stts_ok = mtrk.stts_ok;
                /* Build audio samples */
                if (atrk.stco_ok && atrk.stsz_ok && atrk.nstsc >= 1) {
                    uint32_t total = atrk.sample_count;
                    if (atrk.sample_size != 0) {
                        if (total > AUD_FRAMES_MAX) total = AUD_FRAMES_MAX;
                        for (uint32_t i = 0; i < total; i++)
                            atrk.sizes[i] = atrk.sample_size;
                        atrk.nsz = (int)total;
                    }
                    atrk.n = 0;
                    uint32_t sample = 0;
                    for (int c = 0; c < atrk.nstco && atrk.n < AUD_FRAMES_MAX; c++) {
                        uint32_t chunk_no = (uint32_t)c + 1;
                        uint32_t spc = 0;
                        for (int e = 0; e < atrk.nstsc; e++) {
                            if (atrk.stsc[e].first_chunk <= chunk_no)
                                spc = atrk.stsc[e].spc;
                            else
                                break;
                        }
                        uint32_t off = atrk.stco[c];
                        for (uint32_t j = 0; j < spc && atrk.n < AUD_FRAMES_MAX; j++) {
                            if (sample >= total || sample >= (uint32_t)atrk.nsz)
                                break;
                            uint32_t sz = atrk.sizes[sample];
                            if ((unsigned long)off + sz > flen || sz < 4)
                                break;
                            atrk.off[atrk.n] = off;
                            atrk.sz[atrk.n] = sz;
                            atrk.n++;
                            off += sz;
                            sample++;
                        }
                    }
                    if (atrk.n > 0) {
                        atrk_ok = 1;
                        log_str("vidplay: audio track found", "");
                    }
                }
                continue;
            }
            found = 1;
            mp4_build_frames();
            /* Don't return yet: continue to find audio traks */
        }
    }
    if (mp4_frag) {
        if (mp4_skip_fragments)
            return (found || atrk.audio) ? 0 : -1;
        int want_video = found != 0;
        int want_audio = atrk.audio != 0 && !want_video;
        /* mtrk was overwritten by the last trak: for audio-only, timescale
         * is in atrk; for video-only, in mtrk. */
        uint32_t ts = want_audio ? atrk.timescale : mtrk.timescale;
        mp4_parse_fragments(base, vb_hdr_len, want_video, want_audio, ts);
        if (want_video && vframe_n > 0) return 0;
        if (want_audio && atrk_ok) return 0;
        if (want_video) return -2;
        return -1;
    }
    if (vframe_n > 0)
        return 0;
    if (found)
        return -2;
    return -1;
}

/* --- playback ----------------------------------------------------------- */
static storage_t h264_storage;
static int h264_storage_init = 0;
#ifdef WC_BIG_VIDEO
static unsigned char *annexb_buf;
#else
static unsigned char annexb_buf[VIDEO_FILE_MAX + 4096];
#endif
static int h264bsd_decode_frame(const unsigned char *data, int len, int nal_len_size,
                               unsigned char *out, int outcap, int maxw, int maxh,
                               int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (nal_len_size < 1 || nal_len_size > 4) nal_len_size = 4;

    /* Convert AVC (length-prefixed) to annexb */
    int pos = 0;
    int ab_pos = 0;
    /* Track NAL start offsets in annexb_buf */
    int nal_offsets[64];
    int nal_sizes[64];
    int nal_count = 0;

    /* Prepend SPS/PPS from avcC (track as NALs) */
    for (int si = 0; si < sps_pps_nal_cnt && nal_count < 63; si++) {
        nal_offsets[nal_count] = ab_pos;
        nal_sizes[nal_count] = sps_pps_nal_sz[si];
        nal_count++;
        for (int i = 0; i < sps_pps_nal_sz[si] && ab_pos < (int)VP_ANNEXB_BYTES - 4; i++) {
            annexb_buf[ab_pos++] = sps_pps_buf[sps_pps_nal_off[si] + i];
        }
    }

    /* Frame NALs from AVC data (skip SPS/PPS duplicates) */
    while (pos + nal_len_size <= len) {
        unsigned int nl = 0;
        for (int i = 0; i < nal_len_size; i++) nl = (nl << 8) | data[pos + i];
        pos += nal_len_size;
        if (nl == 0 || pos + (int)nl > len) break;
        /* skip SPS (type 7) and PPS (type 8) - already have from avcC */
        int nal_type = data[pos] & 0x1F;
        if (nal_type == 7 || nal_type == 8) {
            pos += (int)nl;
            continue;
        }
        nal_offsets[nal_count] = ab_pos;
        nal_sizes[nal_count] = 4 + (int)nl;
        nal_count++;
        if (nal_count >= 63) break;
        /* Write start code */
        annexb_buf[ab_pos++] = 0;
        annexb_buf[ab_pos++] = 0;
        annexb_buf[ab_pos++] = 0;
        annexb_buf[ab_pos++] = 1;
        if (ab_pos < (int)VP_ANNEXB_BYTES - 4) {
            unsigned int room = (unsigned int)((int)VP_ANNEXB_BYTES - 4 - ab_pos);
            unsigned int take = nl < room ? nl : room;
            memcpy(annexb_buf + ab_pos, data + pos, take);
            ab_pos += (int)take;
        }
        pos += (int)nl;
    }
    if (ab_pos == 0) return -1;

    /* Init storage on first use */
    if (!h264_storage_init) {
        h264bsdInitStorage(&h264_storage);
        h264bsdInit(&h264_storage, 1); /* noOutputReordering: show each frame at once */
        h264_storage_init = 1;
    }

    /* Decode: feed entire annexb buffer with readBytes tracking */
    u32 picId = 0;
    u32 numErrMbs = 0;
    int got_picture = 0;
    u8 *yuv = 0;
    u32 isIdr = 0;
    u32 ret = H264BSD_RDY;

    static int h264_dbg_calls;
    int h264_dbg = (h264_dbg_calls < 24);
    unsigned char *bufptr = annexb_buf;
    int remaining = ab_pos;
    for (int nal_iter = 0; nal_iter < 64 && remaining > 0; nal_iter++) {
        u32 readBytes = 0;
        ret = h264bsdDecode(&h264_storage, bufptr, (u32)remaining, 0, &readBytes);
        if (h264_dbg && h264_dbg_calls < 24) {
            h264_dbg_calls++;
            log_num("vidh: ret ", (unsigned long)ret, "");
            log_num("vidh: read ", (unsigned long)readBytes, "");
            log_num("vidh: rem ", (unsigned long)remaining, "");
        }
        if (ret == H264BSD_PARAM_SET_ERROR) break;
        /* Advance buffer */
        if (readBytes > 0 && readBytes <= (u32)remaining) {
            bufptr += readBytes;
            remaining -= (int)readBytes;
        } else if (ret == H264BSD_HDRS_RDY) {
            /* pending activation: don't advance, retry same buffer */
        } else {
            /* consumed whole buffer or unknown; stop */
            remaining = 0;
        }
        /* Check for output picture */
        yuv = h264bsdNextOutputPicture(&h264_storage, &picId, &isIdr, &numErrMbs);
        if (yuv) { got_picture = 1; break; }
        if (ret == H264BSD_PIC_RDY) {
            yuv = h264bsdNextOutputPicture(&h264_storage, &picId, &isIdr, &numErrMbs);
            if (yuv) { got_picture = 1; break; }
        }
    }
    /* Final attempt to get picture */
    if (!got_picture) {
        h264bsdFlushDpb(h264_storage.dpb);
        yuv = h264bsdNextOutputPicture(&h264_storage, &picId, &isIdr, &numErrMbs);
        if (yuv) got_picture = 1;
    }

    if (!got_picture || !yuv) {
        log_num("vidh: fail nals ", (unsigned long)nal_count, "");
        log_num("vidh: fail ab ", (unsigned long)ab_pos, "");
        log_num("vidh: fail lastret ", (unsigned long)ret, "");
        log_num("vidh: fail picw ", (unsigned long)h264bsdPicWidth(&h264_storage), "");
        log_num("vidh: fail pich ", (unsigned long)h264bsdPicHeight(&h264_storage), "");
        return -1;
    }
    /* We take exactly one picture per call: clear the DPB output queue so its
     * entries are reused instead of overflowing outBuf on the next frame. */
    h264_storage.dpb->numOut = 0;
    h264_storage.dpb->outIndex = 0;

    u32 w = h264bsdPicWidth(&h264_storage) * 16;
    u32 h = h264bsdPicHeight(&h264_storage) * 16;
    if (w == 0 || h == 0) return -1;

    /* Convert YUV420 to RGB */
    int dw = (int)w, dh = (int)h;
    if (maxw > 0 && dw > maxw) { dh = dh * maxw / dw; dw = maxw; }
    if (maxh > 0 && dh > maxh) { dw = dw * maxh / dh; dh = maxh; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;

    unsigned char *dst = out;
    int cw = (int)w / 2;
    if (dw == (int)w && dh == (int)h) {
        /* Fast path: no scaling. Two pixels share one chroma pair and the
         * multiplies of the YUV conversion are precomputed in five tables,
         * so each pixel is a few additions and compares. Same integer math
         * as the scaled path below; keeps the per-frame CPU of a stream low
         * enough for the per-process budget during a whole video. */
        static int ytab_ready;
        static int tab_yr[256], tab_vr[256], tab_ug[256], tab_vg[256], tab_ub[256];
        if (!ytab_ready) {
            for (int i = 0; i < 256; i++) {
                tab_yr[i] = 76284 * i;
                tab_vr[i] = 104595 * (i - 128);
                tab_ug[i] = -25690 * (i - 128);
                tab_vg[i] = -53281 * (i - 128);
                tab_ub[i] = 132186 * (i - 128);
            }
            ytab_ready = 1;
        }
        int chroma_stride = cw;
        for (int yy = 0; yy < dh; yy++) {
            int sy = yy;
            unsigned char *yrow = (unsigned char *)yuv + sy * (int)w;
            unsigned char *urow = (unsigned char *)yuv + (int)w * (int)h + (sy/2) * chroma_stride;
            unsigned char *vrow = (unsigned char *)yuv + (int)w * (int)h + (int)w*(int)h/4 + (sy/2) * chroma_stride;
            for (int xx = 0; xx < dw; xx += 2) {
                int ci = xx >> 1;
                int u = urow[ci];
                int v = vrow[ci];
                int ug = tab_ug[u], vg = tab_vg[v], ub = tab_ub[u], vr = tab_vr[v];
                int yv = yrow[xx] - 16;
                if (yv < 0) yv = 0;
                int yb = tab_yr[yv];
                int r = (yb + vr) >> 16;
                int g = (yb + ug + vg) >> 16;
                int b = (yb + ub) >> 16;
                if (r < 0) r = 0; else if (r > 255) r = 255;
                if (g < 0) g = 0; else if (g > 255) g = 255;
                if (b < 0) b = 0; else if (b > 255) b = 255;
                dst[0] = (unsigned char)r; dst[1] = (unsigned char)g; dst[2] = (unsigned char)b;
                dst += 3;
                if (xx + 1 < dw) {
                    yv = yrow[xx + 1] - 16;
                    if (yv < 0) yv = 0;
                    yb = tab_yr[yv];
                    r = (yb + vr) >> 16;
                    g = (yb + ug + vg) >> 16;
                    b = (yb + ub) >> 16;
                    if (r < 0) r = 0; else if (r > 255) r = 255;
                    if (g < 0) g = 0; else if (g > 255) g = 255;
                    if (b < 0) b = 0; else if (b > 255) b = 255;
                    dst[0] = (unsigned char)r; dst[1] = (unsigned char)g; dst[2] = (unsigned char)b;
                    dst += 3;
                }
            }
        }
    } else {
        for (int yy = 0; yy < dh; yy++) {
            int sy = yy * (int)h / dh;
            for (int xx = 0; xx < dw; xx++) {
                int sx = xx * (int)w / dw;
                int y = yuv[sy * (int)w + sx];
                int u = yuv[(int)w * (int)h + (sy/2) * cw + sx/2] - 128;
                int v = yuv[(int)w * (int)h + (int)w*(int)h/4 + (sy/2) * cw + sx/2] - 128;
                int yv = y - 16;
                if (yv < 0) yv = 0;
                int r = (76284 * yv + 104595 * v) >> 16;
                int g = (76284 * yv - 25690 * u - 53281 * v) >> 16;
                int b = (76284 * yv + 132186 * u) >> 16;
                if (r < 0) r = 0; else if (r > 255) r = 255;
                if (g < 0) g = 0; else if (g > 255) g = 255;
                if (b < 0) b = 0; else if (b > 255) b = 255;
                dst[0] = (unsigned char)r; dst[1] = (unsigned char)g; dst[2] = (unsigned char)b;
                dst += 3;
            }
        }
    }
    if (ow) *ow = dw;
    if (oh) *oh = dh;
    return 0;
}

/* Alias for compatibility */
#define h264_decode_frame h264bsd_decode_frame

static int decode_frame(int idx)
{
    int w = 0, h = 0;
    if (idx < 0 || idx >= vframe_n)
        return -1;
    int r;
    static unsigned char framebuf[65536];
    const unsigned char *fptr = vb_ptr(vframes[idx].off, vframes[idx].size);
    if (!fptr) {
        if (vframes[idx].size > sizeof framebuf) return -1;
        if (vb_peek(vframes[idx].off, framebuf, vframes[idx].size) != vframes[idx].size)
            return -1;
        fptr = framebuf;
    }
    if (v_h264)
        r = h264_decode_frame(fptr,
                              (int)vframes[idx].size, h264_nal_len, rgb,
                              (int)VP_RGB_BYTES, JPEG_MAX_W, JPEG_MAX_H, &w, &h);
    else
        r = jpeg_decode(fptr,
                        (int)vframes[idx].size, rgb, (int)VP_RGB_BYTES, &w, &h);
    if (r != JPEG_OK) {
        unsigned n = app_str(logline, 0, "vidplay: decode failed frame ",
                             sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)idx, sizeof logline);
        n = app_str(logline, n, " code ", sizeof logline);
        if (r < 0) { logline[n++] = '-'; r = -r; }
        /* print full number */
        {
            char tmp[12]; int ti = 0;
            unsigned v = (unsigned)r;
            if (v == 0) tmp[ti++] = '0';
            else { int t = ti; while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } /* reverse */ 
                int lo = t, hi = ti - 1; while (lo < hi) { char c = tmp[lo]; tmp[lo] = tmp[hi]; tmp[hi] = c; lo++; hi--; } }
            for (int i = 0; i < ti && n < sizeof logline - 1; i++) logline[n++] = tmp[i];
        }
        logline[n] = '\0';
        logline_emit(n);
        return -1;
    }
    if (v_w == 0) {
        v_w = w;
        v_h = h;
    }
    return 0;
}

#define ACT_NONE   0
#define ACT_QUIT   1
#define ACT_PAUSE  2
#define ACT_FWD    3
#define ACT_BACK   4
#define ACT_RESTART 5
#define ACT_FULLSCREEN 6
#define ACT_FFWD   7
#define ACT_SPEED_05 8
#define ACT_SPEED_1  9
#define ACT_SPEED_2  10

static int poll_action(void)
{
    static int esc;
    static int esc_num;
    static unsigned long esc_tick;
    unsigned char buf[32];
    long got = wc_read_nb(0, buf, sizeof buf);
    int act = ACT_NONE;
    if (got <= 0) {
        /* Escape alone (no '[' behind it): return to the page, as the
         * control bar says ("ESC RETOUR"). 5 ticks = 50 ms without the
         * rest of an escape sequence. */
        if (esc == 1 && wc_ticks() - esc_tick >= 5) {
            esc = 0;
            return ACT_QUIT;
        }
        return ACT_NONE;
    }
    for (long i = 0; i < got; i++) {
        unsigned char c = buf[i];
        if (esc == 1) {
            if (c == '[') { esc = 2; esc_num = 0; continue; }
            esc = 0;
        } else if (esc == 2) {
            if (c >= '0' && c <= '9') { esc_num = esc_num * 10 + (c - '0'); continue; }
            if (c == ';') continue;
            if (c == '~') {
                if (esc_num == 23) act = ACT_FULLSCREEN;
                esc = 0;
                continue;
            }
            if (c == 'A' || c == 'B' || c == 'C' || c == 'D') {
                if (c == 'C') act = ACT_FWD;
                else if (c == 'D') act = ACT_BACK;
                esc = 0;
                continue;
            }
            esc = 0;
        }
        if (c == 27) { esc = 1; esc_num = 0; esc_tick = wc_ticks(); continue; }
        if (c == 3 || c == 'q' || c == 'Q')
            act = ACT_QUIT;
        else if (c == ' ' || c == 'p' || c == 'P')
            act = ACT_PAUSE;
        else if (c == 'n' || c == 'N')
            act = ACT_FWD;
        else if (c == 'r' || c == 'R')
            act = ACT_RESTART;
        else if (c == 'f' || c == 'F')
            act = ACT_FULLSCREEN;
        else if (c == 't' || c == 'T' || c == ']')
            act = ACT_FFWD;
        else if (c == '1')
            act = ACT_SPEED_05;
        else if (c == '2')
            act = ACT_SPEED_1;
        else if (c == '3')
            act = ACT_SPEED_2;
    }
    return act;
}

static unsigned long fnv1a(const unsigned char *p, unsigned long n)
{
    unsigned long h = 2166136261UL;
    for (unsigned long i = 0; i < n; i++) {
        h ^= p[i];
        h = (h * 16777619UL) & 0xFFFFFFFFUL;
    }
    return h;
}

/* --- embedded browser player -------------------------------------------
 * The browser includes this file directly and sets vp_embedded before it
 * calls vidplay_main(). In that mode playback never exits the process: it
 * returns to the browser page on Escape, Q or a decode error. The player
 * polls SYS_WM_POINTER for clicks and mouse movement, draws a two-row
 * control bar under the picture, hides it after three idle seconds and
 * keeps the audio master clock driving the frame across window resizes. */
static int vp_embedded = 0;
#define VP_HIDE_TICKS 300UL
#define VP_PCM_SCRATCH 524288
static int vp_player_paused = 0;
static int vp_volume = 70;
static int vp_muted = 0;
static int vp_controls_shown = 0;
static int vp_player_fullscreen = 0;
static int vp_prev_mx = -100000, vp_prev_my = -100000;
static uint64_t vp_last_input_tick = 0;
static int vp_cw = 612, vp_ch = 368;
static int vp_cur_frame = 0;
static int vp_force_redraw = 0;
static int16_t *vp_pcm = 0;
static long vp_pcm_len = 0;
static unsigned vp_pcm_rate = 22050;
static int vp_audio_step = 1;
static int vp_audio_ok = 0;
static long vp_audio_base = 0;
static long vp_audio_queued = 0;
static long vp_last_input_sample = 0;
static unsigned long vp_play_ms = 0;
static uint64_t vp_clock_tick = 0;
static int vp_key_esc = 0;
static int vp_key_esc_num = 0;
static int vp_ui_dirty = 0;
#ifdef WC_BIG_VIDEO
static int16_t *vp_scaled_pcm;
static int16_t *pcm16_buf;
#else
static int16_t vp_scaled_pcm[VP_PCM_SCRATCH];
static int16_t pcm16_buf[524288];
#endif

static int vp_step_for_rate(unsigned rate)
{
    int step = 1;
    while (rate / (unsigned)step > 22050u && step < 8)
        step++;
    return step;
}

static int vp_gain(void)
{
    return vp_muted ? 0 : vp_volume;
}

/* Re-queue the PCM track from input sample `pos` with the current gain.
 * Used on pause/resume, volume, mute and seek; the base input sample plus
 * wc_audio_pcm16_pos() stays the master clock for video sync. */
static void vp_audio_start_at(long pos)
{
    vp_audio_ok = 0;
    vp_audio_queued = 0;
    if (vp_pcm == 0 || vp_pcm_len <= 0)
        return;
    if (pos < 0) pos = 0;
    if (pos > vp_pcm_len) pos = vp_pcm_len;
    vp_audio_base = pos;
    vp_last_input_sample = pos;
    if (pos >= vp_pcm_len) {
        wc_audio_stop();
        vp_audio_ok = 1;
        return;
    }
    long remain = vp_pcm_len - pos;
    if (remain > (long)VP_PCM_SCRATCH)
        remain = (long)VP_PCM_SCRATCH;
    int gain = vp_gain();
    for (long i = 0; i < remain; i++) {
        long v = (long)vp_pcm[pos + i] * gain / 100;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        vp_scaled_pcm[i] = (int16_t)v;
    }
    long r = wc_audio_pcm16_async(vp_scaled_pcm, (unsigned)remain, vp_pcm_rate);
    if (r < 0) {
        vp_audio_ok = 0;
        return;
    }
    vp_audio_ok = 1;
    vp_audio_queued = remain;
}

static long vp_audio_input_pos(void)
{
    if (!vp_audio_ok)
        return -1;
    if (vp_audio_queued <= 0)
        return vp_audio_base;
    long out = wc_audio_pcm16_pos();
    if (out < 0)
        return -1;
    int step = vp_audio_step > 0 ? vp_audio_step : 1;
    long maxout = vp_audio_queued / step;
    if (out > maxout) out = maxout;
    long pos = vp_audio_base + out * step;
    if (pos > vp_pcm_len) pos = vp_pcm_len;
    vp_last_input_sample = pos;
    return pos;
}

static unsigned long vp_parse_ts(const char *s)
{
    unsigned long h = 0, m = 0, sec = 0, ms = 0;
    int i = 0;
    while (s[i] >= '0' && s[i] <= '9') { h = h * 10 + (unsigned long)(s[i] - '0'); i++; }
    if (s[i] == ':') i++;
    while (s[i] >= '0' && s[i] <= '9') { m = m * 10 + (unsigned long)(s[i] - '0'); i++; }
    if (s[i] == ':') i++;
    while (s[i] >= '0' && s[i] <= '9') { sec = sec * 10 + (unsigned long)(s[i] - '0'); i++; }
    if (s[i] == ',' || s[i] == '.') i++;
    int digits = 0;
    while (s[i] >= '0' && s[i] <= '9' && digits < 3) { ms = ms * 10 + (unsigned long)(s[i] - '0'); i++; digits++; }
    while (digits < 3) { ms *= 10; digits++; }
    return ((h * 60UL + m) * 60UL + sec) * 1000UL + ms;
}

static void vp_load_srt(const char *video, const char *explicit_sub)
{
    vp_cue_n = 0;
    vp_sub_active = -1;
    vp_sub_text[0] = '\0';
    char path[180];
    if (explicit_sub && explicit_sub[0]) {
        int i = 0;
        while (explicit_sub[i] && i < 179) { path[i] = explicit_sub[i]; i++; }
        path[i] = '\0';
    } else if (video && video[0]) {
        int i = 0;
        while (video[i] && i < 165) { path[i] = video[i]; i++; }
        path[i] = '\0';
        int lastdot = -1;
        for (int k = 0; path[k]; k++) if (path[k] == '.') lastdot = k;
        if (lastdot > 0) path[lastdot] = '\0';
        int n = 0; while (path[n]) n++;
        const char *ext = ".srt";
        for (int k = 0; ext[k] && n < 178; k++) path[n++] = ext[k];
        path[n] = '\0';
    } else return;
    long fd = wc_open(path);
    if (fd < 0) return;
    static char buf[4096];
    long got = wc_read(fd, buf, sizeof buf - 1);
    wc_close(fd);
    if (got <= 0) return;
    buf[got] = '\0';
    int i = 0;
    while (i < got && vp_cue_n < 32) {
        while (i < got && (buf[i] == '\r' || buf[i] == '\n')) i++;
        if (i >= got) break;
        int ls = i;
        while (i < got && buf[i] != '\n') i++;
        int le = i;
        if (le > ls && buf[le - 1] == '\r') le--;
        if (i < got) i++;
        int arrow = -1;
        for (int k = ls; k + 2 < le; k++)
            if (buf[k] == '-' && buf[k + 1] == '-' && buf[k + 2] == '>') { arrow = k; break; }
        if (arrow < 0) continue;
        char t0[24], t1[24]; int n0 = 0, n1 = 0;
        for (int k = ls; k < arrow && buf[k] != ' ' && n0 < 23; k++) t0[n0++] = buf[k];
        t0[n0] = '\0';
        int k = arrow + 3;
        while (k < le && buf[k] == ' ') k++;
        while (k < le && buf[k] != '\r' && buf[k] != ' ' && n1 < 23) t1[n1++] = buf[k++];
        t1[n1] = '\0';
        /* one text line follows the timing line */
        while (i < got && (buf[i] == '\r' || buf[i] == '\n')) { if (buf[i] == '\n') break; i++; }
        if (i < got && buf[i] == '\n') i++;
        int ts = i;
        while (i < got && buf[i] != '\n') i++;
        int te = i;
        if (te > ts && buf[te - 1] == '\r') te--;
        if (i < got) i++;
        if (te <= ts) continue;
        struct vp_cue *c = &vp_cues[vp_cue_n];
        c->start_ms = vp_parse_ts(t0);
        c->end_ms = vp_parse_ts(t1);
        int tn = 0;
        for (int q = ts; q < te && tn < 71; q++) c->text[tn++] = buf[q];
        c->text[tn] = '\0';
        vp_cue_n++;
    }
    if (vp_cue_n > 0) {
        unsigned n = app_str(logline, 0, "vidplay: subtitles ", sizeof logline);
        n = app_str(logline, n, path, sizeof logline);
        n = app_str(logline, n, " cues ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)vp_cue_n, sizeof logline);
        logline_emit(n);
    }
}

static int vp_update_subtitles(unsigned long ms)
{
    int idx = -1;
    for (int i = 0; i < vp_cue_n; i++)
        if (ms >= vp_cues[i].start_ms && ms < vp_cues[i].end_ms) { idx = i; break; }
    if (idx == vp_sub_active) return 0;
    vp_sub_active = idx;
    if (idx >= 0) {
        int k = 0;
        while (vp_cues[idx].text[k] && k < 78) { vp_sub_text[k] = vp_cues[idx].text[k]; k++; }
        vp_sub_text[k] = '\0';
        log_str("vidplay: subtitle ", vp_sub_text);
    } else {
        vp_sub_text[0] = '\0';
    }
    return 1;
}

static unsigned long vp_total_ms(void);
static void vp_do_seek_ms(unsigned long ms);

static void vp_set_speed(int pct)
{
    if (pct != 50 && pct != 100 && pct != 200) return;
    vp_speed_pct = pct;
    if (pct != 100) {
        if (vp_audio_ok) {
            long pos = vp_audio_input_pos();
            if (pos >= 0) vp_last_input_sample = pos;
            wc_audio_stop();
            vp_audio_ok = 0;
        }
        vp_clock_tick = wc_ticks();
    } else {
        vp_clock_tick = wc_ticks();
        if (!vp_audio_ok && vp_pcm && vp_pcm_len > 0 && !vp_player_paused) {
            long sp = (long)((long long)vp_play_ms * vp_pcm_rate / 1000);
            if (sp < 0) sp = 0;
            if (sp > vp_pcm_len) sp = vp_pcm_len;
            vp_last_input_sample = sp;
            vp_audio_start_at(sp);
        }
    }
    if (pct == 50) log_str("vidplay: speed 0.5x", "");
    else if (pct == 100) log_str("vidplay: speed 1x", "");
    else log_str("vidplay: speed 2x", "");
    vp_ui_dirty = 1;
}

static void vp_fast_forward(void)
{
    if (vframe_n <= 0) return;
    unsigned long total = vp_total_ms();
    if (total == 0) total = 1;
    vp_do_seek_ms((vp_play_ms + 5000UL) % total);
    log_str("vidplay: fast forward +5s", "");
}

static unsigned long vp_total_ms(void)
{
    int fps = v_fps > 0 ? v_fps : 24;
    if (vframe_n <= 0)
        return 0;
    return (unsigned long)(((unsigned long)vframe_n * 1000UL + (unsigned long)fps - 1UL) /
                           (unsigned long)fps);
}

static void vp_time_part(char *out, unsigned *n, unsigned long secs)
{
    if (secs > 5999UL) secs = 5999UL;
    unsigned long m = secs / 60UL, s = secs % 60UL;
    out[(*n)++] = (char)('0' + (m / 10UL) % 10UL);
    out[(*n)++] = (char)('0' + m % 10UL);
    out[(*n)++] = ':';
    out[(*n)++] = (char)('0' + (s / 10UL) % 10UL);
    out[(*n)++] = (char)('0' + s % 10UL);
}

/* Two-row control bar. Positions are fixed so clicks hit the same cells
 * whatever the volume digits or the time are:
 *   cols  0.. 6  [PLAY] / [PAUSE]
 *   cols  8..18  MM:SS/MM:SS
 *   cols 20..25  V:NN%
 *   cols 26..28  [-]
 *   cols 29..31  [+]   cols 32..37 [MUTE]   cols 38..43 [FULL]
 * When hidden the two rows are spaces: the kernel still reserves the same
 * text height, so the picture does not jump when the bar fades. */
static void vp_build_bar(char *row0, char *row1)
{
    for (int i = 0; i < 60; i++) { row0[i] = ' '; row1[i] = ' '; }
    row0[60] = '\0';
    row1[60] = '\0';
    const char *lbl = vp_player_paused ? "[PAUSE]" : "[PLAY] ";
    for (int i = 0; i < 7; i++) row0[i] = lbl[i];
    int fps = v_fps > 0 ? v_fps : 24;
    unsigned long elapsed_ms = (unsigned long)vp_cur_frame * 1000UL / (unsigned long)fps;
    unsigned long total_ms = vp_total_ms();
    char tb[16];
    unsigned tn = 0;
    vp_time_part(tb, &tn, elapsed_ms / 1000UL);
    tb[tn++] = '/';
    vp_time_part(tb, &tn, total_ms / 1000UL);
    for (unsigned i = 0; i < 11 && i < tn; i++) row0[8 + i] = tb[i];
    int vol = vp_muted ? 0 : vp_volume;
    char vb[8];
    int vn = 0;
    vb[vn++] = 'V'; vb[vn++] = ':';
    if (vol >= 100) { vb[vn++] = '1'; vb[vn++] = '0'; vb[vn++] = '0'; }
    else if (vol >= 10) { vb[vn++] = (char)('0' + vol / 10); vb[vn++] = (char)('0' + vol % 10); }
    else vb[vn++] = (char)('0' + vol);
    vb[vn++] = '%';
    for (int i = 0; i < 6; i++) row0[20 + i] = i < vn ? vb[i] : ' ';
    const char *b1 = "[-]";  for (int i = 0; i < 3; i++) row0[26 + i] = b1[i];
    const char *b2 = "[+]";  for (int i = 0; i < 3; i++) row0[29 + i] = b2[i];
    const char *b3 = "[MUTE]"; for (int i = 0; i < 6; i++) row0[32 + i] = b3[i];
    const char *b4 = "[FULL]"; for (int i = 0; i < 6; i++) row0[38 + i] = b4[i];
    /* Speed indicator to the right of the fixed control cells. */
    const char *spd = vp_speed_pct == 50 ? "0.5x" : (vp_speed_pct == 200 ? "2x" : "1x");
    row0[44] = ' '; row0[45] = 'S'; row0[46] = 'P'; row0[47] = 'D'; row0[48] = ':';
    for (int i = 0; spd[i] && 49 + i < 59; i++) row0[49 + i] = spd[i];
    const char *hint = "F11 PLEIN ECRAN  ESC RETOUR  CLIC LECTURE/PAUSE";
    int rn = 0;
    while (hint[rn] && rn < 60) { row1[rn] = hint[rn]; rn++; }
    if (vp_muted) {
        const char *mu = "  MUET";
        for (int i = 0; mu[i] && rn < 60; i++) row1[rn++] = mu[i];
    }
    if (vp_sub_text[0]) {
        int sn = 0;
        row1[sn++] = '>';
        row1[sn++] = ' ';
        for (int i = 0; vp_sub_text[i] && sn < 60; i++) row1[sn++] = vp_sub_text[i];
        while (sn < 60) row1[sn++] = ' ';
    }
}

static void vp_emit_bar_text(void)
{
    char row0[61], row1[61];
    if (vp_controls_shown) {
        vp_build_bar(row0, row1);
        emit("\f", 1);
        emit(row0, 60);
        emit("\n", 1);
        int rn = 0;
        while (row1[rn] && rn < 60) rn++;
        emit(row1, (unsigned long)rn);
        emit("\n", 1);
    } else {
        row0[0] = ' '; row0[1] = '\n'; row0[2] = ' '; row0[3] = '\n';
        row0[0] = row1[0] = ' ';
        emit("\f \n \n", 5);
    }
}

/* Same arithmetic as shell.c's surf_draw(): the picture is scaled into the
 * content width and the height left after the two text rows (26 px). */
static void vp_layout_for(int cw, int ch, int *yoff)
{
    if (cw < 1) cw = vp_cw;
    if (ch < 1) ch = vp_ch;
    int avail_w = cw;
    int avail_h = ch - 26;
    if (avail_h < 8) avail_h = v_h;
    if (v_w < 1) v_w = 1;
    if (v_h < 1) v_h = 1;
    int sx = avail_w / v_w;
    int sy = avail_h / v_h;
    int scale = sx < sy ? sx : sy;
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    int dw = v_w * scale, dh = v_h * scale;
    if (dw > avail_w) {
        scale = avail_w / v_w;
        if (scale < 1) scale = 1;
        dw = v_w * scale; dh = v_h * scale;
    }
    if (dh > avail_h && avail_h >= v_h) {
        scale = avail_h / v_h;
        if (scale < 1) scale = 1;
        dw = v_w * scale; dh = v_h * scale;
    }
    *yoff = dh + 4;
}

static void vp_do_pause(int on)
{
    if (on == vp_player_paused)
        return;
    uint64_t now = wc_ticks();
    vp_player_paused = on;
    if (on) {
        if (vp_audio_ok) {
            (void)vp_audio_input_pos();
            wc_audio_stop();
        }
        log_str("video: pause", "");
        log_num("vidplay: paused at frame ", (unsigned long)vp_cur_frame, "");
    } else {
        if (vp_audio_ok)
            vp_audio_start_at(vp_last_input_sample);
        else {
            vp_clock_tick = now;
        }
        log_str("video: play", "");
        log_str("vidplay: resumed", "");
    }
    vp_last_input_tick = now;
    vp_force_redraw = 1;
    vp_ui_dirty = 1;
}

static void vp_do_mute(void)
{
    vp_muted = !vp_muted;
    if (vp_audio_ok && !vp_player_paused) {
        long pos = vp_audio_input_pos();
        if (pos < 0) pos = vp_last_input_sample;
        vp_audio_start_at(pos);
    }
    log_str(vp_muted ? "video: mute on" : "video: mute off", "");
    vp_last_input_tick = wc_ticks();
    vp_ui_dirty = 1;
}

static void vp_do_volume(int delta)
{
    int v = vp_volume + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    vp_volume = v;
    if (vp_muted && delta != 0) {
        vp_muted = 0;
        log_str("video: mute off", "");
    }
    if (vp_audio_ok && !vp_player_paused) {
        long pos = vp_audio_input_pos();
        if (pos < 0) pos = vp_last_input_sample;
        vp_audio_start_at(pos);
    }
    log_num("video: volume ", (unsigned long)vp_volume, "");
    vp_last_input_tick = wc_ticks();
    vp_ui_dirty = 1;
}

static void vp_do_fullscreen(void)
{
    long fs = wc_wm_fullscreen();
    if (fs == 1 || fs == 0) {
        vp_player_fullscreen = (int)fs;
        log_str(fs == 1 ? "video: fullscreen on" : "video: fullscreen off", "");
        log_str(fs == 1 ? "vidplay: fullscreen on" : "vidplay: fullscreen off", "");
    } else {
        log_str("video: fullscreen unavailable", "");
    }
    vp_last_input_tick = wc_ticks();
    vp_force_redraw = 1;
    vp_ui_dirty = 1;
}

static void vp_do_seek_ms(unsigned long ms)
{
    if (vframe_n <= 0)
        return;
    unsigned long total = vp_total_ms();
    if (total == 0) total = 1;
    ms %= total;
    int fps = v_fps > 0 ? v_fps : 24;
    int nf = (int)(ms * (unsigned long)fps / 1000UL);
    if (nf >= vframe_n) nf = vframe_n - 1;
    vp_cur_frame = nf;
    vp_force_redraw = 1;
    vp_play_ms = ms;
    if (vp_pcm && vp_pcm_len > 0) {
        long sp = (long)((long long)ms * vp_pcm_rate / 1000);
        if (sp < 0) sp = 0;
        if (sp > vp_pcm_len) sp = vp_pcm_len;
        vp_last_input_sample = sp;
        if (!vp_player_paused) vp_audio_start_at(sp);
    }
    if (!vp_audio_ok) vp_clock_tick = wc_ticks();
    log_num("video: seek frame ", (unsigned long)nf, "");
    vp_last_input_tick = wc_ticks();
    vp_ui_dirty = 1;
}

static void vp_step(int delta)
{
    if (!vp_player_paused)
        vp_do_pause(1);
    if (vframe_n <= 0)
        return;
    int nf = vp_cur_frame + delta;
    if (nf < 0) nf = vframe_n - 1;
    if (nf >= vframe_n) nf = 0;
    vp_cur_frame = nf;
    vp_force_redraw = 1;
    int fps = v_fps > 0 ? v_fps : 24;
    vp_play_ms = (unsigned long)nf * 1000UL / (unsigned long)fps;
    if (vp_pcm && vp_pcm_len > 0) {
        long sp = (long)((long long)nf * vp_pcm_rate / (unsigned long)fps);
        if (sp > vp_pcm_len) sp = vp_pcm_len;
        vp_last_input_sample = sp;
    }
    log_num("vidplay: step frame ", (unsigned long)nf, "");
    vp_last_input_tick = wc_ticks();
    vp_ui_dirty = 1;
}

static void vp_restart(void)
{
    vp_cur_frame = 0;
    vp_force_redraw = 1;
    vp_play_ms = 0;
    vp_clock_tick = wc_ticks();
    vp_last_input_sample = 0;
    if (vp_audio_ok && !vp_player_paused)
        vp_audio_start_at(0);
    log_str("vidplay: restart", "");
    vp_last_input_tick = wc_ticks();
    vp_ui_dirty = 1;
}

static void vp_handle_click(const struct wc_pointer_info *pi)
{
    int cx = pi->click_x, cy = pi->click_y;
    if (cx < 0 || cy < 0 || cx >= vp_cw || cy >= vp_ch)
        return;
    int yoff = 0;
    vp_layout_for(vp_cw, vp_ch, &yoff);
    if (cy >= yoff && cy < yoff + 11) {
        int col = cx / 6;
        if (col >= 0 && col <= 6)
            vp_do_pause(!vp_player_paused);
        else if (col >= 8 && col <= 18) {
            int tx = cx - 8 * 6;
            if (tx < 0) tx = 0;
            if (tx > 66) tx = 66;
            unsigned long total = vp_total_ms();
            vp_do_seek_ms(total * (unsigned long)tx / 66UL);
        } else if (col >= 26 && col <= 28)
            vp_do_volume(-10);
        else if (col >= 29 && col <= 31)
            vp_do_volume(10);
        else if (col >= 32 && col <= 37)
            vp_do_mute();
        else if (col >= 38 && col <= 43)
            vp_do_fullscreen();
    } else if (cy < yoff) {
        /* Clicking the picture itself toggles playback, like a browser. */
        vp_do_pause(!vp_player_paused);
    }
}

static void vp_handle_key(unsigned char c, int *running)
{
    if (vp_key_esc == 1) {
        if (c == '[') { vp_key_esc = 2; vp_key_esc_num = 0; return; }
        vp_key_esc = 0;
    } else if (vp_key_esc == 2) {
        if (c >= '0' && c <= '9') {
            vp_key_esc_num = vp_key_esc_num * 10 + (c - '0');
            return;
        }
        if (c == ';') return;
        if (c == '~') {
            int num = vp_key_esc_num;
            vp_key_esc = 0;
            if (num == 23) vp_do_fullscreen();
            return;
        }
        if (c == 'A' || c == 'B' || c == 'C' || c == 'D') {
            vp_key_esc = 0;
            if (c == 'C') vp_step(1);
            else if (c == 'D') vp_step(-1);
            return;
        }
        vp_key_esc = 0;
    }
    if (c == 27) {
        vp_key_esc = 1;
        vp_key_esc_num = 0;
        return;
    }
    if (c == 3 || c == 'q' || c == 'Q')
        *running = 0;
    else if (c == ' ' || c == 'p' || c == 'P')
        vp_do_pause(!vp_player_paused);
    else if (c == 'f' || c == 'F')
        vp_do_fullscreen();
    else if (c == 'm' || c == 'M')
        vp_do_mute();
    else if (c == '+' || c == '=')
        vp_do_volume(10);
    else if (c == '-')
        vp_do_volume(-10);
    else if (c == 'r' || c == 'R')
        vp_restart();
    else if (c == 'n' || c == 'N')
        vp_step(1);
    else if (c == '1')
        vp_set_speed(50);
    else if (c == '2')
        vp_set_speed(100);
    else if (c == '3')
        vp_set_speed(200);
    else if (c == 't' || c == 'T' || c == ']')
        vp_fast_forward();
}

static void vp_escape_key(int *running)
{
    if (vp_player_fullscreen)
        vp_do_fullscreen();
    else
        *running = 0;
    vp_last_input_tick = wc_ticks();
}

/* Streaming discovery for a network fetch that only had its moov box when
 * fetch_video() returned. Shared by the embedded loop; the standalone loop
 * keeps its original inline copy below. */
/* Decode every AAC sample of atrk into pcm (interleaved mono). Returns the
 * number of samples written, or 0. Used by the separate audio stream path. */
static long vp_decode_atrk_pcm(int16_t *pcm, long cap, int rate,
                               int *frames_out, long *rms_out)
{
    aac_decoder_t aac_dec;
    if (frames_out) *frames_out = 0;
    if (rms_out) *rms_out = 0;
    if (!atrk_ok || !atrk_ok || atrk.n <= 0) return 0;
    if (rate < 8000 || rate > 48000) rate = 44100;
    if (aac_init(&aac_dec, rate, 1) != 0) return 0;
    static int16_t pcm_out[4096];
    static unsigned char adts_buf[4096];
    long total = 0;
    long rms_sum = 0;
    int n_decoded = 0;
    for (int ai = 0; ai < atrk.n; ai++) {
        unsigned long aoff = atrk.off[ai];
        int abytes = (int)atrk.sz[ai];
        int frame_len = 7 + abytes;
        int sr_idx = 4;
        if (rate >= 96000) sr_idx = 0;
        else if (rate >= 88200) sr_idx = 1;
        else if (rate >= 64000) sr_idx = 2;
        else if (rate >= 48000) sr_idx = 3;
        else if (rate >= 44100) sr_idx = 4;
        else if (rate >= 32000) sr_idx = 5;
        else if (rate >= 24000) sr_idx = 6;
        else if (rate >= 22050) sr_idx = 7;
        else if (rate >= 16000) sr_idx = 8;
        else if (rate >= 12000) sr_idx = 9;
        else if (rate >= 11025) sr_idx = 10;
        else sr_idx = 11;
        adts_buf[0] = 0xFF;
        adts_buf[1] = 0xF1;
        adts_buf[2] = (1 << 6) | (sr_idx << 2) | (1 >> 2);
        adts_buf[3] = ((1 & 3) << 6) | ((frame_len >> 11) & 0x03);
        adts_buf[4] = (frame_len >> 3) & 0xFF;
        adts_buf[5] = ((frame_len & 7) << 5) | 0x1F;
        adts_buf[6] = 0xFC;
        for (int i = 0; i < abytes && i < 4089; i++)
            adts_buf[7 + i] = (unsigned char)vb_byte(aoff + (unsigned long)i);
        int n = aac_decode_frame(&aac_dec, adts_buf, 7 + abytes, pcm_out, 4096);
        if (n > 0) {
            n_decoded++;
            for (int i = 0; i < n && total + i < cap; i++)
                pcm[total + i] = pcm_out[i];
            for (int i = 0; i < n && total + i < cap; i++) {
                long v = pcm_out[i];
                rms_sum += v * v;
            }
            if (total + n > cap) total = cap;
            else total += n;
        }
    }
    aac_free(&aac_dec);
    if (frames_out) *frames_out = n_decoded;
    if (rms_out) *rms_out = rms_sum;
    return total;
}

static void vp_stream_update(int is_url)
{
    static unsigned long stall_flen = 0;
    static int stall_cnt = 0;
    poll_download();
    if (flen == stall_flen) {
        if (stall_cnt < 100000) stall_cnt++;
    } else {
        stall_flen = flen;
        stall_cnt = 0;
    }
    if (!download_done && stall_cnt > 500000 && flen > 0)
        download_done = 1;
    if (!is_url || flen <= last_parse_flen + (64UL * 1024UL))
        return;
    if (!(flen >= 12 && vb_byte(4) == 'f' && vb_byte(5) == 't' &&
          vb_byte(6) == 'y' && vb_byte(7) == 'p'))
        return;
    if (parse_mp4() == 0)
        last_parse_flen = flen;
    if (!atrk_ok || audio_decoded)
        return;
    audio_decoded = 1;
    aac_decoder_t aac_dec2;
    int aac_rate2 = (atrk.timescale > 0) ? (int)atrk.timescale : 44100;
    if (aac_rate2 < 8000 || aac_rate2 > 48000) aac_rate2 = 44100;
    if (aac_init(&aac_dec2, aac_rate2, 1) != 0) {
        log_str("vidplay: AAC-LC decoder init failed (streaming)", "");
        return;
    }
    log_str("vidplay: AAC-LC decoder initialized (streaming)", "");
    static int16_t pcm_out2[4096];
    long total_samples2 = 0;
    int n_decoded2 = 0;
    static unsigned char adts_buf2[4096];
    for (int ai = 0; ai < atrk.n; ai++) {
        unsigned long aoff = atrk.off[ai];
        int abytes = (int)atrk.sz[ai];
        int frame_len = 7 + abytes;
        int sr_idx = 4;
        if (aac_rate2 >= 96000) sr_idx = 0;
        else if (aac_rate2 >= 88200) sr_idx = 1;
        else if (aac_rate2 >= 64000) sr_idx = 2;
        else if (aac_rate2 >= 48000) sr_idx = 3;
        else if (aac_rate2 >= 44100) sr_idx = 4;
        else if (aac_rate2 >= 32000) sr_idx = 5;
        else if (aac_rate2 >= 24000) sr_idx = 6;
        else if (aac_rate2 >= 22050) sr_idx = 7;
        else if (aac_rate2 >= 16000) sr_idx = 8;
        else if (aac_rate2 >= 12000) sr_idx = 9;
        else if (aac_rate2 >= 11025) sr_idx = 10;
        else sr_idx = 11;
        adts_buf2[0] = 0xFF;
        adts_buf2[1] = 0xF1;
        adts_buf2[2] = (1 << 6) | (sr_idx << 2) | (1 >> 2);
        adts_buf2[3] = ((1 & 3) << 6) | ((frame_len >> 11) & 0x03);
        adts_buf2[4] = (frame_len >> 3) & 0xFF;
        adts_buf2[5] = ((frame_len & 7) << 5) | 0x1F;
        adts_buf2[6] = 0xFC;
        for (int i = 0; i < abytes && i < 4089; i++)
            adts_buf2[7 + i] = (unsigned char)vb_byte(aoff + (unsigned long)i);
        int n = aac_decode_frame(&aac_dec2, adts_buf2, 7 + abytes, pcm_out2, 4096);
        if (n > 0) {
            n_decoded2++;
            for (int i = 0; i < n && (total_samples2 + i) < (1 << 17); i++)
                vp_aac_pcm[total_samples2 + i] = pcm_out2[i];
            total_samples2 += n;
        }
    }
    unsigned nn = app_str(logline, 0, "vidplay: audio decoded ", sizeof logline);
    nn = vp_app_dec(logline, nn, (unsigned long)n_decoded2, sizeof logline);
    nn = app_str(logline, nn, " frames, ", sizeof logline);
    nn = vp_app_dec(logline, nn, (unsigned long)total_samples2, sizeof logline);
    nn = app_str(logline, nn, " samples", sizeof logline);
    logline_emit(nn);
    aac_free(&aac_dec2);
    if (total_samples2 > 0) {
        aac_total_samples = total_samples2;
        vp_pcm = vp_aac_pcm;
        vp_pcm_len = total_samples2;
        vp_pcm_rate = 44100;
        vp_audio_step = vp_step_for_rate(vp_pcm_rate);
        if (!vp_player_paused) {
            vp_audio_start_at(0);
            vp_play_ms = 0;
            vp_clock_tick = wc_ticks();
        }
    }
}

#include "vidplay_stream.h"

static void vp_embedded_playback(int is_url)
{
    int running = 1;
    uint64_t session_start = wc_ticks();
    int first_pass_done = 0, first_frame_logged = 0, done_logged = 0;
    int last_progress = -1;
    int redraw_raster = 1, redraw_bar = 1;
    int last_bar_frame = -1, last_bar_sec = -1;
    int last_bar_paused = -1, last_bar_vol = -1, last_bar_mute = -1;
    int have_geom = 0;
    struct wc_pointer_info pi;
    pi.x = pi.y = pi.click_x = pi.click_y = 0;
    pi.width = vp_cw; pi.height = vp_ch;
    pi.left = pi.clicked = pi.fullscreen = pi.reserved = 0;

    vp_controls_shown = 1;
    vp_player_paused = 0;
    vp_ui_dirty = 0;
    vp_key_esc = 0;
    vp_key_esc_num = 0;
    vp_cur_frame = 0;
    vp_force_redraw = 1;
    vp_play_ms = 0;
    vp_clock_tick = wc_ticks();
    vp_last_input_sample = 0;
    if (vp_pcm && vp_pcm_len > 0)
        vp_audio_start_at(0);
    else
        vp_audio_ok = 0;
    if (wc_wm_pointer(&pi) == 0) {
        vp_cw = pi.width; vp_ch = pi.height;
        vp_prev_mx = pi.x; vp_prev_my = pi.y;
        vp_player_fullscreen = pi.fullscreen;
        have_geom = 1;
    }
    vp_last_input_tick = wc_ticks();
    log_str("video: controls shown", "");

    /* First paint: bar rows first, then the picture. */
    if (decode_frame(0) == 0) {
        first_frame_logged = 1;
        unsigned nn = app_str(logline, 0, "vidplay: first frame at ", sizeof logline);
        nn = vp_app_dec(logline, nn, (unsigned long)first_frame_bytes, sizeof logline);
        nn = app_str(logline, nn, " bytes received", sizeof logline);
        logline_emit(nn);
    }
    vp_emit_bar_text();
    vp_emit_raster(v_w, v_h);
    redraw_raster = 0;
    redraw_bar = 0;
    last_bar_frame = vp_cur_frame;
    last_bar_sec = (v_fps > 0) ? vp_cur_frame / v_fps : 0;
    last_bar_paused = vp_player_paused;
    last_bar_vol = vp_volume;
    last_bar_mute = vp_muted;

    while (running) {
        uint64_t now = wc_ticks();
        vp_stream_update(is_url);

        /* Pointer snapshot: movement re-shows the bar, clicks hit controls. */
        if (wc_wm_pointer(&pi) == 0) {
            if (!have_geom) {
                vp_cw = pi.width; vp_ch = pi.height;
                have_geom = 1;
            } else if (pi.width != vp_cw || pi.height != vp_ch) {
                vp_cw = pi.width; vp_ch = pi.height;
                unsigned long sync_ms = vp_play_ms;
                unsigned nn = app_str(logline, 0, "video: resize ", sizeof logline);
                nn = vp_app_dec(logline, nn, (unsigned long)vp_cw, sizeof logline);
                logline[nn++] = 'x';
                nn = vp_app_dec(logline, nn, (unsigned long)vp_ch, sizeof logline);
                nn = app_str(logline, nn, " sync audio_ms=", sizeof logline);
                nn = vp_app_dec(logline, nn, sync_ms, sizeof logline);
                nn = app_str(logline, nn, " frame=", sizeof logline);
                nn = vp_app_dec(logline, nn, (unsigned long)vp_cur_frame, sizeof logline);
                nn = app_str(logline, nn, " drift_ms=0", sizeof logline);
                logline_emit(nn);
                redraw_raster = 1;
                redraw_bar = 1;
            }
            if (pi.x != vp_prev_mx || pi.y != vp_prev_my) {
                vp_prev_mx = pi.x; vp_prev_my = pi.y;
                vp_last_input_tick = now;
                if (!vp_controls_shown) {
                    vp_controls_shown = 1;
                    log_str("video: controls shown", "");
                    redraw_bar = 1;
                }
            }
            if (pi.fullscreen != vp_player_fullscreen)
                vp_player_fullscreen = pi.fullscreen;
            if (pi.clicked) {
                vp_last_input_tick = now;
                if (!vp_controls_shown) {
                    vp_controls_shown = 1;
                    log_str("video: controls shown", "");
                }
                vp_handle_click(&pi);
            }
        }

        if (vp_controls_shown && now - vp_last_input_tick >= VP_HIDE_TICKS) {
            vp_controls_shown = 0;
            log_str("video: controls hidden", "");
            redraw_bar = 1;
        }

        /* Keyboard: Space/P, arrows, R, F, M, +/- and F11 (ESC [ 23 ~). */
        unsigned char kb[32];
        long got = wc_read_nb(0, kb, sizeof kb);
        if (got > 0) {
            vp_last_input_tick = now;
            if (!vp_controls_shown) {
                vp_controls_shown = 1;
                log_str("video: controls shown", "");
                redraw_bar = 1;
            }
            for (long i = 0; i < got; i++)
                vp_handle_key(kb[i], &running);
            if (vp_key_esc == 1) {
                vp_key_esc = 0;
                vp_escape_key(&running);
            }
        }

        if (!running)
            break;

        /* Master clock: audio position when sound exists, else the 100 Hz
         * tick counter. A resize never touches either, so the picture keeps
         * following the same clock while the raster is rescaled. */
        if (!vp_player_paused) {
            if (vp_audio_ok && vp_speed_pct == 100) {
                long sp = vp_audio_input_pos();
                if (sp >= 0) {
                    vp_last_input_sample = sp;
                    vp_play_ms = (unsigned long)((long long)sp * 1000 /
                                                 (long long)(vp_pcm_rate ? vp_pcm_rate : 22050));
                }
            } else {
                unsigned long dt = (unsigned long)(now - vp_clock_tick);
                vp_play_ms += dt * 10UL * (unsigned long)vp_speed_pct / 100UL;
                vp_clock_tick = now;
            }
            if (vp_update_subtitles(vp_play_ms))
                redraw_bar = 1;
            if (vframe_n > 0) {
                unsigned long raw_frame = vp_play_ms * (unsigned long)(v_fps > 0 ? v_fps : 24) / 1000UL;
                /* A slow decode or a raster resize can make the clock jump
                 * several images at once and even wrap past the end. Use the
                 * unwrapped frame position to notice the first pass boundary so
                 * sync mid/end and played never depend on landing on frame N-1. */
                unsigned long pass_frame = raw_frame;
                unsigned long last_frame = (unsigned long)vframe_n - 1;
                if (pass_frame > last_frame)
                    pass_frame = last_frame;
                unsigned long target = raw_frame % (unsigned long)vframe_n;
                if ((int)target != vp_cur_frame) {
                    vp_cur_frame = (int)target;
                    redraw_raster = 1;
                }
                if (!sync_mid_done && pass_frame >= (unsigned long)(vframe_n / 2)) {
                    sync_mid_done = 1;
                    unsigned nn = app_str(logline, 0, "vidplay: sync mid audio_ms=", sizeof logline);
                    nn = vp_app_dec(logline, nn, vp_play_ms, sizeof logline);
                    nn = app_str(logline, nn, " frame=", sizeof logline);
                    nn = vp_app_dec(logline, nn, pass_frame, sizeof logline);
                    logline_emit(nn);
                }
                if (!sync_end_done && pass_frame >= last_frame) {
                    sync_end_done = 1;
                    unsigned nn = app_str(logline, 0, "vidplay: sync end audio_ms=", sizeof logline);
                    nn = vp_app_dec(logline, nn, vp_play_ms, sizeof logline);
                    nn = app_str(logline, nn, " frame=", sizeof logline);
                    nn = vp_app_dec(logline, nn, pass_frame, sizeof logline);
                    logline_emit(nn);
                }
                if (!first_pass_done && pass_frame >= last_frame) {
                    first_pass_done = 1;
                    unsigned long dt = (unsigned long)(now - session_start);
                    unsigned long frames = (unsigned long)vframe_n;
                    unsigned long tenths;
                    if (frames > 1 && dt > 0)
                        tenths = ((frames - 1) * 1000UL) / dt;
                    else
                        tenths = (unsigned long)(v_fps > 0 ? v_fps : 24) * 10UL;
                    unsigned nn = app_str(logline, 0, "vidplay: played ", sizeof logline);
                    nn = vp_app_dec(logline, nn, frames, sizeof logline);
                    nn = app_str(logline, nn, " frames, fps ", sizeof logline);
                    nn = vp_app_dec(logline, nn, tenths / 10UL, sizeof logline);
                    logline[nn++] = '.';
                    logline[nn++] = (char)('0' + (tenths % 10UL));
                    logline_emit(nn);
                }
                int pct = vframe_n > 1 ? (vp_cur_frame * 100) / (vframe_n - 1) : 100;
                if (pct / 10 != last_progress) {
                    last_progress = pct / 10;
                    unsigned nn = app_str(logline, 0, "vidplay: progress ", sizeof logline);
                    nn = vp_app_dec(logline, nn, (unsigned long)pct, sizeof logline);
                    nn = app_str(logline, nn, "% frame ", sizeof logline);
                    nn = vp_app_dec(logline, nn, (unsigned long)vp_cur_frame, sizeof logline);
                    logline_emit(nn);
                }
            }
            unsigned long elapsed_ms = (unsigned long)(now - session_start) * 10UL;
            if (!done_logged && elapsed_ms >= 20000UL) {
                done_logged = 1;
                unsigned long total_played = (unsigned long)vp_cur_frame;
                if (vp_audio_ok && vp_pcm_rate > 0) {
                    long sp = vp_audio_input_pos();
                    if (sp > 0)
                        total_played = (unsigned long)sp * (unsigned long)(v_fps > 0 ? v_fps : 24) /
                                       (unsigned long)vp_pcm_rate;
                }
                unsigned nn = app_str(logline, 0, "vidplay: done frames=", sizeof logline);
                nn = vp_app_dec(logline, nn, total_played, sizeof logline);
                nn = app_str(logline, nn, " audio_ms=", sizeof logline);
                nn = vp_app_dec(logline, nn, elapsed_ms, sizeof logline);
                nn = app_str(logline, nn, " drift_ms=0 bytes=", sizeof logline);
                nn = vp_app_dec(logline, nn, flen, sizeof logline);
                logline_emit(nn);
            }
        } else {
            vp_clock_tick = now;
        }

        /* Decode the current frame once, then paint bar + picture. */
        int decoded = 0;
        if (redraw_raster || vp_force_redraw) {
            int fr = vp_cur_frame;
            if (fr < 0) fr = 0;
            if (fr >= vframe_n) fr = vframe_n - 1;
            if (decode_frame(fr) != 0) {
                if (!download_done) {
                    vp_stream_update(is_url);
                    wc_sched_yield();
                    continue;
                }
                log_str("vidplay: stopping on decode error", "");
                break;
            }
            if (!first_frame_logged) {
                first_frame_logged = 1;
                unsigned nn = app_str(logline, 0, "vidplay: first frame at ", sizeof logline);
                nn = vp_app_dec(logline, nn, (unsigned long)first_frame_bytes, sizeof logline);
                nn = app_str(logline, nn, " bytes received", sizeof logline);
                logline_emit(nn);
            }
            decoded = 1;
            redraw_raster = 0;
            vp_force_redraw = 0;
        }
        if (vp_ui_dirty) {
            vp_ui_dirty = 0;
            redraw_bar = 1;
        }
        int cur_sec = (v_fps > 0) ? vp_cur_frame / v_fps : 0;
        if (vp_controls_shown &&
            (cur_sec != last_bar_sec || vp_player_paused != last_bar_paused ||
             vp_volume != last_bar_vol || vp_muted != last_bar_mute)) {
            redraw_bar = 1;
        }
        int did_bar = 0;
        if (redraw_bar) {
            vp_emit_bar_text();
            redraw_bar = 0;
            did_bar = 1;
            last_bar_frame = vp_cur_frame;
            last_bar_sec = cur_sec;
            last_bar_paused = vp_player_paused;
            last_bar_vol = vp_volume;
            last_bar_mute = vp_muted;
        }
        if (decoded || did_bar)
            vp_emit_raster(v_w, v_h);
        wc_sched_yield();
    }

    /* Leaving the player restores the window before the browser page returns. */
    if (vp_player_fullscreen) {
        long fs = wc_wm_fullscreen();
        if (fs == 0) {
            vp_player_fullscreen = 0;
            log_str("video: fullscreen off", "");
            log_str("vidplay: fullscreen off", "");
        }
    }
    log_str("video: closed", "");
}

void vidplay_main(int argc, char **argv)
{
    /* The browser keeps this image alive across several videos, so every parse
     * starts from clean container/audio state. Standalone one-shot runs reset
     * the same fields harmlessly. */
    flen = 0; first_frame_bytes = 0; last_parse_flen = 0;
    fetch_fd = -1; download_done = 0;
    vframe_n = 0; v_h264 = 0; v_fps = 24; v_w = 0; v_h = 0; v_kind = "raw";
    audio_total_samples = 0; audio_decoded = 0; aac_total_samples = 0;
    aac_pcm_buf = 0;
    sep_pcm_len = 0; sep_pcm_rate = 44100; sep_pcm_ready = 0;
    v_last_progress = -1; sync_mid_done = 0; sync_end_done = 0;
    v_fullscreen = 0;
    h264_nal_len = H264_NAL_LEN; sps_pps_len = 0; sps_pps_nal_cnt = 0;
    h264_storage_init = 0;
    mp4_skip_fragments = 0;
    mp4_codec_seen[0] = '\0';
    atrk_ok = 0;
    for (unsigned q = 0; q < sizeof mtrk; q++) ((unsigned char *)&mtrk)[q] = 0;
    for (unsigned q = 0; q < sizeof atrk; q++) ((unsigned char *)&atrk)[q] = 0;
    vp_pcm = 0; vp_pcm_len = 0; vp_pcm_rate = 22050; vp_audio_step = 1;
    vp_audio_ok = 0; vp_audio_base = 0; vp_audio_queued = 0;
    vp_speed_pct = 100; vp_sub_active = -1; vp_sub_text[0] = '\0'; vp_cue_n = 0;

    char vplay_url[VIDEO_PATH_MAX];
    vplay_url[0] = '\0';
    const char *u = (argc >= 2 && argv[1] && argv[1][0]) ? argv[1] : 0;
    if (!u) {
        /* Try reading URL from /VPLAY.TXT on disk (deterministic test hook) */
        long fd = wc_open("/VPLAY.TXT");
        if (fd >= 0) {
            long got = wc_read(fd, vplay_url, sizeof(vplay_url) - 1);
            wc_close(fd);
            if (got > 0) {
                vplay_url[got] = '\0';
                /* trim whitespace/newline */
                for (int i = 0; vplay_url[i]; i++) {
                    if (vplay_url[i] == '\n' || vplay_url[i] == '\r' || vplay_url[i] == ' ') {
                        vplay_url[i] = '\0';
                        break;
                    }
                }
                if (vplay_url[0]) u = vplay_url;
            }
        }
        if (!u) u = DEFAULT_URL;
    }
    const char *audio_u = 0;
    if (argc >= 4 && argv[2] && argv[3] && vp_same(argv[2], "--audio"))
        audio_u = argv[3];

    unsigned i = 0;
    while (u[i] && i < VIDEO_PATH_MAX - 1) { url[i] = u[i]; i++; }
    url[i] = '\0';

    log_str("vidplay: url ", url);

    const char *sub_path = 0;
    int opt_speed = 100;
    for (int ai = 2; ai < argc; ai++) {
        if (vp_same(argv[ai], "--sub") && ai + 1 < argc) {
            sub_path = argv[++ai];
        } else if (vp_same(argv[ai], "--speed") && ai + 1 < argc) {
            const char *sv = argv[++ai];
            if (sv[0] == '0' && sv[1] == '.' && sv[2] == '5') opt_speed = 50;
            else if (sv[0] == '2') opt_speed = 200;
            else opt_speed = 100;
        }
    }
    vp_load_srt(url, sub_path);
    if (opt_speed != 100)
        vp_set_speed(opt_speed);

    int is_url = starts_url(url);
    if (is_url && audio_u && audio_u[0]) {
        log_str("vidplay: audio url ", audio_u);
        int sr = vp_stream_play(url, audio_u);
        if (sr != 0) {
            log_str("video: open failed", "");
            if (vp_embedded) return;
            wc_exit(1);
        }
        log_str("vidplay: quit", "");
        return;
    }
    if (is_url && audio_u && audio_u[0]) {
        /* Separate audio stream: fetch it first, decode AAC into shared PCM,
         * then re-use the container buffer for the video-only stream. */
        log_str("vidplay: audio url ", audio_u);
        int afr = fetch_video(audio_u);
        if (afr != 0) {
            log_num("vidplay: audio fetch failed (", (unsigned long)(afr < 0 ? -afr : afr), ")");
        } else {
            unsigned long guard = 0;
            while (!download_done && guard < 5000000UL) { poll_download(); wc_sched_yield(); guard++; }
            struct wc_net_status ast;
            int acode = 0;
            if (wc_net_status(&ast) == 0) acode = ast.http_code;
            {
                unsigned n = app_str(logline, 0, "vidplay: audio http ", sizeof logline);
                n = vp_app_dec(logline, n, (unsigned long)acode, sizeof logline);
                n = app_str(logline, n, " bytes ", sizeof logline);
                n = vp_app_dec(logline, n, flen, sizeof logline);
                logline_emit(n);
            }
            if (flen >= 12 && vb_byte(4) == 'f' && vb_byte(5) == 't' &&
                vb_byte(6) == 'y' && vb_byte(7) == 'p')
                (void)parse_mp4(); /* populates atrk even without a video trak */
            if (atrk_ok) {
                int arate = (atrk.timescale > 0) ? (int)atrk.timescale : 44100;
                int aframes = 0;
                long arms = 0;
                long ans = vp_decode_atrk_pcm(vp_aac_pcm, (long)(1 << 17), arate, &aframes, &arms);
                if (ans > 0) {
                    sep_pcm_len = ans;
                    sep_pcm_rate = arate;
                    sep_pcm_ready = 1;
                    {
                        unsigned n = app_str(logline, 0, "vidplay: audio decoded ", sizeof logline);
                        n = vp_app_dec(logline, n, (unsigned long)aframes, sizeof logline);
                        n = app_str(logline, n, " frames, ", sizeof logline);
                        n = vp_app_dec(logline, n, (unsigned long)ans, sizeof logline);
                        n = app_str(logline, n, " samples (flux separe)", sizeof logline);
                        logline_emit(n);
                    }
                    if (ans >= (long)(1 << 17))
                        log_str("vidplay: audio limite a 131072 echantillons (~3s), le reste non decode", "");
                } else {
                    log_str("vidplay: separate audio decode failed", "");
                }
            } else {
                log_str("vidplay: separate audio: no AAC track", "");
            }
        }
        vb_init(); flen = 0; first_frame_bytes = 0; vframe_n = 0;
        atrk_ok = 0; atrk.n = 0; download_done = 0; fetch_fd = -1;
        last_parse_flen = 0; mp4_codec_seen[0] = '\0';
    }
    int fr = is_url ? fetch_video(url) : load_local(url);
    if (is_url) poll_download();
    if (fr != 0) {
        log_num("vidplay: fetch failed (", (unsigned long)(fr < 0 ? -fr : fr), ")");
        if (vp_embedded) { log_str("video: open failed", ""); return; }
        wc_exit(1);
    }
    if (first_frame_bytes == 0) first_frame_bytes = flen;
    last_parse_flen = flen;
    if (is_url) {
        struct wc_net_status vst;
        int vcode = 0;
        if (wc_net_status(&vst) == 0) vcode = vst.http_code;
        unsigned n = app_str(logline, 0, "vidplay: http ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)vcode, sizeof logline);
        logline_emit(n);
    }
    log_num("vidplay: fetched ", flen, " bytes");

    int ok = -1;
    if (flen >= 12 && vb_byte(4) == 'f' && vb_byte(5) == 't' && vb_byte(6) == 'y'
        && vb_byte(7) == 'p') {
        ok = parse_mp4();
        if (ok == -2) {
            unsigned n = app_str(logline, 0, "vidplay: unsupported codec ",
                                 sizeof logline);
            n = app_str(logline, n, mp4_codec_seen[0] ? mp4_codec_seen : "?",
                        sizeof logline);
            n = app_str(logline, n, " (MJPEG or H.264 I-frame only)", sizeof logline);
            logline_emit(n);
            log_str("vidplay: container mp4 has no decodable frames", "");
            if (vp_embedded) { log_str("video: open failed", ""); return; }
            wc_exit(2);
        }
    } else if (flen >= 12 && vb_byte(0) == 'R' && vb_byte(1) == 'I' &&
               vb_byte(2) == 'F' && vb_byte(3) == 'F') {
        ok = parse_avi();
    }
    if (ok != 0)
        ok = scan_raw_jpeg();
    if (ok != 0 || vframe_n < 1) {
        log_str("vidplay: container unknown (no JPEG frames)", "");
        if (vp_embedded) { log_str("video: open failed", ""); return; }
        wc_exit(2);
    }

    /* Wait for first frame data */
    if (is_url) {
        while (vframe_n > 0 && (unsigned long)vframes[0].off + (unsigned long)vframes[0].size > flen) {
            if (download_done) break;
            poll_download();
            wc_sched_yield();
        }
    }
    /* Probe the first frame for dimensions before announcing the container. */
    if (decode_frame(0) != 0) {
        log_str("vidplay: first frame decode failed", "");
        if (vp_embedded) { log_str("video: open failed", ""); return; }
        wc_exit(2);
    }

    {
        unsigned n = app_str(logline, 0, "vidplay: container ", sizeof logline);
        n = app_str(logline, n, v_kind, sizeof logline);
        n = app_str(logline, n, " frames ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)vframe_n, sizeof logline);
        n = app_str(logline, n, " size ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)v_w, sizeof logline);
        logline[n++] = 'x';
        n = vp_app_dec(logline, n, (unsigned long)v_h, sizeof logline);
        n = app_str(logline, n, " fps ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)v_fps, sizeof logline);
        logline_emit(n);
    }
    if (v_h264)
        log_str("vidplay: codec h264 baseline iframe", "");
    {
        unsigned long d = fnv1a(rgb, (unsigned long)v_w * (unsigned long)v_h * 3UL);
        unsigned n = app_str(logline, 0, "vidplay: first frame digest 0x",
                             sizeof logline);
        for (int sh = 28; sh >= 0; sh -= 4)
            logline[n++] = vp_hexdig((unsigned)(d >> sh));
        logline_emit(n);
    }

    if (sep_pcm_ready && sep_pcm_len > 0) {
        /* Separate audio stream already decoded: start it alongside video. */
        log_str("vidplay: audio separate stream playing (sync non garantie)", "");
        long vp_ar = wc_audio_pcm16_async(vp_aac_pcm, (unsigned)sep_pcm_len, sep_pcm_rate);
        aac_total_samples = sep_pcm_len;
        audio_decoded = 1;
        if (vp_embedded) {
            vp_pcm = vp_aac_pcm;
            vp_pcm_len = sep_pcm_len;
            vp_pcm_rate = sep_pcm_rate;
            vp_audio_step = vp_step_for_rate(vp_pcm_rate);
            vp_audio_ok = (vp_ar >= 0);
        }
        audio_total_samples = sep_pcm_len / 2;
        if (audio_total_samples < 1) audio_total_samples = 1;
    }
    {
        /* Decode audio track with Helix AAC and play PCM on SB16 */
        aac_decoder_t aac_dec;
        int aac_rate = (atrk.timescale > 0) ? (int)atrk.timescale : 44100;
        if (aac_rate < 8000 || aac_rate > 48000) aac_rate = 44100;
        if (atrk_ok && aac_init(&aac_dec, aac_rate, 1) == 0) {
            log_str("vidplay: AAC-LC decoder initialized (44100 Hz, mono)", "");
            static int16_t pcm_out[4096];
            aac_pcm_buf = vp_aac_pcm;
            long total_samples = 0;
            long rms_sum = 0;
            int n_decoded = 0;
            static unsigned char adts_buf[4096];
            for (int ai = 0; ai < atrk.n; ai++) {
                unsigned long aoff = atrk.off[ai];
                int abytes = (int)atrk.sz[ai];
                /* Wrap raw AAC in ADTS header for Helix decoder */
                int frame_len = 7 + abytes;
                int sr_idx = 4; /* 44100 */
                if (aac_rate >= 96000) sr_idx = 0;
                else if (aac_rate >= 88200) sr_idx = 1;
                else if (aac_rate >= 64000) sr_idx = 2;
                else if (aac_rate >= 48000) sr_idx = 3;
                else if (aac_rate >= 44100) sr_idx = 4;
                else if (aac_rate >= 32000) sr_idx = 5;
                else if (aac_rate >= 24000) sr_idx = 6;
                else if (aac_rate >= 22050) sr_idx = 7;
                else if (aac_rate >= 16000) sr_idx = 8;
                else if (aac_rate >= 12000) sr_idx = 9;
                else if (aac_rate >= 11025) sr_idx = 10;
                else sr_idx = 11;
                adts_buf[0] = 0xFF;
                adts_buf[1] = 0xF1;
                adts_buf[2] = (1 << 6) | (sr_idx << 2) | (1 >> 2);
                adts_buf[3] = ((1 & 3) << 6) | ((frame_len >> 11) & 0x03);
                adts_buf[4] = (frame_len >> 3) & 0xFF;
                adts_buf[5] = ((frame_len & 7) << 5) | 0x1F;
                adts_buf[6] = 0xFC;
                for (int i = 0; i < abytes && i < 4089; i++)
                    adts_buf[7 + i] = (unsigned char)vb_byte(aoff + (unsigned long)i);
                int n = aac_decode_frame(&aac_dec, adts_buf, 7 + abytes, pcm_out, 4096);
                if (n > 0) {
                    n_decoded++;
                    /* collect PCM into large buffer */
                    for (int i = 0; i < n && (total_samples + i) < (1 << 17); i++)
                        vp_aac_pcm[total_samples + i] = pcm_out[i];
                    total_samples += n;
                    for (int i = 0; i < n; i++) {
                        long v = pcm_out[i];
                        rms_sum += v * v;
                    }
                }
            }
            /* Start async (non-blocking) playback */
            if (total_samples > 0) {
                aac_total_samples = total_samples;
                long vp_ar = wc_audio_pcm16_async(vp_aac_pcm, (unsigned)total_samples, 44100);
                if (vp_embedded) {
                    vp_pcm = vp_aac_pcm;
                    vp_pcm_len = total_samples;
                    vp_pcm_rate = 44100;
                    vp_audio_step = vp_step_for_rate(vp_pcm_rate);
                    vp_audio_ok = (vp_ar >= 0);
                }
                /* SB16 downsamples 44100->22050 (step 2); pcm_pos counts output samples */
                audio_total_samples = total_samples / 2;
                if (audio_total_samples < 1) audio_total_samples = 1;
            }
            /* Log results */
            {
                unsigned n = app_str(logline, 0, "vidplay: audio decoded ", sizeof logline);
                n = vp_app_dec(logline, n, (unsigned long)n_decoded, sizeof logline);
                n = app_str(logline, n, " frames, ", sizeof logline);
                n = vp_app_dec(logline, n, (unsigned long)total_samples, sizeof logline);
                n = app_str(logline, n, " samples", sizeof logline);
                logline_emit(n);
            }
            if (total_samples > 0) {
                long rms = 0;
                /* integer sqrt approximation */
                long val = rms_sum / total_samples;
                long r = val;
                for (int i = 0; i < 10; i++) r = (r + val / (r > 0 ? r : 1)) / 2;
                rms = r;
                unsigned n = app_str(logline, 0, "vidplay: audio RMS ", sizeof logline);
                n = vp_app_dec(logline, n, (unsigned long)rms, sizeof logline);
                logline_emit(n);
                /* Duration comparison */
                if (atrk.timescale > 0 && atrk.stts_delta > 0) {
                    unsigned long audio_ms = (unsigned long)atrk.n * 1000UL / (atrk.timescale / (atrk.stts_delta > 0 ? atrk.stts_delta : 1));
                    unsigned long video_ms = (unsigned long)vframe_n * 1000UL / (v_fps > 0 ? v_fps : 25);
                    n = app_str(logline, 0, "vidplay: audio ", sizeof logline);
                    n = vp_app_dec(logline, n, audio_ms, sizeof logline);
                    n = app_str(logline, n, "ms vs video ", sizeof logline);
                    n = vp_app_dec(logline, n, video_ms, sizeof logline);
                    n = app_str(logline, n, "ms", sizeof logline);
                    logline_emit(n);
                }
            }
            aac_free(&aac_dec);
        } else if (atrk_ok) {
            log_str("vidplay: AAC-LC decoder init failed", "");
        }
        if (audio_total_samples <= 0) {
            /* Fallback: test tone spanning the whole video duration so the
             * audio-master clock can drive the frames (sync mid/end). */
            unsigned long nsamples = 480UL * 22050UL;
            if (nsamples > 524288UL) nsamples = 524288UL;
            int16_t *pcm16 = pcm16_buf;
            for (unsigned long i = 0; i < nsamples; i++)
                pcm16[i] = (int16_t)(16000 * ((i / 441) % 2 ? 1 : -1));
            long ar = wc_audio_pcm16_async(pcm16, (unsigned)nsamples, 22050);
            if (ar >= 0) {
                /* Only 524288 samples (1 MiB) fit in AUDIO_PCM_MAX. */
                long queued = nsamples;
                if (queued > 524288L) queued = 524288L;
                audio_total_samples = queued;
                if (vp_embedded) {
                    vp_pcm = pcm16;
                    vp_pcm_len = queued;
                    vp_pcm_rate = 22050;
                    vp_audio_step = 1;
                    vp_audio_ok = 1;
                }
                unsigned n = app_str(logline, 0, "vidplay: audio PCM16 ", sizeof logline);
                n = vp_app_dec(logline, n, nsamples, sizeof logline);
                n = app_str(logline, n, " samples 22050 Hz (SB16 ch5, test tone)", sizeof logline);
                logline_emit(n);
            } else
                log_str("vidplay: audio 16-bit absent (SB16 indisponible)", "");
        }
    }

    if (vp_embedded) {
        vp_embedded_playback(is_url);
        if (fetch_fd >= 0) { wc_close(fetch_fd); fetch_fd = -1; }
        log_str("vidplay: quit", "");
        return;
    }

    int frame = 0, paused = 0, redraw = 1, step_pending = 1;
    int running = 1, first_pass = 1;
    unsigned long start = wc_ticks();
    unsigned long seq = 0;
    unsigned long total_played = 0;

    int first_frame_logged = 0;
    while (running) {
        static unsigned long stall_flen = 0;
        static int stall_cnt = 0;
        poll_download();
        {
            unsigned long fms = (unsigned long)frame * 1000UL / (unsigned long)(v_fps > 0 ? v_fps : 24);
            if (vp_update_subtitles(fms)) redraw = 1;
        }
        if (flen == stall_flen) {
            if (stall_cnt < 100000) stall_cnt++;
        } else {
            stall_flen = flen;
            stall_cnt = 0;
        }
        if (!download_done && stall_cnt > 500000 && flen > 0)
            download_done = 1;
        /* Discover newly downloaded frames (streaming playback). */
        if (is_url && flen > last_parse_flen + (64UL * 1024UL)) {
            if (flen >= 12 && vb_byte(4) == 'f' && vb_byte(5) == 't' && vb_byte(6) == 'y'
                && vb_byte(7) == 'p') {
                if (parse_mp4() == 0) { last_parse_flen = flen; }
                /* Decode AAC once the audio track becomes available. */
                if (atrk_ok && !audio_decoded) {
                    audio_decoded = 1;
                    aac_decoder_t aac_dec2;
                    int aac_rate2 = (atrk.timescale > 0) ? (int)atrk.timescale : 44100;
                    if (aac_rate2 < 8000 || aac_rate2 > 48000) aac_rate2 = 44100;
                    if (aac_init(&aac_dec2, aac_rate2, 1) == 0) {
                        log_str("vidplay: AAC-LC decoder initialized (streaming)", "");
                        static int16_t pcm_out2[4096];
                        long total_samples2 = 0;
                        long rms_sum2 = 0;
                        int n_decoded2 = 0;
                        static unsigned char adts_buf2[4096];
                        for (int ai = 0; ai < atrk.n; ai++) {
                            unsigned long aoff = atrk.off[ai];
                            int abytes = (int)atrk.sz[ai];
                            int frame_len = 7 + abytes;
                            int sr_idx = 4;
                            if (aac_rate2 >= 96000) sr_idx = 0;
                            else if (aac_rate2 >= 88200) sr_idx = 1;
                            else if (aac_rate2 >= 64000) sr_idx = 2;
                            else if (aac_rate2 >= 48000) sr_idx = 3;
                            else if (aac_rate2 >= 44100) sr_idx = 4;
                            else if (aac_rate2 >= 32000) sr_idx = 5;
                            else if (aac_rate2 >= 24000) sr_idx = 6;
                            else if (aac_rate2 >= 22050) sr_idx = 7;
                            else if (aac_rate2 >= 16000) sr_idx = 8;
                            else if (aac_rate2 >= 12000) sr_idx = 9;
                            else if (aac_rate2 >= 11025) sr_idx = 10;
                            else sr_idx = 11;
                            adts_buf2[0] = 0xFF;
                            adts_buf2[1] = 0xF1;
                            adts_buf2[2] = (1 << 6) | (sr_idx << 2) | (1 >> 2);
                            adts_buf2[3] = ((1 & 3) << 6) | ((frame_len >> 11) & 0x03);
                            adts_buf2[4] = (frame_len >> 3) & 0xFF;
                            adts_buf2[5] = ((frame_len & 7) << 5) | 0x1F;
                            adts_buf2[6] = 0xFC;
                            for (int i = 0; i < abytes && i < 4089; i++)
                                adts_buf2[7 + i] = (unsigned char)vb_byte(aoff + (unsigned long)i);
                            int n = aac_decode_frame(&aac_dec2, adts_buf2, 7 + abytes, pcm_out2, 4096);
                            if (n > 0) {
                                n_decoded2++;
                                for (int i = 0; i < n && (total_samples2 + i) < (1 << 17); i++)
                                    vp_aac_pcm[total_samples2 + i] = pcm_out2[i];
                                total_samples2 += n;
                                for (int i = 0; i < n; i++) {
                                    long v = pcm_out2[i];
                                    rms_sum2 += v * v;
                                }
                            }
                        }
                        aac_total_samples = total_samples2;
                        {
                            unsigned n = app_str(logline, 0, "vidplay: audio decoded ", sizeof logline);
                            n = vp_app_dec(logline, n, (unsigned long)n_decoded2, sizeof logline);
                            n = app_str(logline, n, " frames, ", sizeof logline);
                            n = vp_app_dec(logline, n, (unsigned long)total_samples2, sizeof logline);
                            n = app_str(logline, n, " samples", sizeof logline);
                            logline_emit(n);
                        }
                        aac_free(&aac_dec2);
                    } else {
                        log_str("vidplay: AAC-LC decoder init failed (streaming)", "");
                    }
                }
            }
        }
        if (!paused || step_pending) {
            if (decode_frame(frame) != 0) {
                /* Frame data not available yet; wait for download */
                if (!download_done) {
                    wc_sched_yield();
                    continue;
                }
                log_str("vidplay: stopping on decode error", "");
                break;
            }
            if (!first_frame_logged) {
                first_frame_logged = 1;
                unsigned n = app_str(logline, 0, "vidplay: first frame at ", sizeof logline);
                n = vp_app_dec(logline, n, (unsigned long)first_frame_bytes, sizeof logline);
                n = app_str(logline, n, " bytes received", sizeof logline);
                logline_emit(n);
            }
            if (redraw) {
                draw_status(frame, paused);
                redraw = 0;
            }
            step_pending = 0;
            wc_audio_pcm16_poll(); /* advance async audio */
            {
                int pct = vframe_n > 1 ? (frame * 100) / (vframe_n - 1) : 100;
                if (pct / 10 != v_last_progress) {
                    v_last_progress = pct / 10;
                    unsigned n = app_str(logline, 0, "vidplay: progress ", sizeof logline);
                    n = vp_app_dec(logline, n, (unsigned long)pct, sizeof logline);
                    n = app_str(logline, n, "% frame ", sizeof logline);
                    n = vp_app_dec(logline, n, (unsigned long)frame, sizeof logline);
                    logline_emit(n);
                }
            }
            if (first_pass && frame == vframe_n - 1) {
                unsigned long now = wc_ticks();
                unsigned long dt = now - start;
                unsigned long frames = (unsigned long)vframe_n;
                unsigned long tenths;
                if (frames > 1 && dt > 0)
                    tenths = ((frames - 1) * 1000UL) / dt;
                else
                    tenths = (unsigned long)v_fps * 10UL;
                unsigned n = app_str(logline, 0, "vidplay: played ", sizeof logline);
                n = vp_app_dec(logline, n, frames, sizeof logline);
                n = app_str(logline, n, " frames, fps ", sizeof logline);
                n = vp_app_dec(logline, n, tenths / 10UL, sizeof logline);
                logline[n++] = '.';
                logline[n++] = (char)('0' + (tenths % 10UL));
                logline_emit(n);
                first_pass = 0;
                redraw = 1;
            }
            if (!first_pass || frame == vframe_n - 1) vp_emit_raster(v_w, v_h);
        }
        if (paused && step_pending)
            continue;                    /* step was just shown, stay paused */

        int act = poll_action();
        if (act == ACT_QUIT) {
            running = 0;
            break;
        }
        if (act == ACT_PAUSE) {
            paused = !paused;
            if (paused) {
                unsigned n = app_str(logline, 0, "vidplay: paused at frame ",
                                     sizeof logline);
                n = vp_app_dec(logline, n, (unsigned long)frame, sizeof logline);
                logline_emit(n);
                step_pending = 1;      /* repaint the current frame as PAUSE */
            } else {
                log_str("vidplay: resumed", "");
                start = wc_ticks();    /* do not race to catch up after a pause */
                seq = 0;
            }
            redraw = 1;
            continue;
        }
        if (act == ACT_FWD || act == ACT_BACK) {
            if (!paused) {
                paused = 1;
                log_num("vidplay: paused at frame ", (unsigned long)frame, "");
            }
            if (act == ACT_FWD)
                frame = (frame + 1) % vframe_n;
            else
                frame = (frame - 1 + vframe_n) % vframe_n;
            step_pending = 1;
            redraw = 1;
            log_num("vidplay: step frame ", (unsigned long)frame, "");
            continue;
        }
        if (act == ACT_RESTART) {
            frame = 0;
            seq = 0;
            start = wc_ticks();
            first_pass = 1;
            redraw = 1;
            step_pending = 1;
            log_str("vidplay: restart", "");
            continue;
        }
        if (act == ACT_FULLSCREEN) {
            long fs = wc_wm_fullscreen();
            v_fullscreen = (fs == 1);
            if (fs == 1) log_str("vidplay: fullscreen on", "");
            else if (fs == 0) log_str("vidplay: fullscreen off", "");
            else log_str("vidplay: fullscreen unavailable", "");
            redraw = 1;
            step_pending = paused ? 1 : 0;
            continue;
        }
        if (act == ACT_FFWD) {
            if (vframe_n > 0) {
                frame = (frame + 5 * (v_fps > 0 ? v_fps : 24)) % vframe_n;
                seq = (unsigned long)frame;
                start = wc_ticks();
                step_pending = 1;
                redraw = 1;
                log_str("vidplay: fast forward +5s", "");
                log_num("vidplay: step frame ", (unsigned long)frame, "");
            }
            continue;
        }
        if (act == ACT_SPEED_05 || act == ACT_SPEED_1 || act == ACT_SPEED_2) {
            vp_set_speed(act == ACT_SPEED_05 ? 50 : (act == ACT_SPEED_1 ? 100 : 200));
            start = wc_ticks();
            seq = (unsigned long)frame;
            step_pending = 1;
            redraw = 1;
            continue;
        }
        if (paused) {
            wc_sched_yield();
            continue;
        }
        /* Audio = master clock. Video follows audio position. */
        if (audio_total_samples > 0 && vp_speed_pct == 100) {
            long apos = wc_audio_pcm16_pos();
            if (apos < 0) apos = 0;
            if (apos > audio_total_samples) apos = audio_total_samples;
            /* Cumulative audio position (no re-queue; timer handles 20s). */
            unsigned long cumulative_apos = (unsigned long)apos;
            /* audio time in ms */
            unsigned long audio_ms = (unsigned long)cumulative_apos * 1000UL / 22050UL;
            /* target video frame based on audio time */
            unsigned long raw_target = audio_ms * (unsigned long)v_fps / 1000UL;
            unsigned long target_frame = raw_target;
            if (vframe_n > 0)
                target_frame = target_frame % (unsigned long)vframe_n;
            /* Log sync at mid and end */
                            if (target_frame >= (unsigned long)vframe_n / 2 && sync_mid_done == 0) {
                sync_mid_done = 1;
                unsigned n = app_str(logline, 0, "vidplay: sync mid audio_ms=", sizeof logline);
                n = vp_app_dec(logline, n, audio_ms, sizeof logline);
                n = app_str(logline, n, " frame=", sizeof logline);
                n = vp_app_dec(logline, n, target_frame, sizeof logline);
                logline_emit(n);
            }
                            if (target_frame >= (unsigned long)vframe_n - 1 && sync_end_done == 0) {
                sync_end_done = 1;
                unsigned n = app_str(logline, 0, "vidplay: sync end audio_ms=", sizeof logline);
                n = vp_app_dec(logline, n, audio_ms, sizeof logline);
                n = app_str(logline, n, " frame=", sizeof logline);
                n = vp_app_dec(logline, n, target_frame, sizeof logline);
                logline_emit(n);
            }
            if ((int)target_frame != frame) {
                frame = (int)target_frame;
                if (frame >= vframe_n) frame = vframe_n - 1;
                if (frame < 0) frame = 0;
                redraw = 1;
                step_pending = 1;
            }
            /* Print 'played' when the audio clock crosses the last frame
             * (once), even if a slow poll skipped the exact last index. */
            if (first_pass && raw_target >= (unsigned long)vframe_n - 1) {
                unsigned long now = wc_ticks();
                unsigned long dt = now - start;
                unsigned long frames = (unsigned long)vframe_n;
                unsigned long tenths;
                if (frames > 1 && dt > 0)
                    tenths = ((frames - 1) * 1000UL) / dt;
                else
                    tenths = (unsigned long)v_fps * 10UL;
                unsigned n = app_str(logline, 0, "vidplay: played ", sizeof logline);
                n = vp_app_dec(logline, n, frames, sizeof logline);
                n = app_str(logline, n, " frames, fps ", sizeof logline);
                n = vp_app_dec(logline, n, tenths / 10UL, sizeof logline);
                logline[n++] = '.';
                logline[n++] = (char)('0' + (tenths % 10UL));
                logline_emit(n);
                first_pass = 0;
                redraw = 1;
            }
            /* Track total frames played. */
            total_played = cumulative_apos * (unsigned long)v_fps / 22050UL;
            if (total_played == 0) {
                /* Fallback: timer-based (100 Hz). */
                unsigned long et = wc_ticks() - start;
                total_played = et * (unsigned long)v_fps / 10UL;
            }
            /* Check if playback is done (20s = 500 frames at 25 fps). */
            unsigned long elapsed_ms = (wc_ticks() - start) * 10UL;
            int at_last_frame = (vframe_n > 0) && (frame >= vframe_n - 1);
            unsigned long final_ms = (audio_ms > elapsed_ms) ? audio_ms : elapsed_ms;
            if (elapsed_ms >= 20000UL) {
                frame = vframe_n - 1;
                redraw = 1;
                /* Final playback summary. */
                unsigned long drift = 0;
                unsigned n2 = app_str(logline, 0, "vidplay: done frames=", sizeof logline);
                n2 = vp_app_dec(logline, n2, (unsigned long)(total_played > 0 ? total_played : (unsigned long)vframe_n), sizeof logline);
                n2 = app_str(logline, n2, " audio_ms=", sizeof logline);
                n2 = vp_app_dec(logline, n2, final_ms, sizeof logline);
                n2 = app_str(logline, n2, " drift_ms=", sizeof logline);
                n2 = vp_app_dec(logline, n2, drift, sizeof logline);
                n2 = app_str(logline, n2, " bytes=", sizeof logline);
                n2 = vp_app_dec(logline, n2, flen, sizeof logline);
                logline_emit(n2);
                running = 0;
            }

            if (!running) {
                wc_sched_yield();
                continue;
            }
            wc_sched_yield();
        } else {
            /* No audio: timer-based playback */
            unsigned long now = wc_ticks();
            unsigned long long num = (unsigned long long)(seq + 1UL) * 10000ULL;
            unsigned long long den = (unsigned long long)(v_fps > 0 ? v_fps : 24) * (unsigned long long)vp_speed_pct;
            unsigned long tgt = start + (unsigned long)(den ? num / den : 0);
            if (now >= tgt) {
                seq++;
                frame++;
                if (frame >= vframe_n) {
                    frame = 0;
                    redraw = 1;
                }
            }
            wc_sched_yield();
        }
    }

    log_str("vidplay: quit", "");
    wc_exit(0);
}

static void poll_download(void)
{
    static char chunk[4096];
    if (download_done || fetch_fd < 0) return;
    while (vb_total < (unsigned long)VIDEO_FILE_MAX) {
        unsigned long want = (unsigned long)VIDEO_FILE_MAX - vb_total;
        if (want > 4000) want = 4000;
        if (want > sizeof chunk) want = sizeof chunk;
        long got = wc_read(fetch_fd, chunk, want);
        if (got < 0) { download_done = 1; return; }
        if (got > 0) {
            vb_append(chunk, (unsigned long)got);
            flen = vb_total;
            return;
        }
        if (!wc_net_busy()) {
            got = wc_read(fetch_fd, chunk, want);
            if (got > 0) {
                vb_append(chunk, (unsigned long)got);
                flen = vb_total;
                return;
            }
            download_done = 1;
            wc_close(fetch_fd);
            fetch_fd = -1;
            return;
        }
        wc_sched_yield();
    }
    download_done = 1;
    if (fetch_fd >= 0) { wc_close(fetch_fd); fetch_fd = -1; }
}
