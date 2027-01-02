# Reseau reel

La pile reseau du noyau (`src/kernel/net/`) fournit DHCP, DNS, TCP, HTTP et
TLS. Le lot 0.1.944 ajoute ce qui manquait pour un usage reel depuis le
systeme : une ligne de commande sans plafond de 61 caracteres, un
telechargement HTTP avec verification d'empreinte SHA-256, l'ecriture de gros
fichiers sur FAT et un pompage reseau dense pendant les transferts.

## Ligne de commande

- `SHELL_LINE_MAX` vaut 512 octets dans `src/kernel/ui/desktop/shell.c` :
  l'historique, le brouillon et le tampon de saisie acceptent les commandes
  longues (URL HTTPS, `wget --sha256` avec 64 caracteres hexadecimaux).
- La grille reste a 62 colonnes. Le shell retourne les lignes longues avec
  `shell: line wrapped` au lieu de couper la commande.
- L'invite affiche la fin de la ligne quand elle depasse la largeur disponible
  (defilement horizontal), avec le curseur bloc qui suit la saisie.

## Telechargement et empreinte SHA-256

- `src/user/wget.c` integre SHA-256 (FIPS 180-4) : options `--sha256 HEX` et
  `--sha256=HEX`. Le hachage se fait au fil de l'ecriture.
- Sortie : `wget: sha256 OK <hex> bytes N` si l'empreinte correspond,
  `wget: sha256 mismatch expected=... got=...` avec code de sortie 9 sinon.
- Les lignes `wget: progress N bytes` sont emises tous les 8 Mio pour suivre
  un gros transfert.
- Le tampon de reception passe a 32 Kio et `SYS_RECV` copie directement vers
  le tampon utilisateur ; `SYS_WRITE` accepte 32 Kio par appel.
- Le budget CPU par processus reste de 6000 ticks par defaut. `SYS_CPU_LIMIT`
  (0 = lecture, -1 = defaut, N = nouveau plafond) permet a un programme de le
  relever ; `wget` demande 60000 ticks pour un gros telechargement, ce qui
  evite que le noyau le tue au bout de 60 s de CPU.

## Gros fichiers FAT

- `src/kernel/fs/fat.c` expose un flux de fichier sans limite de taille :
  `fat_stream_open`, `fat_stream_read`, `fat_stream_write`, `fat_stream_sync`
  et `fat_stream_close`. La chaine de clusters grandit a l'ecriture et la
  taille de l'entree FAT est ecrite a la fermeture.
- `src/kernel/fs/vfs.c` route les ecritures FAT et les lectures de plus de
  64 Kio par ce flux ; le petit tampon par descripteur reste pour les lectures
  courantes.
- Les ecritures du flux utilisent `ata_dev_write_bulk()` : pas de `FLUSH CACHE`
  a chaque secteur, la synchronisation se fait a la fermeture
  (`fat_sync`).
- Le disque de la preuve utilise des clusters FAT32 de 8 Kio.

## Pompage reseau

- Dans `src/kernel/init/kernel.c`, des qu'une tache attend le reseau, la
  boucle d'inactivite pompe les trames sans attendre le tick de 10 ms. Avec
  la carte e1000 emulee de QEMU, un segment par tick plafonnait le debit a
  environ 128 Kio/s ; le pompage dense et la carte RTL8139 du scenario
  permettent de telecharger l'ISO en quelques secondes.

## Preuve QEMU

Commande exacte :

```sh
PATH=/tmp/bin:$PATH python3 tools/qemu/netreal.py windclone.iso
```

Le scenario demarre l'ISO avec une carte RTL8139 sur le reseau utilisateur de
QEMU (SLIRP) et un disque FAT32 monte en D:. Un serveur HTTP local expose
l'ISO sur `10.0.2.2:18080`. Dans le systeme :

1. `ipconfig` relit le bail DHCP (10.0.2.15, masque 255.255.255.0, passerelle
   10.0.2.2, DNS 10.0.2.3).
2. `dns example.com` resout un nom par une vraie requete DNS.
3. `curl -s -o /tmp/readme.md <URL HTTPS>` telecharge le README.md epingle et
   `sha256sum /tmp/readme.md` verifie l'empreinte.
4. `wget --sha256 <empreinte> -O D:/windclone.iso <URL>` telecharge l'ISO
   complet, verifie l'empreinte au fil de l'ecriture et l'ecrit sur FAT32.
5. `sha256sum D:/windclone.iso` confirme l'empreinte du fichier ecrit.
6. Cote hote, l'image FAT32 est relue par `mtype` et comparee a l'ISO, et
   `fsck.vfat -n` verifie le volume.

Sortie du scenario :

```
    ok: dhcp (lease 10.0.2.15, mask 255.255.255.0, gw 10.0.2.2, dns 10.0.2.3)
    ok: dns example.com -> 104.20.23.154
    ok: https telechargement README.md (11830 octets) + sha256 verifie
    ok: wget ISO 184659968 octets vers D:/windclone.iso + sha256 OK
    ok: sha256sum D:/windclone.iso = 3e9eaeb88b9b1ae6e416d1acabd16afebb0acdeabed283ab19c229964b848c02
    ok: image FAT32 relue par mtools, sha256 identique
NETREAL-TEST OK
```

## Limites

- `curl` passe par une zone temporaire en tmpfs (4 Mio par fichier) : les
  gros fichiers passent par `wget`, qui ecrit directement sur un disque.
- Le flux FAT ecrit et lit cluster par cluster ; la lecture d'un ISO de
  184 Mo par `sha256sum` prend environ une minute sous TCG.
- HTTPS verifie les certificats avec l'horloge du systeme ; le scenario utilise
  l'horloge reelle de la machine hote (`real_rtc`).
