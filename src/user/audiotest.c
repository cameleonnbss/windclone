/* WindClone — /bin/audiotest: exercise the program-facing SB16 ABI.
 *
 * Builds a small 8-bit mono WAV in memory, queues it with SYS_AUDIO_PLAY_WAV,
 * lets the idle-loop pump play it while this task yields, then checks raw PCM
 * queue/stop, 16-bit PCM queue, bad-pointer refusal and the asynchronous beep
 * call. The host checks the QEMU WAV capture for real non-silent PCM.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcstr.h"

#define RATE 11025u
#define WAV_DATA 8820u

static unsigned char wav[44 + WAV_DATA + 64];
static unsigned char rawpcm[6000];
static short pcm16[2048];

static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static void putbytes(unsigned char *p, const char *s, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        p[i] = (unsigned char)s[i];
}

static unsigned line_str(char *line, unsigned n, const char *s)
{
    while (*s && n + 1 < 110)
        line[n++] = *s++;
    return n;
}

static unsigned line_dec(char *line, unsigned n, unsigned long v)
{
    char d[24];
    unsigned k = 0;
    if (v == 0)
        d[k++] = '0';
    while (v > 0 && k < sizeof d) {
        d[k++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (k > 0 && n + 1 < 110)
        line[n++] = d[--k];
    return n;
}

static unsigned line_signed(char *line, unsigned n, long v)
{
    unsigned long mag;
    if (v < 0) {
        if (n + 1 < 110) line[n++] = '-';
        mag = 0UL - (unsigned long)v;
    } else {
        mag = (unsigned long)v;
    }
    return line_dec(line, n, mag);
}

static void emit(const char *tag, long value)
{
    char line[120];
    unsigned n = line_str(line, 0, "audiotest: ");
    n = line_str(line, n, tag);
    n = line_str(line, n, " -> ");
    n = line_signed(line, n, value);
    line[n++] = '\n';
    wc_write(STDOUT_FILENO, line, n);
}

void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    struct wc_audio_info ai;
    long r = wc_audio_info(&ai);
    {
        char line[120];
        unsigned n = line_str(line, 0, "audiotest: info ret ");
        n = line_signed(line, n, r);
        n = line_str(line, n, " present ");
        n = line_dec(line, n, (unsigned long)(ai.present > 0 ? ai.present : 0));
        n = line_str(line, n, " volume ");
        n = line_dec(line, n, (unsigned long)(ai.volume > 0 ? ai.volume : 0));
        line[n++] = '\n';
        wc_write(STDOUT_FILENO, line, n);
    }

    /* RIFF/WAVE PCM header: 8-bit mono at 11025 Hz. */
    putbytes(wav + 0, "RIFF", 4);
    put32(wav + 4, 36 + WAV_DATA);
    putbytes(wav + 8, "WAVEfmt ", 8);
    put32(wav + 16, 16);
    put16(wav + 20, 1);          /* PCM */
    put16(wav + 22, 1);          /* mono */
    put32(wav + 24, RATE);
    put32(wav + 28, RATE);       /* byte rate */
    put16(wav + 32, 1);          /* block align */
    put16(wav + 34, 8);          /* bits */
    putbytes(wav + 36, "data", 4);
    put32(wav + 40, WAV_DATA);
    unsigned period = RATE / 440u;
    for (unsigned i = 0; i < WAV_DATA; i++)
        wav[44 + i] = ((i % period) < period / 2) ? 0xD8 : 0x28;

    r = wc_audio_play_wav(wav, 44 + WAV_DATA);
    emit("wav queued bytes", (long)(44 + WAV_DATA));
    emit("wav play result", r);

    int saw_playing = 0;
    unsigned long t0 = wc_ticks();
    while (wc_ticks() - t0 < 300) {
        if (wc_audio_info(&ai) == 0) {
            if (ai.playing)
                saw_playing = 1;
            else if (saw_playing)
                break;
        }
        wc_sched_yield();
    }
    emit("playing seen", saw_playing);
    emit("finished", saw_playing ? 0 : -1);

    for (unsigned i = 0; i < sizeof rawpcm; i++)
        rawpcm[i] = ((i % 20) < 10) ? 0xC0 : 0x40;
    r = wc_audio_play(rawpcm, sizeof rawpcm, 11025);
    emit("raw queued", r);
    t0 = wc_ticks();
    while (wc_ticks() - t0 < 2)
        wc_sched_yield();
    r = wc_audio_stop();
    emit("raw stop", r);

    /* Signed 16-bit mono path used by vidplay (SYS_AUDIO_PCM16): the kernel
     * converts to 8-bit mono and returns the accepted sample count. */
    for (int i = 0; i < 2048; i++)
        pcm16[i] = (short)(16000 * ((i / 18) % 2 ? 1 : -1));
    r = wc_audio_pcm16(pcm16, 2048, 22050);
    emit("pcm16 result", r);

    r = wc_audio_play((const void *)0, 100, 11025);
    emit("bad pcm ptr", r);
    r = wc_audio_play_wav((const void *)0xffffffff80000000ULL, 64);
    emit("bad wav ptr", r);
    r = wc_audio_info((struct wc_audio_info *)0xffffffff80000000ULL);
    emit("bad info ptr", r);

    r = wc_audio_beep(660, 40);
    emit("beep result", r);

    wc_puts("audiotest: done\n");
    wc_exit(0);
}
