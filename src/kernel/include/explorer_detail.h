/* WindClone — C ABI to the C++ Explorer detail view (columns + sorting).
 *
 * The detail view's column model (titles, positions, hit zones and sort keys)
 * and its multi-column sorter live in explorer_detail.hpp/.cpp. explorer.c
 * draws headers/cells, hit-tests header clicks and sorts rows through these
 * entry points, so the C++ component owns the real detail-view behaviour.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_EXPLORER_DETAIL_H
#define WINDCLONE_EXPLORER_DETAIL_H

#ifdef __cplusplus
extern "C" {
#endif

/* One detail-view column, positioned relative to the list area's left edge.
 * key: 0 name, 1 date, 2 type, 3 size, 4 original location (recycle bin). */
struct ex_detail_col {
    int key;
    const char *title;
    int x;
    int width;
    int hit_x;
    int gap;
};

/* Key fields of an Explorer row needed by the C++ sorter. */
struct ex_detail_key {
    const char *name;
    const char *type;
    const char *orig;
    unsigned long long mtime;
    unsigned int size;
    int is_dir;
};

/* Columns for a normal folder (recycle_bin = 0) or the recycle bin (1).
 * Returns the column count; *cols points at the static column array. */
int ex_detail_columns(int recycle_bin, const struct ex_detail_col **cols);

/* Sort key selected by a click at rel_x (relative to the list left edge). */
int ex_detail_hit_column(int recycle_bin, int rel_x);

/* Fill order[0..count-1] with source row indices in sorted order. Directories
 * stay first; inside each group rows sort by sort_col (asc/desc) with a
 * natural name tie-break. Returns count. */
int ex_detail_sort_order(const struct ex_detail_key *keys, int count,
                         int sort_col, int asc, int *order);

/* Boot self-test: prints markers and panics on a mismatch. */
void explorer_detail_selftest(void);

#ifdef __cplusplus
}
#endif

#endif
