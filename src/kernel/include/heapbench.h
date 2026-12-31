/* WindClone — banc d'essai memoire noyau (commande shell heapbench).
 *
 * Mesure allocateur par classes (slabs) et allocateur buddy sur de longues
 * series d'allocations de tailles melangees :
 *   - taux de fragmentation (tas et physique buddy) ;
 *   - temps d'allocation moyen et pire cas (cycles TSC) ;
 *   - surcout d'arrondi aux classes ;
 *   - restauration exacte des compteurs apres liberation de tout.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_HEAPBENCH_H
#define WINDCLONE_HEAPBENCH_H

/* Execute le banc et ecrit ses lignes `heapbench:` sur le port serie.
 * Retourne 0 quand tous les objets ont ete rendus et les compteurs
 * restaures, -1 sinon. */
int heap_bench(void);

#endif
