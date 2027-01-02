# Moniteur de performance (0.1.935, issue #430)

Base : main 0.1.933 (`fbe0b34a`). Version montée à **0.1.935**.

## État avant

Aucune application « Moniteur de performance » n'existait. Le Gestionnaire des
tâches (`taskmgr.c`) avait un onglet Performances, mais pas de fenêtre dédiée
CPU / mémoire / stockage avec trois courbes.

## Ce qui a changé

Nouvelle application `src/kernel/ui/apps/perfmon.c` (+ `include/perfmon.h`),
fenêtre Windows `WIN_PERFMON`, lancée par `perfmon` / `moniteur` (Exécuter,
shell, panneau) et affichée dans la barre des tâches :

- **CPU** : pourcentage réel = maximum entre les `cpu_ticks` des processus
  (`proc_list`, PIT 100 Hz) et les cycles TSC cumulés du rendu des trames
  (`perf_frame_cycles()` / `perf_rdtsc()`, ajoutés dans `perf.c`), borné à 100 %.
- **Mémoire** : `pmm_total_bytes()` / `pmm_free_bytes()`, pourcentage utilisé
  et Mo utilisés / libres / total.
- **Stockage** : volumes FAT montés (`fat_volume_count` / `fat_volume_at`) :
  `used_clusters * cluster_bytes` sur `total_bytes`, en Mo et en pourcentage ;
  repli sur `ata_dev_sectors(0) * 512` si aucun volume.
- Échantillon toutes les 100 ms, courbe de 120 points par métrique, journal
  sérial une fois par seconde :
  `perfmon: sample cpu=X% mem=Y% mem_used=AMB mem_free=BMB mem_total=CMB disk=Z% disk_used=DMB disk_total=EMB hist=N procs=P`.
- Touches : `Q` ou Échap ferme (`perfmon: closed samples=N`), `C` remet les
  courbes à zéro.

## Preuve QEMU

```
python3 tools/qemu/w11906.py windclone-0.1.935.iso
```

ISO 0.1.935 (`make -j4`, 184 582 144 octets), disque neuf, Run > `perfmon` :

```
perfmon: opened
perfmon: memory used MB=18
perfmon: memory free MB=9
perfmon: memory total MB=28
perfmon: storage used MB=0
perfmon: storage total MB=64
perfmon: processes=1
perfmon: sample cpu=99% mem=68% mem_used=19MB mem_free=8MB mem_total=28MB disk=0% disk_used=0MB disk_total=64MB hist=8 procs=1
perfmon: sample cpu=100% mem=68% ... hist=15 ...
perfmon: sample cpu=92% mem=68% ... hist=22 ...
perfmon: sample cpu=81% mem=68% ... hist=29 ...
perfmon: sample cpu=77% mem=68% ... hist=35 ...
perfmon: sample cpu=87% mem=68% ... hist=41 ...
perfmon: closed samples=6
```

Sortie : `ok: w11906 -> Moniteur de performance : memoire 18/28 Mo,
stockage 0/64 Mo, sample cpu=99% mem=68% disk=0% hist=8 procs=1, fermeture Q`,
code 0.

## Limite

Le stockage du disque de test QEMU est vide (0 Mo utilisés sur 64 Mo) ; la
valeur suit réellement les clusters FAT et augmenterait avec des fichiers.
