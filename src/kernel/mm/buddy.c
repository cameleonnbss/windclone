/* WindClone — allocateur buddy (voir include/buddy.h).
 * Idee reprise de Linux et BSD, implementation ecrite pour WindClone.
 * SPDX-License-Identifier: MIT
 */
#include "buddy.h"
#include "perf.h"
#include <stdint.h>
#include <stddef.h>

#define FRAME_BYTES 4096ULL
/* 4 GiB / 4 KiB = 1 048 576 pages : la carte pmm couvre deja cette limite. */
#define BUDDY_MAX_FRAMES (4ULL * 1024 * 1024 * 1024 / FRAME_BYTES)

/* Pour chaque page, l'ordre du bloc libre qui commence la, ou -1. */
static int8_t block_order[BUDDY_MAX_FRAMES];
/* Tete de liste par ordre : indice de page + 1 (0 = liste vide). */
static uint32_t order_head[BUDDY_MAX_ORDER + 1];
/* Nombre de blocs libres par ordre, tenu a jour par les operations de liste
 * pour que buddy_free_blocks() et les statistiques soient en O(1). */
static uint64_t order_count[BUDDY_MAX_ORDER + 1];
/* Successeur d'un bloc libre, indexe par numero de page. Ce tableau statique
 * remplace l'en-tete ecrit dans la premiere page du bloc libre : une ecriture
 * par bloc vers le direct map coutait des millisecondes sous QEMU (invalidation
 * de code traduit) au point de faire 140 ms de boot a lui seul. */
static uint32_t next_frame[BUDDY_MAX_FRAMES];
static uint64_t buddy_frames;
static void (*cb_mark_used)(uint64_t);
static void (*cb_mark_free)(uint64_t);

static void list_insert(uint64_t frame, int order)
{
    block_order[frame] = (int8_t)order;
    next_frame[frame] = order_head[order];
    order_head[order] = (uint32_t)(frame + 1);
    order_count[order]++;
}

static uint64_t list_pop(int order)
{
    uint32_t h = order_head[order];
    if (h == 0)
        return (uint64_t)-1;
    uint64_t f = (uint64_t)(h - 1);
    order_head[order] = next_frame[f];
    block_order[f] = -1;
    order_count[order]--;
    return f;
}

static void list_remove(uint64_t frame, int order)
{
    uint32_t *link = &order_head[order];
    while (*link != 0) {
        uint64_t f = (uint64_t)(*link - 1);
        if (f == frame) {
            *link = next_frame[f];
            block_order[f] = -1;
            order_count[order]--;
            return;
        }
        link = &next_frame[f];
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

void buddy_init(uint64_t hhdm, uint64_t frames, const uint8_t *used_bits,
                void (*mark_used)(uint64_t frame),
                void (*mark_free)(uint64_t frame))
{
    (void)hhdm;
    buddy_frames = frames > BUDDY_MAX_FRAMES ? BUDDY_MAX_FRAMES : frames;
    cb_mark_used = mark_used;
    cb_mark_free = mark_free;
    for (int o = 0; o <= BUDDY_MAX_ORDER; o++) {
        order_head[o] = 0;
        order_count[o] = 0;
    }
    /* Only the managed frame range can ever be looked up by alloc/free. */
    for (uint64_t f = 0; f < buddy_frames; f++)
        block_order[f] = -1;

    /* Read the pmm bitmap directly instead of calling back through a function
     * pointer for every frame: 131k indirect calls cost ~140 ms under QEMU's
     * emulated CPU at boot, the inline bit test costs a few ms. */
    uint64_t f = 1;                 /* la page 0 n'est jamais allouable */
    while (f < buddy_frames) {
        if ((used_bits[f >> 3] >> (f & 7)) & 1u) {
            f++;
            continue;
        }
        uint64_t end = f;
        while (end < buddy_frames &&
               !((used_bits[end >> 3] >> (end & 7)) & 1u))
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
            uint32_t next = next_frame[f];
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
    return order_count[order];
}
