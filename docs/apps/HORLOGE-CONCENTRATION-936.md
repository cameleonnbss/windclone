# Horloge — sessions de concentration (0.1.936, issue #422)

Base : main 0.1.933 (`fbe0b34a`). Version montée à **0.1.936**.

## État avant

L'application Horloge (`src/kernel/ui/apps/clockwin.c`) a quatre onglets :
Alarmes, Horloge mondiale, Minuteur, Chronomètre. Le manque précis : les
sessions de concentration (durée, pause, reprise, notification de fin,
persistance) n'existaient pas.

## Ce qui a changé

- Cinquième entrée du rail : **Concentration** (clic ou touche `5`).
- Durées préréglées 15, 25 et 45 minutes ; bouton principal
  Démarrer / Pause / Reprendre, bouton RAZ, barre de progression et compteur
  « Sessions terminées ».
- À la fin : bip SB16, journal `clock: alarm beep` puis
  `clock: focus done sessions=N`, et notification du bureau
  « Horloge : Session de concentration terminée ».
- Persistance dans `/horloge.ini` : `focus.dur`, `focus.rem_cs`,
  `focus.state` (0 prêt, 1 en cours, 2 en pause, 3 terminé) et
  `focus.sessions`. Une session trouvée en cours à la réouverture ou au
  redémarrage revient en pause avec son temps restant.
- Journaux : `clock: focus loaded dur=.. rem=.. state=.. sessions=..`,
  `clock: focus preset <s>`, `clock: focus start dur=.. rem=..`,
  `clock: focus pause rem=..`, `clock: focus reset`, `clock: focus done sessions=N`.

## Preuve QEMU

```
python3 tools/qemu/w11904.py windclone-0.1.936.iso
```

ISO 0.1.936 construite localement (`make -j4`, 184 573 952 octets), disque
neuf, deux démarrages TCG :

1. Horloge > Concentration : `clock: focus loaded dur=900 rem=900 state=0 sessions=0`,
   `clock: tab focus` ; clic sur 25 min : `clock: focus preset 1500`.
2. Démarrer : `clock: focus start dur=1500 rem=1500` ; pause :
   `clock: focus pause rem=1495` ; reprise : `clock: focus start dur=1500 rem=1495`.
3. Fermeture en pleine session puis réouverture :
   `clock: focus loaded dur=1500 rem=1495 state=2 sessions=0` (état en pause
   restauré).
4. Session courte de 3 s (durée 60 s, `rem_cs=300`, 1 session déjà
   terminée) : `clock: focus start dur=60 rem=3`, puis `clock: alarm beep`,
   `clock: focus done sessions=2`, notification du bureau ; capture
   `/tmp/wc-w11904-termine.png`.
5. Redémarrage réel : `clock: focus loaded dur=60 rem=0 state=3 sessions=2`.

Sortie : `ok: w11904 -> Horloge > Concentration : presets, pause, reprise,
etat restaure en pause, fin avec bip et notification, sessions=2 conservees
apres redemarrage`, code 0.

## Limite

Le temps restant est compté par le chronomètre 100 Hz du noyau ; au
redémarrage une session en cours reprend en pause, au lieu de continuer à
l'aveugle.
