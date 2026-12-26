/* WindClone — etat et statistiques de la gestion memoire (mm/).
 *
 * Zones : DMA (16 premiers MiB, accessibles aux vieux controleurs 16 bits)
 * et NORMAL (le reste de la RAM geree). Les statistiques sont calculees a la
 * demande a partir du repere de pmm ; l'allocateur buddy (mm/buddy.c) fournit
 * les blocs contigus.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MM_H
#define WINDCLONE_MM_H

#include <stdint.h>

#define MM_ZONE_COUNT 2
#define MM_DMA_END    (16ULL * 1024 * 1024)

struct mm_zone_stats {
    const char *name;
    uint64_t    total_frames;
    uint64_t    free_frames;
};

void zones_init(void);
void zones_stats(struct mm_zone_stats out[MM_ZONE_COUNT]);

/* Auto-test de l'allocateur buddy au demarrage (bloc contigu aligne,
 * ecriture de motif, liberation, compteurs). Panique en cas d'erreur. */
void mm_selftest(void);

/* Commande shell mmstats : zones, buddy, tas, protections. */
void mm_stats_print(void);

#endif
