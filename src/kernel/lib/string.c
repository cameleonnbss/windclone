/* WindClone — freestanding string helpers still in C.
 *
 * The hot byte-copy primitives (memcpy, memmove, memset, memcmp, strlen) now
 * live in src/kernel/string_asm.asm: they move 32 bytes per iteration and
 * scan aligned words, with no SSE so they are safe before CR4.SSE is enabled.
 * strcmp/strncmp stay here; they are not on the copy hot path.
 *
 * SPDX-License-Identifier: MIT
 */
#include "string.h"

int strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    while (n > 0) {
        if (*a != *b)
            return (int)(uint8_t)*a - (int)(uint8_t)*b;
        if (*a == '\0')
            return 0;
        a++;
        b++;
        n--;
    }
    return 0;
}
