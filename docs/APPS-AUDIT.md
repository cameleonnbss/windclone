# Audit des applications WindClone (0.1.185)

Cet audit recense tous les programmes livrés dans l'image initrd et dans le
noyau, indique ceux qui font un vrai travail et ceux qui ne sont que des
démonstrations, et résume ce qui a été transformé dans cette version.

## 1. Programmes de l'image initrd (`USER_BINS` du Makefile, `/bin`)

| Programme | Rôle | État |
|-----------|------|------|
| `calc` | Calculatrice en ligne de commande | Vraie appli (évaluateur) |
| `calcwin` (fenêtre noyau) | Calculatrice graphique | Vraie appli — corrigée : `^`, `1/x`, virgule fixe sans débordement, saisie après `=` |
| `note` | Bloc-notes en ligne de commande | Vraie appli |
| `notewin` (fenêtre noyau) | Bloc-notes graphique | Vraie appli — Nouveau/Ouvrir/Enregistrer/Save As fiabilisés, journal d'ouverture |
| `explorer` (fenêtre noyau) | Explorateur de fichiers | Vraie appli — propriétés ajoutées, ouverture PNG/JPEG vers Photos |
| `settings` (fenêtre noyau) | Paramètres | Vraie appli — fond, thème, compte renommable, heure (décalage RTC), volume, persistance |
| `shell` / `cmd.exe` (noyau) | Terminal et interpréteur de commandes | Vraie appli — commandes fichiers, réseau, scripts, processus |
| `imgview` | Visionneuse d'images | Vraie appli — réécrite : BMP, PNG, JPEG, redimensionnement |
| `view` | Lecteur de texte | Vraie appli — pagination, couleurs, Ctrl+Q |
| `browser` | Navigateur HTTP(S) | Vraie appli (réseau) |
| `pkg` | Gestionnaire de paquets | Vraie appli |
| `unzip` | Décompression ZIP | Vraie appli |
| `vidplay` | Lecteur vidéo | Vraie appli (chat vidéo, non modifié ici) |
| `copy`, `ls`, `cat`, `echo`, `fc`, `find`, `sort`, `certutil`, `where`, `date`, `time` | Utilitaires fichiers/date | Vraies applis |
| `hello`, `motd`, `tick`, `spin`, `exit`, `waiter`, `bell`, `reaper`, `vanish`, `whoami`, `orphan`, `nest`, `hold`, `save`, `keys`, `fault` | Démonstrations et diagnostics noyau | Coquilles/démos — masquées du menu Démarrer (sauf `hello`, `hold`, `whoami` gardés pour les tests existants) |

## 2. Fenêtres et lanceurs du noyau

- **Menu Démarrer** : 12 tuiles épinglées (Calculatrice, Explorateur, Paramètres,
  Terminal, Corbeille, Bloc-notes, Navigateur, Photos, Gestionnaire des tâches,
  À propos, Installateur, Paint), section « Toutes les applications » alimentée
  par `/bin`, noms d'affichage lisibles, compte utilisateur réel dans le pied.
- **Bureau** : icônes Ordinateur (À propos), Explorateur, Paramètres, Corbeille.
- **Boîte Exécuter**, **paramètres rapides** (volume synchronisé avec
  `/settings.ini`), **gestionnaire des tâches**, **Paint**, **Installateur**,
  **Corbeille**, **À propos** : fenêtres réelles avec déplacer, réduire,
  agrandir, fermer.

## 3. Corrections de cette version

1. **Bloc-notes** : Enregistrer sous applique toujours le chemin saisi et
   préremplit le nom courant (Ctrl+Y) ; l'ouverture d'un fichier journalise
   le chemin et le nombre d'octets.
2. **Calculatrice** : arithmétique à virgule fixe binaire (plus de
   débordement sur `427*6`), puissance entière `^`, `1/x` corrigé, un chiffre
   après `=` démarre un nouveau calcul, un opérateur continue avec le résultat.
3. **Explorateur** : boîte de dialogue Propriétés (nom, type, emplacement,
   chemin, taille, attributs) ; double-clic `.png/.jpg/.jpeg` ouvre Photos.
4. **Paramètres** : heure ajustable (-1 h / +1 h / -5 min / +5 min) via
   décalage RTC persisté (`decalage=`), volume persistant (`volume=`),
   renommage du compte « Florian » persisté et affiché partout.
5. **Photos** : nouveau décodeur BMP 24/32 bits, PNG (gris, palette, RGB,
   RGBA, gris+alpha) et JPEG baseline (IDCT entier, sans libgcc), réduction
   nearest-neighbor au-delà de 128x80. Limite d'image ELF portée à 1,5 Mio
   pour ses tampons de décodage.
6. **Menu Démarrer** : 13 outils de démonstration masqués, épingles réduites
   à 12 pour éviter le débordement.
7. **Images d'exemple** : `rootfs/src/logo.png` et `rootfs/src/photo.jpg`.

## 4. Tests et captures

- `tools/apps-test.py` : test QEMU de bout en bout — Photos PNG/JPEG, lecteur
  de texte, calculatrice (`12+30`, `7*6`), Bloc-notes (créer, enregistrer,
  rouvrir, modifier, réenregistrer), Explorateur (propriétés), Paramètres
  (thème, heure, volume, renommage), puis redémarrage sur le même disque pour
  vérifier la persistance.
- Captures dans `shots/apps/` : calculatrice, bloc-notes, explorateur,
  propriétés, paramètres, photos, lecteur de texte.
- `tools/local-test.sh` lance ce test après `settings-persist.py`.
