#!/bin/sh
set -eu
rm -f /tmp/lot884.b64 /tmp/lot884.patch
for f in tools/rr884_*; do
  [ -f "$f" ] || continue
  base64 -d "$f" >> /tmp/lot884.b64
done
base64 -d /tmp/lot884.b64 | gzip -dc > /tmp/lot884.patch
echo "[push884] patch bytes $(wc -c < /tmp/lot884.patch)"
git apply --whitespace=nowarn /tmp/lot884.patch
rm -f tools/rr884_* tools/push884.sh
git add -A
git -c user.name=cameleonnbss -c user.email=cameleonnbss@users.noreply.github.com commit -q -m "Noyau 0.1.884 : ordonnanceur equitable, memoire protegee, signaux, Limine robuste (#296)" -m "Ordonnanceur : preemption d'un pair de meme niveau des que son vruntime est <= au courant (wc_sched::peer_preempts), fin de la derive d'un quantum dans multitask.
Memoire : preuve croisee memvictim/memattack (page 0x12000000 privee, ecriture sauvage tuee -11, victime intacte).
Signaux : SIGCHLD envoye par wake_parent, sigproof (wait 42/7, SIGTERM -15, SIGINT -2, handlers reels), Ctrl+C 20 cycles sans fuite.
Limine : fetch-limine.sh retente (5 tentatives, backoff, 3 sources), valide gzip/tar/fichiers et ne remplace limine/ qu'apres verification.
COORDINATION #296
Co-authored-by: Claude <noreply@anthropic.com>
Co-Authored-By: Freebuff <noreply@freebuff.com>"
git push origin HEAD:freebuff/noyau-0.1.884
