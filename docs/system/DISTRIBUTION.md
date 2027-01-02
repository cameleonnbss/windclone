# Distribution de WindClone

Ce que voit un utilisateur qui installe et met a jour son systeme.

## Fichiers produits par `make iso`

A cote de l'ISO `windclone-<version>.iso` (lien `windclone.iso`), la construction
ecrit trois fichiers a noms stables, generes par `tools/build/mkdist.py` :

- `windclone-version.txt` : la version publiee (`WC_VERSION`, par exemple `0.1.960`).
- `windclone.iso.sha256` : la somme SHA-256 de `windclone.iso`, au format
  `sha256sum` (`<sha256>  windclone.iso`).
- `windclone-dist.txt` : la version, le nom de l'ISO, sa taille en octets et sa
  somme SHA-256 (`version=`, `iso=`, `bytes=`, `sha256=`).

Verification :

```sh
make iso
sha256sum -c windclone.iso.sha256
cat windclone-version.txt windclone-dist.txt
```

`make dist` regenere seulement ces fichiers. Les captures PNG des scenarios
restent locales et ne sont pas publiees.

## Fichiers d'une mise a jour

`tools/build/mkupdate.py --version <nouvelle version> --outdir <dossier>` livre :

- `version.txt` : la nouvelle version ;
- `update.wcup` : le paquet `WCUPD1` avec le payload et son SHA-256 ;
- `update.wcup.sha256` : la somme SHA-256 du paquet.

Le payload contient notamment `Windows/notes-<version>.txt`. Ces notes de
version sont affichees dans l'ecran Mise a jour juste apres l'application du
paquet (touche `N`), puis relues au demarrage depuis `/Windows/notes-<version>.txt`.

## Ecrans de distribution

- **Page Systeme** (Parametres > Systeme, ou option noyau `winsysui`) : nom de la
  machine lu dans `settings.ini`, version du noyau lue dans `/etc/version`, date
  de la derniere mise a jour lue dans `/var/log/update.log`, espace disque reel,
  memoire reelle, et bouton **Verifier les mises a jour** qui ouvre l'ecran
  Mise a jour Windows reel (touche `V` ou clic, touche `Echap`/`E` pour revenir).
- **Etat de la distribution** (option noyau `windistui`) : version installee,
  points de restauration presents sous `restore/` avec leur date (manifeste) et
  leur taille reelle en octets, et liste des paquets appliques lus dans
  `/var/log/update.log`.

Trace serie : `winsys: page systeme ...`, `windist: point id=... date=... taille=...`,
`windist: package name=... version=...`.

## Scenarios de preuve

```sh
python3 tools/qemu/distrib.py windclone.iso
```

Le scenario telecharge un paquet, cree un point de restauration, applique la
mise a jour, verifie les notes de version apres application et apres
redemarrage, ouvre la page Systeme (bouton Verifier les mises a jour) puis
l'ecran Etat de la distribution, et termine par `WINDCLONE DISTRIB OK`.
