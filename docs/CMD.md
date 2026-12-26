# cmd.exe et scripts batch natifs

Document de la zone « shell de commandes Windows et scripts batch » de
WindClone. `cmd` est un programme natif du bureau (Win+R `cmd`) qui expose un
`C:\` virtuel au-dessus du VFS WindClone et interprète les fichiers `.bat`/
`.cmd`. Chaque lot est prouvé par un script réel livré dans l'ISO
(`rootfs/tmp/lot*.bat`) et un scénario QEMU (`tools/cmd-test.py`).

## Lot 1 — interpréteur batch (0.1.577)

Prouvé par `/tmp/lot1.bat` exécuté dans l'ISO (scénario `lot1` de
`tools/cmd-test.py`, 25 commandes, capture `captures/cmd-lot1.png`).

- Variables : `set VAR=valeur`, expansion `%VAR%` (y compris dans les
  arguments et les redirections), variables d'environnement du shell.
- Arithmétique : `set /a` sur 32 bits signés, opérateurs `+ - * / % & | ^ ~
  << >> ( )`, variables et littéraux hexadécimaux (`0x`). Division par zéro
  refusée avec message.
- Saisie : `set /p VAR=promesse` lit une ligne depuis la redirection `<`
  active, sinon depuis le clavier PS/2 (la ligne est rendue dans la console).
- `if` / `else` : `exist`, `defined`, `errorlevel N`, comparaison `==` avec
  guillemets, `not`, blocs `( ... ) else ( ... )`.
- Boucles : `for %%v in (motifs) do commande` sur fichiers, `for /d` sur
  dossiers immédiats, `for /f` existant pour lire un flux/fichier.
- Contrôle : `goto label`, `:label`, `call :sousprogramme args`, `%1 %2 %*`
  et retour `goto :eof` ; `errorlevel` est mis à jour par chaque commande
  (programme externe ou builtin).
- Chemins du script : `%~dp0` (rendu style Windows, ex. `C:\tmp\`),
  `%~nx0`, `%~f0`, `%~n0`, `%~x0`, `%~d0`, `%~p0`.
- Redirections `>`/`>>`/`<`/`2>`/`2>&1` et tubes `|` (étages séquentiels,
  buffer 4 Kio, 3 étages maximum).
- `@echo off`, commentaires `rem` et `::`.

### Limites et différences avec Windows

- Les étages d'un tube s'exécutent l'un après l'autre (pas en parallèle) ;
  le producteur doit finir avant que le consommateur démarre.
- Un seul fichier batch à la fois (pas de pile d'appels imbriqués) ; `call`
  sans `:label` relance le script courant comme un appel récursif borné.
- Budgets fixes : 48 caractères pour les chemins batch, 128 lignes par
  script, 128 octets par ligne, 32 arguments, 32 éléments par `for`,
  24 variables batch, 256 sauts `goto` par exécution. Au-delà, message
  explicite ``shell: batch ...`` et code d'erreur non nul.
- Les variables définies par `set` vivent dans l'environnement du shell et
  sont visibles par les commandes lancées ; elles ne sont pas persistées
  entre deux sessions.
- `set /a` est en 32 bits signés (pas de flottants ni de grands entiers).
- `echo` reste le programme `/bin/echo` du système, lancé de façon synchrone
  sans fenêtre pendant un batch, sauf si une redirection lui est destinée.
- `for /r`, `for /l` et les options avancées de `for /f` (`tokens=`, `delims=`)
  ne sont pas pris en charge et le disent.
- `if` ne gère pas encore `if exist` sur les lecteurs spéciaux (`NUL`,
  `COM1`…) ; ces noms ne sont pas des périphériques Windows dans WindClone.

## Lots suivants

Les lots 2 (commandes de base), 3 (commandes système) et 4 (scripts
réalistes) sont ajoutés au fur et à mesure ; leurs sections décrivent alors
uniquement ce qui est prouvé dans l'ISO.
