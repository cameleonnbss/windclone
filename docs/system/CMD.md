# cmd.exe et scripts batch natifs

Document de la zone « shell de commandes Windows et scripts batch » de
WindClone. `cmd` est un programme natif du bureau (Win+R `cmd`) qui expose un
`C:\` virtuel au-dessus du VFS WindClone et interprète les fichiers `.bat`/
`.cmd`. Chaque lot est prouvé par un script réel livré dans l'ISO
(`rootfs/tmp/lot*.bat`) et un scénario QEMU (`tools/tests/cmd-test.py`).

## Lot 1 — interpréteur batch (0.1.577)

Prouvé par `/tmp/lot1.bat` exécuté dans l'ISO (scénario `lot1` de
`tools/tests/cmd-test.py`, 25 commandes, capture `captures/cmd-lot1.png`).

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
- `taskkill /pid N [/f]` et `/im nom [/f]` tuent réellement un processus vivant
  (refusé pour le pid du shell ou un pid inexistant). `/f` est accepté :
  l'arrêt est déjà immédiat (même chemin que Task Manager).
- `reg add <clé> /v <nom> /d <valeur>`, `reg query <clé> [/v <nom>]`,
  `reg delete <clé> [/v <nom>]` : registre persistant dans la ruche disque
  `/registry.hive` (32 valeurs, clé 47 caractères, nom 23, valeur 47), avec
  `reg export`/`reg import`. Il survit au redémarrage sur le même disque de
  données ; ce n'est pas un fichier binaire `NTUSER.DAT`.
- `sc query [nom]` : interroge l'état **réel** des sous-systèmes : `AudioSrv`
  (`audio_present`), `Dhcp` (`net_link_up`), `WindCloneFS` (`disk_present`),
  `WindMgr` (boucle bureau) ; chaque ligne porte `real=1` et l'état est
  `RUNNING` ou `STOPPED` selon le matériel/le disque effectivement présent ;
  inconnu → 1060. `sc start`/`sc stop` ne pilotent rien (aucun gestionnaire
  de services) et renvoient 1.
- `schtasks /create /tn <nom> /tr <commande>`, `/query [/tn <nom>]`,
  `/delete /tn <nom>` : tâches persistantes dans `/schtasks.hive` (8 maximum),
  relues au démarrage suivant. Aucune planification horaire réelle : `/run` ne
  lance rien et le dit.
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

- `taskkill` n'accepte pas `/t` (pas d'arbre d'enfants) ; `/f` est équivalent
  à l'arrêt immédiat déjà utilisé.
- `ping` reste une simulation : pas de vrai ICMP, ni temporisation réelle.
- `reg` ne gère ni `regedit`, ni `HKCU` réel ; les valeurs sont des chaînes.
- `sc start`/`stop` et `schtasks /run` ne pilotent rien (pas de gestionnaire
  de services ni de planificateur horaire) ; `sc query` et `schtasks /query`
  lisent l'état réel et la ruche disque.

## Lot 6 — outils système réels (0.1.589)

Prouvé par `/tmp/lot6.bat` puis `/tmp/lot6b.bat` après redémarrage sur le même
même disque de données (scénario `lot6` de `tools/tests/cmd-test.py`, capture
`captures/cmd-lot6.png`) : `reg add` et `schtasks /create` écrits dans
`/registry.hive` et `/schtasks.hive`, relus après reboot, puis supprimés ;
`sc query AudioSrv|WindCloneFS|WindMgr|Dhcp` renvoie l'état réel (`real=1`) ;
`tasklist` montre les PID réels ; `run sleep 30` suivi de `taskkill /f /pid N`
arrête réellement le processus (PID disparu de `tasklist`).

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
  (pas de reche

## Lot 5 — extensions cmd et ruche registre (0.1.581)

Prouvé par `rootfs/tmp/lot5.bat` (exécution interactive `choice` comprise)
puis `rootfs/tmp/lot5b.bat` après un vrai redémarrage sur le même disque,
scénario QEMU `lot5`, captures `captures/cmd-lot5.png` et
`captures/cmd-lot5b.png`.

- `choice /c <choix> [/n] [/m message]` : attend une touche réelle (sans
  Entrée), ignore les touches hors liste, choisit la première touche valide
  et fixe `errorlevel` à son rang (1 pour le premier choix).
- `for /l %i in (debut,pas,fin) do ...` : bornes et pas signés, garde-fou
  1000 itérations.
- `for /r [dossier] %f in (motif) do ...` : parcours récursif réel du VFS
  sous le dossier donné (ou le dossier courant), motifs `*` et `?`, chemins
  complets renvoyés (`/tmp/...`).
- `for /f "delims=... tokens=..." %i in ('commande') do ...` : la commande
  est exécutée avec sa sortie redirigée vers un fichier temporaire VFS
  (`/tmp/_forf.tmp`), puis lue ligne à ligne comme un fichier ; `delims=` et
  `tokens=` restent disponibles comme avant.
- `if exist` accepte les dossiers et les chemins relatifs au dossier courant
  (résolus avec `shell_path`). `if cmdextversion N` est vrai pour N <= 2
  (niveau d'extensions implémenté par WindClone).
- `rd /s [/q]` supprime réellement toute l'arborescence (fichiers puis
  dossiers du plus profond au moins profond) et persiste le disque ; `rd` sans
  `/s` refuse toujours un dossier non vide.
- `attrib [+R|-R] [+S|-S] [+H|-H] <chemin>` applique les attributs dans le
  VFS ; `attrib <chemin>` les affiche (`shell: attrib query ... r=.. s=.. h=..`).
  `+R` refuse réellement toute écriture/redirection vers le fichier `+S` et
  `+H` sont conservés dans l'entrée disque (`e[122]` bits 1/2/4) et restaurés
  par `disk_load` au redémarrage.
- `del /s [/q] <motif>` supprime récursivement les fichiers dont le nom
  correspond au motif sous le dossier indiqué ; les autres fichiers restent.
- `move /y` remplace le fichier de destination existant ; `copy /b [/y]`
  accepte les commutateurs binaires (copie octet pour octet via le VFS).
- `find`, `sort` et `fc` acceptent désormais un fichier relatif du dossier
  courant : le shell résout l'argument qui existe dans le VFS local vers son
  chemin absolu avant de lancer le binaire `/bin` (les binaires eux-mêmes
  n'ont pas été modifiés et exigent toujours un chemin absolu).
- `reg add|query|delete|export|import` utilise une vraie ruche fichier
  `/registry.hive` dans le VFS (32 valeurs max, clé 47, nom 23, valeur 47),
  réécrite par `disk_save()` à chaque modification et rechargée au boot.
  `reg export <clé> <fichier>` écrit un format texte `[CLÉ]` +
  `"Nom"="Valeur"` ; `reg import <fichier>` le relit et réinsère/remplace les
  valeurs. `reg query <clé>` sans `/v` liste toutes les valeurs de la clé.
- `setx NOM=VALEUR` (ou `setx NOM VALEUR`) est persistant dans `/settings.ini`
  et visible dans la session ; `setx` seul liste les variables persistantes.
- `ping -n <1..10> [-w <ms>] [-i <ttl>] [-l <taille>] <hôte>` reste une
  **simulation annoncée** : `-n` fixe le nombre de réponses simulées,
  `-w` est journalisé comme intervalle de simulation (`timeout_ms=`), `-i` et
  `-l` comme TTL/taille simulés ; aucune trame ICMP réelle n'est émise et un
  nom non loopback renvoie toujours code 1.
- `taskkill /im <nom>` tue tous les processus vivants dont le nom de base
  correspond (le pid du shell est protégé) et journalise `killed=N`.

### Limites et différences avec Windows

- `choice` ne gère ni `/t` (délai), ni `/d`, ni les touches spéciales ; seule
  la saisie interactive d'un caractère de `/c` est acceptée.
- `for /r` limite la collecte à 64 éléments et `for /l` à 1000 itérations ;
  les noms longs au-delà de 79 caractères sont tronqués dans le chemin passé
  au corps de la boucle.
- `for /f` sur commande exécute la commande de façon synchrone et passe par
  `/tmp/_forf.tmp` (taille de lecture 4096 octets) ; `usebackq` et les options
  sont livrés au lot 7 (0.1.598) ci-dessous.
- `attrib` +A, /S et /D sont livrés au lot 10 (0.1.601) ci-dessous (pas de FAT).
- `reg` n'est pas le format binaire de Windows (`NTUSER.DAT`) ; types et ruche HKCU séparée livrés au lot 11 (0.1.602) ci-dessous, pas de `REG_BINARY` ni de suppression de clé entière.
- `ping` reste une simulation : pas de vrai ICMP, pas de temporisation réelle
  entre les réponses, pas de résolution DNS.
- `taskkill /im` compare le nom de base exact (sensible à la casse comme
  `ci_equal`), sans joker `*`, et `/t` ne tue pas les enfants.rche dans le dossier courant ni dans `PATH`).
- `%~dp0` rend le chemin réel du script ; les chemins relatifs des programmes
  `/bin` (`xcopy` excepté) doivent être absolus comme au lot 2.
- Les variables `set` sont partagées entre scripts appelés par `call`
  (pas d'environnement séparé sans `setlocal`), et `setlocal`/`endlocal`
  restaurent aussi le dossier courant (4 niveaux).


## Lot 7 — `for` complet et expansion retardée (0.1.598)

- `for /f` : `usebackq`, `delims=` (vide = aucun délimiteur), `tokens=`,
  `skip=N`, `eol=c` (défaut `;`), source `"fichier"`, `'commande'` ou
  `` `commande` `` (usebackq).
- `for /r`, `for /l`, `for %%i in (liste)` et modificateurs `%~nx<var>`,
  `%~dp<var>`, `%~fs<var>` (chemin complet préfixé par le lecteur).
- `setlocal enabledelayedexpansion` / `disabledelayedexpansion` et `!var!`
  dans le corps des boucles. Preuve : `rootfs/tmp/lot7.bat`, scénario QEMU
  `lot7` vert, capture `captures/cmd-lot7.png`.

## Lot 8 — `set /a`, conditions, `goto`, `call`, `exit /b` (0.1.599)

- `set /a` : `+ - * / %`, parenthèses, `<< >> & | ^ ~ !`, virgule, variables
  en hexadécimal `0x...` et littéraux hexadécimaux. La ligne `set /a` est
  soustraite au parseur de tubes/redirections (les opérateurs `| & <<`).
- `if exist`, `if defined`, `if errorlevel`, `if not`, `else`, comparaisons
  `==`, `equ/neq/lss/leq/gtr/geq`.
- `goto :label` fonctionne depuis un `if`, un `for` ou un bloc ; `call :label`
  avec paramètres ; `call autre.bat` rend la main ; `exit /b N` dans un
  sous-programme revient à l'appelant avec `errorlevel` N, sinon termine le
  script. Preuves : `rootfs/tmp/lot8.bat`, `rootfs/tmp/lot8sub.bat`, scénario
  `lot8` vert, capture `captures/cmd-lot8.png`.

## Lot 9 — redirections, tubes, chaînes `&&`/`||` (0.1.600)

- `>`, `>>`, `<`, `2>`, `2>&1`, `|` et chaînes `&&` / `||` (hors guillemets),
  avec propagation d'`errorlevel` entre chaque étape et après un tube (code
  de la dernière étape). Preuve : `rootfs/tmp/lot9.bat`, scénario `lot9`
  vert, capture `captures/cmd-lot9.png`.

## Lot 10 — commandes fichiers (0.1.601)

- `attrib` : `+A`/`-A` (bit archive réel dans tmpfs, persisté disque octet
  `e[122]` bit 3), `+R`/`-R`, `+H`/`-H`, `+S`/`-S`, `/S` récursif, `/D`.
- `xcopy` et `robocopy` : copie récursive `/S` `/E`, `/MIR` (supprime en
  destination ce qui n'existe plus en source), filtre `/D` (plus récent que
  la destination) et `/D:AAAA-MM-JJ` (date minimale de modification).
- `findstr` : `/R` regex basique (`.`, `*`, `^`, `$`, `[...]`, `\x`),
  `/L`, `/I`, `/V`, `/N`, `/C:`. `type` accepte plusieurs fichiers.
  `fc`, `find`, `sort`, `more`, `tree` restent disponibles.
- Preuve : `rootfs/tmp/lot10.bat`, scénario `lot10` vert, capture
  `captures/cmd-lot10.png`.

## Lot 11 — environnement et registre (0.1.602)

- `reg add/query` : `/T REG_SZ`, `REG_EXPAND_SZ`, `REG_DWORD` (valeur hex
  `0xff` ou décimale, stockée en décimal, exportée `dword:000000FF`).
- Ruche `HKCU` isolée et persistante dans `/registry-hkcu.hive` ; les autres
  clés restent dans `/registry.hive`. `reg export`/`reg import` conservent le
  type (`"x"="s"`, `"x"=hex(2):"s"`, `"x"=dword:XXXXXXXX`) et survivent au
  redémarrage.
- `setx` (utilisateur) et `setx /m` (système) sont stockés séparément dans
  `/settings.ini` (`setx_` / `setxsys_`) et rechargés au démarrage. Preuves :
  `rootfs/tmp/lot11.bat`, `rootfs/tmp/lot11b.bat`, scénario `lot11` (deux
  boots) vert, capture `captures/cmd-lot11.png`.

## Lot 12 — réseau et tâches (0.1.603)

- `ipconfig` lit le bail DHCP réel du noyau ; `ping` reste une simulation
  annoncée (`icmp-real=0`, loopback simulé, autre hôte non contacté, code 1).
- `net user` (liste, ajout `/add`, suppression `/delete`, interrogation) et
  `net localgroup` (Administrators, Users, Guests ; `/add`, `/delete`,
  interrogation) sont persistants dans `/net.hive` et rechargés au démarrage.
  Ce sont des comptes simulés, séparés des comptes Unix de `/etc/accounts`.
- `schtasks /run /tn <nom>` exécute réellement la commande stockée via
  l'interpréteur du shell ; `/query`, `/create`, `/delete` persistent dans
  `/schtasks.hive`. Preuves : `rootfs/tmp/lot12.bat`,
  `rootfs/tmp/lot12b.bat`, scénario `lot12` (deux boots) vert, capture
  `captures/cmd-lot12.png`.

### Limites des lots 7 à 12 (mises à jour par le lot 13)

- `set /a` est passé en 64 bits au lot 13 ; pas de `set /a` sur les chaînes.
- `xcopy` copie désormais les attributs (lot 13) ; `robocopy` ne les copie
  toujours pas ; `/D:JJ-MM-AAAA` à la française n'est pas accepté, seul
  `AAAA-MM-JJ` l'est.
- `findstr /R` gère `\{n,m\}` depuis le lot 13 ; ni classes POSIX, ni
  `\<`/`\>`.
- `reg` gère `REG_BINARY`/`REG_MULTI_SZ` depuis le lot 13 ; pas de
  suppression d'une clé entière ; `reg query` sans `/v` liste les valeurs.
- `ping` contacte réellement la pile réseau depuis le lot 13.

## Lot 13 — cmd.exe : rejeu des lots 1 à 6, manques comblés, nouvelles commandes (0.1.639)

- Rejeu QEMU des scénarios `lot1` à `lot6` sur l'ISO 0.1.639 : `set /p` est
  de nouveau intercepté après la redirection (`lot1`), le journal `xcopy`
  utilise les chemins résolus sans `/` initial (`lot2`, `lot4`), `for /f`
  sur commande ouvre `/tmp/_forf.tmp` avec un chemin terminé par NUL (`lot5`).
- `set /a` : arithmétique 64 bits signée (`4294967296+1`, `1<<40`,
  `-4294967297`), décalage jusqu'à 63, `LLONG_MIN` imprimé correctement.
- `reg` : `REG_BINARY` (hexadécimal contigu, `hex:` à l'export/import) et
  `REG_MULTI_SZ` (chaînes séparées par `;`, export `hex(7):`), types
  conservés dans les ruches `'4'`/`'7'` et relus après redémarrage.
- `findstr /R` : quantificateurs `{n}`, `{n,}`, `{n,m}`, `+`, `?`.
- `xcopy` : copie `hidden`, `readonly`, `system`, `archive` (fichiers et
  dossiers), options `/A` (archive seulement) et `/M` (archive puis efface le
  bit source), journal `... attr=1 a=X m=Y`.
- `ping` réel : écho ICMP par `net_ping_ip()` dans la pile réseau (E1000 +
  SLIRP pour `10.0.2.2`, boucle locale noyau pour `127.0.0.1`), temporisation
  et taille réelles, journal `icmp: echo reply ... loopback=0/1` et
  `shell: ping real ...`. Les noms DNS sont refusés explicitement
  (`reason=dns-unsupported`, code 1) car aucun résolveur n'est encore câblé.
- Nouvelles commandes : `tar` (enveloppe `/bin/tar`, chemins cmd traduits en
  VFS, `-cf`, `-tf`, `-xf`, `-C`), `curl` (HTTP/HTTPS synchrone via la pile
  réseau, `-o`, `-s`, code retour 1 sur HTTP >= 400 ou erreur), `where`
  (recherche dans `/bin` et le dossier courant), `comp` (comparaison
  octet par octet, code 1 + décalage si différent), `tree`, `fc`, `timeout`
  (`/t` réel, `/nobreak`), `start`, `assoc` et `ftype` (tables persistantes
  `/assoc.hive` et `/ftype.hive`, 32 entrées, lignes brutes).
- Interpréteur : `setlocal`/`endlocal` (pile d'environnement et d'options,
  `setlocal enabledelayedexpansion`), expansion retardée `!var!` dans les
  boucles, `shift` (décalage de `%1`..`%9`, journal
  `shell: batch shift args now %1=...`), `call :label` (simple et imbriqué,
  retour par `goto :eof` ou `exit /b`).
- Preuves : scripts `rootfs/tmp/lot13a.bat`, `lot13b.bat`, `lot13b2.bat`,
  `lot13c.bat`, `lot13d.bat` ; scénarios `lot13a`, `lot13b` (deux boot),
  `lot13c`, `lot13d` (serveur HTTP local réel) verts ; captures
  `captures/cmd-lot13a.png` à `captures/cmd-lot13d.png` et recaptures
  `captures/cmd-lot1.png` à `cmd-lot6.png`.

### Limites restantes du lot 13

- `ping` n'accepte que des adresses IPv4 littérales ou `localhost` ; pas de
  résolution DNS, pas d'options `-i`/`-f`/`-6`.
- `curl` : pas de redirections automatiques (`-L`), pas de reprise, pas de
  verbes autres que GET, pas de proxy ; HTTPS dépend de la pile TLS existante
  et n'a pas été prouvé localement faute de serveur TLS de test.
- `tar` dépend de `/bin/tar` ; pas de compression gzip/bzip2, pas d'options
  `-z`/`-j` au-delà de ce que fait `/bin/tar`.
- `assoc`/`ftype` : listes plafonnées à 32 entrées chacune ; `ftype` stocke
  la commande telle quelle sans validation de l'exécutable cible.
- `shift /n` et les paramètres `%*`/`%~` combinés à `shift` ne sont pas
  gérés ; `shift` décale d'un rang.
- `setlocal` n'isole pas le répertoire courant (seulement variables et
  expansion retardée).

## Lot 14 — ping DNS/options, curl étendu, tar gzip, assoc/ftype dynamiques, shift /n, setlocal cwd

- `ping` : résolution DNS réelle via le résolveur de la pile (`dns_resolve`/
  `dns_visit`, serveur DHCP), options `-n`/`-c` (nombre), `-l`/`-s` (taille),
  `-w` (délai en ms), `-W` (délai en s), `-i` (TTL) ; ICMP réel IPv4 et
  loopback. IPv6 (`-6` ou adresse avec `:`) est refusé explicitement
  (`shell: ping refused ... reason=ipv6-unsupported`). Un nom introuvable est
  refusé (`reason=dns-failed`). Preuve : `10.0.2.2`, `localhost` (2 réponses,
  48 octets), `example.com` résolu, nom invalide refusé.
- `curl` : redirections HTTP suivies (302 -> 200), reprise de téléchargement
  `-C -` (taille du fichier existant, `Range`, réponse 206, ajout à la suite)
  ou `-C N`, verbes `-X POST`/`PUT`, `-d DONNEES`, `-I`/`HEAD`, sortie `-o`,
  silencieux `-s`. HTTPS réel via BearSSL avec vérification du certificat et
  du nom d'hôte (`https://example.com/` -> 200, `secure=1`, certificat
  valide, corps « Example Domain »). Journal :
  `shell: curl url=... http=... bytes=... ok=... secure=... file=... timeout=... method=... resume=...`
  et, pour HTTPS, `net: fetch ok secure=1 cert=1 tls: ... CERT VALIDE`.
- `tar` : `-czf` (création gzip), `-tzf` (liste), `-xzf` (extraction) avec
  vraie compression/décompression gzip via `src/user/gzip_core.h` et le
  moteur miniz 3.0.2 (`src/user/miniz_wc.c`, lié dans `/bin/tar`). Preuve :
  archive `.tar.gz`, liste, extraction, `comp` identique octet par octet et
  `gzip -t` valide.
- `assoc`/`ftype` : table dynamique en mémoire noyau (croissance par
  doublement, plus de plafond de 32 entrées), persistance dans `/assoc.hive`
  et `/ftype.hive`. `assoc` exige une extension `.xxx` valide ; `ftype` exige
  une cible existante (`/bin/<commande>` ou chemin VFS), sinon
  `shell: batch ftype refused - target not found` / `assoc refused - bad extension`.
  Preuve : 40 associations et 40 types posés, relus après redémarrage.
- Interpréteur : `shift /n` décale `%1`..`%9` de `n` rangs sans modifier `%0`
  (journal `shell: batch shift args now %1=... n=N`), refuse un compteur
  invalide ; `setlocal`/`endlocal` sauve et restaure aussi le répertoire
  courant (`shell: batch setlocal depth 1 cwd=...`,
  `shell: batch endlocal depth 0 cwd=...`).
- Preuves : scripts `rootfs/tmp/lot14a.bat` à `lot14e.bat` (et `lot14d2.bat`
  pour le redémarrage), scénarios QEMU `lot14a` à `lot14e` verts sur l'ISO
  0.1.663, captures `captures/cmd-lot14a.png` à `captures/cmd-lot14e.png`.

### Limites restantes du lot 14

- `ping` : IPv6 non pris en charge par la pile réseau ; pas de fragmentation
  ICMP au-delà de la taille de trame retenue.
- `curl` : TLS 1.2 uniquement via BearSSL, pas de proxy ni jar de cookies
  dédié ; la reprise suppose un serveur qui honore `Range`.
- `tar` : seul gzip est compressé/décompressé (`-z`) ; pas de bzip2/xz.
- `assoc`/`ftype` : les entrées restent des lignes brutes `clé=valeur`.

## Lot 15 — curl cookies/en-têtes/formulaire/codes, batch complet, redirections et sous-programmes (0.1.690)

- `ping` : IPv6 reste refusé explicitement (`reason=ipv6-unsupported`) car la
  pile réseau du noyau est IPv4 seule ; prouvé par `ping -6 ::1` (code 1)
  et le loopback IPv4 réel.
- `tar` : gzip (`-z`) reste le seul format compressé. bzip2 (`-j`) et xz (`-J`)
  sont refusés par `/bin/tar` avec le code 2 et le message « not supported » ;
  aucun moteur bzip2/xz n'existe dans le projet et aucun code tiers n'a été
  ajouté. Documenté dans les limites.
- `curl` : options ajoutées `-b` (ligne `nom=valeur` ou jar Netscape),
  `-c` (écriture d'un jar Netscape depuis le bac à cookies), `-H` (jusqu'à 6
  en-têtes personnalisés, envoyés en HTTP et HTTPS, remplaçant User-Agent ou
  Content-Type homonymes), `-d` cumulable (formulaire
  `application/x-www-form-urlencoded`), `-f` (échec HTTP >= 400). Codes de
  sortie alignés sur curl : 0 succès (même sur 404 sans `-f`), 1 protocole non
  supporté, 2 usage, 3 URL invalide, 6 DNS impossible, 7 connexion/réseau non
  prêt, 22 HTTP >= 400 avec `-f`, 23 erreur d'écriture, 28 délai dépassé,
  35 échec TLS, 60 certificat refusé, 52 réponse HTTP vide. Journal :
  `shell: curl url=... http=... bytes=... ok=... secure=... file=... timeout=... method=... resume=... exit=... cookies=... headers=...`.
- Interpréteur batch : `for /f` (fichier ou commande, `delims=`, `tokens=`,
  `skip=`, `eol=`, `usebackq`), `for /l`, `for %%i in (...)`, `for /r`, `/d`,
  `call :label` avec arguments et appels imbriqués, `goto :eof`, `exit /b N`,
  `set /a` étendu aux comparaisons `== != < <= > >=` et aux opérateurs
  logiques `&&` et `||` (la ligne `set /a` n'est plus coupée par la chaîne de
  commandes), `findstr /r` avec expressions régulières (recherche de motif
  n'importe où dans la ligne, ancrages `^`/`$`, `.`, `*`, `+`, `?`, `[...]`,
  `{n,m}`), `xcopy`, `robocopy`, `choice`, `timeout /t`, `start`.
- Redirections : `>`, `>>`, `<`, `2>&1`, tubes entre commandes internes
  (`type ... | findstr ...`, `dir | findstr ...`) et `| more` ; `more` pagine
  maintenant de façon synchrone par pages de 8 lignes (Entrée/Espace : suite,
  Q : quitter), donc un script attend réellement la lecture.
- Sous-programmes : `setlocal`/`endlocal` dans un `call :label` isolent les
  variables et le répertoire courant ; `%errorlevel%` et `if errorlevel N`
  (vrai pour un code >= N) lisent un code réellement mis à jour par `exit /b`,
  `findstr` et les programmes ; la retenue d'ERRORLEVEL d'un `exit /b` est
  libérée au lancement du programme suivant.
- Preuves : scripts `rootfs/tmp/lot15a.bat` à `lot15e.bat`, scénarios QEMU
  `lot15a` à `lot15e` verts sur l'ISO 0.1.690, captures
  `captures/cmd-lot15a.png` à `captures/cmd-lot15e.png`.

### Limites restantes du lot 15

- `ping` : IPv6 non pris en charge par la pile (IPv4 uniquement).
- `tar` : pas de bzip2 ni de xz (aucun moteur), gzip seul.
- `curl` : TLS 1.2 BearSSL, pas de proxy, pas de HTTP/2 ; le jar de cookies
  utilise le format Netscape simplifié (domaine/chemin/expiration non
  réécrits) ; pas de reprise d'envoi.
- `findstr /r` : expressions de base sans alternative `|` ni groupes `()`.
- `more` : 8 lignes par page ; `set /a` calcule en 64 bits signés (pas de
  troncature 32 bits de Windows).

## Lot 16 — findstr /r complet, more réel, set /a 32 bits, curl envoi/reprise/-k, script complet (0.1.693)

- `findstr` : moteur d'expressions régulières réécrit (`src/kernel/ui/desktop/shell_findstr16.inc`) :
  alternative `|`, groupes `(...)`, classes `[a-c]` et `[^a-c]`, ancrages `^`/`$`,
  quantificateurs `* + ? {n,m}`, échappement `\`, recherche en sous-chaîne.
  `/c:` reste littéral (même avec `/r`), plusieurs motifs sont combinés en OR
  (journal `shell: findstr patterns=K matches=N`), `/v` inverse, `/s` parcourt
  récursivement un dossier ou un motif `*`/`?` avec préfixe `chemin:` dans la
  sortie et un journal par source. Le parseur de tube, de redirection et
  d'entrée ne coupe plus sur `|`, `>` ou `<` entre guillemets, donc
  `type f | findstr /r "cat|dog"` fonctionne. Codes : 0 trouvé, 1 aucun, 2 erreur.
- `more` : la page est la hauteur réelle de la grille du terminal moins la ligne
  du prompt (`SHELL_ROWS - 1` = 16 lignes sur la fenêtre 17x62) ; journal
  `shell: more lines=N pages=N rows=16`. Espace affiche la page suivante,
  Entrée une seule ligne (`shell: more enter line=K/Y`), Q quitte. Les scripts
  lot15d et lot16b paginent sur 20 lignes.
- `set /a` : entiers 32 bits signés (`src/kernel/ui/desktop/shell_seta16.inc`),
  bornes `-2147483648`..`2147483647`. Le dépassement en `+`, `-`, `*`, négation,
  `INT_MIN/-1` ou littéral hors plage et la division/modulo par zéro échouent
  avec errorlevel 1 sans modifier la variable : messages
  `SET /A: DEPASSEMENT 32 BITS.` / `SET /A: DIVISION PAR ZERO.` et journaux
  `shell: <qui> set /a refused - overflow|division by zero|bad expression`.
  Les décalages restent 32 bits (compteur `& 31`) et n'échouent pas ;
  les littéraux hexadécimaux sont lus comme motif 32 bits.
- `curl` : `-T FICHIER`/`--upload-file` (PUT par défaut, corps fichier jusqu'à
  2048 octets, `Content-Type: application/octet-stream`) et `-C N` pour la
  reprise d'envoi (seuls les octets depuis N partent avec
  `Content-Range: bytes N-(taille-1)/taille` ; `-C -` avec `-T` est refusé
  code 2 ; offset au-delà code 26). `-m SEC`/`--max-time` fixe le budget de la
  requête (défaut 45 s) et rend 28 à l'expiration ; valeur invalide code 2.
  `-k`/`--insecure` accepte un certificat non fiable via un vtable
  d'acceptation BearSSL (`tls_set_insecure`, `acc_vtable` dans
  `src/kernel/net/tls.c`) et n'est actif que pour la requête concernée ;
  journal TLS `CERT IGNORE (-k)`. `-o FICHIER` écrit le corps dans le fichier.
  Journal curl complété par `insecure=0|1`, `max_time=N`, `upload=FICHIER`.
  Codes vérifiés : 0, 2, 22, 26, 28, 60.
- Script batch complet : `rootfs/tmp/lot16e.bat` combine `for /f`, `call :label`,
  `set /a`, `findstr /r`, redirections `>`/`>>` puis `type` et `comp` ; le
  fichier `result.txt` est comparé octet par octet à `expected.txt`
  (`comp ... identical=1 bytes=41`).
- Preuves : scripts `rootfs/tmp/lot16a.bat` à `lot16e.bat`, scénarios QEMU
  `lot16a` à `lot16e` verts sur l'ISO 0.1.693, captures
  `captures/cmd-lot16a.png` à `captures/cmd-lot16e.png`. `lot13a.bat` et
  `lot15d.bat` adaptés (set /a 32 bits, more 16 lignes) et rejoués.

### Limites restantes du lot 16

- `findstr /r` : le moteur à retour arrière ne gère pas les classes POSIX
  `[:alpha:]` ni les quantificateurs gourmands/possessifs distincts ; les
  quantificateurs sont bornés à 64 répétitions ; `{n,m}` n'est pas validé
  au-delà.
- `more` : lecture des touches Espace/Entrée/Q uniquement, pas de défilement
  arrière ni de recherche.
- `set /a` : octal non pris en charge (les zéros de tête restent décimaux),
  `%VAR%` doit être développé par l'appelant, pas de 64 bits.
- `curl` : corps d'envoi plafonné à 2048 octets, reprise d'envoi par offset
  explicite seulement (pas de `-C -` avec `-T`), `--max-time` en secondes
  entières, TLS 1.2 BearSSL uniquement.


## Lot 17 — cmd.exe/batch : findstr POSIX/{n}/{n,m}/>64 motifs, more arrière, set /a 64 bits/octal, curl corps long/proxy, call dans for/if, setx/%cmdcmdline%/2>&1/shift, tar bzip2/xz, ping IPv6 (0.1.763)

- `findstr /r` : classes POSIX `[[:alpha:]]`, `[[:digit:]]`, `[[:alnum:]]`,
  `[[:punct:]]` (et les autres classes usuelles), quantificateurs `{n}` et
  `{n,m}` (répétitions bornées à 127), jusqu'à 128 motifs (`shell: findstr
  patterns=K matches=N`) lus par `cmd_findstr_raw` sans la limite de 16 mots
  du tokeniser général ; `/c:` reste littéral (même avec `/r`), `/v` inverse,
  `/s` et les motifs multiples inchangés. `BAT_LINE_MAX` passe à 256 octets.
- `more` : pagination sur la hauteur réelle (`rows = term.grid_rows - 1`, 16
  lignes sur la fenêtre 17x62), touches fléchées/PageUp/PageDown décodées
  (séquences CSI `ESC [ A/B` et `ESC [ 5~/6~`) : PageUp et flèche haut
  réaffichent la page précédente (`shell: more scroll back line=K/N`,
  `shell: more at top` en haut), PageDown (`shell: more pagedown`), flèche bas
  et Entrée avancent ; Espace/PageDown page suivante, Q quitte. Le script
  `lot17c.bat` fait 40 lignes sur 3 pages avec retour arrière réel.
- `set /a` : évaluateur 64 bits signés (`src/kernel/ui/desktop/shell_seta17.inc`),
  littéraux octaux `0...` (`010` = 8, `-010` = -8, chiffre 8/9 refusé),
  hexadécimal 64 bits (`0xFFFFFFFF`, `0x7FFFFFFFFFFFFFFF`), décimal
  `INT64_MIN`..`INT64_MAX`. Dépassement en `+`, `-`, `*`, négation,
  `INT64_MIN/-1` ou littéral hors plage : message `SET /A: DEPASSEMENT 64
  BITS.`, journal `shell: <qui> set /a refused - overflow`, errorlevel 1 sans
  modifier la variable ; division/modulo par zéro et expression invalide
  inchangés. Les décalages restent 64 bits (compteur `& 63`).
- `curl` : corps d'envoi jusqu'à 4095 octets (tampons `form`, `upbuf`,
  `post_body`, `req_post` portés à 4096, file TCP `TX_MAX` à 8192), `-T`
  PUT jusqu'à 3025 octets testés et `-C 5` qui reprend à l'octet 5
  (`Content-Range: bytes 5-...`, 3020 octets envoyés). Proxy HTTP :
  `--proxy URL`/`-x URL` ou variables `HTTP_PROXY`/`ALL_PROXY` ; la requête est
  envoyée au proxy avec une ligne absolue `GET http://hote:port/chemin` et un
  en-tête `Host` d'origine (`hote:port` hors port 80), journal
  `proxy=hote:port`. Proxy HTTPS : refusé au lot 17 (errorlevel 1, `shell: curl refused - https proxy
  unsupported exit=1`), désormais réel par tunnel CONNECT depuis le lot 18
  (voir ci-dessous). `--http2` est
  reconnu mais non pris en charge par le client HTTP/1.1 embarqué : message
  `CURL: HTTP/2 NON PRIS EN CHARGE (HTTP/1.1).`, journal
  `shell: curl http2 unsupported - using HTTP/1.1`, puis requête HTTP/1.1
  normale ; journal `http2=0`.
- `call :label` : autorisé dans un corps `for /f` et dans les blocs `if`/
  `else`, par exécution en ligne du texte du label (`shell: batch call :LABEL
  -> line N inline`, `bat_call_label_inline`) sans quitter le script courant.
- `setx` et `%cmdcmdline%` : `%cmdcmdline%` vaut
  `C:\Windows\system32\cmd.exe` au démarrage, et
  `C:\Windows\system32\cmd.exe /c C:\chemin\script.bat` pendant un script
  (`shell: cmdcmdline ...`), restauré après. `setx PATH=valeur` propage
  immédiatement la valeur utilisateur en fin de PATH système (ou du PATH
  système par défaut `C:\Windows\system32;C:\Windows`) :
  `shell: setx PATH propagated sys+user` ; au démarrage, les PATH système et
  utilisateur persistés sont combinés (`shell: path user propagated sys+user`).
- Redirections `2>&1` : vérifiées avec `> fichier 2>&1`, `>> fichier 2>&1`,
  `2>&1 | prog` et sur une commande interne ; `shift /n` décale `%1..%9` et
  `%*` de n rangs (`shell: batch shift args now %1=... n=N`), `shift /2` et
  `shift` testés.
- `tar` : bzip2 (`-j`/`--bzip2`, `-xjf`, `-tjf`) et xz (`-J`/`--xz`/`--lzma2`,
  `-xJf`, `-tJf`) réels en création, listage et extraction, avec auto-détection
  des magics BZh et xz pour `-xf`/`-tf` ; `-xf`/`-tf` gzip inchangés. La
  création xz produit un flux LZMA2 valide à tranches non compressées (pas de
  gain de taille, décodage complet par xz-embedded).
- `ping -6` : IPv6 réel (`src/kernel/net/icmp6.c`) : `::1` en boucle locale
  noyau (`shell: ping6 real host=::1 icmp6-real=1 loopback=1 ...`), adresses
  on-link résolues par NDP (NS/NA, multicast 33:33) puis écho ICMPv6 réel avec
  somme de contrôle pseudo-en-tête (`shell: ping6 real host=fec0::2
  icmp6-real=1 loopback=0 ... received=1`). Les IPv4 et le refus des noms non
  résolus restent inchangés.
- Preuves : scripts `rootfs/tmp/lot17a.bat` à `lot17f.bat`, scénarios QEMU
  `lot17a` à `lot17f` verts sur l'ISO 0.1.763, captures
  `captures/cmd-lot17a.png` à `captures/cmd-lot17f.png` et journaux
  `captures/cmd-lot17*.log`. `lot13a.bat`, `lot15a.bat`, `lot16c.bat` adaptés
  à la sémantique 64 bits / IPv6 / tar bzip2-xz, et scénarios existants
  `lot1` à `lot16e` rejoués sans régression.

### Limites restantes du lot 17

- `set /a` : opérateurs logiques binaires et `%VAR%` restent ceux du lot 16 ;
  pas de débordement de décalage (compteur `& 63`).
- `curl` : HTTP/2 non supporté (HTTP/1.1 seulement ; raison exacte au lot 18),
  corps d'envoi plafonné à 4095 octets par les tampons noyau ; proxy HTTPS
  CONNECT traité par le lot 18 ; `Host` n'ajoute le port que hors port 80.
- `more` : pas de recherche dans le fichier.
- `tar` : la création xz n'utilise pas de compresseur LZMA2 (tranches non
  compressées valides) ; bzip2 compresse réellement.
- `ping -6` : pas de NDP hors lien, pas de résolution DNS IPv6 ni de zone
  `%iface`.


## Lot 18 — cmd.exe/batch : curl CONNECT réel + limite HTTP/2 exacte, `for` combinés et blocs, `!var!`/`%cmdcmdline%`/setlocal imbriqué, `call`/`cmd /c`/`/k`/`exit /b`, commandes natives (0.1.802)

- `curl` HTTPS par proxy HTTP : le tunnel `CONNECT hote:port HTTP/1.1` est
  réellement établi par `src/kernel/net/tls.c` (état `TLS_CONNECT`, réponse
  `200`, journal `tls: proxy CONNECT 10.0.2.2:8443` puis
  `tls: proxy CONNECT established 200`), puis la poignée de main TLS BearSSL
  et la requête HTTPS passent dans le tunnel. Preuve `lot18d.bat` :
  `curl -s -k --proxy http://10.0.2.2:8888 https://10.0.2.2:8443/secure`
  renvoie le corps `secure-lot16` (code 0, `secure=1`, `proxy=10.0.2.2:8888`) ;
  sans `-k`, le certificat auto-signé est refusé (`exit=60`, message
  `CERTIFICAT REJETE: CERTIFICAT AUTO-SIGNE: RACINE ABSENTE DE LA TABLE`).
- `curl --http2` : **non implémenté**. Raison technique exacte : le client
  HTTPS du noyau utilise BearSSL en TLS 1.2 sans négociation ALPN `h2` ; le
  client HTTP (`src/kernel/net/http.c`) est un parseur linéaire de réponse
  HTTP/1.1 vers un fichier VFS, sans HPACK (table d'index statique/dynamique
  et décodage Huffman absents), sans couche de trames binaires HTTP/2
  (`HEADERS`, `DATA`, `SETTINGS`, `WINDOW_UPDATE`, `RST_STREAM`, `PING`,
  `GOAWAY`), sans multiplexage ni contrôle de flux, et avec un corps bufferisé
  de taille statique. `--http2` se replie donc sur HTTP/1.1 : message
  `CURL: HTTP/2 NON PRIS EN CHARGE (HTTP/1.1).`, journal
  `shell: curl http2 unsupported - using HTTP/1.1`, champ `http2=0` ; preuve
  `lot18d.bat` avec `http://10.0.2.2:8080/file` et corps `file-body-lot16`.
- `for` : `/d`, `/r`, `/l` et `/f` avec `usebackq`, `delims`, `tokens`,
  `skip`, `eol` combinés dans un même script (`lot18a.bat`), plus les blocs
  multi-lignes `for ... do (` ... `)` : le lecteur de script collecte les
  lignes jusqu'à `)` et `batch_for_body` rejoue chaque ligne avec la variable
  de boucle substituée (journal `shell: batch for /f file=tmp/l18/data.txt
  lines=4 delims=, tokens=1,3 usebackq=1 skip=1`, lignes `ROW=alpha-rouge`,
  `beta-vert`, `gamma-bleu`). Un bloc trop long (> `BAT_LINE_MAX` 256 octets
  une fois joint) est refusé (`shell: batch for block refused - too long`).
- Variables et scopes : `!var!` est développé à l'exécution dans un bloc `if`
  et dans une boucle `for /l` (`set V=iter-%%i` puis `echo LOOP=!V!`), sans
  expansion hâtive ; `setlocal enabledelayedexpansion` imbriqué avec
  `setlocal disabledelayedexpansion` / `endlocal` restaure la valeur et l'état
  de délai (`INNER=!V!` littéral, `OUTER=iter-3`, `NESTED=niveau2`,
  `BACK=iter-3`) ; `%cmdcmdline%` vaut
  `C:\Windows\system32\cmd.exe /c C:\tmp\lot18b.bat` dans un script et
  `C:\Windows\system32\cmd.exe` au prompt.
- Scripts : `call l18sub un deux` entre deux `.bat` transmet les arguments et
  le code retour 7 (`SURC=7`, `SUBRES=un-deux`), `call l18sub seul` retourne 3
  (`SURC2=3`) ; `cmd /c echo ...`, `cmd /c exit /b 5` (code propagé 5),
  `cmd /k echo CMDK-OK`, `cmd /c l18exit` (code 9 via `exit /b`) ; `exit /b`
  dans un script appelé propage le code au parent. `lot18f.bat` enchaîne
  `for /f` + `call :label` + délai, `cmd /c` avec redirection et `exit /b`,
  `start /wait`, `comp`, `fc /b` et `call l18sub`.
- Commandes natives : `dir` trie `/o:n`, `/o:s`, `/o:d` (et inverse), filtre
  `/a:d`, `/a:-d`, `/a:h` et journalise
  `shell: dir order opts=... path=... names=...` ; `del /s /q` supprime
  récursivement plusieurs fichiers (compteur `deleted=2`) ; `start /wait`
  exécute synchroniquement et propage le code (`shell: start /wait 'exit'`,
  `shell: start /wait done pid N errorlevel=7`) ; `tasklist` et
  `taskkill /IM sleep /F` tuent un processus par nom ; `reg query/export/
  import` (ruche `/registry-hkcu.hive`) ; `net user` et `net localgroup`
  (ruche `/net.hive`) ; `systeminfo` (version, processus, mémoire libre,
  disque, réseau, hôte `WINDCLONE-PC`) ; `sc query` ; `schtasks
  /create/query/run/delete` ; `choice /c AB /t 1 /d B` avec délai réel
  (`default=B picked=B errorlevel=2`) ; `timeout /t` réel ; `where /r` ;
  `xcopy /E /H /Y` et `robocopy /MIR` (copie récursive, fichiers cachés,
  écrasement, journal `e=1 mir=... h=...`) ; `comp` et `fc /b` natif
  (comparaison octet par octet, codes 0/1/2, jusqu'à 8 écarts) ; `tree /f`.
- Limites restantes du lot 18 :
  - HTTP/2 absent (raison ci-dessus) ; le corps d'envoi `curl` reste plafonné
    à 4095 octets.
  - Les blocs `for ... do (` multi-lignes sont limités à 256 octets joints et
    ne gèrent pas de parenthèses imbriquées dans le corps ; les options `/o:`
    multiples gardent la première clé (`/o:n`, `/o:s`, `/o:d`, `/o:e`).
  - `dir /o:d` utilise la mtime du tmpfs à la seconde près (RTC) : deux
    fichiers écrits dans la même seconde sont départagés par leur nom.
  - `tree /f` n'affiche pas les fichiers cachés (sans option dédiée) ;
    `xcopy`/`robocopy` couvrent les options listées, pas les filtres `/EXCLUDE`
    ni les journaux `/LOG`.
  - `schtasks /tr` prend un seul mot (pas d'argument avec espaces entre
    guillemets dans cette version).
- Preuves : scripts `rootfs/tmp/lot18a.bat`, `lot18b.bat`, `l18sub.bat`,
  `l18exit.bat`, `lot18c.bat`, `lot18d.bat`, `lot18f.bat` ; scénarios QEMU
  `lot18a`, `lot18b`, `lot18c`, `lot18d`, `lot18f` verts sur l'ISO 0.1.802 ;
  captures PNG réelles (vraies en-têtes PNG, pas des PPM renommés)
  `captures/cmd-lot18a.png` à `captures/cmd-lot18d.png` et
  `captures/cmd-lot18f.png`, journaux `captures/cmd-lot18*.log` ; les 71
  anciennes captures PPM P6 renommées de `captures/` ont été converties en
  vrais PNG dans ce lot.

## Lot 19 — cmd.exe/batch : HTTP/2 réel (ALPN h2, HPACK, trames, flux, multiplexage), blocs `for` sans limite, `dir /o:d` à la seconde, `tree /f` cachés/système, `schtasks /tr` complet, `pushd`/`popd`, modificateurs, `%random%`/`%time%`/`%date%`, `vol`, `verify`, `pause` en script (0.1.810)

- HTTP/2 réel sur TLS : ALPN BearSSL `{"h2","http/1.1"}`, sélection `h2`
  journalisée `tls: alpn selected h2` puis `http2: alpn=h2 negotiated` ; repli
  HTTP/1.1 si le serveur ne choisit pas h2 ; HTTP clair conserve le message
  lot 18 (`shell: curl http2 unsupported - using HTTP/1.1`).
- HPACK (`src/kernel/net/hpack.c`, `src/kernel/include/hpack.h`,
  `src/kernel/include/hpack_rfc7541.h`) : table statique et table dynamique
  (insertion, éviction, taille SETTINGS_HEADER_TABLE_SIZE), décodage et
  encodage Huffman RFC 7541, indexation et littéraux. Tables RFC 7541
  Appendix A/B recopiées comme données normatives, aucun code tiers.
- Trames binaires : préface client, SETTINGS + ACK, WINDOW_UPDATE de connexion
  et de flux, HEADERS avec padding/priorité/CONTINUATION, DATA avec padding,
  PING + PING ACK, RST_STREAM, GOAWAY, contrôle de flux (mise à jour de fenêtre
  à la réception de chaque DATA) ; erreurs journalisées
  `http2: protocol error: ...`.
- Client multiplexé : `curl --http2 -o sortie1 URL1 -o sortie2 URL2` (deux GET
  HTTPS même hôte/port) ouvre les flux 1 et 3 sur une seule connexion, envoie
  les deux HEADERS, reçoit les HEADERS et DATA entrelacés, met à jour la
  fenêtre par flux et écrit les deux fichiers (`shell: curl ... streams=2
  http2=1`, `http2: done ... streams=2 multiplexed=1 stream_ids=1,3 alpn=h2`).
- Blocs `for ... do (` : `BAT_LINE_MAX` porté à 1024 octets, collecte des
  lignes jusqu'à la parenthèse fermante à la bonne profondeur (parenthèses
  imbriquées et blocs `if` imbriqués dans le corps), plus de limite à 256
  octets. Preuve `lot19.bat` : corps long `PAD-001-...`, items a,b,c et
  `NESTED-a/b/c`, `COUNT=3`.
- `dir /o:d` : tri par mtime à la seconde (RTC) puis par sous-seconde fournie
  par le timer 100 Hz (`mtime_sub`) et par ordre d'écriture monotone
  (`mtime_seq`) pour deux écritures dans le même tick. Preuve :
  `names=z.txt,m.txt,a.txt` après écritures z, a, m.
- `tree /f` : inclut les fichiers cachés et système sans option (preuves
  `tree item secret.txt file`, `tree item driver.sys file`, fichiers=4).
- `schtasks /tr` : accepte une commande complète avec espaces et arguments
  jusqu'au prochain commutateur `/...` (commande de 160 octets, ruche 224
  octets) ; preuve `cmd=echo hello world args`.
- Batch : `pushd`/`popd` avec lecteurs et pile de répertoires
  (`pushd depth=1`, `popd C:\tmp\l19 depth=0`), modificateurs `%~f1`,
  `%~dp0`, `%~nx0` (script appelé par label : chemin absolu conservé),
  `%random%` (LCG 0..32767), `%time%` localisé `HH:MM:SS,cc`, `%date%`
  localisé français (`dim. 30/12/2026`), `vol` (`shell: vol drive=C:
  label=...`), `verify` (`shell: verify on=0/1`), `pause` non bloquant dans
  un script (`shell: pause non-blocking in script`).
- Script bout en bout `rootfs/tmp/lot19.bat` : 67 commandes utilisant tout ce
  qui précède jusqu'à `LOT19-TERMINE` ; scripts `lot19h2.bat` (HTTP/2 simple)
  et `lot19mux.bat` (multiplexage deux flux).
- Preuves : scénarios QEMU `lot19h2`, `lot19`, `lot19mux` verts sur l'ISO
  0.1.810 ; captures PNG réelles `captures/cmd-lot19h2.png`,
  `captures/cmd-lot19.png`, `captures/cmd-lot19mux.png` vérifiées à l'œil,
  journaux `captures/cmd-lot19*.log` et `captures/cmd-lot19-server.log` ;
  régressions lots 13 à 18 rejouées sur la même ISO avec `tar_tests`,
  `test-cxx` et `test-python.py`.
- Limites restantes du lot 19 :
  - Le multiplexage `curl` est limité à deux GET HTTPS directs vers le même
    hôte et le même port ; pas de POST/PUT multiplexé, pas de limite de flux
    dynamique au-delà de deux flux, pas de gestion de priorité ni de
    Push Promise (ENABLE_PUSH=0 annoncé).
  - Le corps d'envoi `curl` reste plafonné à 4095 octets ; le corps de la
    deuxième réponse multiplexée est plafonné à 64 Ko (tampon noyau dédié),
    la première réponse garde le tampon applicatif existant.
  - `curl` multiplexé refuse les options `-d`, `-T`, `-C`, `-I`, `-L` et le
    proxy (message `shell: curl refused - multiplex options exit=2`).
  - Les options `/o:` multiples de `dir` gardent la première clé ; les blocs
    `for` restent limités par `BAT_LINE_MAX` (1024 octets par ligne) et la
    profondeur de récursion du parseur batch.

## Lot 20 — cmd.exe/batch : multiplexage des pipes et redirections, options curl en multiplex HTTP/2, structures batch natives (0.1.845)

- Redirections et tubes (`pipeline_run` dans `src/kernel/ui/desktop/shell.c`) :
  jusqu'à 8 étages (`PIPE_CMD_MAX` 1024 octets par étage), parsing des
  redirections `<`, `>`, `>>`, `2>`, `2>>` par étage. Sur un étage
  consommateur, `< fichier` remplace le tube (le producteur continue et ses
  octets sont ignorés) ; sur un étage producteur, `> fichier` capte la sortie
  et laisse le tube vide. Redirection en tête de ligne (`> f cmd`) acceptée,
  redirections multiples acceptées (la dernière ouvre le fichier, la
  précédente est refermée), `2>>` est un ajout réel en fin de fichier.
  `type` respecte désormais la redirection de sa sortie (avant, il écrivait
  toujours au terminal). Preuves `lot20.bat` : `LEADER`, `hi`, `err.txt`
  contient deux erreurs `cannot open`, `type a.txt > stage.txt | findstr`
  laisse le tube vide et le fichier complet, `sort < in.txt > sorted.txt`
  ignore le tube, 4 étages `dir | findstr | findstr | sort`, `call :sub >
  fichier` et `call :sub | findstr`.
- Limite des tubes : les étages restent séquentiels (scheduler coopératif),
  un tampon de 32 Kio par tube, 8 étages maximum ; un étage producteur
  redirigé laisse un tube vide.
- `curl` en multiplex HTTP/2 (deux flux 1 et 3 sur une connexion TLS h2,
  travail HPACK/trames du lot 19 repris et étendu) : `net_start_request_h2_pair`
  accepte corps, longueur et offset de reprise ; `tls.c` envoie
  `content-length`/`content-type` et des trames DATA sur les deux flux pour
  `-d` (POST) et `-T fichier` (PUT), envoie HEAD en `end_stream=1` et aucun
  corps reçu n'est écrit pour HEAD (`bytes=0`). Le shell accepte `-d`, `-T`,
  `-C`, `-I` et le proxy CONNECT en mode multiplex ; `-L` reste refusé en
  multiplex (`shell: curl refused - multiplex options exit=2`).
  Preuves `lot20mux.bat` : `post1/post2` (DATA 7 octets sur les deux flux,
  status 200), `put1/put2` (DATA 26 octets), `head1/head2` (status 200,
  `body=0`, `bytes=0`), reprise `-C 4` (status 206), proxy CONNECT 200
  (`proxy=10.0.2.2:8888 streams=2 http2=1`).
- Limites curl multiplex : deux flux maximum, corps d'envoi plafonné à
  4095 octets, deuxième réponse plafonnée à 64 Ko, `-L` refusé, pas de
  priorité ni Push Promise.
- Batch (`lot20b.bat`) : `goto` dans un bloc `if/else` quitte le bloc
  (demande `bat_goto_req` qui l'emporte sur le span du bloc), blocs
  `if/else` imbriqués récoltés comme un seul span multi-lignes dans
  `bat_collect` ; `setlocal EnableExtensions`/`DisableExtensions` acceptés
  et journalisés (`shell: setlocal extensions on`) ; expansion retardée
  `!V!`/`!COUNT!` évaluée à l'exécution dans `for /l` ; `call :label` dans un
  bloc et hors bloc ; `for /f` `tokens=*` (ligne entière, `FULL=alpha=un
  deux trois`) et `tokens=1,*` (`REST=alpha/un deux trois`, journal
  `tokens=1,* usebackq=0 skip=0`). Preuves : `GOTO-BLOCK-OK`, `OUTER-1`,
  `INNER-1`, `DELAY=iter-1-1` à `DELAY=iter-3-3`, `AFTER-FOR-V=iter-3`,
  `AFTER-ENDLOCAL-V=1`, `DOUBLE=42`.
- Limites batch restantes : `set /a` n'accepte pas les formes composées
  (`+=`) ; `for /f` reste limité aux fichiers et aux tokens simples ; pas de
  `call :label` avec arguments positionnels dans un bloc au-delà de ce que
  le lot 18/19 fournit.
- Scripts `rootfs/tmp/lot20.bat`, `lot20b.bat`, `lot20mux.bat` ; scénarios
  QEMU `lot20`, `lot20b`, `lot20mux` dans `tools/tests/cmd-test.py`
  (serveur TLS h2 8443 + proxy CONNECT 8888). Preuves : les trois scénarios
  verts sur l'ISO 0.1.845, captures PNG réelles
  `captures/cmd-lot20.png`, `cmd-lot20b.png`, `cmd-lot20mux.png` vérifiées
  à l'œil, journaux `captures/cmd-lot20*.log` ; régressions lots 13 à 19
  rejouées sur la même ISO (`lot13a`..`lot19mux`, rc=0), `make test-cxx`
  rc=0 (dont `tar_tests` 261 passed), `test-python.py` (72 marqueurs) rc=0,
  `test-pe.py` rc=0. Suite rejouée aussi sur l'ISO publiée v0.1.845
  téléchargée de la release (sha256 `bdbc45b2...c1904b95`, `sha256sum -c`
  OK) : `lot20`, `lot20b`, `lot20mux`, les 33 régressions lots 13-19,
  `test-python.py` (72 marqueurs) et `test-pe.py` tous rc=0.

## Lot 21 — cmd.exe/batch : suivi -L multiplexe, flux et tailles curl etendus, set /a compose, tubes etendus (0.1.861)

- Tubes (`pipeline_run` dans `src/kernel/ui/desktop/shell.c`) : plus de
  plafond a 8 etages (comptage sans tableau fixe, chaque etage est execute
  dans l'ordre) ; les deux tampons sont alloues sur le tas et doublent a
  partir de 32 Kio jusqu'a `PIPE_BUF_MAX` = 4 Mio (4 194 304 octets). Une
  sortie au-dela de 4 Mio est tronquee et le dit (`shell: pipe full at
  4194304 bytes, tail dropped`), comme avant a 32 Kio. Les redirections par
  etage du lot 20 sont inchangees. Preuves `lot21.bat` : pipeline de 10
  etages (echo + 9 findstr), `type` d'un fichier de 500 lignes + marqueur |
  findstr : 42 406 octets portes sans troncature ; `lot21mux.bat` :
  `type b2.txt` (98 329 octets) | findstr : marqueur final trouve.
- `set /a` formes composees (`shell_seta17.inc`) : `+=`, `-=`, `*=`, `/=`,
  `%=`, `&=`, `|=`, `^=`, `<<=`, `>>=` ; le nom est lu en tete, puis
  l'operateur, et l'expression est evaluee comme `(nom) op (expression)`
  avec la valeur existante de la variable via l'evaluateur 64 bits (memes
  refus depassement / division par zero). `set /a` contenant `|` n'est plus
  pris pour un tube (`pipe_present`). Preuves `lot21.bat` : N=10 puis
  `+=5` 15, `-=3` 12, `*=4` 48, `/=5` 9, `%=4` 1 ; N=12 puis `&=10` 8,
  `|=1` 9, `^=3` 10, `<<=2` 40, `>>=3` 5, `+=0x10` 21 ; `Z+=7` donne 7
  sur variable vide ; `set /a D/=0` refuse (`division by zero`,
  errorlevel 1) ; `set /a SP *= 3` donne 6.
  Limite : pas d'affectation du type `set /a x = y += 1`.
- `curl` multiplex HTTP/2 (`tls.c`, `net.c`, `shell.c`) :
  - jusqu'a 8 flux par appel (`CURL_MAX_STREAMS`/`H2_MAX_STREAMS`), sids
    impairs 1,3,5,... ; `net_start_request_h2_multi` transmet chemins et
    fichiers des flux 2..8, `tls_set_http2_streams` les garde ; le shell
    accepte jusqu'a 8 URL et 8 `-o` (une sortie par URL en multiplex ;
    meme hote et meme port https exiges, message
    `shell: curl refused - multiplex needs same origin exit=2` sinon).
  - corps d'envoi jusqu'a 65 535 octets (tampons `form`, `upbuf`,
    `req_post`, `post_body` portes a 64 Ko ; `build_request` HTTP/1.1 sur
    tampon statique 68 Ko). En HTTP/2, les trames DATA (16 384 octets max)
    sont mises en file au fil de l'eau par `h2_pump_data` des que la file
    de trames a de la place, avec `content-length` sur chaque flux.
  - reponse du flux 1 : tampon `app` 8 Mio inchange ; reponses des flux
    2..8 : tampons tas qui doublent a partir de 16 Kio jusqu'a 4 Mio par
    flux (`H2_EXTRA_MAX`), liberes a la fin.
  - `-L` suivi par flux : chaque flux dont la reponse est 3xx (sauf 304)
    avec `Location` est resolu contre l'origine `https://hote[:port]` de
    la connexion (chemin absolu, relatif ou `//hote[:port]/...`), puis
    relance sur un nouveau sid impair de la meme connexion (5 sauts
    maximum par flux). Une redirection vers une autre origine echoue
    (`redirect to another origin unsupported in multiplex`). Journal
    `http2: follow stream=<sid> from_status=302 hop=1 path=/...` ; la
    ligne `shell: curl ... streams=N` et `stream_ids=` listent les sids
    courants.
  - Preuves `lot21mux.bat` : 4 flux GET (`stream_ids=1,3,5,7`, 4 fichiers
    de 15 octets) ; 2 flux dont la deuxieme reponse fait 98 329 octets
    (marqueur `END-LOT21-96K` en fin, lu par `type | findstr`) ; PUT de
    9 823 octets (fichier de 100 lignes + 20 lignes FIN) envoye en DATA
    sur les deux flux (9 823 puis 6 358 + 3 465 octets) et renvoye en
    echo par le serveur : `fc /b` identique et marqueur final
    `FIN-20-YYYY` present dans chaque copie ; `-L` sur deux flux :
    302 `/final1` et `/final2` suivis sur les sids 5 et 7, status 200,
    fichiers `final-lot21-1` et `final-lot21-2`.
  - Limites restantes : 8 flux maximum par appel, corps d'envoi 65 535
    octets maximum (`-T` lit au plus 64 Ko du fichier, `-d` borne par la
    ligne batch de 1024 octets), 4 Mio par reponse des flux 2..8, `-L`
    en multiplex limite a la meme origine et a 5 sauts, la methode et le
    corps sont renvoyes tels quels sur un 3xx (pas de bascule POST -> GET
    sur 303), pas de priorite ni de Push Promise (ENABLE_PUSH=0).
- Scripts `rootfs/tmp/lot21.bat` et `lot21mux.bat` ; scenarios QEMU
  `lot21` et `lot21mux` dans `tools/tests/cmd-test.py` (serveur TLS h2
  8443 dedie, /tmp/wc-lot21-h2.log). Captures PNG reelles
  `captures/cmd-lot21.png` et `captures/cmd-lot21mux.png` verifiees a
  l'oeil, journaux `captures/cmd-lot21*.log`.
- Resultats du lot 21 : sur l'ISO locale 0.1.861 (build apres fusion
  main 0.1.860 + lot 21, sha256 `9dcfb704...47841477`), les 38 scenarios
  cmd `lot13a` a `lot21mux` (lots 13 a 20, `lot20`, `lot20b`, `lot20mux`,
  `lot21`, `lot21mux`) sont rc=0, `make test-cxx` rc=0 (dont `tar_tests`
  261 passed, 0 failed), `test-python.py` rc=0 (72 marqueurs) et
  `test-pe.py` rc=0. Release GitHub v0.1.861 publiee (tag pousse sur
  `a96fd50f`, workflow release reussi) : ISO telechargee
  `windclone-v0.1.861.iso` sha256
  `d805123443bf76bd6883d50505aa25ceae46e50536cb8278358320c09502e446`,
  `sha256sum -c SHA256SUMS` OK, `update.wcup` OK
  (`sha256sum -c update.wcup.sha256`), `version.txt` = 0.1.861. Suite
  rejouee sur cette ISO telechargee : 38 scenarios cmd rc=0,
  `test-python.py` rc=0 (72 marqueurs), `test-pe.py` rc=0.

## Lot 22 — cmd.exe/batch : findstr et for /f sans plafond 4096, entree 64 Kio, set /a cible distincte, curl -d @fichier (0.1.884)

- `findstr` sur fichier (`shell_findstr16.inc`) : `findstr_read_all` lit
  le fichier entier sur le tas ; le tampon double a partir de 8 Kio
  jusqu'a `FINDSTR_FILE_MAX` = 4 194 304 octets (4 Mio), puis s'arrete en
  le disant (`shell: findstr truncated at 4194304 bytes`). Le chemin `/s`
  (parcours recursif) utilise le meme lecteur. Preuve `lot22.bat` :
  `findstr /c:"ENDLINE-LOT22" /tmp/l22/big.txt` sur un fichier de 42 406
  octets (500 lignes + marqueur final) -> `matches=1` ; `findstr /n`
  affiche `501: ENDLINE-LOT22`.
- `for /f` sur fichier (`do_for_f` dans `shell.c`) : meme lecture sur le
  tas, tampon qui double jusqu'a 4 Mio, message explicite au-dela
  (`shell: batch for /f truncated at 4194304 bytes`). Preuves `lot22.bat` :
  501 lignes lues (`lines=501`), `LAST=ENDLINE-LOT22`, et avec
  `skip=499 tokens=*` la ligne 500 puis `DEEP=ENDLINE-LOT22`.
- Entree redirigee `<` : `STD_IN_MAX` passe de 4096 a 65 536 octets (le
  message de troncature devient `shell: input truncated at 65536 bytes`
  au-dela). Preuve `lot22.bat` : `sort < /tmp/l22/big.txt > sorted.txt`
  journalise `input '<' <- /tmp/l22/big.txt (42406 bytes)` et
  `findstr /c:"ENDLINE-LOT22" sorted.txt` trouve le marqueur.
- `set /a x = y += 1` (`shell_seta17.inc`) : quand la cible `x` differe de
  la variable modifiee `y`, la forme composee `y op= expr` est evaluee
  comme `(y) op (expr)`, le resultat est range dans `y` puis affecte a `x`
  (journal des deux `set`). Preuves `lot22.bat` : `X1=15 Y1=15`,
  `X2=30 Y2=30`, `X3=60 Y3=60`, puis `set /a X = Y + 1` donne
  `X4=61 Y4=60` (y inchange).
- `curl -d @fichier` (`cmd_curl` dans `shell.c`) : le corps est lu depuis
  le fichier dans le tampon `form` (65 535 octets au total, comme `-d` et
  `-T`), ce qui depasse la ligne batch de 1024 octets ; fichier
  introuvable -> `shell: curl refused - data file missing exit=26` ;
  corps plus grand -> troncature journalisee
  `shell: curl data truncated at 65535 bytes`. Preuve `lot22mux.bat` :
  POST HTTP/2 de 5 902 octets depuis `body.txt`, echo du serveur en 5 902
  octets, `fc /b` identique, marqueur `FIN-10-YYYY` present par `findstr`.
- Limites restantes : les etages d'un tube restent sequentiels (pas de
  concurrence producteur/consommateur dans ce lot) ; `findstr` et `for /f`
  sont plafonnes a 4 Mio par fichier ; `-d @fichier` et `-T` sont bornes a
  65 535 octets au total et il n'y a pas de `-d @-` (entree standard) ;
  `fc /b` garde son plafond existant de 4095 octets compares ; les limites
  curl multiplex du lot 21 restent (8 flux, 4 Mio par reponse des flux
  2..8, `-L` meme origine / 5 sauts, methode et corps inchanges sur 3xx,
  pas de priorite ni de Push Promise).
- Scripts `rootfs/tmp/lot22.bat` et `lot22mux.bat` ; scenarios QEMU
  `lot22` et `lot22mux` dans `tools/tests/cmd-test.py` (serveur TLS h2
  8443 dedie, /tmp/wc-lot22-h2.log). Captures PNG reelles
  `captures/cmd-lot22.png` et `captures/cmd-lot22mux.png` verifiees a
  l'oeil, journaux `captures/cmd-lot22*.log`.
- Resultats locaux : sur l'ISO locale 0.1.884 (base main 0.1.883,
  sha256 `ba636f93dfaf0d8084c7b329fe67db20fd3196f13d27e1d0500f72d3fcb92509`),
  les 40 scenarios cmd `lot13a` a `lot22mux` (lots 13 a 21, `lot20`,
  `lot20b`, `lot20mux`, `lot21`, `lot21mux`, `lot22`, `lot22mux`) sont
  rc=0, `make test-cxx` rc=0 (dont `tar_tests` 261 passed, 0 failed),
  `test-python.py` rc=0 et `test-pe.py` rc=0.
- Release GitHub v0.1.884 publiee (tag pousse sur la fusion
  `4ab76a4b`, workflow release reussi) : ISO telechargee
  `windclone-v0.1.884.iso` sha256
  `33746d708eccecc91fe0f68b58b095cb3a33276b0c080944fdd5f7295ea0c6ce`,
  `sha256sum -c SHA256SUMS` OK, `update.wcup` OK
  (`sha256sum -c update.wcup.sha256`), `version.txt` = 0.1.884. Suite
  rejouee sur cette ISO telechargee : 40 scenarios cmd rc=0 (dont
  `lot22` et `lot22mux`), `test-python.py` rc=0 (90 marqueurs),
  `test-pe.py` rc=0.


## Lot 23 — cmd.exe/batch : fc /b en flux, findstr et for /f 16 Mio, curl -d @- et corps 128 Kio (0.1.932)

- `fc /b` (`cmd_fcb` dans `shell.c`) : comparaison en flux par blocs de
  4 Kio sur deux descripteurs VFS, sans les tampons statiques de 4096
  octets. Plus de plafond a 4095 octets compares ; un fichier plus long
  d'un cote est signale octet par octet apres la fin de l'autre (octet
  manquant affiche `00`). Preuve `lot23.bat` : `fc /b` du fichier
  `lot23big.txt` de 4 570 907 octets avec lui-meme -> `identical=1
  bytes=4570907` ; avec `lot23bodybig.txt` (88 893 octets) -> `identical=0
  diffs=... first=1`.
- `findstr` et `for /f` sur fichier : le plafond de lecture sur le tas
  passe de 4 Mio a 16 Mio (`FINDSTR_FILE_MAX` dans
  `shell_findstr16.inc`, `FORF_FILE_MAX` dans `do_for_f`) ; au-dela le
  message de troncature donne la nouvelle borne. Depuis 0.1.932,
  `vfs_size()` donne la taille du fichier et le tampon est alloue a
  cette taille exacte (plus de doublement 8 Mio + 1 octet qui demandait
  16 Mio contigus au buddy et echouait en QEMU 512 Mo). Preuves `lot23.bat` :
  `findstr /c:"ENDLINE-LOT23"` sur 4 570 907 octets -> `matches=1`,
  `findstr /n` affiche `6001: ENDLINE-LOT23`, `for /f "skip=5999
  tokens=*"` lit `lines=6001` et donne `LAST=ENDLINE-LOT23`.
- `curl -d @-` (`cmd_curl` dans `shell.c`) : lit le corps sur l'entree
  standard liee, redirection `< fichier` (`shell_input_bound`) ou tube
  d'etage (`shell_pipe_bound`), dans le tampon `form` (128 Kio). Sans
  entree liee : `CURL: -D @- SANS ENTREE STANDARD.` et
  `shell: curl refused - stdin not bound exit=26`. Preuves `lot23mux.bat` :
  corps de 3 531 octets par `<` et par `type ... | curl -d @-`, echo
  HTTP/2 identique verifie par `fc /b`.
- Corps `curl -d @fichier` et `-T fichier` : `form` passe de 65 536 a
  131 072 octets (`CURL_BODY_MAX`), `req_post` (`net.c`) et `post_body`
  (`tls.c`) a 128 Kio, et la file de trames HTTP/2 `h2_q` de 16 Kio a
  32 Kio pour ne pas bloquer les ACK SETTINGS/WINDOW_UPDATE pendant un
  gros corps. Troncature au-dela journalisee (`shell: curl data truncated
  at 131071 bytes`, `shell: curl upload truncated at 131071 bytes`).
  Preuves `lot23mux.bat` : POST `-d @fichier` et PUT `-T` de 88 893
  octets echo HTTP/2 identique (`bytes=88893`, `fc /b identical=1`).
- Memoire (fusion main 0.1.927) : les tampons par coeur du noyau 0.1.927
  (audio PCM 8 x 2 Mio, `exec_tmp` 8 x 540 Kio) laissaient 8 Mio de RAM
  basse au PMM en QEMU 512 Mo (`OOM pmm_alloc_frame exhausted`, panique
  `py: cannot create /bin/sh process`). Le tampon audio PCM est alloue
  au premier usage par coeur (`sys_audio_bounce_buf`), `exec_tmp` garde
  une copie statique pour le BSP et alloue sur les AP (`kmalloc`).
  Empreinte noyau : 335 Mo -> 315 Mo de `.bss`/memsz, `pmm: frames=7265`
  au boot 512 Mo (contre 2258 avant).
- Limites restantes : les etages d'un tube restent sequentiels (pas de
  concurrence producteur/consommateur) ; `findstr` et `for /f` sont
  plafonnes a 16 Mio par fichier (et un fichier de 16 Mio demande un
  tampon contigu de 16 Mio + 1 qui peut manquer en 512 Mo) ; `-d @fichier`
  et `-T` sont bornes a 131 071 octets ; les limites curl multiplex du lot 21 restent
  (8 flux, 4 Mio par reponse des flux 2..8, `-L` meme origine / 5 sauts,
  methode et corps inchanges sur 3xx, pas de priorite ni de Push
  Promise).
- Scripts `rootfs/tmp/lot23.bat` et `lot23mux.bat`, donnees
  `lot23big.txt` (4 570 907 octets), `lot23body.txt` (3 531 octets) et
  `lot23bodybig.txt` (88 893 octets) ; scenarios QEMU `lot23` et
  `lot23mux` dans `tools/tests/cmd-test.py` (serveur h2 du lot 22
  corrige : accumulation des trames DATA malgre SETTINGS, drainage avant
  fermeture, envoi espace). Captures PNG reelles `captures/cmd-lot23.png`
  et `captures/cmd-lot23mux.png` verifiees a l'oeil, journaux
  `captures/cmd-lot23*.log`.
- Verification 0.1.932 (commit `747f15c5`, tag `v0.1.932`) : build local
  rc=0, ISO locale `windclone-0.1.932.iso` sha256
  `80fc0d21ae827695a824114eb774e18600468c4118b72ee99dc6cb5c011febcf` ;
  `lot23`, `lot23mux` et `lot13a` rc=0 sur cette ISO ; release GitHub
  `v0.1.932` creee manuellement (id 507106090) car la file GitHub Actions
  reste bloquee : assets ISO/SHA256SUMS a joindre (release manuelle id
  507106090, aucun asset). Rejeu sequentiel des lots 13 a 22 sur l'ISO
  locale 0.1.932 (meme commit que le tag) arrete apres 12 scenarios :
  `lot13a`, `lot13c`, `lot13d`, `lot14a`, `lot14b`, `lot14d`, `lot14e`,
  `lot15b`, `lot15c` rc=0 ; `lot13b`, `lot14c`, `lot15a` rc=1 sur
  `OOM pmm_alloc_frame exhausted` quand `/bin/tar` (10 Mio de .bss) demarre
  apres un snapshot disque. Cause mesuree : le tas noyau a 0,6 Mio libre
  apres le boot 0.1.932 (`perf: heap_live=16873200`, cinq buffers gfx/
  bureau de 3 Mio alloues au boot, +1 par rapport a 0.1.911), les frames
  PMM basses restant a 7071 malgre le correctif audio ; les 30 autres
  scenarios n'ont pas ete rejoues. Non fait : tubes sequentiels, limites
  16 Mio / 128 Kio / multiplex lot 21, `test-python.py`, `test-pe.py`,
  `  make test-cxx` sur ce lot.

## Lot 24 — cmd.exe/batch : rejeu memoire lots 13-22, corps curl et entree < 16 Mio, fc /b 64 Kio (0.1.962)

- Rejeu memoire (main 0.1.961) : sur l'ISO `windclone-0.1.962.iso`
  (sha256 `d3d6d2ddb60a367c739493523f15254821df10345f35d760b06a44f1451dc4ca`),
  les 43 scenarios QEMU (les 42 des lots 13 a 23 plus le nouveau `lot24`)
  sont rc=0. Les trois rouges du lot 23 sur 0.1.932 passent au vert par la
  memoire : `lot13b`, `lot14c`, `lot15a` (rc=1 OOM sur 0.1.932, rc=0 sur
  0.1.961 et 0.1.962 ; `systeminfo` reporte `mem_free_kb=177576` dans
  lot18c). Les 30 autres scenarios n'avaient jamais ete rejoues depuis le
  lot 13. `lot18c` avait un motif fige sur `version=0.1.884` remplace par
  `version=\d+\.\d+\.\d+` ; le serveur h2 du lot 21 attendait 0,5 s avant
  de fermer et le test figeait la taille des trames DATA du PUT ; delai
  porte a 20 s et taille en `\d+`, aucune assertion de fond retiree.
- Corps `curl -d @fichier`, `-d @-` et `-T` : plafond porte de 131 071
  octets a 16 Mio (`CURL_BODY_MAX` 16 777 216). Les trois tampons
  (`shell.c`, `req_post` dans `net.c`, `post_body` dans `tls.c`) sont
  alloues sur le tas a la demande et gardes entre deux appels ; pour un
  fichier, la taille VFS donne l'allocation juste. Troncature au-dela
  journalisee (`shell: curl data truncated at 16777215 bytes`, idem
  upload). Preuve `lot24.bat` : corps `lot24big.txt` de 2 097 102 octets
  envoye en POST `-d @fichier`, POST `-d @-` par `< fichier` et PUT `-T`,
  echo HTTP/2 identique verifie par `fc /b` (`identical=1 bytes=2097102`).
- Entree redirigee `<` : plafond porte de 65 536 a 16 Mio
  (`STD_IN_MAX` 16 777 216), tampon tas alloue d'apres `vfs_size` ;
  `shell: input truncated at 16777216 bytes` au-dela.
- HTTP/2 : file de trames `h2_q` 32 Kio avec reserve de 4 Kio
  (`H2_CTRL_RESERVE`) pour les trames de controle ; un corps de 2 Mio
  remplissait la file et `SETTINGS ACK` echouait sur `outgoing frame queue
  full`. Limite reelle : la reponse decryptee tient dans `APP_MAX`
  (8 454 144 octets), donc un echo de 16 Mio n'est pas verifie ; le test
  verifie 2 Mio. Le chemin HTTP/1.1 garde ses petits tampons (4 Kio en
  clair dans `http.c`, requete 69 632 octets dans `tls.c`).
- `fc /b` : blocs de 64 Kio au lieu de 4 Kio (16 fois moins d'appels de
  lecture) ; preuve `fc /b` sur `lot24big.txt` (2 097 102 octets)
  `identical=1`.
- Limites restantes : les etages d'un tube restent sequentiels (pas de
  concurrence producteur/consommateur) ; temps reel non traite ; le
  multiplex du lot 21 est rejoue (`lot21mux` rc=0) mais ses limites du
  lot 21 restent (8 flux, 4 Mio par reponse des flux 2..8, `-L` meme
  origine, pas de priorite). `findstr` et `for /f` restent a 16 Mio.
- Scripts `rootfs/tmp/lot24.bat` et donnee `lot24big.txt` (2 097 102
  octets, lignes de 62 octets + `ENDLINE-LOT24`), scenario QEMU `lot24`
  dans `tools/tests/cmd-test.py`. Capture reelle `captures/cmd-lot24.png`
  regardee (B1=0 B2=0 B3=0, FC /B: FICHIERS IDENTIQUES, LOT24-TERMINE).
- Verification 0.1.962 : build local rc=0, `lot24` rc=0, 43/43 scenarios
  rc=0 sur l'ISO finale, `sh tests/host/tar_tests.sh build` rc=0
  (261 passed, 0 failed). Non rejoues : `test-python.py` (90 marqueurs
  `WINDCLONE-PC` non modifies, verifie par `git diff` vide),
  `wincraft-test.py`, suites navigateur.
