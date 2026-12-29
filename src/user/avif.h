/* AVIF still-image decode, implemented in src/browser/avif/avif_decode.c.
 * Returns 0 and fills RGB24 pixels in out (maxw x maxh fit) plus dimensions. */
#ifndef WINDCLONE_AVIF_H
#define WINDCLONE_AVIF_H
int wc_avif_decode(const unsigned char *file, int flen, unsigned char *out,
                   int outcap, int maxw, int maxh, int *ow, int *oh);
#endif
