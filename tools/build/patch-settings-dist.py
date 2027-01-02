#!/usr/bin/env python3
"""Genere settings_dist.c : page Systeme reelle et bouton de mise a jour.

settings.c n'est pas modifie dans le depot ; la copie compilee appelle
winsys_page() pour la page Systeme et winsys_settings_click() pour le bouton
Verifier les mises a jour (chemin de mise a jour reel).
SPDX-License-Identifier: MIT
"""
import sys


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: patch-settings-dist.py <settings.c> <out.c>")
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, "r", encoding="utf-8") as fh:
        text = fh.read()
    inc = '#include "sysinfo.h"\n'
    if inc not in text:
        raise SystemExit("patch-settings-dist: include sysinfo.h introuvable")
    text = text.replace(inc, inc + '#include "windist.h"\n', 1)
    start = text.find("static void page_system(int x, int y, int w, int h, int mx, int my)\n{")
    end = text.find("\nstatic void page_personalisation(", start)
    if start < 0 or end < 0:
        raise SystemExit("patch-settings-dist: page_system introuvable")
    newfn = ("static void page_system(int x, int y, int w, int h, int mx, int my)\n"
             "{\n"
             "    winsys_page(x, y, w, h, mx, my);\n"
             "}\n")
    text = text[:start] + newfn + text[end + 1:]
    old = "    if (page == 0) {\n        int py = y + 24;"
    new = ("    if (page == 0) {\n"
           "        if (winsys_settings_click(cx, y + 24, cw, mx, my)) return 1;\n"
           "        int py = y + 24;")
    if old not in text:
        raise SystemExit("patch-settings-dist: gestion clic page 0 introuvable")
    text = text.replace(old, new, 1)
    with open(dst, "w", encoding="utf-8") as fh:
        fh.write(text)


if __name__ == "__main__":
    main()
