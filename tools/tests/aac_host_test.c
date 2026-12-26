#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "/workspace/chats/b8659330e391d0c5ee8d2f37/src/user/audio_aac.h"

/* audio_aac.c includes helix_aac_all.c */
#include "/workspace/chats/b8659330e391d0c5ee8d2f37/src/user/audio_aac.c"

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("Usage: %s <aac_file>\n", argv[0]);
        return 1;
    }

    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror("fopen"); return 1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = malloc(sz);
    fread(data, 1, sz, f);
    fclose(f);

    aac_decoder_t dec;
    aac_init(&dec, 44100, 1);

    short pcm[8192];
    long total_samples = 0;
    long rms_sum = 0;
    int n_frames = 0;
    int pos = 0;

    while (pos < sz) {
        while (pos < sz - 1 && !(data[pos] == 0xFF && (data[pos+1] & 0xF0) == 0xF0)) pos++;
        if (pos >= sz - 1) break;

        int frame_size = ((data[pos+3] & 0x03) << 11) | (data[pos+4] << 3) | ((data[pos+5] & 0xE0) >> 5);
        if (frame_size < 7 || pos + frame_size > sz) { pos++; continue; }

        int n = aac_decode_frame(&dec, data + pos, frame_size, pcm, 8192);
        if (n > 0) {
            n_frames++;
            total_samples += n;
            for (int i = 0; i < n; i++) {
                long v = pcm[i];
                rms_sum += v * v;
            }
        }
        pos += frame_size;
    }

    printf("Frames decoded: %d\n", n_frames);
    printf("Total samples: %ld\n", total_samples);
    printf("Duration: %.3f s\n", (double)total_samples / 44100.0);
    if (total_samples > 0) {
        double rms = sqrt((double)rms_sum / total_samples);
        printf("RMS: %.1f\n", rms);
    }

    aac_free(&dec);
    free(data);
    return 0;
}