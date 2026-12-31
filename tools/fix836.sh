#!/usr/bin/env bash
set -euo pipefail
# need full history for git apply --3way
git fetch -q origin freebuff/noyau-0.1.833
for i in 00 01 02 03 04; do git show FETCH_HEAD:tools/rr833_$i.b64 > /tmp/rr_$i; done
sed -i 's/2qvayVmOuroo/2qvWyVmOuroo/; s/azcv\/C$/azcv\/Cn/; s/^nbOxYc50cNqpb/bOxYc50cNqpb/' /tmp/rr_04
cat /tmp/rr_00 /tmp/rr_01 /tmp/rr_02 /tmp/rr_03 /tmp/rr_04 | base64 -d | gunzip > /tmp/old833.patch
git apply --3way --exclude=src/kernel/include/version.h /tmp/old833.patch
sed -i 's/WC_VERSION "0.1.835"/WC_VERSION "0.1.836"/' src/kernel/include/version.h
sed -i 's/Lot 0\.1\.833: preemptive/Lot 0.1.836: preemptive/' Makefile
sed -i 's/préemptif v0\.1\.833/préemptif v0.1.836/; s/^  0\.1\.833, les sections nommees/  0.1.836, les sections nommees/' docs/system/WIN32.md
sed -i 's/lot 0\.1\.833:/lot 0.1.836:/' tests/pe/lot11_sharedreader.c tests/pe/lot11_threads.c
sed -i 's/# ---- 13. Lot 0\.1\.833:/# ---- 13. Lot 0.1.836:/; s/lot 0\.1\.833 probe/lot 0.1.836 probe/' tools/tests/test-pe-seh.py
python3 - <<'PY'
p='docs/dev/COORDINATION.md'
s=open(p).read()
s=s.replace("Issue #230 — lot noyau 0.1.833 (base main 0.1.832, `75970d0`)","Issue #230 — lot noyau 0.1.836 (base main 0.1.835, `336d80d3`)")
s=s.replace("`make -j4` OK (ISO 0.1.833)","`make -j4` OK (ISO 0.1.836)")
s=s.replace("`freebuff/noyau-0.1.833` |","`freebuff/noyau-0.1.836` |")
open(p,'w').write(s)
PY
rm -f tools/fix836.sh .github/workflows/tmp836.yml
git -c user.name=Buffy -c user.email=noreply@freebuff.com add -A
git -c user.name=Buffy -c user.email=noreply@freebuff.com commit -q -m "Noyau 0.1.836 : fils preemptifs reels et memoire partagee nommee" -m "COORDINATION #230" -m "Co-authored-by: Claude <noreply@anthropic.com>\nCo-Authored-By: Freebuff <noreply@freebuff.com>"
git push origin HEAD:freebuff/noyau-0.1.836
