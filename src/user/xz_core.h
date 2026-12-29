/* WindClone — moteur xz shared by /bin/tar and its host test.
 *
 * Decompression : xz-embedded (0BSD, Lasse Collin / Igor Pavlov,
 * vendor/xz-embedded/, recupere depuis
 * https://github.com/tukaani-project/xz-embedded branche master le
 * 2026-12-29) en mode simple appel (XZ_SINGLE), donc la dictee LZMA2 n'est
 * pas allouee : le tampon de sortie sert d'historique.  CRC32, CRC64,
 * SHA-256 et les filtres BCJ sont reconnus ; un flux corrompu ou tronque
 * est refuse.
 *
 * Compression : flux .xz valide ecrit ici (en-tete de flux CRC64, un bloc
 * LZMA2 en tranches non compressees de 64 Kio au plus, index et pied de
 * flux avec CRC32).  Ce n'est pas du LZMA compresse (gain nul) mais le
 * fichier est un vrai .xz lisible par GNU xz, xz-embedded et Python lzma ;
 * tar n'a pas de compresseur LZMA dans ce depot et le dit dans ses limites.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_XZ_CORE_H
#define WINDCLONE_XZ_CORE_H

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../vendor/xz-embedded/xz_crc32.c"
#include "../../vendor/xz-embedded/xz_crc64.c"
#include "../../vendor/xz-embedded/xz_sha256.c"
#include "../../vendor/xz-embedded/xz_dec_stream.c"
#include "../../vendor/xz-embedded/xz_dec_lzma2.c"
#include "../../vendor/xz-embedded/xz_dec_bcj.c"
#pragma GCC diagnostic pop

/* ---- encodeur .xz (LZMA2 non compresse) ------------------------------- */

static int wc_xz_put_vli(unsigned char *out, unsigned long cap,
                         unsigned long *pos, uint64_t v)
{
    do {
        if (*pos >= cap)
            return -1;
        unsigned char b = (unsigned char)(v & 0x7F);
        v >>= 7;
        if (v != 0)
            b |= 0x80;
        out[(*pos)++] = b;
    } while (v != 0);
    return 0;
}

static void wc_xz_put_le32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void wc_xz_put_le64(unsigned char *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) {
        p[i] = (unsigned char)(v & 0xFF);
        v >>= 8;
    }
}

static int wc_xz_compress(const unsigned char *in, unsigned long len,
                          unsigned char *out, unsigned long cap,
                          unsigned long *outlen)
{
    xz_crc32_init();
    xz_crc64_init();
    unsigned long pos = 0;
    /* En-tete de flux : magie, drapeaux (CRC64 = 4), CRC32 des drapeaux. */
    static const unsigned char xzhdr[6] = { 0xFD, '7', 'z', 'X', 'Z', 0x00 };
    if (cap < 32)
        return -1;
    for (int i = 0; i < 6; i++)
        out[pos++] = xzhdr[i];
    unsigned char flags[2] = { 0x00, 0x04 };
    out[pos++] = flags[0];
    out[pos++] = flags[1];
    wc_xz_put_le32(out + pos, (uint32_t)xz_crc32(flags, 2, 0));
    pos += 4;

    /* En-tete de bloc : 12 octets, un filtre LZMA2 (0x21) de 4 Kio. */
    unsigned char bh[8];
    bh[0] = 0x02;          /* (12 / 4) - 1 */
    bh[1] = 0x00;          /* un filtre, pas de tailles dans l'en-tete */
    bh[2] = 0x21;          /* LZMA2 */
    bh[3] = 0x01;          /* taille des proprietes = 1 */
    bh[4] = 0x00;          /* dictee 4 Kio, inutilisee en non compresse */
    bh[5] = 0x00;
    bh[6] = 0x00;
    bh[7] = 0x00;
    if (pos + 12 + len + (len / 65536 + 2) * 3 + 64 > cap)
        return -1;
    memcpy(out + pos, bh, 8);
    unsigned long block_start = pos;
    wc_xz_put_le32(out + pos + 8, (uint32_t)xz_crc32(bh, 8, 0));
    pos += 12;

    /* Donnees LZMA2 : tranches non compressees (0x01 puis 0x02). */
    unsigned long data_start = pos;
    unsigned long off = 0;
    int first = 1;
    while (off < len) {
        unsigned long chunk = len - off;
        if (chunk > 65536)
            chunk = 65536;
        if (pos + 3 + chunk > cap)
            return -1;
        out[pos++] = first ? 0x01 : 0x02;
        unsigned int sz = (unsigned int)(chunk - 1);
        out[pos++] = (unsigned char)(sz >> 8);
        out[pos++] = (unsigned char)(sz & 0xFF);
        memcpy(out + pos, in + off, chunk);
        pos += chunk;
        off += chunk;
        first = 0;
    }
    if (pos + 1 > cap)
        return -1;
    out[pos++] = 0x00;     /* fin du flux LZMA2 */
    unsigned long compressed_size = pos - data_start;
    while ((pos - data_start) & 3UL) {
        if (pos >= cap)
            return -1;
        out[pos++] = 0x00; /* remplissage du bloc */
    }
    if (pos + 8 > cap)
        return -1;
    wc_xz_put_le64(out + pos, xz_crc64(in, len, 0));
    pos += 8;
    unsigned long unpadded = (12UL + compressed_size + 8UL);

    /* Index : un enregistrement, taille non arrondie, taille reelle. */
    unsigned long index_start = pos;
    if (pos + 32 > cap)
        return -1;
    out[pos++] = 0x00;
    if (wc_xz_put_vli(out, cap, &pos, 1) != 0 ||
        wc_xz_put_vli(out, cap, &pos, unpadded) != 0 ||
        wc_xz_put_vli(out, cap, &pos, (uint64_t)len) != 0)
        return -1;
    while ((pos - index_start) & 3UL) {
        if (pos >= cap)
            return -1;
        out[pos++] = 0x00;
    }
    unsigned long index_size = pos - index_start;
    wc_xz_put_le32(out + pos, (uint32_t)xz_crc32(out + index_start,
                                                 index_size, 0));
    pos += 4;

    /* Pied de flux : CRC32 des 6 octets suivants, taille de l'index, drapeaux. */
    if (pos + 12 > cap)
        return -1;
    unsigned long footer = pos;
    wc_xz_put_le32(out + pos + 4, (uint32_t)((index_size + 4) / 4 - 1));
    out[pos + 8] = flags[0];
    out[pos + 9] = flags[1];
    wc_xz_put_le32(out + pos, (uint32_t)xz_crc32(out + footer + 4, 6, 0));
    out[pos + 10] = 'Y';
    out[pos + 11] = 'Z';
    pos += 12;
    (void)block_start;
    *outlen = pos;
    return 0;
}

/* ---- decodeur xz-embedded -------------------------------------------- */

static int wc_xz_decompress(const unsigned char *in, unsigned long len,
                            unsigned char *out, unsigned long cap,
                            unsigned long *outlen)
{
    wc_xz_used = 0;
    xz_crc32_init();
    xz_crc64_init();
    struct xz_dec *s = xz_dec_init(XZ_SINGLE, 0);
    if (s == NULL)
        return -1;
    struct xz_buf b;
    b.in = in;
    b.in_pos = 0;
    b.in_size = (size_t)len;
    b.out = out;
    b.out_pos = 0;
    b.out_size = (size_t)cap;
    enum xz_ret r = xz_dec_run(s, &b);
    xz_dec_end(s);
    if (r != XZ_STREAM_END)
        return -1;
    /* Le remplissage de flux (octets nuls par blocs de 4) est tolere. */
    while (b.in_pos < b.in_size) {
        if (in[b.in_pos] != 0)
            return -1;
        b.in_pos++;
    }
    *outlen = (unsigned long)b.out_pos;
    return 0;
}

#endif
