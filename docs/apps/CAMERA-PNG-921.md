# Appareil photo — enregistrement PNG réel (0.1.921, issue #412)

## État avant

L'application Appareil photo existe déjà sur `main` : aperçu du flux virtuel,
sélecteur Photo/Vidéo, changement de périphérique, déclencheur, galerie des
prises (`src/kernel/ui/apps/camera.c`). Chaque photo était écrite en BMP
24 bits dans `/Images/CameraN.bmp` (`camera: wrote /Images/Camera1.bmp
bytes=57654`). Le manque précis : l'enregistrement en **PNG réel**.

## Ce qui a changé

- `camera_save_bmp()` est remplacée par `camera_save_png()` : la prise
  virtuelle 160x120 est encodée en PNG RGB 8 bits (IHDR, IDAT avec un bloc
  deflate stocké et Adler32, IEND, CRC32 par chunk) dans
  `/Images/CameraN.png`, 57 786 octets.
- Après écriture et `disk_save()`, le fichier est relu depuis le disque et
  vérifié : signature PNG, chunk IHDR, chunk IEND avec son CRC, dimensions
  160x120 et nombre d'octets lus.
- Journaux : `camera: wrote /Images/CameraN.png bytes=57786`, puis
  `camera: png check signature=1 ihdr=1 iend=1 size=1x1 read=57786`.
- La galerie en mémoire, le sélecteur Photo/Vidéo et les deux périphériques
  virtuels sont inchangés. Photos ouvre le PNG produit (décodeur PNG existant).

## Preuve QEMU

```
python3 tools/qemu/w11903.py windclone-0.1.921.iso
```

ISO 0.1.921 construite localement (175 067 136 octets), disque neuf, deux
démarrages TCG :

1. Exécuter > `camera` : `camera: opened`, flux virtuel actif.
2. Clic sur Prendre la photo : `camera: photo saved #1 device=virtual-1`,
   `camera: gallery 1 shots`.
3. Disque : `disk_save: file /Images/Camera1.png`,
   `camera: wrote /Images/Camera1.png bytes=57786`,
   `camera: png check signature=1 ihdr=1 iend=1 size=1x1 read=57786`.
4. Terminal : `ls /Images` affiche `Camera1.png`.
5. Redémarrage : `disk_load: file /Images/Camera1.png`, `ls /Images` affiche
   toujours `Camera1.png`.

Sortie : `ok: w11903 -> Appareil photo : prise enregistree en PNG reel verifie
(signature, IHDR, IEND), visible au shell et conservee apres redemarrage`,
code 0.

## Limite

Le noyau n'expose pas de webcam physique : la prise vient du flux virtuel
généré, comme avant. La vidéo reste une durée en galerie, sans fichier.
