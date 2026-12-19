/* WindClone — simple Sound Blaster 16 PCM playback driver.
 *
 * The SB16 is a port-I/O card with an 8-bit ISA DMA channel, so it works in
 * QEMU with no PCI BAR and no interrupt handler: the driver resets the DSP,
 * opens the mixer, feeds unsigned 8-bit mono samples through 8237 channel 1
 * (one low 4 KiB frame per chunk) and polls the PIT tick count between chunks.
 * The low frame comes from pmm_alloc_frame_below(), because the 8237 page
 * register can only address the first 16 MiB.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_AUDIO_H
#define WINDCLONE_AUDIO_H

/* Probe the DSP at 0x220 and open the mixer. Safe to call once at boot when no
 * card exists: it logs that sound stays disabled and returns -1. */
int audio_init(void);

int audio_present(void);

/* Play a square-wave beep for `ms` milliseconds. Returns 0 when the samples
 * were handed to the card, -1 when no SB16 is present or DMA setup failed. */
int audio_beep(unsigned hz, unsigned ms);

/* Start a short tone on the SB16 DMA channel without waiting for it to
 * finish. Safe from a syscall context where timer interrupts cannot be polled;
 * at most one 4 KiB frame is held until the next call. */
int audio_tone(unsigned hz, unsigned ms);

/* Set mixer master + voice volume (0..100). */
void audio_set_volume(int pct);

/* Play unsigned 8-bit mono PCM (0x80 = silence) at `rate` Hz through the SB16
 * DMA channel, synchronously. Returns the number of samples handed to the
 * card, or -1 when no SB16 is present or DMA setup failed. */
int audio_play_pcm(const uint8_t *samples, unsigned len, unsigned rate);

/* Play signed 16-bit mono PCM at `rate` Hz through SB16 channel 5 (16-bit
 * DMA), synchronously. Returns samples played or -1. */
int audio_play_pcm16(const int16_t *samples, unsigned len, unsigned rate);

/* Play signed 16-bit mono PCM at `rate` Hz through SB16 channel 5 (16-bit
 * DMA), synchronously. Returns samples played or -1. */
int audio_play_pcm16(const int16_t *samples, unsigned len, unsigned rate);

/* Play signed 16-bit mono PCM at `rate` Hz through SB16 channel 5 (16-bit
 * DMA), synchronously. Returns samples played or -1. */
int audio_play_pcm16(const int16_t *samples, unsigned len, unsigned rate);

#endif
