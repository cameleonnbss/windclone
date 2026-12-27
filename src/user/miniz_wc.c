/* WindClone — adaptateur freestanding pour miniz 3.0.2.
 *
 * miniz est un compresseur/décompresseur DEFLATE/zlib libre (licence MIT,
 * Copyright 2013-2014 RAD Game Tools and Valve Software, Copyright 2010-2014
 * Rich Geldreich and Tenacious Software LLC), vendor/miniz/.  Ce fichier
 * l'inclut tel quel après avoir redirigé malloc/free/realloc vers une arène
 * statique et désactivé stdio/temps/archive, puis fournit les quelques
 * fonctions C (memset/memcpy/memcmp/strlen) dont miniz a besoin.
 *
 * SPDX-License-Identifier: MIT
 */
#define NDEBUG
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ARCHIVE_WRITING_APIS

#define malloc wc_mz_alloc
#define free wc_mz_free
#define realloc wc_mz_realloc

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "../../vendor/miniz/miniz.c"
#pragma GCC diagnostic pop

#undef malloc
#undef free
#undef realloc

#include "miniz_wc.h"

/* ---- arène statique ---------------------------------------------------- */
/* Un seul tdefl_compressor est alloué par tdefl_compress_mem_to_output() ;
 * le décompresseur tinfl vit sur la pile.  L'arène est réinitialisée au
 * début de chaque appel (les programmes WindClone sont mono-thread). */
static unsigned char wc_mz_arena[sizeof(tdefl_compressor) + 4096]
    __attribute__((aligned(16)));
static unsigned long wc_mz_used;

void *wc_mz_alloc(size_t n)
{
    unsigned long off = (wc_mz_used + 31UL) & ~15UL;
    if (n > sizeof(wc_mz_arena) - off - 16UL)
        return 0;
    *(unsigned long *)(wc_mz_arena + off) = (unsigned long)n;
    wc_mz_used = off + 16UL + (unsigned long)n;
    return wc_mz_arena + off + 16UL;
}

void wc_mz_free(void *p)
{
    (void)p;
}

void *wc_mz_realloc(void *p, size_t n)
{
    if (!p)
        return wc_mz_alloc(n);
    unsigned long old = *(unsigned long *)((unsigned char *)p - 16UL);
    void *q = wc_mz_alloc(n);
    if (!q)
        return 0;
    unsigned long k = old < n ? old : n;
    for (unsigned long i = 0; i < k; i++)
        ((unsigned char *)q)[i] = ((const unsigned char *)p)[i];
    return q;
}

/* ---- petites fonctions C attendues par miniz -------------------------- */
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    for (size_t i = 0; i < n; i++)
        p[i] = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++)
        p[i] = q[i];
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;
    for (size_t i = 0; i < n; i++)
        if (p[i] != q[i])
            return (int)p[i] - (int)q[i];
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

/* ---- interface WindClone ---------------------------------------------- */
int wc_miniz_deflate(const unsigned char *in, unsigned long len,
                     unsigned char *out, unsigned long cap,
                     unsigned long *outlen, int level)
{
    if (level < 1 || level > 9)
        level = 6;
    wc_mz_used = 0;
    mz_uint flags = tdefl_create_comp_flags_from_zip_params(level, -15, 0);
    size_t n = tdefl_compress_mem_to_mem(out, (size_t)cap, in, (size_t)len,
                                         (int)flags);
    if (n == 0)
        return -1;
    *outlen = (unsigned long)n;
    return 0;
}

int wc_miniz_inflate(const unsigned char *in, unsigned long len,
                     unsigned char *out, unsigned long cap,
                     unsigned long *outlen, unsigned long *consumed)
{
    static tinfl_decompressor dec;
    tinfl_init(&dec);
    size_t in_n = (size_t)len;
    size_t out_n = (size_t)cap;
    tinfl_status st = tinfl_decompress(&dec, (const mz_uint8 *)in, &in_n,
                                       (mz_uint8 *)out, (mz_uint8 *)out,
                                       &out_n, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (st == TINFL_STATUS_DONE) {
        *outlen = (unsigned long)out_n;
        *consumed = (unsigned long)in_n;
        return 0;
    }
    if (st == TINFL_STATUS_HAS_MORE_OUTPUT)
        return -1;
    return -2;
}
