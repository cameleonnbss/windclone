# Paramètres 0.1.853

Lot Paramètres : trois pages qui font vraiment quelque chose.

## Stockage

- Une carte par disque, lue sur le vrai système de fichiers avec
  `volume_count()` / `volume_get()` : lettre, libellé, espace utilisé, espace
  libre, total et barre de proportion. Le disque C: WindClone vient du magasin
  persistant (tmpfs/disk), les volumes FAT de leurs vraies tailles libres.
- Liste des cinq plus gros fichiers du magasin inscriptible (les fichiers
  utilisateur réels), triés par taille décroissante.
- Journal série pour le test : `settings: storage disk ...` et
  `settings: storage big <rang> name=<chemin> size=<octets>`.

## Applications par défaut

- `.txt` : Bloc-notes / WordPad.
- `.png` : Paint / Photos.
- `.html` : Navigateur (visionneuse HTML locale) / Bloc-notes.
- `.mp4`, `.md`, `.csv`, `.jpg`, `.bmp`, `.pdf`, `.zip` conservés.
- Le choix est écrit dans `/settings.ini` (`app_html=` pour `.html`) et relu
  au démarrage. Un double-clic dans l'Explorateur appelle
  `settings_default_app(9)` pour `.html`/`.htm` et ouvre l'application choisie
  (journal `wm: explorer default app html note|browser`).

## Réinitialiser

- Entrée dédiée dans le rail (page 20) : « Réinitialiser ce PC ».
- Efface tous les fichiers du magasin inscriptible (réglages, fichiers
  utilisateur, sessions), supprime `/settings.ini` du disque et des volumes
  FAT de secours, écrit le magasin vide sur le disque, puis redémarre avec
  `power_reboot()`.
- Après redémarrage : session propre, réglages par défaut (`def_html=0`),
  fichiers utilisateur absents.

## Preuves

- Test QEMU `w11853` :
  1. crée des fichiers `.txt`, `.png`, `.html` et un fichier de 486 octets ;
  2. choisit WordPad, Photos et Bloc-notes pour `.txt`, `.png`, `.html` ;
  3. vérifie les lignes `storage disk` (total = utilisé + libre) et la
     présence de `docs/moyen.txt` dans les gros fichiers ;
  4. double-clique chaque fichier depuis l'Explorateur et vérifie que
     l'application choisie s'ouvre ;
  5. clique « Réinitialiser ce PC », attend `reset done` et `power: reboot
     requested` ;
  6. démarre une deuxième session sur le même disque et vérifie la session
     propre (« using initrd default, first boot » ou `def_html=0`) et l'absence
     des fichiers utilisateur (docs/moyen.txt, docs/p/a.png, docs/h/a.html).
- Captures réelles QEMU 1024x768 :
  `captures/w11-853-stockage.jpg`, `captures/w11-853-defaults.jpg`,
  `captures/w11-853-reset.jpg`.
- Build vérifié : `make -j4 windclone.iso` (0.1.853).
