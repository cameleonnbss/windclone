/* WindClone — configuration freestanding pour xz-embedded (0BSD).
 *
 * Ce fichier est inclus par vendor/xz-embedded/xz_private.h quand __KERNEL__
 * n'est pas defini (chemin "userspace").  Il remplace userspace/xz_config.h
 * de xz-embedded : pas de <stdlib.h> ni malloc du systeme, une petite arene
 * statique remise a zero a chaque appel, et le decodeur en mode "single"
 * (la dictee LZMA2 vit dans le tampon de sortie de l'appelant, donc aucune
 * allocation de plusieurs Mo).
 *
 * SPDX-License-Identifier: 0BSD
 */
#ifndef WINDCLONE_XZ_CONFIG_H
#define WINDCLONE_XZ_CONFIG_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* Le decodeur est compile dans un seul fichier (tar.c via xz_core.h) :
 * toutes ses fonctions sont static pour ne pas polluer l'espace de noms. */
#define XZ_EXTERN

/* Mode "single call" seulement : tout le flux tient dans les tampons de
 * l'appelant.  CRC64 et SHA-256 sont acceptes en plus du CRC32 obligatoire,
 * ainsi que les filtres BCJ (xz --x86, --arm, etc.). */
#define XZ_DEC_SINGLE
#define XZ_USE_CRC64
#define XZ_USE_SHA256
#define XZ_DEC_X86
#define XZ_DEC_POWERPC
#define XZ_DEC_IA64
#define XZ_DEC_ARM
#define XZ_DEC_ARMTHUMB
#define XZ_DEC_SPARC
#define XZ_DEC_ARM64
#define XZ_DEC_RISCV

/* Pas de <string.h> : miniz_wc.o fournit memcpy/memset/memcmp dans le
 * binaire freestanding, la libc les fournit dans le binaire hote. */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
static inline void *wc_xz_memmove(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    if (p < q) {
        for (size_t i = 0; i < n; i++) p[i] = q[i];
    } else if (p > q) {
        for (size_t i = n; i > 0; i--) p[i - 1] = q[i - 1];
    }
    return d;
}
#define memmove wc_xz_memmove

/* Arene statique : le decodeur XZ_SINGLE n'alloue que ses etats (BCJ,
 * LZMA2, flux), quelques kilo-octets.  Aucun appel concurrent (programme
 * mono-thread). */
static unsigned char wc_xz_arena[65536] __attribute__((aligned(16)));
static unsigned long wc_xz_used;

static void *wc_xz_alloc(unsigned long n)
{
    unsigned long off = (wc_xz_used + 15UL) & ~15UL;
    if (n > sizeof(wc_xz_arena) - off)
        return NULL;
    void *p = wc_xz_arena + off;
    wc_xz_used = off + n;
    return p;
}

static void wc_xz_free(void *p)
{
    (void)p;
}

#define kmalloc_obj(type) wc_xz_alloc(sizeof(type))
#define kfree(ptr) wc_xz_free(ptr)
#define vmalloc(size) wc_xz_alloc((unsigned long)(size))
#define vfree(ptr) wc_xz_free(ptr)

#define memeq(a, b, size) (memcmp((a), (b), (size)) == 0)
#define memzero(buf, size) memset((buf), 0, (size))

#ifndef min
#define min(x, y) ((x) < (y) ? (x) : (y))
#endif

#ifndef fallthrough
#define fallthrough __attribute__((__fallthrough__))
#endif

#ifndef __always_inline
#define __always_inline inline __attribute__((__always_inline__))
#endif

static inline uint32_t get_unaligned_le32(const uint8_t *buf)
{
    return (uint32_t)buf[0]
         | ((uint32_t)buf[1] << 8)
         | ((uint32_t)buf[2] << 16)
         | ((uint32_t)buf[3] << 24);
}

static inline uint32_t get_unaligned_be32(const uint8_t *buf)
{
    return ((uint32_t)buf[0] << 24)
         | ((uint32_t)buf[1] << 16)
         | ((uint32_t)buf[2] << 8)
         | (uint32_t)buf[3];
}

static inline void put_unaligned_le32(uint32_t val, uint8_t *buf)
{
    buf[0] = (uint8_t)val;
    buf[1] = (uint8_t)(val >> 8);
    buf[2] = (uint8_t)(val >> 16);
    buf[3] = (uint8_t)(val >> 24);
}

static inline void put_unaligned_be32(uint32_t val, uint8_t *buf)
{
    buf[0] = (uint8_t)(val >> 24);
    buf[1] = (uint8_t)(val >> 16);
    buf[2] = (uint8_t)(val >> 8);
    buf[3] = (uint8_t)val;
}

#define get_le32 get_unaligned_le32
#define get_be32 get_unaligned_be32

#include "../../vendor/xz-embedded/xz.h"

#endif
