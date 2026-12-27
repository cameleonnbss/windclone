/* WindClone — adaptateur freestanding pour miniz 3.0.2 (MIT).
 *
 * Déclarations de l'interface utilisée par src/user/gzip_core.h.
 * Aucune allocation dynamique : miniz est compilé dans miniz_wc.c avec un
 * arène statique (malloc/free/realloc redirigés avant inclusion).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MINIZ_WC_H
#define WINDCLONE_MINIZ_WC_H

/* Compresse in[0..len) en DEFLATE brut (sans en-tête zlib) dans out[0..cap).
 * level : 1..9 (6 par défaut).  Retour 0 si ok, -1 si la sortie est trop
 * petite ou l'entrée invalide. */
int wc_miniz_deflate(const unsigned char *in, unsigned long len,
                     unsigned char *out, unsigned long cap,
                     unsigned long *outlen, int level);

/* Décompresse un flux DEFLATE brut in[0..len) dans out[0..cap).
 * Retour 0 si ok (*outlen = octets écrits, *consumed = octets d'entrée lus),
 * -1 si la sortie est trop petite, -2 si le flux est corrompu ou tronqué. */
int wc_miniz_inflate(const unsigned char *in, unsigned long len,
                     unsigned char *out, unsigned long cap,
                     unsigned long *outlen, unsigned long *consumed);

#endif
