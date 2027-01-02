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
#include "log.h"
#include "string.h"
#include "vfs.h"
#include "disk.h"
#include "audio.h"
#include "helix_mp3/pub/mp3dec.h"
#include "user/audio_aac.h"
#include "desktop.h"
#include "timer.h"
#include "mouse.h"
#include "win11.h"
#include "shell.h"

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

/* Playlist: indices into items[], in the order the user queued them. */
#define PL_MAX 32
static int pl[PL_MAX];
static int pl_n;
static int pl_sel;
static int pl_loop;
static int fs;                 /* fullscreen (maximised) playback view */
static int track_playing;
static int track_item;
static unsigned pcm_len, pcm_rate;
static int pcm_item;
static unsigned track_off, track_len;
static unsigned track_rate;
static int track_done_logged;
static int paused;
static unsigned paused_off;
static uint8_t pcm_buf[65536];
static int esc_state;
static unsigned pos_log_sec;
static int pos_log_item;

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
    static const char *const dirs[] = { "Musique/", "Vidéos/", "Videos/", "music/", "videos/", "Windows/media/" };
    for (int d = 0; d < 6; d++) {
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

static unsigned char mp3_raw[256 * 1024];

/* Decode an MP3 file (via the embedded fixed-point Helix decoder) into
 * pcm_buf as 8-bit mono PCM, like the WAV path. Returns 1 on success. */
static int load_mp3(int idx)
{
    if (idx < 0 || idx >= count) return 0;
    struct m_item *it = &items[idx];
    if (!ends_ci(it->name, ".mp3")) return 0;
    if (!audio_present()) {
        serial_write("media: no SB16 present\n");
        mcopy(status, (int)sizeof status, tr("media_no_sound"));
        return 0;
    }
    if (pcm_item == idx && pcm_len > 0) return 1;
    int64_t fd = vfs_open(it->path);
    if (fd < 0) return 0;
    int64_t got = vfs_pread((int)fd, mp3_raw, sizeof mp3_raw, 0);
    vfs_close((int)fd);
    if (got <= 0) return 0;
    HMP3Decoder dec = MP3InitDecoder();
    if (!dec) return 0;
    const unsigned char *ptr = mp3_raw;
    size_t bytesLeft = (size_t)got;
    pcm_len = 0;
    pcm_rate = 0;
    unsigned chans = 0;
    int first = 1;
    static short outbuf[2304];
    while (bytesLeft > 0 && pcm_len < sizeof pcm_buf) {
        int off = MP3FindSyncWord(ptr, (int)bytesLeft);
        if (off < 0) break;
        ptr += off;
        bytesLeft -= (size_t)off;
        if (bytesLeft == 0) break;
        int samples = MP3Decode(dec, &ptr, &bytesLeft, outbuf, 0);
        if (samples <= 0) {
            ptr++;
            if (bytesLeft > 0) bytesLeft--;
            continue;
        }
        MP3FrameInfo info;
        MP3GetLastFrameInfo(dec, &info);
        if (first) {
            pcm_rate = (unsigned)info.samprate;
            chans = (unsigned)info.nChans;
            if (chans == 0) chans = 1;
            first = 0;
        }
        unsigned frames = (unsigned)samples / chans;
        for (unsigned f = 0; f < frames && pcm_len < sizeof pcm_buf; f++) {
            int32_t acc = 0;
            for (unsigned c = 0; c < chans; c++) acc += outbuf[f * chans + c];
            int32_t s = acc / (int32_t)chans;
            int v = (s >> 8) + 128;
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            pcm_buf[pcm_len++] = (uint8_t)v;
        }
    }
    MP3FreeDecoder(dec);
    if (pcm_len == 0 || pcm_rate == 0) {
        serial_write("media: mp3 decode failed ");
        serial_write(it->path);
        serial_write("\n");
        status[0] = '\0';
        mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }
    pcm_item = idx;
    serial_write("media: mp3 decoded ");
    serial_write(it->path);
    serial_write(" ");
    serial_write_dec(pcm_len);
    serial_write(" samples @ ");
    serial_write_dec(pcm_rate);
    serial_write(" Hz\n");
    return 1;
}

static uint8_t mp4_buf[512 * 1024];

static uint32_t be32u(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3]; }
static uint64_t be64u(const uint8_t *p) {
    uint64_t v = 0; for (int i = 0; i < 8; i++) v = (v << 8) | p[i]; return v;
}

static int find_box(const uint8_t *buf, size_t bsz, uint32_t type,
                    size_t start, size_t end, size_t *off, size_t *sz) {
    size_t pos = start;
    if (end > bsz) end = bsz;
    while (pos + 8 <= end) {
        uint32_t s = be32u(buf + pos);
        uint32_t t = be32u(buf + pos + 4);
        size_t boxsz; size_t hdr = 8;
        if (s == 1) {
            if (pos + 16 > end) break;
            boxsz = (size_t)be64u(buf + pos + 8);
            hdr = 16;
        } else if (s == 0) {
            boxsz = end - pos;
        } else {
            boxsz = s;
        }
        if (boxsz < 8 || pos + boxsz > end) break;
        if (t == type) { *off = pos + hdr; *sz = boxsz - hdr; return 1; }
        pos += boxsz;
    }
    return 0;
}

/* Decode the audio of a local .mp4 into pcm_buf as 8-bit mono PCM. */
static int load_mp4(int idx)
{
    if (idx < 0 || idx >= count) return 0;
    struct m_item *it = &items[idx];
    if (!ends_ci(it->name, ".mp4")) return 0;
    if (!audio_present()) {
        serial_write("media: no SB16 present\n");
        mcopy(status, (int)sizeof status, tr("media_no_sound"));
        return 0;
    }
    if (pcm_item == idx && pcm_len > 0) return 1;
    int64_t fd = vfs_open(it->path);
    if (fd < 0) return 0;
    size_t got = (size_t)vfs_pread((int)fd, mp4_buf, sizeof mp4_buf, 0);
    vfs_close((int)fd);
    if (got < 64) return 0;

    /* Find moov box. */
    size_t moov_off = 0, moov_sz = 0;
    if (!find_box(mp4_buf, got, 0x6D6F6F76u /* 'moov' */, 0, got, &moov_off, &moov_sz)) {
        status[0] = '\0'; mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }

    /* Find a sound trak inside moov. */
    size_t stbl_off = 0, stbl_sz = 0;
    unsigned timescale = 0;
    int found_sound = 0;
    size_t pos = moov_off;
    size_t end = moov_off + moov_sz;
    while (pos < end) {
        /* iterate trak boxes */
        size_t toff, tsz;
        if (!find_box(mp4_buf, got, 0x7472616Bu /* 'trak' */, pos, end, &toff, &tsz)) break;
        /* check hdlr */
        size_t mdia_o, mdia_s;
        if (find_box(mp4_buf, got, 0x6D646961u /* 'mdia' */, toff, toff + tsz, &mdia_o, &mdia_s)) {
            size_t hdlr_o, hdlr_s;
            if (find_box(mp4_buf, got, 0x68646C72u /* 'hdlr' */, mdia_o, mdia_o + mdia_s, &hdlr_o, &hdlr_s)) {
                /* handler type at offset +4 within hdlr payload (after version/flags and pre_defined) */
                if (hdlr_s >= 12 && be32u(mp4_buf + hdlr_o + 8) == 0x736F756Eu /* 'soun' */) {
                    found_sound = 1;
                    /* mdhd */
                    size_t mdhd_o, mdhd_s;
                    if (find_box(mp4_buf, got, 0x6D646864u /* 'mdhd' */, mdia_o, mdia_o + mdia_s, &mdhd_o, &mdhd_s)) {
                        /* version 0: timescale at +12 (after creation/modification 4+4, timescale 4) */
                        if (mdhd_s >= 16) timescale = be32u(mp4_buf + mdhd_o + 12);
                    }
                    /* stbl */
                    size_t minf_o, minf_s;
                    if (find_box(mp4_buf, got, 0x6D696E66u /* 'minf' */, mdia_o, mdia_o + mdia_s, &minf_o, &minf_s)) {
                        find_box(mp4_buf, got, 0x7374626Cu /* 'stbl' */, minf_o, minf_o + minf_s, &stbl_off, &stbl_sz);
                    }
                    break;
                }
            }
        }
        pos = toff + tsz;
    }

    if (!found_sound || timescale == 0 || stbl_off == 0) {
        status[0] = '\0'; mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }

    /* Parse stsz (sample sizes). */
    size_t stsz_o, stsz_s;
    if (!find_box(mp4_buf, got, 0x7374737Au /* 'stsz' */, stbl_off, stbl_off + stbl_sz, &stsz_o, &stsz_s)) {
        status[0] = '\0'; mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }
    /* stsz: version(1)+flags(3)+sample_size(4)+sample_count(4) then sizes */
    if (stsz_s < 12) { status[0]='\0'; mcopy(status,(int)sizeof status,tr("media_not_playable")); return 0; }
    uint32_t sample_size = be32u(mp4_buf + stsz_o + 4);
    uint32_t sample_count = be32u(mp4_buf + stsz_o + 8);
    const uint32_t *sizes = (const uint32_t *)(mp4_buf + stsz_o + 12);

    /* stco or co64 */
    size_t stco_o, stco_s;
    int is64 = 0;
    if (!find_box(mp4_buf, got, 0x7374636Fu /* 'stco' */, stbl_off, stbl_off + stbl_sz, &stco_o, &stco_s)) {
        if (find_box(mp4_buf, got, 0x636F3634u /* 'co64' */, stbl_off, stbl_off + stbl_sz, &stco_o, &stco_s)) {
            is64 = 1;
        } else {
            status[0] = '\0'; mcopy(status, (int)sizeof status, tr("media_not_playable"));
            return 0;
        }
    }
    /* stco: version+flags(4)+entry_count(4)+offsets */
    if (stco_s < 8) { status[0]='\0'; mcopy(status,(int)sizeof status,tr("media_not_playable")); return 0; }
    uint32_t entry_count = be32u(mp4_buf + stco_o + 4);

    /* stsc (sample-to-chunk). Optional; if absent assume 1 sample per chunk. */
    size_t stsc_o, stsc_s;
    int has_stsc = find_box(mp4_buf, got, 0x73747363u /* 'stsc' */, stbl_off, stbl_off + stbl_sz, &stsc_o, &stsc_s);
    (void)has_stsc; (void)stsc_o; (void)stsc_s;

    /* Build chunk offset array (use first entry_count offsets). */
    /* We'll iterate samples, tracking chunk index via stsc. */

    aac_decoder_t aac_dec;
    memset(&aac_dec, 0, sizeof aac_dec);
    int channels = 2;
    if (aac_init(&aac_dec, (int)timescale, channels) != 0) {
        status[0] = '\0'; mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }

    pcm_len = 0;
    pcm_rate = timescale;
    static short aac_out[4096];

    /* Determine chunk boundaries. */
    if (has_stsc && stsc_s >= 8) { (void)stsc_s; }

    /* offsets array pointer */
    const uint8_t *off_ptr = mp4_buf + stco_o + 8;

    /* skip unused counters */
    (void)0;

    /* Simple path: requires one stco entry per sample. */
    pcm_len = 0;
    if (entry_count == sample_count) {
        for (uint32_t i = 0; i < sample_count && pcm_len < sizeof pcm_buf; i++) {
            uint32_t sz = (sample_size != 0) ? sample_size : be32u((const uint8_t *)(sizes + i));
            if (sz == 0) continue;
            size_t coff;
            if (is64) coff = (size_t)be64u(off_ptr + i * 8);
            else coff = be32u(off_ptr + i * 4);
            if (coff + sz > got) continue;
            int samples = aac_decode_frame(&aac_dec, mp4_buf + coff, (int)sz, aac_out, 4096);
            if (samples <= 0) continue;
            /* channels may be wrong; use aac_dec.channels? aac_dec.channels not updated by aac_decode_frame. Use channels. */
            unsigned ch = (unsigned)channels;
            unsigned frames = (unsigned)samples / ch;
            for (unsigned f = 0; f < frames && pcm_len < sizeof pcm_buf; f++) {
                int32_t acc = 0;
                for (unsigned c = 0; c < ch; c++) acc += aac_out[f * ch + c];
                int32_t s = acc / (int32_t)ch;
                int v = (s >> 8) + 128;
                if (v < 0) v = 0;
                if (v > 255) v = 255;
                pcm_buf[pcm_len++] = (uint8_t)v;
            }
        }
    }

    aac_free(&aac_dec);

    if (pcm_len == 0) {
        status[0] = '\0'; mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }
    pcm_item = idx;
    serial_write("media: mp4 decoded ");
    serial_write(it->path);
    serial_write(" ");
    serial_write_dec(pcm_len);
    serial_write(" samples @ ");
    serial_write_dec(pcm_rate);
    serial_write(" Hz\n");
    return 1;
}

/* Decode the WAV into pcm_buf (capped at 64 KiB / 4 s so a big file cannot
 * freeze the desktop). Keeps the decoded samples so the progress bar can seek
 * really by queueing the PCM from the clicked sample onward. */
static int load_pcm(int idx)
{
    if (idx < 0 || idx >= count) return 0;
    struct m_item *it = &items[idx];
    if (ends_ci(it->name, ".mp3")) return load_mp3(idx);
    if (ends_ci(it->name, ".mp4")) return load_mp4(idx);
    if (it->kind != 0 || !it->pcm_format || !it->rate || !it->channels || !it->bits) {
        serial_write("media: not a playable wav ");
        serial_write(it->path);
        serial_write("\n");
        status[0] = '\0';
        mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }
    if (!audio_present()) {
        serial_write("media: no SB16 present\n");
        mcopy(status, (int)sizeof status, tr("media_no_sound"));
        return 0;
    }
    if (pcm_item == idx && pcm_len > 0) return 1;
    uint32_t doff = 0, dlen = 0;
    wav_meta(it->path, it->size, it, &doff, &dlen);
    static uint8_t raw[65536];
    uint32_t want = dlen;
    if (want > sizeof raw) want = sizeof raw;
    int64_t fd = vfs_open(it->path);
    if (fd < 0) return 0;
    int64_t got = vfs_pread((int)fd, raw, want, doff);
    vfs_close((int)fd);
    if (got <= 0) return 0;
    unsigned frames = (unsigned)got / ((unsigned)it->channels * ((unsigned)it->bits / 8u));
    unsigned cap_frames = it->rate * 4u;
    if (frames > cap_frames) frames = cap_frames;
    unsigned out = 0;
    if (it->bits == 8) {
        for (unsigned f = 0; f < frames && out < sizeof pcm_buf; f++) {
            uint32_t acc = 0;
            for (unsigned c = 0; c < it->channels; c++) acc += raw[f * it->channels + c];
            pcm_buf[out++] = (uint8_t)(acc / it->channels);
        }
    } else if (it->bits == 16) {
        for (unsigned f = 0; f < frames && out < sizeof pcm_buf; f++) {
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
            pcm_buf[out++] = (uint8_t)v;
        }
    } else {
        mcopy(status, (int)sizeof status, tr("media_not_playable"));
        return 0;
    }
    if (out == 0) return 0;
    pcm_len = out;
    pcm_rate = it->rate;
    pcm_item = idx;
    return 1;
}

static void start_track(int idx, unsigned off)
{
    struct m_item *it = &items[idx];
    if (off >= pcm_len) off = 0;
    paused = 0;
    paused_off = 0;
    pos_log_sec = 0xFFFFFFFFu;
    pos_log_item = -1;
    track_playing = 1;
    track_item = idx;
    track_off = off;
    track_len = pcm_len - off;
    track_rate = pcm_rate;
    track_done_logged = 0;
    playing = 1;
    int r = audio_queue_pcm(pcm_buf + off, track_len, track_rate);
    playing = 0;
    if (r < 0) {
        track_playing = 0;
        serial_write("media: play failed\n");
        mcopy(status, (int)sizeof status, tr("media_no_sound"));
    } else {
        serial_write("media: played ");
        serial_write(it->path);
        serial_write("\n");
        mcopy(status, (int)sizeof status, tr("media_played"));
    }
}

static void play_item(int idx)
{
    if (idx < 0 || idx >= count) return;
    struct m_item *it = &items[idx];
    /* Une video n'est pas un flux PCM : le lecteur multimedia delegue la
     * lecture reelle a /bin/vidplay (fenetre programme, decodeur MJPEG/MP4),
     * au lieu de simuler une image ou de jouer seulement le son. */
    if (it->kind == 2) {
        char cmd[192]; int n = 0;
        const char *v = "vidplay ";
        while (*v && n < 180) cmd[n++] = *v++;
        if (it->path[0] != '/') cmd[n++] = '/';
        for (const char *q = it->path; *q && n < 185; q++) cmd[n++] = *q;
        cmd[n] = '\0';
        serial_write("media: video ");
        serial_write(it->path);
        serial_write(" -> vidplay\n");
        mcopy(status, (int)sizeof status, "Vidéo ouverte dans le lecteur vidéo");
        track_playing = 0;
        playing = 0;
        mediawin_close();
        shell_exec_line(cmd);
        return;
    }
    if (!load_pcm(idx)) return;
    serial_write("media: play ");
    serial_write(it->path);
    serial_write(" ");
    serial_write_dec(pcm_len);
    serial_write(" samples @ ");
    serial_write_dec(pcm_rate);
    serial_write(" Hz\n");
    start_track(idx, 0);
}

static unsigned track_total_ms(void)
{
    if (pcm_len && pcm_rate) return (unsigned)(((uint64_t)pcm_len * 1000ULL) / pcm_rate);
    if (sel >= 0 && sel < count) return items[sel].duration_ms;
    return 0;
}

static unsigned track_elapsed_ms(void)
{
    if (!track_playing || !track_rate) return 0;
    unsigned done;
    if (paused) {
        done = paused_off;
    } else {
        int pos = audio_pcm16_pos();
        if (pos < 0) pos = 0;
        done = track_off + (unsigned)pos;
    }
    if (done > pcm_len) done = pcm_len;
    return (unsigned)(((uint64_t)done * 1000ULL) / track_rate);
}

static void seek_bar(int permille)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    int idx = track_playing ? track_item : sel;
    if (idx < 0 || idx >= count) return;
    if (!load_pcm(idx)) return;
    unsigned off = (unsigned)(((uint64_t)pcm_len * (unsigned)permille) / 1000ULL);
    if (off >= pcm_len) off = pcm_len > 1 ? pcm_len - 1 : 0;
    unsigned ms = (unsigned)(((uint64_t)off * 1000ULL) / (pcm_rate ? pcm_rate : 1));
    serial_write("media: seek ");
    serial_write_dec((uint64_t)(permille / 10));
    serial_write("% ");
    serial_write_dec((uint64_t)ms);
    serial_write(" ms ");
    serial_write(items[idx].path);
    serial_write("\n");
    sel = idx;
    if (paused) {
        /* Seeking while paused moves the cursor and stays paused. */
        paused_off = off;
        track_playing = 1;
        track_item = idx;
        track_off = off;
        track_len = pcm_len - off;
        track_rate = pcm_rate;
        track_done_logged = 0;
        mcopy(status, (int)sizeof status, tr("media_paused"));
        return;
    }
    describe(sel);
    start_track(idx, off);
}

static void volume_step(int delta)
{
    int v = audio_volume() + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    desktop_volume_set(v);
    serial_write("media: volume ");
    serial_write_dec((uint64_t)audio_volume());
    serial_write("%\n");
}

static void play_selected(void);
static void pl_save(void);

/* Arrêt : coupe le flux SB16, revient au début et quitte l'état lecture. */
static void stop_playback(void)
{
    int idx = track_playing ? track_item : sel;
    audio_stop();
    track_playing = 0;
    paused = 0;
    paused_off = 0;
    playing = 0;
    track_off = 0;
    track_len = 0;
    track_done_logged = 1;
    if (!(idx >= 0 && idx < count)) idx = sel;
    serial_write("media: stop ");
    if (idx >= 0 && idx < count) serial_write(items[idx].path);
    serial_write("\n");
    mcopy(status, (int)sizeof status, "Arrêté");
}

/* Saut avant/arrière : déplace la position de delta_ms dans le morceau
 * courant (lecture en cours, pause ou arrêt), sans changer d'état pause. */
static void seek_step(int delta_ms)
{
    if (count == 0) return;
    int idx = track_playing ? track_item : sel;
    if (idx < 0 || idx >= count) return;
    if (!load_pcm(idx)) return;
    unsigned total_ms = pcm_rate ? (unsigned)(((uint64_t)pcm_len * 1000ULL) / pcm_rate) : 0;
    int cur = (int)track_elapsed_ms();
    int target = cur + delta_ms;
    if (target < 0) target = 0;
    if (total_ms > 0) {
        if ((unsigned)target >= total_ms) target = total_ms > 1 ? (int)total_ms - 1 : 0;
    }
    unsigned off = (unsigned)(((uint64_t)pcm_rate * (unsigned)target) / 1000ULL);
    if (off >= pcm_len) off = pcm_len > 1 ? pcm_len - 1 : 0;
    serial_write("media: seek ");
    serial_write(delta_ms < 0 ? "back " : "forward ");
    serial_write_dec((uint64_t)(delta_ms < 0 ? -delta_ms : delta_ms));
    serial_write(" ms -> ");
    serial_write_dec((uint64_t)target);
    serial_write(" ms ");
    serial_write(items[idx].path);
    serial_write("\n");
    sel = idx;
    if (paused) {
        paused_off = off;
        track_playing = 1;
        track_item = idx;
        track_off = off;
        track_len = pcm_len - off;
        track_rate = pcm_rate;
        track_done_logged = 0;
        return;
    }
    describe(sel);
    start_track(idx, off);
}

static void toggle_pause(void)
{
    if (paused) {
        int idx = track_item;
        unsigned off = paused_off;
        paused = 0;
        if (idx >= 0 && idx < count && pcm_len > 0) {
            start_track(idx, off);
            serial_write("media: resumed ");
            serial_write(items[idx].path);
            serial_write("\n");
            mcopy(status, (int)sizeof status, tr("media_playing"));
        }
        return;
    }
    if (track_playing) {
        int pos = audio_pcm16_pos();
        if (pos < 0) pos = 0;
        unsigned off = track_off + (unsigned)pos;
        if (off > pcm_len) off = pcm_len;
        paused_off = off;
        paused = 1;
        audio_stop();
        if (track_item >= 0 && track_item < count) {
            serial_write("media: pause ");
            serial_write(items[track_item].path);
            serial_write("\n");
        }
        mcopy(status, (int)sizeof status, tr("media_paused"));
        return;
    }
    play_selected();
}

static void toggle_fullscreen(void)
{
    int r = desktop_media_fullscreen_toggle();
    if (r >= 0) {
        fs = r;
        serial_write(fs ? "media: fullscreen on\n" : "media: fullscreen off\n");
    }
}

static void play_selected(void)
{
    if (sel < 0 || sel >= count) return;
    play_item(sel);
}

static void pl_add(void)
{
    if (sel < 0 || sel >= count) return;
    if (pl_n >= PL_MAX) { serial_write("media: playlist full\n"); return; }
    pl[pl_n++] = sel;
    pl_save();
    serial_write("media: playlist add ");
    serial_write(items[sel].path);
    serial_write(" ");
    serial_write_dec((uint64_t)pl_n);
    serial_write("\n");
    serial_write("media: playlist saved ");
    serial_write_dec((uint64_t)pl_n);
    serial_write(" tracks\n");
}

static void pl_remove(void)
{
    if (pl_n <= 0) return;
    if (pl_sel < 0) pl_sel = 0;
    if (pl_sel >= pl_n) pl_sel = pl_n - 1;
    serial_write("media: playlist remove ");
    serial_write(items[pl[pl_sel]].path);
    serial_write(" ");
    serial_write_dec((uint64_t)(pl_n - 1));
    serial_write("\n");
    for (int i = pl_sel; i < pl_n - 1; i++) pl[i] = pl[i + 1];
    pl_n--;
    if (pl_sel >= pl_n) pl_sel = pl_n > 0 ? pl_n - 1 : 0;
    pl_save();
    serial_write("media: playlist saved ");
    serial_write_dec((uint64_t)pl_n);
    serial_write(" tracks\n");
}

static void pl_clear(void)
{
    pl_n = 0; pl_sel = 0;
    pl_save();
    serial_write("media: playlist clear\n");
}

static void pl_toggle_loop(void)
{
    pl_loop = !pl_loop;
    serial_write(pl_loop ? "media: playlist loop on\n" : "media: playlist loop off\n");
}

static void pl_select_step(int d)
{
    if (pl_n <= 0) return;
    pl_sel = (pl_sel + d + pl_n) % pl_n;
    sel = pl[pl_sel];
    describe(sel);
    serial_write("media: playlist select ");
    serial_write(items[sel].path);
    serial_write(" ");
    serial_write_dec((uint64_t)pl_sel);
    serial_write("\n");
}

static void pl_move(int d)
{
    if (pl_n < 2) { serial_write("media: playlist move limit\n"); return; }
    if (pl_sel < 0 || pl_sel >= pl_n) pl_sel = 0;
    int j = pl_sel + d;
    if (j < 0 || j >= pl_n) { serial_write("media: playlist move limit\n"); return; }
    int t = pl[pl_sel];
    pl[pl_sel] = pl[j];
    pl[j] = t;
    pl_sel = j;
    sel = pl[pl_sel];
    describe(sel);
    pl_save();
    serial_write(d < 0 ? "media: playlist move up " : "media: playlist move down ");
    serial_write(items[sel].path);
    serial_write(" ");
    serial_write_dec((uint64_t)pl_sel);
    serial_write("\n");
    serial_write("media: playlist saved ");
    serial_write_dec((uint64_t)pl_n);
    serial_write(" tracks\n");
}

static void pl_play(void)
{
    if (pl_n <= 0) { serial_write("media: playlist empty\n"); return; }
    if (pl_sel < 0 || pl_sel >= pl_n) pl_sel = 0;
    serial_write("media: playlist play ");
    serial_write_dec((uint64_t)pl_n);
    serial_write(" tracks\n");
    if (pl_sel < 0 || pl_sel >= pl_n) pl_sel = 0;
    sel = pl[pl_sel];
    describe(sel);
    play_item(sel);
}

static void pl_save(void)
{
    vfs_remove("mediaplaylist");
    int64_t fd = vfs_open_flags("mediaplaylist", WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0) return;
    char buf[2048];
    int p = 0;
    for (int i = 0; i < pl_n; i++) {
        int idx = pl[i];
        if (idx < 0 || idx >= count) continue;
        const char *s = items[idx].path;
        for (int j = 0; s[j] && j < M_PATH && p < 2040; j++) buf[p++] = s[j];
        if (p < 2040) buf[p++] = '\n';
    }
    buf[p] = '\0';
    if (p > 0) vfs_write(fd, buf, (uint64_t)p);
    vfs_close(fd);
    disk_save();
}

static void pl_load(void)
{
    pl_n = 0;
    pl_sel = 0;
    int64_t fd = vfs_open("mediaplaylist");
    if (fd < 0) {
        serial_write("media: playlist restored 0 tracks\n");
        return;
    }
    char buf[2048];
    int have = 0;
    while (have < 2047) {
        int64_t got = vfs_read(fd, buf + have, 2047 - have);
        if (got <= 0) break;
        have += (int)got;
    }
    buf[have] = '\0';
    vfs_close(fd);
    char *q = buf;
    while (*q && pl_n < PL_MAX) {
        while (*q == '\n' || *q == '\r') q++;
        if (!*q) break;
        char line[M_PATH];
        int li = 0;
        while (*q && *q != '\n' && *q != '\r' && li < M_PATH - 1) line[li++] = *q++;
        line[li] = '\0';
        if (li == 0) continue;
        const char *base = line;
        for (int k = 0; line[k]; k++) if (line[k] == '/') base = line + k + 1;
        int found = -1;
        for (int i = 0; i < count; i++)
            if (strcmp(items[i].path, line) == 0) { found = i; break; }
        if (found < 0) {
            for (int i = 0; i < count; i++)
                if (strcmp(items[i].name, base) == 0) { found = i; break; }
        }
        if (found >= 0) pl[pl_n++] = found;
    }
    serial_write("media: playlist restored ");
    serial_write_dec((uint64_t)pl_n);
    serial_write(" tracks\n");
    klog("media: playlist restored %d tracks", pl_n);
}

static void pl_skip(int d)
{
    if (pl_n > 0) {
        if (pl_sel < 0 || pl_sel >= pl_n) pl_sel = 0;
        int j = pl_sel + d;
        if (j < 0) {
            if (pl_loop) j = pl_n - 1;
            else { serial_write("media: playlist prev limit\n"); return; }
        }
        if (j >= pl_n) {
            if (pl_loop) j = 0;
            else { serial_write("media: playlist next limit\n"); return; }
        }
        pl_sel = j;
        sel = pl[pl_sel];
        describe(sel);
        serial_write(d < 0 ? "media: playlist prev " : "media: playlist next ");
        serial_write(items[sel].path);
        serial_write(" ");
        serial_write_dec((uint64_t)pl_sel);
        serial_write("\n");
        play_item(sel);
        return;
    }
    if (count <= 0) return;
    int j = (sel + d + count) % count;
    select_item(j);
}

void mediawin_open(const char *path)
{
    active = 1;
    sel = 0;
    scroll = 0;
    playing = 0;
    pl_n = 0; pl_sel = 0; pl_loop = 0;
    fs = 0; track_playing = 0; track_item = -1; pcm_item = -1; pcm_len = 0;
    paused = 0; paused_off = 0;
    status[0] = '\0';
    audio_set_volume(desktop_volume());
    scan();
    pl_load();
    serial_write("media: opened ");
    serial_write_dec((uint64_t)count);
    serial_write(" files\n");
    serial_write("media: volume ");
    serial_write_dec((uint64_t)audio_volume());
    serial_write("%\n");
    esc_state = 0;
    pos_log_sec = 0xFFFFFFFFu;
    pos_log_item = -1;
    if (path && path[0]) {
        /* find item whose path ends with the given file name */
        const char *base = path;
        const char *p = path;
        while (*p) { if (*p == '/') base = p + 1; p++; }
        int found = -1;
        for (int i = 0; i < count; i++) {
            const char *ip = items[i].path;
            const char *ib = ip;
            while (*ip) { if (*ip == '/') ib = ip + 1; ip++; }
            if (strcmp(ib, base) == 0) { found = i; break; }
        }
        if (found < 0 && count < M_MAX) {
            /* Add the file directly so any folder works, not only Musique/Videos. */
            struct wc_dirent de;
            int64_t fd = vfs_open(path);
            uint32_t sz = 0;
            if (fd >= 0) { vfs_close((int)fd); }
            /* size via dirent scan */
            for (uint64_t i = 0; vfs_dirent(i, &de) == 0; i++) {
                if (strcmp(de.name, path) == 0 || strcmp(de.name, base) == 0) { sz = (uint32_t)de.size; break; }
            }
            struct m_item *it = &items[count];
            memset(it, 0, sizeof *it);
            mcopy(it->name, M_NAME, base);
            mcopy(it->path, M_PATH, path);
            it->size = sz;
            if (ends_ci(base, ".wav")) {
                it->kind = 0;
                wav_meta(path, sz, it, 0, 0);
            } else if (ends_ci(base, ".mp3") || ends_ci(base, ".ogg") || ends_ci(base, ".flac")) {
                it->kind = 1;
            } else {
                it->kind = 2;
            }
            found = count;
            count++;
        }
        if (found >= 0) { select_item(found); play_item(found); }
        else if (count > 0) select_item(0);
    } else if (count > 0) select_item(0);
}

int mediawin_active(void) { return active; }
void mediawin_close(void)
{
    if (!active) return;
    active = 0;
    track_playing = 0;
    paused = 0;
    paused_off = 0;
    fs = 0;
    serial_write("media: closed\n");
}

int mediawin_wants_frame(void) { return active && track_playing; }

int mediawin_tick(void)
{
    if (!active || !track_playing) return 0;
    if (paused) return 0;
    {
        unsigned ms = track_elapsed_ms();
        unsigned sec = ms / 1000u;
        if (sec != pos_log_sec || track_item != pos_log_item) {
            pos_log_sec = sec;
            pos_log_item = track_item;
            serial_write("media: position ");
            serial_write_dec((uint64_t)ms);
            serial_write(" ms / ");
            serial_write_dec((uint64_t)track_total_ms());
            serial_write(" ms ");
            if (track_item >= 0 && track_item < count) serial_write(items[track_item].path);
            serial_write("\n");
        }
    }
    if (!audio_pcm16_poll()) {
        track_playing = 0;
        if (!track_done_logged) {
            track_done_logged = 1;
            serial_write("media: playback done ");
            if (track_item >= 0 && track_item < count) serial_write(items[track_item].path);
            serial_write("\n");
            mcopy(status, (int)sizeof status, tr("media_played"));
        }
        int pi = -1;
        for (int i = 0; i < pl_n; i++)
            if (pl[i] == track_item) { pi = i; break; }
        if (pi >= 0) {
            int nx = pi + 1;
            if (nx >= pl_n) nx = pl_loop ? 0 : -1;
            if (nx >= 0) {
                pl_sel = nx;
                sel = pl[nx];
                describe(sel);
                serial_write("media: auto next ");
                serial_write(items[sel].path);
                serial_write(" ");
                serial_write_dec((uint64_t)pl_sel);
                serial_write("\n");
                klog("media: auto next %s", items[sel].path);
                play_item(sel);
                return 1;
            }
        }
        return 1;
    }
    return 1;
}

/* Physical Escape: leave fullscreen first, then close the player. */
void mediawin_escape(void)
{
    if (!active) return;
    if (fs) { toggle_fullscreen(); return; }
    mediawin_close();
}

void mediawin_key(int ch)
{
    if (!active) return;
    /* Arrow keys arrive as xterm CSI sequences (ESC [ A/B/C/D). */
    if (ch == 27) { esc_state = 1; return; }
    if (esc_state == 1) {
        if (ch == '[') { esc_state = 2; return; }
        esc_state = 0;
        return;
    }
    if (esc_state == 2) {
        if ((ch >= '0' && ch <= '9') || ch == ';') return;
        esc_state = 0;
        if (ch == 'C') seek_step(1000);
        else if (ch == 'D') seek_step(-1000);
        else if (ch == 'B') pl_skip(1);
        else if (ch == 'A') pl_skip(-1);
        return;
    }
    if (ch == 'q' || ch == 'Q') {
        mediawin_close();
        return;
    }
    if (ch == 'x' || ch == 'X') {
        stop_playback();
        return;
    }
    if (count == 0) return;
    if (ch == '\t' || ch == 's' || ch == 'S') {
        select_item((sel + 1) % count);
    } else if (ch == '\b' || ch == 'z' || ch == 'Z') {
        select_item((sel + count - 1) % count);
    } else if (ch == ' ') {
        toggle_pause();
    } else if (ch == '\n' || ch == '\r') {
        play_selected();
    } else if (ch == 'a' || ch == 'A') {
        pl_add();
    } else if (ch == 'd' || ch == 'D') {
        pl_remove();
    } else if (ch == 'c' || ch == 'C') {
        pl_clear();
    } else if (ch == 'l' || ch == 'L') {
        pl_toggle_loop();
    } else if (ch == 'p' || ch == 'P') {
        pl_play();
    } else if (ch == 'f' || ch == 'F') {
        toggle_fullscreen();
    } else if (ch == '+' || ch == '=') {
        volume_step(5);
    } else if (ch == '-' || ch == '_') {
        volume_step(-5);
    } else if (ch == '[' || ch == 'u' || ch == 'U') {
        pl_move(-1);
    } else if (ch == ']' || ch == 'j' || ch == 'J') {
        pl_move(1);
    } else if (ch == 'v' || ch == 'V') {
        pl_select_step(1);
    }
}

void mediawin_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    if (!active) return;
    /* Progress bar (above the status bar): click seeks in the current track. */
    int pby = wy + wh - 64;
    int pbx = wx + 12, pbw = ww - 174;
    if (pbw < 40) pbw = ww - 24;
    if (my >= pby - 6 && my < pby + 18 && mx >= pbx && mx < pbx + pbw) {
        int permille = pbw > 1 ? (int)(((int64_t)(mx - pbx) * 1000) / (pbw - 1)) : 0;
        seek_bar(permille);
        return;
    }
    /* Volume: minus / track / plus at the right of the progress row. */
    int vx = wx + ww - 152;
    if (my >= pby - 6 && my < pby + 18 && mx >= vx) {
        if (mx < vx + 26) { volume_step(-5); return; }
        if (mx >= vx + 118) { volume_step(5); return; }
        int pct = (int)(((int64_t)(mx - (vx + 30)) * 100) / 86);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        desktop_volume_set(pct);
        serial_write("media: volume ");
        serial_write_dec((uint64_t)audio_volume());
        serial_write("%\n");
        return;
    }
    if (fs) {
        /* Fullscreen: only the exit button in the top-left corner. */
        if (my >= wy + 8 && my < wy + 34 && mx >= wx + 12 && mx < wx + 152) {
            toggle_fullscreen();
            return;
        }
        return;
    }
    /* Toolbar buttons: Lire/Pause, Précédent, Suivant, Arrêt, Ajouter, Retirer, Vider, Plein */
    if (my >= wy + 8 && my < wy + 34) {
        if (mx >= wx + 8 && mx < wx + 78) { toggle_pause(); return; }
        if (mx >= wx + 82 && mx < wx + 152) { pl_skip(-1); return; }
        if (mx >= wx + 156 && mx < wx + 226) { pl_skip(1); return; }
        if (mx >= wx + 230 && mx < wx + 300) { stop_playback(); return; }
        if (mx >= wx + 304 && mx < wx + 380) { pl_add(); return; }
        if (mx >= wx + 384 && mx < wx + 454) { pl_remove(); return; }
        if (mx >= wx + 458 && mx < wx + 528) { pl_clear(); return; }
        if (mx >= wx + 532 && mx < wx + 602) { toggle_fullscreen(); return; }
    }
    /* Playlist panel header: play the playlist; loop toggle at the right. */
    int plx = wx + ww - 250;
    int list_y = wy + 62;
    if (my >= list_y - 4 && my < list_y + 18) {
        if (mx >= plx && mx < plx + 150) { pl_play(); return; }
        if (mx >= plx + 150 && mx < plx + 238) { pl_toggle_loop(); return; }
    }
    /* Playlist rows. */
    if (my >= list_y + 22 && mx >= plx && mx < wx + ww - 12) {
        int row = (my - (list_y + 22)) / 22;
        if (row >= 0 && row < pl_n) {
            pl_sel = row;
            sel = pl[pl_sel];
            describe(sel);
            serial_write("media: playlist select ");
            serial_write(items[sel].path);
            serial_write(" ");
            serial_write_dec((uint64_t)pl_sel);
            serial_write("\n");
            play_item(sel);
            return;
        }
    }
    /* File list rows (left panel). */
    if (my >= list_y && mx >= wx + 12 && mx < plx - 8) {
        int row = (my - list_y) / 26 + scroll;
        if (row >= 0 && row < count) select_item(row);
    }
}

static void draw_time_ms(char *out, int cap, unsigned ms)
{
    int n = 0;
    unsigned s = ms / 1000u;
    if (s >= 60) {
        if (n < cap - 1) out[n++] = (char)('0' + (s / 60) % 10);
        if (n < cap - 1) out[n++] = ':';
    }
    if (n < cap - 1) out[n++] = (char)('0' + (s / 10) % 6);
    if (n < cap - 1) out[n++] = (char)('0' + s % 10);
    out[n] = '\0';
}

static void draw_transport(int x, int y, int w, int h)
{
    int pby = y + h - 68;
    int pbx = x + 12, pbw = w - 174;
    if (pbw < 40) pbw = w - 24;
    gfx_round_rect(pbx, pby, pbw, 8, 4, w11_track());
    unsigned total = track_total_ms();
    unsigned elapsed = track_elapsed_ms();
    int permille = total > 0 ? (int)(((uint64_t)elapsed * 1000ULL) / total) : 0;
    if (permille > 1000) permille = 1000;
    if (track_playing && permille > 0 && pbw > 8) {
        int fw = (pbw - 2) * permille / 1000;
        if (fw < 8) fw = 8;
        gfx_round_rect(pbx + 1, pby + 1, fw, 6, 3, w11_accent());
    }
    if (track_playing && pbw > 8) {
        int hx = pbx + 1 + (pbw - 2) * permille / 1000;
        if (hx < pbx + 5) hx = pbx + 5;
        if (hx > pbx + pbw - 5) hx = pbx + pbw - 5;
        gfx_round_rect(hx - 6, pby - 2, 12, 12, 6, w11_accent());
        gfx_round_rect(hx - 3, pby + 1, 6, 6, 3, w11_white());
    }
    char tb[32]; int n = 0;
    char a[12], b[12];
    draw_time_ms(a, sizeof a, elapsed);
    draw_time_ms(b, sizeof b, total);
    for (int i = 0; a[i] && n < 25; i++) tb[n++] = a[i];
    if (n < 25) tb[n++] = ' ';
    if (n < 25) tb[n++] = '/';
    if (n < 25) tb[n++] = ' ';
    for (int i = 0; b[i] && n < 30; i++) tb[n++] = b[i];
    tb[n] = '\0';
    gfx_text_ui(pbx, pby + 14, tb, w11_muted());
    int vx = x + w - 152;
    w11_button(vx, pby - 4, 24, 20, "-", 0, 0, 1);
    gfx_round_rect(vx + 28, pby + 3, 86, 6, 3, w11_track());
    int vol = audio_volume();
    if (vol > 0) gfx_round_rect(vx + 28, pby + 3, 86 * vol / 100 < 6 ? 6 : 86 * vol / 100, 6, 3, w11_accent());
    w11_button(vx + 118, pby - 4, 24, 20, "+", 0, 0, 1);
    char vb[24]; int vn = 0;
    const char *pre = "Vol ";
    for (int i = 0; pre[i]; i++) vb[vn++] = pre[i];
    char num[8];
    int nl = 0, v = vol;
    if (v == 0) num[nl++] = '0';
    while (v > 0) { num[nl++] = (char)('0' + v % 10); v /= 10; }
    while (nl > 0 && vn < 20) vb[vn++] = num[--nl];
    if (vn < 22) vb[vn++] = '%';
    vb[vn] = '\0';
    gfx_text_ui(vx, pby - 15, vb, w11_muted());
}

static void draw_status_bar(int x, int y, int w, int h)
{
    gfx_fill(x, y + h - 38, w, 38, w11_layer());
    w11_separator(x, y + h - 38, w);
    gfx_text_ui_ellipsis(x + 12, y + h - 27, status, w - 24, w11_muted());
}

void mediawin_draw(int x, int y, int w, int h)
{
    if (!active) return;
    if (fs) {
        gfx_fill(x, y, w, h, gfx_rgb(0x10, 0x12, 0x16));
        gfx_fill(x + 12, y + 8, 140, 26, gfx_rgb(0x2A, 0x30, 0x3A));
        gfx_frame(x + 12, y + 8, 140, 26, gfx_rgb(0x80, 0x90, 0xA8));
        gfx_text_ui(x + 20, y + 15, "Quitter plein ecran", gfx_rgb(0xE8, 0xEC, 0xF2));
        int ci = track_playing ? track_item : sel;
        if (ci >= 0 && ci < count) {
            enum wc_icon ic = items[ci].kind == 2 ? WC_ICON_FILE_VIDEO : WC_ICON_FILE_AUDIO;
            gfx_blit_argb(wc_icon_pixels(ic, 32), 32, x + (w - 32) / 2, y + h / 2 - 92);
            int tw = gfx_text_ui_width(items[ci].name);
            gfx_text_ui(x + (w - tw) / 2, y + h / 2 - 44, items[ci].name, gfx_rgb(0xFF, 0xFF, 0xFF));
            int sw = gfx_text_ui_width(status);
            if (sw > w - 40) sw = w - 40;
            gfx_text_ui_ellipsis(x + (w - sw) / 2, y + h / 2 - 18, status, sw, gfx_rgb(0xB8, 0xC4, 0xD6));
            const char *mode = paused ? tr("media_paused") :
                                  track_playing ? tr("media_playing") : tr("media_play");
            int mw = gfx_text_ui_width(mode);
            gfx_text_ui(x + (w - mw) / 2, y + h / 2 + 14, mode, gfx_rgb(0x60, 0xC8, 0xFF));
            gfx_text_ui(x + (w - gfx_text_ui_width("F : quitter  |  clic barre = aller a  |  +/- volume")) / 2,
                        y + h - 96, "F : quitter  |  clic barre = aller a  |  +/- volume", gfx_rgb(0x80, 0x8C, 0xA0));
        }
        draw_transport(x, y, w, h);
        draw_status_bar(x, y, w, h);
        return;
    }
    gfx_fill(x, y, w, h, w11_bg());
    /* Toolbar */
    gfx_fill(x, y, w, 46, w11_layer());
    w11_separator(x, y + 45, w);
    int bx[8] = { 8, 82, 156, 230, 304, 384, 458, 532 };
    int bw[8] = { 70, 70, 70, 70, 76, 70, 70, 70 };
    const char *labels[8];
    labels[0] = (paused || track_playing) ? tr("media_pause") : tr("media_play");
    labels[1] = tr("media_prev");
    labels[2] = tr("media_next");
    labels[3] = "Arrêt";
    labels[4] = tr("media_add");
    labels[5] = tr("media_remove");
    labels[6] = tr("media_clear");
    labels[7] = "Plein";
    int mx = mouse_x(), my = mouse_y();
    for (int i = 0; i < 8; i++) {
        if (x + bx[i] + bw[i] > x + w - 6) bw[i] = x + w - 6 - (x + bx[i]);
        if (bw[i] < 20) continue;
        int hot = mx >= x + bx[i] && mx < x + bx[i] + bw[i] && my >= y + 8 && my < y + 36;
        w11_button(x + bx[i], y + 8, bw[i], 28, labels[i], hot, i == 0, 1);
    }
    if (playing)
        gfx_text_ui(x + 610, y + 15, tr("media_playing"), gfx_rgb(0x10, 0x7C, 0x10));

    /* List (left) and playlist (right) */
    int list_y = y + 62;
    int plx = x + w - 250;
    int rows = (h - 62 - 84) / 26;
    if (rows < 1) rows = 1;
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + rows) scroll = sel - rows + 1;
    if (scroll < 0) scroll = 0;
    w11_panel(x + 12, list_y - 4, plx - 20 - x, rows * 26 + 8, 8);
    if (count == 0) {
        gfx_text_ui(x + 24, list_y + 12, tr("media_empty"), w11_muted());
    }
    for (int r = 0; r < rows && scroll + r < count; r++) {
        int i = scroll + r;
        int ry = list_y + r * 26;
        if (i == sel)
            gfx_round_rect(x + 16, ry, plx - 28 - x, 24, 5, w11_accent_soft());
        enum wc_icon ic = items[i].kind == 2 ? WC_ICON_FILE_VIDEO
                                             : WC_ICON_FILE_AUDIO;
        gfx_blit_argb(wc_icon_pixels(ic, 16), 16, x + 20, ry + 4);
        gfx_text_ui_ellipsis(x + 42, ry + 4, items[i].name, plx - 140 - x,
                             i == sel ? w11_accent_deep() : w11_ink());
        char sz[20]; int v = (int)items[i].size, t = 0;
        char tmp[12];
        if (v == 0) tmp[t++] = '0';
        while (v > 0 && t < 11) { tmp[t++] = (char)('0' + v % 10); v /= 10; }
        int o = 0;
        while (t > 0) sz[o++] = tmp[--t];
        sz[o++] = ' '; sz[o++] = 'o'; sz[o++] = '\0';
        gfx_text_ui(x + plx - 100, ry + 4, sz, w11_muted());
    }
    /* Playlist panel */
    w11_panel(plx, list_y - 4, 238, rows * 26 + 8, 8);
    gfx_text_ui_bold(plx + 12, list_y + 2, tr("media_playlist"), w11_ink());
    const char *loop_label = pl_loop ? tr("media_loop_on") : tr("media_loop_off");
    int loop_w = gfx_text_ui_width(loop_label);
    int loop_x = plx + 238 - 10 - loop_w;
    int loop_min = plx + 12 + gfx_text_ui_bold_width(tr("media_playlist")) + 8;
    if (loop_x < loop_min) loop_x = loop_min;
    gfx_text_ui_ellipsis(loop_x, list_y + 2, loop_label, plx + 228 - loop_x,
                         pl_loop ? w11_accent() : w11_muted());
    if (pl_n == 0)
        gfx_text_ui(plx + 8, list_y + 26, tr("media_playlist_empty"), w11_muted());
    int pl_rows = (rows * 26 - 22) / 22;
    if (pl_rows < 1) pl_rows = 1;
    for (int r = 0; r < pl_n && r < pl_rows; r++) {
        int ry = list_y + 22 + r * 22;
        if (r == pl_sel)
            gfx_round_rect(plx + 6, ry, 226, 20, 5, w11_accent_soft());
        gfx_text_ui_ellipsis(plx + 8, ry + 3, items[pl[r]].name, 220, w11_ink());
    }
    /* Transport (clickable seek bar + volume) and metadata status. */
    draw_transport(x, y, w, h);
    draw_status_bar(x, y, w, h);
}
