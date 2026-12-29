//
// WindClone port: real sound output for the vendored doomgeneric engine.
//
// The engine's DMX sfx lumps (format 3: 8-bit unsigned mono PCM, 11025 Hz)
// are mixed in software here and streamed to the kernel's Sound Blaster 16
// mixer (audio_play_pcm16_append, an 8-bit mono continuous queue fed by
// audio_pump() from the idle loop).  Up to 8 voices are mixed at once with
// distance/volume scaling from s_sound.c; panning is ignored (mono output).
//
// Music (MUS/OPL) is not rendered: DG_music_module below is a silent stub so
// S_ChangeMusic keeps working without a music device.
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

/* ---- music: silent stub (the MUS/OPL player is not ported) -------------- */

static snddevice_t wc_music_devices[] = { SNDDEVICE_SB };

static boolean WC_MusicInit(void) { return false; }
static void WC_MusicShutdown(void) { }
static void WC_SetMusicVolume(int volume) { (void)volume; }
static void WC_PauseMusic(void) { }
static void WC_ResumeMusic(void) { }
static void *WC_RegisterSong(void *data, int len) { (void)data; (void)len; return NULL; }
static void WC_UnRegisterSong(void *handle) { (void)handle; }
static void WC_PlaySong(void *handle, boolean looping) { (void)handle; (void)looping; }
static void WC_StopSong(void) { }
static boolean WC_MusicIsPlaying(void) { return false; }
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
