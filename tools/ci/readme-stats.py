#!/usr/bin/env python3
"""Generate static README activity graphs from the repository itself.

Writes two dark theme SVGs into docs/:

  docs/activity-commits.svg    commits per month over the last 6 months
  docs/activity-languages.svg  source bytes by language family

The numbers come from `git log` and the tracked files, so they are real and do
not depend on an external stats service. Rerun after notable changes:

    python3 tools/ci/readme-stats.py
"""
import base64
import collections
import datetime
import html
import os
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "docs")

BG = "#ffffff"
PANEL = "#f3f8ff"
BORDER = "#0078d4"
TEXT = "#0b2545"
MUTED = "#4b6784"
BLUE = "#0078d4"
BLUE_DARK = "#005a9e"
BLUE_LIGHT = "#4cc2ff"

FONT = "Selawik, DejaVu Sans, sans-serif"
SELAWIK = os.path.join(ROOT, "resources", "fonts", "selawk.ttf")
with open(SELAWIK, "rb") as _fh:
    _FONT_B64 = base64.b64encode(_fh.read()).decode("ascii")


def git(*args):
    return subprocess.check_output(["git"] + list(args), cwd=ROOT).decode("utf-8", "replace")


def commits_by_month():
    dates = [d for d in git("log", "--format=%ad", "--date=format:%Y-%m").split() if d]
    counts = collections.Counter(dates)
    if not dates:
        return []
    latest = max(dates)
    y, m = [int(x) for x in latest.split("-")]
    months = []
    for _ in range(6):
        months.append("%04d-%02d" % (y, m))
        m -= 1
        if m == 0:
            m = 12
            y -= 1
    months.reverse()
    return [(month, counts.get(month, 0)) for month in months], len(dates)


def languages():
    labels = {
        "C": {"C"},
        "C++": {"C++"},
        "Rust": {"Rust"},
        "Assembly": {"Assembly"},
        "HTML/CSS/JS": {"HTML/CSS/JS"},
        "Java": {"Java"},
        "Python / MicroPython": {"Python"},
        "Shell / Make / other": {"Shell"},
    }
    ext_map = {
        ".c": "C", ".h": "C", ".inc": "C",
        ".cpp": "C++", ".hpp": "C++", ".cc": "C++",
        ".rs": "Rust",
        ".asm": "Assembly", ".s": "Assembly", ".S": "Assembly",
        ".html": "HTML/CSS/JS", ".htm": "HTML/CSS/JS", ".css": "HTML/CSS/JS", ".js": "HTML/CSS/JS",
        ".java": "Java",
        ".py": "Python",
        ".sh": "Shell", ".bat": "Shell", ".ld": "Shell", ".conf": "Shell", ".mk": "Shell",
    }
    skip_roots = ("captures/", "docs/", "vendor/", "resources/", "limine/", ".github/")
    sizes = collections.Counter()
    files = git("ls-files").splitlines()
    counted = 0
    for path in files:
        if path.startswith(skip_roots):
            continue
        base = os.path.basename(path)
        ext = os.path.splitext(path)[1]
        key = ext_map.get(ext)
        if key is None and base == "Makefile":
            key = "Shell"
        if key is None:
            continue
        full = os.path.join(ROOT, path)
        try:
            sizes[key] += os.path.getsize(full)
            counted += 1
        except OSError:
            pass
    ordered = []
    for label, keys in labels.items():
        total = sum(sizes[k] for k in keys)
        if total:
            ordered.append((label, total))
    ordered.sort(key=lambda item: item[1], reverse=True)
    return ordered, counted


def human(n):
    if n >= 1024 * 1024:
        return "%.1f MiB" % (n / (1024.0 * 1024.0))
    if n >= 1024:
        return "%.0f KiB" % (n / 1024.0)
    return "%d B" % n


def svg_header(width, height, title, subtitle):
    return [
        '<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d" role="img" aria-label="%s">'
        % (width, height, width, height, html.escape(title)),
        '<defs><style>@font-face{font-family:\'Selawik\';src:url(data:font/ttf;base64,%s) format(\'truetype\');}</style></defs>' % _FONT_B64,
        '<rect width="%d" height="%d" rx="14" fill="%s"/>' % (width, height, BG),
        '<rect x="1" y="1" width="%d" height="%d" rx="13" fill="none" stroke="%s" stroke-opacity="0.45" stroke-width="2"/>'
        % (width - 2, height - 2, BORDER),
        '<text x="24" y="34" font-family="%s" font-size="18" font-weight="700" fill="%s">%s</text>'
        % (FONT, TEXT, html.escape(title)),
        '<text x="24" y="55" font-family="%s" font-size="12" fill="%s">%s</text>'
        % (FONT, MUTED, html.escape(subtitle)),
    ]


def commits_svg():
    data, total = commits_by_month()
    width, height = 720, 260
    parts = svg_header(width, height, "Commit activity", "Commits per month over the last 6 months · %d commits in the repository" % total)
    maxv = max(v for _, v in data) or 1
    left, right, top, bottom = 56, 24, 86, 58
    plot_w = width - left - right
    plot_h = height - top - bottom
    parts.append('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="%s" stroke-opacity="0.4"/>'
                 % (left, top + plot_h, width - right, top + plot_h, MUTED))
    step = plot_w / float(len(data))
    bar_w = step * 0.52
    for i, (month, value) in enumerate(data):
        cx = left + step * (i + 0.5)
        h = plot_h * (value / float(maxv))
        y = top + plot_h - h
        color = BLUE_LIGHT if i == len(data) - 1 else BLUE
        parts.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="4" fill="%s"/>'
                     % (cx - bar_w / 2, y, bar_w, max(h, 1.5), color))
        parts.append('<text x="%.1f" y="%.1f" text-anchor="middle" font-family="%s" font-size="12" font-weight="700" fill="%s">%d</text>'
                     % (cx, y - 7, FONT, TEXT, value))
        parts.append('<text x="%.1f" y="%d" text-anchor="middle" font-family="%s" font-size="12" fill="%s">%s</text>'
                     % (cx, height - 30, FONT, MUTED, month))
    parts.append('<text x="%d" y="%d" text-anchor="end" font-family="%s" font-size="11" fill="%s">generated from git history</text>'
                 % (width - 24, height - 12, FONT, MUTED))
    parts.append("</svg>")
    return "\n".join(parts) + "\n"


def languages_svg():
    data, counted = languages()
    width, height = 760, 300
    total_bytes = sum(v for _, v in data) or 1
    parts = svg_header(width, height, "Languages in the source tree",
                       "Source bytes, excluding captures, docs, vendor and binary resources")
    left, right, top, row_h = 168, 140, 82, 24
    plot_w = width - left - right
    maxv = max(v for _, v in data) or 1
    for i, (label, n) in enumerate(data[:8]):
        y = top + i * row_h
        w = max(2.0, plot_w * (n / float(maxv)))
        pct = 100.0 * n / total_bytes
        parts.append('<text x="%d" y="%d" text-anchor="end" font-family="%s" font-size="12" fill="%s">%s</text>'
                     % (left - 10, y + 13, FONT, TEXT, html.escape(label)))
        parts.append('<rect x="%d" y="%d" width="%.1f" height="14" rx="4" fill="%s" fill-opacity="0.18"/>'
                     % (left, y, plot_w, BLUE))
        parts.append('<rect x="%d" y="%d" width="%.1f" height="14" rx="4" fill="%s"/>'
                     % (left, y, w, BLUE_LIGHT if i == 0 else BLUE))
        parts.append('<text x="%d" y="%d" font-family="%s" font-size="11" fill="%s">%.1f%% · %s</text>'
                     % (left + plot_w + 8, y + 12, FONT, MUTED, pct, human(n)))
    parts.append('<text x="%d" y="%d" text-anchor="end" font-family="%s" font-size="11" fill="%s">%d source files measured</text>'
                 % (width - 24, height - 12, FONT, MUTED, counted))
    parts.append("</svg>")
    return "\n".join(parts) + "\n"


def main():
    os.makedirs(OUT, exist_ok=True)
    with open(os.path.join(OUT, "activity-commits.svg"), "w", encoding="utf-8") as fh:
        fh.write(commits_svg())
    with open(os.path.join(OUT, "activity-languages.svg"), "w", encoding="utf-8") as fh:
        fh.write(languages_svg())
    print("wrote docs/activity-commits.svg and docs/activity-languages.svg")


if __name__ == "__main__":
    main()
