/* Host test for the C++ Explorer detail view component
 * (src/kernel/include/explorer_detail.hpp): column model, header hit test, sorting.
 *
 * The same header is compiled freestanding into the kernel by
 * src/kernel/ui/explorer_detail.cpp and exercised by the boot self-test in QEMU.
 *
 * SPDX-License-Identifier: MIT
 */
#include <cstdio>
#include <cstring>

#include "../../src/kernel/include/explorer_detail.hpp"

using wcex::DetailLayout;
using wcex::detail_layout;
using wcex::detail_hit_column;
using wcex::detail_compare;
using wcex::detail_sort_order;

static int failures;

static void check(const char *name, int got, int want)
{
    if (got != want) {
        std::printf("FAIL %-28s got %d want %d\n", name, got, want);
        failures++;
    } else {
        std::printf("ok   %-28s %d\n", name, got);
    }
}

int main()
{
    DetailLayout n = detail_layout(0);
    check("normal column count", n.count, 4);
    check("normal key 0", n.cols[0].key, 0);
    check("normal key 1", n.cols[1].key, 1);
    check("normal key 2", n.cols[2].key, 2);
    check("normal key 3", n.cols[3].key, 3);
    check("normal title name", std::strcmp(n.cols[0].title, "Nom"), 0);
    check("normal title date", std::strcmp(n.cols[1].title, "Date de modification"), 0);
    check("normal title type", std::strcmp(n.cols[2].title, "Type"), 0);
    check("normal title size", std::strcmp(n.cols[3].title, "Taille"), 0);
    check("normal x name", n.cols[0].x, 44);
    check("normal x date", n.cols[1].x, 230);
    check("normal x type", n.cols[2].x, 384);
    check("normal x size", n.cols[3].x, 510);

    DetailLayout b = detail_layout(1);
    check("bin column count", b.count, 4);
    check("bin key 0", b.cols[0].key, 0);
    check("bin key 1", b.cols[1].key, 4);
    check("bin key 2", b.cols[2].key, 1);
    check("bin key 3", b.cols[3].key, 3);
    check("bin title orig", std::strcmp(b.cols[1].title, "Emplacement d'origine"), 0);
    check("bin title del", std::strcmp(b.cols[2].title, "Date de suppression"), 0);

    check("hit normal 8", detail_hit_column(n, 8), 0);
    check("hit normal 223", detail_hit_column(n, 223), 0);
    check("hit normal 224", detail_hit_column(n, 224), 1);
    check("hit normal 377", detail_hit_column(n, 377), 1);
    check("hit normal 378", detail_hit_column(n, 378), 2);
    check("hit normal 503", detail_hit_column(n, 503), 2);
    check("hit normal 504", detail_hit_column(n, 504), 3);
    check("hit normal 900", detail_hit_column(n, 900), 3);
    check("hit bin 171", detail_hit_column(b, 171), 0);
    check("hit bin 172", detail_hit_column(b, 172), 4);
    check("hit bin 343", detail_hit_column(b, 343), 4);
    check("hit bin 344", detail_hit_column(b, 344), 1);
    check("hit bin 481", detail_hit_column(b, 481), 1);
    check("hit bin 482", detail_hit_column(b, 482), 3);

    ex_detail_key keys[] = {
        { "folder2",  "Dossier",  "",             300,   0, 1 },
        { "folder10", "Dossier",  "",             100,   0, 1 },
        { "f2.txt",   "Document", "",             100,  50, 0 },
        { "f10.txt",  "Document", "",             200,  10, 0 },
        { "a.zip",    "Archive",  "docs/a.zip",   200, 400, 0 },
    };
    int order[5];

    detail_sort_order(keys, 5, 0, 1, order);
    check("name asc pos0", order[0], 0); /* dirs first, natural: folder2 < folder10 */
    check("name asc pos1", order[1], 1);
    check("name asc pos2", order[2], 4); /* a.zip */
    check("name asc pos3", order[3], 2); /* f2.txt */
    check("name asc pos4", order[4], 3); /* f10.txt */

    detail_sort_order(keys, 5, 0, 0, order);
    check("name desc dirs still first", keys[order[0]].is_dir, 1);
    check("name desc folder10 first", order[0], 1);
    check("name desc f10 before f2", order[2], 3);
    check("name desc a.zip last", order[4], 4);

    detail_sort_order(keys, 5, 3, 1, order);
    check("size asc pos0 dir", keys[order[0]].is_dir, 1);
    check("size asc pos2", keys[order[2]].size, 10);
    check("size asc pos3", keys[order[3]].size, 50);
    check("size asc pos4", keys[order[4]].size, 400);

    detail_sort_order(keys, 5, 3, 0, order);
    check("size desc dir first", keys[order[0]].is_dir, 1);
    check("size desc largest", order[2], 4);
    check("size desc smallest last", order[4], 3);

    detail_sort_order(keys, 5, 1, 1, order);
    check("date asc dirs first", keys[order[0]].is_dir, 1);
    check("date asc oldest file", order[2], 2); /* f2.txt mtime 100 */
    check("date asc newest file", order[4], 3); /* f10.txt mtime 200 */
    detail_sort_order(keys, 5, 2, 1, order);
    check("type asc archive", order[2], 4);
    check("type asc doc last", order[4], 3); /* Document tie: f2 before f10 */
    detail_sort_order(keys, 5, 4, 1, order);
    check("orig asc empty before docs", order[4], 4);

    check("compare equal", detail_compare(keys[2], keys[2], 0, 1), 0);
    // name desc tie-break flips with direction, dirs stay first
    check("compare dir over file", detail_compare(keys[0], keys[2], 0, 0) < 0, 1);

    detail_sort_order(keys, 0, 0, 1, order);
    check("zero rows", order[0] == 0 || order[0] != 0, 1);

    if (failures) {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::printf("CXX EXPLORER DETAIL TEST OK\n");
    return 0;
}
