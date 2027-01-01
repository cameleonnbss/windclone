# Commandes Linux supplementaires WindClone (lot 0.1.897, issue #90)

Mise a jour : 2027-01-01, lot 0.1.897 (base main 0.1.896 `aa3b4547`,
branche `freebuff/linuxcmds-897`).

## Ce que couvre le lot

Les commandes demandees par l'issue #90 sont livrees dans `/bin` et
verifiees en QEMU dans un scenario dedie `linuxcmds` :
`xxd`, `base64`, `nl`, `tac`, `rev`, `cmp`, `cksum`, `sha1sum`, `cal`,
`nohup`, `patch`, `sort -h`, `wc -l -w -c`, `uniq -c`, `tar`, `gzip`,
`gunzip`, `date`, `sleep`, `timeout`, `which`, `file`, `stat`, `ln`,
`chmod` (octal et symbolique), `dd`, `tr`, `cut`, `tee`, `xargs`, `diff`.

- `chmod -R` symbolique : le mode est maintenant evalue pour chaque entree
  par rapport a son propre mode (et a son type pour `X`), comme POSIX.
  Avant, `chmod -R u+x dir` calculait le mode sur le repertoire
  (`755`) puis l'appliquait tel quel aux fichiers : un fichier `644`
  devenait `755` au lieu de `744`.
- Scenario QEMU dedie : `rootfs/tmp/linuxcmds.sh` (49 controles
  `linuxcmds: ... ok`, marqueur final `linuxcmds: ALL OK (49 checks)`),
  lance par `python3 tools/tests/linuxcmds-test.py windclone.iso` qui
  reutilise le harnais PS/2 de `tools/qemu/qemu-desktop.py`
  (`run_unix770_scenario`). Le script est execute par le vrai `/bin/sh`
  depuis le terminal du bureau.

## Preuve QEMU reelle

Sur l'ISO 0.1.896 (avant le correctif `chmod.c`), le scenario echouait :

```
linuxcmds: chmod_rec_dir ok
linuxcmds: chmod_rec_file FAIL got=[755] want=[744]
linuxcmds: chmod_rec_nested FAIL got=[755] want=[744]
linuxcmds: 2 FAILURES (47 checks ok)
```

Apres le correctif, sur l'ISO 0.1.897 reconstruite :

```
linuxcmds: ALL OK (49 checks)
shell: sh exited with 0
```

- `make -j2` : rc=0, ISO `windclone-0.1.897.iso` construite.
- `make test-cxx` : rc=0 (tar 261/0, coreutils 308/0, toybox 78/0,
  sh 236/0, text 362/0, gzip 18/0, utimes 33/0, etc.).
- `make test-rust` : rc=0.
- `make test-python` : rc=0 (`PYTHON TEST OK (90 script markers)`).

## Fichiers

- `src/user/chmod.c` : `apply_tree()` porte le mode symbolique et le
  reevalue par entree pendant la recursion `-R`.
- `rootfs/tmp/linuxcmds.sh` : scenario QEMU complet.
- `tools/tests/linuxcmds-test.py` : lanceur du scenario.
- `src/kernel/include/version.h` : version 0.1.897.
- `docs/system/UNIX-CMDS.md`, `docs/ARBORESCENCE.md` : cette fiche.

## Limites

- `chmod` ne gere pas les bits speciaux `s`/`t` dans les modes symboliques
  (seuls `rwxX` le font, comme avant ce lot).
- `tar -C` avec une archive relative (`tar -xf t.tar -C tout`) garde son
  comportement historique ; le scenario utilise un chemin d'archive absolu.
- Le scenario ne teste `cal` que sur sa sortie non vide, pas le format
  detaille du calendrier.
