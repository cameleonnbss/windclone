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

## Lot 2 — commandes de base (0.1.578)

Prouvé par `/tmp/lot2.bat` dans l'ISO (scénario `lot2`, capture
`captures/cmd-lot2.png`) : `dir`, `copy`, `move`, `del`, `ren`, `mkdir`/`md`,
`rd`/`rmdir`, `type`, `echo`, `cls`, `title`, `start`, `find`, `findstr`,
`sort`, `more`, `xcopy`, `attrib +h/-h`, `fc`, `time`, `date`, `ver`, `cd`,
`pushd`/`popd`, `path`.

- `pushd` empile le dossier courant (pile de 8) puis fait `cd` ; `popd`
  restaure le dernier dossier ; sans argument `pushd` affiche la pile.
- `path` sans argument affiche `PATH` (défaut `C:\Windows\system32;C:\Windows`),
  `path <liste>` le mémorise dans l'environnement (`%PATH%`).

### Limites et différences avec Windows

- `find`, `sort` et `fc` sont les programmes `/bin` Unix de WindClone : ils
  exigent des chemins absolus (`/tmp/...`) et n'acceptent pas un fichier
  relatif comme le ferait `find "texte" fichier.txt` sous Windows.
- `path` est informatif : le shell cherche toujours les commandes dans `/bin`
  et le dossier courant, pas dans `PATH`.
- `start` sur un fichier l'ouvre dans la visionneuse WindClone (`view`), sur
  un programme le lance ; il n'y a pas de `start /wait` ni de fenêtre séparée
  pour les programmes synchrones d'un batch.
- `attrib` ne gère que l'attribut caché `+H`/`-H` (pas `+R`, `+S`, `+A`).
- `more` affiche le fichier avec pagination ; dans un batch non interactif il
  n'attend pas de touche page par page.
- `del`, `copy`, `move`, `rd` acceptent les chemins relatifs au dossier
  courant ; `rd` refuse un dossier non vide (pas de `/s /q` dans ce lot).
- `time` et `date` affichent l'heure/date courantes ; la modification de
  l'horloge par `time HH:MM`/`date JJ/MM/AAAA` n'est pas prise en charge.

## Lot 3 — commandes système (0.1.579)

Prouvé par `/tmp/lot3.bat` dans l'ISO (scénario `lot3`, capture
`captures/cmd-lot3.png`) : `tasklist`, `taskkill`, `reg`, `sc`, `schtasks`,
`net`, `ping`, `ipconfig`, `chkdsk`.

- `tasklist` lit la vraie table des processus du noyau (pid, parent, état,
  mémoire, ticks CPU).
- `taskkill /pid N` tue réellement un processus vivant (refusé pour le pid du
  shell ou un pid inexistant).
- `reg add <clé> /v <nom> /d <valeur>`, `reg query <clé> [/v <nom>]`,
  `reg delete <clé> [/v <nom>]` : registre simple en mémoire (8 valeurs,
  clé 47 caractères, nom 23, valeur 47). **Volatile** : perdu au redémarrage,
  ce n'est pas une ruche Windows ni un fichier `NTUSER.DAT`.
- `sc query [nom]` : liste les sous-systèmes réels de WindClone (`AudioSrv`,
  `Dhcp`, `WindCloneFS`, `WindMgr`) avec un état `RUNNING` ; inconnu → 1060.
  `sc start`/`sc stop` **ne pilotent rien** : le shell affiche
  `SIMULATION - aucun gestionnaire de services ; état inchangé` et renvoie 1.
- `schtasks /create /tn <nom> /tr <commande>`, `/query`, `/delete /tn <nom>` :
  tâches stockées en mémoire (4 maximum). **Simulées** : aucune tâche n'est
  déclenchée à une heure donnée ; `/run` ne lance rien et le dit.
- `net user|start|stop|view|share` : **simulation locale** affichée avant la
  réponse ; pas de domaine, pas de partage SMB, `stop` ne change rien.
- `ping` : **simulation explicite**. Loopback (`127.0.0.1`/`localhost`) renvoie
  4 réponses marquées « simulee » (`icmp-real=0`, code 0) ; tout autre nom
  n'est ni résolu ni contacté (`icmp-real=0`, code 1). Aucune trame ICMP
  réelle n'est émise.
- `ipconfig` : lit les vraies informations réseau du noyau (IP, masque,
  passerelle, DHCP, DNS, bail obtenu/écoulé).
- `chkdsk` : **lecture seule**, n'écrit rien et ne répare rien. Le VFS
  WindClone est en RAM : aucun bloc disque n'est vérifié, seul `/` est testé
  accessible (`vfs-root=ok disk-blocks=not-checked`).

### Limites et différences avec Windows

- `taskkill` n'accepte que `/pid` (pas `/im nom.exe`, `/f`, `/t`).
- `ping` n'accepte ni `-n`, ni `-t`, ni taille de paquet, et ne renvoie pas
  de vrai TTL/temps.
- `reg` ne gère ni `regedit`, ni `HKCU` réel, ni `reg export/import` ; les
  valeurs sont des chaînes simples.
- `sc` et `schtasks` sont des façades de simulation : ils le disent dans leur
  sortie et dans le journal série.

## Lot 4 — scripts batch réalistes (0.1.580)

Prouvé par quatre scripts dans l'ISO, lancés par le scénario QEMU `lot4`
(capture `captures/cmd-lot4.png`) :

- `rootfs/tmp/install.bat` : installation simulée de WindApp (`mkdir`,
  `echo` redirigé, `copy`, `if exist`, `type`, marqueur `INSTALL-OK`).
- `rootfs/tmp/backup.bat` : sauvegarde de WindApp (`xcopy`, `copy`,
  vérification `if exist`, marqueurs `BACKUP-VERIF-OK`/`BACKUP-DATA-OK`).
- `rootfs/tmp/menu.bat` : menu en boucle avec `set /p CHOIX=...`, appelle
  les scripts précédents par `call install`, `call backup`,
  `call subparams` ; `q` affiche `MENU-TERMINE` et quitte par `exit /b 0`.
- `rootfs/tmp/subparams.bat` : sous-programmes `call :addition 12 30`,
  `call :salutation WindClone`, paramètres `%1`/`%2`, résultat `set /a`,
  retour `goto :eof`.

### Limites et différences avec Windows

- `goto` et `call :label` ne sont pas autorisés dans un bloc `( ... )` ni
  dans une condition sur une seule ligne : dans le menu, `q` s'écrit donc
  `if "%CHOIX%"=="q" exit /b 0` (deux lignes pour le marqueur et la sortie)
et non `if ... goto fin`.
- Les scripts appelés par `call nom` sont cherchés dans `/tmp/nom.bat`
  (pas de recherche dans le dossier courant ni dans `PATH`).
- `%~dp0` rend le chemin réel du script ; les chemins relatifs des programmes
  `/bin` (`xcopy` excepté) doivent être absolus comme au lot 2.
- Les variables `set` sont partagées entre scripts appelés par `call`
  (pas d'environnement séparé sans `setlocal`), et `setlocal`/`endlocal`
  restaurent aussi le dossier courant (4 niveaux).
