/* WindClone — allocateur buddy de pages physiques.
 *
 * Idee reprise de Linux (mm/page_alloc.c) et de BSD : les pages libres sont
 * rangees par ordre (bloc de 2^ordre pages, aligne sur sa taille). Un bloc
 * libre porte son successeur dans ses 4 premiers octets, accessible par le
 * HHDM, donc aucun tableau de listes n'est alloue. Les blocs liberes sont
 * fusionnes avec leur jumeau ("buddy") tant qu'il est libre.
 *
 * Voir docs/CREDITS.md (idees Linux/BSD).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_BUDDY_H
#define WINDCLONE_BUDDY_H

#include <stdint.h>

#define BUDDY_MAX_ORDER 12          /* jusqu'a 4096 pages = 16 MiB */

/* Construit les listes libres a partir du bitmap utilise fourni par pmm
 * (1 bit par page, bit a 1 = reservee). `hhdm` : decalage du direct map ;
 * `frames` : nombre de pages gerees. mark_used/mark_free tiennent le
 * compteur de pages libres de pmm a jour. */
void buddy_init(uint64_t hhdm, uint64_t frames, const uint8_t *used_bits,
                void (*mark_used)(uint64_t frame),
                void (*mark_free)(uint64_t frame));

/* Alloue 2^order pages contigues alignees. Retourne l'indice de la premiere
 * page, ou 0 en cas d'echec (la page 0 n'est jamais allouee). */
uint64_t buddy_alloc_order(int order);

/* Alloue 2^order pages dont la premiere page est sous `max_frame`. */
uint64_t buddy_alloc_below(int order, uint64_t max_frame);

/* Libere un bloc de 2^order pages (fusion avec les jumeaux libres). */
void buddy_free_order(uint64_t first_frame, int order);

/* Nombre de blocs libres par ordre (statistiques, O(1)). */
uint64_t buddy_free_blocks(int order);

#endif
