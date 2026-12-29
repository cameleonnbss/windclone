/* WindClone — adaptateur freestanding pour libbzip2 1.0.8 (licence
 * BSD-style de Julian Seward, vendor/bzip2/).
 *
 * Le coeur de libbzip2 est inclus tel quel dans bz2_wc.c avec BZ_NO_STDIO ;
 * malloc/free passent par une arene statique (pas de libc) et les fonctions
 * de fichier de bzlib.c sont desactivees.  L'appelant fournit les tampons
 * d'entree et de sortie ; le compresseur utilise des blocs de 100 Kio
 * (blockSize100k = 1) pour rester dans l'arene, ce qui produit un flux
 * bzip2 standard lisible par GNU bzip2.  La decompression accepte tous les
 * blockSize100k de 1 a 9.
 *
 * SPDX-License-Identifier: MIT (adaptateur) / BSD-style (libbzip2)
 */
#ifndef WINDCLONE_BZ2_WC_H
#define WINDCLONE_BZ2_WC_H

/* Compresse in[0..len) en flux bzip2 dans out[0..cap).  Retour 0 si ok,
 * -1 si la sortie est trop petite, l'entree vide ou l'arene pleine. */
int wc_bz2_compress(const unsigned char *in, unsigned long len,
                    unsigned char *out, unsigned long cap,
                    unsigned long *outlen);

/* Decompresse un flux bzip2 in[0..len) dans out[0..cap).  Retour 0 si ok
 * (*outlen = octets ecrits), -1 si sortie trop petite, flux corrompu,
 * tronque ou arene pleine. */
int wc_bz2_decompress(const unsigned char *in, unsigned long len,
                      unsigned char *out, unsigned long cap,
                      unsigned long *outlen);

#endif
