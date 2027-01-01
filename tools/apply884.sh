#!/bin/sh
set -eu
rm -f /tmp/lot884.gz /tmp/lot884.patch
for f in tools/rr884_*; do
  [ -f "$f" ] || continue
  base64 -d "$f" >> /tmp/lot884.gz
done
gzip -dc /tmp/lot884.gz > /tmp/lot884.patch
echo "[push884] patch bytes $(wc -c < /tmp/lot884.patch)"
git apply --whitespace=nowarn /tmp/lot884.patch
rm -f tools/rr884_* tools/push884.sh tools/apply884.sh
git add -A
git status --short | head -30
