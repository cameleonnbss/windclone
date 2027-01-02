# Audit des applications WindClone (0.1.661)

Cet audit recense tous les programmes livrés dans l'image initrd et dans le
noyau, indique ceux qui font un vrai travail et ceux qui ne sont que des
démonstrations, et résume ce qui a été transformé dans cette version.

## 1. Programmes de l'image initrd (`USER_BINS` du Makefile, `/bin`)

| Programme | Rôle | État |
|-----------|------|------|
| `calc` | Calculatrice en ligne de commande | Vraie appli (évaluateur) |
| `calcwin` (fenêtre noyau) | Calculatrice graphique | Vraie appli — clavier complet (chiffres, opérateurs, Entrée, Retour arrière, `c` effacer, `s` bascule Standard/Scientifique, `h` historique, `e`, `p`, `q`/Échap pour fermer), **mode scientifique** réel avec bouton/grid dédié : `sin`, `cos`, `tan` en degrés (conversion degrés→radians corrigée), `log`, `ln`, `sqrt`, `x^y` (exposants entiers positifs ou négatifs), parenthèses, `+/-` ; **mémoire numérique M+/M−/MR/MC** (M+ additionne la valeur courante, M− la soustrait, MR rappelle, MC efface, valeur persistée) ; historique 20 entrées et expression courante enregistrés dans `/calc.ini` (VFS + repli FAT). Testé QEMU : `sin(30)=0.5`, `cos(60)=0.5`, `tan(45)=1`, `log(100)=2`, `ln(1)=0`, `sqrt(9)=3`, `2^3=8`, `(2+3)*4=20`, changement de signe `5 → -5`, M+ 20 puis +5 = 25, M− 10 = 15, MR/MC, bascule Standard/Scientifique par touche et bouton |
| `note` | Bloc-notes en ligne de commande | Vraie appli |
| `notewin` (fenêtre noyau) | Bloc-notes graphique | Vraie appli — sélection (Shift+flèches, Ctrl+A), couper/copier/coller (Ctrl+C/X/V), flèches/Home/End/PageUp/PageDown/Suppr, dialogue Ouvrir/Enregistrer navigable dans les dossiers et volumes ; session complète (4 onglets, contenu, curseur, noms de fichiers, onglet actif) sauvegardée dans `/notewin.session` et restaurée à la fermeture/réouverture et au redémarrage ; corrigé : N dans le dialogue de fermeture ferme réellement la fenêtre |
| `explorer` (fenêtre noyau) | Explorateur de fichiers | Vraie appli — propriétés, ouverture PNG/JPEG vers Photos, menu contextuel clic droit à 9 entrées (Ouvrir, Copier, Coller, Renommer, Supprimer, Propriétés, Nouveau dossier, Actualiser) ; dernier dossier mémorisé dans `/explorer.ini` et rouvert à la réouverture/au redémarrage (testé QEMU) |
| `regedit` (fenêtre noyau) | Éditeur de registre | Vraie appli — arborescence (96 clés, 32 valeurs/clé, 5 niveaux, expansion, défilement, clic/clavier, chemin cliquable `G`), création/suppression de clés et valeurs, édition des valeurs TEXTE, NOMBRE (validation), BOOLEEN (OUI/NON) et **BINAIRE hexadécimal** (touche `B` ou valeur `hex:…` ; saisie de chiffres hexa avec espaces acceptée, normalisée en majuscules par paires d'octets, affichage `DE AD BE EF`, type `BINAIRE`, saisie impair/non-hexa refusée avec `regedit: invalid hex` sans écrire) ; **multi-sélection** de valeurs avec Espace (`[x]`, `regedit: marked …`) puis suppression groupée avec `D` (`regedit: deleted N values …`) et masques remis à zéro en changeant de clé ; sauvegarde sur la vraie ruche (`/sys/reg/…`, `settings.ini` synchronisé). Testé QEMU : création de clé/valeurs, binaire `DE AD BE EF` puis `0A1B`, refus de `ZZ`, marquage de 2 valeurs et suppression groupée (`deleted 2 values`), persistance après redémarrage (binaire `hex:0A1B`, texte restant, valeurs supprimées absentes) |
| `controlwin` (fenêtre noyau) | Panneau de configuration | Vraie appli — fenêtre `Panneau de configuration` (Exécuter : `control` ou `panneau`, menu Démarrer, clic droit bureau) avec 8 catégories cliquables (Système, Affichage, Son, Réseau, Date et heure, Comptes, Applications, Mise à jour), informations réelles (version noyau, RAM, thème, résolution, fond, volume, état carte réseau + IP/passerelle/DNS réels, date/heure, compte, nombre de programmes `/bin`, état mise à jour) et une action réelle par page qui passe par `/settings.ini` ; clavier 1-8/A/Q. Page Réseau : état de la carte (`Connectee`/`Desactivee`), bascule DHCP / manuel (touche M ou clic), édition manuelle des 4 champs IP, masque, passerelle et DNS (touches I/S/G/D ou clic, Entrée applique), validation stricte (octets 0-255, masque contigu, passerelle dans le sous-réseau, IP≠passerelle, DNS non nul) : une saisie invalide est refusée avec `control: net invalid …` et `settings: reseau invalide` sans rien appliquer ni enregistrer ; une saisie valide appelle `net_config_set` qui configure réellement la pile et la carte e1000 (ARP/ICMP/TCP/UDP/DNS utilisent l'IP, le masque, la passerelle et le DNS configurés, re-résolution ARP du gateway) et persiste dans `/settings.ini` (`[reseau] actif, dhcp, ip, mask, gw, dns`) ; bascule DHCP relance une vraie découverte/ACK DHCP. Testé QEMU clic Son + volume 64→74 après redémarrage, page Réseau avec bail réel `10.0.2.15`, refus de `300.1.1.1` sans application, passage manuel `10.0.2.20/255.255.0.0` avec `net: manual config …`, édition des 4 champs, persistance `manuel ip=10.0.2.20` après redémarrage, retour DHCP avec nouveau `dhcp: ack 10.0.2.15` |
| `settings` (fenêtre noyau) | Paramètres | Vraie appli — fond, thème, compte renommable, heure (décalage RTC), volume, langue, persistance ; Windows Update : « Rechercher » effectue une vraie vérification (version noyau, paquet `/updates/update.pkg`), enregistre l'heure et le résultat dans `/settings.ini` et les réaffiche après redémarrage (testé QEMU) |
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
  Lecteur multimédia, Corbeille, Bloc-notes, Navigateur, Photos, Gestionnaire
  des tâches, WordPad, Météo, Paint), section « Toutes les applications »
  alimentée par `/bin`, noms d'affichage lisibles, compte utilisateur réel dans
  le pied.
- **Bureau** : icônes Ordinateur (À propos), Explorateur, Paramètres, Corbeille.
- **Paint** (`WIN_PAINT`) : fenêtre déplaçable/redimensionnable avec canevas
  320×240, dessin au pinceau et à la gomme à la souris (glisser réel, trait
  continu, compteur de pixels), 8 couleurs, taille ±, Effacer, Nouveau,
  Ouvrir, Enregistrer, Enregistrer sous. Le dialogue de fichiers est navigable
  (dossiers VFS, racine, volumes FAT, `^ Remonter`, saisie de chemin).
  Enregistrement PAINT2, BMP et PNG **palette indexée** vérifié (signature
  PNG, taille, pixel relu) ; lecture PNG palette/RGB, BMP et PAINT2.
  Outils : pinceau, ligne, rectangle, cercle, pot de peinture (remplissage
  par diffusion), gomme, palette 8 couleurs, taille ±, annuler (4 niveaux),
  Effacer ; **sélection rectangulaire** (outil « Selection », touche `6`/`M`
  ou bouton latéral) tracée à la souris, contour bleu réel, **copier/coller
  dans le même document** (`Ctrl+C`/`Y` copie les pixels de la zone,
  `Ctrl+V`/`V` les colle décalés de +8,+8 avec annulation possible et
  nouvelle sélection, logs `paint: select 71x51 at 15,15`, `paint: copy …`,
  `paint: paste 71x51 at 23,23`) ; **outil texte** (touche `7`/`T` ou bouton
  « Texte ») : un clic place le curseur, la saisie s'affiche en direct, Entrée
  grave la chaîne dans le canevas à la position du clic avec la couleur
  courante (Échap annule, log `paint: text "Hello 3" at 120,100`).
  Raccourcis 1-7, `e`, `u`, `Y`/`V`. À la fermeture, le canevas courant, le
  fichier d'origine, la couleur, la taille et l'outil sont sauvegardés dans
  `/paint.autosave` + `/paint.meta` et restaurés à la réouverture et au
  redémarrage (testé QEMU). Testé QEMU : rectangle, sélection 71x51, copie,
  collage 71x51 à 23,23, texte « Hello 3 » au clic (120,100), sauvegarde PNG
  vérifiée.
- **Lecteur multimédia** (`WIN_MEDIA`) : liste `Musique/` et `Vidéos/`,
  métadonnées réelles (taille, format, fréquence, canaux, durée ms), lecture
  des WAV PCM sur SB16 (DMA 8 bits mono), Lire/Précédent/Suivant. Playlist
  réelle : Ajouter/Retirer/Vider (boutons ou A/D/C), Boucle ON/OFF (L), Lire la
  playlist (P ou en-tête), clic sur une piste ; l'ancien bouton Enregistrer qui
  écrivait une tonalité de test factice est supprimé (le Magnétophone fait la
  vraie capture). **Plein écran** : bouton « Plein ecran » ou touche `F`
  (fenêtre maximisée par le WM, vue de lecture dédiée avec sortie par `F` ou
  bouton) ; **barre de progression cliquable** au-dessus de la barre d'état :
  elle affiche la position réelle (`audio_pcm16_pos`) et un clic queue le PCM
  depuis l'échantillon cliqué (`media: seek 50% 500 ms …`, reprise réelle) ;
  **volume** : boutons `-`/`+` et curseur cliquable (0–100 %, passe par
  `audio_set_volume`, `media: volume 59%`) ou touches `+`/`-` ; **playlist
  réordonnable au clavier** : `V` sélectionne l'entrée suivante, `U`/`J`
  (ou `[`/`]`) montent/descendent l'entrée sélectionnée (`media: playlist move
  up … 0`, `move down … 1`). Testé QEMU avec SB16 : lecture `bonjour.wav`,
  `playback done`, clic barre à 50 % → `seek 50% 500 ms`, volume 59→64, ajout
  de 2 pistes, sélection et déplacements haut/bas, plein écran par bouton et
  par `F` avec sortie par `F` et par bouton. Limite : le décodage vidéo reste
  dans `vidplay` (cette fenêtre ne lit que les WAV PCM).
- **Photos** (`WIN_PHOTOS`) : visionneuse BMP/PNG/JPEG réelle, navigation
  précédent/suivant dans le dossier, zoom 50–200 %, rotation 90°, panneau
  d'informations (chemin, dimensions, format, taille), ouverte depuis le menu
  Démarrer et l'Explorateur (ouvrir ou glisser-déposer). **Diaporama à
  intervalle réglable** : 1/2/3/5/10 s (défaut 3 s), touches `[`/`]`, `,`/`.`
  ou `C` pour cycler, bouton « Int Ns » cliquable ; le délai réel entre images
  utilise l'intervalle choisi (`photo: interval 1s`, puis `photo: slideshow
  next 0/1`). **Tri par nom ou par date** : touche `O` ou bouton « Tri:
  Nom/Date » ; la date vient du vrai mtime ustar du fichier dans l'initrd
  (`vfs_mtime`, exposition ajoutée à `initrd`/`vfs`), tri date décroissant avec
  repli sur le nom à égalité, entrée sélectionnée conservée et ordre journalisé
  (`photo: sort date logo.bmp,logo.png,photo.jpg`). **Métadonnées réelles**
  affichées dans le panneau Infos et journalisées (`photo: meta …`) :
  dimensions, format, taille, date réelle, et détails lus dans l'en-tête du
  fichier — BMP bits/DIB/compression (`BMP 24 bits, DIB 40, compression 0`),
  PNG profondeur/type/palette (`PNG 8 bits, type 2, palette 0`), JPEG
  bits/composantes (`JPEG 8 bits, 3 composantes`). Testé QEMU : métadonnées des
  3 images, bascule Tri Nom/Date par touche et clic, intervalle 3→5→10→1 s par
  touche et clic, diaporama réellement avancé à 1 s (`slideshow next 0` puis
  `next 1`). Limite : les 3 images livrées ont le même mtime d'archive, donc
  le tri date retombe sur l'ordre par nom tant que les dates sont égales.
- **WordPad** (`WIN_WORDPAD`) : saisie, sélection (Shift+flèches, Ctrl+A),
  copier/couper/coller, curseur visible, retour à la ligne, ouverture et
  enregistrement `.txt` et RTF simple (`{\rtf1...\par...}`).
- **Horloge / Alarmes** : horloge analogique dessinée dans la zone de
  notification (aiguilles heure/minute/seconde depuis la RTC), panneau
  date/jour/heure avec secondes et chronomètre (Démarrer/Arrêter/Réinitialiser,
  100 Hz). Carte Alarmes multi-alarmes réelle (jusqu'à 8 alarmes, 3 visibles à
  la fois) : saisie clavier directe de l'heure (4 chiffres HHMM), nom
  facultatif (touche N ou champ nom), activation/arrêt et suppression par
  alarme (boutons ou statut/x des lignes, touches A/D, Tab, +), jours de
  répétition hebdomadaire L M M J V S D cliquables par alarme, boutons snooze
  « 5 min » et « 10 min » dans la notification d'alarme, état complet dans
  `/clock.ini` (heures, jours, nom, activation, dernière minute déclenchée
  `.last=`, report `.snooze=` en date+heure absolue). Le déclenchement vérifie
  le jour sélectionné et mémorise la dernière minute déclenchée : pas de second
  déclenchement après un redémarrage immédiat dans la même minute. Testé QEMU
  le 21/12 : bascule du jour courant (masque 127→126→127) et persistance après
  redémarrage, alarme réglée à la minute suivante, déclenchement réel avec
  `clock: alarm HH:MM triggered`, bip 880 Hz + notification, clic sur
  « 5 min » → `clock: alarm snooze 5 01:24`, redémarrage immédiat : aucun
  nouveau déclenchement de la même minute ; limite : 8 alarmes max, snooze
  planifié sur une seule échéance (pas de snooze répété), le second rappel
  10 min n'a pas été attendu en QEMU (même chemin que 5 min).
- **Météo** (`WIN_WEATHER`) : deux requêtes HTTPS réelles via la pile TLS du
  noyau. D'abord l'API de géocodage Open-Meteo renvoie le nom de la ville, le
  pays et les coordonnées ; ces coordonnées construisent la requête de
  prévisions `api.open-meteo.com` (température, vent, humidité, conditions WMO,
  prévisions 3 jours). La ville affichée vient donc de la réponse HTTP, pas
  d'un libellé codé en dur. **Multi-villes** : jusqu'à 5 villes enregistrées
  dans `/weather.ini` (`active=…`, `city=…`), barre « Villes » en bas avec
  pastilles cliquables, boutons Ajouter/Supprimer et touches J/K pour basculer
  sans recharger l'application (`weather: active <ville>`, `weather: place
  query <ville>`, nouvel appel géocodage + prévisions). **Ajout par recherche
  de nom** : touche A ou bouton Ajouter, saisie du nom, Entrée ajoute/sélectionne
  la ville et lance la recherche de géocodage réelle (`weather: add <nom>`,
  `weather: cities N active=<nom>`, `weather: place query <nom>`) ; **suppression**
  de la ville active par D ou bouton Supprimer (`weather: delete <nom>`) avec
  bascule automatique vers la ville voisine ou liste vide propre. La ville
  active est sauvegardée à chaque changement dans `/weather.ini` et rechargée à
  la réouverture (testé : Paris par défaut, ajout Lyon par touche et Marseille
  par bouton, bascule par clic sur pastille, suppression de Lyon puis de
  Marseille, réouverture sur Lyon active avec 2 villes). `Actualiser` (clic ou
  touche R) relance les deux requêtes : testé sur l'ISO avec Paris, France /
  8,6 °C / vent 12 km/h / humidité 88 % / 3 jours. État hors ligne clair (pas de
  réseau, occupé, délai, réponse illisible) avec bouton Réessayer. Le fichier
  `weather.city` amorce la première ville et `weather.url` garde le mode test
  direct ; limite : 5 villes maximum, la recherche ajoute la ville saisie et
  laisse le géocodage Open-Meteo résoudre le libellé affiché.
- **Magnétophone** (`WIN_RECORDER`) : capture PCM 8 bits mono 8 kHz depuis la
  SB16 par blocs (tick noyau), forme d'onde, lecture, enregistrement WAV réel
  dans `/tmp` (VFS + disque/FAT via `state_save`) ; à la réouverture le
  dernier enregistrement est rechargé et réécoutable. **Pause/reprise** réelle :
  bouton Pause (ou touche A/Espace) suspend la capture entre deux blocs puis la
  reprend sans perdre les échantillons déjà pris (`recorder: recording pause
  3200 samples`, `recording resume 3200 samples`) ; la lecture se met aussi en
  pause/reprise au curseur courant (`recorder: pause 4960/16000 samples`,
  `resume 4960/16000 samples`, puis `played` à la fin). **Liste des
  enregistrements** : volet droit listant les WAV réels de `/tmp` (sélection
  par clic ou J/K, chargement et lecture du fichier sélectionné ; les nouveaux
  enregistrements prennent `/tmp/enregistrement.wav` puis
  `enregistrement_2.wav`, etc.). **Renommage après coup** : touche N ou bouton
  Renommer, saisie du nouveau nom (suffixe `.wav` ajouté si absent), renommage
  réel du fichier (`state_rename`, `vfs_rename` + `disk_save`) journalisé
  `recorder: rename /tmp/enregistrement_2.wav -> /tmp/…wav`. **Suppression avec
  confirmation** : touche D ou bouton Supprimer, boîte « Supprimer cet
  enregistrement ? » (O/Entrée valide, N/Échap annule), suppression réelle du
  WAV (`state_remove`) et mise à jour de la liste (`recorder: delete …`,
  `recorder: files N`). Testé QEMU avec SB16 : pause/reprise capture (3200
  échantillons), 2 enregistrements sauvegardés, pause/reprise lecture, renommage
  réel, suppression annulée puis confirmée. `audio.c` : `wait_ms` fait `hlt`
  quand les interruptions sont ouvertes pour que l'interface reste réactive.
- **Gestionnaire des tâches** (`WIN_TASKMGR`) : fenêtre Windows 11 complète
  (barre de titre, onglets à gauche `Processus`, `Performances`, `Démarrage`,
  `Utilisateurs`, `Détails`, pied nombre de processus + UC + mémoire).
  **Processus** : liste réelle du noyau (nom, PID, utilisateur, processeur,
  mémoire, état), tri par les 6 en-têtes, groupes repliables `Applications`
  (fenêtres ouvertes) et `Processus d'arrière-plan`, rafraîchissement 1 s/2 s
  sans clignotement (sélection par PID et défilement conservés), valeurs CPU
  et mémoire échantillonnées ; **Fin de tâche** par bouton et clic droit tue
  réellement le processus et ferme sa fenêtre, avec refus et message pour un
  processus système critique. **Performances** : courbe UC 60 s, mémoire
  totale/utilisée/libre + courbe, disques et réseau depuis le noyau.
  **Démarrage** : `/startup.ini` réel avec activer/désactiver persistant.
  **Utilisateurs** : session courante et utilisateur connecté. Détail du lot
  0.1.958 en fin d'audit.
- **Boîte Exécuter**, **paramètres rapides** (volume synchronisé avec
  `/settings.ini`), **Installateur**, **Corbeille**, **À propos** : fenêtres
  réelles avec déplacer, réduire, agrandir, fermer.

- **Observateur d'événements** (`WIN_EVENTLOG`, commande `eventlog` ou
  `eventvwr` dans Exécuter) : fenêtre réelle qui lit l'anneau de journal du
  noyau (`log_copy_line`) et affiche les événements du démarrage, des
  pilotes, du WM, du shell et des applications, avec mise à jour automatique
  quand de nouveaux messages arrivent. Champ Filtrer (saisie clavier, F ou
  clic), boutons Haut/Bas/Dernier/Effacer, défilement P/N/D, barre de
  défilement et compteur de lignes réelles. Testé QEMU : 44 entrées réelles,
  filtre `wm:` puis 6/6 lignes, défilement, effacement, fermeture Q.
- **Visionneuse PDF** (`WIN_PDF`) : lecture d'un PDF du VFS, extraction du
  texte des flux non compressés et `FlateDecode` (en-tête zlib retiré puis
  `inflate.h`), découpage en pages et lignes depuis les opérateurs texte,
  affichage de la page courante avec navigation Précédent/Suivant, N/P/Espace
  et clavier N/P ; **zoom** 75/100/125/150/200 % (boutons `-`/`+` ou touches
  `+`/`-`, page rendue dans une surface RAM puis mise à l'échelle réelle),
  **rotation** 90° par pas (bouton « Pivoter » ou `R`, rotation réelle des
  pixels de la page : 90/180/270/0), **recherche de texte** (`/`, `F` ou bouton
  « Rechercher », saisie insensible à la casse, Entrée cherche depuis la page
  courante avec bouclage, saut vers la page du résultat et surlignage jaune de
  la ligne : `pdf: search "Page 2" found page 2 line 5` + `pdf: page 2/2`,
  message propre sans résultat, Échap annule la saisie). Testé sur l'ISO avec
  `/docs/demo.pdf` (2 pages, 7 lignes, page 2 compressée FlateDecode lue et
  affichée) : zoom 125→150→125, rotations 90/180/270/0, recherche « Page 2 »
  saute en page 2 ligne 5, recherche « zzzz » sans résultat, boutons et
  clavier vérifiés. Un PDF sans texte extractible affiche un message clair au
  lieu d'inventer une page.

## 3. Corrections de cette version (0.1.189)

1. **Paint** : ancien overlay plein écran remplacé par une vraie fenêtre WM
   avec dessin souris, outils, couleurs, dialogue Ouvrir/Enregistrer navigable
   et sauvegarde PNG palette valide sous la limite tmpfs.
2. **Gestionnaire des tâches** : ancien overlay remplacé par une fenêtre WM
   interactive, liste rafraîchie depuis la table des processus du noyau,
   fermeture réelle d'un processus par clic ligne + Terminer.
3. **Bloc-notes** : sélection au clavier (Shift+flèches, Ctrl+A, surlignage
   bleu), presse-papiers (Ctrl+C/X/V), suppression de sélection (Suppr),
   déplacement flèches/Home/End/PageUp/PageDown, dialogue Ouvrir/Enregistrer
   complet avec navigation dans les dossiers VFS et volumes FAT, `^ Remonter`,
   clic sur dossier/fichier, préremplissage Ctrl+Y.
4. **Calculatrice** : pilotage clavier complet (chiffres, `.` `,` `+ - * / % ^`,
   Entrée/`=`, Retour arrière, Échap), raccourcis `s` scientifique, `h`
   historique, `c` effacer, `e`/`p` constantes, `q` fermeture réelle.
5. **Explorateur** : menu contextuel clic droit complété à 9 entrées avec
   « Nouveau dossier » et « Actualiser », hauteur ajustée.
6. **Routage clavier** : une fenêtre de programme ne reçoit les frappes que si
   son processus a demandé l'entrée (`read(0)` ou `read_nb(0)`), sinon le shell
   garde le clavier (corrige la saisie pendant qu'un programme de calcul comme
   `bell` tourne dans sa fenêtre).
7. Rappels 0.1.185 conservés : calculatrice virgule fixe/`^`/`1/x`, propriétés
   Explorateur, réglages Paramètres persistants, décodeurs Photos BMP/PNG/JPEG,
   menus Démarrer allégés.

## 4. Tests et captures

- `tools/tests/apps-test.py` : Photos PNG/JPEG, lecteur de texte, calculatrice,
  Bloc-notes (créer/enregistrer/rouvrir/modifier), Explorateur (propriétés),
  Paramètres (thème/heure/volume/renommage) + redémarrage persistant.
- `tools/tests/apps2-test.py` (nouveau, QEMU de bout en bout) : Paint (trait souris,
  choix couleur, Enregistrer sous, PNG vérifié, dialogue Ouvrir + `^ Remonter`
  + Annuler, relecture d'un fichier), Gestionnaire des tâches (lancement de
  `keys`, liste de 2 processus, sélection ligne 1, Terminer -> code -9),
  Bloc-notes (Ctrl+A, Shift+flèches, Ctrl+C/V/X, Home/flèches/Suppr, dialogue
  `^ Remonter`, sauvegarde `/tmp/notes2.txt`, réouverture 26 octets),
  Calculatrice (clavier scientifique/historique/effacer, `12+30=42`,
  `7*6=42`, `q` ferme), Explorateur (menu contextuel 9 entrées, Actualiser,
  Nouveau dossier `DossierTest`).
- Captures dans `shots/apps/` : `wc-app-paint.png`,
  `wc-app-taskmgr.png`, `wc-app-notepad-select.png`, `wc-app-filedlg.png`,
  `wc-app-calc-keyboard.png`, `wc-app-explorer-context.png` (en plus des
  captures 0.1.185 existantes).
- `tools/tests/apps3-test.py` (QEMU de bout en bout, **VM réseau** avec carte e1000
  et `-netdev user,id=n0` comme les autres suites) : métadonnées réelles du
  lecteur multimédia (`media: meta`), visionneuse Photos (BMP/PNG/JPEG, zoom,
  rotation, infos, diaporama), WordPad (saisie, sélection, copier/coller,
  `.txt` et `.rtf`), horloge + chronomètre, Météo sur réseau (vraie requête
  HTTPS/JSON : dernier passage `weather: place Paris, France`, `weather: data
  temp=8.6 wind=8.5 hum=88 code=3 days=3` + 3 prévisions ; le scénario accepte
  aussi un état hors ligne propre `weather_offline_*`), Paint
  (rectangle/ligne/cercle, pot, annuler, PNG), recherche Explorateur
  insensible à la casse avec compteur de résultats (`LOGO` 2 résultats,
  `LOGOZZ` 0 résultat). Dernier passage complet sur `windclone.iso`
  v0.1.317 : OK, 7 captures `/tmp/wc-app3-*.png`.
- `tools/tests/apps4-test.py` (QEMU, sans réseau) : Magnétophone (capture SB16,
  WAV, lecture), Visionneuse PDF (pages=2, FlateDecode, navigation N/P),
  Lecteur multimédia (playlist ajout/boucle/lecture/retrait), onglets et
  recherche du Bloc-notes, pourcentage CPU du Gestionnaire des tâches,
  mémoire de la Calculatrice.
- `tools/tests/local-test.sh` lance `apps-test.py`, `apps2-test.py` puis
  `apps3-test.py` ; le workflow CI téléverse `/tmp/wc-*.png` (dont les
  captures `wc-app3-*.png`).

## Validation Explorateur (0.1.567)

Rejoué sur l'ISO réelle 0.1.567 : `exkeys` (F2 renomme un fichier en place, Ctrl+A sélectionne tout, Suppr confirme puis envoie à la Corbeille avec `trash: count 1`) et `exsearch` (recherche nom/type/date/taille, résultats filtrés et triés, tri par clic sur les en-têtes). Le dépôt contient déjà les autres scénarios de l'Explorateur (copier/couper/coller, propriétés, adresse, arborescence, glisser-déposer). Captures réelles : `captures/explorateur-recherche.png`, `captures/explorateur-renommer.png`.

## Validation Bloc-notes (0.1.569)

Rejoué sur l'ISO réelle 0.1.569 : `notefind` (Ctrl+F, 3 occurrences, Entrée suivante, Ctrl+H Remplacer/Remplacer tout) et `notereplace` (recherche suivante, casse, mot entier, remplacement compté 1, 2, 4) verts. Capture réelle : `captures/bloc-notes-recherche.png`. Les scénarios existants couvrent aussi ouvrir/enregistrer/sous, annuler-rétablir, police/zoom et encodages.

## Validation Explorateur, scénarios manquants (0.1.570)

Rejoués sur l'ISO réelle 0.1.570 : `exribbon` (copier/couper/coller), `exfilemenu` (clic droit fichier : Ouvrir avec, Copier, Coller, Couper, Renommer, Supprimer, Propriétés), `exprops`, `exfileprops`, `copypath` (barre d'adresse Ctrl+L), `exfolderdrop` (glisser-déposer, Ctrl-glisser, dépôt sur Documents), `explorerview` (arborescence/panneau de navigation, tri, persistance) et `extermtree` (arborescence clavier et terminal ouvert dans le dossier). Correction réelle dans `cmd_dir2` (`src/kernel/ui/desktop/shell.c`) : le tampon `here` du chemin courant était renvoyé hors de son bloc (pointeur pendant), ce qui faisait échouer `dir /b` dans un dossier courant après ouverture du terminal ; le tampon est maintenant à portée fonction. Captures réelles : `captures/explorateur-proprietes.png`, `captures/explorateur-arborescence.png`.

## Validation Bloc-notes, scénarios manquants (0.1.571)

Rejoués verts sur l'ISO réelle 0.1.571 : `notedit` (Enregistrer sous, Ctrl+Z/Ctrl+Y, zoom Ctrl+molette 125 %, police mémorisée), `notesave` (Enregistrer sous UTF-8/ANSI et CRLF/LF, Ctrl+S, statut Enregistré), `noteencoding` (ANSI, UTF-8, UTF-8 BOM, UTF-16 LE enregistrés puis relus et affichés) et `notestatut` (lignes/mots/caractères en direct, F5 date et heure). Aucun correctif nécessaire. Captures réelles : `captures/bloc-notes-edition.png`, `captures/bloc-notes-encodage.png`.

## Validation Peinture (0.1.572)

Rejoués verts sur l'ISO réelle 0.1.572 : `paintools` (pinceau, crayon, gomme, pot, cercle, ligne, texte, couleur/épaisseur, sauvegarde PNG et réouverture), `paintselect` (pot, sélection déplacée, pipette), `paintresize` (image 320x240 -> 160x120, zoom 100/200/400 %), `paintclipresize` (Ctrl+C/Ctrl+V, redimensionnement proportionnel) et `paintpipe` (pipette, Annuler). Correctif de test : `paintools` saisit désormais le chemin complet `/docs/formes.png` à l'enregistrement et à l'ouverture, car la boîte de dialogue Peinture s'ouvre dans `/Users/user` ; le comportement de l'application n'a pas été modifié. Captures réelles : `captures/peinture-formes.png`, `captures/peinture-redimensionnement.png`.


## Validation Calculatrice, Horloge, Corbeille, Photos (0.1.573)

Rejoués verts sur l'ISO réelle 0.1.573 : `calchistory` (calculatrice standard : historique latéral, sélection et bouton Reprendre 42 puis +8=50), `calcsci` (bascule Standard/Scientifique, sin(0)=0, sqrt(9)=3, 5²=25, 50 % = 0,5, mémoire M+ M- MR MC), `clockwin` (rail, alarmes persistantes, report 5 min, horloge mondiale + villes, minuteur, chronomètre, thème sombre), `clockdatetime` (heure/date manuelles, fuseau Europe/Paris et heure d'été conservés après redémarrage), `trashrestore` (Restaurer, Restaurer tout, Vider la corbeille avec confirmation, dossier d'origine disparu), `trashsort` (tri nom/emplacement/date/taille et restauration de 2 éléments sélectionnés), `photobrowse` (Précédent/Suivant, rotation gauche/droite, Enregistrer persiste après réouverture), `photocropflip` (recadrage souris à poignées, retourner H/V, Enregistrer persiste dans le BMP), `photofullscreen` (molette 100/150/100 %, F11 plein écran, nom et numéro 1/2 puis 2/2). Son des alarmes et du minuteur mesuré de bout en bout : le scénario `clockwin` capture la sortie audio QEMU en WAV (`-audiodev wav`) et vérifie des échantillons PCM réels et non constants au moment de `clock: alarm beep` (alarme déclenchée) puis après `clock: timer done` (le fichier grossit de plus de 8000 octets et la fin des 16000 octets est non constante). Le fichier WAV observé fait 129096 octets. `calcsc` n'existe pas comme nom de scénario dans le registre ; le scénario standard est `calchistory`. Correctif de test `calcsci` : coordonnées des boutons de la grille scientifique actuelle (sqrt, x², fermante, %, =) et effacement C avant les rappels mémoire ; aucune modification de l'application. Captures réelles : `captures/calculatrice-scientifique.png`, `captures/horloge.png`, `captures/corbeille.png`, `captures/photos.png`.

## Validation Terminal Windows, sélection et copier-coller (0.1.587)

Rejoués verts sur l'ISO réelle 0.1.587 : `termwin` (nouveau scénario : `cls`, `ver` qui affiche désormais la vraie version noyau `0.1.587`, historique flèches haut/bas avec brouillon restauré, tabulation `ve` + Tab -> `ver`, sélection souris du texte du terminal, Ctrl+C copie 3 octets dans le presse-papiers partagé, Ctrl+V colle et exécute `ver`), `shellcore`, `arrows`, `cmdpaste` et `slideshow`. Côté applis et paramètres, rejoués verts sur la même ISO : `calchistory`, `calcsci`, `clockwin`, `trashrestore`, `photobrowse`, `photocropflip`, `photofullscreen`, `settings`, `network` et `accounts`. Correction réelle : `ver` n'affiche plus la chaîne codée en dur `0.1.99` mais `WC_VERSION` via `version.h`, et écrit `shell: ver <version>` sur le port série pour la preuve. Ajout réel : sélection du texte de la grille du terminal à la souris (surlignage), Ctrl+C copie vers le presse-papiers partagé, Ctrl+V colle dans l'invite. Captures réelles : `captures/terminal-selection.png` (mot VER surligné), `captures/terminal.png`.


## Lot applis et fidélité Windows 11 (0.1.608 à 0.1.613, intégré en 0.1.618)

Sous-lots livrés sur `main`, un par point, avec issue et branche `freebuff/...` fusionnée directement puis supprimée.

- **0.1.608 — Terminal Windows (#84)** : onglets multiples (4 onglets max, bascule par clic ou Ctrl+T/Ctrl+W), profils `cmd`/`powershell` par le ruban et `wt` (`wt -p`, `wt --new`, `wt --list-profiles`), menu contextuel complet dans la zone terminal (Nouvel onglet, Fermer l'onglet, Coller, Tout sélectionner, Effacer, Fermer la fenêtre), titres et profils persistants dans `/term.ini` (repli FAT). Validation QEMU `termwin` sur l'ISO finale, deux démarrages : 3 onglets restaurés (`shell: term restored tabs=3 active=3`). Le redimensionnement reste celui de la fenêtre terminal existante, borné aux tailles minimales.
- **0.1.609 — Mica/Acrylique (#87)** : la bande de titre blitte le fond d'écran réel puis applique deux passes de flou (`gfx_blur_rect`) et une teinte Mica pour les fenêtres ou Acrylique sombre pour la console. Les coins fondus, boutons réduire/agrandir/fermer, ombres et animations d'ouverture/fermeture existaient déjà et sont revalidés. Preuve QEMU `w11fid` : journaux `wm: mica title blur real` et `wm: acrylic title blur real`. Ce n'est pas un flou gaussien en espace linéaire : c'est un flou local réel sur la portion visible du fond.
- **0.1.610 — Menus bureau/Explorateur et Démarrer (#85)** : le menu contextuel du bureau comporte désormais 9 entrées, dont `Ouvrir dans le Terminal` et `Propriétés` (dossier `/Bureau`). Les sous-menus Nouveau/Trier/Affichage, le menu contextuel de l'Explorateur et le menu Démarrer (recherche, épinglés, tous les programmes, alimentation) existaient déjà ; validés par `w11fid`, `ctxmenu` et `start`.
- **0.1.611 — Paramètres (#83)** : sections Réseau, Applications installées, Comptes, Heure et langue, Personnalisation (fonds d'écran, thèmes, accent) déjà présentes avec persistance `/settings.ini` et miroir FAT ; l'en-tête Applications devient `Applications installées` (i18n fr/en). Revalidé par `settings` (thème, accent, taille d'icônes, format d'heure conservés après redémarrage) ; les scénarios `network`, `accounts` et `theme` existent dans `tools/qemu/qemu-desktop.py`.
- **0.1.612 — Explorateur (#86)** : ruban Accueil, volet de navigation, copier/couper/coller/renommer/supprimer réel, corbeille avec restauration, lecteurs et raccourcis clavier déjà présents. Revalidé sur l'ISO finale par `exribbon` (vert : copie, coupe, collage, renommage, suppression, nouveau dossier, actualisation, tri et affichage) ; captures réelles ajoutées.
- **0.1.613 — Barre des tâches (#82)** : ajout d'un bouton Widgets à gauche de la barre et d'un panneau acrylique réel (horloge et date RTC, ville météo configurée, agenda vide), fermeture au clic extérieur. La barre de recherche, les notifications, la zone de notification avec horloge RTC et l'aperçu réel des fenêtres au survol existaient déjà ; validés par `w11fid` (aperçu `wm: tasktip show` + `wm: thumbnail preview win=`) et `lot44keys` (Alt+Tab, Win+D, Win+E, Ctrl+Shift+Esc, Win+L).

Captures réelles de ce lot (QEMU 1024x768, converties en PNG depuis les captures brutes) : `captures/w11-terminal-onglets.png`, `captures/w11-widgets.png`, `captures/w11-barre-apercu.png`, `captures/w11-menu-bureau.png`, `captures/w11-parametres.png`, `captures/w11-explorateur-ruban.png`, `captures/w11-start.png`, `captures/w11-alt-tab.png`.


## Lot Windows 11 0.1.636 (issue #96)

- Terminal Windows : onglets multiples, Ctrl+Tab et Ctrl+Shift+Tab, commande `wt`, profils `cmd`, `powershell` et `libre` (custom), menu contextuel complet (Nouvel onglet, Fermer l'onglet, Copier, Coller, Diviser, Tout selectionner, Effacer, Fermer la fenetre), volet divise reel avec deux surfaces independantes, persistance des onglets et de l'historique des commandes dans `/term.ini`. Preuve QEMU : nouveau scenario `termw11` sur l'ISO 0.1.636, deux demarrages, `shell: split open`, `shell: copy none`, `shell: tab cycle next 1/2 cmd`, `shell: tab cycle prev 2/2 custom`, `shell: term restored tabs=2 active=2 hist=3` puis Up/Entree rejoue la commande restauree. Scenario `termwin` rejoue vert.
- Parametres : pages reelles persistantes (theme, accent, taille d'icones, format d'heure, reseau, comptes, applications, heure et langue) deja presentes ; `settings` rejoue vert sur l'ISO 0.1.636 (theme/accent/taille/format conserves apres redemarrage). La capture `captures/w11-636-parametres.png` montre la fenetre Parametres reelle.
- Explorateur : navigation, ruban, adresse, tri, copier/couper/coller, renommer, supprimer, corbeille et lecteurs deja presents ; `exribbon` rejoue vert (copie, coupe, collage, renommage, suppression, nouveau dossier, actualisation, tri et affichage). Capture `captures/w11-636-explorateur.png`.
- Menu Demarrer et barre des taches : epinglage/reepinglage et tuiles persistants (`startpin` vert), menu Demarrer avec recherche et epingles (`start` vert), fenetres groupees et menu de groupe (`taskgroup` vert), apercus au survol et widgets (`w11fid` vert), zone de notification avec horloge RTC et icones. Captures `captures/w11-636-start.png`, `captures/w11-636-taches-groupees.png`, `captures/w11-636-mica-barre.png`.
- Mica et ombres : la bande de titre blitte le fond d'ecran et applique un flou reel (`gfx_blur_rect`, deux passes) avec teinte Mica/Acrylique ; preuve journal `wm: mica title blur real` et `wm: acrylic title blur real` dans `w11fid`. Les ombres de fenetres existantes sont conservees. Limite honnete : le flou est local a la bande de titre, pas un flou gaussien de toute la surface de la fenetre.
- Captures reelles du lot : `captures/w11-636-terminal.png`, `captures/w11-636-terminal-onglets.png`, `captures/w11-636-mica-barre.png`, `captures/w11-636-parametres.png`, `captures/w11-636-explorateur.png`, `captures/w11-636-start.png`, `captures/w11-636-taches-groupees.png`.

## Lot applis Windows 11 — Photos (0.1.651)

Photos garde ses fonctions existantes (navigation, zoom 50–200 %, rotation 90°,
recadrage souris, retournements H/V, diaporama 3/5/10 s, informations, tri
nom/date, plein écran, Enregistrer) et gagne trois fonctions réelles :

- **Effets** : boutons « N&B » et « Sepia » dans une troisième rangée de la
  barre de commandes, touches `b` et `e` ; l'effet s'applique aux pixels réels
  de l'image, s'affiche tout de suite et s'enregistre dans le BMP avec
  l'image. Un instantané interne permet de revenir à l'image d'origine tant
  qu'aucun recadrage, retournement ou redimensionnement n'a eu lieu (journal
  `photo: effect normal`).
- **Redimensionnement réel** : boutons « x0.5 » et « x2 » (touches `9` et `0`)
  qui rééchantillonnent l'image (dimensions divisées ou doublées, rotation
  appliquée puis remise à 0, limites 8 px à 640×480). Le résultat est
  enregistrable et relu après réouverture (journal
  `photo: resize 240x320 -> 120x160`).
- **Définir comme arrière-plan** : bouton « Arriere-plan » (touche `w`) qui
  appelle `settings_wall_image_set()` : le fichier affiché devient le fond du
  bureau et le choix est écrit dans `/settings.ini` (journaux
  `photo: wallpaper …`, `settings: wallpaper image …`,
  `wm: wallpaper image …`).

Preuve QEMU : nouveau scénario `photoeffects` (vert sur l'ISO 0.1.651) :
N&B, sépia, retour Normal, N&B puis redimensionnement 50 %, Enregistrer
(BMP 120x160), x2 (retour 240x320), arrière-plan réellement appliqué et
sauvegardé. Captures réelles : `captures/photos-effets-nb.png`,
`captures/photos-redimensionne.png`, `captures/photos-arriere-plan.png`.
Scénarios existants `photobrowse` et `photocropflip` rejoués verts.
Limites : effets destructifs comme les retournements (pas d'aperçu non
destructif hors de l'instantané Normal), pas de redimensionnement libre en
pixels ni de recadrage à ratio fixe.

## Lot applis Windows 11 — Calculatrice (0.1.653)

La Calculatrice garde ses modes Standard, Scientifique, Programmeur,
Conversion, Date, son historique et sa mémoire, et gagne un vrai mode
**Graphique** :

- Bouton « Graphique » entre Date et Programmeur, touche `g` pour entrer et
  sortir (journaux `calc: mode graphique`, `calc: mode standard`).
- Champ de fonction `y = f(x)` : saisie au clavier de `x`, des chiffres, de
  `+ - * / ^ ( ) . %`, et de jetons `s` (sin), `o` (cos), `t` (tan), `l`
  (ln), `r` (sqrt), `p` (pi), `e` ; `c` efface, Retour arrière corrige.
- Tracé réel : le parseur fixe accepte la variable `x` et évalue la fonction
  pour chaque colonne de pixels (161 points) ; les trigonométries du mode
  graphique sont en radians (sinusoïde correcte sur ±5). Grille, axes et
  courbe sont dessinés avec les couleurs Windows 11.
- Plages ±5, ±10, ±20, ±40 : boutons `-5/+5`, `-10/+10`, `-20/+20`,
  `-40/+40` ou touche `z` (cycle) ; bouton « Tracer » ou Entrée pour tracer
  et journaliser `calc: graph fonction …`, `calc: graph trace … plage N
  points N`, `calc: graph plage N`. Une fonction invalide est refusée
  (`calc: graph fonction invalide`), une fonction vide donne
  `calc: graph fonction vide`.
- Persistance : `graph`, `graph_range`, `graph_fn` sont écrits dans
  `/calc.ini` et restaurés à la réouverture (mode Graphique, fonction et
  plage).

Preuve QEMU : nouveau scénario `calcgraph` (vert sur l'ISO 0.1.653) :
passage par le bouton Graphique, `x*x-4` tracé avec 60 points en ±10,
plages ±20, ±40 (touche z), ±5, `sin(x)` tracé avec 160 points, `xx`
refusé, fermeture/réouverture avec mode et fonction restaurés. Scénarios
`calcsci` et `calchistory` rejoués verts. Captures réelles :
`captures/calculatrice-graphique.png`,
`captures/calculatrice-graphique-sin.png`,
`captures/calculatrice-graphique-reouverture.png`.
Limites : pas de zoom au clavier sur une plage libre, pas de défilement de
la grille ni de table de valeurs ; les fonctions sont celles du parseur
existant (sin/cos/tan/log/ln/sqrt/pi/e, puissances entières).

## Lot applis Windows 11 — Paint (0.1.657)

Paint garde ses outils (pinceau, ligne, rectangle, ellipse, pot de peinture,
gomme, sélection/déplacement, texte, pipette), sa palette, son annulation
8 niveaux, son zoom 100/200/400 %, sa taille d'image et ses dialogues
fichier, et gagne trois fonctions réelles :

- **Rétablir (Redo)** : pile de rétablissement de 8 niveaux alimentée par
  Annuler (les pixels et les dimensions d'image sont mémorisés) ; toute
  nouvelle modification vide la branche rétablir. Touche `j` ou `Ctrl+Y`
  (code 25), ou bouton « Retablir » dans la barre d'état. Journaux
  `paint: redo remaining N`, `paint: redo N left`, `paint: redo empty`.
- **Rogner sur sélection** : bouton « Rogner » (ou touche `g`) qui remplace
  l'image par la zone sélectionnée (coordonnées bornées à l'image), efface la
  sélection et journalise `paint: crop LxH at X,Y`, `paint: image size LxH`,
  `paint: changed` ; sans sélection, `paint: crop empty`.
- **Retourner H/V** : bouton « Retour H » (touche `h`) et bouton « Retour V »
  (touche `p`) qui retournent réellement les pixels de l'image (miroir
  horizontal ou vertical), journalisent `paint: flip horizontal` /
  `paint: flip vertical`, `paint: changed`, et s'annulent comme toute
  modification.
- Correction liée : le décodeur PNG indexé lisait les lignes avec une largeur
  fixe de 320 px au lieu de la largeur réelle de l'image ; il utilisait donc
  mal tout PNG plus étroit (image rognée). Il lit maintenant une ligne =
  octet de filtre + largeur réelle de l'image, pour les PNG indexés comme
  RGB.

Preuve QEMU : nouveau scénario `paintedit` (vert sur l'ISO 0.1.657) : trait
rouge, `paint: redo empty` avant tout Annuler, Annuler/Rétablir par `j`,
bouton Retablir et `Ctrl+Y`, pipette rouge ; sélection 101x81 rognée par le
bouton Rogner (`paint: image size 101x81`), pipette 40,10 rouge (coordonnées
décalées) ; Retour H par `h` (pipette 60,10 rouge), Retour V par le bouton
(pipette 60,70 rouge, 60,10 blanche), Retour H par le bouton (pipette 40,70
rouge) ; Enregistrer `/docs/rogne.png`, réouvrir, pipette 40,70 rouge ;
Rogner sans sélection → `paint: crop empty`. Scénarios existants `paintools`,
`paintselect`, `paintresize` et `paintclipresize` rejoués verts. Captures
réelles : `captures/paint-retablir-rogner.png`,
`captures/paint-rogne-relu.png`.
Limites : les boutons d'action sont dans la barre d'état (la barre d'outils
et la colonne d'outils sont pleines) ; Rogner n'a pas de poignées de
redimensionnement de sélection ; Retourner H/V efface la sélection courante.


## Lot Windows 11 0.1.661 (issue #102)

- Flou Mica/Acrylique pleine surface : `draw_window` copie le fond d'ecran sous tout le cadre interieur, applique deux passes de `gfx_blur_rect`, teinte avec Mica (clair) ou Acrylique (console) et redessine le bord arrondi. Les surfaces translucides (terminal, liste Explorateur, pages Parametres) laissent voir le bureau floute sur toute la fenetre, pas seulement dans la barre de titre. Journaux : `wm: mica surface blur real`, `wm: acrylic surface blur real` ; captures `captures/w11-661-terminal-divise.png`, `captures/w11-661-parametres-personnalisation.png`, `captures/w11-661-explorateur.png`.
- Terminal : clic dans un panneau du volet divise pour basculer le focus et la saisie (`shell_term_split_click`, journaux `shell: split pane left` puis `shell: split pane right`). Preuve `w11fid2` : `ver` tape a gauche donne `shell: ver 0.1.661`, `cls` tape a droite apres clic, et `termw11` rejoue vert (onglets, historique, /term.ini).
- Parametres : navigation reelle sur Systeme, Personnalisation, Reseau, Comptes, Applications, Mises a jour et Confidentialite dans `w11fid2`. Les reglages s'appliquent : accent violet (`wm: accent 3`), taille d'icones 2 (persistee apres redemarrage), nouvel interrupteur Confidentialite « Enregistrer les cookies » qui bloque reellement `Set-Cookie` et l'en-tete `Cookie` dans `http.c`, efface les cookies existants et persiste (marqueur `/privacy_cookies_off`, deuxieme demarrage : `privacy_cookies=0`). Captures `captures/w11-661-parametres-*.png`.
- Explorateur : barre d'adresse (`C:/Users/user/Documents/Lot661` -> `wm: explorer address docs/Lot661`), copier/coller (`wm: explorer paste ... alpha - Copie.txt`), renommage (`alpha.txt -> renomme.txt`), nouveau dossier (`Dossier661`), suppression vers Corbeille (`wm: explorer recycle ...`), vue Corbeille et restauration (`trash: restore selected ok=1`). Captures `captures/w11-661-explorateur.png`, `captures/w11-661-corbeille.png`.
- Limites honnetes : le flou pleine surface est un flou local en espace d'ecran sur le fond d'ecran (pas un flou gaussien lineaire ni un echantillonnage des autres fenetres) ; les reglages deja presents restent ceux de main et seule la Confidentialite recoit un nouveau reglage persistant ; l'accent applique immediatement est persistant, prouve par le scenario `settings` corrige au lot 0.1.682 (accent violet `accent=2` apres redemarrage).


## Lot applis Windows 11 — Barre des tâches, pastille de recherche (0.1.668, issue #82)

La barre des tâches existante (Widgets, notifications, horloge RTC, zone de
notification, aperçus réels au survol) est conservée et complétée par la
**barre de recherche Windows 11** : une pastille arrondie de 160 px avec la
loupe et le texte « Rechercher » (i18n fr/en, clé `search`) remplace le
simple bouton icône de 44 px. La largeur entre dans le calcul du groupe
centré (`taskbar_group_x`), les cibles de clic (`task_button_at`,
`tb_button_index_from_mx`) et le rendu lisent les mêmes constantes, et
`wm: start x N` continue de publier la position réelle du groupe. Le harnais
`tools/qemu/qemu-desktop.py` applique la même géométrie (`tb_group_w`,
`tb_first_app_off`, `tb_search_pill_x`).

Preuve QEMU sur l'ISO 0.1.668 : `w11fid` (pastille cliquée → `wm: search
opened`, saisie « note » filtrant sur Bloc-notes et fichiers, capture,
Échap → `wm: search closed`, en plus de Mica/Acrylique, menu bureau, Widgets
et aperçu au survol), `lot44keys` (Alt+Tab, Win+D, Win+E, Ctrl+Shift+Esc,
Win+L) et `taskbarclock` (clic droit horloge → Ajuster la date et l'heure,
clic droit volume → mélangeur par application) verts. `make` et
`make test-cxx` verts.

Limites honnêtes : la recherche filtre cinq applications fixes, les pages de
Paramètres et les fichiers du VFS (pas toute l'archive du menu Démarrer) ;
Widgets affiche la ville météo configurée « hors ligne » et un agenda vide
(aucun bulletin réseau ni magasin d'événements) ; le panneau de recherche
garde sa présentation 420×320 existante.

Captures réelles : `captures/w11-82-widgets.png`,
`captures/w11-82-recherche.png`, `captures/w11-82-apercu.png`.


## Lot applis Windows 11 — Paramètres : Réseau, Applications installées, Comptes, Heure et langue (0.1.676, issue #83)

Les quatre pages du lot sont réelles et journalisent leur état.

- Réseau : bandeau honnête (Connecté / Non connecté / Déconnecté carte
  coupée) d'après `setting_net_enabled`, `net_link_up()` et
  `net_lease_valid()`, adresses du bail DHCP ou `-` carte coupée, ligne
  Lien/Adressage, journal `settings: network state enabled=… link=… lease=…
  mode=…`. Bouton `Désactiver le réseau` / `Activer le réseau`
  (`settings_toggle_net`, journaux `settings: reseau desactive|actif`).
  `Tester la connexion` et `Renouveler` disent la vérité carte coupée
  (`settings: network test skipped disabled`, `renew skipped disabled`) au
  lieu de lancer une requête vouée à l'échec.
- Applications installées : liste réelle des exécutables de `/bin` (160 sur
  l'ISO) avec taille réelle par application, `Taille totale`, pagination
  décimale `Page 1/7`, unités o/Ko/Mo ou B/KB/MB selon la langue, journal
  `settings: apps total size=`.
- Comptes : avatar de repli avec l'initiale du compte (disque accentué) quand
  aucune photo n'est choisie, type de compte, nom et nom affiché, PIN, photo,
  ajout de compte et mot de passe ; journal `settings: account state name=…
  display=… type=… photo=… avatar=…`.
- Heure et langue : format 24/12 h, langue fr/en qui change toute l'interface
  (rail, titres, libellés, unités, barre des tâches), fuseau, premier jour,
  ville météo ; journal `settings: time_language state time24=… lang=… tz=…
  firstday=…`.
- 70 clés i18n fr/en ajoutées dans `src/kernel/ui/desktop/i18n.c`.
- Cohérence premier démarrage : `langue=fr` de `/etc/reglages.ini` est lu et
  appliqué à i18n avant l'OOBE ; la page Heure et langue ne montre plus
  « English » sélectionné avec une interface française.

Preuve QEMU sur l'ISO 0.1.676 : nouveau scénario `settings83` (ouverture des
quatre pages par le rail, bascule réseau et test honnête, listes et tailles
réelles, avatar initiale, bascule de langue et 12 h), `timelang` rejoué vert.
`make` et `make test-cxx` verts. Doc `docs/apps/PARAMETRES.md`, 7 captures
réelles `captures/parametres-83-*.png`.

Limites honnêtes : Wi-Fi sur table fixe de trois réseaux (pas de scan radio),
fuseaux sur table fixe de huit entrées, avatar initiale redessinée (pas
d'image), seuls les programmes de `/bin` sont listés dans Applications
installées, et les pages Paramètres hors de ce lot gardent surtout des
libellés français. Le scénario historique `settings` est corrigé dans le lot 0.1.682 (issue #137).

## Lot Windows 11 0.1.682 (issue #137)

- **Accent persistant (point 1)** : `settings_apply_theme_css()` etait appele apres la lecture de `/settings.ini` et reecrivait `setting_accent` avec le `#0078d4` par defaut de `/etc/theme.css`, ce qui remettait l'accent a 0 a chaque demarrage. Les defauts CSS sont maintenant appliques avant le parse INI : un accent enregistre gagne. Scenario `settings` vert sur l'ISO 0.1.682 : taille d'icones 2, format 12 h et accent violet (`accent=2`, `wm: accent 3`) apres redemarrage. Capture `captures/w11-682-accent-persistant.png`. Limite : le theme CSS reste la source des valeurs non presentes dans `/settings.ini`.
- **Scenario exribbon (point 2)** : le scenario a ete raccourci (copier/coller, couper/coller, supprimer, renommer, nouveau dossier, actualiser, tri date, affichage icones) pour rester sous la limite de 100 s. Vert sur l'ISO 0.1.682. Capture `captures/w11-682-exribbon.png`.
- **Mica local par fenetre + volet divise redimensionnable (point 3)** : avant de peindre une fenetre, le composeur echantillonne les pixels reellement composes derriere elle (bureau, icones, fenetres inferieures) dans une surface de travail, puis applique le flou Mica/Acrylique local et la teinte. Titre et corps utilisent cet echantillon local ; journaux `wm: mica local backdrop real`, `wm: acrylic local backdrop real`. Le separateur du terminal divise est une poignee de 16 px : glisser met a jour le pourcentage gauche (15 a 85 %) et redessine les deux panneaux ; journaux `shell: split drag start`, `shell: split resize pct=N`, `shell: split resized pct=N`. Scenario `mica682` vert : echantillonnage local present pour Parametres (Mica) et terminal (Acrylique), glisser du separateur de 50 % vers environ 28 %, puis clic panneau gauche et `ver` repond `0.1.682`. Captures `captures/w11-682-mica-local.png`, `captures/w11-682-terminal-redimensionne.png`. Limite : echantillonnage par lecture pixel de la surface composee, flou en espace d'ecran (deux passes de boite 5x5), pas de flou gaussien separe ni de decalage de fond Windows.
- **Barre des taches (point 4)** : les fonctions livrees en 0.1.668 sont revalidees sur l'ISO 0.1.682 par `taskbar682` : icones epinglees, survol avec infobulle et apercu reel de la fenetre (`wm: tasktip show`, `wm: thumbnail preview win=`), clic droit avec liste de taches, fichiers recents et actions Epingler/Fermer (`wm: jumplist opened`, `wm: jumplist app`, `wm: taskbar pinned`), cloche et centre de notifications (`wm: notifications opened`), clic droit horloge (`wm: clock context menu`), calendrier/alarmes (`wm: calendar opened`). Captures `captures/w11-682-barre-apercu.png`, `captures/w11-682-barre-jumplist.png`, `captures/w11-682-notifications.png`, `captures/w11-682-centre-notifications.png`. Limite : la barre reste celle de main 0.1.680 pour le rendu ; ce lot ajoute la preuve et le lancement des apps depuis Executer.
- **Camera de bout en bout (point 5)** : chaque photo prise dans Camera est ecrite en BMP 24 bits reel (160x120, 57 654 octets) dans `/Images/CameraN.bmp` sur le disque de donnees, journalisee `camera: wrote /Images/Camera1.bmp bytes=57654`, visible depuis le shell (`ls /Images`) et persistante apres redemarrage (deuxieme demarrage du scenario `camera682` vert). Capture `captures/w11-682-camera.png`, `captures/w11-682-camera-fichier.png`, `captures/w11-682-camera-reboot.png`. Limite : aucune webcam n'est exposee par le noyau, l'image enregistree est l'image de test de l'application ; la video reste une duree en galerie, pas un fichier.
- **Bloc-notes de bout en bout (point 5)** : enregistrement verifie par le scenario `notesave` vert sur l'ISO 0.1.682 : Enregistrer sous UTF-8/ANSI et CRLF/LF, `Ctrl+S` ecrit `/docs/notesave.txt` et affiche Enregistre, octets verifies. Capture `captures/w11-682-bloc-notes-enregistre.png`. Limite : comportement de main 0.1.680, aucune modification du Bloc-notes dans ce lot.
- **Executer** : la liste blanche de la boite Executer accepte maintenant `camera`, `contacts`, `phone`/`telephone`, `todo`/`taches` (ils etaient deja dans le gestionnaire de lancement mais refuses par Executer). Preuve : `camera682` lance Camera par Win+R.

## Lot Windows 11 — Menus contextuels (0.1.684, issue #85)

- **Bureau** : ajout de l'entrée directe `Nouveau dossier` (ligne 4, création
  réelle dans `/Bureau` puis renommage à la saisie) ; le menu compte dix
  entrées (`wm: desktop menu affichage trier-par actualiser nouveau
  nouveau-dossier coller parametres-affichage personnaliser terminal
  proprietes`). `Coller` est grisé sans presse-papiers et un clic dessus ne
  ferme pas le menu.
- **Icône de bureau** : `Renommer` remplace le nom courant à la saisie et
  renomme réellement sur le VFS (`wm: desktop rename /Bureau/A -> /Bureau/B`),
  `Supprimer` envoie à la Corbeille (`wm: desktop file deleted …`),
  `Propriétés` ouvre la fiche réelle et `Échap` la ferme.
- **Explorateur** : menu fichier à seize entrées ; `Coller` est grisé et
  inerte quand le presse-papiers est vide (souris et clavier), `Renommer`
  (`wm: explorer rename …`) et `Supprimer` (`wm: explorer recycle …`) agissent
  sur le VFS.
- **Barre des tâches** : nouveau menu de zone vide : `Gérer les fenêtres >`
  (sous-menu réel des fenêtres ouvertes, `wm: taskbar window pick <titre>`),
  `Paramètres de la barre des tâches` (`wm: taskbar settings`, Paramètres >
  Personnalisation), `Gestionnaire des tâches`, `Afficher le bureau`,
  `Afficher côte à côte`, `Empiler les fenêtres`. Entrées grisées : `Gérer
  les fenêtres` sans fenêtre, côte à côte / empiler avec moins de deux
  fenêtres.
- **Fermeture et position** : `Échap` ferme le sous-menu puis le menu, un
  clic ailleurs ferme le menu ; menus et sous-menus restent dans l'écran
  (bords droit et bas).
- **Correctif VFS** : `tmpfs_rename_dir` terminait mal le nom du dossier
  renommé (ancienne fin conservée, « Dossier85ossier ») ; le `\0` est posé
  après la copie du nouveau nom.
- **Scénario QEMU `ctx85`** (nouveau) sur l'ISO 0.1.684 ; `deskctx`,
  `ctxkey11`, `exctxkey11` et `exfilemenu` rejoués verts (motifs de journal
  mis à jour : nouvelle chaîne du menu bureau, Corbeille ou Recycle Bin selon
  la langue de l'interface). `make` et `make test-cxx` verts. Doc
  `docs/apps/MENUS-CONTEXTE.md` (section #85), 8 captures réelles
  `captures/ctx85-*.png`.

Limites : les libellés du menu du bureau mélangent encore libellés français
fixes (`Affichage`, `Actualiser`, `Personnaliser`) et libellés traduits
(`New folder`, `Display settings`, `Paste`) quand l'interface est en anglais ;
le menu d'une icône de bureau et le menu de l'Explorateur gardent leur cadre
rectangulaire existant ; le menu de la barre des tâches ne se pilote pas aux
flèches (la traduction clavier de `keyboard.c` vise le menu du bureau et
celui de l'Explorateur) ; le sous-menu `Gérer les fenêtres` est plafonné à
huit fenêtres. Le terminal (#84) n'a pas été commencé : la liste de ce qu'il
faudrait est dans `docs/apps/MENUS-CONTEXTE.md`.

## Lot Windows 11 0.1.692 (lot 0.1.684, issue #143)

- **Flou local gaussien réglable (point 1)** : `gfx_blur_rect` n'est plus deux passes de boîte 5x5. Il applique un vrai noyau gaussien séparable (poids gaussiens 16 bits précalculés, sigma = rayon / 3, passe horizontale puis passe verticale, bords bornés). Le rayon se règle dans Paramètres > Personnalisation > Effets > « Flou Mica (gaussien) » avec les préréglages 2, 4, 6, 8, 10 (défaut 4), est enregistré dans `/settings.ini` (`flou=`) et réappliqué au démarrage (`gfx_blur_set_radius`). Scénario `gauss684` vert sur l'ISO 0.1.692 : clic préréglage 8 (`settings: blur radius 8 gaussian`), application immédiate (`wm: mica offset ... blur=8`), persistance après redémarrage (`blur=8` relu et appliqué). Captures `captures/w11-684-flou-gaussien.png`, `captures/w11-684-flou-reboot.png`. Limite : les anciens appels qui doublaient le flou ont été ramenés à une passe ; le rayon est global aux surfaces Mica/Acrylique, pas par application.
- **Décalage du fond Mica (point 2)** : l'échantillon local composé derrière chaque fenêtre est prélevé avec un décalage de parallaxe qui suit la position de la fenêtre (`dx = x / 4`, `dy = y / 4`, coordonnées source bornées à l'écran). Journal `wm: mica offset x=... y=... dx=... dy=... blur=... bg=...` (et `wm: acrylic offset ...` pour le terminal), émis quand la position, le type ou le rayon change. Scénario `offset684` vert : fenêtre Paramètres déplacée à la souris de x=90 à x=204, le journal passe de `dx=22 dy=20` à `dx=51 dy=14`, ce qui prouve que le décalage du fond suit la fenêtre. Captures `captures/w11-684-mica-avant.png`, `captures/w11-684-mica-apres.png`. Limite : parallaxe de 25 % sur le fond composé local, pas un décalage signé Windows par moniteur.
- **Contacts de bout en bout (point 3)** : champ de recherche insensible à la casse (nom, téléphone, e-mail, groupe) et formulaire « Nouveau contact » à 4 champs (nom, téléphone, e-mail, groupe), au clavier (N, Tab/Entrée, Échap) ou à la souris, avec enregistrement persistants dans `/Users/<user>/contacts.txt` (12 contacts max). Scénario `contacts684` vert : création de « Zoe Test » (6 contacts), recherche `zoe` = 1 résultat, puis après redémarrage `contacts: loaded 6 contacts`, recherche `zoe` = 1 et fiche retrouvée. Captures `captures/w11-684-contacts.png`, `captures/w11-684-contacts-recherche.png`, `captures/w11-684-contacts-reboot.png`. Limite : pas d'édition ni de suppression d'un contact existant.
- **Téléphone avec journal d'appels (point 3)** : appel simulé et raccrochage par le bouton, durée mesurée, écriture dans `/Users/<user>/calls.txt` et relecture au démarrage. Scénario `phone684` vert : appel d'Amina Diallo, journal 1 appel sortant, `calllog: loaded 1 calls` et `phone: journal 1 calls` après redémarrage. Captures `captures/w11-684-telephone.png`, `captures/w11-684-telephone-appel.png`, `captures/w11-684-telephone-reboot.png`. Limite : appel simulé, pas de réseau téléphonique réel.
- **To Do avec ajout et coche persistants (point 3)** : ajout d'une tâche par le champ du bas puis coche par clic sur la case, état écrit dans `/Users/<user>/todo.txt`. Scénario `todo684` vert : « Acheter du pain » ajoutée (`tasks=5`), cochée (`done=1`), puis après redémarrage `todo: loaded 5 tasks` et `todo: task 4 ... done=1 ... title=Acheter du pain`. Captures `captures/w11-684-todo.png`, `captures/w11-684-todo-reboot.png`. Limite : échéance initialisée à aujourd'hui, pas de suppression de tâche.
- **Caméra sans périphérique (point 4)** : la fenêtre affiche un message explicite « Aucune caméra détectée » avec le texte « Branchez une webcam puis rouvrez Caméra. Image de test affichée. » et le journal `camera: no camera device detected, test frame fallback`, tout en gardant l'image de test en repli et la photo BMP réelle. Scénario `camera684` vert : message présent, photo `/Images/Camera1.bmp` (57 654 octets) toujours écrite. Capture `captures/w11-684-camera.png`. Limite : le noyau n'expose aucun périphérique caméra, donc le repli image de test est toujours utilisé ; la vidéo reste simulée.
- **Non-régression accent (point 5)** : scénario `settings` rejoué vert sur l'ISO 0.1.692 (taille d'icônes 2, format 12 h, accent 2 persistants après redémarrage, `wm: accent 3`). Capture `captures/w11-684-settings.png`.

## Lot Windows 11 0.1.701 (terminal, issue #84)

- **Tampon d'écran avec historique réel** (`src/kernel/ui/desktop/shell.c`) :
  chaque ligne qui sort du haut de la grille vivante part dans un anneau de
  400 lignes par surface de terminal (`TERM_HIST_MAX`), alloué seulement pour
  les surfaces terminal (`sb_on`). La vue remonte dans cet historique avec la
  molette (3 lignes par cran) et Maj+Page haut / Maj+Page bas (12 lignes) ;
  un bandeau `DEFILEMENT n/total PG BAS POUR REVENIR` remplace l'invite tant
  que la vue est en arrière, et toute touche tapée revient à la vue active.
  Journaux `shell: scrollback view n/total`, `shell: scrollback live`. Le
  sélecteur clavier étendu consomme les paramètres xterm (`ESC [ 5 ; 2 ~`
  pour Maj+Page haut). La sélection souris ne s'applique qu'à la vue active.
- **Redimensionnement sans perte** : `shell_draw()` reçoit la hauteur du corps
  de la fenêtre et recalcule le nombre de lignes vivantes (4 à 32,
  `SHELL_ROWS_MAX`). Une fenêtre plus haute affiche plus de lignes ; une
  fenêtre plus courte pousse les lignes en trop dans l'historique au lieu de
  les jeter, et elles réapparaissent par défilement ou en agrandissant.
  Journal `shell: terminal resize rows=N cols=62`. La grille logique reste à
  62 colonnes : une fenêtre plus étroite coupe l'affichage à droite, sans
  perdre le contenu.
- **Retour à la ligne automatique** : `surf_row()` découpe toute ligne plus
  longue que la grille en lignes de continuation (journal
  `shell: line wrapped`), et la ligne d'écho de l'invite n'est plus tronquée
  (jusqu'à 124 caractères).
- **Curseur clignotant** : bloc vert allumé/éteint toutes les 500 ms (phase
  lue sur `timer_ticks()`, 100 Hz) ; phase éteinte = le caractère sous le
  curseur est affiché. `shell_dirty()` demande un repaint au changement de
  phase. Journaux `shell: cursor blink on/off`.
- **Copier-coller** : sélection souris (surlignage bleu), `Ctrl+C` sur une
  sélection copie, `Ctrl+Maj+C` copie (octets internes 28 envoyés par
  `keyboard.c` quand le terminal a le focus et qu'aucun programme ne lit
  stdin ; journal `shell: ctrl-shift-c`), `Ctrl+Maj+V` colle (octet 30 ;
  journal `shell: ctrl-shift-v pasted '...' (N bytes)`), `Ctrl+V` colle comme
  avant. Le menu contextuel du clic droit (8 entrées depuis #85) sert
  `Copier` (ligne 2), `Coller` (ligne 3) et `Tout sélectionner` (ligne 5).
  `Tout sélectionner` couvre l'historique et la grille (`shell: select all
  lines=N`, surlignage des lignes visibles) et `Copier` copie ensuite tout le
  tampon (`shell: selection copied N bytes`). `Coller` via le menu passe par
  le même chemin que `Ctrl+V` (`shell: pasted '...' (N bytes)`).
- **Commandes réelles** : `cls`, `title`, `help`, `ver` dans le terminal ;
  `ver` affiche `WINDCLONE [VERSION 0.1.701]`.
- **Scénario QEMU `term84`** (nouveau) sur l'ISO 0.1.701 : écho long replié
  (`shell: line wrapped`), quatre `help` puis `ver`, Maj+Page haut (vue
  12/400), molette (vue 15/400), Maj+Page bas (retour 0/400), bord bas tiré
  de +45 px (`rows=20`) puis de -170 px (`rows=10`) avec défilement qui
  retrouve le contenu poussé dans l'historique, sélection souris de `VER`,
  `Ctrl+Maj+C` / `Ctrl+Maj+V`, `Ctrl+C` sur sélection, menu contextuel
  (`Copier` 3 octets, `Coller` puis `ver`, `Tout sélectionner` 410 lignes,
  `Copier` 2046 octets). `termwin` et `termw11` rejoués verts (onglets,
  historique de commandes, volet divisé, `/term.ini`). `make` et
  `make test-cxx` verts. Captures réelles (QEMU 1024x768) :
  `captures/term84-autowrap.png`, `term84-defilement.png`,
  `term84-molette.png`, `term84-redimensionne.png`, `term84-reduit.png`,
  `term84-selection.png`, `term84-menu.png`, `term84-tout.png`.

Limites : la copie est plafonnée à 2046 octets par le presse-papiers noyau
(`Tout sélectionner` copie donc le début du tampon, 410 lignes ici) ; la
largeur logique reste 62 colonnes (pas de reflow horizontal, la fenêtre
étroite coupe à droite) ; la sélection souris ne porte que sur la vue active
(pas sur les lignes d'historique défilées) ; `Ctrl+Maj+C` / `Ctrl+Maj+V` ne
sont reconnus que si la fenêtre Terminal a le focus ; les couleurs ANSI
étendues et les séquences de positionnement du curseur ne sont pas gérées
(seule la palette et l'effacement existants) ; le clignotement repaint le
terminal toutes les 500 ms.

## Lot Windows 11 0.1.708 (Explorateur, issue #86)

- **Colonne latérale réelle** (`src/kernel/ui/desktop/explorer.c`) : neuf
  destinations dans l'ordre de Windows 11 — Accueil (fichiers récents),
  Bureau, Documents, Téléchargements, Images, Musique, Vidéos, Ce PC,
  Corbeille — avec compteurs par bibliothèque et navigation au clic
  (journal `explorer: nav pane select <libellé>`, `explorer: library ...`,
  `explorer: recent files count=N`). L'ancienne entrée « Dossiers » est
  remplacée par Accueil. La Corbeille suit la langue active (Corbeille /
  Recycle Bin), dans la barre latérale comme dans `ex_trash_count()`.
- **Barre d'adresse éditable et fil d'Ariane** : un clic dans le champ ou
  `Ctrl+L` passe en édition (journal `wm: explorer address edit`,
  `wm: explorer address edit ctrl-l`), la saisie d'un chemin puis Entrée y
  navigue (`explorer: path typed`, `wm: explorer address ok`,
  `wm: explorer address <chemin>`). Les segments du fil d'Ariane sont
  cliquables (`explorer: breadcrumb <chemin>`).
- **Affichage** : bascule segmentée Détails / Grandes icônes dans la bande
  d'onglets (`wm: explorer view toggle details|grandes icones`,
  `wm: explorer view N`, `wm: explorer view name ...`). Le clic sur les
  en-têtes trie par nom, taille ou date (`wm: explorer sort col N asc A`,
  `wm: explorer order ...`).
- **Sélection multiple** : Maj+clic et Ctrl+clic à la souris ; au clavier
  Maj+Haut/Bas étend la plage (`wm: explorer list nav down <nom> extend`),
  Ctrl+Haut/Bas déplace le seul focus sans vider la sélection
  (`... focus`, `ex_scan()` ne coche plus la ligne focus quand une sélection
  existe déjà), Espace coche/décoche la ligne focus
  (`explorer: select toggle <nom> on|off`, routage de l'espace vers
  l'Explorateur dans `src/kernel/init/kernel.c`). Le parseur CSI de
  `desktop.c` accepte les paramètres xterm des flèches modifiées.
- **Opérations réelles** : Nouveau dossier (dialogue, `wm: explorer mkdir`),
  Renommer (`wm: explorer dialog rename`, `wm: explorer rename a -> b`),
  Supprimer vers la Corbeille depuis le ruban
  (`wm: explorer recycle docs/x -> Corbeille/x`, `trash: moved`, `trash: count N`)
  et Restaurer depuis la Corbeille
  (`wm: explorer restore Corbeille/x -> docs/x`, `trash: restored ...`,
  `trash: restore selected ok=1 failed=0`).
- **Build** : `Makefile` ajoute `src/kernel/include/wcabi.h` aux dépendances
  de `/bin/mpy` (le changement de taille de `struct wc_stat` en 0.1.706
  laissait un binaire mpy périmé ⇒ panique au auto-test Python du boot).
- **Scénario QEMU `expl86`** (nouveau) sur l'ISO 0.1.708 : deux fichiers de
  tailles différentes créés dans Documents, neuf clics de la colonne latérale,
  adresse au clic puis `Ctrl+L`, nouveau dossier `Expl86`, fil d'Ariane,
  bascule Grandes icônes puis Détails, tri nom/taille/date, sélection
  Maj+clic et clavier (Maj+Bas, Ctrl+Bas, Espace) vérifiée par `Ctrl+C`
  (3 fichiers copiés), renommage `Expl86 -> Expl86b`, suppression de
  `expl86-b.txt` vers la Corbeille, restauration, retour dans Documents.
  Captures réelles (QEMU 1024x768) : `captures/expl86-colonne.png`,
  `expl86-nouveau-dossier.png`, `expl86-adresse.png`,
  `expl86-fil-ariane.png`, `expl86-grandes-icones.png`, `expl86-tri.png`,
  `expl86-selection.png`, `expl86-selection-clavier.png`,
  `expl86-corbeille.png`, `expl86-restaure.png`, `expl86-documents.png`.

Limites : la sélection multiple au clavier passe par Maj/Ctrl+flèches et
Espace, pas par Ctrl+A suivi d'un déplacement de focus ; les icônes de la
colonne latérale restent les icônes vectorielles simples existantes ; le
tri porte sur la colonne cliquée (aucun tri secondaire) ; la Corbeille du bureau suit désormais la langue (voir 0.1.719) et
le dossier accepte les deux noms (`Corbeille` et `Recycle Bin`) ; `make test-cxx` conserve 3 échecs préexistants de
`tests/host/tar_tests.sh` liés à l'ordre de lecture du dossier `build/`
sur overlayfs (déjà présents sur `main` 0.1.706, sans lien avec
l'Explorateur).

## Lot applis Windows 11 — Paramètres (0.1.717)

Paramètres gagne une **recherche de pages** en haut du rail (le champ est
devenu un vrai champ de saisie avec l'icône loupe) :

- 18 entrées indexées : les 15 pages du rail (Système, Personnalisation,
  Réseau, Comptes, Applications, À propos, Affichage, Heure et langue, Son,
  Applications par défaut, Accessibilité, Confidentialité, Sécurité, Mise à
  jour, Notifications) plus Stockage, Alimentation et Date et heure. Le
  filtre compare sans tenir compte de la casse le libellé traduit, la clé de
  page et des mots-clés français/anglais (`wifi`, `dns`, `volume`, `theme`,
  `update`, `stockage`, …).
- Le panneau de résultats s'ouvre sous le champ : jusqu'à 8 lignes, la
  première est ouverte par Entrée, ou n'importe quelle ligne par un clic.
  Un pied « Autres résultats : N » signale les correspondances au-delà de 8.
  Sans correspondance, le panneau affiche « Aucun résultat ».
- Clavier : la saisie filtre en direct, Retour arrière efface un caractère,
  Entrée ouvre le premier résultat (`settings: search no match` s'il n'y en a
  aucun), Échap annule l'édition sans fermer la fenêtre. Un clic sur une
  entrée du rail ferme la recherche et navigue ; un clic hors du panneau
  l'efface.
- Journaux série : `settings: search focus`, `settings: search <texte>
  matches N`, `settings: search open <clé>`, `settings: search cancelled`,
  `settings: page stockage`, `settings: page power`.
- La fenêtre Paramètres passe de 640 à 660 px de haut pour afficher les 15
  entrées du rail sous le champ de recherche.

Preuve QEMU : nouveau scénario `settingssearch` (vert sur l'ISO 0.1.717) :
ouverture de Personnalisation, clic dans le champ, `wifi` → 1 résultat
(Réseau) ouvert par clic sur la ligne ; `mise` → 1 résultat (Mise à jour)
ouvert par Entrée ; `soundx` → 0 résultat, Retour arrière → `sound` 1
résultat, Entrée → Son ; `zzz` → 0 résultat et capture du panneau « Aucun
résultat », Échap → `settings: search cancelled` sans fermeture ; `stockage`
→ page Stockage par Entrée ; `applications` → 2 résultats (Applications,
Applications par défaut), clic sur le premier ; `zz` puis clic sur
Personnalisation dans le rail → page Personnalisation. Scénarios Paramètres
rejoués verts : `settings`, `theme`, `taskbarauto`, `storagepage`,
`accenttheme`, `datelangue`, `wifipage`, `soundpage`, `notifpage`
(le thème et l'accent persistants sont couverts par `settings` et `theme`). Captures
réelles : `captures/parametres-recherche-wifi.png`,
`captures/parametres-recherche-aucun.png`,
`captures/parametres-recherche-applications.png`.
Limites : la recherche couvre les 18 pages et non chaque contrôle interne
(interrupteurs, listes) ; pas de surlignage du terme trouvé ; les accents ne
sont pas pliés dans le libellé (« Sécurité » reste trouvé par sa clé
`securite`), et aucun raccourci clavier global ne place le curseur dans le
champ.

tri porte sur la colonne cliquée (aucun tri secondaire). La Corbeille du
bureau suit désormais la langue (voir 0.1.719). `make test-cxx` est vert
depuis 0.1.710 (ordre de parcours trié de `tar`).

## 0.1.719 — Lot applications Windows 11 (issue #87)

- **Mica, coins arrondis, barre de titre thématique (issue #87)** : le fond
  translucide Mica/Acrylique local (échantillon composé derrière la fenêtre,
  flou gaussien réglable, parallaxe 25 %, teinte) est conservé ; il n'est
  appliqué que si le compositeur fournit le flou. En contraste élevé, le
  compositeur est coupé et la fenêtre revient à un fond plein avec le
  journal `wm: mica full fallback solid`. La barre de titre ne prend plus le
  bleu d'accent : elle suit le thème clair (`#F2F2F2`) ou sombre (`#2B2B2B`),
  légèrement relevée sur la fenêtre active, avec les journaux
  `wm: caption follows theme light|dark`. Les coins restent arrondis
  (rayon 8 px, 12 px pour le menu Démarrer et son menu contextuel).
- **Paramètres > Personnalisation** : fond d'écran (Photo/Aurore/Nuit et
  images de `/Images`), couleur d'accent (5 pastilles), thème clair/sombre,
  taille des icônes, flou Mica, animations et taille de l'interface
  modifient l'état réel du bureau et persistent dans `/settings.ini`.
- **Paramètres > Système** : le nom de l'appareil est éditable sur la carte
  (bouton `Renommer`, ou clic sur le nom) ; validé par Entrée, il est
  enregistré (`device=` dans `/settings.ini`), journalisé
  (`settings: device name <nom>`) et appliqué au nom d'hôte `uname`
  (`procfs_sethostname`). La page gagne un curseur **Luminosité** (0 à 100)
é  côté au curseur **Volume** : un clic règle la valeur, journalise
  `settings: brightness <n>` + `wm: brightness <n>` et repeint le voile
  plein écran (luminosité) ou règle le volume du lecteur audio. L'état de
  la page est relu par `settings: system state device=... volume=...
  brightness=...`.
- **Bloc-notes** : Ctrl+S enregistre (dialogue Enregistrer sous si fichier
  sans nom), Ctrl+O ouvre, Ctrl+F recherche (occurrences, suivant/précédent),
  Ctrl+H remplace (un ou tous), le menu Format bascule le retour à la ligne
  automatique (`notewin: format wrap on|off`).
- **Calculatrice** : historique latéral (`h`, sélection et bouton Reprendre),
  pourcentage (`50 % + = 0.5`), mémoire M+/M−/MR/MC avec indicateur M et
  persistance dans `/calc.ini`.
- **Corbeille localisée** : `desktop.c` n'écrit plus `Corbeille` en dur pour
  le dossier, la fenêtre Corbeille, son icône et les glisser-déposer. Le
  dossier, le libellé visible de l'icône du bureau, le titre et le contenu de
  la fenêtre suivent `tr("recycle_bin")` (Corbeille / Recycle Bin), via
  `desktop_lang_changed()` quand la langue change dans Paramètres, et les
  entrées de l'ancien nom restent comptées. Les scénarios `exkeys` et
  `trashrestore` passent localement sur l'ISO 0.1.719.
- **Scénario QEMU `w11apps87`** sur l'ISO 0.1.719 : Mica local et barre de
  titre clair puis sombre, menu Démarrer sombre, fond Aurore + accent vert,
  curseurs luminance/volume, renommage de l'appareil en `W11-LOT87`, relise
  de l'état Système, Bloc-notes (Ctrl+F, Remplacer tout, retour à la ligne
  on/off, Ctrl+S, Ctrl+O), Calculatrice (%, M+, MR, historique) et bureau en
  anglais (`Recycle Bin`). Captures réelles (QEMU 1024x768) :
  `captures/w11apps87-mica-clair.png`, `w11apps87-mica-sombre.png`,
  `w11apps87-menu-sombre.png`, `w11apps87-personnalisation.png`,
  `w11apps87-systeme.png`, `w11apps87-bloc-notes.png`,
  `w11apps87-calculatrice.png`, `w11apps87-corbeille.png`,
  `w11apps87-corbeille-fenetre.png`.

Limites : le nom d'appareil est limité à 31 caractères sans espaces (les
espaces sont retirés comme dans un nom d'hôte) et n'est pas répercuté sur
le bail DHCP ni sur la carte réseau ; la luminosité est simulée par un voile
noir (comme dans le panneau Paramètres rapides), pas par le rétroéclairage
d'un écran physique ; le repli Mica plein est choisi par le contraste élevé
(seul mode sans compositeur côté noyau), pas par une détection matérielle
de GPU.

## 0.1.734 — Interface du bureau en anglais (issue #179)

- **Menu Démarrer localisé** : les libellés des applications épinglées et de
  « Toutes les applications » passent par `tr()` (`app_*` dans `i18n.c`) :
  Calculator, Explorer, Settings, Media Player, Voice Recorder, Notepad,
  Browser, Photos, Task Manager, WordPad, Weather, Paint, etc. quand
  `lang=en`. La liste est triée par libellé affiché localisé
  (`label_cmp` / `label_fold`, accents repliés, nom /bin en départage) et
  journalise `wm: menu label N <libellé>` en plus de `wm: menu row N <bin>`.
  La barre de recherche trouve une application par son nom /bin **ou** par
  son libellé localisé (`app_match`) : `notepad` lance Notepad, `task
  trouve Task Manager. Les applications noyau sans binaire /bin
  (Task Manager, Media Player, WordPad, Weather, Voice Recorder) entrent
  dans la liste prioritaire de « Toutes les applications ». En-têtes,
  résultats, « Récents », « Aucun résultat », « Retour », panneau latéral
  et menu contextuel suivent aussi la langue.
- **Centre de notifications** : icône cloche dans la zone de notification,
  panneau localisé (Notifications, Ne pas déranger, Aucune notification,
  Tout effacer, mois anglais, `notif_from`/`notif_to`), liste avec titre,
  texte et heure, bouton Tout effacer. Le Bloc-notes émet une vraie
  notification à la fermeture avec changements (`note_saved_notif` /
  `note_unsaved_notif` selon Enregistrer ou Ne pas enregistrer, journal
  `wm: notification pushed Notepad`) ; la Calculatrice émet
  `calc_changed_notif` après une modification (`calc_changed`).
- **Barre des tâches** : regroupement des fenêtres par application
  (compteur `wm: tasktip group N <titre>`), aperçu au survol avec vignette et
  indication anglaise `Click: switch  X: close`, clic droit avec Épingler à
  la barre des tâches / Fermer la fenêtre (et Fichiers récents) localisés.
- **Écran de verrouillage** : heure, date (mois localisés), fond, carte de
  session localisée (Keyboard layout, Password, Unlock, Switch user,
  `Enter or click to return to the desktop`). Sans mot de passe ni PIN,
  Entrée (`wm: lock screen enter`) ou un clic n'importe où sur l'écran
  (`wm: lock screen click`) revient au bureau (`wm: unlocked`). Le raccourci
  **Ctrl+Alt+L** (`WC_SYS_LOCK_ALT`, `wm: shortcut Ctrl+Alt+L`,
  `wm: hotkey ctrl-alt-l`) verrouille la session en plus de Win+L.
- **Scénario QEMU `w11desktop`** sur l'ISO 0.1.734 : passage Français ->
  English dans Paramètres > Heure et langue, menu Démarrer anglais (libellés
  épinglés et triés), « Toutes les applications » trié, recherche `notepad`
  et lancement, fermeture du Bloc-notes modifié -> notification réelle,
  centre de notifications et Tout effacer, Ctrl+Alt+L + retour par Entrée
  puis par clic, deux fenêtres `hello` groupées, aperçu au survol, menu
  contextuel Épingler / Fermer la fenêtre. Captures réelles (QEMU 1024x768) :
  `captures/w11desktop-langue-en.png`, `w11desktop-start-en.png`,
  `w11desktop-allapps-en.png`, `w11desktop-search-en.png`,
  `w11desktop-toast-en.png`, `w11desktop-notifications-en.png`,
  `w11desktop-notifications-vide.png`, `w11desktop-lock.png`,
  `w11desktop-bureau-en.png`, `w11desktop-taskbar-preview.png`,
  `w11desktop-taskbar-menu.png`.

Limites : les raccourcis du bureau autres que la Corbeille gardent leurs
libellés français ; la disposition clavier choisie sur l'écran de
verrouillage par défaut est AZERTY (l'indicateur de langue de la barre des
tâches passe à FRA après déverrouillage) ; la notification de fermeture de
la Calculatrice est câblée comme celle du Bloc-notes mais le scénario ne
couvre que le Bloc-notes ; la recherche porte sur les applications et les
fichiers de la racine, pas sur le contenu des documents.

## 0.1.741 — Fin de l'anglais et notifications (issue #184)

- **Libellés du bureau en anglais** : `icon_show_label()` localise les icônes
  intégrées quand `lang=en` (This PC, Documents, Settings, Browser, Recycle
  Bin, Install WindClone, Snipping Tool, Calculator, etc.) sans changer le nom
  canonique stocké dans `icons[]`, `/desktop.ini` et les journaux. Le
  renommage démarre avec le libellé visible, le tri par nom compare les
  libellés visibles, le nouveau dossier s'appelle `New folder` et le nouveau
  document texte `New text document`.
- **Menu contextuel du bureau** : libellés et sous-menus passent par `tr()`
  (View, Sort by, Refresh, New, New folder, Paste, Display settings,
  Personalize, Open in Terminal, Properties ; Small/Medium/Large icons,
  Align to grid ; Name, Date modified, Type, Size ; Text document, New text
  document). Les identifiants canoniques des entrées journalisées restent
  inchangés ; la navigation clavier journalise le libellé affiché.
- **Notifications** : fermeture de la Calculatrice avec calculs non
  enregistrés -> notification ciblée `Calculator` / `Unsaved calculations`
  (Bloc-notes : `Notepad` / `Unsaved changes`). Toast avec bouton `Open` /
  `Ouvrir` quand la notification a une cible : `wm: toast action <titre>`,
  rouvre la Calculatrice ou le Bloc-notes (`wm: notification opened app`),
  ouvre Paramètres > Mise à jour pour Windows Update
  (`wm: notification opened update`). Le toast reste 8 s. Le chemin réel de
  recherche de mise à jour appelle `desktop_notify_update()` : version
  distante plus récente (`Update available: <version>`) ou paquet préparé
  (`Update ready to install`) ; le centre de notifications affiche l'icône
  de mise à jour et ouvre la page 13 au clic.
- **Écran de verrouillage** : `login_lock()` aligne la disposition sur la
  langue (`lang=en` -> QWERTY, `lang=fr` -> AZERTY) et journalise
  `wm: lock screen layout qwerty|azerty` ; après déverrouillage la session
  garde la disposition (`wm: login session layout=qwerty`, pas de bascule
  FRA/AZERTY). Le premier écran de connexion suit aussi la langue.
- **Presse-papiers et annuler/rétablir** : couverts dans le scénario pour le
  Bloc-notes (`Ctrl+A/C/X/V/Z/Y`) et l'Explorateur (`Ctrl+C/V/Z/Y`, `Ctrl+A`,
  `Ctrl+X`), avec l'historique fichiers partagé et les journaux
  `wm: explorer copy/paste/cut`, `wm: file undo/redo copy`.
- **Scénario QEMU `lang-en`** et captures réelles : voir
  `docs/apps/W11-BUREAU.md` et `captures/lang-en-*.png`.

Limites : les pages de Paramètres gardent des textes français dans certains
contenus (corps de la page Mise à jour) ; l'Explorateur garde quelques
libellés internes français (titre, panneau de navigation) ; le bouton `Open`
du toast n'est cliqué par le scénario que pour la Calculatrice et la Mise à
jour Windows ; la notification de mise à jour est simulée par la vraie
recherche en ligne vers un serveur local, sans téléchargement ni redémarrage.

## 0.1.746 — Anglais complet et mise à jour Windows réelle (issue #188)

- **Paramètres en anglais** : tout le corps des pages passe par `tr()` quand
  `lang=en` (titres, sections, descriptions, boutons, états), y compris la
  page À propos (HTML anglais rendu quand `lang=en`), la page Mise à jour
  (`Check for updates`, `Download update`, `Restart to update`, résultat
  traduit via `upd_result_show()`), Stockage, Son, Réseau, Comptes,
  Confidentialité et Applications. Les valeurs internes testées et journalisées
  restent françaises.
- **Explorateur** : titre `File Explorer`, colonnes, barre d'état, panneau
  latéral, ruban, menus, dialogues et propriétés en anglais ; chemins affichés
  localisés (`C:\\Users\\...`). Noms canoniques et journaux inchangés.
- **Mise à jour réelle** : `mkupdate.py` ajoute
  `windows/windclone-update.txt` ; le paquet préparé est téléchargé, vérifié
  (SHA-256 en-tête + fichier détaché), installé au redémarrage par
  `update_boot()` : copie réelle des fichiers de l'archive dans le stockage
  persistant (`windows/...`, `etc/motd`, `etc/version`, `docs/...`), journal
  horodaté `/var/log/update.log`, `update: journal=/var/log/update.log
  bytes=N`, `update: applied version=<version> reboot=done`, suppression du
  paquet et version d'exécution basculée (`version: runtime <version>`).
- **Scénario QEMU `lang-en`** étendu : téléchargement du vrai paquet servi par
  `mkupdate.py`, préparation, clic sur **Restart to update**, reset réel,
  second démarrage sur le même disque, assertions sur `update: installed
  /windows/windclone-update.txt`, `/etc/motd`, `update: journal=...`,
  `update: applied version=...`, page Mise à jour et page À propos en 0.1.747,
  captures Explorer `C:/windows` et `C:/var/log`. Captures réelles regardées :
  `captures/lang-en-maj-prete.png`, `captures/lang-en-maj-installee.png`,
  `captures/lang-en-apropos.png`, `captures/lang-en-explorateur-windows.png`,
  `captures/lang-en-journal.png` et les captures `lang-en-*.png` mises à jour.
- **Limites** : stockage persistant plat (pas de partition NTFS réelle), pas de
  rollback automatique après application, noms canoniques internes français
  conservés pour les tests et journaux.

## 0.1.748 — Applis Windows 11, flou local et Mica par moniteur (issue #187)

- **Flou de fond par application** : `gfx_local_backdrop` échantillonne le
  fond autour de la fenêtre avec un halo de 2 cellules et borne la source au
  moniteur logique, puis agrandit en bilinéaire ; le flou couvre toute la
  fenêtre (Mica pour les fenêtres, Acrylic pour les consoles), pas seulement
  la barre de titre, et suit déplacement et redimensionnement (journal
  `wm: mica offset x=.. y=.. dx=.. dy=.. blur=.. bg=.. w=.. h=.. mon=.. sig=..`).
- **Mica signé par moniteur** : `/monitors.ini` (`count=1..4`, défaut 1)
  découpe le framebuffer en écrans logiques (pas de second écran physique) ;
  la fenêtre appartient au moniteur de son centre, le fond est borné à ce
  moniteur, les décalages sont relatifs à son origine et la teinte du verre
  est dérivée de la signature du moniteur. Journaux `wm: monitors count=N`,
  `wm: mica monitor sign window=.. mon=.. x=.. w=.. sig=..`. Scénario `mica743` :
  même fenêtre Paramètres passée de mon=0 à mon=1 (signatures distinctes),
  puis redimensionnée.
- **Contacts** : jusqu'à 64 fiches `nom|phone|email|role|photo` (anciennes
  lignes 4 champs tolérées), photo BMP réelle affichée en vignette, édition
  (`E`/Modifier) des cinq champs, suppression (`X`/Supprimer), molette,
  Page préc/suiv, flèches et barre de défilement. Journaux `contacts: edit`,
  `contacts: edited`, `contacts: deleted`, `contacts: photo loaded`,
  `contacts: scroll offset=`. Scénario `contacts743` : photo prise par la
  caméra virtuelle, édition nom/téléphone/mail/photo, suppression, 14
  contacts avec défilement, persistance après redémarrage ; `contacts684`
  reste vert.
- **To Do** : suppression (touche Suppr, `X` ou bouton `x` par ligne),
  échéance saisie explicitement `AAAA-MM-JJ` (`E`, validation de date),
  tri par échéance (`T`, bouton Tri, dates vides en dernier, ordre d'insertion
  conservé à échéance égale) persisté dans `/Users/<user>/todo.ini`.
  Journaux `todo: delete`, `todo: due edit`, `todo: due`, `todo: sort due`,
  `todo: order`. Scénarios `todo743` et `todo684`.
- **Téléphone** : favoris réels persistés dans `/Users/<user>/phone.ini`
  (ajout/retrait `F`, bouton ★, ordre Monter/Descendre, maximum 12), pastilles
  cliquables qui appellent directement le contact, journal d'appels inchangé.
  Journaux `phone: favorites loaded`, `phone: favorite add/remove/move/call`.
  Scénario `phone743` (ajout, ordre, appel depuis favori, retrait, favoris
  relus et rappelés après redémarrage) et `phone684`.
- **Caméra** : plus de repli sur une image fixe ; deux périphériques vidéo
  virtuels dont le flux est généré à la volée à partir de `timer_ticks()`
  (Caméra virtuelle 1 : paysage animé ; Mire virtuelle 2 : barres, balayage
  et carré animés), changement par clic sur le bouton périphérique ou touche
  `D`. `camera_save_bmp` capture le flux courant en BMP 160×120 de 57 654
  octets dans `/Images/CameraN.bmp`. Journaux `camera: no physical camera
  detected, virtual device active`, `camera: device`, `camera: virtual stream`,
  `camera: photo saved #N device=..`. Scénarios `camera743` (deux flux, deux
  BMP relus après redémarrage) et `camera684` (marqueur mis à jour).
- **Barre des tâches** : regroupement de fenêtres par programme, aperçu au
  survol du membre focalisé avec titre réel, jumplist au clic droit, zone de
  notification (cloche, horloge, calendrier) et clic milieu sur un bouton de
  la barre qui ouvre une nouvelle instance du programme (`wm: taskbar middle
  open <programme>`). Scénario `taskbar743` ; `taskbar682` reste vert.
- **Horloge** : cadran analogique RTC (graduations, chiffres cardinaux,
  aiguilles heure/minute/seconde) sur la page Horloge mondiale, journal
  `clock: dial time=HH:MM:SS hour_deg=.. minute_deg=.. second_deg=..` ; les
  alarmes réelles et `/horloge.ini` restent en place. Scénario `clock743`.
- **Météo** : validation de cohérence des prévisions (dates `AAAA-MM-JJ`
  valides et strictement croissantes, `min <= max`, codes WMO connus ; journal
  `weather: forecast check ok days=N` ou `weather: forecast check invalid`),
  cache `/weather-cache.ini` étendu aux trois jours (`days=N`, lignes `dayN`)
  et relu hors ligne avec les prévisions, réglages `/weather.ini` persistants.
  Scénario `weather743` (serveur local, 3 jours cohérents, serveur coupé,
  redémarrage hors ligne avec ville Lyon, cache et prévisions) ; `weathernet`
  reste vert.

Preuves du lot : scénarios `mica743`, `contacts743`, `phone743`, `todo743`,
`camera743`, `clock743`, `weather743`, `taskbar743` verts sur l'ISO 0.1.748,
captures `captures/w11-748-*.png` et journaux `captures/w11-748-*.log` ;
régressions `gauss684`, `offset684`, `contacts684`, `phone684`, `todo684`,
`camera684`, `camera682`, `settings`, `exribbon`, `mica682`, `taskbar682`,
`notesave` vertes, `make test-cxx` et `test-python.py` (59 marqueurs) verts.

Limites : le Mica par moniteur repose sur des moniteurs logiques découpant
un seul framebuffer QEMU 1024×768 (pas de seconde sortie physique testée) ;
la caméra reste un flux virtuel généré (aucun capteur matériel) ; les appels
du Téléphone restent simulés ; les aperçus groupés de la barre des tâches
partagent le titre réel de la fenêtre focalisée ; les échéances To Do sont des
dates calendaires sans heure ; la validation météo rejette une réponse
incohérente mais le scénario ne couvre que la réponse valide et le cache hors
ligne.

## 0.1.751 — Mise à jour robuste (rollback) et stockage FAT32 D: (suite)

- **Rollback Windows Update** : `update_boot()` sauvegarde chaque fichier
  remplacé avant écriture (`backup /<chemin> bytes=N|new`), restaure les
  fichiers et `etc/version` en ordre inverse si l'archive est invalide/tronquée
  ou si une écriture échoue, et refuse une version candidate plus ancienne ou
  égale (`update: rollback reason=version-not-newer`). Un SHA-256 faux est
  refusé avant écriture et journalisé `update: rollback
  reason=sha256-mismatch installed=<v>` ; `/var/log/update.log` contient
  `update rollback reason=...` et `rollback complete installed=<v>`, et la
  version d'exécution reste celle en place (`version: runtime <v>`).
- **FAT32 D: réel** : le contrôle de montage `fat_check_volume()` vérifie le
  secteur de démarrage, compare et répare les copies FAT, les entrées
  réservées, les pointeurs de chaînes et la chaîne racine (style TestDisk) ;
  messages `fsck: FAT32 label=... errors=N repaired=N (...)` et `mount: D:
  FAT32 mounted read-write label="..." check=ok errors=0`. Sans volume FAT :
  `mount: D: missing - no FAT32 volume attached; insert a FAT32 disk`.
  Journal lisible `/var/log/mount.log` (anglais) en plus du journal noyau.
- **Journal système anglais** : messages internes de mise à jour
  (`update: ...`, `rollback ...`) et de montage (`mount: ...`, `fsck: ...`)
  en anglais quand `lang=en` ; `/var/log/update.log` et `/var/log/mount.log`
  restent lisibles par l'utilisateur dans l'Explorateur.
- **Scénario QEMU `lang-en`** : second disque FAT32 64 Mio (label WIN32, noms
  longs LFN, construit en Python), écriture/relecture de
  `D:/LongUpdateStorage.txt` avant/après redémarrage ; mise à jour réelle
  0.1.751 -> 0.1.752 ; puis paquet 0.1.753 préparé et payload altéré dans
  l'image brute entre deux démarrages -> troisième démarrage avec rollback
  SHA-256, version 0.1.752 conservée, captures `lang-en-maj-rollback.png`,
  `lang-en-journal-rollback-liste.png`, `lang-en-journal-rollback.png` et
  `lang-en-explorateur-disque-d.png` regardées.
- **Limites** : `C:` reste le stockage persistant plat (pas de NTFS) ; le
  contrôle FAT ne répare pas tous les répertoires ; le rollback utilise une
  sauvegarde en mémoire avant écriture.

## 0.1.766 — To Do heure et rappels, météo invalide testée, barre des tâches persistante (issue #201)

- **To Do** : l'échéance garde sa date (`AAAA-MM-JJ`) et accepte maintenant une
  heure `HH:MM` dans le même champ (`E`, exemple `2026-12-31 09:30`). La saisie
  est validée strictement (date réelle, heure 00:00..23:59 ; `25:00` est refusé
  avec `todo: due invalid` et la tâche reste inchangée). Une échéance datée et
  horodatée pousse un rappel visuel unique à l'heure dite (ou en rattrapage si
  l'heure est déjà passée dans la session) : toast + notification
  `wm: notification pushed To Do`, journal `todo: reminder <titre> <date>
  <heure>` ; une tâche en retard s'affiche en rouge avec son heure. Le fichier
  `/Users/<user>/todo.txt` passe à 5 champs `liste|fait|date|heure|titre` et
  relit encore l'ancien format à 4 champs ; au chargement, une échéance déjà
  atteinte ne renotifie pas. Le tri par échéance départage les tâches d'un même
  jour par heure. Scénario `todo766` (rappel unique, 25:00 refusé, heure relue
  après redémarrage) ; `todo743` et `todo684` restent verts.
- **Météo** : la validation des prévisions incohérentes est maintenant couverte
  par un scénario. `weather766` sert cinq réponses invalides (min > max, dates
  hors ordre, date impossible `2026-02-30`, code WMO 999, température `abc`) et
  vérifie le refus avec la raison (`weather: forecast check invalid day=..
  reason=min_gt_max|order|date|code|temp`), l'état hors ligne
  (`weather: offline weather_offline_data`), et surtout que le cache valide
  (12.5 °C, 3 jours) n'est pas écrasé : `weather: cache saved` ne s'exécute
  qu'une fois et la réouverture relit `weather: cache loaded city=Lille
  temp=12.5 days=3`. `weather743` reste vert.
- **Barre des tâches** : le scénario `taskbar766` prouve sur l'ISO réelle la
  fenêtre réduite puis restaurée au clic sur son bouton
  (`wm: window minimised`, `wm: window restored from taskbar`), l'épinglage du
  Bloc-notes depuis le menu Démarrer relu après redémarrage
  (`wm: taskbar app restored note`, clic -> `wm: taskbar app launch note`),
  le fuseau Europe/Paris appliqué immédiatement (`settings: timezone 1 offset
  60 name=Europe/Paris`, `wm: taskbar clock tz offset 60`) et conservé au
  redémarrage, et l'historique du centre de notifications rechargé
  (`notif: restored N`, panneau ouvert par la cloche). `taskbar743` et
  `taskbar682` restent verts.

Hors de ce lot : la gestion de plusieurs moniteurs **physiques** (second
framebuffer réel avec sa résolution et un pilote d'affichage dédié) reste à
faire ; les moniteurs logiques Mica de 0.1.748 sont inchangés. Le Calendrier
persistant, la Voix (enregistreur), la galerie de l'Appareil photo, la
Calculatrice scientifique, la recherche des Paramètres et les fonctions de
l'Explorateur (copier/coller, renommer, glisser-déposer, barre d'adresse,
lecteur de lecteurs) existaient déjà sur `main` et sont rejoués en régression.
Preuves : scénarios `todo766`, `weather766`, `taskbar766` et les régressions
demandées verts sur l'ISO 0.1.766, captures `captures/w11-766-*.png` et
journaux `captures/w11-766-*.log`.

## 0.1.772 — Moniteurs physiques multiples (issue #204, fusionné sur main 0.1.771)

- **Second framebuffer réel** : en plus de l'écran Limine (`std-vga`,
  1024x768), le noyau détecte une carte PCI `bochs-display` QEMU
  (`1234:1111`, classe `0x038000`) et la pilote directement par ses BAR PCI :
  BAR0 = mémoire vidéo linéaire mappée non cachée, BAR2 = registres VBE
  Bochs-DISPI (MMIO `+0x500`, index 16 bits). Le mode est programmé par le
  noyau (`XRES`, `YRES`, `BPP=32`, `VIRT_WIDTH`, `ENABLE=LFB|ENABLED`), avec
  sa propre résolution : 800x600 par défaut, ou 1024x768 / 1280x720 depuis
  les Paramètres. Le bureau compose un espace virtuel qui couvre les deux
  écrans (1024+800 = 1824x768 par défaut, écrans alignés par le bas pour que
  la barre des tâches reste visible sur les deux) ; `gfx_flip()` pousse à
  chaque écran son propre rectangle depuis le tampon arrière commun. Sans
  second écran, le comportement 1024x768 reste identique.
- **Mica par écran physique** : les moniteurs logiques de 0.1.748 deviennent
  les rectangles physiques (`gfx_screen_rect`) quand un second écran existe ;
  un moniteur logique `/monitors.ini` reste utilisé sur un seul écran. Une
  fenêtre prend la signature et l'échantillon Mica de l'écran physique qui
  contient son centre ; le déplacement d'un écran à l'autre change `mon=`,
  `sig=` et la parallaxe locale (`wm: acrylic offset ... mon=0|1 sig=...`).
- **Barre des tâches et curseur sur les deux écrans** : la barre est composée
  dans l'espace virtuel (partie gauche/contrôles sur l'écran 0, zone de
  notification/horloge sur l'écran 1 quand il est à droite ; l'ensemble est
  visible sur les deux écrans), et le pointeur PS/2 est borné à l'espace
  virtuel, donc le curseur dessiné suit la souris sur l'un ou l'autre écran
  et peut traverser la frontière.
- **Fenêtres entre écrans** : le glisser-déposer d'une barre de titre traverse
  la frontière (comme le montrent les journaux `wm: acrylic offset` mon=0 puis
  mon=1). La maximisation utilise le rectangle de l'écran de la fenêtre
  (`wm: maximize screen 0 x=0 y=0 w=1024 h=720` ou `screen 1 x=1024 y=168
  w=800 h=552`), pas l'espace virtuel entier. Les géométries sont enregistrées
  dans `/windows.ini` (`wm: window geometry file saved`) et relues au
  démarrage (`wm: window geometry restored id=2 screen=1 x=1176 y=280 ...`),
  y compris quand une fenêtre fermée est rouverte.
- **Paramètres > Affichage** : nouvelle carte compacte « Écrans » avec la
  résolution du second écran (`800x600`, `1024x768`, `1280x720`), la position
  relative au principal (`Droite` / `Gauche`) et le choix de l'écran principal
  (`Écran 1` / `Écran 2`). Les valeurs sont dans `/settings.ini`
  (`mon2_pos`, `mon2_res`, `mon_primary`), appliquées immédiatement
  (`gfx: screens reconfigured second=1024x768 left primary=1`) et relues au
  démarrage (`settings: screens pos=left res=1 primary=1`). Les contrôles
  existants (densité, résolutions logiques, échelle du texte) gardent leurs
  coordonnées.
- **Commande QEMU rejouée** (Linux, `-display none` suffit ; le second écran
  se capture par QMP `screendump` avec `device: "mon2"`) :
  `qemu-system-x86_64 -m 512 -display none -no-reboot -cdrom windclone.iso
  -drive file=/tmp/wc-monitors767-scenario.img,format=raw -device
  bochs-display,id=mon2,xres=800,yres=600 -serial file:/tmp/wc-w11-767-monitors.log
  -qmp unix:/tmp/wc-w11-767-monitors-qmp,server,nowait`
  (le pilote force de toute façon le mode 800x600 initial ; `xres`/`yres`
  sont indicatifs). Le scénario `monitors767` de `tools/qemu/qemu-desktop.py`
  rejoue cette configuration et enchaîne : preuve des deux framebuffers,
  glisser terminal écran 1 -> écran 0 -> écran 1, maximisation sur chaque
  écran, changement de résolution/position/écran principal dans Paramètres,
  redémarrage sur le même disque et vérification de la géométrie et des
  réglages restaurés. Captures `captures/w11-772-*.png` (écrans 0 et 1,
  avant/après déplacement, maximisés, Paramètres, redémarrage) et journaux
  `captures/w11-772-*.log`.
- **Correctif de scénario annexe** : `where` (builtin shell) journalise désormais `shell: where exited with 0|1`, attendu par le scénario `shelltree` ; sans cette ligne le scénario échouait sur `serial never said shell: where exited with 0`. Aucun changement de comportement de `where`.
- **Limites** : deux écrans physiques maximum ; le second est
  un `bochs-display` QEMU (pas d'autre pilote GPU PCI réel) ; QEMU branche
  le mode 800x600 avant que Limine ne choisisse 1024x768 sur la `std-vga`,
  ce qui est exactement la configuration multi-écran rejouée. Les moniteurs
  physiques autres que ce bochs-display restent hors lot. Le rendu visuel des
  captures a été contrôlé sur les PNG produits ; aucun test sur écran
  matériel réel n'a été fait.


## 0.1.805 — Applis Windows 11 et fidélité : version À propos, captures PNG réelles et clôture des points ouverts (issue #220)

- **Version figée dans À propos** : `update_boot()` lisait `/etc/version` sans comparer avec l'image et remplaçait la version runtime par une valeur ancienne persistée ; il ignore désormais une valeur inférieure à `WC_VERSION` (`update: stale /etc/version <v> ignored compiled=<WC_VERSION>`), accepte toujours une version réellement plus récente installée par Windows Update, et tolère un saut de ligne final dans `/etc/version`. La fenêtre À propos journalise `wm: about version <v>` à chaque changement de version affichée. Preuve QEMU `about801` sur l'ISO 0.1.805 : démarrage frais `version: runtime 0.1.805`, `wm: about version 0.1.805` ; après écriture de `/etc/version` à `0.1.742` (propriétaire partagé, comme un fichier d'update) et redémarrage : `update: stale /etc/version 0.1.742 ignored compiled=0.1.805`, `wm: about version 0.1.805`, aucune trace de `0.1.742` dans À propos. Captures regardées : `captures/w11-805-apropos-version.png`, `captures/w11-805-apropos-version-stale-ignoree.png` ; journaux `captures/w11-805-apropos-boot.log`, `captures/w11-805-apropos-stale.log`.
- **Captures PNG réelles** : les 71 fichiers `captures/*.png` qui étaient des Netpbm PPM P6 renommés sont convertis sans perte en vrais PNG (signature `89 50 4E 47 0D 0A 1A 0A`, IHDR/IDAT/IEND). `Monitor.shot()` encode désormais tout chemin `.png` via `_shot_png()` (conversion stdlib) au lieu d'écrire un PPM ; `tools/ci/check-captures.py` et `make check-captures` (rattaché à `test-cxx`) refusent toute future capture non PNG. Preuve : `python3 tools/ci/check-captures.py` affiche `captures: 1061/1061 PNG files have a real PNG signature` ; `about801` vérifie aussi la signature PNG de ses deux captures.
- **Windows Update sur ISO fraîche** : `upd_stage_result()` ouvrait `/update/staged.pkg` sans créer le dossier `/update`, absent de l'initrd d'une ISO fraîche ; le téléchargement vérifié échouait alors sur `settings: update download failed stage=1`. Le dossier est maintenant créé avant l'ouverture du paquet. Preuve : scénario `lang-en` rejoué sur l'ISO 0.1.805, qui vérifie le SHA-256 publié, applique la mise à jour fournie par le scénario, redémarre et contrôle la version et À propos.
- **Scénarios 20/20** : les scénarios `w11fid` et `w11fid2` ont été recalés sur la géométrie courante du menu du bureau (10 entrées, Propriétés rang 9, Terminal rang 8) et du rail Paramètres (départ `y+120`) ; `startpin` calcule la hauteur réelle des résultats de recherche ; `trashsort` accepte le libellé anglais `Recycle Bin` comme `Corbeille`. Aucun de ces ajustements ne change le comportement applicatif.
- **Flou de fond par application et Mica signé** : le flou pleine surface reste appliqué sous tout le cadre intérieur de chaque fenêtre (deux passes `gfx_blur_rect`, Mica clair / Acrylique console) et le Mica par moniteur physique est signé ; rejoués sur l'ISO 0.1.805 : `mica682`, `mica743`, `w11fid`, `w11fid2`, `monitors767` (codes de sortie et compteurs dans `docs/dev/COORDINATION.md`).
- **Finitions de l'Explorateur** : copier/couper/coller, renommer, supprimer vers la Corbeille, glisser-déposer, restauration et tri sont couverts par les scénarios rejoués sur l'ISO 0.1.805 : `exribbon`, `exfilemenu`, `exfolderdrop`, `explorerview`, `trashrestore`, `trashsort`.
- **Barre des tâches** : épinglage persistant, réordonnancement persistant, notifications par application / Ne pas déranger et aperçus sont couverts par `startpin`, `taskbarauto`, `notifpage`, `taskbar682`, `taskbar743`, `taskbar766` sur l'ISO 0.1.805.
- **Points ouverts antérieurs — statut explicite** :
  - Photos : effets destructifs hors instantané Normal, pas de redimensionnement libre en pixels ni de recadrage à ratio fixe — **limite assumée**.
  - Calculatrice graphique : pas de zoom clavier sur plage libre, ni défilement de grille, ni table de valeurs ; fonctions limitées au parseur existant (`sin/cos/tan/log/ln/sqrt/pi/e`, puissances entières) — **limite assumée**.
  - Paint : boutons d'action dans la barre d'état, Rogner sans poignées de sélection, Retourner H/V efface la sélection — **levée en 0.1.889** (barre d'actions dédiée, 8 poignées de sélection, sélection conservée et miroitée par Retourner H/V).
  - Flou : flou local en espace d'écran sur le fond du bureau, sans échantillonnage des autres fenêtres — **levée en 0.1.889** : le fond local échantillonne la scène composée (bureau, icônes et fenêtres situées dessous) et le corps du terminal et de l'Explorateur laisse voir ce flou ; preuve `flou888` (pixels du corps du terminal au-dessus de l'Explorateur, luminance 124,9 contre 73,6 au-dessus du fond).
  - Recherche Windows / Widgets : cinq applications fixes, pages Paramètres et fichiers VFS seulement, panneau 420×320 ; Widgets météo hors ligne et agenda vide — **levée en 0.1.889** : la recherche du menu Démarrer couvre toutes les applications installées, les pages Paramètres et les fichiers VFS (preuve `widgets888`, recherche `doom` apps=1 files=2) ; les Widgets affichent la météo réelle du cache de l'application Météo et les événements réels du jour du Calendrier (`wm: widgets weather Lille 12.5 C - Partiellement nuageux`, `wm: widgets agenda 05:38 Reunion`).
  - Paramètres Réseau/Applications/Comptes : Wi-Fi sur trois réseaux fixes, huit fuseaux fixes, avatar initiale, programmes de `/bin` seulement — **limite assumée**.
  - Menus contextuels : quelques libellés français fixes en interface anglaise, cadre rectangulaire, menu de barre des tâches non pilotable aux flèches — **limite assumée**.
  - Terminal : copie plafonnée à 2046 octets, grille logique 62 colonnes, sélection sur la vue active, raccourcis `Ctrl+Maj+C/V` limités au focus terminal — **limite assumée**.
  - Explorateur : sélection multiple par Maj/Ctrl/flèches/Espace, icônes vectorielles simples, tri sur une seule colonne — **limite assumée**.
  - Paramètres : recherche sur les 18 pages et non chaque contrôle, pas de surlignage, accents non pliés dans le libellé, pas de raccourci global de focus — **limite assumée**.
  - Système : nom d'appareil 31 caractères sans espaces non répercuté sur DHCP/carte, luminosité simulée par voile noir, repli Mica en contraste élevé — **limite assumée**.
  - Anglais : raccourcis du bureau autres que Corbeille en français, clavier AZERTY par défaut au verrouillage, pages Paramètres/Explorateur avec quelques textes français internes, bouton `Open` du toast cliqué pour Calculatrice et Mise à jour seulement — **limite assumée**.
  - Stockage : `C:` en stockage persistant plat sans NTFS, fsck FAT partiel, rollback en mémoire avant écriture, noms canoniques français pour tests/journaux — **limite assumée**.
  - Moniteurs : deux écrans physiques maximum, second en `bochs-display` QEMU, autres pilotes GPU hors périmètre — **limite assumée**.
  - Applis 0.1.748/0.1.766 : caméra virtuelle, appels Téléphone simulés, aperçus groupés partageant le titre focalisé, météo texte hors ligne — **limite assumée** ; To Do heure et rappel sont prouvés par `todo766`, la météo invalide par `weather766`.
- **Vérification finale sur l'ISO propre 0.1.805** : build `make clean && make -j4 windclone.iso` (rc=0 ; un rebuild propre a aussi corrigé un objet noyau périmé qui faisait échouer `test-python.py`), `make test-cxx` rc=0 (`captures: 352/352 PNG files have a real PNG signature`, hôtes sh 89/0, texte 244/0, coreutils 101/0, tar 261/0, utimes 33/0, `wincraft_caves_test` 194/0, `tmpfs_test` 266/0), `test-python.py windclone.iso` rc=0 avec `PYTHON TEST OK (72 script markers, MicroPython via /bin/sh)`, et 20 scénarios QEMU rc=0 sur 20 (`about801`, `lang-en`, `w11fid`, `w11fid2`, `startpin`, `trashsort`, `mica682`, `mica743`, `taskbar682`, `taskbar743`, `taskbar766`, `monitors767`, `exribbon`, `exfilemenu`, `exfolderdrop`, `explorerview`, `trashrestore`, `taskbarauto`, `notifpage`, `settings`).
- **Limites du lot** : le test de `/etc/version` périmé utilise un fichier créé depuis le shell puis une remise à zéro du champ propriétaire dans l'image de disque pour reproduire un fichier d'update partagé ; aucun test sur disque matériel réel. Les captures finales du lot sont des PNG 1024×768 réels et ont été regardées avant commit.

## 0.1.841 — Applis Windows 11 et fidélité : flou par application, Mica signé et version À propos vérifiée (issue #243)

- **Version figée dans À propos (revalidation sur l'ISO 0.1.841)** : `update_boot()` ignore toujours un `/etc/version` antérieur à `WC_VERSION` (`update: stale /etc/version 0.1.742 ignored compiled=0.1.841`), tolère un saut de ligne final et journalise `version: runtime 0.1.841` ; la fenêtre À propos journalise `wm: about version 0.1.841` et affiche « Version 0.1.841 ». Scénario `about801` rc=0 sur l'ISO finale : démarrage frais `wm: about version 0.1.841`, puis après écriture de `/etc/version` à `0.1.742` et redémarrage, `update: stale ... ignored`, `wm: about version 0.1.841` et aucune trace de `0.1.742`. Captures regardées avant commit : `captures/w11-841-apropos-version.png`, `captures/w11-841-apropos-version-stale-ignoree.png` ; journaux `captures/w11-841-apropos-boot.log`, `captures/w11-841-apropos-stale.log`.
- **Flou gaussien par application** : le rayon global reste le défaut (`flou=` dans `/settings.ini`), et trois applications ont désormais leur propre rayon persistant : Terminal (`flou_terminal=`), Explorateur (`flou_explorer=`) et Paramètres (`flou_settings=`) ; `0` signifie hériter du rayon global. Dans Paramètres > Personnalisation > Effets, une puce « Flou : Toutes / Terminal / Explorateur / Paramètres » (`settings: blur scope terminal|explorer|settings`) route les cinq préréglages 2/4/6/8/10 vers la portée choisie ; les réglages par application journalisent `settings: blur radius N gaussian app=<app>` (la portée « Toutes » garde la ligne d'origine `settings: blur radius N gaussian`). `settings_blur_radius_for()` est appliqué par `draw_window()` avant l'échantillonnage du fond local de chaque fenêtre ; le journal `wm: mica offset ... app=<app> blur=<N>` (et `wm: acrylic offset ... app=terminal blur=<N>`) prouve le rayon réellement appliqué par application. Scénario `flouapp` rc=0 sur l'ISO finale : Terminal 10, Explorateur 2, Paramètres 8 (le rayon global reste 4) ; après redémarrage, `settings: blur app terminal=10 explorer=2 settings=8` est relu et les trois fenêtres appliquent leurs rayons. Captures regardées avant commit : `captures/w11-841-flou-app-selecteur.png`, `captures/w11-841-flou-app-terminal.png`, `captures/w11-841-flou-app-explorateur.png`, `captures/w11-841-flou-app-reboot.png` ; journaux `captures/w11-841-flou-app-boot.log`, `captures/w11-841-flou-app-reboot.log`.
- **Mica signé par application et par moniteur** : la signature de verre combine la signature du moniteur physique/logique avec l'identité de l'application (`mica_app_signature`) ; la teinte Mica est dérivée de cette signature sur un seul écran comme sur plusieurs. Journaux `wm: mica app sign window=<titre> app=<app> mon=<n> sig=<sig>`, `wm: acrylic app sign ...` pour le Terminal, et champ `app=<app>` ajouté aux lignes `offset` et `mica monitor sign`. L'état de journalisation est conservé par fenêtre (`log_id`) pour ne pas se répéter sur les copies animées. Preuve `flouapp` rc=0 : signatures distinctes sur le même écran pour Paramètres `8543500`, Explorateur `3971453` et Terminal `9646154`, identiques après redémarrage ; `mica743` rc=0 : même fenêtre Paramètres de mon=0 `sig=8543500` à mon=1 `sig=3294080`, flou local suivant déplacement et redimensionnement (`w=820 -> 494`) ; `monitors767` rc=0.
- **Points ouverts avancés** : la limite « le rayon est global aux surfaces Mica/Acrylique, pas par application » est levée pour les trois applications ci-dessus ; le Mica signé ne s'arrête plus au moniteur et signe aussi l'application, avec teinte dérivée. Restent inchangées les limites déjà notées (échantillonnage local du fond en espace d'écran sans lecture croisée des autres fenêtres, gravité du flou lissée en quart de résolution pour le fond local, autres applications sur le rayon global ; signature déterministe non cryptographique).
- **Vérification finale sur l'ISO 0.1.841** : build `make -j4 windclone.iso` rc=0 (ISO `windclone-0.1.841.iso`, sha256 `bdf558a78901a91f5ca113177b1654492755204f8653099df4ecc9b4ac1fb360`), `make test-cxx` rc=0 (`captures: 419/419 PNG files have a real PNG signature`, hôtes sh 147/0, texte 327/0, coreutils 287/0, tar 261/0, utimes 33/0, `wincraft_caves_test` 199/0, `tmpfs_test` 266/0), `python3 tools/tests/test-python.py windclone.iso` rc=0 (`PYTHON TEST OK (72 script markers, MicroPython via /bin/sh)`), et 21 scénarios QEMU rc=0 sur 21 : les 20 scénarios de régression (`about801`, `lang-en`, `w11fid`, `w11fid2`, `startpin`, `trashsort`, `mica682`, `mica743`, `taskbar682`, `taskbar743`, `taskbar766`, `monitors767`, `exribbon`, `exfilemenu`, `exfolderdrop`, `explorerview`, `trashrestore`, `taskbarauto`, `notifpage`, `settings`) plus le nouveau `flouapp` (`settings` et `lang-en` ont d'abord échoué sur main 0.1.840 (rail Paramètres rétréci en 0.1.837, code PIN de déverrouillage ajouté) ; le harnais `tools/qemu/qemu-desktop.py` a été ajusté (clic Heure et langue à y=438, saisie du code 1234 au verrouillage) puis les deux scénarios sont repassés rc=0 sur la même ISO).
- **Limites du lot** : trois applications nommées seulement (Terminal, Explorateur, Paramètres) ont un rayon propre ; les autres fenêtres gardent le rayon global. Le flou par application reste un flou local gaussien sur le fond composé de l'écran (aucune lecture croisée entre fenêtres, pas de flou gaussien pleine résolution sur le fond local). La signature Mica est une fonction déterministe (FNV) de l'écran et de l'application, pas une signature cryptographique ; aucun test sur écran ou disque matériel réel. Captures finales 1024×768 réelles, vérifiées à l'œil avant commit.

## 0.1.857 — Applis Windows 11 et fidélité : paires avant/après du flou par application et menus contextuels du bureau en anglais (issue #279)

- **Paires avant/après strictes du flou gaussien par application** : nouveau scénario `flouab` (rc=0 sur l'ISO 0.1.857 locale) qui capture chaque application deux fois dans la même fenêtre et à la même position : Terminal au rayon global 4 (`wm: acrylic offset ... blur=4 ... app=terminal`) puis à son rayon propre 10 (`blur=10`), Explorateur 4 puis 2 (`wm: mica offset ... app=explorer`), Paramètres 4 puis 8 (même page Personnalisation, puce « Flou : Paramètres » sélectionnée dans les deux captures, seule la surbrillance du préréglage change en plus du flou). Les 6 captures PNG réelles 1024×768 ont été regardées avant commit : `captures/w11-857-flou-avant-terminal.png`, `captures/w11-857-flou-apres-terminal.png`, `captures/w11-857-flou-avant-explorateur.png`, `captures/w11-857-flou-apres-explorateur.png`, `captures/w11-857-flou-avant-parametres.png`, `captures/w11-857-flou-apres-parametres.png` ; journal `captures/w11-857-flouab.log`. La signature Mica de l'Explorateur est identique avant/après (`3971453`). Les captures sont prises en interface anglaise (la session de démarrage du harnais choisit l'anglais).
- **Écart de fidélité suivant : menus contextuels du bureau en anglais** : les libellés des menus contextuels du texte (Bloc-notes/WordPad : Cut/Copy/Paste/Select all), du terminal (New tab/Close tab/Copy/Paste/Split/Select all/Clear/Close window), de la barre des tâches (Manage windows/Taskbar settings/Task Manager/Show desktop/Show side by side/Stack windows) et de la barre de titre (Move/Size/Minimize/Maximize/Close via Alt+Espace) passent par `tr()` avec les entrées anglaises dans `i18n.c` ; en français les libellés restent inchangés octet pour octet. Le titre du dialogue « Ouvrir avec » suit aussi la langue. Correction liée : les menus contextuels de tous types (et non plus seulement celui du bureau) reçoivent les flèches, Entrée et Échap au clavier (`desktop_ctx_menu_open()` renvoie `ctx_open`, le bloc clavier des menus passe avant le dispatch clavier de la fenêtre focalisée, `keyboard.c` convertit les flèches en 0x1E–0x1D pour tous les menus). Scénario `ctxen` rc=0 sur l'ISO 0.1.857 : bascule en anglais via Paramètres > Heure et langue (`settings: language en`), puis journal `wm: context key row N <libellé>` pour chaque ligne des menus barre des tâches, barre de titre et terminal, et capture du menu texte du Bloc-notes. Captures regardées : `captures/w11-857-ctxen-barre.png`, `captures/w11-857-ctxen-titre.png`, `captures/w11-857-ctxen-terminal.png`, `captures/w11-857-ctxen-texte.png` ; journal `captures/w11-857-ctxen.log`.
- **Harnais QEMU recalé sur main 0.1.856** : le rail Paramètres réordonné en 0.1.853 (`nav_y = y + 104 + i * 29`) mettait les clics fixes à un pixel près hors des lignes ; `tools/qemu/qemu-desktop.py` clique désormais Personnalisation à y=242 et Heure et langue à y=419 (`flouapp`, `flouab`, `ctxen`, `settings`, `datelangue`), et le helper local `side()` de `w11fid2` utilise `body_y + 104 + idx * 29 + 15` (l'ancien calcul cliquait la page Notifications au lieu de Mise à jour, 1 px sous la ligne 13). Aucun changement de comportement applicatif.
- **Vérification finale sur l'ISO de la release v0.1.857** (https://github.com/cameleonnbss/windclone/releases/tag/v0.1.857 ; ISO `windclone-v0.1.857.iso` téléchargée depuis la release, taille 171393024 octets, sha256 `703eaa3715a337b44f6f2f108160443aab484bb6cb75dc821bf84dcc3450b04e`, `sha256sum -c SHA256SUMS` OK, `version.txt` = 0.1.857) : build local `make -j4 windclone.iso` rc=0 (ISO locale sha256 `93bea995166d845c8ed6417b81b4f98186ed95b635303a73e98c298c557bcf79`, `flouab` rc=0, `ctxen` rc=0) ; sur l'ISO de la release : les 20 scénarios d'applis (`about801`, `lang-en`, `w11fid`, `w11fid2`, `startpin`, `trashsort`, `mica682`, `mica743`, `taskbar682`, `taskbar743`, `taskbar766`, `monitors767`, `exribbon`, `exfilemenu`, `exfolderdrop`, `explorerview`, `trashrestore`, `taskbarauto`, `notifpage`, `settings`) plus `flouapp`, `flouab` et `ctxen`, soit 23 scénarios rc=0 sur 23 (`w11fid2` a d'abord échoué sur le clic rail périmé de `side()`, corrigé dans le harnais puis rc=0 sur la même ISO ; `exfilemenu` a échoué une fois sous charge parallèle puis rc=0 seul) ; `sh tests/host/tar_tests.sh build` rc=0 (`tar host tests: 261 passed, 0 failed`) ; `make test-cxx` rc=0 (`captures: 452/452 PNG files have a real PNG signature`, sh 154/0, texte 327/0, coreutils 291/0, tar 261/0, utimes 33/0, gzip 15/0, toybox 77, `tmpfs_test` 266 ok) ; `python3 tools/tests/test-python.py windclone-v0.1.857.iso` rc=0 (`PYTHON TEST OK (72 script markers, MicroPython via /bin/sh)`). Le workflow `release` du tag v0.1.857 est vert ; le workflow `distro` reste en échec (non lié au lot, workflows non modifiés).
- **Limites du lot** : les captures avant/après ne montrent le flou que sur les surfaces translucides Mica/Acrylique (barre de titre et cadre) ; le corps opaque du terminal et la liste de l'Explorateur ne laissent pas voir le fond flouté, la différence de rayon reste donc fine à l'œil sur ces deux applications (le journal prouve les rayons 4→10 et 4→2). Les libellés des icônes du bureau et certains textes internes du Bloc-notes restent en français en interface anglaise (limite déjà notée). Aucun test sur écran ou disque matériel réel.

## 0.1.872 — Applis Windows 11 : boîtes Ouvrir / Enregistrer sous, menus de l'Explorateur et du terminal, écran Arrêter ou se connecter

- **Boîtes Ouvrir / Enregistrer sous (Bloc-notes, Paint, WordPad)** : arborescence enrichie avec deux entrées fixes juste après la racine, **Ce PC** (`@pc`) et **Voisinage réseau** (`@net`, sans partage sur cette version, journal `...: dialog nav network shares=0`) ; volet des emplacements, barre d'adresse, filtres de type, colonnes **Nom / Type / Taille** (dossier de fichiers, document texte, image PNG, taille en octets) ; un clic sur un fichier sélectionne la ligne et remplit le champ Nom avec le nom du fichier, résolu dans le dossier courant ; un chemin de dossier tapé dans WordPad navigue dans ce dossier. Libellés FR/EN par clés `dlg_*` (`title`, `col1..3`, `nav_pc`, `nav_net`, `hint`, `places`, `volume`). Journaux : `notewin|paint|wordpad: dialog labels title=... col1=... col2=... col3=... nav_pc=... nav_net=...`, `...: dialog nav pc|network`, `...: dialog select <fichier>`. Scénario `filedlg870` rc=0 : création de `/dlg870` (alpha.txt, beta.txt, pic.png), navigation Ce PC / Voisinage réseau, liste triée, clic alpha.txt puis Entrée (Bloc-notes), enregistrement sous `/dlg870/test.rtf` (WordPad), sélection de pic.png (Paint), puis mêmes boîtes en anglais. Limite : le Voisinage réseau est un point d'entrée vide (aucun partage réseau réel dans cette version).
- **Menus contextuels de l'Explorateur** : chaque libellé passe par une clé dédiée `exp_ctx_*` (18 entrées fichier/dossier, 4 entrées de zone vide, sous-menus Nouveau / Affichage / Envoyer vers) au lieu de chaînes écrites en dur ; `ctx_label()` n'est plus partagé avec les menus du bureau. Navigation clavier complète (flèches, Entrée, Échap, sous-menus) avec journal du libellé affiché : `wm: explorer context key row N <libellé>`, `wm: explorer context key sub N <libellé>`, `wm: explorer context key submenu new|view|send <libellé>`, `wm: explorer context menu closed`. Scénario `ctx870` rc=0 en français puis en anglais : 16 entrées du menu fichier `demo.avi`, sous-menus Affichage (Grandes icônes / Large icons) et Envoyer vers, menu de zone vide (Coller / Nouveau / Actualiser / Affichage ; Paste / New / Refresh / View). Limite : les deux dernières entrées (`Ouvrir dans le Terminal`, `Ouvrir dans l'invite de commandes`) restent réservées aux dossiers (menu fichier à 16 lignes). `exctxkey11`, `exfilemenu` et `ctxfr`/`ctxen` restent verts.
- **Menu contextuel du terminal** : les 8 entrées (Nouvel onglet, Nouveau terminal, Fractionner, Coller, Copier, Tout sélectionner, Effacer, Fermer la fenêtre) utilisent désormais leurs propres clés `term_ctx_*` via `ctx_label()` branche `CTX_TERM` ; traductions FR/EN vérifiées par `ctxfr` et `ctxen` (verts).
- **Écran « Arrêter ou se connecter »** : le choix « Arrêter ou se connecter » de Win+X n'ouvre plus la boîte d'arrêt simple mais une carte dédiée 560×536 centrée sur voile sombre : titre, sous-titre « Choisissez un compte », liste des comptes réels (avatar, nom, badge « Session actuelle »), section « Fin de session » et 4 boutons (Changer d'utilisateur, Arrêter, Redémarrer, Annuler). Clavier (flèches haut/bas : comptes puis boutons, Entrée active, Échap annule) et souris (clic compte, clic bouton, clic extérieur annule). Libellés FR/EN (`power_screen_*`). Journaux : `wm: power screen opened accounts=N selected=<nom>`, `wm: power screen accounts a,b`, `wm: power screen select <i> <nom>`, `wm: power screen focus <i> <libellé>`, `wm: power screen switch user <nom>` (puis `wm: switch user`), `wm: power screen cancel`, `wm: power screen closed`, `wm: power screen shutdown|restart`. Scénario `power870` rc=0 : compte `bob` ajouté dans Paramètres, ouverture depuis Win+X, vérification des 2 comptes, sélection clavier/souris de bob, les 4 boutons en français puis en anglais, annulation, et Changer d'utilisateur vers bob. Limite : Arrêter/Redémarrer conservent leurs journaux mais ne sont pas déclenchés dans le scénario (pas d'extinction réelle).
- **Icônes et crédits** : aucune nouvelle icône externe ; l'écran power et les dialogues réutilisent les icônes `WC_ICON_*` existantes. `tools/ci/check-icons.py` vert (90 ids, 450 tableaux ARGB, 14 glyphes navigateur). `docs/CREDITS.md` ajoute la section 0.1.872 (aucun fichier tiers nouveau).
- **Scénarios QEMU** : `ctx870`, `filedlg870` et `power870` ajoutés à `tools/qemu/qemu-desktop.py` (marqueurs `MARKERS` et dispatch), tous rc=0 sur l'ISO locale 0.1.872 ; scénarios existants concernés rc=0 : `ctxfr`, `ctxen`, `lot44dlg`, `notesave`, `paintselect`, `exctxkey11`, `exfilemenu`, `w11fid867`. `make test-cxx` rc=0, `check-icons.py` rc=0, `check-captures.py` rc=0 (507/507 PNG). Captures réelles 1024×768 regardées : `captures/w11-872-ctx-exp-fr.png`, `captures/w11-872-ctx-exp-sousmenu.png`, `captures/w11-872-ctx-exp-en.png`, `captures/w11-872-dlg-open-fr.png`, `captures/w11-872-dlg-reseau.png`, `captures/w11-872-dlg-liste.png`, `captures/w11-872-dlg-selection.png`, `captures/w11-872-dlg-paint-select.png`, `captures/w11-872-dlg-wordpad-liste.png`, `captures/w11-872-dlg-open-en.png`, `captures/w11-872-dlg-paint-en.png`, `captures/w11-872-power-fr.png`, `captures/w11-872-power-bob.png`, `captures/w11-872-power-clavier.png`, `captures/w11-872-power-souris.png`, `captures/w11-872-power-en.png`, `captures/w11-872-power-switch.png`.
- **Limites restantes** : le Voisinage réseau des boîtes de dialogue reste vide (pas de partages SMB) ; le menu contextuel d'un fichier garde 16 lignes (les deux entrées Terminal/invite de commandes sont réservées aux dossiers) ; « Arrêter » et « Redémarrer » de l'écran power ne sont pas exercés jusqu'au bout dans le scénario ; les polices Windows propriétaires restent remplacées par Selawik et les glyphes libres déjà crédités.

## 0.1.866 — Applis Windows 11 et fidélité : menus contextuels en français, flou par application visible, Photos et Calculatrice graphique (issue #290)

- **Menus contextuels du bureau en français** : les libellés français passaient déjà par `tr()` mais avec fautes/accents manquants ; `i18n.c` corrige « Tout sélectionner », « Fermer la fenêtre », « Déplacer », « Agrandir », « Fermer » (les chaînes anglaises restent inchangées, `ctxen` reste vert). Nouveau scénario `ctxfr` (rc=0 sur l'ISO locale) : bascule en français via Paramètres > Heure et langue (`settings: language fr`), puis navigation clavier des 5 menus avec journal `wm: context key row N <libellé>` : bureau 10 lignes (Affichage … Propriétés), barre des tâches 6 lignes (Gérer les fenêtres … Empiler les fenêtres), barre de titre du terminal via Alt+Espace 5 lignes (Déplacer, Taille, Réduire, Agrandir, Fermer), terminal 8 lignes (Nouvel onglet … Fermer la fenêtre), texte du Bloc-notes 4 lignes (Couper, Copier, Coller, Tout sélectionner). Captures PNG réelles 1024×768 regardées avant commit : `captures/w11-866-ctxfr-bureau.png`, `captures/w11-866-ctxfr-barre.png`, `captures/w11-866-ctxfr-titre.png`, `captures/w11-866-ctxfr-terminal.png`, `captures/w11-866-ctxfr-texte.png`.
- **Flou par application franchement visible** : cause identifiée : teintes de verre trop opaques (corps console 108, Mica 96, barres de titre 222/178-190) et rayon quart-résolution `(blur_radius+1)/2` qui arrondissait 2 et 4 au même rayon. Changements : rayon quart-résolution `blur_radius/2 + 1` (préréglages 2/4/6/8/10 -> 2/3/4/5/6), alpha du corps `console ? 96 : 80`, barres de titre `112` (console) et `104` (Mica), volet de l'Explorateur `110`, et déplacement de la fenêtre Terminal au-dessus des icônes du bureau et de la fenêtre À propos dans `flouab` pour que la bande translucide montre un arrière-plan chargé. Scénario `flouab` rc=0 sur l'ISO locale : paires strictes même fenêtre, même position, seul le rayon change : Terminal `blur=4 -> blur=10` (`x=110 y=80`), Explorateur `blur=4 -> blur=10` (signature Mica `3971453` identique avant/après), Paramètres `blur=4 -> blur=8` (puce « Flou : Paramètres », même page Personnalisation). Les 6 captures PNG réelles 1024×768 ont été regardées avant commit : `captures/w11-866-flou-avant-terminal.png`, `captures/w11-866-flou-apres-terminal.png`, `captures/w11-866-flou-avant-explorateur.png`, `captures/w11-866-flou-apres-explorateur.png`, `captures/w11-866-flou-avant-parametres.png`, `captures/w11-866-flou-apres-parametres.png` ; journal `captures/w11-866-flouab.log`. Mesure sur les captures (moyenne des écarts RGB par pixel dans la bande de titre translucide, 255 max) : Terminal moyenne 7,41 / max 157 et 25,3 % des pixels changent de plus de 10 niveaux ; Explorateur moyenne 10,84 / max 44 et 37,1 % ; Paramètres moyenne 7,17 / max 39,3 et 25,4 % (corps Paramètres 1,3 %). Limite honnête : le corps du terminal et la liste de l'Explorateur restent opaques (écart 0,0 sur ces zones) ; la différence visible porte sur les surfaces translucides (barres de titre, verre Mica du cadre, corps translucide des Paramètres), désormais franche à l'œil sur les captures.
- **Photos — deux premiers manques non faits (hors réseaux/son/matériel fictifs)** : (1) effets désormais non destructifs : N&B/Sépia sont recalculés depuis `rgb_backup` après recadrage, rotation, miroir ou redimensionnement, et « Normal » restaure l'image d'origine sans effet (journal `photo: effect kept bw|sepia`, `photo: effect normal`) ; (2) redimensionnement libre en pixels via la boîte « Pixels » (largeur/hauteur saisies au clavier, Tab/Entrée/Échap, journal `photo: resize dialog open`, `photo: resize WxH -> WxH`) ; cadrage à ratio cyclable Libre/1:1/4:3/16:9 (bouton « Ratio », journal `photo: crop ratio select <nom>`, ratio appliqué au recadrage avec journal `photo: crop ratio <nom>`, coins aux proportions respectées à l'arrondi entier près). Scénario `photoeffects` étendu, rc=0 sur l'ISO locale : N&B -> x0.5 (effet conservé `photo: effect kept bw`) -> Enregistrer -> x2 -> boîte Pixels 200×300 -> N&B -> ratio 1:1 puis 4:3 -> recadrage souris -> `photo: effect kept bw`, `photo: crop ratio 4:3`, `photo: crop applied ... size=170x127` (4:3 à l'arrondi près) -> Normal (`photo: effect normal`) -> arrière-plan persistant. Captures réelles regardées : `captures/w11-866-photo-pixels.png` (boîte Pixels Largeur 320 Hauteur 240), `captures/w11-866-photo-ratio.png` (statut `170x127`, `Effet: N&B`, ratio 4:3).
- **Calculatrice graphique — manque suivant** : zoom libre au clavier `[` (plage /2) et `]` (plage ×2) borné 1..200 (journal `calc: graph zoom in|out`, `calc: graph plage N`) ; déplacement de la grille aux flèches quand la calculatrice est focalisée (`desktop_calc_focused()` dans `desktop.h`/`desktop.c`, routage 0x1E–0x1D dans `keyboard.c`, pas `plage/4`, journal `calc: graph pan x=.. y=..`) ; table de valeurs touche `v` ou bouton « Table » (5 lignes x = pas de plage/2, journal `calc: table on|off`, `calc: table x=.. f=..`, superposition dessinée) ; fonctions ajoutées `abs(` (touche `a`) et `exp(` (touche `n`), exp borné à ±10 ; persistance de `graph_px`, `graph_py`, `graph_table` et de la plage dans `/calc.ini` ; boutons de plage élargis (48→57 px max, libellés `-5/+5`, `-10/+10`, `-20/+20`, `-40/+40` entiers) et bouton « Table » ajouté avant « Tracer ». Scénario `calcgraph` étendu, rc=0 sur l'ISO locale : plages 5/10/20/40, zoom libre 5->3->2->4, pan x=1 y=1, table `x=-3 f=-0.1411 … x=5 f=-0.9589`, `abs(x)`, `exp(0)`, fonction invalide refusée, réouverture avec plage/pan restaurés. Capture réelle regardée : `captures/w11-866-calc-table.png`.
- **Aucune ressource externe ajoutée** : `docs/CREDITS.md` inchangé. Les deux premiers points ouverts retenus sont ceux de la section « Points ouverts antérieurs » de ce document (Photos puis Calculatrice graphique), hors réseaux, son et matériel fictifs.

## Fidélité Windows 11 — 0.1.867

- **Menus Liens rapides (Win+X)** : nouveau panneau Windows 11 en bas à
  gauche avec huit entrées réelles (Terminal, Explorateur de fichiers,
  Rechercher, Paramètres, Gestionnaire des tâches, Réseau, Affichage, Arrêter
  ou se connecter), icônes 16 px du pack existant, libellés FR/EN, navigation
  clavier et souris. Journal dédié `wm: quicklink ...`.
- **Jumplist au clavier** : corrige la limite « menu de barre des tâches non
  pilotable aux flèches » de l'audit 0.1.805 ; flèches, Entrée, Échap et
  surbrillance de ligne.
- **Menus contextuels en anglais** : corrige la limite « quelques libellés
  français fixes en interface anglaise » pour les menus texte, terminal,
  barre des tâches, titre de fenêtre et « Ouvrir avec ». Les libellés
  français d'origine sont conservés.
- **Dialogues de fermeture** : Bloc-notes, WordPad et Paint remplacent les
  textes `Y/N/Esc` par un vrai dialogue Windows 11 (460×170) avec boutons
  cliquables Enregistrer (accent) / Ne pas enregistrer / Annuler, localisés
  FR/EN ; les raccourcis clavier et journaux existants restent valables.
  Les trois dialogues ont maintenant l'ombre portée `w11_dialog()`, le survol
  à la souris, un anneau de focus accent sur le bouton sélectionné et le
  clavier **Tab** (cycle des trois boutons) + **Entrée** (active le bouton
  sélectionné, Enregistrer par défaut) ; Y/N/Échap restent actifs.
- **Logo du bouton Démarrer** : `WC_ICON_START` remplace le tracé `draw_logo`
  (quatre carreaux `#0078d4`), ICO 16 à 256 px généré depuis la géométrie de
  `docs/windows-logo.svg`, dessiné en 24 px dans la barre des tâches ;
  `docs/ICONS.md` et `check-icons.py` passent à 90 icônes / 450 tableaux.
- **Pictogrammes du navigateur** : les 14 glyphes 16×16 Segoe Fluent de
  `browser_icons.h` sont vérifiés par `check-icons.py` (noms, points de code,
  masques alpha 256 valeurs, pas de doublon ni de masque vide, usage réel
  dans `browser_gfx_ui.c`).
- **Harnais `edge-fidelite`** : port web dynamique (plus de collision sur
  8080), attente du serveur, ouverture du terminal par Win+R avec attente de
  `wm: terminal opened` et de `shell: echo exited with 0` avant de taper la
  commande navigateur ; le scénario complet repasse sur l'ISO 0.1.867.
- **Scénario `w11fid804`** : adapté au verrouillage de main 0.1.865, qui
  demande de définir un code PIN à 4 chiffres au premier déverrouillage d'un
  compte sans mot de passe (Entrée seule -> `wm: unlock code required`, puis
  code `1234` -> `wm: unlock code set ok` et `wm: unlocked`).
- **Limites restantes** : le sous-menu « Arrêter ou se connecter » ouvre la
  boîte d'arrêt existante sans liste de comptes ; les menus contextuels de
  l'Explorateur et du terminal gardent leur propre jeu de traductions ; les
  boîtes Enregistrer sous / Ouvrir gardent leur mise en page actuelle ; les
  polices Windows propriétaires (Segoe UI, Segoe Fluent Icons) restent
  remplacées par Selawik et les glyphes libres déjà crédités.
- **Vérification finale sur l'ISO de la release v0.1.866** (https://github.com/cameleonnbss/windclone/releases/tag/v0.1.866 ; lot rebasé sur main 0.1.865 `a647f421`, version 0.1.866, numéro d'issue corrigé en #290 ; ISO `windclone-v0.1.866.iso` téléchargée depuis la release, taille 171982848 octets, sha256 `5c9df519933120fe4f1fc6ab1c6b584492f55d368ba27dca1e072630b1529eda`, `sha256sum -c SHA256SUMS` OK, `version.txt` = 0.1.866) : build local `make -j4 windclone.iso` rc=0 (ISO locale sha256 `f03c3bfa168b8a5edcc94c695a18f5e59647173b971069dbab4855a51ac45098`) ; sur l'ISO de la release, les 5 scénarios du lot sont rc=0 : `ctxfr` (menus français, 5 captures), `ctxen` (menus anglais, reste vert), `flouab` (paires avant/après, terminal 4->10, explorateur 4->10, paramètres 4->8), `photoeffects` (Photos non destructif, pixels 200×300, ratio 4:3), `calcgraph` (zoom libre, pan, table, abs/exp, réouverture) ; `sh tests/host/tar_tests.sh build` rc=0 (`tar host tests: 261 passed, 0 failed`) ; `make test-cxx` rc=0 (sh 180/0, texte 337/0, coreutils 291/0, tar 261/0, gzip 15/0, toybox 78, utimes 33/0, captures PNG réelles, `tmpfs_test` 266 ok) ; `python3 tools/tests/test-python.py` rc=0 sur l'ISO locale et sur l'ISO de la release (`PYTHON TEST OK (72 script markers, MicroPython via /bin/sh)`). Le workflow `release` du tag v0.1.866 est vert ; le workflow `distro` reste en échec (non lié au lot, workflows non modifiés). Branche `freebuff/w11-866` fusionnée directement sur main (avance rapide) puis supprimée ; aucune PR, aucun force push.

## 0.1.889 — Applis Windows 11 : flou visible dans le corps du terminal et de l'Explorateur, Paint, flou inter-fenêtres et Widgets (issue #303)

- **Corps du terminal et liste de l'Explorateur translucides (verre Mica/Acrylique)** : deux causes réelles corrigées dans `src/kernel/ui/desktop/desktop.c`. D'abord, `draw_glass_border()` remplace le `gfx_round_rect()` final qui remplissait tout le cadre avec la couleur de bordure et effaçait le verre : seule la bordure arrondie de 1 px est redessinée, le corps reste le fond flouté teinté (`console ? 112 : 112` sur 255). Ensuite, un cadre avec du verre ouvert force une recomposition complète, pour que l'échantillonnage local du fond ne relise pas les pixels du cadre lui-même d'une image à l'autre. Le volet de l'Explorateur passe de 110 à 70 d'opacité. Journaux `wm: acrylic body translucent alpha=112`, `wm: mica body translucent alpha=112`. Paires avant/après strictes de `flouab` (rc=0) regardées à l'œil : `docs/screenshots/w11-889-flou-avant-terminal.png` / `w11-889-flou-apres-terminal.png` (rayon 4 puis 10), `w11-889-flou-avant-explorateur.png` / `w11-889-flou-apres-explorateur.png` (rayon 4 puis 10), `w11-889-flou-terminal-sur-explorateur.png`. La différence de rayon et l'arrière-plan (icônes, fenêtres) sont visibles dans le corps, plus seulement dans les bandes de titre. Limite : les barres d'onglets/commandes de l'Explorateur et le volet Détails gardent leurs cartes opaques ; les textes sur fond très coloré sont moins contrastés qu'avec un corps opaque.
- **Paint — trois manques levés** : (1) les quatre boutons d'action Retablir / Retour H / Retour V / Rogner quittent la barre d'état et occupent une vraie deuxième rangée de barre d'outils sous la première (`TOOLBAR` 36 → 60 px, `y + 36..60`) ; (2) la sélection affiche 8 poignées (4 coins, 4 milieux) qui se glissent à la souris pour redimensionner le cadre avant Rogner (journal `paint: select resized LxH at X,Y`) ; (3) Retourner H/V ne jette plus la sélection : le rectangle est miroité avec l'image (`paint: selection preserved LxH at X,Y`) et Rogner sur cette sélection donne le bon résultat. Scénario `paint888` rc=0 sur l'ISO locale : bouton Retablir de la barre d'actions -> `paint: redo empty`, sélection 101x81, poignée bas-droite +20,+10 -> `paint: select resized 121x91 at 60,40`, Retour H -> `paint: selection preserved 121x91 at 139,40`, Rogner au bouton -> `paint: crop 121x91 at 139,40`, `paint: image size 121x91`. Scénario `paintedit` recalé sur les nouvelles coordonnées, rc=0. Captures regardées : `docs/screenshots/w11-889-paint-poignees.png`, `docs/screenshots/w11-889-paint-barre-actions.png`.
- **Flou inter-fenêtres — manque levé** : `gfx_local_backdrop()` lit déjà la scène composée ; avec la recomposition complète et le verre non recouvert par la bordure, le corps d'une fenêtre montre réellement les fenêtres situées dessous. Scénario `flou888` rc=0 : le terminal est hissé au-dessus de l'Explorateur ; deux pixels de son corps donnent `(113,128,140)` (luminance 124,9) au-dessus de l'Explorateur et `(68,73,91)` (luminance 73,6) au-dessus du fond d'écran, écart 51,3 (seuil 25). Capture regardée : `docs/screenshots/w11-889-flou-terminal-sur-explorateur.png` (le titre et la liste de l'Explorateur sont visibles, floutés, à travers le terminal). Limite : l'échantillonnage reste en quart de résolution et ne lit pas les fenêtres au-dessus de la fenêtre dessinée.
- **Recherche Windows et Widgets — manques levés** : la recherche du menu Démarrer couvre toutes les applications installées (pas cinq), les pages Paramètres et les fichiers VFS ; preuve dans `widgets888` : `wm: start search doom apps=1 files=2 settings=0 recent=0` (capture `docs/screenshots/w11-889-recherche-doom.png`). Les Widgets (`rootfs/System/ui/widgets.html` + `widgets_weather_line()`/`widgets_agenda_line()` dans `desktop.c`) affichent la météo réelle du cache de l'application Météo (`/weather-cache.ini` : ville, température, conditions traduites) au lieu d'une ligne « hors ligne » fixe, et les événements réels du jour lus dans `/Calendar/events.txt` (heure + titre, deux maximum) au lieu d'un agenda vide ; journal `wm: widgets weather ...`, `wm: widgets agenda ...`. Scénario `widgets888` rc=0 : cache réseau réel de Météo (Lille 12,5 °C, Partiellement nuageux), événement Reunion ajouté par Calendrier pour aujourd'hui, Widgets ouverts -> `wm: widgets weather Lille 12.5 C - Partiellement nuageux`, `wm: widgets agenda 05:38 Reunion`. Capture regardée : `docs/screenshots/w11-889-widgets.png`. Limite : la météo des Widgets lit le dernier cache de Météo (aucune requête réseau depuis le panneau) ; le panneau reste 420×320.
- **Menus contextuels — vérification en français partout** : `ctxfr` étendu (rc=0) ouvre l'Explorateur, navigue vers `C:/Users/user/Videos`, parcourt les 16 lignes du menu contextuel d'un fichier avec journal `wm: explorer context key row N <libellé>` : Ouvrir, Ouvrir avec, Copier, Couper, Coller, Renommer, Supprimer, Propriétés, Nouveau dossier, Nouveau document texte, Épingler à la barre des tâches, Actualiser, Affichage, Envoyer vers, Copier le chemin, Épingler à Accès rapide ; capture `docs/screenshots/w11-889-ctxfr-explorateur.png`. Les captures `docs/screenshots/w11-889-ctxfr-bureau.png` (10 lignes du bureau) et `docs/screenshots/w11-889-ctxfr-terminal.png` (8 lignes du terminal) sont regardées : aucun libellé anglais résiduel dans les menus du bureau, de l'Explorateur et du terminal. `ctxen` reste vert (rc=0). Limite : les commandes internes des rubans de l'Explorateur hors menus contextuels suivent la langue choisie, vérifiée ici en français.
- **Aucune ressource externe ajoutée** : `docs/CREDITS.md` inchangé (aucune police, icône ou image tierce nouvelle).
- **Vérification finale sur l'ISO de la release v0.1.889** (https://github.com/cameleonnbss/windclone/releases/tag/v0.1.889 ; lot rebasé sur main 0.1.888 `7f9b9db6`, version 0.1.889, issue #303, fusion directe sur main `192ebe37`, branche supprimée) : ISO `windclone-v0.1.889.iso` téléchargée, `sha256sum -c SHA256SUMS` -> `windclone-v0.1.889.iso: OK` (sha256 `5dd8f3ed8944fee43fd6a98a4f5827a5c650f8e852844f7bf849b4f3f02e824b`). Scénarios rejoués sur cette ISO : `ctxfr` rc=0 (menus bureau, barre des tâches, barre de titre, terminal et texte en français, dont les 16 lignes du menu Explorateur), `ctxen` rc=0, `flouab` rc=0 (paires avant/après terminal 4->10, explorateur 4->10, paramètres 4->8), `photoeffects` rc=0, `calcgraph` rc=0, `paint888` rc=0, `widgets888` rc=0, `flou888` rc=0 (luminance 144,6 contre 75,4), `test-python.py` rc=0 (90 marqueurs de script), `make test-cxx` rc=0, `tests/host/tar_tests.sh build` rc=0 (261 réussis, 0 échoué). Le premier workflow release de 0.1.889 avait échoué sur `src/kernel/include/version.h` resté avec des marqueurs de conflit après rebase ; corrigé par le commit `192ebe37`, tag avancé sur ce commit et release publiée ensuite. Clés de déploiement temporaires supprimées localement ; les clés enregistrées côté GitHub sous les titres `tmp-w11-889*` n'ont pas pu être supprimées (outil de suppression indisponible) et restent à retirer à la main.

## 0.1.895 — Bloc-notes : rechercher et remplacer (issue #312)

- **Ctrl+F** ouvre la barre de recherche ; la saisie apparaît dans le champ. Entrée ou le bouton « Rechercher suivant » passe au résultat suivant (avec retour au début), et Échap ou « Fermer » ferme la barre (`notewin: find closed`). Le curseur se place juste après l'occurrence trouvée (`notewin: find caret N`).
- **Ctrl+H** ouvre le remplacement ; Tab passe au champ « Remplacer ». « Remplacer » agit sur l'occurrence courante trouvée par la recherche (`notewin: replace one at X (N restantes)`), « Remplacer tout » remplace toutes les occurrences restantes (`notewin: replace all N occurrences`), le document est modifié et marqué modifié, et le curseur revient juste après l'occurrence traitée (`notewin: replace caret N`). Ctrl+F et Ctrl+H basculent entre les deux barres sans les fermer.
- **Preuve QEMU** : scénario `notefind` étendu — « foo foo foo » (11 octets), recherche de `foo` (occurrences 0 puis 4, curseurs 3 puis 7), Échap ferme, remplacement de l'occurrence courante par `barbar` puis « Remplacer tout » sur les 2 restantes (curseur 20), Échap ferme, Ctrl+A annonce `selected all 20` et Ctrl+C `copied 20` : le texte du document a réellement changé (11 → 20 octets). Les scénarios `notereplace` (casse, mot entier, compteur 1, 2, 4) et `notefind` restent couverts.

## 0.1.915 — Applis Windows 11 et fidélité : onglets et volet Détails translucides, météo des Widgets par réseau, flou pleine résolution (issue #388)

- **Barres d'onglets et volet Détails de l'Explorateur translucides** : `explorer.c` utilise `gfx_blend_rect(..., w11_layer(), 70)` pour la barre d'onglets et la barre de commandes (même opacité que le volet latéral), un verre `ex_glass_box()` (bordure 1 px + `gfx_round_blend_rect`) pour l'onglet actif (alpha 150), les boutons survolés/actifs du ruban (alpha 110/170), et le volet Détails remplace `w11_panel()` opaque par le même verre à alpha 90. Journaux `wm: explorer tab bar translucent alpha=70` et `wm: explorer details pane translucent alpha=90`. Capture regardée : `docs/screenshots/w11-915-explorer-glass.png` (fond du bureau et terminal visibles à travers onglets, barre de commandes et volet Détails).
- **Widgets — météo par requête réseau réelle** : `desktop.c` lance une requête HTTPS Open-Meteo à l'ouverture du panneau (`widgets_weather_start()`/`widgets_weather_tick()`, géocodage puis prévision, ou URL directe de `/weather.url` comme Météo), analyse la température et le code WMO (`wg_token`), et n'utilise `/weather-cache.ini` qu'en repli hors ligne. Journaux `wm: widgets weather fetch <url> source=net`, `wm: widgets weather net Lille 12.5 C code=2` ; la ligne affichée reste `wm: widgets weather Lille 12.5 C - Partiellement nuageux`. Scénario `fid915` rc=0 : disque neuf sans cache Météo (aucun journal `weather: cache saved`/`weather: opened`), serveur local 18090, panneau alimenté par la requête réseau réelle ; capture `docs/screenshots/w11-915-widgets-net.png`.
- **Flou local en pleine résolution lisant les fenêtres au-dessus** : `gfx_local_backdrop_ex()` (gfx.c/gfx.h) échantillonne et floute à la résolution écran (marge d'un rayon, noyau gaussien au rayon des Paramètres, plus de quart de résolution ni d'agrandissement bilinéaire) et accepte un instantané plein écran de la dernière image (`scene_prev`, `gfx_copy_out`) ; desktop.c lui passe les rectangles des fenêtres au-dessus de la fenêtre dessinée, dont les pixels remplacent les échantillons dans leur rectangle. Journaux `wm: mica local backdrop fullres r=N above=K` et `wm: acrylic local backdrop fullres r=N above=K`. Scénario `fid915` rc=0 : terminal sous l'Explorateur -> `wm: acrylic local backdrop fullres r=4 above=1` et `wm: mica local backdrop fullres r=4`, capture `docs/screenshots/w11-915-explorer-glass.png` ; `flou888` reste vert (luminance 145,5 contre 99,0). Limite : l'instantané des fenêtres au-dessus date de l'image précédente (une image de retard en animation).
- **Correctifs de build et vérification** : le motif `build/*/*/*.d` du `Makefile` incluait le dossier `build/initrd-root/etc/init.d` créé par un premier build, ce qui faisait échouer `make` au deuxième appel (step CI) ; il est filtré pour exclure `build/initrd-root/%`. Le shim hôte `tests/host/wc_host.c` fusionnait l'environnement hôte même avec un `envp` explicite, si bien que `env -i` n'était pas vide (`env_i`/`env_i_empty`) ; il utilise maintenant l'`envp` fourni. Vérifié sur l'ISO 0.1.915 construite depuis le tag `82c4f3a0` (sha256 `f2e9de781796b42e38b10fa6b82b85817bcb8246502373b942f31457d39fc0dc`) : `fid915`, `flou888`, `widgets888`, `flouab`, `ctxfr`, `ctxen`, `paint888`, `photoeffects`, `calcgraph`, `test-python` (90 marqueurs), `test-cxx` rc=0, `tar_tests` 261/0. La release GitHub v0.1.915 a été créée, mais le workflow Actions est resté en file d'attente : ses assets ISO et SHA256SUMS restent à joindre (relancer le workflow `release` sur `v0.1.915`).
- **Recherche du menu Démarrer** : `MENU_MAX` passe de 160 à 256 dans `startmenu.c` ; les nouvelles commandes Unix de 0.1.910 remplissaient les 160 places avant l'ajout des applis noyau (doom absent de la recherche, `apps=0`). `widgets888` redevient vert (`wm: start search doom apps=1 files=2`).
- **Aucune ressource externe ajoutée** : `docs/CREDITS.md` inchangé (Open-Meteo est déjà crédité/cité ; aucune police, icône ou image tierce nouvelle).

## 0.1.930 — Explorateur : vue Tuiles réelle (issue #335)

- **Colonnes réelles** : la vue Détails affiche `Nom`, `Date de modification`, `Type` et `Taille`. Les valeurs viennent du VFS de chaque fichier (taille, type d'après l'extension, date de modification réelle), pas de valeurs fixes ; le tri par clic sur chaque en-tête utilise ces mêmes valeurs.
- **Bascule Tuiles / Détails** : le bouton de la barre d'outils bascule entre `Détails` et `Tuiles` ; la vue Tuiles affiche l'icône, la taille et la date de modification réelles sous chaque fichier. La vue active est conservée quand on change de dossier ; le tri et les options restent propres à chaque dossier.
- **Sélection** : le fichier sélectionné reste visible et sélectionné quand on passe de Détails à Tuiles et inversement (`wm: explorer view selection <nom>`).
- **Renommage F2** : F2 garde l'extension du fichier ; un nom déjà pris est refusé avec le message « Ce nom existe déjà » dans la barre d'état (`wm: explorer rename refused name=... reason=exists`) et le fichier d'origine reste en place.
- **Preuve QEMU** : scénario `explorerview` étendu — quatre fichiers créés dans `/tmp/ExplViews` avec des tailles et des dates différentes (Petit.txt 3 o, Autre.txt 8 o, Moyen.md 17 o, Grand.csv 34 o ; dates de 2023 à 2026), sélection de Moyen.md en Détails (`size=17`, `type=Document Markdown`, `modified=...`), bascule Tuiles par le bouton de la barre d'outils avec sélection conservée (`view selection Moyen.md`), changement de dossier vers Bureau puis Documents avec `keep view 3`, retour en Détails, F2 sur Petit.txt vers `Autre` refusé (`reason=exists`, capture de la barre d'état), puis F2 vers `Renomme` accepté (`Petit.txt -> Renomme.txt`). La vue Tuiles est aussi relue dans `/explorer.ini` après redémarrage : `wm: explorer restored path tmp/ExplViews view 3` (le redémarrage legacy Documents reste en `view 2`). Captures réelles : `docs/screenshots//tmp/wc-explorerview-details.png`, `docs/screenshots//tmp/wc-explorerview-tuiles.png`, `docs/screenshots//tmp/wc-explorerview-rename-refus.png`.

## 0.1.938 — Explorateur : copier/couper/coller, corbeille partagée, renommage F2, pied de dossier

- **Copier / couper / coller** : `Ctrl+C`, `Ctrl+X` et `Ctrl+V` travaillent sur une ou plusieurs lignes sélectionnées (fichiers et dossiers). Un dossier collé emporte tout son contenu (arborescence complète). Le déplacement (`Ctrl+X` + `Ctrl+V`) et la corbeille utilisent une copie vérifiée entre deux volumes (par exemple `/tmp` et `/Corbeille`) : `trash_xmove` et `ex_move_path` copient le fichier ou l'arbre entier, vérifient la copie octet par octet, puis suppriment l'original seulement si la vérification réussit ; en cas d'échec la copie partielle est retirée et l'original reste intact.
- **Collage répété** : coller deux fois le même nom dans la même destination crée `nom (2).ext` (ou `dossier (2)`) sans prompt (`wm: fileclip duplicate numbered ...`), par exemple `Alpha (2).txt`, `Gamma (2).md`, `sous (2)`. Le suffixe legacy `- Copie` reste utilisé pour le collage dans le dossier source et pour « Conserver les deux » du prompt de conflit (contrat du job `iso`).
- **Suppr vers la corbeille partagée** : `Suppr` hors Corbeille recycle directement l'élément sélectionné (`wm: explorer delete key recycle`, `wm: explorer recycle <src> -> Corbeille/<nom>`), sans confirmation ; dans la Corbeille le prompt existant reste. La suppression écrit la metadata partagée `/Corbeille/.wc-trash-meta/<nom>.meta` (`path=`, `mtime=`, `size=`, `dir=`) en plus du sidecar `.orig`, donc `trash list` et `trash restore` du terminal voient et restaurent les éléments supprimés depuis l'Explorateur. La metadata est retirée au restore, à la purge, au vidage et à l'annulation.
- **Maj+Suppr** : demande toujours confirmation (`OUI`), puis efface pour de bon via `vfs_remove_tree` et retire la metadata (`wm: explorer permanent delete ...`).
- **Renommage F2** : refus propre si le nom existe déjà (« Ce nom existe déjà », inchangé), s'il est vide (`wm: explorer rename refused name= reason=empty`) ou contient un caractère interdit `<>:"/\|?*` (`wm: explorer rename refused name=<nom> reason=invalid`) ; le fichier d'origine reste en place et l'extension est conservée.
- **Pied de fenêtre** : nombre d'éléments et taille totale du dossier courant (`wm: explorer status items=<n> total=<octets>`), recalculés après chaque collage, renommage, suppression ou restauration.
- **Preuve QEMU** : scénario `explorercopy` en un boot — création de `CopySrc/Alpha.txt` (12 o), `Beta.txt` (11 o), `Gamma.md` (10 o) et `sous/Beta.txt` au shell ; ouverture de l'Explorateur dans `tmp/CopySrc`, `Ctrl+A`/`Ctrl+C`, navigation `Ctrl+L` vers `tmp/CopyDst`, `Ctrl+V` (3 éléments, 22 o en pied, `sous/Beta.txt` copié), deuxième `Ctrl+V` (`Alpha (2).txt`, `Gamma (2).md`, `sous (2)`, 6 éléments, 44 o), F2 `Gamma` -> `Renomme` accepté, F2 `Bad*Name` refusé (`reason=invalid`) et nom vide refusé (`reason=empty`), `Suppr` sur `Renomme.md` -> `Corbeille/Renomme.md` (5 éléments, 34 o), `Maj+Suppr` sur `Alpha (2).txt` + `OUI` -> effacé (4 éléments, 22 o). Ensuite fermeture de l'Explorateur, terminal : `cat <` vérifie les octets de `Alpha.txt`, `Alpha (2).txt`, `sous/Beta.txt`, `sous (2)/Beta.txt`, `trash list` montre `Renomme.md` avec `/tmp/CopyDst/Renomme.md`, `trash restore 1` le restaure (`Restored: /tmp/CopyDst/Renomme.md`) et `cat < /tmp/CopyDst/Renomme.md` vérifie `gamma-xyz`, puis `trash list` est vide. Captures réelles : `/tmp/wc-explorercopy-source.png`, `-paste.png`, `-duplicate.png`, `-rename.png`, `-trash.png`, `-terminal.png`.

## 0.1.945 — Corbeille visible comme sous Windows (icône Bureau, fenêtre, menu contextuel, scénario `trashwindow`)

- **Icône Bureau à deux états** : `WC_ICON_TRASH` quand `/Corbeille` est vide, `WC_ICON_TRASH_FULL` dès qu'un élément y est (journal `trash: icon empty|full N`). Double-clic sur l'icône ou lancement par le menu Démarrer/la barre des tâches ouvre la fenêtre Corbeille.
- **Fenêtre Corbeille réelle** (`WIN_TRASH`, 640×450) : liste des éléments directs de `/Corbeille` avec nom, emplacement d'origine (sidecar `.orig` ou `.wc-trash-meta/<nom>.meta`), date et taille (les dossiers comptent leurs fichiers), triés par date la plus récente d'abord, total et nombre en pied et en en-tête. Les journaux `trashwin: list count=N total=T` et `trashwin: item <nom> orig=... size=... date=... dir=...` donnent l'état exact de la liste. La fenêtre se rafraîchit quand `/Corbeille` change ailleurs (suppression depuis l'Explorateur, terminal).
- **Actions** : boutons Restaurer, Restaurer tout, Vider la Corbeille ; raccourcis R (restaurer), T (restaurer tout), V (vider), flèches haut/bas ou J/K (sélection), Entrée (restaurer), O/N ou Échap pour la confirmation de vidage. Un élément restauré retourne à son emplacement d'origine : les dossiers manquants sont recréés (`trash: restore recreated dir <chemin> n=N`), un homonyme est renommé `nom (2).ext`, les métadonnées `.orig`/`.wc-trash-meta` sont retirées, l'Explorateur ouvert se rafraîchit et l'icône Bureau repasse à vide/pleine. Corbeille vide : les trois actions refusent proprement (`trashwin: refused empty action=restore|restore_all|empty`) sans ouvrir de confirmation.
- **Vider** : demande confirmation (panneau « Vider la corbeille ? », boutons Vider/Annuler, journaux `trashwin: confirm open`, `button empty_yes|empty_cancel`), puis efface réellement (dossiers et contenu compris) via `explorer_trash_empty` et remet l'icône à vide.
- **Clic droit sur l'icône Corbeille** : menu à deux entrées, Ouvrir et Vider la Corbeille (grisée si vide) ; Vider ouvre la fenêtre et sa confirmation. Journal `trashwin: menu open items=2 row0=... row1=...`.
- **Cohérence VFS** : `tmpfs_rename_dir` refuse maintenant un déplacement de dossier entre deux stores (`WC_EINVAL`) au lieu de laisser le dossier dans son ancien store sous un nom du nouveau, ce qui le rendait invisible à `vfs_dirent` (et à la Corbeille) ; `ex_move_path` copie, vérifie octet par octet puis supprime la source, y compris pour un dossier. `ex_dir_equal` accepte les noms avec ou sans barre initiale selon le store. API `explorer_trash_restore_one`, `explorer_trash_restore_all`, `explorer_trash_empty` : elles agissent sur `/Corbeille` directement, quel que soit le dossier affiché par l'Explorateur.
- **Preuve QEMU** : scénario `trashwindow` rc=0 sur l'ISO finale 0.1.945 — création de `/tmp/TrashSrc/Alpha.txt` (18 o), `Beta.txt` (17 o) et `Dossier/Note.txt` (16 o) ; suppression des deux fichiers puis du dossier dans l'Explorateur (icône pleine `trash: icon full 1/2/3`) ; clic droit icône (`Ouvrir`, `Vider la Corbeille`), double-clic, liste `count=3 total=51` triée `Dossier`, `Beta.txt`, `Alpha.txt` avec origines et tailles ; Restaurer sur `Alpha.txt` (`trash: restored /tmp/TrashSrc/Alpha.txt`, `count=2 total=33`) puis `cat <` au terminal prouve les octets ; raccourci T (Restaurer tout) -> `trash: restore all ok=2 failed=0`, `count=0 total=0`, `cat <` prouve `Beta.txt` et `Dossier/Note.txt` ; suppression de `Beta.txt` depuis l'Explorateur pendant que la fenêtre est ouverte (`count=1 total=17`) ; Vider + confirmation -> `trash: emptied 1`, `trash: icon empty 0`, liste vide ; les trois actions sur corbeille vide sont refusées ; `trash list` au terminal ne montre plus rien et `cat < /tmp/TrashSrc/Beta.txt` est refusé. Captures réelles regardées : `docs/screenshots/w11-945-trash-explorer.png`, `-menu.png`, `-list.png`, `-restored.png`, `-all.png`, `-confirm.png`, `-empty.png`, `-terminal.png`.

## 0.1.950 — Glisser-déposer comme sous Windows (Explorateur, Corbeille, Bloc-notes, Paint, Photos, Bureau)

- **Fichier ou dossier de l'Explorateur sur un autre dossier** : déplacement réel (`wm: explorer drop <src> -> <dst>`, `explorer: drop move|copy <nom>`), contenu entier pour un dossier ; un homonyme dans la cible est renommé `nom (2)` (`Cible/Alpha (2).txt`) ; la cible égale au dossier d'origine ne change rien et affiche « Déplacement annulé » ; cible = sous-dossier du dossier déplacé refusée.
- **Dossier sur l'icône Corbeille du Bureau** : l'élément part à la corbeille (`wm: explorer recycle tmp/DragLot/Dossier -> Corbeille/Dossier`, `trash: moved Dossier`, `trash: icon full 1`) et un message de confirmation s'affiche en bas (« Déplacé dans la Corbeille »). L'icône passe en pleine ; le terminal retrouve l'élément dans `trash list` et le restaure avec son contenu.
- **Fichier texte sur le Bloc-notes** : `wm: dnd note tmp/DragLot/Texte.txt`, `notewin: drop open`, `wm: notewin opened tmp/DragLot/Texte.txt 14 bytes encoding=UTF-8` ; la fenêtre cible est activée et affiche le texte. Un fichier non texte est refusé (« Impossible : déposer sur un fichier »).
- **Image sur Paint et sur Photos** : `wm: dnd paint tmp/DragLot/Photo.png` puis `paint: loaded tmp/DragLot/Photo.png` ; `wm: dnd photos tmp/DragLot/Photo.png` puis `photo: show tmp/DragLot/Photo.png 64x48 PNG 328 bytes`. Un fichier d'un autre type est refusé sur ces fenêtres (« Dépôt impossible sur cet élément »).
- **Dépôt sur le Bureau** : un fichier glissé hors de la fenêtre sur le Bureau y est déplacé (« Déplacé sur le Bureau ») ; avec **Ctrl maintenu**, il est copié et la source reste en place (« Copié sur le Bureau », badge « + Copie »). Un dépôt sur la barre des tâches, sur une fenêtre incompatible ou sur un fichier ne change rien et affiche un message rouge (toast et badge « Refuse »).
- **Pendant le glissement** : le badge du curseur indique Déplacement / Copie / Refuse, le nom de l'élément suit le curseur dans une carte sous le badge, la cible survolée (ligne de dossier, icône Corbeille, barre des tâches) est encadrée et teintée en bleu (valide) ou en rouge (refusée). **Échap** annule immédiatement le glissement (`wm: drag cancel escape`, « Glissement annulé ») sans déplacer, copier ni supprimer quoi que ce soit.
- **Preuve QEMU** : scénario `explorerdrag` rc=0 sur l'ISO finale 0.1.950 — `Alpha.txt` déposé sur `Cible` avec homonyme -> `Cible/Alpha (2).txt`, `Beta.txt` déposé sur `Cible` -> `Cible/Beta.txt` ; `Dossier` (avec `Interieur.txt`) déposé sur l'icône Corbeille -> `trash: icon full 1`, `wm: drop msg Déplacé dans la Corbeille`, puis `trash list` / `trash restore 1` au terminal et `cat <` vérifie `dossier-drag-abc` ; `Texte.txt` déposé sur le Bloc-notes (`texte-bloc-42` relu au terminal) ; `Photo.png` déposé sur Paint puis sur Photos ; `SurBureau.txt` copié sur le Bureau avec Ctrl (source et copie relues, `bureau-copie-7`), `ApresMove.txt` déplacé sur le Bureau (source absente, copie `bureau-deplace-8`) ; dépôt sur la barre des tâches refusé (`wm: explorer drop refused onto window ...`, « Dépôt impossible sur cet élément ») ; glissement de `Annuler.txt` vers `Cible` annulé par Échap (`wm: drag cancel escape`, « Glissement annulé », fichier toujours dans `/tmp/DragLot`, absent de `Cible`) ; au terminal `dir /tmp/DragLot/Cible` montre 3 entrées / 48 octets (`Alpha.txt` 15 + `Alpha (2).txt` 17 + `Beta.txt` 16), `cat <` vérifie `deja-cible-000`, `beta-drag-67890`, `texte-bloc-42`, `bureau-copie-7`, `bureau-deplace-8`, `annuler-drag-99` et refuse `ApresMove.txt` et `Cible/Annuler.txt` à l'ancien emplacement. Captures réelles regardées et contrôlées : `docs/screenshots/w11-950-drag-hover.png`, `-moved.png`, `-trash-hover.png`, `-trash.png`, `-note.png`, `-paint.png`, `-photos.png`, `-copy.png`, `-refuse-hover.png`, `-refuse.png`, `-escape.png`, `-terminal.png`.

## 0.1.953 — Associations de fichiers et « Ouvrir avec » comme sous Windows
- **Double-clic dans l'Explorateur et sur le Bureau** : `.txt` ouvre le Bloc-notes avec son contenu, `.png`/`.jpg` ouvrent Photos, `.bmp` ouvre Paint, un `.exe` PE32+ se lance (`perun`, ici `Programme.exe` sort avec le code 42), un dossier s'ouvre dans l'Explorateur (`wm: explorer enter docs/Assoc/Dossier`). Défauts communs : `txt` -> Bloc-notes, `bmp` -> Paint, `png`/`jpg`/`jpeg` -> Photos.
- **Type inconnu — dialogue « Ouvrir avec »** : un modal unique propose Bloc-notes, Paint, Photos et Terminal (éditeur du terminal), avec la case « Toujours utiliser cette application pour ces fichiers ». Le choix coché est écrit dans `/assoc.ini`, un fichier texte lisible (`dat=Bloc-notes`) ; sans cocher, rien n'est mémorisé. Le dialogue et la boîte de message des cas absents/illisibles prennent le clavier même si le terminal avait encore le focus (corrigé dans `desktop_key_char` et `desktop_typing`).
- **Mémorisation persistante** : `/assoc.ini` survit au redémarrage ; après reboot, un double-clic sur `Fichier.dat` ouvre directement le Bloc-notes sans redemander, et le contenu du fichier de configuration se relit au terminal (`cat < /assoc.ini` -> `dat=Bloc-notes`).
- **Paramètres > Applications par défaut** : la page liste les extensions connues (`.txt`, `.png`, `.jpg`, `.bmp`) et les entrées personnalisées de `/assoc.ini` (`.dat`), avec quatre boutons Bloc-notes / Paint / Photos / Terminal par ligne et un bouton « Réinitialiser ». Changer `.dat` en Paint donne `settings: default app dat paint` et `assoc: saved dat=Paint` ; « Réinitialiser » supprime `/assoc.ini` (`settings: default apps reset`, `assoc: reset`) et `.dat` redevient inconnu (le dialogue réapparaît au double-clic).
- **Clic droit sur un fichier** : le menu contextuel affiche « Ouvrir », « Ouvrir avec... » et le nom de l'application par défaut en gras à côté de l'entrée principale (`wm: explorer context menu Note.txt default=note`).
- **Cas propres** : fichier absent (raccourci `Raccourci.lnk` vers `/docs/Assoc/Inexistant.txt`) -> message clair « Fichier introuvable », aucun plantage, aucune application ouverte ; fichier illisible (`chmod 000`) -> « Fichier illisible », refus propre ; fichier vide `Vide.txt` -> Bloc-notes ouvert avec 0 octet ; extension sans application -> dialogue, pas de plantage.
- **Preuve QEMU** : scénario `openwith` rc=0 sur l'ISO finale 0.1.953 — `Note.txt` -> `wm: assoc txt note docs/Assoc/Note.txt`, `notewin opened ... 20 bytes` ; `Photo.png` -> `photo: show docs/Assoc/Photo.png 320x240 PNG` ; `Image.jpg` -> Photos ; `Image.bmp` -> `paint: loaded docs/Assoc/Image.bmp` ; `Programme.exe` -> `win32: child done 'docs/Assoc/Programme.exe' exit 42` ; `Vide.txt` -> `notewin opened ... 0 bytes` ; `Illisible.txt` -> `wm: assoc unreadable ...` + « Fichier illisible » ; `Fichier.dat` -> dialogue 4 applications, « Toujours utiliser » coché -> `assoc: saved dat=Bloc-notes`, `/assoc.ini` relu au terminal ; redémarrage sur le même disque -> `wm: assoc dat note docs/Assoc/Fichier.dat` sans dialogue, puis modification en Paint et « Réinitialiser » dans Paramètres, enfin `.dat` inconnu à nouveau. Captures réelles regardées et contrôlées : `docs/screenshots/w11-953-menu.png`, `-txt.png`, `-photos.png`, `-bmp.png`, `-vide.png`, `-illisible.png`, `-dialog.png`, `-dialog-always.png`, `-dat-note.png`, `-associni.png`, `-absent.png`, `-persist.png`, `-settings.png`, `-settings-paint.png`, `-reset.png`, `-reset-dialog.png`.

## 0.1.956 — Gestion des fenêtres au clavier et à la souris comme sous Windows 11

- **Alt+F4** : ferme la fenêtre active et seulement elle (`wm: shortcut Alt+F4 '<titre>'`, `wm: window closed`). Un document modifié garde la confirmation « Enregistrer les modifications ? » (Enregistrer / Ne pas enregistrer / Annuler) ; Échap ferme la confirmation sans fermer le Bloc-notes. Depuis le Bureau, sans fenêtre active, Alt+F4 ouvre la boîte « Arrêter l'ordinateur » (Arrêter / Redémarrer / Annuler), pilotable aux flèches + Entrée ou Échap et à la souris (`wm: shutdown box opened`, `row`, `activate`, `cancel`, `click`).
- **Alt+Espace — menu système de la fenêtre active** : six lignes Restaurer, Déplacer, Taille, Réduire, Agrandir, Fermer (`wm: system menu open '<titre>' rows=6`, `row N <libellé>`). Les flèches choisissent, Entrée exécute, Échap ferme. Restaurer/Réduire/Agrandir/Fermer agissent (`wm: system menu restore|minimise|maximise|close`) ; Déplacer et Taille passent en mode clavier (flèches = 16 px, Entrée valide, Échap annule) avec `wm: system menu move start|moved|cancelled` et `size start|resized|cancelled`. Les libellés suivent la langue (français ou anglais via `tr()`).
- **Double-clic titre / bord / fenêtre agrandie** : double-clic sur la barre de titre agrandit puis restaure en conservant la géométrie d'origine (`wm: title double-click maximised|restored`, `wm: title rect ...`) ; un double-clic sur un bord est ignoré (`wm: border double-click ignored`). Glisser une fenêtre agrandie la restaure proportionnellement sous le curseur puis la déplace (`wm: drag restore under cursor x= y= w= h=`, `wm: window restored`, `wm: window moved ...`).
- **Menu de l'application (F10 ou Alt)** : F10 ou un appui simple sur Alt ouvre la barre de menus sous le titre (Fichier, Édition, Affichage, Aide) (`wm: app menu opened '<titre>'`, `wm: app menu row N <libellé>`) ; les flèches parcourent, Entrée exécute, Échap ferme (`wm: app menu activate|action|closed`) ; un clic ouvre aussi une entrée. Alt reste disponible pour les combinaisons (Alt+Tab, Alt+F4, Alt+Espace) grâce à la détection du tap.
- **Focus** : Tab change de fenêtre quand aucune fenêtre n'a le focus interne (Explorateur et Paramètres hors édition) (`wm: shortcut Tab window`, `wm: tab window '<titre>'`). La fenêtre active porte une bordure accentuée et une ombre plus marquée que les fenêtres inactives (`wm: active window '<titre>' border=accent shadow=strong`, log dans `raise_window`). Un clic sur une fenêtre inactive l'active sans transmettre le clic à son contenu (`wm: window activated by click '<titre>'`).
- **Touches Win** : Win+Flèche conserve le Snap livré ; Win+Maj+Gauche/Droite déplace la fenêtre sur l'autre moitié sans changer sa taille (`wm: moved half left|right x= y= w= h=`, `wm: title rect ...`) ; Win+Origine réduit ou restaure toutes les autres fenêtres sauf l'active (`wm: shortcut Win+Home`, `wm: others minimised N` / `wm: others restored N`) ; Win+Échap annule le glisser, le redimensionnement ou le glissé de fichiers en cours avant le repli sur la loupe (`wm: drag cancel '<titre>'`, `wm: drag cancelled`, `wm: resize cancel`).
- **Preuve QEMU** : scénario `winkeys` rc=0 sur l'ISO finale 0.1.956 — Alt+F4 sur le Bureau ouvre la boîte (flèche bas -> Redémarrer, Échap, puis clic Annuler) ; Alt+F4 sur le Bloc-notes modifié ouvre la confirmation (Échap la referme, le Bloc-notes reste ouvert) ; Alt+Espace sur l'Explorateur parcourt les 6 lignes (Restaurer, Déplacer, Taille, Réduire, Agrandir, Fermer), Déplacer et Taille répondent aux flèches/Entrée/Échap, Agrandir donne `wm: title rect 0,0,1024,720` ; F10 ouvre le menu application, les flèches parcourent Fichier/Édition/Affichage/Aide, Entrée exécute Aide, Échap ferme ; Alt tap ouvre aussi le menu ; double-clic titre -> 0,0,1024,720 puis restauré 100,64,760,480 ; double-clic bord ignoré ; glisser la fenêtre agrandie la restaure en 760x480 sous le curseur (déplacée à 229,130) ; Win+Gauche ancre à gauche (512x720 at 0,0), Win+Maj+Droite la déplace à droite sans changer la taille (`wm: moved half right x=512 y=0 w=512 h=720`), Tab passe de Paramètres à l'Explorateur, le clic sur Paramètres inactive l'active sans cliquer dans son contenu, Win+Origine réduit puis restaure les autres (`others minimised 1` / `others restored 1`), Win+Échap annule un glisser (`wm: drag cancel 'Explorateur de fichiers'`, géométrie conservée). Le scénario historique des raccourcis Win+E/D/R/I/A/L/M est conservé sous le nom `winkeyslegacy` ; `ctxen`/`ctxfr` attendent désormais les 6 lignes du menu système (Restaurer en tête). Captures réelles regardées et contrôlées : `docs/screenshots/w11-956-downbox.png`, `-sysmenu.png`, `-sysmax.png`, `-confirm.png`, `-appmenu.png`, `-altmenu.png`, `-dblmax.png`, `-border.png`, `-dragrestore.png`, `-shiftrigth.png`, `-tab.png`, `-activate.png`, `-winhome.png`, `-dragcancel.png`.

## 0.1.957 — La barre des tâches comme sous Windows 11 (aperçu, épinglage, listes de raccourcis, débordement, notification)

- **Aperçu au survol** : survoler un bouton de la barre des tâches affiche une miniature de la fenêtre avec son titre et son état (`wm: tasktip state active|open`, `wm: tasktip show <titre>`, `wm: thumbnail preview win=<id> w=<l> h=<h>`, `wm: thumbnail show <titre>`). Une application épinglée et non lancée affiche sa carte « Pinned app / Pinned - closed » (`wm: tasktip state pinned closed`) et un clic la lance. Plusieurs fenêtres de la même application donnent une carte par fenêtre (4 maximum, 216x174, vignette 200x116) avec le titre de chacune (`wm: thumbnail group N <titre>`, `wm: tasktip group N <titre>`). Cliquer sur une carte active la fenêtre choisie, restaure une fenêtre réduite (`wm: thumbnail activate <titre>`, `wm: window restored from taskbar`) ; cliquer sur la carte unique d'une fenêtre réduite la restaure, sur une fenêtre active elle la réduit. La miniature se rafraîchit toutes les 30 ticks quand le titre ou le contenu change (`wm: thumbnail refresh win=<id> title=<titre>`, `wm: tasktip update <titre>`), et disparaît avec l'infobulle quand le curseur la quitte (`wm: thumbnail hide`, `wm: tasktip hide`). La carte de groupe est dessinée au-dessus des fenêtres et reste cliquable même quand la fenêtre recouvre la zone.
- **Épingler à la barre des tâches** : le clic droit sur un bouton de la barre ou sur une entrée du menu Démarrer propose « Épingler à la barre des tâches » / « Désépingler à la barre des tâches » (`wm: taskbar app pinned <app>`, `wm: taskbar pinned`, `wm: taskbar app unpinned <app>`, `wm: taskbar unpinned`, `wm: start menu context menu`). L'épingle est écrite dans `/taskbar.ini` et revient au redémarrage (`wm: taskbar app restored <app>`, `wm: taskbar loaded`) ; un clic sur l'application épinglée non lancée l'ouvre (`wm: taskbar app launch <app>`, `wm: note opened via shell`). Un nouvel épinglage est ajouté en fin d'ordre et ne vole jamais la première place : les boutons déjà ouverts restent en tête (`wm: taskbar buttons ...`). L'épinglage depuis la jumplist d'une fenêtre épingle l'application correspondante (Explorateur compris).
- **Listes de raccourcis** : le clic droit sur un bouton affiche en tête le nom de l'application, la liste de ses fenêtres ouvertes (`wm: taskgroup <titre> N`, `wm: taskgroup item k <titre>`), ses fichiers récents, puis « Nouvelle fenêtre », « Épingler/Désépingler à la barre des tâches », « Fermer la fenêtre » et « Fermer toutes les fenêtres » (`wm: jumplist opened`, `wm: jumplist app <titre>`, `wm: jumplist pin 0|1`, `wm: jumplist action new|pin|unpin|close|close_all`). Chaque ligne cliquée agit : l'épinglage bascule (`taskbar pinned` / `taskbar unpinned`), fermer la fenêtre ferme la fenêtre ciblée (`wm: window closed`), fermer toutes les fenêtres ferme toutes celles du groupe (`wm: taskbar close all N`). Les libellés `new_window`, `pin_taskbar`, `unpin_taskbar`, `close_window` et `close_all_windows` sont traduits en français et en anglais (`i18n.c`).
- **Débordement** : quand les boutons ne tiennent plus entre Démarrer et la zone de notification, seuls ceux qui précèdent le chevron « … » restent visibles ; le chevron ouvre une liste « Fenêtres masquées » des fenêtres et applications épinglées non affichées (`wm: taskbar overflow N`, `wm: taskbar overflow opened`, `wm: taskbar overflow pick <titre>`, `wm: taskbar overflow closed`). Cliquer sur une entrée active ou restaure sa fenêtre, ou relance l'application ; Échap ferme la liste.
- **Zone de notification** : la cloche de notification est placée à gauche de l'horloge (largeur totale de la zone inchangée, positions de la langue, du volume, du réseau et du chevron conservées) ; un clic sur la cloche ouvre le centre de notifications (`wm: notifications opened`, `notif: opened`, fermeture par Échap : `wm: notifications closed`). Un clic sur l'horloge ouvre le panneau du mois courant (`wm: calendar opened M/AAAA, N days, column C, today J firstday=...`) : grille des jours, jour courant en évidence, flèches mois précédent/suivant (`wm: calendar month M/AAAA`), fermeture par un nouveau clic sur l'horloge (`wm: calendar closed`).
- **Preuve QEMU** : scénario dédié `taskbarprev` (dans `tools/qemu/qemu-desktop.py` et `DESKTOP_SCENARIOS` de `tools/tests/local-test.sh`) rc=0 sur l'ISO finale 0.1.957. Boot 1 : épinglage de Bloc-notes depuis le menu Démarrer (ordre `win:3 app:note`, la première place reste à Explorer), survol de l'épingle fermée (`tasktip state pinned closed`, carte « Pinned app »), clic sur la carte qui lance Notepad sans voler la première place ; aperçu d'Explorer rafraîchi après Ctrl+L et navigation vers `Downloads` (`wm: explorer address`, `wm: thumbnail refresh win=3`), puis disparition au départ du curseur ; groupe de 2 fenêtres Explorer avec 2 cartes réelles (`thumbnail group 2`), clic sur la carte 1 qui active la fenêtre, réduction du groupe (`taskgroup minimise 2`), nouveau survol avec 2 cartes réduites et clic sur la carte 2 qui restaure (`window restored from taskbar`) ; jumplist complète (nom, 2 fenêtres, fichiers récents, Nouvelle fenêtre, Épingler/Désépingler, Fermer la fenêtre, Fermer toutes les fenêtres) avec actions réelles : épinglage puis désépinglage d'Explorer, fermeture d'une fenêtre, fermeture des 2 fenêtres (`taskbar close all 2`) ; débordement avec 9 applications ouvertes + épingle Note (`taskbar overflow 3`), capture du chevron « … », ouverture de la liste « Hidden windows » (Gestionnaire de périphériques, Caméra, To Do) et clic sur la première entrée qui active le Gestionnaire de périphériques (`taskbar overflow pick`), fermeture ; cloche à gauche de l'horloge qui ouvre le centre de notifications (`notifications stacked 6`), Échap le ferme ; clic sur l'horloge qui ouvre le calendrier d'août 2026 (31 jours, colonne 5, aujourd'hui 21), flèches mois suivant (9/2026), retour (8/2026) puis mois précédent (7/2026), fermeture. Boot 2 sur le même disque : l'épingle Bloc-notes est restaurée depuis `/taskbar.ini` (`taskbar app restored note`, `taskbar loaded`) et un clic sur le bouton relance Notepad (`taskbar app launch note`, `note opened via shell`). Captures réelles regardées et contrôlées : `docs/screenshots/w11-957-epingle-survol.png`, `-epingle-lance.png`, `-apercu-rafraichi.png`, `-groupe.png`, `-groupe-reduit.png`, `-jumplist.png`, `-debordement.png`, `-debordement-liste.png`, `-notifications.png`, `-calendrier.png`, `-redemarrage.png`.


## 0.1.958 — Le Gestionnaire des tâches comme sous Windows 11 (issue #523)

- **Fenêtre Win11** (`src/kernel/ui/desktop/taskmgr.c`, `desktop.c`) : barre de
  titre WM, onglets à gauche (Processus, Performances, Démarrage, Utilisateurs,
  Détails), pied avec `Processus : N  UC : X %  Mémoire : Y %`, boutons
  `1 s`/`2 s`, Actualiser, Fin de tâche. Taille minimale 620×440 (défaut 720×500
  à 120,60), Ctrl+Maj+Échap ouvre le Gestionnaire, entrée existante dans le menu
  Démarrer et Paramètres. Le rendu partiel (damage) ne redessine que la zone du
  Gestionnaire lors des ticks ; sélection, onglet et défilement restent en place.
- **Processus** : liste réelle `proc_list` avec nom, PID, utilisateur
  (`proc_uid_of_pid`), processeur, mémoire et état ; tri ascendant/descendant
  par clic sur Nom, Processeur, Mémoire, Utilisateur, PID, État. Groupes
  repliables `Applications` (processus ayant une fenêtre ouverte via
  `desktop_pid_has_window`) et `Processus d'arrière-plan` (les autres), comptés
  dans l'en-tête. Les valeurs viennent des compteurs du noyau : CPU par
  échantillonnage des ticks par processus et mémoire `n_pages × 4 Kio`.
  Scénario : `cpuhog` (Applications) à 15–18 % puis 6 % d'un échantillon à
  l'autre, `mmaptest` dont la mémoire passe de 552 K à 576 K pendant son travail
  de mapping, `shell` en arrière-plan (Noyau/SYSTEM).
- **Rafraîchissement 1 s / 2 s** : réglage par le bouton du pied, tous les
  échantillons sont journalisés (`taskmgr: interval 2s`, `sample cpu=…%`,
  `metric pid … name … cpu …% mem …K state …`) ; clic sur Actualiser et
  sélection `cpuhog` conservée (`view_row … selected 1`), aucun plein
  redessin entre deux ticks.
- **Fin de tâche réelle** : bouton et clic droit (menu contexte processus avec
  Fin de tâche + priorités) envoient `proc_kill_from_kernel` puis
  `desktop_close_program_pid`. Preuve : `killed process cpuhog pid 54`,
  `wm: program window closed 'cpuhog' pid 54`, `taskmgr: window gone`, ligne
  disparue de `view_row` et bouton retiré de la barre des tâches ; second
  `cpuhog` tué par clic droit. Refus propre pour le shell/noyau :
  `taskmgr: cannot end this task`, `taskmgr: critical process shell pid 1
  refused`, message visible « Processus système critique : refusé ».
- **Performances** : cartes Processeur (% courant + courbe 60 s), Mémoire
  (totale, utilisée, libre + courbe %), Disques (`disk_hw_*`, `volume_*`,
  volume C: libre/total) et Réseau (lien, DHCP, IP, passerelle, MAC, trames et
  octets e1000 via `e1000_stats`). Journal `perf tab`, `perf sample`, `perf
  disk`, `perf volume`, `perf net link=… dhcp=… lease=… ip=… gw=… mac=…
  rxframes=… txframes=… rxbytes=… txbytes=…`.
- **Démarrage** : `/startup.ini` est la source réelle ; ajout de `calc`,
  bascule actif/désactivé par le bouton (et clavier A/D), source `/startup.ini`
  affichée (`startup_row name calc state active|desactive source /startup.ini`),
  persistance après redémarrage vérifiée par le scénario `startup11` existant
  (boot 2 lance `calc`, boot 3 l'ignore après désactivation).
- **Utilisateurs** : tableau des sessions réelles, ligne sélectionnée et
  rappel `Session courante : user | Session 1 | Connecté`
  (`taskmgr: current session user user session=1`).
- **Preuve QEMU** : scénario dédié `taskmgr` (dans `tools/qemu/qemu-desktop.py`
  et `DESKTOP_SCENARIOS` de `tools/tests/local-test.sh`), rc=0 sur l'ISO finale
  0.1.958 : Ctrl+Maj+Échap, groupes repliables, 6 tris, 1 s/2 s, CPU/mémoire qui
  bougent, sélection conservée, refus critique, fin de tâche bouton + clic droit,
  performances 60 s + disques + réseau, ajout/bascule Démarrage, Utilisateurs,
  Détails. `make test-cxx test-rust test-python` rc=0. Captures réelles
  regardées et contrôlées : `docs/screenshots/w11-958-processus.png`,
  `-refus-critique.png`, `-menu-contextuel.png`, `-performances.png`,
  `-demarrage.png`, `-utilisateurs.png`, `-details.png`.
- **Hors lot déjà livré** : patch séparé 0.1.957 `dc06431` (issue #524) — le
  Gestionnaire de périphériques au premier plan n'avale plus les touches
  destinées au dialogue Exécuter.

## 0.1.959 — Recherche récursive dans l'Explorateur de fichiers

- **Zone de recherche** : loupe et champ « Rechercher » en haut à droite de la
  fenêtre Explorateur, sous `src/kernel/ui/desktop/explorer.c`. La recherche
  descend dans tous les sous-dossiers réels du VFS à partir du dossier courant
  (pas seulement les enfants directs) et ignore le sous-arbre de la Corbeille
  (`tr` de `recycle_bin`). Les lignes portent le nom de base, le chemin complet
  et le dossier parent dans `orig`.
- **Filtres par type** : puces `*.*`, `*.txt`, `*.png`, `*.jpg`, `*.bmp`,
  `*.exe` et « Dossiers seulement » dans le panneau de recherche (moteur C++
  `explorer_filter.cpp` / `explorer_filter.hpp`, tokens stables
  `all/txt/png/jpg/bmp/exe/dirs`). Un champ vide efface les filtres et
  réaffiche le dossier ; une recherche est insensible à la casse.
- **Résultats** : affichés dans la même fenêtre avec la colonne « Emplacement »
  (dossier d'origine, modèle de détail C++ partagé avec la Corbeille) et le
  compteur `N résultats` / `1 résultat` dans la barre d'état. Entrée lance la
  recherche (`wm: explorer search launched`), Échap l'annule et revient au
  dossier (`wm: explorer search cancelled`). Les journaux existants restent
  disponibles (`wm: explorer search "…" N results`, `explorer: search filter …`,
  `explorer: search results N`, `explorer: search order …`).
- **Actions sur les résultats** : double-clic ouvre via les associations de
  0.1.953 (`.txt` -> Bloc-notes, etc.), F2 est refusé avec le message
  « Renommage impossible dans les résultats de recherche »
  (`wm: explorer rename refused search results`), Suppr envoie l'élément à la
  Corbeille et rafraîchit les résultats, le clic droit ouvre le menu fichier
  habituel.
- **Scénarios QEMU** : `exsearch` réécrit pour la recherche récursive (filtres,
  Emplacement, compteur, Entrée/Échap, F2 refusé, double-clic Bloc-notes,
  Suppr vers la Corbeille, clic droit, absence de la Corbeille depuis `C:\`),
  `navsearch` mis à jour (le fichier imbriqué `secret.txt` est maintenant
  trouvé). Les anciens scénarios du Gestionnaire de tâches `taskwin11`,
  `taskdetail`, `endtask` et `taskperf` sont réalignés sur la géométrie 0.1.958
  (fenêtre 720×500 à 120,60, barre latérale, en-têtes et lignes de 30 px,
  pied et boutons) et passent rc=0 sur l'ISO finale.
- **Preuve** : `make test-cxx test-rust test-python` rc=0 (dont le test hôte
  `tests/cxx/explorer_filter_test.cpp` et le selftest noyau
  `explorer_filter_selftest` mis à jour pour les sept types). Captures réelles
  regardées et contrôlées : `docs/screenshots/w11-959-search-panel.png`,
  `-results.png`, `-f2.png`, `-trash.png`, `-folder.png`.

## 0.1.960 — Actions sur les fichiers depuis l'Explorateur (comme Windows 11)

- **Menu contextuel du fond de dossier** : Nouveau (sous-menu Dossier et
  Document texte), Coller, Actualiser, Trier par (sous-menu Nom, Date,
  Type, Taille), Affichage et Propriétés. « Nouveau > Dossier » crée un vrai
  dossier « Nouveau dossier » / « New folder » et ouvre son nom en édition
  dans la liste ; Entrée valide, un nom vide est refusé avec message
  (`wm: explorer rename refused name= reason=empty`) et un doublon aussi
  (`wm: explorer rename refused name=… reason=exists`). Un second dossier
  prend automatiquement le suffixe « (2) ». « Nouveau > Document texte »
  crée un vrai fichier `.txt` vide, renommable en place (`notes.txt`).
- **Menu contextuel d'un fichier** : Ouvrir, Ouvrir avec, Copier, Couper,
  Copier le chemin, Renommer, Supprimer, Propriétés, puis les entrées
  existantes (Coller, Nouveau dossier, Nouveau document texte, Envoyer vers,
  Épingler, Actualiser, Affichage, Terminal, Invite). « Copier le chemin »
  met le chemin Windows complet (`C:\\Users\\user\\Documents\\…`) dans le
  presse-papiers, confirmé dans le pied de fenêtre et vérifié par collage
  dans le Bloc-notes.
- **Dialogue Propriétés enrichi** : onglet Général avec nom, type,
  emplacement, taille, taille sur le disque (`wc_stat.blocks × 512` ou
  arrondi 4096), dates de création et de modification réelles du VFS,
  attributs lecture seule / caché modifiables et persistants ; pour un `.txt`
  ou `.png`, onglet Détails minimal avec type MIME (`text/plain`,
  `image/png`) et dimensions décodées pour l'image (`320x240`). Pour un
  dossier, Général affiche le nombre de fichiers, de sous-dossiers et la
  taille totale. Mêmes résultats par clic droit, Alt+Entrée et le bouton
  Propriétés de l'onglet Partage du ruban.
- **Lecture seule et caché** : le Bloc-notes refuse toute modification et
  l'enregistrement d'un fichier lecture seule avec un message clair
  (`notewin: refused readonly …`, `wm: notewin save refused readonly …`) ;
  l'Explorateur refuse le renommage et la suppression avec message
  (`wm: explorer rename refused readonly …`, `wm: explorer recycle refused
  readonly …`). Le fichier marqué caché disparaît de la liste et revient
  avec « Afficher les fichiers cachés » (`status items=5` puis `rows 6`).
- **Résultats de recherche** : Propriétés et Copier le chemin fonctionnent sur
  un résultat de recherche ; Échap annule la recherche et revient au dossier.
- **Scénarios QEMU** : nouveau scénario `explorerprops` (dans
  `tools/qemu/qemu-desktop.py` et `DESKTOP_SCENARIOS` de
  `tools/tests/local-test.sh`) ; `exsearch` étendu pour Propriétés et Copier
  le chemin sur un résultat. Régressions proches vérifiées sur l'ISO finale :
  `explorerview`, `explorercopy`, `openwith`, `exsearch`, `trashwindow`.
  `make test-cxx test-rust test-python` vert. Captures réelles regardées :
  `docs/screenshots/w11-960-props-*.png` (menu vide, sous-menu Nouveau,
  édition en place, fichier créé, menu fichier, Copier le chemin, Général,
  Détails, détails PNG, dossier, ruban, lecture seule, recherche).

