/* WindClone — C++ side of the Explorer detail view component.
 *
 * Compiled freestanding into the kernel (no libstdc++, no exceptions, no
 * RTTI). explorer.c calls these C ABI wrappers for header drawing, header
 * clicks and row ordering; the boot self-test checks the contract.
 *
 * SPDX-License-Identifier: MIT
 */
#include "explorer_detail.hpp"
#include "explorer_detail.h"

extern "C" void serial_write(const char *s);
extern "C" void panic(const char *reason) __attribute__((noreturn));

extern "C" int ex_detail_columns(int recycle_bin, const struct ex_detail_col **cols)
{
    wcex::DetailLayout l = wcex::detail_layout(recycle_bin);
    if (cols != 0)
        *cols = l.cols;
    return l.count;
}

extern "C" int ex_detail_hit_column(int recycle_bin, int rel_x)
{
    return wcex::detail_hit_column(wcex::detail_layout(recycle_bin), rel_x);
}

extern "C" int ex_detail_sort_order(const struct ex_detail_key *keys, int count,
                                    int sort_col, int asc, int *order)
{
    wcex::detail_sort_order(keys, count, sort_col, asc, order);
    return count;
}

static void dcheck(const char *name, int got, int want)
{
    if (got != want) {
        serial_write("cxx: explorer_detail selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("cxx: explorer_detail selftest failed");
    }
}

extern "C" void explorer_detail_selftest(void)
{
    serial_write("cxx: explorer detail selftest (columns + sort, C++17)\n");

    wcex::DetailLayout normal = wcex::detail_layout(0);
    dcheck("normal columns", normal.count, 4);
    dcheck("normal title name", wcex::natcmp(normal.cols[0].title, "Nom"), 0);
    dcheck("normal title date", wcex::natcmp(normal.cols[1].title, "Date de modification"), 0);
    dcheck("normal title type", wcex::natcmp(normal.cols[2].title, "Type"), 0);
    dcheck("normal title size", wcex::natcmp(normal.cols[3].title, "Taille"), 0);
    dcheck("normal height", normal.cols[0].width, 180);

    wcex::DetailLayout bin = wcex::detail_layout(1);
    dcheck("bin columns", bin.count, 4);
    dcheck("bin key orig", bin.cols[1].key, 4);
    dcheck("bin key date", bin.cols[2].key, 1);
    dcheck("bin key size", bin.cols[3].key, 3);

    dcheck("hit name", wcex::detail_hit_column(normal, 50), 0);
    dcheck("hit date", wcex::detail_hit_column(normal, 250), 1);
    dcheck("hit type", wcex::detail_hit_column(normal, 400), 2);
    dcheck("hit size", wcex::detail_hit_column(normal, 550), 3);
    dcheck("hit bin orig", wcex::detail_hit_column(bin, 200), 4);
    dcheck("hit bin size", wcex::detail_hit_column(bin, 600), 3);

    /* Rows: one directory, three files with different sizes/names/dates. */
    static const ex_detail_key keys[] = {
        { "folder10", "Dossier", "", 300, 0, 1 },
        { "f2.txt",   "Document", "", 100, 50, 0 },
        { "f10.txt",  "Document", "", 200, 10, 0 },
        { "f10.txt",  "Document", "docs/f10.txt", 200, 10, 0 },
    };
    int order[4];
    ex_detail_sort_order(keys, 4, 0, 1, order);
    dcheck("sort name pos0 dir", order[0], 0);
    dcheck("sort name pos1 natural", order[1], 1);  /* f2 before f10 */
    dcheck("sort name pos2", order[2], 2);
    dcheck("sort name pos3", order[3], 3);

    ex_detail_sort_order(keys, 4, 3, 1, order);
    dcheck("sort size pos1", order[1], 2); /* 10 bytes before 50 */
    dcheck("sort size pos2", order[2], 3);
    dcheck("sort size pos3", order[3], 1);

    ex_detail_sort_order(keys, 4, 3, 0, order);
    dcheck("sort size desc dir first", keys[order[0]].is_dir, 1);
    dcheck("sort size desc largest", order[1], 1);
    dcheck("sort size desc tail", order[3], 3);

    ex_detail_sort_order(keys, 4, 1, 1, order);
    dcheck("sort date earliest", order[1], 1);
    dcheck("sort date latest", order[3], 3);

    ex_detail_sort_order(keys, 4, 4, 1, order);
    dcheck("sort orig natural tie", order[1], 1);
    dcheck("sort orig tie tail", order[2], 2);
    dcheck("sort orig docs", order[3], 3);

    serial_write("cxx: columns for folder/bin, header hit test and name/size/date/orig sort ok\n");
    serial_write("step: cxx explorer detail ok (C++ columns + sort shared with Explorer)\n");
}
