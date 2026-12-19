/* WindClone — Sound Blaster 16 playback. See audio.h. */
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
#define SB_DSP_WRITE   (SB_BASE + 0x0C)   /* write status (read) / data (write) */
#define SB_DSP_WSTATUS (SB_BASE + 0x0C)
#define SB_DSP_RSTATUS (SB_BASE + 0x0E)

#define DMA_MASK       0x0A
#define DMA_CLEAR_FF   0x0C
#define DMA_MODE       0x0B
#define DMA_CH1_ADDR   0x02
#define DMA_CH1_COUNT  0x03
#define DMA_CH1_PAGE   0x83

/* 16-bit DMA channel 5 (SB16 high channel) */
#define DMA_CH5_ADDR   0xC4
#define DMA_CH5_COUNT  0xC6
#define DMA_CH5_PAGE   0x8B
#define DMA_MASK16     0xD4
#define DMA_CLEAR_FF16 0xD8
#define DMA_MODE16     0xD6

#define SAMPLE_RATE    22050u
#define CHUNK_BYTES    4096u
#define SB_VOLUME_MASK 0xFFFF

static int present;
static unsigned version_major, version_minor;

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
    /* The DSP answers a reset with one 0xAA byte; the read status bit says
     * when it has landed. A missing card leaves the bus at 0xFF and never
     * sets it (or returns a different byte), which is the honest "absent". */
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

int audio_init(void)
{
    present = 0;
    if (dsp_reset() != 0) {
        serial_write("audio: no Sound Blaster 16 at 0x220 - sound disabled\n");
        return -1;
    }
    /* Ask the DSP its version. Some clones ignore 0xE1, so a timeout is not
     * fatal; the reset signature was already the presence proof. */
    version_major = version_minor = 0;
    if (dsp_write(0xE1) == 0) {
        uint8_t a = 0, b = 0;
        if (dsp_read(&a) == 0 && dsp_read(&b) == 0) {
            version_major = a;
            version_minor = b;
        }
    }
    /* Master and voice volumes: 0xFF is the loudest setting (0 attenuation). */
    mixer_write(0x22, 0xFF);
    mixer_write(0x04, 0xFF);
    mixer_write(0x0E, 0x00);
    present = 1;
    serial_write("audio: SB16 DSP ready at 0x220, version ");
    serial_write_dec(version_major);
    serial_write(".");
    serial_write_dec(version_minor);
    serial_write(", mixer 0x22=0xFF 0x04=0xFF\n");
    klog("audio: SB16 DSP %u.%u ready at 0x220 - 8-bit mono %u Hz",
         version_major, version_minor, SAMPLE_RATE);
    return 0;
}

int audio_present(void)
{
    return present;
}

void audio_set_volume(int pct)
{
    if (!present) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    uint8_t v = (uint8_t)((pct * 255) / 100);
    mixer_write(0x22, v);
    mixer_write(0x04, v);
}

/* Program 8237 channel 1 for one 8-bit single-cycle playback block in the
 * low 16 MiB and start the DSP. */
static int start_chunk(uint64_t phys, uint32_t n)
{
    if (phys + n > 0x1000000ULL || n == 0 || n > CHUNK_BYTES)
        return -1;
    uint32_t count = n - 1;
    outb(DMA_MASK, 0x05);               /* mask channel 1 while programming */
    outb(DMA_CLEAR_FF, 0x00);           /* reset low/high flip-flop         */
    outb(DMA_MODE, 0x49);               /* ch1, single, memory -> device    */
    outb(DMA_CH1_ADDR, (uint8_t)(phys & 0xFF));
    outb(DMA_CH1_ADDR, (uint8_t)((phys >> 8) & 0xFF));
    outb(DMA_CH1_PAGE, (uint8_t)((phys >> 16) & 0xFF));
    outb(DMA_CH1_COUNT, (uint8_t)(count & 0xFF));
    outb(DMA_CH1_COUNT, (uint8_t)((count >> 8) & 0xFF));
    outb(DMA_MASK, 0x01);               /* unmask channel 1                 */

    __asm__ volatile("wbinvd" ::: "memory");
    if (dsp_write(0x14) != 0 ||         /* single-cycle 8-bit DMA playback  */
        dsp_write((uint8_t)(count & 0xFF)) != 0 ||
        dsp_write((uint8_t)((count >> 8) & 0xFF)) != 0) {
        outb(DMA_MASK, 0x05);
        return -1;
    }
    return 0;
}

/* Program 8237 channel 5 for one 16-bit single-cycle playback block. */
static int start_chunk16(uint64_t phys, uint32_t nwords)
{
    if (phys + nwords * 2 > 0x1000000ULL || nwords == 0 || nwords > CHUNK_BYTES / 2)
        return -1;
    /* 16-bit DMA requires word-aligned address and even count */
    if (phys & 1) return -1;
    uint32_t count = nwords - 1;
    outb(DMA_MASK16, 0x05);             /* mask channel 5 while programming */
    outb(DMA_CLEAR_FF16, 0x00);         /* reset low/high flip-flop         */
    outb(DMA_MODE16, 0x49);             /* ch5, single, memory -> device    */
    outb(DMA_CH5_ADDR, (uint8_t)((phys >> 1) & 0xFF));
    outb(DMA_CH5_ADDR, (uint8_t)(((phys >> 1) >> 8) & 0xFF));
    outb(DMA_CH5_PAGE, (uint8_t)((phys >> 16) & 0xFF));
    outb(DMA_CH5_COUNT, (uint8_t)(count & 0xFF));
    outb(DMA_CH5_COUNT, (uint8_t)((count >> 8) & 0xFF));
    outb(DMA_MASK16, 0x01);             /* unmask channel 5                 */

    __asm__ volatile("wbinvd" ::: "memory");
    if (dsp_write(0x91) != 0 ||         /* 16-bit single-cycle DMA playback */
        dsp_write((uint8_t)(count & 0xFF)) != 0 ||
        dsp_write((uint8_t)((count >> 8) & 0xFF)) != 0) {
        outb(DMA_MASK16, 0x05);
        return -1;
    }
    return 0;
}

static void wait_ms(unsigned ms)
{
    uint64_t ticks = (uint64_t)(ms / 10u) + (ms % 10u ? 1u : 0u);
    if (ticks == 0)
        ticks = 1;
    uint64_t start = timer_ticks();
    while (timer_ticks() - start < ticks)
        __asm__ volatile("pause");
}

static uint64_t async_phys;

/* Async PCM16 playback state */
static const int16_t *pcm16_async_samples;
static unsigned pcm16_async_len;
static unsigned pcm16_async_rate;
static unsigned pcm16_async_pos;
static unsigned pcm16_async_chunk_start_tick;
static int pcm16_async_playing;

int audio_tone(unsigned hz, unsigned ms)
{
    if (!present)
        return -1;
    if (hz < 40) hz = 40;
    if (hz > 8000) hz = 8000;
    if (ms < 20) ms = 20;
    if (ms > 185) ms = 185;            /* one 4 KiB DMA block ~185 ms */
    if (async_phys != 0) {
        outb(DMA_MASK, 0x05);
        pmm_free_frame(async_phys);
        async_phys = 0;
    }
    uint64_t phys = pmm_alloc_frame_below(0x1000000ULL);
    if (phys == 0) return -1;
    uint8_t *buf = (uint8_t *)pmm_phys_to_virt(phys);
    for (uint32_t i = 0; i < CHUNK_BYTES; i++) buf[i] = 0x80;
    if (dsp_write(0xD1) != 0) { pmm_free_frame(phys); return -1; }
    if (dsp_write(0x41) != 0 ||
        dsp_write((uint8_t)(SAMPLE_RATE >> 8)) != 0 ||
        dsp_write((uint8_t)(SAMPLE_RATE & 0xFF)) != 0) {
        pmm_free_frame(phys);
        return -1;
    }
    uint32_t total = (uint32_t)(((uint64_t)SAMPLE_RATE * ms) / 1000ULL);
    if (total == 0) total = 1;
    if (total > CHUNK_BYTES) total = CHUNK_BYTES;
    uint32_t period = SAMPLE_RATE / hz;
    if (period < 2) period = 2;
    uint32_t phase = 0;
    for (uint32_t i = 0; i < total; i++) {
        buf[i] = (phase < period / 2) ? 0xD0 : 0x30;
        phase++;
        if (phase >= period) phase = 0;
    }
    if (start_chunk(phys, total) != 0) {
        outb(DMA_MASK, 0x05);
        pmm_free_frame(phys);
        return -1;
    }
    async_phys = phys;
    serial_write("audio: tone ");
    serial_write_dec(hz);
    serial_write(" Hz ");
    serial_write_dec(ms);
    serial_write(" ms - ");
    serial_write_dec(total);
    serial_write(" samples through SB16 DMA (async)\n");
    klog("audio: tone %u Hz %u ms started, %u samples async SB16 DMA", hz, ms, (unsigned)total);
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

    uint64_t phys = pmm_alloc_frame_below(0x1000000ULL);
    if (phys == 0) {
        serial_write("audio: no low DMA frame under 16 MiB\n");
        return -1;
    }
    uint8_t *buf = (uint8_t *)pmm_phys_to_virt(phys);
    for (uint32_t i = 0; i < CHUNK_BYTES; i++)
        buf[i] = 0x80;

    if (dsp_write(0xD1) != 0) {         /* speaker on */
        pmm_free_frame(phys);
        return -1;
    }
    if (dsp_write(0x41) != 0 ||         /* set output sample rate */
        dsp_write((uint8_t)(SAMPLE_RATE >> 8)) != 0 ||
        dsp_write((uint8_t)(SAMPLE_RATE & 0xFF)) != 0) {
        pmm_free_frame(phys);
        return -1;
    }

    uint32_t total = (uint32_t)(((uint64_t)SAMPLE_RATE * ms) / 1000ULL);
    if (total == 0)
        total = 1;
    uint32_t period = SAMPLE_RATE / hz;
    if (period < 2)
        period = 2;

    uint32_t sent = 0;
    uint32_t phase = 0;
    while (sent < total) {
        uint32_t n = total - sent;
        if (n > CHUNK_BYTES)
            n = CHUNK_BYTES;
        for (uint32_t i = 0; i < n; i++) {
            uint8_t s = (phase < period / 2) ? 0xD0 : 0x30;
            buf[i] = s;
            phase++;
            if (phase >= period)
                phase = 0;
        }
        if (start_chunk(phys, n) != 0) {
            outb(DMA_MASK, 0x05);
            pmm_free_frame(phys);
            return -1;
        }
        /* Single-cycle DMA stops at terminal count. The PIT is 100 Hz, so wait
         * the block's playing time plus a small margin before reusing the
         * same frame for the next block. */
        unsigned block_ms = (unsigned)(((uint64_t)n * 1000ULL) / SAMPLE_RATE);
        wait_ms(block_ms + 35);
        sent += n;
    }
    outb(DMA_MASK, 0x05);
    dsp_write(0xD3);                    /* speaker off */
    pmm_free_frame(phys);

    serial_write("audio: beep ");
    serial_write_dec(hz);
    serial_write(" Hz ");
    serial_write_dec(ms);
    serial_write(" ms - ");
    serial_write_dec(total);
    serial_write(" samples through SB16 DMA\n");
    klog("audio: beep %u Hz %u ms done, %u samples (SB16 8-bit mono %u Hz)",
         hz, ms, (unsigned)total, SAMPLE_RATE);
    return 0;
}

int audio_play_pcm(const uint8_t *samples, unsigned len, unsigned rate)
{
    if (!present || samples == 0 || len == 0)
        return -1;
    if (rate < 4000) rate = 4000;
    if (rate > 44100) rate = 44100;
    if (async_phys != 0) {
        /* A queued async tone owns the DMA channel; wait for it to finish. */
        wait_ms(220);
    }
    uint64_t phys = pmm_alloc_frame_below(0x1000000ULL);
    if (phys == 0)
        return -1;
    uint8_t *buf = (uint8_t *)pmm_phys_to_virt(phys);
    if (dsp_write(0xD1) != 0) {
        pmm_free_frame(phys);
        return -1;
    }
    if (dsp_write(0x41) != 0 ||
        dsp_write((uint8_t)(rate >> 8)) != 0 ||
        dsp_write((uint8_t)(rate & 0xFF)) != 0) {
        pmm_free_frame(phys);
        return -1;
    }
    unsigned sent = 0;
    while (sent < len) {
        unsigned n = len - sent;
        if (n > CHUNK_BYTES)
            n = CHUNK_BYTES;
        for (unsigned i = 0; i < n; i++)
            buf[i] = samples[sent + i];
        if (start_chunk(phys, n) != 0) {
            outb(DMA_MASK, 0x05);
            pmm_free_frame(phys);
            return -1;
        }
        unsigned block_ms = (unsigned)(((uint64_t)n * 1000ULL) / rate);
        wait_ms(block_ms + 25);
        sent += n;
    }
    outb(DMA_MASK, 0x05);
    dsp_write(0xD3);
    pmm_free_frame(phys);
    serial_write("audio: pcm ");
    serial_write_dec(len);
    serial_write(" samples @ ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 DMA\n");
    klog("audio: pcm %u samples @ %u Hz done (SB16 8-bit mono)", len, rate);
    return (int)len;
}

int audio_play_pcm16(const int16_t *samples, unsigned len, unsigned rate)
{
    if (!present || samples == 0 || len == 0)
        return -1;
    if (rate < 4000) rate = 4000;
    if (rate > 44100) rate = 44100;
    if (async_phys != 0) {
        outb(DMA_MASK, 0x05);
        pmm_free_frame(async_phys);
        async_phys = 0;
    }
    /* 16-bit DMA needs a frame in the low 16 MiB, word-aligned */
    uint64_t phys = pmm_alloc_frame_below(0x1000000ULL);
    if (phys == 0) return -1;
    if (phys & 1) { phys += 2; }  /* align (waste 2 bytes, fine) */
    int16_t *buf = (int16_t *)pmm_phys_to_virt(phys);
    /* Set 16-bit sample rate */
    if (dsp_write(0xD1) != 0) { pmm_free_frame(phys); return -1; }
    if (dsp_write(0x42) != 0 ||         /* set 16-bit output sample rate */
        dsp_write((uint8_t)(rate >> 8)) != 0 ||
        dsp_write((uint8_t)(rate & 0xFF)) != 0) {
        pmm_free_frame(phys);
        return -1;
    }
    unsigned sent = 0;
    while (sent < len) {
        unsigned n = len - sent;
        if (n > CHUNK_BYTES / 2) n = CHUNK_BYTES / 2;
        for (unsigned i = 0; i < n; i++)
            buf[i] = samples[sent + i];
        if (start_chunk16(phys, n) != 0) {
            outb(DMA_MASK16, 0x05);
            pmm_free_frame(phys);
            return -1;
        }
        unsigned block_ms = (unsigned)(((uint64_t)n * 1000ULL) / rate);
        wait_ms(block_ms + 25);
        sent += n;
    }
    outb(DMA_MASK16, 0x05);
    dsp_write(0xD3);                    /* speaker off */
    pmm_free_frame(phys);
    serial_write("audio: pcm16 ");
    serial_write_dec(len);
    serial_write(" samples @ ");
    serial_write_dec(rate);
    serial_write(" Hz through SB16 16-bit DMA\n");
    klog("audio: pcm16 %u samples @ %u Hz done (SB16 16-bit stereo)", len, rate);
    return (int)len;
}

/* Async (non-blocking) PCM16 playback.
 * Starts the first 4 KiB chunk via SB16 16-bit DMA and returns immediately.
 * Caller must call audio_pcm16_poll() periodically to advance chunks. */
int audio_play_pcm16_async(const int16_t *samples, unsigned len, unsigned rate)
{
    if (!present || samples == 0 || len == 0)
        return -1;
    if (rate < 4000) rate = 4000;
    if (rate > 44100) rate = 44100;
    /* Stop any previous async playback */
    if (pcm16_async_playing) {
        outb(DMA_MASK16, 0x05);
        if (async_phys != 0) { pmm_free_frame(async_phys); async_phys = 0; }
        pcm16_async_playing = 0;
    }
    if (async_phys != 0) {
        outb(DMA_MASK16, 0x05);
        pmm_free_frame(async_phys);
        async_phys = 0;
    }
    uint64_t phys = pmm_alloc_frame_below(0x1000000ULL);
    if (phys == 0) return -1;
    if (phys & 1) { phys += 2; }
    pcm16_async_samples = samples;
    pcm16_async_len = len;
    pcm16_async_rate = rate;
    pcm16_async_pos = 0;
    async_phys = phys;

    /* Set 16-bit sample rate */
    if (dsp_write(0xD1) != 0) { pmm_free_frame(phys); async_phys = 0; return -1; }
    if (dsp_write(0x42) != 0 ||
        dsp_write((uint8_t)(rate >> 8)) != 0 ||
        dsp_write((uint8_t)(rate & 0xFF)) != 0) {
        pmm_free_frame(phys); async_phys = 0; return -1;
    }

    /* Start first chunk */
    int16_t *buf = (int16_t *)pmm_phys_to_virt(phys);
    unsigned n = len;
    if (n > CHUNK_BYTES / 2) n = CHUNK_BYTES / 2;
    for (unsigned i = 0; i < n; i++)
        buf[i] = samples[i];
    if (start_chunk16(phys, n) != 0) {
        outb(DMA_MASK16, 0x05);
        pmm_free_frame(phys); async_phys = 0; return -1;
    }
    pcm16_async_pos = n;
    pcm16_async_chunk_start_tick = (unsigned)timer_ticks();
    pcm16_async_playing = 1;
    klog("audio: pcm16 async %u samples @ %u Hz started", len, rate);
    return 0;
}

/* Poll async PCM16 playback. Returns 1 if still playing, 0 if done. */
int audio_pcm16_poll(void)
{
    if (!pcm16_async_playing) return 0;
    /* Check if current chunk duration has elapsed */
    unsigned chunk_samples = pcm16_async_pos > 0 ? (pcm16_async_pos > (CHUNK_BYTES / 2) ? (CHUNK_BYTES / 2) : pcm16_async_pos) : 0;
    /* simpler: compute chunk size from pos delta */
    /* chunk samples = min(CHUNK_BYTES/2, remaining at start) -- recompute */
    unsigned elapsed_ticks = (unsigned)timer_ticks() - pcm16_async_chunk_start_tick;
    unsigned chunk_ms = (chunk_samples * 1000U) / pcm16_async_rate;
    unsigned chunk_ticks = (chunk_ms * 100U) / 1000U;
    if (chunk_ticks < 1) chunk_ticks = 1;
    if (elapsed_ticks < chunk_ticks) return 1; /* still playing */

    /* Current chunk done. Start next chunk or finish. */
    if (pcm16_async_pos >= pcm16_async_len) {
        /* All done */
        outb(DMA_MASK16, 0x05);
        dsp_write(0xD3);
        if (async_phys != 0) { pmm_free_frame(async_phys); async_phys = 0; }
        pcm16_async_playing = 0;
        klog("audio: pcm16 async done");
        return 0;
    }
    /* Start next chunk */
    int16_t *buf = (int16_t *)pmm_phys_to_virt(async_phys);
    unsigned n = pcm16_async_len - pcm16_async_pos;
    if (n > CHUNK_BYTES / 2) n = CHUNK_BYTES / 2;
    for (unsigned i = 0; i < n; i++)
        buf[i] = pcm16_async_samples[pcm16_async_pos + i];
    if (start_chunk16(async_phys, n) != 0) {
        outb(DMA_MASK16, 0x05);
        if (async_phys != 0) { pmm_free_frame(async_phys); async_phys = 0; }
        pcm16_async_playing = 0;
        return 0;
    }
    pcm16_async_pos += n;
    pcm16_async_chunk_start_tick = (unsigned)timer_ticks();
    return 1;
}
