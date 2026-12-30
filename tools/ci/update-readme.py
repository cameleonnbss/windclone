#!/usr/bin/env python3
"""Refresh README.md, README.fr.md and docs/screenshots/README.md for a version.

Reads WC_VERSION from src/kernel/include/version.h, the build date (today, or
--date YYYY-MM-DD) and the short git commit. It rewrites the marked blocks:

  <!-- readme:version:start --> ... <!-- readme:version:end -->
  <!-- readme:captures:start --> ... <!-- readme:captures:end -->

Then it removes the previous version's README captures, regenerates the
banners/social preview (tools/ci/readme-assets.py) and the activity graphs
(tools/ci/readme-stats.py).

Normally called by `make readme-captures`, after tools/shots/readme-shots.py.
"""
import argparse
import datetime
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SHOTS_DIR = os.path.join(ROOT, "docs", "screenshots")

EN_MONTHS = ["", "January", "February", "March", "April", "May", "June", "July",
             "August", "September", "October", "November", "December"]
FR_MONTHS = ["", "janvier", "février", "mars", "avril", "mai", "juin", "juillet",
             "août", "septembre", "octobre", "novembre", "décembre"]

# Prefix, English caption, French caption, English alt, French alt.
SHOTS = [
    ("desktop", "**Desktop** — Windows 11-style wallpaper, icons and taskbar.",
     "**Bureau** — fond de style Windows 11, icônes et barre des tâches.",
     "WindClone desktop", "Bureau WindClone"),
    ("start-menu", "**Start menu** — pinned apps, search and power controls.",
     "**Menu Démarrer** — applications épinglées, recherche et alimentation.",
     "Start menu", "Menu Démarrer"),
    ("explorer", "**Explorer** — navigation pane, ribbon, address bar and files.",
     "**Explorateur** — volet de navigation, ruban, barre d'adresse et fichiers.",
     "File Explorer", "Explorateur de fichiers"),
    ("browser-github", "**Browser** — `github.com/cameleonnbss/windclone` over HTTPS.",
     "**Navigateur** — `github.com/cameleonnbss/windclone` en HTTPS.",
     "Browser on GitHub", "Navigateur sur GitHub"),
    ("browser-wikipedia", "**Browser** — the French Wikipedia article on Windows 11.",
     "**Navigateur** — l'article Windows 11 de Wikipédia en français.",
     "Browser on Wikipedia", "Navigateur sur Wikipédia"),
    ("wincraft", "**WinCraft** — survival world with trees, water, a mob and the hotbar.",
     "**WinCraft** — monde de survie avec arbres, eau, un mob et la barre rapide.",
     "WinCraft", "WinCraft"),
    ("doom", "**DOOM** — E1M1 with the Freedoom IWAD, pistol and status bar.",
     "**DOOM** — E1M1 avec le WAD Freedoom, pistolet et barre d'état.",
     "DOOM", "DOOM"),
    ("win32-exe", "**Windows `.exe`** — TinyNotebook, a real Win32 window, running over the terminal.",
     "**Windows `.exe`** — TinyNotebook, une vraie fenêtre Win32, lancée depuis le terminal.",
     "TinyNotebook.exe", "TinyNotebook.exe"),
    ("unix-terminal", "**Unix terminal** — POSIX `sh`: `uname`, `/etc/os-release`, root tree, `id` and `df -h`.",
     "**Terminal Unix** — `sh` POSIX : `uname`, `/etc/os-release`, racine, `id` et `df -h`.",
     "Unix shell", "Shell Unix"),
]


def version():
    path = os.path.join(ROOT, "src", "kernel", "include", "version.h")
    with open(path, "r", encoding="utf-8") as fh:
        m = re.search(r'#define\s+WC_VERSION\s+"([^"]+)"', fh.read())
    if not m:
        raise SystemExit("WC_VERSION missing from %s" % path)
    return m.group(1)


def git_head():
    try:
        return subprocess.check_output(["git", "rev-parse", "--short", "HEAD"],
                                       cwd=ROOT).decode().strip()
    except Exception:
        return "main"


def replace_block(path, name, body):
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    start = "<!-- readme:%s:start -->" % name
    end = "<!-- readme:%s:end -->" % name
    pat = re.compile(re.escape(start) + r".*?" + re.escape(end), re.S)
    if not pat.search(text):
        raise SystemExit("markers %s ... %s missing in %s" % (start, end, path))
    text = pat.sub(lambda _m: start + "\n" + body.strip("\n") + "\n" + end, text, count=1)
    with open(path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)


def html_caption(cap):
    cap = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", cap)
    return re.sub(r"`(.+?)`", r"<code>\1</code>", cap)


def capture_table(ver, lang):
    out = ["<table>"]
    for i in range(0, len(SHOTS), 2):
        out.append("<tr>")
        for prefix, cap_en, cap_fr, alt_en, alt_fr in SHOTS[i:i + 2]:
            path = "docs/screenshots/%s-%s.png" % (prefix, ver)
            cap = cap_en if lang == "en" else cap_fr
            alt = alt_en if lang == "en" else alt_fr
            out.append(
                '<td width="50%%" valign="top">'
                '<img src="%s" alt="%s" width="100%%"><br>%s</td>'
                % (path, alt, html_caption(cap)))
        if len(SHOTS[i:i + 2]) == 1:
            out.append('<td width="50%%" valign="top"></td>')
        out.append("</tr>")
    out.append("</table>")
    return "\n".join(out)


def screenshots_block(ver, date_en, commit):
    rows = ["| File | What it shows |", "|---|---|"]
    for prefix, cap_en, _cap_fr, _alt_en, _alt_fr in SHOTS:
        rows.append("| `%s-%s.png` | %s |" % (prefix, ver, cap_en.replace("**", "")))
    return (
        "## README set — version %s\n\n"
        "Built from commit `%s` (source version `%s`) and captured with\n"
        "`python3 tools/shots/readme-shots.py all`. Screen size is 1024×768,\n"
        "default account `user`, local date %s.\n\n"
        "%s\n\n"
        "The capture script needs a built ISO (`make`) and QEMU:\n\n"
        "```bash\n"
        "make readme-captures\n"
        "```\n\n"
        "This builds the ISO if needed, takes the captures, then runs\n"
        "`tools/ci/update-readme.py` to update both READMEs, this page, the banners,\n"
        "the social preview and the activity graphs. Choose one session with\n"
        "`python3 tools/shots/readme-shots.py a|b|c|d|e [iso]`.\n"
        % (ver, commit, ver, date_en, "\n".join(rows))
    )


def remove_old_captures(ver):
    removed = []
    for prefix, *_ in SHOTS:
        pat = re.compile(r"^%s-(\d+\.\d+\.\d+)\.png$" % re.escape(prefix))
        for name in sorted(os.listdir(SHOTS_DIR)):
            m = pat.match(name)
            if m and m.group(1) != ver:
                os.remove(os.path.join(SHOTS_DIR, name))
                removed.append(name)
    return removed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--date", default=datetime.date.today().isoformat())
    ap.add_argument("--skip-assets", action="store_true")
    args = ap.parse_args()
    ver = version()
    day = datetime.date.fromisoformat(args.date)
    date_en = "%d %s %d" % (day.day, EN_MONTHS[day.month], day.year)
    date_fr = "%d %s %d" % (day.day, FR_MONTHS[day.month], day.year)
    commit = git_head()

    en_ver = ("**Beta %s** · build %s · [Download the latest ISO]"
              "(https://github.com/cameleonnbss/windclone/releases/latest)"
              % (ver, date_en))
    fr_ver = ("**Bêta %s** · build du %s · [Télécharger la dernière ISO]"
              "(https://github.com/cameleonnbss/windclone/releases/latest)"
              % (ver, date_fr))
    replace_block(os.path.join(ROOT, "README.md"), "version", en_ver)
    replace_block(os.path.join(ROOT, "README.fr.md"), "version", fr_ver)
    replace_block(os.path.join(ROOT, "README.md"), "captures", capture_table(ver, "en"))
    replace_block(os.path.join(ROOT, "README.fr.md"), "captures", capture_table(ver, "fr"))
    replace_block(os.path.join(SHOTS_DIR, "README.md"), "captures",
                  screenshots_block(ver, date_en, commit))

    removed = remove_old_captures(ver)
    if removed:
        print("removed old README captures:", ", ".join(removed))

    if not args.skip_assets:
        subprocess.check_call([sys.executable, os.path.join(ROOT, "tools/ci/readme-assets.py"),
                               "--date", args.date, "--version", ver])
        subprocess.check_call([sys.executable, os.path.join(ROOT, "tools/ci/readme-stats.py")])
    print("README updated for", ver, "on", args.date)


if __name__ == "__main__":
    sys.exit(main())
