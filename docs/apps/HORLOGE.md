# Horloge — application Windows 11 (0.1.551)

L'application Horloge (`src/kernel/ui/apps/clockwin.c`, ouverte par `clock` /
`horloge` dans Exécuter, le menu Démarrer ou la barre des tâches) reprend la
disposition de l'application Horloge de Windows 11 : un rail de navigation à
gauche et une page par sujet, des cartes arrondies, l'accent système et un
thème clair/sombre synchronisé avec le bureau (`desktop_theme()`), ainsi qu'un
mode contraste élevé (`gfx_contrast_on()`).

## Pages du rail

| Page | Ce qu'elle fait |
| --- | --- |
| **Alarmes** | Liste des alarmes (jusqu'à 8), interrupteur marche/arrêt, corbeille, bouton « Nouvelle alarme ». Le formulaire accepte 4 chiffres HHMM, 7 pastilles de répétition (L M M J V S D), un nom facultatif (`N` ou clic sur le champ), « Ajouter » / « Annuler ». Une alarme dont l'heure et le jour correspondent sonne : bip SB16 880 Hz, notification « Horloge », bandeau « Alarme HH:MM » avec « Reporter 5 min » et « Arrêter ». Les alarmes sonnent même fenêtre fermée (le bureau appelle `clockwin_tick()` à chaque trame) ; `last_key` empêche un second déclenchement dans la même minute. |
| **Horloge mondiale** | Carte heure locale (HH:MM:SS, police 20 px agrandie 200 %) et date française complète depuis la RTC (`rtc_now`, `rtc_today`, `rtc_weekday`), puis jusqu'à 6 villes avec décalage, heure et jour relatif (`+1j` / `-1j`). Le bouton `+` ouvre un sélecteur des 12 villes disponibles (Paris, Londres, New York, Tokyo, Sydney, Moscou, Los Angeles, Pékin, Berlin, Le Caire, Dubaï, New Delhi, São Paulo, Auckland) ; la croix retire une ville. |
| **Minuteur** | Compte à rebours mm:ss (grande police), barre de progression arrondie, état (« Prêt », « En cours », « En pause », « Temps écoulé ! »), préréglages 1 / 3 / 5 / 10 min, réglages +1 min / +10 s / +5 s, bouton principal Démarrer/Pause et RAZ. À zéro : bip 880 Hz, notification « Minuteur terminé ». |
| **Chronomètre** | Affichage mm:ss.cc sur le compteur 100 Hz du noyau, Démarrer/Arrêter, Tour (6 tours max, durée du tour et total), RAZ. |

## Clavier

- `1` `2` `3` `4` : Alarmes, Horloge mondiale, Minuteur, Chronomètre.
- `Q` : fermer la fenêtre (hors saisie de nom).
- Alarmes : `A` nouvelle alarme, chiffres pour HHMM, `Retour arrière` efface un
  chiffre, `N` champ nom, `Entrée` valide l'heure ou le nom, `Échap` annule.
- Horloge mondiale : `A` sélecteur de ville, `Échap` le ferme.
- Minuteur : `Espace` démarre/met en pause, `R` remet à zéro, `+` ajoute 1 min.
- Chronomètre : `Espace` démarre/arrête, `L` tour, `R` remise à zéro.

## Persistance

Alarmes et villes sont enregistrées dans `/horloge.ini` (VFS + disque via
`state_save`, séparé de `/clock.ini` des alarmes du volet de la barre des
tâches) :

```
n=2
alarm0.h=7
alarm0.m=30
alarm0.on=1
alarm0.days=65
alarm0.name=Reveil
nc=5
city0=0
...
```

`days` est un masque de 7 bits (bit 0 lundi … bit 6 dimanche, `0` = une fois,
`127` = tous les jours). L'application relit le fichier à chaque ouverture ;
fermer puis rouvrir restitue alarmes et villes.

## Journal série

Les marqueurs existants sont conservés : `clock: opened`, `clock: closed`,
`clock: opened via shell`, `clock: tab world`, `clock: tab stopwatch`,
`clock: tab timer`, `clock: stopwatch start|stop|lap|reset`,
`clock: timer plus 60|10|5`, `clock: timer start N s`, `clock: timer paused`,
`clock: timer reset`, `clock: timer empty`, `clock: alarm beep`,
`clock: timer done`. Nouveaux marqueurs : `clock: alarm now HH:MM:SS`,
`clock: alarm new`, `clock: alarm added HH:MM`, `clock: alarm invalid`,
`clock: alarm cancel`, `clock: alarm days MASK`,
`clock: alarm on|off|delete HH:MM`, `clock: alarm triggered HH:MM`,
`clock: alarm snooze 5 HH:MM`, `clock: alarm stop`,
`clock: alarms loaded N cities M`, `clock: tab alarms`,
`clock: city picker open`, `clock: city add NAME`, `clock: city remove NAME`,
`clock: timer preset N`.

## Test de bout en bout

Scénario `clockwin` de `tools/qemu/qemu-desktop.py` (QEMU BIOS, disque de données
neuf, entrées PS/2 réelles) :

```bash
python3 tools/qemu/qemu-desktop.py windclone.iso clockwin /tmp/clockwin.png
```

Il ouvre Horloge par `Win+R`, ajoute une alarme sur la minute courante et
vérifie son déclenchement immédiat (bip, notification, report 5 min), ajoute
l'alarme 07:00 « Reveil » avec lundi + dimanche, la capture, bascule
l'interrupteur, supprime 07:00, ferme/rouvre l'application et exige
`clock: alarms loaded 1 cities 4`, ajoute puis retire Sydney, règle un
préréglage de 1 min, l'annule, lance 10 s et attend la sonnerie, produit deux
tours de chronomètre, puis passe le bureau en thème sombre et rouvre Horloge.

Dernier passage sur l'ISO 0.1.550 : vert ; 0.1.551 ne change que la chaîne de version.

Captures réelles (screendump QEMU 1024×768 réduit en 640×480 PNG 128 couleurs pour le dépôt) :

- `captures/horloge-alarmes.png` — liste d'alarmes (05:38 une fois, 07:00 « Reveil » Lundi/Dimanche) avec interrupteurs et corbeille ;
- `captures/horloge-sonnerie.png` — alarme déclenchée, notification « Horloge » et report 5 min ;
- `captures/horloge-monde.png` — horloge mondiale (Paris, Londres, New York, Tokyo) et carte locale ;
- `captures/horloge-sombre.png` — application en thème sombre après bascule du bureau.

## Limites connues

- 8 alarmes, 6 villes affichées, 6 tours de chronomètre.
- Un seul report en attente à la fois (report de 5 min unique, pas de report
  répété toutes les 5 min).
- Les décalages de villes sont entiers (pas de fuseaux à demi-heure comme
  New Delhi, arrondi à +5 h).
- Le formulaire d'alarme se pilote aux chiffres (pas de curseur de sélection
  dans les cases heure/minute).

## Crédits

Code et dessin écrits pour WindClone (MIT). Aucune ressource tierce nouvelle :
l'application réutilise les icônes déjà créditées dans `docs/ICONS.md`
(Segoe Fluent Icons pour les glyphes de coque, `resources/icons/windows/` pour
les ICO Windows, `resources/icons/free/` pour les icônes libres d'applications)
et la police Selawik du bureau (`docs/CREDITS.md`).
