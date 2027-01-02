# wc-fsck, NTFS et ext4 (0.1.962)

## wc-fsck

`tools/tests/wc-fsck.py` surveille toujours le store WindClone (`check`,
`repair`, `resize`, `info`) et dispose de deux commandes pour les systèmes de
fichiers réels :

```sh
python3 tools/tests/wc-fsck.py check-fs  <image>
python3 tools/tests/wc-fsck.py repair-fs <image>
```

- **ext2/ext3/ext4** : superbloc (magie, compteurs libres, taille), tables de
  descripteurs de groupes (bitmaps de blocs et d'inodes, table d'inodes),
  chaînage des blocs (directs, indirects, arborescence d'extents, blocs hors
  bornes ou réservés), entrées de répertoire (inode hors bornes, longueur ou
  nom invalide), inodes orphelins, tailles supérieures aux blocs alloués et
  dates absentes ou aberrantes. Chaque erreur porte le chemin depuis la racine
  (`wc-fsck: error: chemin /dossier/fichier: ...`).
- **Nouveaux cas 0.1.962** :

  | Cas | Détection | Réparation |
  | --- | --- | --- |
  | Nom trop long pour l'entrée de répertoire (`name_len` déborde `rec_len`) | `chemin /nom: nom trop long (...)` | entrée retirée et inode déplacé dans `/lost+found` sous `#<ino>-nom` ; entrée invalide supprimée si l'inode n'est pas valide |
  | Entrée vers un bloc inexistant (extent hors volume) | `chemin /fichier: inode N entree vers un bloc inexistant B` | pointeurs et taille de l'inode remis à zéro, blocs libérés par le bitmap |
  | Taille supérieure aux blocs alloués | `chemin /fichier: inode N taille X > blocs alloues Y` | taille tronquée à `Y` octets |
  | Double allocation d'un bloc à deux fichiers | `bloc B alloue a plusieurs fichiers: /a, /b` | bloc copié sur un bloc libre pour le second fichier, pointeur de l'inode mis à jour |

- **metadata_csum ext4** : quand `RO_COMPAT_METADATA_CSUM` (0x400) est actif,
  `check-fs` vérifie les sommes CRC32C du superbloc, des descripteurs de
  groupe (graine UUID ou `s_checksum_seed`), des bitmaps de blocs et d'inodes,
  des inodes alloués et des blocs de répertoire (entrée finale `0xDE`).
  `repair-fs` recalcule toutes ces sommes après les corrections, puis le
  superbloc en dernier ; `e2fsck -fn` reste propre sur l'image réparée.
- **NTFS** : secteur de démarrage (signature, géométrie, MFT), index des
  répertoires dans `$INDEX_ROOT` et dans `$INDEX_ALLOCATION` (blocs `INDX` avec
  fixup USA, arbre B+ : entrées, clé séparatrice et pointeurs de sous-nœuds).
  Pour chaque entrée : inode MFT cible, nom long UTF-16, taille `$FILE_NAME`
  comparée au `real_size` de `$DATA` résident ou non résident, dates FILETIME.
  `repair-fs` restaure le secteur de démarrage depuis la copie de secours,
  synchronise les tailles (racine et blocs `INDX`) sur `$DATA` et remet les
  dates invalides à l'heure courante.

Chaque erreur est écrite `wc-fsck: error: ...` et chaque correction
`wc-fsck: repaired: ...`, suivi de `wc-fsck: resume erreurs=N repares=M`.

## Montage invité et écriture NTFS

- **NTFS lecture** : `src/kernel/fs/ntfs.c` lit le secteur de démarrage,
  la MFT (runs de `$DATA` du record 0, fixup USA), les attributs
  `$STANDARD_INFORMATION`, `$FILE_NAME`, `$DATA` résident et non résident
  (runlist), `$INDEX_ROOT` et `$INDEX_ALLOCATION` (blocs `INDX` des gros
  répertoires, parcours récursif des sous-nœuds avec VCN visités) ; les noms
  UTF-16 sont convertis en UTF-8. Le VFS expose le montage via `/etc/fstab`
  (`ntfs`) ou `mount -t ntfs /dev/sdX /mnt/...`.
- **NTFS écriture** : la commande shell noyau `ntfsbig <montage>` crée un
  fichier non résident de 4 Mio (enregistrement MFT libre, runlist `$DATA`,
  clusters libres après le plus haut run alloué, entrée triée dans
  `$INDEX_ROOT` de la racine), le relit octet par octet et vérifie chaque
  octet, puis supprime `fichier-25.txt` au milieu de `/Beaucoup` (bloc `INDX`
  de `$INDEX_ALLOCATION` : entrée retirée, tailles du nœud ajustées, enregistrement
  MFT effacé) et contrôle l'index (40 -> 39 entrées, voisins lisibles).
- **ext2/ext3/ext4 en lecture** : le cœur ext2 existant accepte les extents
  (`i_flags & 0x80000`), les descripteurs de groupes 64 bits et les features
  `filetype`/`extent`/`64bit`/`flex_bg` ; blocs directs/indirects et repris
  dans l'arbre d'extents, répertoires et fichiers multi-blocs sont lus, y
  compris les images `metadata_csum` (les sommes ne gênent pas la lecture).
- **Rejeu du journal ext4** : au montage, si le drapeau `INCOMPAT_RECOVER`
  (0x4) est posé, `ext2_journal_replay()` lit l'inode 8, le superbloc JBD2
  (champs gros-boutistes), les blocs descripteurs (tags `blocknr`), copie les
  blocs de données du journal vers leurs blocs cibles, s'arrête au bloc de
  commit, remet `s_start` à 0, efface `RECOVER` et met le superbloc à jour.

## Preuves QEMU

```sh
rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4
PATH=/tmp/bin:$PATH python3 tools/qemu/wcfsck.py windclone-0.1.962.iso
PATH=/tmp/bin:$PATH python3 tools/qemu/ntfs_big.py windclone-0.1.962.iso
PATH=/tmp/bin:$PATH python3 tools/qemu/ext4_journal.py windclone-0.1.962.iso
PATH=/tmp/bin:$PATH python3 tools/qemu/perf.py windclone-0.1.962.iso
```

- `wcfsck.py` fabrique une image NTFS corrompue (taille et date dans
  `$INDEX_ROOT`, taille d'une entrée `fichier-39.txt` dans le second bloc
  `INDX` de `/Beaucoup`) et une image ext4 `metadata_csum` corrompue (superbloc,
  bitmap, date, entrée vers inode hors bornes, orphelin, plus les quatre
  nouveaux cas : `/nom-trop-long.txt`, `/bloc-inexistant.txt`,
  `/taille-folle.txt`, double allocation `/double-a.txt` + `/double-b.txt`).
  `check-fs` signale chaque chemin, `repair-fs` répare et déplace le nom trop
  long dans `/lost+found`, `e2fsck -fn` est propre, puis QEMU relit les images
  montées ; fin attendue `WCFSCK-TEST OK` (`wcfsck: ok=25 bad=0`,
  `wcfsck: GUEST OK`).
- `ntfs_big.py` monte `/dev/sdb` (image NTFS 16 Mio), lance `ntfsbig /mnt/ntfs`
  dans l'invité, contrôle la sortie série et `wc-fsck check-fs` après QEMU ;
  fin attendue `NTFS_BIG-TEST OK`.
- `ext4_journal.py` prépare une image ext4 8 Mio dont le journal contient le
  bloc de table d'inodes de `/journal-preuve.txt` (inode 12 corrompu sur
  disque), monte `/dev/sdb` par fstab, relit le fichier dans l'invité, puis
  vérifie que le bloc est restauré, `s_start=0`, `RECOVER` effacé, `wc-fsck`
  et `e2fsck -fn` propres ; fin attendue `EXT4_JOURNAL-TEST OK`.
- `perf.py` relève démarrage, rendu, ouverture, bascule et écriture 256 Kio ;
  résultats dans `docs/system/PERFORMANCES.md` ; fin attendue `PERF-TEST OK`.
