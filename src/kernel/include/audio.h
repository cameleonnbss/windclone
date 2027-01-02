/* WindClone — Sound Blaster 16 PCM driver and small audio mixer.
 *
 * The card is driven through 8237 channel 1 in the low 16 MiB. Short square
 * beeps stay synchronous for the shell and UI; PCM/WAV playback is queued into
 * a kernel buffer and advanced by audio_pump() from the idle loop, so a video
 * player can show frames while the track plays. The mixer follows the volume
 * slider in Settings.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_AUDIO_H
#define WINDCLONE_AUDIO_H

#include <stdint.h>

#define AUDIO_PCM_MAX    (1024u * 1024u)
#define AUDIO_WAV_MAX    (64u * 1024u)
#define AUDIO_RATE_MIN   4000u
#define AUDIO_RATE_MAX   22050u

/* Probe the DSP at 0x220 and open the mixer. Safe to call once at boot when no
 * card exists: it logs that sound stays disabled and returns -1. */
int audio_init(void);

int audio_present(void);

/* Play a square-wave beep synchronously for `ms` milliseconds. Returns 0 when
 * the samples reached the card, -1 when no SB16 is present or DMA setup failed. */
int audio_beep(unsigned hz, unsigned ms);

/* Queue a short asynchronous square-wave tone (legacy SYS_AUDIO_TONE). Logs
 * the upstream-compatible "audio: tone ..." line and returns 0 or -1. */
int audio_tone(unsigned hz, unsigned ms);

/* Legacy program-facing entry points (SYS_AUDIO_PCM / SYS_AUDIO_PCM16). They
 * copy into the asynchronous queue and return the number of samples accepted,
 * or -1 when absent/invalid. Never busy-wait inside a syscall. */
int audio_play_pcm(const uint8_t *samples, unsigned len, unsigned rate);

/* Capture unsigned 8-bit mono PCM from the SB16 ADC through 8237 channel 1. */
int audio_record_pcm(uint8_t *out, unsigned max, unsigned rate, unsigned ms);
int audio_play_pcm16(const int16_t *samples, unsigned len, unsigned rate);

/* Start async (non-blocking) 16-bit PCM playback. Returns 0 on success. */
int audio_play_pcm16_async(const int16_t *samples, unsigned len, unsigned rate);

/* Poll async playback. Returns 1 if still playing, 0 if done. */
int audio_pcm16_poll(void);
int audio_pcm16_pos(void);

/* Continuous streaming queue: append more PCM16 samples while the previous
 * block is still playing. Position is monotonic in decoded output samples. */
int audio_play_pcm16_append(const int16_t *samples, unsigned len, unsigned rate);

/* Queue 8-bit unsigned mono PCM at `rate` for asynchronous playback through
 * audio_pump(). Stops any previous track first. Returns 0 or -1. */
int audio_queue_pcm(const uint8_t *src, uint32_t len, uint32_t rate);

/* Overlay a short 8-bit unsigned mono sound on the track that is playing.
 * With nothing playing this starts a normal track; otherwise the remaining
 * samples and the new sound are mixed into one DMA stream (winmm PlaySoundA
 * for game sounds). Returns 0 or -1. */
int audio_mix_pcm(const uint8_t *src, uint32_t len, uint32_t rate);

/* Convert signed 16-bit mono to unsigned 8-bit and queue it asynchronously. */
int audio_queue_pcm16(const int16_t *src, uint32_t len, uint32_t rate);

/* Queue a short asynchronous square-wave beep (SYS_AUDIO_BEEP and UI sounds).
 * Never busy-waits, so it is safe from a syscall handler where IF is clear. */
int audio_queue_beep(unsigned hz, unsigned ms);

/* Parse a RIFF/WAVE PCM buffer (8/16-bit, mono/stereo) and queue it as 8-bit
 * mono at its own sample rate (4000..22050 Hz). Returns 0 on success, -1 when
 * the format is unsupported or the buffer is malformed. */
int audio_queue_wav(const uint8_t *wav, uint32_t len);

/* Advance the asynchronous player. Call from the idle loop. */
void audio_pump(void);

/* Stop asynchronous playback. Returns 0. */
int audio_stop(void);

/* Queue the boot chime (three rising notes). Returns 0 or -1 when absent. */
int audio_startup_chime(void);

/* Master/voice mixer volume 0..100; 0 mutes, 100 is the loudest setting. */
void audio_set_volume(int percent);
int  audio_volume(void);

/* Snapshot for SYS_AUDIO_INFO. Any pointer may be NULL. */
void audio_get_info(int *present, int *playing, int *rate, int *volume,
                    uint64_t *total, uint64_t *pos);

/* Optional UI sounds: short non-blocking beeps gated by the volume and an
 * enable switch. Skipped while a PCM track is playing. */
void audio_ui_beep(unsigned hz, unsigned ms);
void audio_set_ui_enabled(int on);
int  audio_ui_enabled(void);

/* Per-application volume (0..100), persisted by Settings. Unknown names
 * default to 100; setting a name creates its mixer channel entry. */
int  audio_app_volume_get(const char *app);
void audio_app_volume_set(const char *app, int percent);

/* Application active pour les prochains sons : chaque flux (WAV, PCM, 
 * beep, flux continu) est attenue par le volume de cette application ;
 * un volume 0 coupe (muet) ses sons sans toucher aux autres applications. */
void audio_set_app(const char *app);
const char *audio_active_app(void);

/* Startup and notification sounds can be disabled separately from the
 * global mute switch. audio_notify_sound() plays a short notification tone
 * only when both the global mute is off and this option is enabled. */
void audio_set_startup_enabled(int on);
int  audio_startup_enabled(void);
void audio_set_notify_enabled(int on);
int  audio_notify_enabled(void);
void audio_notify_sound(void);

#endif