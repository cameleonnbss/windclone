#!/usr/bin/env python3
"""Build a WindClone update repository: version.txt + update.wcup.

The package format is described in src/kernel/include/update.h:

    WCUPD1
    version=<new version>
    sha256=<hex sha256 of payload>
    length=<payload bytes>

    <ustar tar payload>

The payload carries the files the boot-time installer (src/kernel/ui/desktop/update.c)
extracts into the persistent store. This tool is used by the CI update
scenario and can seed any static HTTP server (tools/net/wcweb.py).

Usage:
  tools/build/mkupdate.py --version 0.1.447 --outdir /tmp/update-repo
  tools/build/mkupdate.py --version 0.1.447 --outdir DIR --corrupt-hash
SPDX-License-Identifier: MIT
"""
import argparse
import hashlib
import io
import os
import tarfile


def make_payload(version, extra):
    files = {
        "version": (version + "\n").encode(),
        "etc/motd": ("WindClone %s\nMise a jour appliquee au demarrage.\n" % version).encode(),
        "windows/windclone-update.txt": ("WindClone %s\nUpdate package copied to the system disk at boot.\n" % version).encode(),
        "docs/mise-a-jour.txt": ("WindClone %s - paquet de mise a jour.\n" % version).encode(),
        "windows/notes-%s.txt" % version: (
            "Notes de version WindClone %s\n"
            "- Mise a jour WindClone %s livree dans ce paquet.\n"
            "- Ecran Mise a jour Windows, application reelle dans /Windows.\n"
            "- Points de restauration, desinstallation et etat de la distribution.\n"
            % (version, version)).encode(),
    }
    for item in extra or []:
        path, _, content = item.partition("=")
        files[path.lstrip("/")] = content.encode()
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for name in sorted(files):
            data = files[name]
            info = tarfile.TarInfo(name=name)
            info.size = len(data)
            info.mode = 0o644
            info.mtime = 0
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True, help="new version, e.g. 0.1.447")
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--file", action="append", default=[], help="extra file path=content")
    ap.add_argument("--corrupt-hash", action="store_true",
                    help="write a wrong sha256 (negative test: must be rejected)")
    args = ap.parse_args()

    os.makedirs(args.outdir, exist_ok=True)
    payload = make_payload(args.version, args.file)
    digest = hashlib.sha256(payload).hexdigest()
    written_digest = ("0" * 64) if args.corrupt_hash else digest
    pkg = (
        "WCUPD1\n"
        "version=%s\n"
        "sha256=%s\n"
        "length=%d\n"
        "\n" % (args.version, written_digest, len(payload))
    ).encode() + payload
    with open(os.path.join(args.outdir, "version.txt"), "w") as fh:
        fh.write(args.version + "\n")
    with open(os.path.join(args.outdir, "update.wcup"), "wb") as fh:
        fh.write(pkg)
    pkg_digest = hashlib.sha256(pkg).hexdigest()
    with open(os.path.join(args.outdir, "update.wcup.sha256"), "w") as fh:
        fh.write("%s  update.wcup\n" % pkg_digest)
    print("mkupdate: version=%s package=%d bytes payload=%d bytes sha256=%s package_sha256=%s%s" % (
        args.version, len(pkg), len(payload), digest, pkg_digest,
        " (corrupted header hash)" if args.corrupt_hash else ""))


if __name__ == "__main__":
    main()
