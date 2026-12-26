#!/bin/mpy
# WindClone /bin/findpkg: search Python packages/modules installed under /lib.
#   /bin/findpkg PATTERN [DIR]
# PATTERN is a substring or a * / ? wildcard matched against module names
# (file name without .py) and paths. Default DIR is /lib/python.
# Also matches a word in the module's leading comments/docstring.
import sys
import os


def wildcard_match(pattern, text):
    pi = 0
    ti = 0
    star = -1
    mark = 0
    while ti < len(text):
        if pi < len(pattern) and (pattern[pi] == "?" or pattern[pi] == text[ti]):
            pi += 1
            ti += 1
        elif pi < len(pattern) and pattern[pi] == "*":
            star = pi
            pi += 1
            mark = ti
        elif star >= 0:
            pi = star + 1
            mark += 1
            ti = mark
        else:
            return False
    while pi < len(pattern) and pattern[pi] == "*":
        pi += 1
    return pi == len(pattern)


def matches(pattern, text):
    if "*" in pattern or "?" in pattern:
        return wildcard_match(pattern, text)
    return pattern in text


def module_info(path):
    desc = ""
    try:
        f = open(path)
        for _ in range(6):
            line = f.readline()
            if not line:
                break
            s = line.strip()
            if s.startswith("#") and len(s) > 1:
                body = s.lstrip("#").strip()
                if body and not body.startswith("/bin/"):
                    desc = body
                    break
        f.close()
    except OSError:
        pass
    return desc


def scan(directory, pattern, out, depth=0):
    if depth > 6:
        return
    try:
        names = os.listdir(directory)
    except OSError:
        return
    names.sort()
    for name in names:
        if not name:
            continue
        path = directory.rstrip("/") + "/" + name
        try:
            st = os.stat(path)
        except OSError:
            continue
        isdir = st[3] == 1 or (st[0] & 0o40000) != 0
        if isdir:
            scan(path, pattern, out, depth + 1)
            continue
        if not name.endswith(".py"):
            continue
        mod = name[:-3]
        matched = matches(pattern, mod) or matches(pattern, path) or matches(pattern, name)
        desc = module_info(path)
        if not matched and desc and matches(pattern, desc):
            matched = True
        if matched:
            out.append((path, st[1]))
            if desc:
                print(path, "-", desc)
            else:
                print(path)


def main():
    if len(sys.argv) < 2:
        print("usage: findpkg PATTERN [DIR]")
        sys.exit(2)
    pattern = sys.argv[1]
    directory = sys.argv[2] if len(sys.argv) > 2 else "/lib/python"
    found = []
    scan(directory, pattern, found)
    print("findpkg:", len(found), "match(es) for", pattern, "in", directory)
    if not found:
        sys.exit(1)
    names = []
    for path, _size in found:
        names.append(path.split("/")[-1])
    names.sort()
    print("PYTEST findpkg:", len(found), " ".join(names))


main()
