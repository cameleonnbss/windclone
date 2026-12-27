#!/usr/bin/env python3
"""WindClone — build the .wcpkg repositories.

Compiles the freestanding package programs under packages/src/ for WindClone
(ELF64 at 0x400000, the same flags as userland) and writes two repositories:

  packages/repo/          online winget repository (packages install bin/...)
  rootfs/var/lib/apt/repo local apt repository (packages install usr/bin/...)

Each .wcpkg is a plain text file (see docs/packages/WCPKG.md); the index lists
name, version, size, SHA-256 of the whole .wcpkg and its filename.

Usage: python3 tools/packages/build-repo.py
SPDX-License-Identifier: MIT
"""
import base64
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CC = os.environ.get("CC") or shutil.which("gcc") or "gcc"
CFLAGS = [
    "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
    "-ffreestanding", "-fno-pic", "-fno-pie", "-mno-red-zone",
    "-mno-sse", "-mno-sse2", "-mno-avx", "-mno-mmx", "-mno-80387", "-msoft-float",
    "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-builtin",
    "-Isrc/kernel/include", "-Isrc/user", "-Isrc",
]
LDFLAGS = [
    "-T", "linkers/user.ld", "-nostdlib", "-static", "-no-pie",
    "-z", "max-page-size=0x1000", "-z", "noexecstack",
    "-Wl,--build-id=none", "-Wl,-s",
]


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


def base64_lines(data):
    text = base64.b64encode(data).decode("ascii")
    return "\n".join(text[i:i + 76] for i in range(0, len(text), 76))


def make_wcpkg(name, version, description, license_name, maintainer, files):
    """files: list of (install_path, mode_int, bytes)."""
    parts = [
        "wcpkg-v1\n",
        "name: %s\n" % name,
        "version: %s\n" % version,
        "description: %s\n" % description,
        "license: %s\n" % license_name,
        "maintainer: %s\n" % maintainer,
    ]
    for path, mode, data in files:
        parts.append("file: %s %04o %d %s\n" % (path, mode, len(data), sha256_hex(data)))
        parts.append(base64_lines(data) + "\n")
        parts.append("endfile\n")
    parts.append("endpkg\n")
    return "".join(parts).encode("ascii")


def compile_prog(src, out):
    cmd = [CC] + CFLAGS + [src, "-o", out] + LDFLAGS
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write("compile failed: %s\n%s%s\n" % (" ".join(cmd), r.stdout, r.stderr))
        raise SystemExit(1)
    with open(out, "rb") as fh:
        return fh.read()


def write_repo(repo_dir, repo_name, entries):
    """entries: list of dicts name/version/description/file/data."""
    os.makedirs(repo_dir, exist_ok=True)
    lines = ["wcpkg-index-v1\n", "repo: %s\n" % repo_name]
    for e in entries:
        data = e["data"]
        filename = e["filename"]
        with open(os.path.join(repo_dir, filename), "wb") as fh:
            fh.write(data)
        lines.append("%s %s %d %s %s %s\n" % (
            e["name"], e["version"], len(data), sha256_hex(data),
            filename, e["description"]))
    with open(os.path.join(repo_dir, "index"), "w", encoding="ascii", newline="\n") as fh:
        fh.write("".join(lines))
    for e in entries:
        print("wcpkg repo %s: %s %s (%d bytes, %s)" % (
            repo_name, e["name"], e["version"], len(e["data"]), e["filename"]))


def main():
    tmp = tempfile.mkdtemp(prefix="wcpkg-build-")
    try:
        wed = compile_prog("packages/src/wed.c", os.path.join(tmp, "wed"))
        wguess = compile_prog("packages/src/wguess.c", os.path.join(tmp, "wguess"))
        wtool = compile_prog("packages/src/wtool.c", os.path.join(tmp, "wtool"))
        whello = compile_prog("packages/src/whello.c", os.path.join(tmp, "whello"))

        winget_repo = [
            {
                "name": "editor",
                "version": "1.0.0",
                "description": "Editeur de texte Windle (wed)",
                "filename": "wed.wcpkg",
                "data": make_wcpkg("editor", "1.0.0", "Editeur de texte Windle (wed)",
                                   "MIT", "WindClone", [("bin/wed", 0o755, wed)]),
            },
            {
                "name": "game",
                "version": "1.0.0",
                "description": "Jeu de devinette Windle (wguess)",
                "filename": "wguess.wcpkg",
                "data": make_wcpkg("game", "1.0.0", "Jeu de devinette Windle (wguess)",
                                   "MIT", "WindClone", [("bin/wguess", 0o755, wguess)]),
            },
            {
                "name": "tool",
                "version": "1.0.0",
                "description": "Outil empreinte SHA-256 et comptage (wtool)",
                "filename": "wtool.wcpkg",
                "data": make_wcpkg("tool", "1.0.0", "Outil empreinte SHA-256 et comptage (wtool)",
                                   "MIT", "WindClone", [("bin/wtool", 0o755, wtool)]),
            },
        ]
        write_repo(os.path.join(ROOT, "packages", "repo"), "windclone-main", winget_repo)

        apt_repo = [
            {
                "name": "hello",
                "version": "1.0.0",
                "description": "Outil de salutation WindClone",
                "filename": "hello.wcpkg",
                "data": make_wcpkg("hello", "1.0.0", "Outil de salutation WindClone",
                                   "MIT", "WindClone", [("usr/bin/whello", 0o755, whello)]),
            },
            {
                "name": "wtool",
                "version": "1.0.0",
                "description": "Outil empreinte SHA-256 et comptage",
                "filename": "wtool.wcpkg",
                "data": make_wcpkg("wtool", "1.0.0", "Outil empreinte SHA-256 et comptage",
                                   "MIT", "WindClone", [("usr/bin/wtool", 0o755, wtool)]),
            },
        ]
        write_repo(os.path.join(ROOT, "rootfs", "var", "lib", "apt", "repo"),
                   "windclone-apt", apt_repo)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
