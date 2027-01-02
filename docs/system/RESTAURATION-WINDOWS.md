# Points de restauration et desinstallation d'une mise a jour (0.1.959)

Complete Windows Update (0.1.958) avec deux actions accessibles depuis l'ecran
Mise a jour Windows (`winupdateui`, `src/kernel/ui/desktop/winrestore.c`) :

- `P` cree un point de restauration `restore/1` : copie reelle des fichiers
  systeme du magasin (`etc/`, `Windows/`, `settings.ini`, `startup.ini`) sous
  `restore/1/<nom>` avec le manifeste `restore/1/manifest` (noms et version).
- `T` restaure le point : reecrit les fichiers sauvegardes, supprime les
  fichiers systeme apparus depuis le point, remet la version du manifeste et
  journalise l'operation dans `/var/log/update.log`.
- Chaque application de paquet cree d'abord une sauvegarde `restore/pre`
  (`wr_before_apply()`) ; `U` desinstalle la mise a jour en restaurant `pre`
  (fichiers et version d'avant ; `/etc/version` retire si la version venait du
  noyau), puis remet le paquet en etat `disponible`.
- Traces serie : `winrestore: point created ...`, `winrestore: restored ...`,
  `winrestore: uninstalled ...`, `winrestore: boot backup=pre present ...`.

## Scenario QEMU

Commande exacte :

    python3 tools/qemu/winrestore.py windclone.iso

Le scenario telecharge un paquet 0.1.960 par curl, cree un point `P`, modifie
`/settings.ini` et `/etc/logrotate.conf` et ajoute `/etc/ajoute.txt`, restaure
le point `T` (contenus d'origine retrouves, fichier ajoute supprime), installe
le paquet (`Entree`), desinstalle la mise a jour (`U`), verifie que les fichiers
et `/etc/version` sont remis, puis redemarre : la version runtime est de nouveau
0.1.959.

Sortie complete :

    $ python3 tools/qemu/winrestore.py windclone.iso
    mkupdate: version=0.1.960 package=10349 bytes payload=10240 bytes sha256=a8de252486fa65a761ba4bc4857dcc176aca26d88de5bc78f5b847c3948b1786 package_sha256=a60edf181d463caeb78a3ee6f3e81b90b1740621484c1874cff0bf7dc21f9f96
        ok: paquet 0.1.960 telecharge par curl -> /upd/update.wcup
    [mkiso-variant] wrote /tmp/wc-winrestore-ui.iso (entry: WindClone)
        capture: captures/winrestore-point.png (point de restauration cree (touche P))
        ok: /settings.ini et /etc/logrotate.conf modifies, /etc/ajoute.txt ajoute apres le point
        capture: captures/winrestore-restaure.png (point de restauration restaure (touche T))
        ok: restauration reelle -> /settings.ini et /etc/logrotate.conf d'origine, /etc/ajoute.txt supprime
        capture: captures/winrestore-installe.png (mise a jour 0.1.960 installee, sauvegarde pre)
        capture: captures/winrestore-desinstalle.png (mise a jour desinstallee, version 0.1.959)
        ok: desinstallation -> version 0.1.959 (etc/version retire), /Windows/windclone-update.txt retire
        capture: captures/winrestore-apres-redemarrage.png (bureau apres redemarrage, version 0.1.959)
        ok: apres redemarrage -> version runtime 0.1.959
    WINDOWS RESTORE OK
