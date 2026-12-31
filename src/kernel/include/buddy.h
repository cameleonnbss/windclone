/* WindClone — allocateur buddy de pages physiques.
 *
 * Idee reprise de Linux (mm/page_alloc.c) et de BSD : les pages libres sont
 * rangees par ordre (bloc de 2^ordre pages, aligne sur sa taille). Un bloc
 * libre est suivi dans les tableaux statiques (pas d'en-tete ecrit dans la
 * page), donc aucun acces au direct map n'est necessaire. Les blocs liberes
 * sont fusionnes avec leur jumeau ("buddy") des la liberation, jusqu'a
 * BUDDY_MAX_ORDER (14 = 64 MiB).
 *
 * 0.1.843 : deux listes par ordre, zone DMA (< 16 MiB) et zone NORMAL
 * (>= 16 MiB). Le plus grand bloc libre de chaque zone est garde en reserve
 * autant que possible ; une allocation ordinaire prend d'abord un bloc non
 * reserve de NORMAL, puis de DMA, et seulement en dernier recours un bloc
 * reserve. La zone DMA reste ainsi disponible pour les peripheriques qui
 * adressent sous 16 MiB (SB16), au lieu d'etre consommee par les allocations
 * ordinaires.
 *
 * Voir docs/CREDITS.md (idees Linux/BSD).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_BUDDY_H
#define WINDCLONE_BUDDY_H

#include <stdint.h>

#define BUDDY_MAX_ORDER 14          /* jusqu'a 16384 pages = 64 MiB */
/* Limite de la zone DMA historique (16 MiB), en pages de 4 KiB. */
#define BUDDY_DMA_FRAMES (16ULL * 1024 * 1024 / 4096)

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

/* Libere un bloc de 2^order pages (fusion immediate avec les jumeaux libres). */
void buddy_free_order(uint64_t first_frame, int order);

/* Nombre de blocs libres par ordre, toutes zones (statistiques, O(1)). */
uint64_t buddy_free_blocks(int order);

/* Pages libres et plus grand bloc libre d'une zone (0 = DMA, 1 = NORMAL). */
uint64_t buddy_free_pages_zone(int zone);
uint64_t buddy_largest_free_pages(int zone);

#endif
