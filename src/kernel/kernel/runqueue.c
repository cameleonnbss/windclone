/* WindClone — file d'attente de l'ordonnanceur sur arbre rouge-noir.
 * SPDX-License-Identifier: MIT
 */
#include "runqueue.h"

static int rq_cmp(const struct rb_node *a, const struct rb_node *b)
{
    const struct rq_node *x = (const struct rq_node *)a;
    const struct rq_node *y = (const struct rq_node *)b;
    if (x->vruntime < y->vruntime)
        return -1;
    if (x->vruntime > y->vruntime)
        return 1;
    if (x->tie < y->tie)
        return -1;
    if (x->tie > y->tie)
        return 1;
    return x->pid < y->pid ? -1 : (x->pid > y->pid ? 1 : 0);
}

void rq_init(struct runqueue *rq)
{
    rb_root_init(&rq->root);
}

void rq_insert(struct runqueue *rq, struct rq_node *n, int pid,
               uint64_t vruntime, uint64_t tie)
{
    n->pid = pid;
    n->vruntime = vruntime;
    n->tie = tie;
    rb_insert(&rq->root, &n->rb, rq_cmp);
}

void rq_remove(struct runqueue *rq, struct rq_node *n)
{
    rb_erase(&rq->root, &n->rb);
}

struct rq_node *rq_min(struct runqueue *rq)
{
    struct rb_node *n = rb_first(&rq->root);
    if (n == NULL)
        return NULL;
    return (struct rq_node *)n;
}
