#!/bin/sh
set -eu
rm -f /tmp/lot884.gz /tmp/lot884.patch
for f in tools/rr884_*; do
  [ -f "$f" ] || continue
  base64 -d "$f" >> /tmp/lot884.gz
done
gzip -dc /tmp/lot884.gz > /tmp/lot884.patch
echo "[push884] patch bytes $(wc -c < /tmp/lot884.patch)"
git apply --whitespace=nowarn --exclude=docs/dev/COORDINATION.md /tmp/lot884.patch
grep -q "Lot noyau 0.1.884" docs/dev/COORDINATION.md || cat >> docs/dev/COORDINATION.md <<'ROW884'
| 2027-01-01 | Buffy (noyau) | Lot noyau 0.1.884 — issue #296 (base main 0.1.883 `3b816ee`, branche `freebuff/noyau-0.1.884`) : ordonnanceur equitable au tick (`wc_sched::peer_preempts` / `sched_peer_preempts`, preemption d'un pair de meme niveau des que son vruntime est <= au courant, fin de la derive d'un quantum dans `multitask`), memoire protegee entre processus prouvee (`/bin/memvictim` + `/bin/memattack own|wild` dans `memisol`), signaux reels (`SIGCHLD` envoye par `wake_parent` a chaque mort d'enfant, `/bin/sigproof` dans `killclean` : codes wait 42/7, SIGTERM defaut -15 et handler, SIGINT handler et defaut -2, Ctrl+C 20 cycles sans fuite), `fetch-limine.sh` robuste (5 tentatives, backoff, 3 sources, validation gzip/tar/fichiers, copie etagee non destructive) sans toucher `build.yml` ni le job `iso`. Docs UNIX/COORDINATION, version 0.1.884. | `src/kernel/sched/proc.c`, `sched.c`, `src/kernel/include/sched.h`, `src/kernel/rust/wc_sched.rs`, `src/user/{memvictim.c,memattack.c,sigproof.c}`, `Makefile`, `tools/build/{mkinitrd.sh,fetch-limine.sh}`, `tools/qemu/qemu-desktop.py`, `src/kernel/include/version.h`, `docs/{system/UNIX.md,dev/COORDINATION.md}` | 0.1.884 | build/ISO rc=0 ; `wc_sched_test` 5/5 ; QEMU `memisol` rc=0 (memprot : attaquant tue -11 a 0x12000000, victime intacte), `killclean` rc=0 (sigproof ALL OK, 20 Ctrl+C sans fuite), `multitask` rc=0 deux fois (9/9 puis 30/30 ticks) ; workflows noyau/jeux a verifier sur la PR | freebuff/noyau-0.1.884 |
ROW884
rm -f tools/rr884_* tools/push884.sh tools/apply884.sh
git add -A
git status --short | head -30
