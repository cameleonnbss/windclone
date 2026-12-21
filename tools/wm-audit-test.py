#!/usr/bin/env python3
"""Audit the window manager features announced in v0.1.307.

Reads the serial log produced by a QEMU run (/tmp/wc-wm.log by default,
or the path given as argv[1]) and reports OK/KO for each announced feature.
The script is intentionally non-blocking: it never returns a non-zero exit
code, so it can be added to CI without gating the build.
"""
import sys

LOG = sys.argv[1] if len(sys.argv) > 1 else "/tmp/wc-wm.log"

try:
    with open(LOG, "rb") as f:
        txt = f.read().decode("latin-1", "replace")
except FileNotFoundError:
    txt = ""

checks = [
    ("desktop: icon moved", "wm: desktop icon moved" in txt),
    ("desktop: layout saved", "desktop: layout saved" in txt),
    ("desktop: icons aligned", "desktop: icons aligned" in txt),
    ("explorer: nav pane", "explorer: nav pane select" in txt),
    ("explorer: breadcrumb", "explorer: breadcrumb" in txt),
    ("explorer: back", "explorer: back" in txt),
    ("explorer: forward", "explorer: forward" in txt),
    ("explorer: up", "explorer: up" in txt),
    ("taskbar: thumbnail show", "wm: thumbnail show" in txt),
    ("taskbar: thumbnail hide", "wm: thumbnail hide" in txt),
    ("taskbar: task button menu", "wm: task button menu" in txt),
    ("start: list apps", "start: list" in txt and "apps" in txt),
    ("start: search", "start: search" in txt),
    ("start: launch", "start: launch" in txt),
    ("start: pin", "start: pin" in txt),
    ("start: unpin", "start: unpin" in txt),
    ("trash: moved", "trash: moved" in txt),
    ("trash: restored", "trash: restored" in txt),
    ("trash: emptied", "trash: emptied" in txt),
    ("explorer: drag", "explorer: drag" in txt),
    ("explorer: drop move", "explorer: drop move" in txt),
    ("explorer: drop copy", "explorer: drop copy" in txt),
    ("props: file", "props: file" in txt),
    ("props: drive", "props: drive" in txt),
    ("resize: start", "wm: resize start" in txt),
    ("resize: end", "wm: resize end" in txt),
    ("hotkey: win-e", "wm: hotkey win-e" in txt),
    ("hotkey: win-r", "wm: hotkey win-r" in txt),
    ("hotkey: win-d", "wm: hotkey win-d" in txt),
    ("hotkey: alt-f4", "wm: hotkey alt-f4" in txt),
    ("hotkey: ctrl-esc", "wm: hotkey ctrl-esc" in txt),
    ("control: page affichage", "control: page affichage" in txt),
    ("control: page dateheure", "control: page dateheure" in txt),
    ("control: page comptes", "control: page comptes" in txt),
    ("uac: prompt", "uac: prompt" in txt),
    ("uac: accepted", "uac: accepted" in txt),
    ("uac: denied", "uac: denied" in txt),
    ("tray: net", "wm: tray net" in txt),
    ("tray: volume", "wm: tray volume" in txt),
    ("notifications stacked", "wm: notifications stacked" in txt),
    ("lock: locked", "wm: locked" in txt),
    ("lock: unlocked", "wm: unlocked" in txt),
    ("run: history", "run: history" in txt),
    ("run: complete", "run: complete" in txt),
]

ok = 0
ko = 0
for name, passed in checks:
    if passed:
        print("OK   " + name)
        ok += 1
    else:
        print("KO   " + name)
        ko += 1

print("")
print("Bilan: %d OK, %d KO (sur %d)" % (ok, ko, len(checks)))
# non-blocking
sys.exit(0)
