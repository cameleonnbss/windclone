/* WindClone — arbre rouge-noir, repris de Linux.
 *
 * Idee reprise de Linux (lib/rbtree.c, include/linux/rbtree.h, GPL-2.0) :
 * un arbre binaire equilibre par couleurs (rouge/noir) avec rotations,
 * insertion et suppression en O(log n). Utilise par l'ordonnanceur
 * (kernel/runqueue.c). Implementation reecrite pour WindClone.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_RBTREE_H
#define WINDCLONE_RBTREE_H

#include <stddef.h>

#define RB_RED   0
#define RB_BLACK 1

struct rb_node {
    struct rb_node *parent;
    struct rb_node *left;
    struct rb_node *right;
    int color;
};

struct rb_root {
    struct rb_node *node;
};

#define RB_ROOT_INIT { NULL }

static inline void rb_root_init(struct rb_root *r) { r->node = NULL; }

/* Comparaison fournie par l'utilisateur : <0, 0 ou >0. */
typedef int (*rb_cmp_fn)(const struct rb_node *a, const struct rb_node *b);

void rb_insert(struct rb_root *root, struct rb_node *node, rb_cmp_fn cmp);
void rb_erase(struct rb_root *root, struct rb_node *node);
struct rb_node *rb_first(const struct rb_root *root);
struct rb_node *rb_next(const struct rb_node *node);

#define rb_entry(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))

#endif
