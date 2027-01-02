#!/bin/sh
# WindClone distribution: build the release assets (ISO + update channel),
# write RELEASE.txt and SHA256SUMS, then verify every listed file with
# sha256sum -c before anything is published.
# Usage: tools/ci/release-sums.sh <tag> [iso] [outdir]
#   tag     release tag, e.g. v0.1.908
#   iso     built ISO (default windclone.iso)
#   outdir  destination directory (default dist-release)
set -eu
TAG="${1:?usage: release-sums.sh <tag> [iso] [outdir]}"
ISO="${2:-windclone.iso}"
OUT="${3:-dist-release}"
test -f "$ISO" || { echo "release-sums: missing ISO $ISO" >&2; exit 1; }
UPD_VER="${TAG#v}"
rm -rf "$OUT"
mkdir -p "$OUT"
cp "$ISO" "$OUT/windclone-${TAG}.iso"
python3 tools/build/mkupdate.py --version "$UPD_VER" --outdir "$OUT/update"
cp "$OUT/update/update.wcup" "$OUT/update/update.wcup.sha256" "$OUT/update/version.txt" "$OUT/"
rm -rf "$OUT/update"
(
  cd "$OUT"
  sha256sum "windclone-${TAG}.iso" update.wcup update.wcup.sha256 version.txt > SHA256SUMS
  {
    echo "WindClone ${TAG}"
    echo "Version : ${UPD_VER}"
    echo "Date    : $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo
    echo "Ce qui change"
    echo "-------------"
    echo "- Image ISO amorcable ${TAG} (BIOS et UEFI) : WindClone ${UPD_VER}."
    echo "- Canal de mise a jour : update.wcup, update.wcup.sha256 et version.txt."
    echo "- Empreintes SHA-256 des fichiers publies :"
    sed 's/^/  /' SHA256SUMS
    echo
    echo "Verification : sha256sum -c SHA256SUMS"
  } > RELEASE.txt
  sha256sum "windclone-${TAG}.iso" update.wcup update.wcup.sha256 version.txt RELEASE.txt > SHA256SUMS
  cat SHA256SUMS
  sha256sum -c SHA256SUMS
)
echo "release-sums: $OUT/SHA256SUMS verified ($(wc -l < "$OUT/SHA256SUMS") files)"
