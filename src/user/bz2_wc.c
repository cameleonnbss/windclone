/* WindClone — adaptateur freestanding pour libbzip2 1.0.8.
 *
 * vendor/bzip2/ contient le coeur inchange de libbzip2 (bzlib.h,
 * bzlib_private.h, bzlib.c, compress.c, decompress.c, blocksort.c,
 * huffman.c, randtable.c, crctable.c) sous licence BSD-style de Julian
 * Seward (voir vendor/bzip2/LICENSE).  BZ_NO_STDIO retire les fonctions de
 * fichier et les messages fprintf ; l'allocation passe par une arene
 * statique de 7 Mio, assez pour un bloc bzip2 de 900 000 octets a la
 * decompression (tt + ll16 + ll4) et pour un bloc de 100 000 octets a la
 * compression.  memcpy/memset/memcmp viennent de miniz_wc.o dans le
 * binaire freestanding et de la libc dans le binaire hote.
 *
 * SPDX-License-Identifier: MIT (adaptateur) / BSD-style (libbzip2)
 */
#include <stddef.h>
#include <stdint.h>

#define BZ_NO_STDIO 1

/* Arene statique : 7 Mio, assez pour la decompression d'un bloc bzip2 -9
 * (environ 6 Mio) et pour la compression en blocs de 100 Kio. */
#define WC_BZ_ARENA_SIZE (7UL * 1024UL * 1024UL)
static unsigned char wc_bz_arena[WC_BZ_ARENA_SIZE] __attribute__((aligned(16)));
static unsigned long wc_bz_used;

static void *wc_bz_alloc(void *opaque, int items, int size)
{
    (void)opaque;
    if (items < 0 || size < 0)
        return NULL;
    unsigned long bytes = (unsigned long)items * (unsigned long)size;
    unsigned long off = (wc_bz_used + 31UL) & ~31UL;
    if (bytes > WC_BZ_ARENA_SIZE - off)
        return NULL;
    *(unsigned long *)(wc_bz_arena + off) = bytes;
    wc_bz_used = off + 32UL + bytes;
    return wc_bz_arena + off + 32UL;
}

static void wc_bz_free(void *opaque, void *p)
{
    (void)opaque;
    (void)p;
}

/* libbzip2 appelle malloc/free dans default_bzalloc/default_bzfree (jamais
 * utilises ici puisque nos flux fournissent bzalloc/bzfree), mais les
 * symboles doivent exister : on les redirige vers l'arene.  Les macros sont
 * posees apres <stdlib.h> (deja inclus par stddef/stdint ? non : on inclut
 * stdlib avant) pour ne pas reecrire ses declarations. */
#include <stdlib.h>
static void *wc_bz_libc_malloc(size_t n)
{
    return wc_bz_alloc(NULL, 1, (int)n);
}
static void wc_bz_libc_free(void *p)
{
    wc_bz_free(NULL, p);
}
#define malloc(n) wc_bz_libc_malloc(n)
#define free(p) wc_bz_libc_free(p)

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#include "../../vendor/bzip2/bzlib.c"
#include "../../vendor/bzip2/compress.c"
#include "../../vendor/bzip2/decompress.c"
#include "../../vendor/bzip2/blocksort.c"
#include "../../vendor/bzip2/huffman.c"
#include "../../vendor/bzip2/randtable.c"
#include "../../vendor/bzip2/crctable.c"
#pragma GCC diagnostic pop

#include "bz2_wc.h"

/* bg.bzlib_private.h avec BZ_NO_STDIO declare bz_internal_error ; aucun
 * AssertH ne doit echouer sur une entree valide, mais le symbole doit
 * exister pour l'edition de liens. */
void bz_internal_error(int errcode)
{
    (void)errcode;
}

int wc_bz2_compress(const unsigned char *in, unsigned long len,
                    unsigned char *out, unsigned long cap,
                    unsigned long *outlen)
{
    if (cap == 0)
        return -1;
    wc_bz_used = 0;
    bz_stream s;
    s.bzalloc = wc_bz_alloc;
    s.bzfree = wc_bz_free;
    s.opaque = NULL;
    s.next_in = (char *)in;
    s.avail_in = (unsigned int)len;
    s.total_in_lo32 = 0;
    s.total_in_hi32 = 0;
    s.next_out = (char *)out;
    s.avail_out = (unsigned int)cap;
    s.total_out_lo32 = 0;
    s.total_out_hi32 = 0;
    /* blockSize100k = 1 (100 000 octets) : un flux bzip2 standard. */
    int r = BZ2_bzCompressInit(&s, 1, 0, 0);
    if (r != BZ_OK)
        return -1;
    do {
        r = BZ2_bzCompress(&s, BZ_FINISH);
    } while (r == BZ_FINISH_OK);
    if (r != BZ_STREAM_END) {
        BZ2_bzCompressEnd(&s);
        return -1;
    }
    *outlen = (unsigned long)s.total_out_lo32;
    BZ2_bzCompressEnd(&s);
    return 0;
}

int wc_bz2_decompress(const unsigned char *in, unsigned long len,
                      unsigned char *out, unsigned long cap,
                      unsigned long *outlen)
{
    if (len < 4 || cap == 0)
        return -1;
    wc_bz_used = 0;
    bz_stream s;
    s.bzalloc = wc_bz_alloc;
    s.bzfree = wc_bz_free;
    s.opaque = NULL;
    s.next_in = (char *)in;
    s.avail_in = (unsigned int)len;
    s.total_in_lo32 = 0;
    s.total_in_hi32 = 0;
    s.next_out = (char *)out;
    s.avail_out = (unsigned int)cap;
    s.total_out_lo32 = 0;
    s.total_out_hi32 = 0;
    int r = BZ2_bzDecompressInit(&s, 0, 0);
    if (r != BZ_OK)
        return -1;
    r = BZ2_bzDecompress(&s);
    unsigned long produced = (unsigned long)s.total_out_lo32;
    BZ2_bzDecompressEnd(&s);
    if (r != BZ_STREAM_END)
        return -1;
    *outlen = produced;
    return 0;
}
