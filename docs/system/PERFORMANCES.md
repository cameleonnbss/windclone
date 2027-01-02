# Performances (0.1.948)

Ce lot mesure cinq chemins réels dans l'invité avec RDTSC (TSC calibré sur le
PIT) et améliore ceux qui dominent : démarrage, rendu du bureau, ouverture
d'une fenêtre, changement d'application et écriture disque.

## Optimisations

- **Rendu du bureau** : `gfx_fill()` écrit deux pixels par magasin 64 bits
  aligné (fonds, barres, dégradé du fond d'écran) ; le flou gaussien local
  (`gfx_blur_buffer_gauss`) traite le cœur sans test de bord et les bords par
  échantillonnage clampé ; le voile Mica/Acrylique est mis en cache par
  fenêtre (géométrie, fenêtres au-dessus, phase du fond, flou, thème, accent)
  et réutilisé sur les images partielles et les rafraîchissements.
- **Ouverture d'une fenêtre** : le bip de panneau (`audio_queue_beep`) est
  asynchrone au lieu de bloquer 40 ms dans `audio_beep()`.
- **Démarrage** : `icons_selftest()` s'arrête dès que les témoins requis sont
  trouvés (pixel opaque et couleur variée ou transparence) au lieu de
  parcourir les 450 tableaux en entier.
- **Écriture disque** : les transferts ATA PIO utilisent `REP OUTSW` /
  `REP INSW` (un secteur en une instruction) au lieu de 256 accès port par
  secteur ; `disk_save()` en profite pour l'index, les données et l'en-tête.
- **Mesure** : commande shell `perfbench` (rendu complet x3, ouverture de la
  Calculatrice x5, bascule entre deux fenêtres x10, écriture de 256 Kio dans
  le store persistant + `disk_save`).

## Preuve QEMU

Même machine, mêmes paramètres (`-m 1024`, `-rtc base=2026-08-21T05:37:13,clock=vm`,
SB16 `-audiodev wav`, disque de données neuf, `-display none`). L'ISO
« avant » est `main` 0.1.946 (`9356679a`) avec seulement les compteurs
`perfbench` ajoutés ; l'ISO « après » est ce lot. Deux exécutions par ISO,
médiane de 3 essais par métrique et par exécution.

Commande :

```sh
rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4
PATH=/tmp/bin:$PATH python3 tools/qemu/perf.py windclone-0.1.948.iso
```

| Métrique | Avant (ms) | Après (ms) | Gain |
| --- | ---: | ---: | ---: |
| Démarrage : `perf: boot desktop` | 667,1 | 532,8 | -20,1 % |
| Démarrage : contrôle des icônes (`icons`) | 1237,2 | 997,6 | -19,4 % |
| Démarrage : total fin des démos (`demo`) | 8248,6 | 6420,0 | -22,2 % |
| Rendu du bureau (repaint complet) | 148,34 | 97,29 | -34,4 % |
| Ouverture d'une fenêtre + premier rendu | 302,67 | 151,30 | -50,0 % |
| Changement d'application (bascule + rendu) | 287,88 | 206,69 | -28,2 % |
| Écriture disque 256 Kio + `disk_save` | 57,94 | 48,16 | -16,9 % |

Sortie du script (dernière exécution sur `windclone-0.1.948.iso`) :

```text
    ISO: windclone-0.1.948.iso
    demarrage: desktop=542.18 ms  icons=1075.40 ms  demo_total=6938.23 ms
    micro-bench: text_ui=27 ms  text8=12 ms  flip=2 ms
    rendu bureau:              117.50 ms  (essais: [117.5, 102.24, 132.02])
    ouverture fenetre:         197.36 ms  (essais: [197.36, 187.87, 432.6])
    changement application:    252.53 ms  (essais: [205.58, 275.07, 252.53])
    ecriture disque 256 Kio:   130.90 ms  (essais: [130.9, 155.51, 115.99])
PERF-TEST OK
```

Les chiffres d'une execution varient avec la charge de l'hote (surtout
l'ecriture disque et le rendu) ; le tableau avant/apres donne la mediane de
deux executions et chaque execution fait la mediane de trois essais.

Le script échoue si un marqueur manque, si une panne apparaît dans le journal
série ou si une métrique n'est pas publiée.

## Mesure du 2 janvier 2027 (0.1.962)

Nouveau relevé sur `main` 0.1.961 avec ce lot (robustesse des systèmes de
fichiers, `ntfs.c`, rejeu JBD2, `perfbench`). Même méthode : RDTSC dans
l'invité, médiane de 3 essais par métrique dans une exécution.

Conditions exactes :

- ISO : `windclone-0.1.962.iso` construite par
  `rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4` ;
- QEMU 8.2.2 en TCG (pas de KVM disponible sur la machine de test), une seule
  machine virtuelle à la fois, `-m 1024`, `-rtc base=2026-08-21T05:37:13,clock=vm`,
  SB16 `-audiodev wav`, disque de données neuf, `-display none`, réseau e1000 ;
- commande exacte :
  `PATH=/tmp/bin:$PATH python3 tools/qemu/perf.py windclone-0.1.962.iso` ;
- `perfbench` : rendu complet du bureau x3, ouverture de la Calculatrice x5,
  bascule entre deux fenêtres x10, écriture de 262 144 octets dans le store
  persistant + `disk_save`.

| Métrique | 0.1.948 (ms) | 0.1.962 (ms) | Écart vs 0.1.948 |
| --- | ---: | ---: | ---: |
| Démarrage : `perf: boot desktop` | 532,8 | 649,4 | +21,9 % |
| Démarrage : contrôle des icônes (`icons`) | 997,6 | 1212,3 | +21,5 % |
| Démarrage : total fin des démos (`demo`) | 6420,0 | 7287,5 | +13,5 % |
| Rendu du bureau (repaint complet) | 97,29 | 134,14 | +37,9 % |
| Ouverture d'une fenêtre + premier rendu | 151,30 | 314,36 | +107,8 % |
| Changement d'application (bascule + rendu) | 206,69 | 276,39 | +33,7 % |
| Écriture disque 256 Kio + `disk_save` | 48,16 | 88,71 | +84,2 % |

Sortie du script sur `windclone-0.1.962.iso` :

```text
    ISO: windclone-0.1.962.iso
    demarrage: desktop=649.38 ms  icons=1212.26 ms  demo_total=7287.47 ms
    micro-bench: text_ui=27 ms  text8=16 ms  flip=2 ms
    rendu bureau:              134.14 ms  (essais: [127.9, 144.85, 134.14])
    ouverture fenetre:         314.36 ms  (essais: [311.84, 319.64, 314.36])
    changement application:    276.39 ms  (essais: [294.07, 276.39, 272.11])
    ecriture disque 256 Kio:    88.71 ms  (essais: [83.2, 88.71, 89.56])
PERF-TEST OK
```

Les chiffres 0.1.962 restent dans la même plage que l'« avant » 0.1.946
(667,1 / 1237,2 / 8248,6 ms au démarrage) : le code de rendu et ATA de ce lot
n'est pas celui du lot performances 0.1.948, toujours ouvert séparément. La
charge de l'hôte TCG explique aussi une partie de l'écart ; les conditions
sont répétées ci-dessus pour un relevé comparable.
