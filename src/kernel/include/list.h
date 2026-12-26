/* WindClone — listes circulaires intrusives, reprises de Linux.
 *
 * Idee reprise de Linux (include/linux/list.h, GPL-2.0) : un noeud liste
 * est incorpore dans la structure qu'il relie, et la tete est un noeud
 * circulaire a deux maillons. Aucune allocation, aucun pointeur "next"
 * externe. Implementation reecrite pour WindClone.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_LIST_H
#define WINDCLONE_LIST_H

#include <stddef.h>

struct list_head {
    struct list_head *next;
    struct list_head *prev;
};

#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)

static inline void list_init(struct list_head *h)
{
    h->next = h;
    h->prev = h;
}

static inline int list_empty(const struct list_head *h)
{
    return h->next == h;
}

static inline void list_add(struct list_head *n, struct list_head *h)
{
    n->next = h->next;
    n->prev = h;
    h->next->prev = n;
    h->next = n;
}

static inline void list_add_tail(struct list_head *n, struct list_head *h)
{
    n->next = h;
    n->prev = h->prev;
    h->prev->next = n;
    h->prev = n;
}

static inline void list_del(struct list_head *n)
{
    n->next->prev = n->prev;
    n->prev->next = n->next;
    n->next = n->prev = n;
}

static inline void list_move_tail(struct list_head *n, struct list_head *h)
{
    list_del(n);
    list_add_tail(n, h);
}

#define list_entry(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof(type, member)))

#define list_first_entry(h, type, member) \
    list_entry((h)->next, type, member)

#define list_for_each(pos, h) \
    for (pos = (h)->next; pos != (h); pos = pos->next)

#define list_for_each_safe(pos, tmp, h) \
    for (pos = (h)->next, tmp = pos->next; pos != (h); pos = tmp, tmp = pos->next)

#define list_for_each_entry(pos, h, member) \
    for (pos = list_entry((h)->next, typeof(*pos), member); \
         &pos->member != (h); \
         pos = list_entry(pos->member.next, typeof(*pos), member))

#endif
