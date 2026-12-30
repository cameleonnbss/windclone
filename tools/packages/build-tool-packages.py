#!/usr/bin/env python3
"""WindClone - build the example .wcpkg for each Unix tool (0.1.804).

Each package installs a small shell script under usr/share/wcpkg-examples/
that runs the tool on a fixed sample.  The packages are pure text and are
added to the local repository rootfs/var/lib/pkg/repo/index.

Usage: python3 tools/packages/build-tool-packages.py
SPDX-License-Identifier: MIT
"""
import base64
import hashlib
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
REPO = os.path.join(ROOT, "rootfs", "var", "lib", "pkg", "repo")

TOOLS = [
    ("sort", "trier des lignes",
     "printf 'b\\na\\n' | sort"),
    ("cut", "couper des colonnes",
     "printf 'a:b:c\\n' | cut -d: -f2"),
    ("uniq", "compter les doublons",
     "printf 'a\\na\\nb\\n' | uniq -c"),
    ("tr", "transformer des caracteres",
     "printf 'abc\\n' | tr a-z A-Z"),
    ("paste", "coller deux fichiers",
     "a=/tmp/wc_paste_a.$$; b=/tmp/wc_paste_b.$$; "
     "printf '1\\n2\\n' > $a; printf 'a\\nb\\n' > $b; "
     "paste -d: $a $b; rm -f $a $b"),
    ("nl", "numeroter des lignes",
     "printf 'a\\nb\\n' | nl"),
    ("od", "afficher en hexadecimal",
     "printf 'ABC' | od -An -tx1"),
    ("xxd", "afficher en hexadecimal",
     "printf 'ABC' | xxd -p"),
    ("base64", "encoder en base64",
     "printf 'hello' | base64"),
    ("mktemp", "creer un fichier temporaire",
     "f=$(mktemp /tmp/wc_example.XXXXXX) && echo $f && rm -f $f"),
    ("timeout", "limiter la duree d'une commande",
     "timeout 2 echo ok"),
    ("xargs", "construire une commande",
     "printf 'a b c\\n' | xargs -n 1 echo"),
    ("env", "lancer avec un environnement vide",
     "env -i A=1 env"),
    ("nice", "lancer avec une niceness",
     "nice -n 5 echo nice"),
]


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


def base64_lines(data):
    text = base64.b64encode(data).decode("ascii")
    return "\n".join(text[i:i + 76] for i in range(0, len(text), 76))


def make_wcpkg(name, version, description, files):
    parts = [
        "wcpkg-v1\n",
        "name: %s\n" % name,
        "version: %s\n" % version,
        "description: %s\n" % description,
        "license: MIT\n",
        "maintainer: WindClone\n",
    ]
    for path, mode, data in files:
        parts.append("file: %s %04o %d %s\n" % (path, mode, len(data),
                                                sha256_hex(data)))
        parts.append(base64_lines(data) + "\n")
        parts.append("endfile\n")
    parts.append("endpkg\n")
    return "".join(parts).encode("ascii")


def main():
    os.makedirs(REPO, exist_ok=True)
    index_path = os.path.join(REPO, "index")
    existing = []
    if os.path.exists(index_path):
        with open(index_path, "r", encoding="ascii") as fh:
            lines = fh.read().splitlines()
        for line in lines:
            if not line or line.startswith("wcpkg-index-v1") or line.startswith("repo:"):
                continue
            if line.split()[0].endswith("-example"):
                continue
            existing.append(line)
    entries = []
    for tool, what, body in TOOLS:
        name = "%s-example" % tool
        desc = "Exemple wcpkg : %s" % what
        script = ("#!/bin/sh\n# Exemple wcpkg : %s\n%s\n" % (tool, body)).encode("ascii")
        path = "usr/share/wcpkg-examples/%s.sh" % tool
        data = make_wcpkg(name, "1.0.0", desc, [(path, 0o755, script)])
        filename = "%s.wcpkg" % name
        with open(os.path.join(REPO, filename), "wb") as fh:
            fh.write(data)
        entries.append("%s 1.0.0 %d %s %s %s" % (
            name, len(data), sha256_hex(data), filename, desc))
    with open(index_path, "w", encoding="ascii", newline="\n") as fh:
        fh.write("wcpkg-index-v1\n")
        fh.write("repo: windclone-local\n")
        for line in existing + entries:
            fh.write(line + "\n")
    for line in entries:
        print("wcpkg repo windclone-local: " + line)


if __name__ == "__main__":
    main()
