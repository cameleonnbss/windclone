/* WindClone — C++ Explorer detail view: columns and sorting (freestanding).
 *
 * The detail view previously hardcoded its four headers, its click thresholds
 * and an inline bubble sort in explorer.c. This C++17 header owns the column
 * model (normal folder and recycle bin layouts), the header hit test and the
 * multi-column comparator/sorter; explorer_detail.cpp exposes it through the
 * C ABI in explorer_detail.h. No libc/libstdc++: the kernel builds it with
 * -ffreestanding -fno-exceptions -fno-rtti, tests build the same header with
 * a hosted g++.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_EXPLORER_DETAIL_HPP
#define WINDCLONE_EXPLORER_DETAIL_HPP

#include "explorer_detail.h"
#include "explorer_nat.hpp"

namespace wcex {

struct DetailColumn {
    ex_detail_col c;
};

struct DetailLayout {
    const ex_detail_col *cols;
    int count;
};

/* Columns: name, modification date, type, size for a normal folder; name,
 * original location, deletion date, size for the recycle bin. Positions and
 * widths match the detail-view cell drawing; hit_x mirrors the clickable
 * header thresholds. */
inline DetailLayout detail_layout(int recycle_bin)
{
    static const ex_detail_col normal[] = {
        { 0, "Nom",                 44, 180,   0, 6 },
        { 1, "Date de modification", 230, 148, 224, 4 },
        { 2, "Type",                384, 120, 378, 4 },
        { 3, "Taille",              510,  60, 504, 4 },
    };
    static const ex_detail_col bin[] = {
        { 0, "Nom",                   44, 124,   0, 6 },
        { 4, "Emplacement d'origine", 180, 160, 172, 4 },
        { 1, "Date de suppression",   350, 132, 344, 4 },
        { 3, "Taille",                490,  80, 482, 4 },
    };
    DetailLayout l;
    if (recycle_bin != 0) {
        l.cols = bin;
        l.count = static_cast<int>(sizeof(bin) / sizeof(bin[0]));
    } else {
        l.cols = normal;
        l.count = static_cast<int>(sizeof(normal) / sizeof(normal[0]));
    }
    return l;
}

/* Column hit test: the last column whose hit_x is <= rel_x (the first column
 * catches anything before its own threshold). */
inline int detail_hit_column(const DetailLayout &l, int rel_x)
{
    if (l.count <= 0 || l.cols == 0)
        return 0;
    int key = l.cols[0].key;
    for (int i = 0; i < l.count; ++i) {
        if (rel_x >= l.cols[i].hit_x)
            key = l.cols[i].key;
    }
    return key;
}

/* Find a column by sort key, or 0 when this layout has no such column. */
inline const ex_detail_col *detail_column(const DetailLayout &l, int key)
{
    for (int i = 0; i < l.count; ++i)
        if (l.cols[i].key == key)
            return &l.cols[i];
    return 0;
}

inline long long cmp_u64(unsigned long long a, unsigned long long b)
{
    return a < b ? -1 : (a > b ? 1 : 0);
}

/* Row comparator for one detail-view sort column. Directories always come
 * first, independent of ascending/descending; the column comparison uses the
 * shared natural order for text fields and numeric order for date/size; a
 * natural name tie-break keeps the order deterministic. Ascending=0 reverses
 * the in-group comparison, matching the previous Explorer sort. */
inline int detail_compare(const ex_detail_key &a, const ex_detail_key &b,
                          int sort_col, int asc)
{
    if (a.is_dir != b.is_dir)
        return a.is_dir ? -1 : 1;

    int c = 0;
    if (sort_col == 0) {
        c = natcmp(a.name ? a.name : "", b.name ? b.name : "");
    } else if (sort_col == 1) {
        c = static_cast<int>(cmp_u64(a.mtime, b.mtime));
    } else if (sort_col == 2) {
        c = natcmp(a.type ? a.type : "", b.type ? b.type : "");
    } else if (sort_col == 3) {
        c = static_cast<int>(cmp_u64(a.size, b.size));
    } else if (sort_col == 4) {
        c = natcmp(a.orig ? a.orig : "", b.orig ? b.orig : "");
    }
    if (c == 0)
        c = natcmp(a.name ? a.name : "", b.name ? b.name : "");
    if (!asc)
        c = -c;
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

/* Stable insertion sort over an index permutation: order[pos] is the source
 * row that belongs at position pos. Explorer's row count is small (EX_MAX),
 * so this is simple, allocation-free and deterministic in kernel context. */
inline void detail_sort_order(const ex_detail_key *keys, int count,
                              int sort_col, int asc, int *order)
{
    if (count <= 0 || keys == 0 || order == 0)
        return;
    for (int i = 0; i < count; ++i)
        order[i] = i;
    for (int i = 1; i < count; ++i) {
        const int cur = order[i];
        int j = i - 1;
        while (j >= 0 &&
               detail_compare(keys[order[j]], keys[cur], sort_col, asc) > 0) {
            order[j + 1] = order[j];
            --j;
        }
        order[j + 1] = cur;
    }
}

} // namespace wcex

#endif
