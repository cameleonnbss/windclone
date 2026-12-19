/* WindClone — minimal AAC-LC decoder (freestanding C).
 *
 * Decodes AAC-LC audio from ADTS or raw frames into 16-bit PCM.
 * Supports mono and stereo, 22050/44100 Hz.
 * Simplified: no TNS, no PNS, no intensity stereo.
 */

#ifndef AUDIO_AAC_H
#define AUDIO_AAC_H

#include <stddef.h>

/* Decoder state */
typedef struct {
    int sample_rate;
    int channels;
    int frame_size; /* 1024 for LC */
} aac_decoder_t;

/* Initialize decoder. Returns 0 on success. */
int aac_init(aac_decoder_t *dec, int sample_rate, int channels);

/* Decode one AAC frame (ADTS or raw) into PCM.
 * in: input data, in_len: input size
 * out: output PCM buffer (16-bit signed), out_cap: capacity in samples
 * Returns number of samples decoded, or -1 on error. */
int aac_decode_frame(aac_decoder_t *dec,
                     const unsigned char *in, int in_len,
                     short *out, int out_cap);

/* Free decoder resources. */
void aac_free(aac_decoder_t *dec);

#endif /* AUDIO_AAC_H */
