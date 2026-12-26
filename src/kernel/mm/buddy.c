/* WindClone — allocateur buddy (voir include/buddy.h).
 * Idee reprise de Linux et BSD, implementation ecrite pour WindClone.
 * SPDX-License-Identifier: MIT
 */
#include "buddy.h"
#include <stdint.h>
#include <stddef.h>

#define FRAME_BYTES 4096ULL
/* 4 GiB / 4 KiB = 1 048 576 pages : la carte pmm couvre deja cette limite. */
#define BUDDY_MAX_FRAMES (4ULL * 1024 * 1024 * 1024 / FRAME_BYTES)

/* Pour chaque page, l'ordre du bloc libre qui commence la, ou -1. */
static int8_t block_order[BUDDY_MAX_FRAMES];
/* Tete de liste par ordre : indice de page + 1 (0 = liste vide). */
static uint32_t order_head[BUDDY_MAX_ORDER + 1];
static uint64_t buddy_frames;
static uint64_t buddy_hhdm;
static int (*cb_used)(uint64_t);
static void (*cb_mark_used)(uint64_t);
static void (*cb_mark_free)(uint64_t);

static inline uint32_t *next_ptr(uint64_t frame)
{
    return (uint32_t *)(uintptr_t)(frame * FRAME_BYTES + buddy_hhdm);
}

static void list_insert(uint64_t frame, int order)
{
    block_order[frame] = (int8_t)order;
    *next_ptr(frame) = order_head[order];
    order_head[order] = (uint32_t)(frame + 1);
}

static uint64_t list_pop(int order)
{
    uint32_t h = order_head[order];
    if (h == 0)
        return (uint64_t)-1;
    uint64_t f = (uint64_t)(h - 1);
    order_head[order] = *next_ptr(f);
    block_order[f] = -1;
    return f;
}

static void list_remove(uint64_t frame, int order)
{
    uint32_t *link = &order_head[order];
    while (*link != 0) {
        uint64_t f = (uint64_t)(*link - 1);
        if (f == frame) {
            *link = *next_ptr(f);
            block_order[f] = -1;
            return;
        }
        link = next_ptr(f);
    }
}

static int floor_log2(uint64_t v)
{
    int o = 0;
    while ((1ULL << (o + 1)) <= v)
        o++;
    return o;
}

static int align_log2(uint64_t f)
{
    int o = 0;
    while (o < BUDDY_MAX_ORDER && ((f >> o) & 1ULL) == 0)
        o++;
    return o;
}

void buddy_init(uint64_t hhdm, uint64_t frames,
                int (*is_used)(uint64_t frame),
                void (*mark_used)(uint64_t frame),
                void (*mark_free)(uint64_t frame))
{
    buddy_hhdm = hhdm;
    buddy_frames = frames > BUDDY_MAX_FRAMES ? BUDDY_MAX_FRAMES : frames;
    cb_used = is_used;
    cb_mark_used = mark_used;
    cb_mark_free = mark_free;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++)
        order_head[o] = 0;
    for (uint64_t f = 0; f < buddy_frames; f++)
        block_order[f] = -1;
    for (uint64_t f = buddy_frames; f < BUDDY_MAX_FRAMES; f++)
        block_order[f] = -1;

    uint64_t f = 1;                 /* la page 0 n'est jamais allouable */
    while (f < buddy_frames) {
        if (cb_used(f)) {
            f++;
            continue;
        }
        uint64_t end = f;
        while (end < buddy_frames && !cb_used(end))
            end++;
        uint64_t pos = f;
        while (pos < end) {
            int o = floor_log2(end - pos);
            int a = align_log2(pos);
            if (o > a)
                o = a;
            if (o > BUDDY_MAX_ORDER)
                o = BUDDY_MAX_ORDER;
            list_insert(pos, o);
            pos += 1ULL << o;
        }
        f = end;
    }
}

static uint64_t alloc_blocks(int order)
{
    if (order < 0 || order > BUDDY_MAX_ORDER)
        return 0;
    int k = order;
    while (k <= BUDDY_MAX_ORDER && order_head[k] == 0)
        k++;
    if (k > BUDDY_MAX_ORDER)
        return 0;
    uint64_t f = list_pop(k);
    if (f == (uint64_t)-1)
        return 0;
    while (k > order) {
        k--;
        uint64_t buddy = f + (1ULL << k);
        list_insert(buddy, k);
    }
    uint64_t n = 1ULL << order;
    for (uint64_t i = 0; i < n; i++)
        cb_mark_used(f + i);
    return f;
}

uint64_t buddy_alloc_order(int order)
{
    return alloc_blocks(order);
}

uint64_t buddy_alloc_below(int order, uint64_t max_frame)
{
    if (order < 0 || order > BUDDY_MAX_ORDER)
        return 0;
    uint64_t n = 1ULL << order;
    for (int k = order; k <= BUDDY_MAX_ORDER; k++) {
        uint32_t h = order_head[k];
        while (h != 0) {
            uint64_t f = (uint64_t)(h - 1);
            uint32_t next = *next_ptr(f);
            if (f + n <= max_frame) {
                list_remove(f, k);
                while (k > order) {
                    k--;
                    list_insert(f + (1ULL << k), k);
                }
                for (uint64_t i = 0; i < n; i++)
                    cb_mark_used(f + i);
                return f;
            }
            h = next;
        }
    }
    return 0;
}

void buddy_free_order(uint64_t f, int order)
{
    if (f == 0 || f >= buddy_frames || order < 0 ||
        order > BUDDY_MAX_ORDER || f + (1ULL << order) > buddy_frames)
        return;
    /* Rendre les pages au repere global. */
    for (uint64_t i = 0; i < (1ULL << order); i++)
        cb_mark_free(f + i);
    int k = order;
    while (k < BUDDY_MAX_ORDER) {
        uint64_t buddy = f ^ (1ULL << k);
        if (buddy >= buddy_frames || block_order[buddy] != k)
            break;
        list_remove(buddy, k);
        if (buddy < f)
            f = buddy;
        k++;
    }
    list_insert(f, k);
}

uint64_t buddy_free_blocks(int order)
{
    if (order < 0 || order > BUDDY_MAX_ORDER)
        return 0;
    uint64_t n = 0;
    uint32_t h = order_head[order];
    while (h != 0) {
        n++;
        h = *next_ptr((uint64_t)(h - 1));
    }
    return n;
}
