/* WindClone — arbre rouge-noir (voir include/rbtree.h).
 * Algorithme CLRS classique ; idee reprise de Linux (lib/rbtree.c).
 * SPDX-License-Identifier: MIT
 */
#include "rbtree.h"
#include <stddef.h>

static void rotate_left(struct rb_root *root, struct rb_node *x)
{
    struct rb_node *y = x->right;
    x->right = y->left;
    if (y->left != NULL)
        y->left->parent = x;
    y->parent = x->parent;
    if (x->parent == NULL)
        root->node = y;
    else if (x == x->parent->left)
        x->parent->left = y;
    else
        x->parent->right = y;
    y->left = x;
    x->parent = y;
}

static void rotate_right(struct rb_root *root, struct rb_node *y)
{
    struct rb_node *x = y->left;
    y->left = x->right;
    if (x->right != NULL)
        x->right->parent = y;
    x->parent = y->parent;
    if (y->parent == NULL)
        root->node = x;
    else if (y == y->parent->left)
        y->parent->left = x;
    else
        y->parent->right = x;
    x->right = y;
    y->parent = x;
}

void rb_insert(struct rb_root *root, struct rb_node *z, rb_cmp_fn cmp)
{
    struct rb_node *y = NULL;
    struct rb_node *x = root->node;
    z->left = z->right = z->parent = NULL;
    z->color = RB_RED;
    while (x != NULL) {
        y = x;
        int c = cmp(z, x);
        if (c < 0)
            x = x->left;
        else
            x = x->right;
    }
    z->parent = y;
    if (y == NULL)
        root->node = z;
    else if (cmp(z, y) < 0)
        y->left = z;
    else
        y->right = z;

    while (z->parent != NULL && z->parent->color == RB_RED) {
        struct rb_node *p = z->parent;
        struct rb_node *g = p->parent;
        if (g == NULL)
            break;
        if (p == g->left) {
            struct rb_node *u = g->right;
            if (u != NULL && u->color == RB_RED) {
                p->color = RB_BLACK;
                u->color = RB_BLACK;
                g->color = RB_RED;
                z = g;
            } else {
                if (z == p->right) {
                    z = p;
                    rotate_left(root, z);
                    p = z->parent;
                    g = p->parent;
                }
                p->color = RB_BLACK;
                g->color = RB_RED;
                rotate_right(root, g);
            }
        } else {
            struct rb_node *u = g->left;
            if (u != NULL && u->color == RB_RED) {
                p->color = RB_BLACK;
                u->color = RB_BLACK;
                g->color = RB_RED;
                z = g;
            } else {
                if (z == p->left) {
                    z = p;
                    rotate_right(root, z);
                    p = z->parent;
                    g = p->parent;
                }
                p->color = RB_BLACK;
                g->color = RB_RED;
                rotate_left(root, g);
            }
        }
    }
    root->node->color = RB_BLACK;
}

static void transplant(struct rb_root *root, struct rb_node *u,
                       struct rb_node *v)
{
    if (u->parent == NULL)
        root->node = v;
    else if (u == u->parent->left)
        u->parent->left = v;
    else
        u->parent->right = v;
    if (v != NULL)
        v->parent = u->parent;
}

static void erase_fixup(struct rb_root *root, struct rb_node *x,
                        struct rb_node *xp)
{
    while (x != root->node && (x == NULL || x->color == RB_BLACK)) {
        if (x == NULL || x == xp->left) {
            struct rb_node *w = xp->right;
            if (w != NULL && w->color == RB_RED) {
                w->color = RB_BLACK;
                xp->color = RB_RED;
                rotate_left(root, xp);
                w = xp->right;
            }
            if (w == NULL)
                break;
            if ((w->left == NULL || w->left->color == RB_BLACK) &&
                (w->right == NULL || w->right->color == RB_BLACK)) {
                w->color = RB_RED;
                x = xp;
                xp = x->parent;
                if (xp == NULL)
                    break;
            } else {
                if (w->right == NULL || w->right->color == RB_BLACK) {
                    if (w->left != NULL)
                        w->left->color = RB_BLACK;
                    w->color = RB_RED;
                    rotate_right(root, w);
                    w = xp->right;
                }
                w->color = xp->color;
                xp->color = RB_BLACK;
                if (w->right != NULL)
                    w->right->color = RB_BLACK;
                rotate_left(root, xp);
                x = root->node;
                break;
            }
        } else {
            struct rb_node *w = xp->left;
            if (w != NULL && w->color == RB_RED) {
                w->color = RB_BLACK;
                xp->color = RB_RED;
                rotate_right(root, xp);
                w = xp->left;
            }
            if (w == NULL)
                break;
            if ((w->left == NULL || w->left->color == RB_BLACK) &&
                (w->right == NULL || w->right->color == RB_BLACK)) {
                w->color = RB_RED;
                x = xp;
                xp = x->parent;
                if (xp == NULL)
                    break;
            } else {
                if (w->left == NULL || w->left->color == RB_BLACK) {
                    if (w->right != NULL)
                        w->right->color = RB_BLACK;
                    w->color = RB_RED;
                    rotate_left(root, w);
                    w = xp->left;
                }
                w->color = xp->color;
                xp->color = RB_BLACK;
                if (w->left != NULL)
                    w->left->color = RB_BLACK;
                rotate_right(root, xp);
                x = root->node;
                break;
            }
        }
    }
    if (x != NULL)
        x->color = RB_BLACK;
}

void rb_erase(struct rb_root *root, struct rb_node *z)
{
    struct rb_node *y = z;
    struct rb_node *x = NULL;
    struct rb_node *xp = NULL;
    int y_orig = y->color;

    if (z->left == NULL) {
        x = z->right;
        xp = z->parent;
        transplant(root, z, z->right);
    } else if (z->right == NULL) {
        x = z->left;
        xp = z->parent;
        transplant(root, z, z->left);
    } else {
        y = z->right;
        while (y->left != NULL)
            y = y->left;
        y_orig = y->color;
        x = y->right;
        if (y->parent == z) {
            xp = y;
        } else {
            xp = y->parent;
            transplant(root, y, y->right);
            y->right = z->right;
            y->right->parent = y;
        }
        transplant(root, z, y);
        y->left = z->left;
        y->left->parent = y;
        y->color = z->color;
    }
    z->left = z->right = z->parent = NULL;
    if (y_orig == RB_BLACK)
        erase_fixup(root, x, xp);
}

struct rb_node *rb_first(const struct rb_root *root)
{
    struct rb_node *n = root->node;
    if (n == NULL)
        return NULL;
    while (n->left != NULL)
        n = n->left;
    return n;
}

struct rb_node *rb_next(const struct rb_node *node)
{
    if (node == NULL)
        return NULL;
    if (node->right != NULL) {
        struct rb_node *n = node->right;
        while (n->left != NULL)
            n = n->left;
        return n;
    }
    struct rb_node *p = node->parent;
    while (p != NULL && node == p->right) {
        node = p;
        p = p->parent;
    }
    return p;
}
