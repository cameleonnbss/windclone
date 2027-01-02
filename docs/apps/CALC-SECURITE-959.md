# Calculatrice scientifique et Sécurité Windows 0.1.959

Lot applications : Calculatrice scientifique et Sécurité Windows, fidèles à
Windows 11.

## Calculatrice scientifique

- Mode scientifique (`s` ou bouton Standard/Scientifique) : trigonométrie
  `sin`, `cos`, `tan` en degrés, `log` décimal, `ln`, puissance `x^y`, racine
  `sqrt`, carré `x2`, `%`, parenthèses, constantes `pi` et `e`.
- **Factorielle `n!`** : bouton `n!` de la grille scientifique et touche `!`
  au clavier, de `0!` à `14!` (au-delà, la calculatrice refuse le calcul).
- Mémoire `M+`, `M-`, `MR`, `MC` (indicateur M) et historique des 20 derniers
  calculs : panneau `Hist`, sélection d'une ligne, `Reprendre` pour réinjecter
  le résultat ou `L` pour reprendre l'expression.
- Virgule fixe 24 bits ; les résultats sont affichés avec 4 décimales
  significatives au maximum, sans zéro inutile.

## Sécurité Windows

- **Base de signatures** : version 1, datée (date du jour lue sur l'horloge
  réelle), état « à jour » ; journal
  `security: definitions version=1 date=AAAA-MM-JJ status=up-to-date`.
- **Protection en temps réel** : bouton `Désactiver` / `Activer` sur la page
  Sécurité, état persisté dans `/settings.ini` (`sec_rt=`), journaux
  `security: realtime off` / `security: realtime on`.
- **Analyse réelle par signatures** : chaque fichier du dossier est lu
  (jusqu'à 8 Ko) et comparé aux signatures intégrées (`EICAR-Test-File`,
  `Winclone.Test.Threat`). Un fichier piégé est signalé avec son chemin et sa
  signature (`security: threat ... signature=...`).
- **Analyse rapide** : bouton `Analyse rapide` (Bureau, Documents,
  Utilisateur, Téléchargements, Images, Musique, Vidéos) ou boutons
  `Analyser Bureau` et `Analyser Images` pour un dossier précis ; résultat
  réel (fichiers analysés, menaces trouvées), date et compteurs conservés
  dans `/settings.ini` (`sec_last=`, `sec_files=`, `sec_threats=`).
- **Historique de détection** : chaque menace détectée est ajoutée à
  l'historique affiché sur la page (`date - signature - /chemin`), persisté
  dans `/security_history.ini` et rechargé au démarrage.

## Preuve QEMU

Commande :

```
export PATH=/tmp/tc/bin:$PATH QEMU_MODULE_DIR=/tmp/tc/root/usr/lib/x86_64-linux-gnu/qemu LD_LIBRARY_PATH=/tmp/tc/root/usr/lib/x86_64-linux-gnu:/tmp/tc/root/usr/lib
python3 -u tools/qemu/w11_calc_security.py windclone-0.1.959.iso /tmp/wc-calcsec.png
```

Sortie complète :

```
    calc: sin(30) = 0.5
    calc: cos(60) = 0.5
    calc: tan(45) = 1
    calc: log(100) = 2
    calc: ln(e) = 1
    calc: 2^10 = 1024
    calc: sqrt(81) = 9
    calc: (2+3)*4 = 20
    calc: 5! = 120
    calc: 0! = 1
    calc: 10! = 3628800
    calc: (2+3)! = 120
    calc: 6! = 720 (clavier)
    calc: memoire M+ / MR / MC -> 9
    calc: historique -> selection, reprise 9, +1 = 10
    securite: base de signatures version 1 datee, a jour
    securite: protection en temps reel desactivee puis reactivee
    securite: analyse Bureau -> 4 fichiers, 1 menace detectee (Winclone.Test.Threat dans /Bureau/menace-test.txt)
    securite: analyse Bureau apres suppression -> 3 fichiers, 0 menace
    securite: analyse rapide complete -> 18 fichiers, 0 menace
    securite: apres redemarrage -> 18 fichiers, protection temps reel active, historique de detection conserve (1 entree)
    ok: calc_security -> calculatrice scientifique (sin/cos/tan/log/ln/puissance/racine/factorielle/parentheses/memoire/historique, valeurs connues exactes) et Securite Windows (base datee, temps reel activable, analyse Bureau detecte 1 menace puis 0 apres suppression, analyse rapide 0 menace, historique conserve au redemarrage) OK
```

Le scénario crée un fichier piégé `/Bureau/menace-test.txt` depuis le
terminal, vérifie que l'analyse du dossier Bureau le détecte et l'inscrit dans
l'historique, le supprime, vérifie que la même analyse ne trouve plus de
menace (un fichier en moins) puis que l'analyse rapide complète est propre.
Il redémarre ensuite sur le même disque et vérifie que la protection en temps
réel, les compteurs et l'historique de détection sont conservés.

## Fichiers

- `src/kernel/ui/apps/calcwin.c` : factorielle `n!` (parseur, bouton, clavier).
- `src/kernel/ui/desktop/settings.c` : page Sécurité (base datée, temps réel,
  analyse par signatures d'un dossier ou rapide, historique persistant).
- `tools/qemu/w11_calc_security.py` : scénario de preuve.
