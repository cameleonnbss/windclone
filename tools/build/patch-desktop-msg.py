#!/usr/bin/env python3
"""WindClone - correctif de pile de la barre des taches (lot messages 0.1.955).

Genere une copie de src/kernel/ui/desktop/desktop.c ou les tableaux des
fonctions de la barre des taches (tb_item, tb_btn) sont en stockage statique
au lieu de la pile. Sans cela, la repeinture du bureau apres la fermeture de
deux fenetres PE debordait la pile noyau et corrompait les globals voisins.

Usage : python3 tools/build/patch-desktop-msg.py <desktop.c> <sortie.c>
SPDX-License-Identifier: MIT
"""
import sys

PAIRS = [
    ("""    struct tb_item items[WIN_TOTAL];
    int ng = tb_collect_groups(items, WIN_TOTAL);
    for (int g = 0; g < ng && n < max; g++) {""",
     """    static struct tb_item tb_items_buf[WIN_TOTAL];
    struct tb_item *items = tb_items_buf;
    int ng = tb_collect_groups(items, WIN_TOTAL);
    for (int g = 0; g < ng && n < max; g++) {"""),
    ("""static int task_group_of(int id, int *ids, int max)
{
    struct tb_item items[WIN_TOTAL];""",
     """static int task_group_of(int id, int *ids, int max)
{
    static struct tb_item items[WIN_TOTAL];"""),
    ("""    for (int i = 0; i < tb_app_pin_n; i++)
        if (!app_pin_fixed_open(tb_app_pins[i]))
            n++;
    struct tb_item items[WIN_TOTAL];
    n += tb_collect_groups(items, WIN_TOTAL);""",
     """    for (int i = 0; i < tb_app_pin_n; i++)
        if (!app_pin_fixed_open(tb_app_pins[i]))
            n++;
    static struct tb_item items[WIN_TOTAL];
    n += tb_collect_groups(items, WIN_TOTAL);"""),
    ("    struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];",
     "    static struct tb_btn btns[TB_ORD_MAX + TB_APP_MAX];"),
]


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: patch-desktop-msg.py <desktop.c> <out.c>")
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, "r", encoding="utf-8") as fh:
        text = fh.read()
    for old, new in PAIRS:
        if old not in text:
            raise SystemExit("patch-desktop-msg: motif introuvable:\n%s" % old)
        text = text.replace(old, new)
    with open(dst, "w", encoding="utf-8") as fh:
        fh.write(text)


if __name__ == "__main__":
    main()
