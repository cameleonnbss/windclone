/* WindClone - the 8x8 chrome font, declared.
 *
 * wc_font8[code point][row], Latin-1 indexed, row 0 at the top, bit 0 the
 * leftmost pixel (the opposite order from the 5x7 font in gfx.c). Entries the
 * table does not cover are all-zero rows, which draw as a blank cell - the same
 * honest fallback gfx_text() gives an unknown character. See font8.c for the
 * origin and the public-domain dedication, and for why the accent set exists.
 *
 * SPDX-License-Identifier: MIT (the font data itself is public domain)
 */
#ifndef WINDCLONE_FONT8_H
#define WINDCLONE_FONT8_H

#include <stdint.h>

extern const uint8_t wc_font8[256][8];

#endif
