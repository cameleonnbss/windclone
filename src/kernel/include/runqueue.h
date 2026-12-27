/* WindClone — file d'attente ordonnancee par arbre rouge-noir.
 *
 * L'ordonnanceur range les taches PRETES dans un arbre rouge-noir cle
 * (vruntime, ordre de scan depuis le curseur). Le minimum est la tache a
 * elire. Voir include/rbtree.h et docs/CREDITS.md (idee Linux).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RUNQUEUE_H
#define WINDCLONE_RUNQUEUE_H

#include <stdint.h>
#include "rbtree.h"

struct rq_node {
    struct rb_node rb;
    int      pid;
    uint64_t vruntime;
    uint64_t tie;
};

struct runqueue {
    struct rb_root root;
};

void rq_init(struct runqueue *rq);
void rq_insert(struct runqueue *rq, struct rq_node *n, int pid,
               uint64_t vruntime, uint64_t tie);
void rq_remove(struct runqueue *rq, struct rq_node *n);
struct rq_node *rq_min(struct runqueue *rq);

#endif
