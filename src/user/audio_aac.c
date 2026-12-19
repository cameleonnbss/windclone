/* WindClone — AAC decoder wrapper using Helix AAC (freestanding).
 * Helix AAC decoder by RealNetworks (RPSL license).
 * Ported from ESP8266Audio (earlephilhower).
 * Credit: RealNetworks, Inc. (RPSL-1.0), earlephilhower/ESP8266Audio (GPLv3 wrapper).
 */

#include "audio_aac.h"
#include "helix_aac_all.c"

/* Static buffer for decoder state */
static unsigned char aac_buf[64 * 1024];
static HAACDecoder hAac = 0;
static int aac_initialized = 0;

int aac_init(aac_decoder_t *dec, int sample_rate, int channels) {
    if (!dec) return -1;
    dec->sample_rate = sample_rate;
    dec->channels = channels;
    dec->frame_size = 1024;

    if (!aac_initialized) {
        int sz = sizeof(aac_buf);
        void *ptr = aac_buf;
        hAac = AACInitDecoderPre(ptr, sz);
        if (!hAac) return -1;
        aac_initialized = 1;
    }
    return 0;
}

int aac_decode_frame(aac_decoder_t *dec,
                     const unsigned char *in, int in_len,
                     short *out, int out_cap) {
    if (!dec || !in || !out || !hAac) return -1;

    unsigned char *buf = (unsigned char *)in;
    int bytesLeft = in_len;
    int n = AACDecode(hAac, &buf, &bytesLeft, out);

    /* AACDecode returns 0 on success, negative on error */
    if (n < 0) return -1;

    AACFrameInfo info;
    AACGetLastFrameInfo(hAac, &info);

    int samples = info.outputSamps;
    if (samples > out_cap) samples = out_cap;
    return samples;
}

void aac_free(aac_decoder_t *dec) {
    (void)dec;
    /* Helix decoder doesn't need explicit free when using Pre */
}
