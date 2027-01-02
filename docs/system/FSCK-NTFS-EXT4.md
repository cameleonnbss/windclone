# wc-fsck, NTFS et ext4 en lecture (0.1.951)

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
  dates absentes ou aberrantes. `repair-fs` recalcule les compteurs, marque ou
  libère les blocs dans le bitmap, retire les entrées invalides, libère les
  inodes orphelins avec leurs blocs et remet les dates invalides au
  1er janvier 2027.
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

## Montage invité

- **NTFS lecture seule** : `src/kernel/fs/ntfs.c` lit le secteur de démarrage,
  la MFT (runs de `$DATA` du record 0, fixup USA), les attributs
  `$STANDARD_INFORMATION`, `$FILE_NAME`, `$DATA` résident et non résident
  (runlist), `$INDEX_ROOT` et `$INDEX_ALLOCATION` (blocs `INDX` des gros
  répertoires, parcours récursif des sous-nœuds avec VCN visités) ; les noms
  UTF-16 sont convertis en UTF-8. Le VFS expose le montage via `/etc/fstab`
  (`ntfs`) ou `mount -t ntfs /dev/sdX /mnt/...` ; toute écriture répond `EROFS`.
- **ext2/ext3/ext4 en lecture** : le cœur ext2 existant accepte les extents
  (`i_flags & 0x80000`), les descripteurs de groupes 64 bits et les features
  `filetype`/`extent`/`64bit`/`flex_bg` ; blocs directs/indirects et repris
  dans l'arbre d'extents, répertoires et fichiers multi-blocs sont lus, y
  compris les images `metadata_csum` (les sommes ne gênent pas la lecture).

## Preuve QEMU

```sh
rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4
PATH=/tmp/bin:$PATH python3 tools/qemu/wcfsck.py windclone-0.1.951.iso
```

Le script fabrique une image NTFS corrompue (taille et date dans
`$INDEX_ROOT`, taille d'une entrée `fichier-39.txt` dans le second bloc
`INDX` de `/Beaucoup`) et une image ext4 `metadata_csum` corrompue (superbloc,
bitmap, date, entrée de répertoire, inode orphelin). Il montre `check-fs`,
`repair-fs` avec le recalcul des sommes, `e2fsck -fn` qui signale la
corruption avant réparation puis reste propre après, démarre QEMU avec les
deux images (`/dev/sdb` et `/dev/sdd`), monte NTFS en lecture seule et relit
les fichiers NTFS (résident, long non résident, 40 fichiers de `/Beaucoup`
répartis sur deux blocs `INDX`) et ext4 (5531 octets). Sortie finale attendue :
`WCFSCK-TEST OK`.
