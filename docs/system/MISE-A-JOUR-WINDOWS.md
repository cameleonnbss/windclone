# Mise a jour Windows reelle (0.1.958)

Windows Update dans WindClone telecharge un vrai paquet `WCUPD1` ( `.wcup` ),
l'affiche dans un ecran plein ecran, l'applique avec ecriture reelle dans
`/Windows/`, met a jour `/etc/version` (relu au demarrage par `update_boot()`)
et journalise l'operation dans `/var/log/update.log`.

## Ecran Mise a jour Windows

L'ecran s'ouvre au demarrage avec l'option noyau `winupdateui` (hook dans
`startup_run_pending()`, code dans `src/kernel/ui/desktop/winupdate*.c`) :

- liste les paquets `*.wcup` trouves dans `/upd/`, `/updates/` ou
  `/Windows/Update/` avec leur version, leur taille en Ko et leur etat :
  `disponible`, `en cours`, `installe` ou `echec` (SHA-256 ou en-tete invalide) ;
- `Entree` applique le paquet selectionne (`Tab`/`S`/`Z` pour changer) :
  verification `update_verify_package()`, extraction du tar ustar dans
  `/Windows/` (les chemins `windows/...` vont dans `/Windows/...`, les autres
  aussi), ecriture de `/etc/version`, appel `wc_version_set()` (trace serie
  `version: runtime <nouvelle version>`), `disk_save()` ;
- le journal `/var/log/update.log` est affiche en bas de l'ecran ; `J` ouvre le
  journal complet a l'ecran et le recopie sur le port serie (`winupdate:
  journal ...`) ;
- `R` redemarre, `Echap` continue vers le bureau.

Au demarrage suivant, `update_boot()` lit `/etc/version` et la version runtime
devient la nouvelle ; `winupdate_boot_check()` (appele depuis
`startup_run_pending()`) trace la presence de `/Windows/windclone-update.txt`
(`winupdate: boot windows_file=...`).

Un paquet se telecharge dans le terminal avec curl, par exemple :

    curl -s http://10.0.2.2:18091/update.wcup -o /upd/update.wcup

Le chemin reste court (`/upd/...`) car le stockage HTTP du shell limite le nom
du fichier telecharge.

## Scenario QEMU

Commande exacte :

    python3 tools/qemu/installupd.py windclone.iso

Le scenario construit l'ISO (`make iso`), genere un paquet 0.1.959 valide et un
paquet corrompu avec `tools/build/mkupdate.py`, les sert en HTTP, les telecharge
par curl dans le terminal, redemarre avec `winupdateui`, verifie l'ecran (etats
`disponible` et `echec`), applique le paquet par `Entree`, consulte le journal
(`J`), redemarre et verifie que la version runtime et le fichier
`/Windows/windclone-update.txt` survivent au redemarrage.

Sortie complete :

    $ python3 tools/qemu/installupd.py windclone.iso
    mkupdate: version=0.1.959 package=10349 bytes payload=10240 bytes sha256=1ee254852135a1aaf8c20d798db2f2120472e0ef83b9a97ba052de9dacfa7da6 package_sha256=35ed53f0de2457f606658cb4cf54b79ffd234de9fdd2b90c2277f8228bb5d0b5
    mkupdate: version=0.1.959 package=10349 bytes payload=10240 bytes sha256=1ee254852135a1aaf8c20d798db2f2120472e0ef83b9a97ba052de9dacfa7da6 package_sha256=049b083f05ff319dc73efdf9a8010d7aadf7afeaeed4d90e71010beae4a34228 (corrupted header hash)
        ok: telechargement HTTP reel -> /upd/update.wcup et /upd/bad.wcup
    [mkiso-variant] wrote /tmp/wc-installupd-winui.iso (entry: WindClone)
        capture: captures/winupdate-paquets.png (ecran Mise a jour : 2 paquets, taille et etat (disponible, echec))
        capture: captures/winupdate-installe.png (paquet applique, etat installe, journal en bas)
        capture: captures/winupdate-journal.png (journal des mises a jour consultable a l'ecran (touche J))
        ok: ecran -> paquets listes (taille, etat), journal, application dans /Windows/
        ok: /Windows/windclone-update.txt ecrit, /etc/version=0.1.959, journal /var/log/update.log (281 octets)
        capture: captures/winupdate-apres-redemarrage.png (bureau apres redemarrage, version 0.1.959)
        ok: apres redemarrage -> version runtime 0.1.959, /Windows/windclone-update.txt present, journal persiste
    WINDOWS UPDATE OK
