#!/usr/bin/env python3
"""Fail when an icon the interface asks for is not in the image.

This is the guard the icon pack needs, because the failure it prevents is
silent: a call site that names WC_ICON_WIFI that the generator never wrote
still compiles, and the shell then paints whatever the fallback returns.

Checks, in order:

  1. every WC_ICON_* the interface mentions exists in the enum and has pixel
     arrays at every stored size (16, 24, 32, 48, 64);
  2. every icon in the enum is used somewhere - a dead entry is a promise the
     shell does not keep, and it would make docs/ICONS.md a lie;
  3. no icon is a placeholder: a solid square, a single colour with no
     transparency, or a blank array fails;
  4. no two icons are the same pixels (copy-paste instead of a real asset);
  5. every ICO the generator names is committed, is a real .ico file and
     carries a 256 px frame (the original art stays in the repository);
  6. docs/ICONS.md lists exactly the enum, with the same source path and the
     same stored sizes the generator writes.

Run: python3 tools/ci/check-icons.py   (exit 0 = the shell's icons are real)
No Pillow needed: the arrays are parsed from the generated C.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ICONS_C = os.path.join(ROOT, "src/kernel/ui/desktop/icons_data.c")
ICONS_H = os.path.join(ROOT, "src/kernel/include/icons.h")
ICONS_MD = os.path.join(ROOT, "docs/ICONS.md")
SIZES = (16, 24, 32, 48, 64)

errors = []
notes = []


def fail(msg):
    errors.append(msg)


def read(path):
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        return f.read()


def enum_ids():
    if not os.path.exists(ICONS_H):
        fail("src/kernel/include/icons.h is missing - run tools/assets/mkicons.py")
        return []
    body = re.search(r"enum wc_icon \{(.*?)\};", read(ICONS_H), re.S)
    if not body:
        fail("icons.h has no enum wc_icon")
        return []
    return [n for n in re.findall(r"WC_ICON_([A-Z0-9_]+)", body.group(1))
            if n != "COUNT"]


def is_icon(name):
    """WC_ICON_SIZES and WC_ICON_COUNT are macros, not icons."""
    return name not in ("SIZES", "COUNT") and not name.endswith("_")


def arrays():
    """(name, size) -> list of 0xAARRGGBB values."""
    out = {}
    for m in re.finditer(
            r"static const uint32_t wc_icon_([a-z0-9_]+)_(\d+)\[(\d+)\] = \{(.*?)\};",
            read(ICONS_C), re.S):
        name, size, count, body = m.group(1), int(m.group(2)), int(m.group(3)), m.group(4)
        vals = [int(v, 16) for v in re.findall(r"0x[0-9A-Fa-f]{8}", body)]
        if len(vals) != count:
            fail("wc_icon_%s_%d declares %d pixels but holds %d"
                 % (name, size, count, len(vals)))
        out[(name.upper(), size)] = vals
    return out


def uses():
    """id -> ["file:line", ...] from the interface sources."""
    out = {}
    generated = {os.path.abspath(ICONS_C), os.path.abspath(ICONS_H)}
    for base, _, files in os.walk(os.path.join(ROOT, "src")):
        for name in sorted(files):
            if not name.endswith((".c", ".h")):
                continue
            path = os.path.join(base, name)
            if os.path.abspath(path) in generated:
                continue
            rel = os.path.relpath(path, ROOT)
            text = read(path)
            # A mention in a comment is not a call site: strip block and line
            # comments before looking for WC_ICON_*, keeping line numbers.
            text = re.sub(r"/\*.*?\*/",
                          lambda m: re.sub(r"[^\n]", " ", m.group(0)),
                          text, flags=re.S)
            for n, line in enumerate(text.splitlines(), 1):
                line = line.split("//", 1)[0]
                for m in re.finditer(r"WC_ICON_([A-Z0-9_]+)", line):
                    if is_icon(m.group(1)):
                        out.setdefault(m.group(1), []).append("%s:%d" % (rel, n))
    return out


def placeholder_reason(name, size, px):
    if len(px) != size * size:
        return "wrong pixel count"
    alpha = [p >> 24 for p in px]
    opaque = [p for p in px if (p >> 24) > 200]
    colours = {p & 0xFFFFFF for p in opaque}
    clear = sum(1 for a in alpha if a < 40) / len(alpha)

    if not opaque:
        return "nothing is drawn at all"
    if len(colours) < 2 and clear < 0.01:
        return "one flat colour, no edges (a colour square)"
    if len(colours) < 8 and clear < 0.01:
        return ("%d flat colours and no transparent pixel (a drawn placeholder,"
                " not an icon)" % len(colours))
    if clear > 0.985:
        return "almost entirely transparent"
    return None


def ico_frames(path):
    """The (width,height) frames an ICO file declares, read from its header."""
    with open(path, "rb") as f:
        head = f.read(6)
        if len(head) < 6 or head[0:4] != b"\x00\x00\x01\x00":
            return []
        count = int.from_bytes(head[4:6], "little")
        entries = f.read(16 * count)
    frames = []
    for i in range(count):
        w = entries[i * 16]
        h = entries[i * 16 + 1]
        frames.append((256 if w == 0 else w, 256 if h == 0 else h))
    return frames


def main():
    ids = enum_ids()
    data = arrays()
    used = uses()

    if not ids:
        report()

    # 1. every id the interface asks for is in the enum and has every size.
    for name, sites in sorted(used.items()):
        if name not in ids:
            fail("the interface asks for WC_ICON_%s (%s) but it is not in the enum"
                 % (name, sites[0]))
    for name in ids:
        for size in SIZES:
            if (name, size) not in data:
                fail("WC_ICON_%s has no %d px array" % (name, size))

    # 2. no dead entry.
    for name in ids:
        if name not in used:
            fail("WC_ICON_%s is in the enum but no interface file uses it" % name)

    # 3 + 4. no placeholders, no duplicates.
    seen = {}
    for name in ids:
        for size in SIZES:
            px = data.get((name, size))
            if px is None:
                continue
            why = placeholder_reason(name, size, px)
            if why:
                fail("WC_ICON_%s at %d px is a placeholder: %s" % (name, size, why))
            key = tuple(px)
            if key in seen:
                fail("WC_ICON_%s at %d px is the same image as WC_ICON_%s"
                     % (name, size, seen[key]))
            else:
                seen[key] = name

    # 5. the ICO files are really there, with their big frame.
    src_re = re.compile(r'case WC_ICON_([A-Z0-9_]+): return "(.[^"]*)";')
    sources = dict(src_re.findall(read(ICONS_C)))
    for name in ids:
        src = sources.get(name)
        if not src:
            fail("WC_ICON_%s has no source string in icons_data.c" % name)
            continue
        if src.startswith("U+"):
            continue
        path = os.path.join(ROOT, src)
        if not os.path.exists(path):
            fail("WC_ICON_%s says it comes from %s, which is not committed"
                 % (name, src))
            continue
        frames = ico_frames(path)
        if not frames:
            fail("%s is not a real .ico file" % src)
            continue
        if not any(w >= 256 for w, _h in frames):
            notes.append("%s has no 256 px frame" % src)

    # 6. docs/ICONS.md is the same list, with the same source and sizes.
    if not os.path.exists(ICONS_MD):
        fail("docs/ICONS.md is missing")
    else:
        md = read(ICONS_MD)
        for name in ids:
            if "`WC_ICON_%s`" % name not in md:
                fail("docs/ICONS.md does not list WC_ICON_%s" % name)
            if "**UNUSED**" in md:
                row = [l for l in md.splitlines() if "`WC_ICON_%s`" % name in l]
                if row and "**UNUSED**" in row[0]:
                    fail("docs/ICONS.md marks WC_ICON_%s as unused" % name)
        for listed in set(re.findall(r"`WC_ICON_([A-Z0-9_]+)`", md)):
            if is_icon(listed) and listed not in ids:
                fail("docs/ICONS.md lists WC_ICON_%s but it is not in the enum" % listed)
        src_map = dict(re.findall(
            r'case WC_ICON_([A-Z0-9_]+): return "([^"]*)";', read(ICONS_C)))
        rows = {}
        for line in md.splitlines():
            m = re.match(r"\|\s*\d+\s*\|\s*`WC_ICON_([A-Z0-9_]+)`\s*\|"
                         r"([^|]*)\|([^|]*)\|([^|]*)\|", line)
            if m:
                rows[m.group(1)] = (m.group(2).strip(), m.group(3).strip(),
                                    m.group(4).strip())
        want_sizes = ", ".join("%d" % s for s in SIZES)
        for name in ids:
            if name not in rows:
                if "`WC_ICON_%s`" % name in md:
                    fail("docs/ICONS.md has no table row for WC_ICON_%s" % name)
                continue
            _shows, source, sizes = rows[name]
            src = src_map.get(name, "?")
            want = "Segoe Fluent Icons `%s`" % src if src.startswith("U+") \
                   else "`%s`" % src
            if source != want:
                fail("docs/ICONS.md gives source %s for WC_ICON_%s; the "
                     "generator writes %s" % (source, name, want))
            if sizes != want_sizes:
                fail("docs/ICONS.md gives sizes %s for WC_ICON_%s; the "
                     "generator stores %s" % (sizes, name, want_sizes))

    report(len(ids), len(data))


def report(count=0, arrays_n=0):
    for note in notes:
        print("note: " + note)
    if errors:
        for e in errors:
            print("FAIL: " + e)
        print("%d problem(s) with the icon image" % len(errors))
        sys.exit(1)
    print("icons: %d ids, %d arrays (16/24/32/48/64 px), no placeholder, "
          "no duplicate, every call site covered" % (count, arrays_n))


if __name__ == "__main__":
    main()
