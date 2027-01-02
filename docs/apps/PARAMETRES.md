# Paramètres Windows 11

Issue #83 — lot applis Windows 11 (4). La fenêtre Paramètres (rail de
navigation à gauche, une page à la droite, état dans `/settings.ini` sur le
disque de données) ne montre que ce que le noyau et le système savent. Ce
document décrit les quatre pages livrées dans ce lot et ce qui reste simulé.

## Réseau (`settings: page network`)

La page lit l'état réel de la carte e1000 et du bail DHCP :

- carte active ou coupée (`setting_net_enabled`, mode avion) ;
- lien (`net_link_up()`) ;
- bail (`net_lease_valid()`) et adressage (DHCP ou statique).

Chaque changement est journalisé une fois :
`settings: network state enabled=1 link=up lease=valid mode=dhcp`.

Le bandeau dit la vérité : « Connecté / Ethernet - WindClone réseau » avec
l'adresse du bail, « Non connecté / Aucun bail DHCP » sans bail, ou
« Déconnecté / Carte réseau désactivée (mode avion) » carte coupée (adresses
affichées `-`). Le bouton sous le bandeau bascule réellement la carte
(`Désactiver le réseau` / `Activer le réseau`, journaux `settings: reseau
desactive` / `settings: reseau actif`).

- `Appliquer le DNS` enregistre le DNS manuel (`net_set_dns_manual`).
- `Tester la connexion` lance une vraie requête HTTP (`net_start_fetch`) et
  journalise `settings: network test ok code=200` ou l'échec ; carte coupée,
  il dit « Réseau désactivé » et journalise `settings: network test skipped
  disabled` sans lancer de test.
- `Renouveler` relance `net_renew()` (même refus honnête carte coupée).
- Wi-Fi : trois réseaux détectés (WINDNet, WindClone-5G, Cafelibre), mot de
  passe vérifié, connexion mémorisée dans `/settings.ini`.

Limites : pas de vrai scan radio ni de vrai matériel Wi-Fi (la liste est une
table fixe) ; le DNS manuel n'est pas un résolveur complet.

## Applications installées (`settings: page applications`)

La liste vient du VFS : chaque exécutable de `/bin` présent dans l'image est
affiché avec son nom, son icône et sa taille réelle (`vfs_dirent`), plus la
taille totale (`Taille totale : 10.5 Mo`). Journaux : `settings: apps count=N`,
`settings: app <nom> size=<octets> system=<0|1>`, `settings: apps total
size=<octets>`.

- 26 applications par page, boutons `Précédent` / `Suivant`, indicateur
  `Page 1/7` en décimal.
- Les programmes système (`settings_app_is_system` : navigateur, visionneuses,
  pkg, etc.) affichent « Non désinstallable » ; les autres ouvrent une
  confirmation de désinstallation qui retire l'entrée du menu Démarrer
  (`/uninstalled.ini`). Un clic sur une ligne lance l'application.
- Les unités suivent la langue : `o / Ko / Mo` en français, `B / KB / MB` en
  anglais.

Limites : la taille d'une application est la taille de son fichier dans
`/bin` (pas de paquets satellites) ; seuls les programmes de `/bin` sont
listés (les applis intégrées au noyau n'y figurent pas).

## Comptes (`settings: page accounts`)

- Carte du compte : nom, `@nom - Administrateur|Standard`, mot de passe de
  session, photo de profil. Sans photo, l'avatar est un disque à la couleur
  d'accentuation avec l'**initiale** du nom affiché (ou du nom de compte).
- `Type de compte` : Administrateur ou Standard, persisté et journalisé
  (`settings: account type ...`).
- `Options de connexion` : PIN à 4 chiffres (définir, effacer).
- `Photo de profil (/Images)` : vignettes réelles des images du dossier plus
  « Aucune ».
- Champs éditables : nom du compte et nom affiché (menu Démarrer).
- `Ajouter un compte` (nom + mot de passe facultatif, profil `/users/<nom>`,
  journal `settings: account added`) et `Changer le mot de passe`.
- À l'ouverture : `settings: account state name=<nom> display=<nom affiché>
  type=<administrateur|standard> photo=<chemin|none> avatar=<photo|initial:X>`.

Limites : l'avatar initiale n'est pas une image sur disque (pas de générateur
PNG intégré) ; il est redessiné à chaque image.

## Heure et langue (`settings: page time_language`)

- Format de l'heure 24 h / 12 h (`settings: time24 12` ou `24`), aperçu
  immédiat, la barre des tâches suit (`wm: taskbar clock format 12`).
- Langue Français / English : `i18n_set_lang()` change toute l'interface
  (rail, titres, libellés de ces quatre pages, unités, menu, explorateur,
  barre des tâches), pas seulement les dates (`settings: language fr|en`).
- Fuseau horaire : huit fuseaux (`rtc_set_tz_offset`), appliqué tout de suite
  à l'horloge, au calendrier et aux dates des fichiers (journal
  `settings: timezone <i> offset <min> name=<nom>`).
- Premier jour de la semaine (lundi/dimanche) et ville météo.
- À l'ouverture : `settings: time_language state time24=<24|12> lang=<fr|en>
  tz=<i> firstday=<mon|sun>`.

Correctif de cohérence : au premier démarrage, le fichier par défaut
`/etc/reglages.ini` dit `langue=fr` ; il est désormais lu avant l'OOBE, donc
l'interface affichée correspond toujours à la langue enregistrée. L'OOBE
applique ensuite son choix (anglais par défaut avec Entrée) via
`settings_toggle_lang()`.

Limites : les fuseaux sont une table fixe de huit entrées avec des décalages
fixes (l'heure d'été automatique existe via `dst_auto` mais les libellés
n'affichent pas le décalage saisonnier) ; les pages hors de ce lot gardent
majoritairement des libellés français.

## Validation QEMU

```sh
python3 tools/qemu/qemu-desktop.py windclone.iso settings83 /tmp/settings83.ppm
```

Le scénario `settings83` ouvre les quatre pages par le rail et vérifie :

1. Réseau : `settings: network state enabled=1 link=up lease=valid mode=dhcp`,
   clic sur `Désactiver le réseau` → `settings: reseau desactive` puis
   `enabled=0 link=down`, clic sur `Tester la connexion` →
   `settings: network test skipped disabled`, réactivation → `enabled=1`.
2. Applications installées : `settings: apps count=160`,
   `settings: app <nom> size=<n> system=<0|1>`, `settings: apps total size=`.
3. Comptes : `settings: account state ... avatar=initial:U`.
4. Heure et langue : `settings: time_language state ...`, bascule vers
   l'autre langue (`settings: language en|fr`), retour, puis 12 h
   (`wm: taskbar clock format 12`).

Captures réelles (QEMU 1024×768, ISO 0.1.676) : `captures/parametres-83-reseau.png`,
`captures/parametres-83-reseau-desactive.png`,
`captures/parametres-83-applications.png`,
`captures/parametres-83-comptes.png`,
`captures/parametres-83-heure-langue-en.png`,
`captures/parametres-83-heure-langue-fr.png`,
`captures/parametres-83-heure-langue-12h.png`.

Régression : `timelang` vert sur l'ISO 0.1.676 (fuseau Paris, 12 h, premier
jour dimanche, langue française appliqués tout de suite). Le scénario
historique `settings` échoue sur la persistance de l'accent après
redémarrage (`accent=0` relu au lieu de `2`) : défaut antérieur déjà noté
dans APPS-AUDIT (base 0.1.660), hors de ce lot.

## Système et Personnalisation (0.1.719)

La page **Personnalisation** change réellement le bureau : fond d'écran
(Photo, Aurore, Nuit, images de `/Images`), couleur d'accent (5 pastilles,
`wm: accent <n>`), thème clair/sombre (la barre de titre suit :
`wm: caption follows theme light|dark`), taille des icônes, rayon du flou Mica
gaussien, animations et taille de l'interface. Chaque choix est journalisé
(`settings: wallpaper ...`, `settings: accent ...`, `settings: theme ...`) et
enregistré dans `/settings.ini`.

La page **Système** ajoute :

- **Nom de l'appareil** : affiché sur la carte, édité sur place par le bouton
  `Renommer` ou un clic sur le nom (Entrée valide, Échap annule). Journal
  `settings: device edit`, `settings: device name <nom>`, persistance
  `device=` dans `/settings.ini`, application au nom d'hôte `uname` par
  `procfs_sethostname()`. Les espaces sont retirés, 31 caractères au plus ;
  un nom vide revient à `WINDCLONE-PC`.
- **Volume** et **Luminosité** : deux curseurs 0..100 sur la même ligne. Le
  volume appelle `settings_set_volume()` (volume réel du lecteur audio,
  persisté) ; la luminosité appelle `settings_set_brightness()` et repeint le
  voile plein écran (journal `settings: brightness <n>` et
  `wm: brightness <n>`). Un clic sur chaque curseur journalise
  `settings: volume set` / `settings: brightness set`.
- À l'ouverture de la page, `settings: system state device=<nom> volume=<n>
  brightness=<n>` résume l'état relu.

Validation : scénario QEMU `w11apps87` (ISO 0.1.719), captures
`captures/w11apps87-personnalisation.png` et `w11apps87-systeme.png`.
Limites : luminosité simulée par voile, nom d'appareil local uniquement
(pas de mise à jour DHCP/mDNS), curseurs cliquables sans glisser.


## 0.1.772 — Écrans physiques (issue #204)

Paramètres > Affichage ajoute une carte compacte en tête de page : résolution
du second écran physique (800x600, 1024x768, 1280x720), position relative à
l'écran principal (Droite / Gauche) et choix de l'écran principal (Écran 1 /
Écran 2). Les journaux sont `settings: screen resolution NNNN`,
`settings: screen position left|right`, `settings: screen primary 0|1` et
`gfx: screens reconfigured second=WxH left|right primary=N` ; les réglages
sont conservés dans `/settings.ini` (`mon2_pos`, `mon2_res`, `mon_primary`).

## Panneaux rapides — 0.1.929

- **Luminosité réelle (voile et gamma)** : le curseur des Réglages rapides
  règle toujours `settings: brightness <n>` et repeint le voile sombre, et le
  compositeur applique désormais une **LUT gamma d'affichage** dans
  `gfx_flip_rect()` (`gfx_set_gamma`) au moment où chaque rectangle quitte le
  tampon arrière pour l'écran. La LUT combine une pente linéaire (40 à 100 %)
  et une courbe gamma croissante quand la luminosité baisse ; le tampon
  arrière reste intact, donc chaque flip de zone est corrigé une seule fois.
  Journal : `gfx: gamma brightness=<n> night=on|off lut=active|off`. Preuve
  par captures réelles : luminance moyenne 140,9 à 100 % -> 27,5 à 25 %.
- **Veilleuse** : en plus du voile chaud, la LUT gamma applique la teinte
  chaude (rouge renforcé, vert 92 %, bleu 74 %) sans toucher au tampon
  arrière ; journal `gfx: gamma brightness=100 night=on lut=active`. La
  capture réelle montre un point blanc franchement chaud puis le retour à
  l'identique (`night=off lut=off`).
- **Son** : le curseur de volume appelle `settings_set_volume()` ->
  `desktop_volume_set()` -> `audio_set_volume()`, qui écrit le niveau réel
  dans le mixeur SB16 (`audio: mixer volume 70%`) ; le bouton muet coupe le
  mixeur (`audio: mixer volume 0%`, `settings: sound muted`), l'icône du
  plateau devient le haut-parleur barré et le rétablissement restaure le
  volume mémorisé.
- **Wi-Fi, Bluetooth, mode avion, Ne pas déranger** : chaque tuile appelle le
  setter réel (`settings_set_wifi_on`, `settings_set_bt`,
  `settings_set_airplane`, `settings_dnd_set`) et écrit `/settings.ini`. Le
  mode avion coupe la carte réseau et les radios (`settings: reseau desactive`,
  `wifi: radio off`), son arrêt les rétablit (`settings: reseau actif`,
  `wifi: radio on`). Après redémarrage, `settings: quickset wifi=... bt=...
  airplane=... brightness=... nightlight=... dnd=...` et `settings: sound
  volume=70 muted=1` sont relus, la LUT est réappliquée et les tuiles
  repartent de l'état enregistré.
- **Preuve QEMU** : scénario `quickset923` (deux démarrages sur le même
  disque, audio SB16 actif) rc=0 sur l'ISO 0.1.929 ; captures
  `/tmp/wc-quickset923-{base,night,bright}.png`.
