/* WindClone — Sound Blaster 16 playback. See audio.h.
 *
 * One permanent low-16MiB DMA frame and one queued PCM track: begin_track()
 * programs the DSP rate and starts the first 4 KiB single-cycle block;
 * audio_pump() (idle loop) feeds the following blocks as their playback time
 * elapses. A syscall only copies samples into the queue and returns, so user
 * programs keep running while the card plays.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "audio.h"
#include "io.h"
#include "pmm.h"
#include "serial.h"
#include "timer.h"
#include "log.h"

#define SB_BASE        0x220
#define SB_MIXER_ADDR  (SB_BASE + 0x04)
#define SB_MIXER_DATA  (SB_BASE + 0x05)
#define SB_DSP_RESET   (SB_BASE + 0x06)
#define SB_DSP_READ    (SB_BASE + 0x0A)
#define SB_DSP_WRITE   (SB_BASE + 0x0C)
#define SB_DSP_WSTATUS (SB_BASE + 0x0C)
#define SB_DSP_RSTATUS (SB_BASE + 0x0E)

#define DMA_MASK       0x0A
#define DMA_CLEAR_FF   0x0C
#define DMA_MODE       0x0B
#define DMA_CH1_ADDR   0x02
#define DMA_CH1_COUNT  0x03
#define DMA_CH1_PAGE   0x83

#define BEEP_RATE      22050u
#define CHUNK_BYTES    4096u

static int present;
static unsigned version_major, version_minor;

/* One permanent low-16MiB DMA frame and the queued PCM track. The 8237 page
 * register can only address the first 16 MiB, so this frame must live there. */
static uint64_t dma_phys;
static uint8_t *dma_buf;
static uint8_t  pcm[AUDIO_PCM_MAX];
static int      pcm_active;
static uint32_t pcm_rate;
static uint32_t pcm_total;
static uint32_t pcm_pos;          /* bytes handed to the DSP so far */
static int      pcm_stream_mode;  /* continuous append queue active */
static int      pcm_waiting;      /* stream queue underrun, waiting for append */
static uint32_t pcm_base_abs;     /* absolute output index of pcm[0] */
static uint32_t pcm_start_abs;    /* absolute output index at pcm_start_tick */
static uint64_t pcm_start_tick;   /* timer tick when playback began */
static uint64_t pcm_chunk_end;    /* tick at which the current block ends */
static uint64_t pcm_chunk_start;  /* tick at which the current block began */
static uint32_t pcm_chunk_bytes;  /* bytes handed in the current block */
static int      volume_pct = 54;
static int      mixer_applied = -1;
static int      ui_sounds = 1;
static int      startup_sound = 1;
static int      notify_sound = 1;

#define AUDIO_APP_MAX 8
static char     app_names[AUDIO_APP_MAX][24];
static int      app_vols[AUDIO_APP_MAX];
static int      app_n;
static char     active_app[24] = "system";
static int      skip_begin_gain;

static void short_delay(void)
{
    for (volatile int i = 0; i < 1000; i++)
        (void)inb(0x80);
}

static int mixer_write(uint8_t reg, uint8_t val)
{
    for (int i = 0; i < 100000; i++)
        if ((inb(SB_MIXER_ADDR) & 0x80) == 0)
            break;
    outb(SB_MIXER_ADDR, reg);
    outb(SB_MIXER_DATA, val);
    return 0;
}

static int dsp_write(uint8_t v)
{
    for (int i = 0; i < 200000; i++) {
        if ((inb(SB_DSP_WSTATUS) & 0x80) == 0) {
            outb(SB_DSP_WRITE, v);
            return 0;
        }
    }
    return -1;
}

static int dsp_read(uint8_t *out)
{
    for (int i = 0; i < 200000; i++) {
        if (inb(SB_DSP_RSTATUS) & 0x80) {
            *out = inb(SB_DSP_READ);
            return 0;
        }
    }
    return -1;
}

static int dsp_reset(void)
{
    outb(SB_DSP_RESET, 1);
    short_delay();
    outb(SB_DSP_RESET, 0);
    for (int i = 0; i < 200000; i++) {
        if (inb(SB_DSP_RSTATUS) & 0x80) {
            uint8_t v = inb(SB_DSP_READ);
            if (v == 0xAA)
                return 0;
            return -1;
        }
    }
    return -1;
}

static int ensure_dma(void)
{
    if (dma_buf != 0)
        return 0;
    dma_phys = pmm_alloc_frame_below(0x1000000ULL);
    if (dma_phys == 0)
        return -1;
    dma_buf = (uint8_t *)(uintptr_t)pmm_phys_to_virt(dma_phys);
    return 0;
}

static void put_hex2(char *out, uint8_t v)
{
    static const char h[] = "0123456789abcdef";
    out[0] = h[v >> 4];
    out[1] = h[v & 0x0F];
    out[2] = '\0';
}

static void apply_mixer_volume(void)
{
    uint8_t att = (uint8_t)((volume_pct * 255) / 100);
    mixer_write(0x22, att);
    mixer_write(0x04, att);
    mixer_applied = volume_pct;
}

int audio_init(void)
{
    present = 0;
    mixer_applied = -1;
    if (dsp_reset() != 0) {
        serial_write("audio: no Sound Blaster 16 at 0x220 - sound disabled\n");
        return -1;
    }
    version_major = version_minor = 0;
    if (dsp_write(0xE1) == 0) {
        uint8_t a = 0, b = 0;
        if (dsp_read(&a) == 0 && dsp_read(&b) == 0) {
            version_major = a;
            version_minor = b;
        }
    }
    /* Open the mixer, then apply the level Settings already loaded. 0xFF is
     * the loudest (0 attenuation); audio_set_volume() maps 0..100 onto it. */
    mixer_write(0x0E, 0x00);
    present = 1;
    apply_mixer_volume();
    char hx[3];
    serial_write("audio: SB16 DSP ready at 0x220, version ");
    serial_write_dec(version_major);
    serial_write(".");
    serial_write_dec(version_minor);
    serial_write(", mixer 0x22=0x");
    put_hex2(hx, (uint8_t)((volume_pct * 255) / 100));
    serial_write(hx);
    serial_write(" 0x04=0x");
    serial_write(hx);
    serial_write("\n");
    klog("audio: SB16 DSP %u.%u ready at 0x220 - 8-bit mono up to %u Hz, volume %d%%",
         version_major, version_minor, (unsigned)AUDIO_RATE_MAX, volume_pct);
    return 0;
}

int audio_present(void)
{
    return present;
}

/* Program 8237 channel 1 for one 8-bit single-cycle playback block in the
 * low 16 MiB and start the DSP. */
static int start_chunk(uint64_t phys, uint32_t n)
{
    if (phys + n > 0x1000000ULL || n == 0 || n > CHUNK_BYTES)
        return -1;
    uint32_t count = n - 1;
    outb(DMA_MASK, 0x05);
    outb(DMA_CLEAR_FF, 0x00);
    outb(DMA_MODE, 0x49);
    outb(DMA_CH1_ADDR, (uint8_t)(phys & 0xFF));
    outb(DMA_CH1_ADDR, (uint8_t)((phys >> 8) & 0xFF));
    outb(DMA_CH1_PAGE, (uint8_t)((phys >> 16) & 0xFF));
    outb(DMA_CH1_COUNT, (uint8_t)(count & 0xFF));
    outb(DMA_CH1_COUNT, (uint8_t)((count >> 8) & 0xFF));
    outb(DMA_MASK, 0x01);

    __asm__ volatile("wbinvd" ::: "memory");
    if (dsp_write(0x14) != 0 ||         /* single-cycle 8-bit DMA playback  */
        dsp_write((uint8_t)(count & 0xFF)) != 0 ||
        dsp_write((uint8_t)((count >> 8) & 0xFF)) != 0) {
        outb(DMA_MASK, 0x05);
        return -1;
    }
    return 0;
}

static int program_rate(uint32_t rate)
{
    if (dsp_write(0xD1) != 0)           /* speaker on */
        return -1;
    if (dsp_write(0x41) != 0 ||         /* set output sample rate */
        dsp_write((uint8_t)(rate >> 8)) != 0 ||
        dsp_write((uint8_t)(rate & 0xFF)) != 0)
        return -1;
    return 0;
}

static void halt_engine(void)
{
    outb(DMA_MASK, 0x05);
    dsp_write(0xD3);                    /* speaker off */
    pcm_active = 0;
}

static void wait_ms(unsigned ms)
{
    uint64_t ticks = (uint64_t)(ms / 10u) + (ms % 10u ? 1u : 0u);
    if (ticks == 0)
        ticks = 1;
    uint64_t start = timer_ticks();
    while (timer_ticks() - start < ticks) {
        unsigned long flags;
        __asm__ volatile("pushfq; pop %0" : "=r"(flags));
        if (flags & 0x200UL)
            __asm__ volatile("hlt");
        else
            __asm__ volatile("pause");
    }
}

/* Hand the next chunk of the queued track to the card. Sets the tick at which
 * the single-cycle transfer should have finished. */
static int next_chunk(void)
{
    uint32_t n = pcm_total - pcm_pos;
    if (n > CHUNK_BYTES)
        n = CHUNK_BYTES;
    if (n == 0)
        return -1;
    for (uint32_t i = 0; i < n; i++)
        dma_buf[i] = pcm[pcm_pos + i];
    if (start_chunk(dma_phys, n) != 0)
        return -1;
    uint64_t ticks = ((uint64_t)n * 100ULL + pcm_rate - 1) / pcm_rate;
    if (ticks < 1)
        ticks = 1;
    pcm_chunk_start = timer_ticks();
    pcm_chunk_end = pcm_chunk_start + ticks;
    pcm_chunk_bytes = n;
    pcm_pos += n;
    return 0;
}

/* Gain par application : 0 = muet, 100 = neutre. Le mixeur materiel SB16
 * reste le volume maitre ; ceci attenue les echantillons du flux courant.
 * Chaque piste est mise a l'echelle une seule fois, a son demarrage. */
static void audio_apply_app_gain(uint8_t *buf, uint32_t len)
{
    int vol = audio_app_volume_get(active_app);
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    if (vol != 100) {
        for (uint32_t i = 0; i < len; i++) {
            int s = ((int)buf[i] - 128) * vol / 100;
            if (s < -128) s = -128;
            if (s > 127) s = 127;
            buf[i] = (uint8_t)(s + 128);
        }
    }
    if (vol == 0) {
        serial_write("audio: app muted app=");
        serial_write(active_app);
    } else {
        serial_write("audio: app mix app=");
        serial_write(active_app);
        serial_write(" volume=");
        serial_write_dec((uint64_t)vol);
    }
    serial_write(" samples=");
    serial_write_dec(len);
    serial_write("\n");
}

void audio_set_app(const char *app)
{
    if (app == 0 || app[0] == '\0') app = "system";
    int i = 0;
    while (app[i] && i < (int)sizeof active_app - 1) {
        char c = app[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        active_app[i] = c;
        i++;
    }
    active_app[i] = '\0';
}

const char *audio_active_app(void) { return active_app; }

static int begin_track(uint32_t total, uint32_t rate)
{
    if (!present || total == 0 || rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX)
        return -1;
    if (!skip_begin_gain)
        audio_apply_app_gain(pcm, total);
    skip_begin_gain = 0;
    if (ensure_dma() != 0)
        return -1;
    halt_engine();
    if (program_rate(rate) != 0)
        return -1;
    pcm_active = 1;
    pcm_stream_mode = 0;
    pcm_waiting = 0;
    pcm_base_abs = 0;
    pcm_start_abs = 0;
    pcm_rate = rate;
    pcm_total = total;
    pcm_pos = 0;
    pcm_chunk_bytes = 0;
    pcm_chunk_start = timer_ticks();
    pcm_start_tick = timer_ticks();
    if (next_chunk() != 0) {
        halt_engine();
        return -1;
    }
    return 0;
}

static int pcm_args_ok(uint32_t len, uint32_t rate)
{
    return present && len > 0 && len <= AUDIO_PCM_MAX &&
           rate >= AUDIO_RATE_MIN && rate <= AUDIO_RATE_MAX;
}

int audio_queue_pcm(const uint8_t *src, uint32_t len, uint32_t rate)
{
    if (src == 0 || !pcm_args_ok(len, rate))
        return -1;
    for (uint32_t i = 0; i < len; i++)
        pcm[i] = src[i];
    if (begin_track(len, rate) != 0)
        return -1;
    serial_write("audio: pcm start ");
    serial_write_dec(len);
    serial_write(" bytes at ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 DMA\n");
    klog("audio: pcm start %u bytes %u Hz (8-bit mono, async)", len, rate);
    return 0;
}

/* Byte offset into pcm[] that the DSP is playing right now, estimated from
 * the block start tick and the 100 Hz clock. */
static uint32_t pcm_play_pos(void)
{
    if (!pcm_active || pcm_chunk_bytes == 0)
        return pcm_pos;
    uint32_t chunk_begin = pcm_pos - pcm_chunk_bytes;
    uint64_t elapsed = timer_ticks() - pcm_chunk_start;
    uint64_t drift = (elapsed * (uint64_t)pcm_rate) / 100ULL;
    if (drift > pcm_chunk_bytes)
        drift = pcm_chunk_bytes;
    return chunk_begin + (uint32_t)drift;
}

/* Overlay a short PCM sound on top of what is playing (used by winmm
 * PlaySoundA for game sounds). With no active track this is the normal
 * audio_queue_pcm() start; with a track already playing, the remaining part
 * of the current sound and the new one are mixed sample by sample (8-bit
 * unsigned, mono, resampled by nearest neighbour to the current rate) and
 * handed back to the same 8237 DMA channel, so a door no longer cuts a shot.
 * Several overlays in a row accumulate in the remaining track. */
int audio_mix_pcm(const uint8_t *src, uint32_t len, uint32_t rate)
{
    if (src == 0 || !pcm_args_ok(len, rate))
        return -1;
    if (!pcm_active || pcm_stream_mode)
        return audio_queue_pcm(src, len, rate);
    uint32_t out_rate = pcm_rate;
    uint32_t cur = pcm_play_pos();
    if (cur > pcm_total)
        cur = pcm_total;
    uint32_t remain = pcm_total - cur;
    uint32_t scaled = (uint32_t)(((uint64_t)len * out_rate) / rate);
    if (scaled == 0)
        scaled = 1;
    uint32_t outlen = remain > scaled ? remain : scaled;
    if (outlen > AUDIO_PCM_MAX)
        outlen = AUDIO_PCM_MAX;
    /* In place: pcm[cur + i] is read before pcm[i] is written and cur + i >= i,
     * so the untouched tail of the old sound is never overwritten early. */
    for (uint32_t i = 0; i < outlen; i++) {
        int a = 0x80, b = 0x80;
        if (i < remain)
            a = pcm[cur + i];
        uint64_t j = ((uint64_t)i * rate) / out_rate;
        if (j < len)
            b = src[(uint32_t)j];
        int vol = audio_app_volume_get(active_app);
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        int bs = ((b - 0x80) * vol) / 100;
        int s = (a - 0x80) + bs;
        if (s < -128) s = -128;
        if (s > 127) s = 127;
        pcm[i] = (uint8_t)(s + 0x80);
    }
    skip_begin_gain = 1;
    if (begin_track(outlen, out_rate) != 0)
        return -1;
    serial_write("audio: pcm mix voices=2 len=");
    serial_write_dec(len);
    serial_write(" rate=");
    serial_write_dec(rate);
    serial_write(" left=");
    serial_write_dec(remain);
    serial_write(" out_rate=");
    serial_write_dec(out_rate);
    serial_write(" bytes=");
    serial_write_dec(outlen);
    serial_write("\n");
    klog("audio: pcm mix voices=2 %u bytes %u Hz + %u bytes left at %u Hz -> %u bytes",
         len, rate, remain, out_rate, outlen);
    return 0;
}

int audio_queue_pcm16(const int16_t *src, uint32_t len, uint32_t rate)
{
    if (src == 0 || !present || len == 0 || len > AUDIO_PCM_MAX)
        return -1;
    uint32_t step = 1;
    while (rate / step > AUDIO_RATE_MAX && step < 8)
        step++;
    rate /= step;
    if (rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX)
        return -1;
    uint32_t out = 0;
    for (uint32_t i = 0; i < len; i += step) {
        int s = ((int)src[i] >> 8) + 128;
        if (s < 0) s = 0;
        if (s > 255) s = 255;
        pcm[out++] = (uint8_t)s;
    }
    if (out == 0 || begin_track(out, rate) != 0)
        return -1;
    serial_write("audio: pcm start ");
    serial_write_dec(out);
    serial_write(" 16-bit samples at ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 DMA (async)\n");
    klog("audio: pcm16 start %u samples %u Hz -> 8-bit mono (async)", out, rate);
    return 0;
}

int audio_play_pcm(const uint8_t *samples, unsigned len, unsigned rate)
{
    if (samples == 0 || len == 0 || len > AUDIO_PCM_MAX ||
        rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX)
        return -1;
    if (!present)
        return -1;
    return audio_queue_pcm(samples, len, rate) == 0 ? (int)len : -1;
}

int audio_play_pcm16(const int16_t *samples, unsigned len, unsigned rate)
{
    if (samples == 0 || len == 0 || len > AUDIO_PCM_MAX ||
        rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX)
        return -1;
    if (!present)
        return -1;
    if (audio_queue_pcm16(samples, len, rate) != 0)
        return -1;
    serial_write("audio: pcm16 ");
    serial_write_dec(len);
    serial_write(" samples @ ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 DMA (async)\n");
    klog("audio: pcm16 %u samples @ %u Hz queued (async, 8-bit mono)", len, rate);
    return (int)len;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

int audio_queue_wav(const uint8_t *wav, uint32_t len)
{
    if (!present || wav == 0 || len < 12 || len > AUDIO_WAV_MAX)
        return -1;
    if (wav[0] != 'R' || wav[1] != 'I' || wav[2] != 'F' || wav[3] != 'F' ||
        wav[8] != 'W' || wav[9] != 'A' || wav[10] != 'V' || wav[11] != 'E')
        return -1;

    int have_fmt = 0, have_data = 0;
    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t rate = 0, data_off = 0, data_len = 0;
    uint32_t off = 12;
    while (off + 8 <= len) {
        const uint8_t *id = wav + off;
        uint32_t sz = le32(wav + off + 4);
        uint32_t body = off + 8;
        if (sz > len - body)
            sz = len - body;
        if (id[0] == 'f' && id[1] == 'm' && id[2] == 't' && id[3] == ' ') {
            if (sz >= 16) {
                format = le16(wav + body);
                channels = le16(wav + body + 2);
                rate = le32(wav + body + 4);
                bits = le16(wav + body + 14);
                have_fmt = 1;
            }
        } else if (id[0] == 'd' && id[1] == 'a' && id[2] == 't' && id[3] == 'a') {
            if (!have_data) {
                data_off = body;
                data_len = sz;
                have_data = 1;
            }
        }
        uint32_t step = sz + (sz & 1u);
        if (step < sz || off + 8 + step < off)
            break;
        off += 8 + step;
    }
    if (!have_fmt || !have_data)
        return -1;
    if (format != 1 || (channels != 1 && channels != 2) ||
        (bits != 8 && bits != 16) ||
        rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX || data_len == 0)
        return -1;

    uint32_t frame = (uint32_t)channels * (bits / 8u);
    uint32_t frames = data_len / frame;
    if (frames == 0)
        return -1;
    uint32_t out = 0;
    for (uint32_t f = 0; f < frames && out < AUDIO_PCM_MAX; f++) {
        const uint8_t *p = wav + data_off + f * frame;
        int s;
        if (bits == 16) {
            int l = (int16_t)le16(p);
            if (channels == 2) {
                int r = (int16_t)le16(p + 2);
                l = (l + r) / 2;
            }
            s = (l >> 8) + 128;
        } else {
            int l = p[0];
            if (channels == 2)
                l = (l + p[1]) / 2;
            s = l;
        }
        if (s < 0) s = 0;
        if (s > 255) s = 255;
        pcm[out++] = (uint8_t)s;
    }
    if (out == 0)
        return -1;
    if (begin_track(out, rate) != 0)
        return -1;
    serial_write("audio: wav ");
    serial_write_dec(len);
    serial_write(" bytes, ");
    serial_write_dec(rate);
    serial_write(" Hz, ");
    serial_write_dec(channels);
    serial_write(" ch, ");
    serial_write_dec(bits);
    serial_write("-bit -> ");
    serial_write_dec(out);
    serial_write(" PCM samples queued\n");
    klog("audio: wav %u bytes %u Hz %u ch %u-bit -> %u samples",
         len, rate, (unsigned)channels, (unsigned)bits, out);
    return 0;
}

void audio_pump(void)
{
    if (!pcm_active)
        return;
    if (timer_ticks() < pcm_chunk_end)
        return;
    if (pcm_pos < pcm_total) {
        if (next_chunk() != 0) {
            halt_engine();
            serial_write("audio: pcm stopped on DMA error\n");
        }
        return;
    }
    if (pcm_stream_mode) {
        if (!pcm_waiting) {
            pcm_waiting = 1;
            halt_engine();
            pcm_start_abs = pcm_base_abs + pcm_pos;
            pcm_start_tick = timer_ticks();
        }
        return;
    }
    uint32_t total = pcm_total, rate = pcm_rate;
    halt_engine();
    serial_write("audio: pcm done ");
    serial_write_dec(total);
    serial_write(" samples at ");
    serial_write_dec(rate);
    serial_write(" Hz\n");
    klog("audio: pcm done %u samples %u Hz", total, rate);
}

int audio_stop(void)
{
    if (pcm_stream_mode) {
        halt_engine();
        pcm_stream_mode = 0;
        pcm_waiting = 0;
        pcm_active = 0;
        return 0;
    }
    if (!pcm_active)
        return 0;
    uint32_t pos = pcm_pos, total = pcm_total;
    halt_engine();
    serial_write("audio: pcm stopped at ");
    serial_write_dec(pos);
    serial_write("/");
    serial_write_dec(total);
    serial_write(" samples\n");
    return 0;
}

int audio_tone(unsigned hz, unsigned ms)
{
    if (!present)
        return -1;
    if (hz < 40) hz = 40;
    if (hz > 8000) hz = 8000;
    if (ms < 20) ms = 20;
    if (ms > 3000) ms = 3000;
    const uint32_t rate = BEEP_RATE;
    uint32_t total = (uint32_t)(((uint64_t)rate * ms) / 1000ULL);
    if (total == 0) total = 1;
    if (total > AUDIO_PCM_MAX) total = AUDIO_PCM_MAX;
    uint32_t period = rate / hz;
    if (period < 2) period = 2;
    for (uint32_t i = 0; i < total; i++)
        pcm[i] = ((i % period) < period / 2) ? 0xD0 : 0x30;
    if (begin_track(total, rate) != 0)
        return -1;
    serial_write("audio: tone ");
    serial_write_dec(hz);
    serial_write(" Hz ");
    serial_write_dec(ms);
    serial_write(" ms - ");
    serial_write_dec(total);
    serial_write(" samples through SB16 DMA (async)\n");
    klog("audio: tone %u Hz %u ms started, %u samples async SB16 DMA",
         hz, ms, (unsigned)total);
    return 0;
}

int audio_queue_beep(unsigned hz, unsigned ms)
{
    if (!present)
        return -1;
    if (hz < 40) hz = 40;
    if (hz > 8000) hz = 8000;
    if (ms < 10) ms = 10;
    if (ms > 3000) ms = 3000;
    const uint32_t rate = 11025;
    uint32_t total = (rate * ms) / 1000u;
    if (total < 1) total = 1;
    if (total > AUDIO_PCM_MAX) total = AUDIO_PCM_MAX;
    uint32_t period = rate / hz;
    if (period < 2) period = 2;
    for (uint32_t i = 0; i < total; i++)
        pcm[i] = ((i % period) < period / 2) ? 0xD0 : 0x30;
    if (begin_track(total, rate) != 0)
        return -1;
    serial_write("audio: beep queued ");
    serial_write_dec(hz);
    serial_write(" Hz ");
    serial_write_dec(ms);
    serial_write(" ms (");
    serial_write_dec(total);
    serial_write(" samples)\n");
    return 0;
}

int audio_startup_chime(void)
{
    if (!startup_sound) {
        serial_write("audio: startup chime muted\n");
        return 0;
    }
    if (!present)
        return -1;
    static const unsigned notes[3] = { 523, 659, 784 };
    static const unsigned durs[3]  = { 70, 70, 130 };
    const uint32_t rate = 11025;
    uint32_t at = 0;
    for (int k = 0; k < 3; k++) {
        uint32_t n = (rate * durs[k]) / 1000u;
        uint32_t period = rate / notes[k];
        for (uint32_t i = 0; i < n && at < AUDIO_PCM_MAX; i++) {
            uint32_t amp = 0x40;
            if (i < 120) amp = 0x40 * i / 120;
            if (i + 180 > n) amp = 0x40 * (n > i ? n - i : 0) / 180;
            uint8_t hi = (uint8_t)(0x80 + (int)amp);
            uint8_t lo = (uint8_t)(0x80 - (int)amp);
            pcm[at++] = ((i % period) < period / 2) ? hi : lo;
        }
    }
    if (at == 0 || begin_track(at, rate) != 0)
        return -1;
    serial_write("audio: startup chime 3 notes, ");
    serial_write_dec(at);
    serial_write(" samples at 11025 Hz queued\n");
    return 0;
}

int audio_beep(unsigned hz, unsigned ms)
{
    if (!present)
        return -1;
    if (hz < 40)
        hz = 40;
    if (hz > 8000)
        hz = 8000;
    if (ms < 20)
        ms = 20;
    if (ms > 3000)
        ms = 3000;

    if (ensure_dma() != 0) {
        serial_write("audio: no low DMA frame under 16 MiB\n");
        return -1;
    }
    halt_engine();
    if (program_rate(BEEP_RATE) != 0)
        return -1;

    uint32_t total = (uint32_t)(((uint64_t)BEEP_RATE * ms) / 1000ULL);
    if (total == 0)
        total = 1;
    uint32_t period = BEEP_RATE / hz;
    if (period < 2)
        period = 2;

    serial_write("audio: beep ");
    serial_write_dec(hz);
    serial_write(" Hz ");
    serial_write_dec(ms);
    serial_write(" ms - ");
    serial_write_dec(total);
    serial_write(" samples through SB16 DMA\n");

    uint32_t sent = 0;
    uint32_t phase = 0;
    while (sent < total) {
        uint32_t n = total - sent;
        if (n > CHUNK_BYTES)
            n = CHUNK_BYTES;
        for (uint32_t i = 0; i < n; i++) {
            dma_buf[i] = (phase < period / 2) ? 0xD0 : 0x30;
            phase++;
            if (phase >= period)
                phase = 0;
        }
        if (start_chunk(dma_phys, n) != 0) {
            halt_engine();
            return -1;
        }
        unsigned block_ms = (unsigned)(((uint64_t)n * 1000ULL) / BEEP_RATE);
        wait_ms(block_ms + 35);
        sent += n;
    }
    halt_engine();

    klog("audio: beep %u Hz %u ms done, %u samples (SB16 8-bit mono %u Hz)",
         hz, ms, (unsigned)total, (unsigned)BEEP_RATE);
    return 0;
}

void audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    int changed = (percent != volume_pct);
    volume_pct = percent;
    if (!present)
        return;                         /* applied when audio_init() opens the card */
    if (!changed && mixer_applied == volume_pct)
        return;
    apply_mixer_volume();
    if (changed) {
        serial_write("audio: mixer volume ");
        serial_write_dec((unsigned)volume_pct);
        serial_write("%\n");
        klog("audio: volume %d%% (mixer 0x22=0x%02x 0x04=0x%02x)",
             volume_pct, (unsigned)((volume_pct * 255) / 100),
             (unsigned)((volume_pct * 255) / 100));
    }
}

int audio_volume(void)
{
    return volume_pct;
}

void audio_get_info(int *p_present, int *p_playing, int *p_rate, int *p_vol,
                    uint64_t *p_total, uint64_t *p_pos)
{
    if (p_present) *p_present = present;
    if (p_playing) *p_playing = pcm_active ? 1 : 0;
    if (p_rate)    *p_rate = (int)(pcm_active ? pcm_rate : BEEP_RATE);
    if (p_vol)     *p_vol = volume_pct;
    if (p_total)   *p_total = pcm_active ? pcm_total : 0;
    if (p_pos)     *p_pos = pcm_active ? pcm_pos : 0;
}

void audio_ui_beep(unsigned hz, unsigned ms)
{
    if (!present || !ui_sounds || volume_pct == 0 || pcm_active)
        return;
    (void)audio_queue_beep(hz, ms);
}

void audio_set_ui_enabled(int on)
{
    ui_sounds = on ? 1 : 0;
}

int audio_ui_enabled(void)
{
    return ui_sounds;
}

static int audio_app_name_eq(const char *a, const char *b)
{
    int i = 0;
    while (a[i] && b[i]) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int audio_app_slot(const char *app, int create)
{
    if (!app || !app[0]) return -1;
    for (int i = 0; i < app_n; i++)
        if (audio_app_name_eq(app_names[i], app)) return i;
    if (!create || app_n >= AUDIO_APP_MAX) return -1;
    int i = app_n++;
    int k = 0;
    while (app[k] && k < 23) { app_names[i][k] = app[k]; k++; }
    app_names[i][k] = '\0';
    app_vols[i] = 100;
    return i;
}

int audio_app_volume_get(const char *app)
{
    int i = audio_app_slot(app, 0);
    return i >= 0 ? app_vols[i] : 100;
}

void audio_app_volume_set(const char *app, int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    int i = audio_app_slot(app, 1);
    if (i < 0) return;
    app_vols[i] = percent;
    serial_write("audio: app volume ");
    serial_write(app_names[i]);
    serial_write(" ");
    serial_write_dec((uint64_t)percent);
    serial_write("\n");
}

void audio_set_startup_enabled(int on)
{
    startup_sound = on ? 1 : 0;
}

int audio_startup_enabled(void)
{
    return startup_sound;
}

void audio_set_notify_enabled(int on)
{
    notify_sound = on ? 1 : 0;
}

int audio_notify_enabled(void)
{
    return notify_sound;
}

void audio_notify_sound(void)
{
    if (!notify_sound) {
        serial_write("audio: notification muted (option off)\n");
        return;
    }
    if (!ui_sounds || volume_pct == 0) {
        serial_write("audio: notification muted (master)\n");
        return;
    }
    if (!present) {
        serial_write("audio: notification sound unavailable (no card)\n");
        return;
    }
    serial_write("audio: notification sound\n");
    if (!pcm_active)
        (void)audio_queue_beep(880, 90);
}

/* Async (non-blocking) PCM16 playback used by vidplay's AAC track. Samples
 * are copied into the engine's queue and advanced by audio_pump() from the
 * idle loop; rates above 22050 Hz (AAC is 44100) are decimated to fit the
 * 8-bit mono queue. Returns 0 on success. */
int audio_play_pcm16_async(const int16_t *samples, unsigned len, unsigned rate)
{
    if (!present || samples == 0 || len == 0)
        return -1;
    if (rate < AUDIO_RATE_MIN) rate = AUDIO_RATE_MIN;
    if (rate > 44100) rate = 44100;
    if (len > AUDIO_PCM_MAX) len = AUDIO_PCM_MAX;
    if (audio_queue_pcm16(samples, len, rate) != 0)
        return -1;
    serial_write("audio: pcm16 ");
    serial_write_dec(len);
    serial_write(" samples @ ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 DMA (async)\n");
    klog("audio: pcm16 async %u samples @ %u Hz started", len, rate);
    return 0;
}

/* Poll async playback. audio_pump() advances the DMA in the idle loop, so this
 * only reports whether the queue is still playing (1) or done (0). */
int audio_pcm16_poll(void)
{
    return pcm_active ? 1 : 0;
}

/* Append samples to the continuous stream queue. The first call starts the
 * card; later calls compact already-handed bytes and append, without a gap. */
int audio_play_pcm16_append(const int16_t *samples, unsigned len, unsigned rate)
{
    if (!present || samples == 0 || len == 0)
        return -1;
    if (rate < AUDIO_RATE_MIN) rate = AUDIO_RATE_MIN;
    if (rate > 44100) rate = 44100;
    uint32_t step = 1;
    while (rate / step > AUDIO_RATE_MAX && step < 8)
        step++;
    rate /= step;
    if (rate < AUDIO_RATE_MIN || rate > AUDIO_RATE_MAX)
        return -1;
    uint32_t outlen = (len + step - 1) / step;
    if (outlen > AUDIO_PCM_MAX)
        outlen = AUDIO_PCM_MAX;

    if (!pcm_stream_mode) {
        uint32_t at = 0;
        int vol = audio_app_volume_get(active_app);
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        for (uint32_t i = 0; i < len && at < outlen; i += step) {
            int s = ((int)samples[i] >> 8);
            s = s * vol / 100;
            s += 128;
            if (s < 0) s = 0;
            if (s > 255) s = 255;
            pcm[at++] = (uint8_t)s;
        }
        skip_begin_gain = 1;
        if (at == 0 || begin_track(at, rate) != 0)
            return -1;
        pcm_stream_mode = 1;
        pcm_waiting = 0;
        pcm_base_abs = 0;
        pcm_start_abs = 0;
        pcm_start_tick = timer_ticks();
        serial_write("audio: pcm stream start ");
        serial_write_dec(at);
        serial_write(" samples at ");
        serial_write_dec(rate);
        serial_write(" Hz\n");
        klog("audio: pcm stream start %u samples @ %u Hz", at, rate);
        return 0;
    }

    uint32_t played_now = (uint32_t)audio_pcm16_pos();
    if (pcm_pos > 0) {
        uint32_t remain = pcm_total - pcm_pos;
        for (uint32_t ci = 0; ci < remain; ci++)
            pcm[ci] = pcm[pcm_pos + ci];
        pcm_base_abs += pcm_pos;
        pcm_total = remain;
        pcm_pos = 0;
        pcm_start_abs = played_now;
        pcm_start_tick = timer_ticks();
    }
    uint32_t room = AUDIO_PCM_MAX - pcm_total;
    if (outlen > room) outlen = room;
    uint32_t at = pcm_total;
    int vol = audio_app_volume_get(active_app);
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    for (uint32_t i = 0; i < len && outlen > 0; i += step) {
        int s = ((int)samples[i] >> 8);
        s = s * vol / 100;
        s += 128;
        if (s < 0) s = 0;
        if (s > 255) s = 255;
        pcm[at++] = (uint8_t)s;
        outlen--;
    }
    pcm_total = at;
    if (pcm_waiting) {
        pcm_waiting = 0;
        pcm_active = 1;
        program_rate(pcm_rate);
        pcm_start_abs = pcm_base_abs + pcm_pos;
        pcm_start_tick = timer_ticks();
        pcm_chunk_end = 0;
    }
    return 0;
}

int audio_record_pcm(uint8_t *out, unsigned max, unsigned rate, unsigned ms)
{
    if (!present || out == 0 || max == 0)
        return -1;
    if (rate < 4000) rate = 4000;
    if (rate > 44100) rate = 44100;
    uint64_t phys = pmm_alloc_frame_below(0x1000000ULL);
    if (phys == 0)
        return -1;
    uint8_t *buf = (uint8_t *)pmm_phys_to_virt(phys);
    for (uint32_t i = 0; i < CHUNK_BYTES; i++) buf[i] = 0x80;
    unsigned total = (unsigned)(((uint64_t)rate * ms) / 1000ULL);
    if (total == 0) total = 1;
    if (total > max) total = max;
    if (total > CHUNK_BYTES) total = CHUNK_BYTES;
    uint32_t count = total - 1;
    outb(DMA_MASK, 0x05);
    outb(DMA_CLEAR_FF, 0x00);
    outb(DMA_MODE, 0x45);               /* ch1, single, device -> memory    */
    outb(DMA_CH1_ADDR, (uint8_t)(phys & 0xFF));
    outb(DMA_CH1_ADDR, (uint8_t)((phys >> 8) & 0xFF));
    outb(DMA_CH1_PAGE, (uint8_t)((phys >> 16) & 0xFF));
    outb(DMA_CH1_COUNT, (uint8_t)(count & 0xFF));
    outb(DMA_CH1_COUNT, (uint8_t)((count >> 8) & 0xFF));
    outb(DMA_MASK, 0x01);
    if (dsp_write(0x41) != 0 ||
        dsp_write((uint8_t)(rate >> 8)) != 0 ||
        dsp_write((uint8_t)(rate & 0xFF)) != 0 ||
        dsp_write(0x24) != 0 ||         /* 8-bit single-cycle ADC input    */
        dsp_write((uint8_t)(count & 0xFF)) != 0 ||
        dsp_write((uint8_t)((count >> 8) & 0xFF)) != 0) {
        outb(DMA_MASK, 0x05);
        pmm_free_frame(phys);
        return -1;
    }
    unsigned block_ms = (unsigned)(((uint64_t)total * 1000ULL) / rate);
    wait_ms(block_ms + 35);
    outb(DMA_MASK, 0x05);
    for (unsigned i = 0; i < total; i++) out[i] = buf[i];
    pmm_free_frame(phys);
    serial_write("audio: recorded ");
    serial_write_dec(total);
    serial_write(" samples @ ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 ADC\n");
    klog("audio: recorded %u samples @ %u Hz (SB16 8-bit mono ADC)", total, rate);
    return (int)total;
}

int audio_pcm16_pos(void)
{
    if (pcm_stream_mode) {
        if (!pcm_active || pcm_waiting)
            return (int)(pcm_base_abs + pcm_pos);
        uint64_t elapsed = timer_ticks() - pcm_start_tick;
        uint64_t played = (uint64_t)pcm_start_abs +
                          (elapsed * (uint64_t)pcm_rate) / 100ULL;
        uint64_t handed = (uint64_t)pcm_base_abs + pcm_pos;
        if (played > handed) played = handed;
        return (int)played;
    }
    if (!pcm_active)
        return (int)pcm_total; /* finished: report full length */
    /* Time-based position: smooth master clock, no chunk jumps. */
    uint64_t elapsed = timer_ticks() - pcm_start_tick;
    /* timer_ticks is 100 Hz */
    uint64_t played = (elapsed * (uint64_t)pcm_rate) / 100ULL;
    if (played > pcm_pos) played = pcm_pos; /* never ahead of handed data */
    if (played > pcm_total) played = pcm_total;
    return (int)played;
}
