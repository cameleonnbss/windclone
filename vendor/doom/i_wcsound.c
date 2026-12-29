//
// WindClone port: real sound output for the vendored doomgeneric engine.
//
// The engine's DMX sfx lumps (format 3: 8-bit unsigned mono PCM, 11025 Hz)
// are mixed in software here and streamed to the kernel's Sound Blaster 16
// mixer (audio_play_pcm16_append, an 8-bit mono continuous queue fed by
// audio_pump() from the idle loop).  Up to 8 voices are mixed at once with
// distance/volume scaling from s_sound.c; panning is ignored (mono output).
//
// Music: DG_music_module below plays the Freedoom MUS lumps (Doom's compact
// MIDI-like format) with a small software synth (one oscillator per MUS
// channel, 140 Hz event clock, no OPL hardware, no percussion channel) mixed
// into the same 11025 Hz stream.
//
// This file is built like the rest of vendor/doom (DOOM_CFLAGS) and only
// talks to the kernel through the few externs declared here.
//

#include <stdio.h>
#include <string.h>

#include "doomtype.h"
#include "i_sound.h"
#include "sounds.h"
#include "w_wad.h"
#include "z_zone.h"
#include "doomgeneric.h"

extern int audio_present(void);
extern int audio_play_pcm16_append(const short *samples, unsigned len, unsigned rate);
extern int audio_stop(void);
extern void serial_write(const char *s);
extern void serial_write_dec(uint64_t v);

#define WC_RATE      11025
#define WC_VOICES    8
#define WC_CHUNK     1024
#define WC_MAX_SAMPLES 0x20000
#define WC_PANIC_NOTE 0

typedef struct
{
    const byte *data;      /* 8-bit unsigned PCM samples (DMX lump + 8) */
    int len;               /* samples in the lump                   */
    int pos;               /* 16.16 fixed point read position       */
    int step;              /* 16.16 fixed point advance per output  */
    int vol;               /* 0..127                                */
    int sep;               /* 0..254 (unused: mono output)          */
    int active;
} wc_voice_t;

static wc_voice_t wc_voices[WC_VOICES];
static int wc_ready;
static int wc_streaming;
static uint32_t wc_last_ms;
static uint32_t wc_frac;       /* fractional sample remainder * 1000       */
static char wc_logged_names[32][9];
static int wc_logged_count;
static short wc_out[WC_CHUNK];
static char wc_lumpname[9];

static int wc_is_pistol(const char *name)
{
    return name[0] == 'p' && name[1] == 'i' && name[2] == 's' && name[3] == 't' &&
           name[4] == 'o' && name[5] == 'l' && name[6] == 0;
}

static int WC_Init(boolean use_sfx_prefix)
{
    (void)use_sfx_prefix;
    memset(wc_voices, 0, sizeof(wc_voices));
    memset(wc_logged_names, 0, sizeof(wc_logged_names));
    wc_logged_count = 0;
    wc_streaming = 0;
    wc_last_ms = 0;
    wc_frac = 0;
    wc_ready = 1;
    serial_write("doom: sound init 8 voices 11025 hz dmx");
    if (!audio_present())
        serial_write(" (no sb16)");
    serial_write("\n");
    return true;
}

static void WC_Shutdown(void)
{
    int i;
    for (i = 0; i < WC_VOICES; i++)
        wc_voices[i].active = 0;
    if (wc_streaming && audio_present())
        audio_stop();
    wc_streaming = 0;
    wc_ready = 0;
}

static int WC_GetSfxLumpNum(sfxinfo_t *sfxinfo)
{
    int i;
    wc_lumpname[0] = 'd';
    wc_lumpname[1] = 's';
    for (i = 0; i < 6 && sfxinfo->name[i]; i++)
        wc_lumpname[2 + i] = sfxinfo->name[i];
    wc_lumpname[2 + i] = 0;
    return W_CheckNumForName(wc_lumpname);
}

/* ---- music: MIDI (standard MIDI file) player with a small software synth --
 *
 * The Freedoom music lumps (d_introa, d_e1m1, ...) are standard MIDI files
 * (format 1: a conductor track plus one track per instrument channel, 96
 * ticks per quarter note); Doom's MUS is not used by this WAD.  The player
 * below reads all the track events in time order (note on/off, program
 * change -> waveform, channel volume, tempo) and plays one oscillator per
 * MIDI channel; the percussion channel 10 (index 9) is skipped.  The samples
 * are mixed into the same 11025 Hz mono stream as the effects.  No OPL
 * hardware is involved. */

#define WC_MID_CH       16
#define WC_MID_SKIP     9                   /* MIDI channel 10: percussion */
#define WC_MID_TRACKS   16
#define WC_DEFAULT_TEMPO 500000             /* microseconds per quarter note */
#define WC_DEFAULT_DIV  96

typedef struct
{
    uint32_t phase;      /* 32-bit phase accumulator */
    uint32_t inc;        /* phase increment per output sample */
    int vol;             /* 0..127 (note velocity x channel volume) */
    int cvol;            /* 0..127 channel volume (controller 7), default 100 */
    int env;             /* 0..32767 envelope */
    int release;         /* 1 = note released */
    int wave;            /* 0 square, 1 pulse, 2 triangle, 3 saw */
    int active;
} wc_mid_ch_t;

typedef struct
{
    int start;           /* first event byte of the track chunk */
    int pos;             /* next byte to read */
    int end;             /* end of the track chunk */
    int status;          /* running status byte */
    int done;            /* end of track reached */
    int64_t next;        /* sample clock of the track's next event */
} wc_mid_track_t;

static wc_mid_ch_t wc_mch[WC_MID_CH];
static wc_mid_track_t wc_mtrk[WC_MID_TRACKS];
static int wc_mid_ntrk;
static const byte *wc_mid;        /* current MIDI file (in the WAD lump) */
static int wc_mid_playing;
static int wc_mid_paused;
static int wc_mid_looping;
static int wc_mid_tempo = WC_DEFAULT_TEMPO;
static int wc_mid_div = WC_DEFAULT_DIV;
static int64_t wc_mid_clock;      /* samples since the track started */
static int wc_mid_volume = 64;    /* 0..127 (SetMusicVolume) */
static int wc_mid_events;         /* events played since the song started */
static uint32_t wc_notefreq[128]; /* phase increment per MIDI note */

static void wc_build_notes(void)
{
    static const uint32_t semi[12] = { 65536, 69449, 73563, 77940, 82570, 87481,
                                       92682, 98210, 104047, 110250, 116796, 123760 };
    int n;
    for (n = 0; n < 128; n++) {
        int oct = n / 12, rem = n % 12;
        uint32_t f = (uint32_t)(((uint64_t)17143710ULL * semi[rem]) >> 16);  /* C4, Q16 Hz */
        if (oct >= 5) f <<= (oct - 5); else f >>= (5 - oct);   /* MIDI 60 = C4 */
        wc_notefreq[n] = (uint32_t)(((uint64_t)f << 16) / WC_RATE);
    }
}

static int wc_mid_byte(wc_mid_track_t *t)
{
    if (wc_mid == NULL || t->pos < 0 || t->pos >= t->end)
        return -1;
    return wc_mid[t->pos++];
}

/* Variable length quantity (delta times, meta and sysex lengths). */
static int wc_mid_vlq(wc_mid_track_t *t)
{
    int v = 0, b;
    do { b = wc_mid_byte(t); if (b < 0) break; v = (v << 7) | (b & 0x7f); } while (b & 0x80);
    return v;
}

/* Samples per MIDI delta time (1/division of a quarter note, tempo in us). */
static int64_t wc_mid_delta(int delta)
{
    int64_t s = (int64_t)delta * wc_mid_tempo * WC_RATE /
                ((int64_t)wc_mid_div * 1000000LL);
    if (delta > 0 && s < 1) s = 1;
    return s;
}

static void wc_mid_reset(void)
{
    int i;
    memset(wc_mch, 0, sizeof(wc_mch));
    wc_mid_tempo = WC_DEFAULT_TEMPO;
    wc_mid_clock = 0;
    for (i = 0; i < wc_mid_ntrk; i++) {
        wc_mid_track_t *t = &wc_mtrk[i];
        t->pos = t->start;
        t->status = 0;
        t->done = 0;
        t->next = wc_mid_delta(wc_mid_vlq(t));
    }
}

static void wc_mid_end(void)
{
    if (wc_mid_looping && wc_mid != NULL) {
        wc_mid_reset();
        return;
    }
    wc_mid_playing = 0;
    memset(wc_mch, 0, sizeof(wc_mch));
}

/* Sample clock of the earliest pending event, -1 when every track is done. */
static int64_t wc_mid_next_time(void)
{
    int i;
    int64_t best = -1;
    for (i = 0; i < wc_mid_ntrk; i++) {
        wc_mid_track_t *t = &wc_mtrk[i];
        if (t->done)
            continue;
        if (best < 0 || t->next < best)
            best = t->next;
    }
    return best;
}

/* One MIDI event from the track that is due next. */
static void wc_mid_step(void)
{
    int i, best = -1, b, st, hi;
    wc_mid_track_t *t;
    for (i = 0; i < wc_mid_ntrk; i++) {
        wc_mid_track_t *c = &wc_mtrk[i];
        if (c->done)
            continue;
        if (best < 0 || c->next < wc_mtrk[best].next)
            best = i;
    }
    if (best < 0) { wc_mid_end(); return; }
    t = &wc_mtrk[best];
    if (t->pos >= t->end) { t->done = 1; if (wc_mid_next_time() < 0) wc_mid_end(); return; }
    b = wc_mid_byte(t);
    if (b < 0) { t->done = 1; if (wc_mid_next_time() < 0) wc_mid_end(); return; }
    if (b & 0x80) { st = b; t->status = st; }
    else { st = t->status; t->pos--; }                 /* running status */
    hi = st & 0xf0;
    if (st == 0xff) {                                  /* meta event */
        int type = wc_mid_byte(t);
        int len = wc_mid_vlq(t);
        if (type == 0x2f) {                            /* end of track */
            t->done = 1;
            if (wc_mid_next_time() < 0) wc_mid_end();
            return;
        }
        if (type == 0x51 && len == 3) {                /* set tempo */
            int a = wc_mid_byte(t), c = wc_mid_byte(t), d = wc_mid_byte(t);
            if (a >= 0 && c >= 0 && d >= 0)
                wc_mid_tempo = (a << 16) | (c << 8) | d;
        } else {
            while (len-- > 0) (void)wc_mid_byte(t);
        }
    } else if (st == 0xf0 || st == 0xf7) {             /* sysex */
        int len = wc_mid_vlq(t);
        while (len-- > 0) (void)wc_mid_byte(t);
    } else if (hi == 0x90) {                           /* note on */
        int note = wc_mid_byte(t), vel = wc_mid_byte(t);
        int ch = st & 0x0f;
        if (ch != WC_MID_SKIP && note >= 0 && note < 128 && vel >= 0) {
            wc_mid_ch_t *c = &wc_mch[ch];
            if (vel == 0) {
                c->release = 1;
            } else {
                c->inc = wc_notefreq[note];
                c->vol = vel * c->cvol / 100;
                if (c->vol > 127) c->vol = 127;
                c->env = 32767;
                c->release = 0;
                c->phase = 0;
                c->active = 1;
            }
        }
    } else if (hi == 0x80) {                           /* note off */
        int ch = st & 0x0f;
        (void)wc_mid_byte(t);
        (void)wc_mid_byte(t);
        if (ch != WC_MID_SKIP) wc_mch[ch].release = 1;
    } else if (hi == 0xc0) {                           /* program change */
        int prog = wc_mid_byte(t);
        int ch = st & 0x0f;
        if (prog >= 0 && ch != WC_MID_SKIP)
            wc_mch[ch].wave = (prog >> 1) & 3;         /* instrument -> waveform */
    } else if (hi == 0xb0) {                           /* control change */
        int ctrl = wc_mid_byte(t), val = wc_mid_byte(t);
        int ch = st & 0x0f;
        if (ctrl == 7 && val >= 0 && ch != WC_MID_SKIP)
            wc_mch[ch].cvol = val & 0x7f;
    } else if (hi == 0xe0) {                           /* pitch bend: ignored */
        (void)wc_mid_byte(t); (void)wc_mid_byte(t);
    } else if (hi == 0xd0 || hi == 0xa0) {             /* pressure: ignored */
        (void)wc_mid_byte(t);
        if (hi == 0xa0) (void)wc_mid_byte(t);
    } else {
        t->done = 1;
        if (wc_mid_next_time() < 0) wc_mid_end();
        return;
    }
    wc_mid_events++;
    t->next += wc_mid_delta(wc_mid_vlq(t));
    if (t->pos >= t->end) t->done = 1;
    if (wc_mid_next_time() < 0) wc_mid_end();
}

/* One output sample of the music, -128..127 (0 when silent or paused). */
static int wc_mid_sample(void)
{
    int i, m = 0;
    if (!wc_mid_playing || wc_mid_paused)
        return 0;
    wc_mid_clock++;
    while (wc_mid_playing) {
        int64_t nt = wc_mid_next_time();
        if (nt < 0 || wc_mid_clock < nt)
            break;
        wc_mid_step();
    }
    for (i = 0; i < WC_MID_CH; i++) {
        wc_mid_ch_t *c = &wc_mch[i];
        int w, s;
        if (!c->active)
            continue;
        w = (int)(c->phase >> 24);
        switch (c->wave) {
        case 0: s = (w < 128) ? 90 : -90; break;              /* square */
        case 1: s = (w < 64) ? 110 : -110; break;             /* pulse 25% */
        case 2: s = (w < 128 ? w : 255 - w) - 64; break;      /* triangle */
        default: s = w - 128; break;                          /* saw */
        }
        c->phase += c->inc;
        m += (s * c->vol * c->env) >> 24;
        if (c->release) c->env -= (c->env >> 8) + 8;
        else c->env -= (c->env >> 13) + 1;
        if (c->env <= 0) { c->env = 0; c->active = 0; }
    }
    m = (m * wc_mid_volume) >> 7;
    if (m < -128) m = -128;
    if (m > 127) m = 127;
    return m;
}

/* Mix the due samples and push them to the kernel stream. Called from
 * DG_DrawFrame once per game tick (35 Hz in the engine's own clock). */
void doom_sound_tick(void)
{
    uint32_t now = DG_GetTicksMs();
    uint32_t due;
    int i, n;

    if (!wc_ready || !audio_present())
        return;
    if (!wc_streaming) {
        wc_last_ms = now;
        wc_streaming = 1;
        return;
    }
    due = wc_last_ms == 0 ? 0 : (now - wc_last_ms);
    wc_last_ms = now;
    if (due > 250) due = 250;                    /* do not burst after a stall */
    n = (int)(((uint64_t)due * WC_RATE + wc_frac) / 1000ULL);
    wc_frac = (uint32_t)(((uint64_t)due * WC_RATE + wc_frac) % 1000ULL);
    while (n > 0) {
        int chunk = n > WC_CHUNK ? WC_CHUNK : n;
        int k;
        for (k = 0; k < chunk; k++) {
            int acc = 0;
            for (i = 0; i < WC_VOICES; i++) {
                wc_voice_t *v = &wc_voices[i];
                int si;
                if (!v->active)
                    continue;
                si = v->pos >> 16;
                if (si >= v->len) {
                    v->active = 0;
                    continue;
                }
                acc += ((int)v->data[si] - 128) * v->vol;
                v->pos += v->step;
                if ((v->pos >> 16) >= v->len)
                    v->active = 0;
            }
            acc /= 127;
            acc += wc_mid_sample();
            if (acc < -128) acc = -128;
            if (acc > 127) acc = 127;
            wc_out[k] = (short)(acc << 8);
        }
        audio_play_pcm16_append(wc_out, (unsigned)chunk, WC_RATE);
        n -= chunk;
    }
}

/* Called by doom_close() so the DMA stream stops when the window closes. */
void doom_sound_stop(void)
{
    int i;
    for (i = 0; i < WC_VOICES; i++)
        wc_voices[i].active = 0;
    wc_mid_playing = 0;
    memset(wc_mch, 0, sizeof(wc_mch));
    if (wc_streaming && audio_present())
        audio_stop();
    wc_streaming = 0;
    wc_last_ms = 0;
    wc_frac = 0;
}

static void WC_Update(void)
{
}

static void WC_UpdateSoundParams(int channel, int vol, int sep)
{
    if (channel < 0 || channel >= WC_VOICES)
        return;
    if (vol < 0) vol = 0;
    if (vol > 127) vol = 127;
    wc_voices[channel].vol = vol;
    wc_voices[channel].sep = sep;
}

static int WC_StartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep)
{
    const byte *raw;
    wc_voice_t *v;
    int lump, fmt, rate, len, avail;

    if (!wc_ready || channel < 0 || channel >= WC_VOICES)
        return -1;
    lump = sfxinfo->lumpnum;
    if (lump < 0) {
        lump = WC_GetSfxLumpNum(sfxinfo);
        sfxinfo->lumpnum = lump;
    }
    if (lump < 0)
        return -1;
    avail = W_LumpLength(lump);
    if (avail <= 8)
        return -1;
    raw = (const byte *)W_CacheLumpNum(lump, PU_STATIC);
    if (raw == NULL)
        return -1;
    fmt = raw[0] | (raw[1] << 8);
    if (fmt != 3)                                 /* only 8-bit PCM is decoded */
        return -1;
    rate = raw[2] | (raw[3] << 8);
    len = raw[4] | (raw[5] << 8) | (raw[6] << 16) | (raw[7] << 24);
    if (rate < 4000 || rate > 48000 || len <= 0)
        return -1;
    if (len > WC_MAX_SAMPLES)
        len = WC_MAX_SAMPLES;
    if (len > avail - 8)
        len = avail - 8;

    v = &wc_voices[channel];
    v->data = raw + 8;
    v->len = len;
    v->pos = 0;
    v->step = (int)(((uint64_t)rate << 16) / WC_RATE);
    v->vol = vol;
    v->sep = sep;
    v->active = 1;

    {
        int seen = 0, j;
        for (j = 0; j < wc_logged_count; j++)
            if (strcmp(wc_logged_names[j], sfxinfo->name) == 0)
                seen = 1;
        if (!seen && wc_logged_count < 32) {
            strncpy(wc_logged_names[wc_logged_count], sfxinfo->name, 8);
            wc_logged_names[wc_logged_count][8] = 0;
            wc_logged_count++;
            serial_write("doom: sfx ");
            serial_write(sfxinfo->name);
            serial_write(wc_is_pistol(sfxinfo->name) ? " (shot)\n" : "\n");
        }
    }
    return channel;
}

static void WC_StopSound(int channel)
{
    if (channel >= 0 && channel < WC_VOICES)
        wc_voices[channel].active = 0;
}

static boolean WC_SoundIsPlaying(int channel)
{
    if (channel < 0 || channel >= WC_VOICES)
        return false;
    return wc_voices[channel].active ? true : false;
}

static void WC_CacheSounds(sfxinfo_t *sounds, int num_sounds)
{
    (void)sounds;
    (void)num_sounds;
}

static snddevice_t wc_sound_devices[] = { SNDDEVICE_SB };

sound_module_t DG_sound_module = {
    wc_sound_devices,
    1,
    WC_Init,
    WC_Shutdown,
    WC_GetSfxLumpNum,
    WC_Update,
    WC_UpdateSoundParams,
    WC_StartSound,
    WC_StopSound,
    WC_SoundIsPlaying,
    WC_CacheSounds,
};

/* ---- music module: MIDI songs (Freedoom WAD lumps) ----------------------- */

static snddevice_t wc_music_devices[] = { SNDDEVICE_SB };

static boolean WC_MusicInit(void)
{
    wc_build_notes();
    wc_mid_playing = 0;
    wc_mid_paused = 0;
    wc_mid = NULL;
    wc_mid_ntrk = 0;
    serial_write("doom: music init midi synth 11025 hz");
    if (!audio_present())
        serial_write(" (no sb16)");
    serial_write("\n");
    return true;
}

static void WC_MusicShutdown(void) { wc_mid_playing = 0; wc_mid = NULL; }

static void WC_SetMusicVolume(int volume)
{
    if (volume < 0) volume = 0;
    if (volume > 127) volume = 127;
    wc_mid_volume = volume;
}

static void WC_PauseMusic(void) { wc_mid_paused = 1; }
static void WC_ResumeMusic(void) { wc_mid_paused = 0; }

static void *WC_RegisterSong(void *data, int len)
{
    const byte *d = (const byte *)data;
    int pos;
    if (d == NULL || len < 22 || d[0] != 'M' || d[1] != 'T' || d[2] != 'h' || d[3] != 'd')
        return NULL;
    wc_mid_div = (d[12] << 8) | d[13];   /* big-endian */
    if (wc_mid_div <= 0 || (wc_mid_div & 0x8000)) wc_mid_div = WC_DEFAULT_DIV;
    wc_mid_ntrk = 0;
    pos = 14;
    while (pos + 8 <= len && wc_mid_ntrk < WC_MID_TRACKS) {
        int clen = (d[pos + 4] << 24) | (d[pos + 5] << 16) | (d[pos + 6] << 8) | d[pos + 7];
        if (clen < 0 || pos + 8 + clen > len)
            break;
        if (d[pos] == 'M' && d[pos + 1] == 'T' && d[pos + 2] == 'r' && d[pos + 3] == 'k') {
            wc_mid_track_t *t = &wc_mtrk[wc_mid_ntrk++];
            t->start = pos + 8;
            t->pos = t->start;
            t->end = pos + 8 + clen;
            t->status = 0;
            t->done = 0;
            t->next = 0;
        }
        pos += 8 + clen;
    }
    if (wc_mid_ntrk == 0)
        return NULL;
    wc_mid = d;
    return data;
}

static void WC_UnRegisterSong(void *handle)
{
    (void)handle;
    wc_mid_playing = 0;
    wc_mid = NULL;
}

static void WC_PlaySong(void *handle, boolean looping)
{
    if (handle == NULL || wc_mid == NULL)
        return;
    wc_mid_looping = looping ? 1 : 0;
    wc_mid_paused = 0;
    wc_mid_playing = 1;
    wc_mid_events = 0;
    wc_mid_reset();
    serial_write("doom: music start midi synth\n");
}

static void WC_StopSong(void)
{
    wc_mid_playing = 0;
    memset(wc_mch, 0, sizeof(wc_mch));
}

static boolean WC_MusicIsPlaying(void) { return wc_mid_playing ? true : false; }
static void WC_MusicPoll(void) { }

music_module_t DG_music_module = {
    wc_music_devices,
    1,
    WC_MusicInit,
    WC_MusicShutdown,
    WC_SetMusicVolume,
    WC_PauseMusic,
    WC_ResumeMusic,
    WC_RegisterSong,
    WC_UnRegisterSong,
    WC_PlaySong,
    WC_StopSong,
    WC_MusicIsPlaying,
    WC_MusicPoll,
};
