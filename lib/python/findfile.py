#!/bin/mpy
# WindClone /bin/findfile: recursive file search utility.
#
#   /bin/findfile PATTERN [START_DIR]
#       search file and directory names; PATTERN is a substring, or a
#       wildcard pattern with * and ?.
#   /bin/findfile -c TEXT [START_DIR]
#       search regular files whose contents contain TEXT.
#
# Uses the WindClone os module (listdir/stat) and open() on MicroPython.
import sys
import os

SKIP = ("/proc", "/sys", "/dev", "/net")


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


def name_matches(pattern, name):
    if "*" in pattern or "?" in pattern:
        return wildcard_match(pattern, name)
    return pattern in name


def join_path(directory, name):
    if directory == "/" or directory == "":
        return "/" + name
    return directory.rstrip("/") + "/" + name


def walk(directory, pattern, content, matches, depth=0):
    if depth > 12:
        return
    try:
        names = os.listdir(directory)
    except OSError:
        return
    names.sort()
    for name in names:
        if name == "":
            continue
        path = join_path(directory, name)
        if path in SKIP:
            continue
        try:
            st = os.stat(path)
        except OSError:
            continue
        isdir = st[3] == 1 or (st[0] & 0o40000) != 0
        if isdir:
            if content is None and name_matches(pattern, name):
                matches.append(path + "/")
                print(path + "/")
            walk(path, pattern, content, matches, depth + 1)
        else:
            if content is None:
                if name_matches(pattern, name):
                    matches.append(path)
                    print(path)
            else:
                try:
                    handle = open(path, "rb")
                    text = handle.read()
                    handle.close()
                except OSError:
                    continue
                if content in text:
                    matches.append(path)
                    print(path)


def main():
    args = sys.argv
    content = None
    if len(args) >= 2 and args[1] == "-c":
        if len(args) < 3:
            print("usage: findfile -c TEXT [START_DIR]")
            sys.exit(2)
        content = args[2]
        start = args[3] if len(args) > 3 else "/"
        label = "text '" + content + "'"
    else:
        if len(args) < 2:
            print("usage: findfile PATTERN [START_DIR]")
            print("       findfile -c TEXT [START_DIR]")
            sys.exit(2)
        pattern = args[1]
        start = args[2] if len(args) > 2 else "/"
        label = pattern
    if start.rstrip("/") == "":
        start = "/"
    matches = []
    walk(start, args[1] if content is None else None, content, matches)
    print("findfile:", len(matches), "match(es) for", label, "in", start)
    print("PYTEST findfile:", content is None, len(matches))
    if len(matches) == 0:
        sys.exit(1)


main()
