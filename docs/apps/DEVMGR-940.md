# Gestionnaire de périphériques réel (0.1.940, issue #464)

Base : main 0.1.934 (`75756e1e`). Version montée à **0.1.940**.

## Ce qui change

- La liste n'est plus statique : elle est construite à l'ouverture depuis le
  noyau.
  - **PCI** : nouveau `pci_dev_info_count()` / `pci_dev_info_get()` dans
    `pci.c`/`pci.h` ; chaque appareil trouvé par `pci_init()` est enregistré
    (bus, device, function, vendor, device, classe) et classé Affichage,
    Réseau, Audio, Stockage, USB, Pont ou Autre.
  - **Réseau** : nom réel du pilote (`netnic_name()`) et adresse MAC
    (`netnic_mac()`).
  - **Stockage** : disques réels (`disk_hw_count()` / `disk_hw_get()`),
    modèle et nombre de secteurs.
  - **USB** : périphériques HID réels (`usbhid_device_info()`), type
    clavier/souris/autre et vendor/product.
  - **Audio** : carte SB16 si `audio_get_info()` la déclare présente.
  - **Affichage** : résolution réelle (`gfx_width()` / `gfx_height()`).
- Propriétés lisibles dans le panneau : nom, identifiant, catégorie, pilote,
  état, et propriétés (vendor/device/classe PCI, MAC, modèle/secteurs).
- Désactivation / réactivation réelles :
  - appareil PCI : bits I/O, mémoire et bus-master du registre de commande
    (`offset 0x04`) coupés puis restaurés, relus avant/après et journalisés
    `devmgr: pci cmd bus=... before=... after=... readback=...` ;
  - réseau : `settings_toggle_net()` coupe/retablit le réseau
    (`devmgr: effect net off/on enabled=0/1`) ;
  - audio : volume du mixeur mis à zéro puis restauré ;
  - affichage : contraste élevé appliqué puis retiré.
- Navigation : `J`/`K` ou clic, `N` sélectionne la carte réseau, `D`
  désactive/réactive, `Q` ferme.

## Fichiers

- `src/kernel/ui/desktop/devmgr.c` (réécrit)
- `src/kernel/drivers/pci.c`, `src/kernel/include/pci.h`
- `src/kernel/include/version.h` (0.1.940)
- `tools/qemu/w11_devmgr.py`, `docs/apps/DEVMGR-940.md`

## Preuve QEMU réelle

```
export PATH=/tmp/tc/bin:$PATH \
  QEMU_MODULE_DIR=/tmp/tc/root/usr/lib/x86_64-linux-gnu/qemu \
  LD_LIBRARY_PATH=/tmp/tc/root/usr/lib/x86_64-linux-gnu:/tmp/tc/root/usr/lib
python3 tools/qemu/w11_devmgr.py windclone-0.1.940.iso /tmp/wc-devmgr.png
```

ISO 0.1.940 (`make -j4`, 184 606 720 octets), disque neuf, ouverture par Run >
`devmgr`. Journal réel (code 0) :

```
devmgr: devices 7 pci=5 disks=1
devmgr: list pci-00.00.0 cat=Pont name=Pont PCI driver=pci-bridge state=ok
devmgr: list pci-00.01.0 cat=Pont name=Pont PCI driver=pci-bridge state=ok
devmgr: list pci-00.01.1 cat=Stockage name=Controleur de stockage IDE driver=ahci/ata state=ok
devmgr: list pci-00.02.0 cat=Affichage name=Controleur d'affichage PCI driver=windclone-gfx state=ok
devmgr: list pci-00.03.0 cat=Reseau name=Carte reseau e1000 driver=e1000 state=ok
devmgr: select pci-00.03.0
devmgr: disable pci-00.03.0
devmgr: pci cmd bus=0 dev=3 func=0 before=0x263 after=0x256 readback=0x256
devmgr: effect net off enabled=0
devmgr: enable pci-00.03.0
devmgr: pci cmd bus=0 dev=3 func=0 before=0x256 after=0x263 readback=0x263
devmgr: effect net on enabled=1
ok: devmgr -> 7 peripheriques reels (pci=5, disques=1) ; pci-00.03.0 desactive (cmd 0x263 -> 0x256, reseau off) puis reactive (cmd 0x263, reseau on)
```

Le scénario contrôle les compteurs réels (`pci >= 3`, `devices >= pci`), la
présence des lignes PCI, disque et affichage, la lecture des propriétés, la
coupure effective du registre de commande (lecture de retour = valeur écrite
et différente de l'avant), l'état réseau `enabled=0` puis le retour exact à
`0x263` et `enabled=1`.

## Limites

- Les catégories USB et Audio n'apparaissent que si le matériel ou
  l'émulateur expose réellement un périphérique correspondant (aucun HID USB
  ni SB16 dans la machine QEMU de test : la liste en compte 7).
- Un disque ou un concentrateur non PCI réutilise l'effet PCI de son
  contrôleur s'il y en a un ; aucun inventaire séparé des ports USB n'existe
  dans le noyau à ce jour.
