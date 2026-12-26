# Navigateur — suite proposée (hors `browser.c`)

Ces points touchent `src/browser/browser.c`, réservé à l'autre chat. Ils ne sont
donc **pas** appliqués ici ; ce document donne les points d'ancrage et les
contraintes vérifiées pour que leur auteur puisse les intégrer sans conflit.

## Déjà apporté sans modifier `browser.c`

- **PNG** : `src/user/png.h` + dispatch par signature dans `jpeg_decode_ex()`
  (`src/user/jpeg.h`). Une page avec `<img src="/x.png">` est maintenant rendue
  par la touche `I`, avec transparence composée sur blanc, palette, gris,
  RGB/RGBA et filtres PNG. Limite : source 640×480 et fichier ≤ 64 Kio (cap
  `BR_IMG_FILE_MAX` inchangé dans `browser.c`).
- **Cookies multiples** : `src/kernel/net/http.c` garde jusqu'à 8 paires
  `nom=valeur`, remplace une valeur de même nom sans perdre les autres, et
  construit un seul en-tête `Cookie: a=1; b=2` (HTTP et HTTPS).
- **Redirections 301/302/303/307/308** : `http_store()` expose `Location` via
  `http_take_redirect()` ; `src/kernel/net/net.c` résout les URL absolues,
  protocole-relatives, `/chemin` et relatives au répertoire courant, puis
  enchaîne jusqu'à 5 sauts. Le cookie posé sur la réponse 3xx part avec la
  requête suivante.
- **Conflit Ctrl+N** : le raccourci « nouveau dossier » de l'Explorateur était
  capté globalement par `keyboard.c` et privait le navigateur de Ctrl+N
  (onglet suivant). `desktop_explorer_focused()` limite ce raccourci à
  l'Explorateur ; le navigateur reçoit de nouveau le code 14.

## À intégrer dans `browser.c` (proposition)

1. **Champs cachés des formulaires** — `open_tag()` branche `input`, env.
   `type_is(type, "hidden")` : le commentaire « hidden inputs carry state, not
   UI » saute l'entrée. Stocker `name=value` dans une petite liste
   (`BR_FIELD_MAX` ou 8 entrées séparées) et préfixer le corps encodé dans
   `handle_key()` avant les champs visibles. Sans cela, les formulaires réels
   (jetons CSRF, `action`, retours) échouent côté serveur.
2. **Plusieurs images par page** — `first_img_url` n'en garde qu'une. Remplacer
   par `char img_urls[8][BR_URL_MAX]`, compteur `img_count`, et faire cycler
   `I` sur les images ; le décodeur PNG/JPEG accepte déjà toutes les URLs.
   Mettre aussi `.png` dans `has_image_ext()` pour `og:image`.
3. **Favoris et historique persistants** — `favorites.txt` est dans `/tmp`
   (RAM, 8 entrées max) et `hist[]` est en mémoire (12 entrées). Écrire sous
   `/Users/<utilisateur>/favorites.txt` et `history.txt` (VFS FAT persistant) et
   garder le format texte simple actuel ; prévoir 32 entrées et un défilement.
4. **Téléchargements** — `D` sauvegarde seulement la page courante dans `/tmp`
   (200 Ko max). Ajouter un manifeste `/Users/<user>/downloads.txt` et un écran
   de liste (touche `L` par exemple) ; les téléchargements binaires existants
   (`save_fetched_to_tmp`) peuvent réutiliser le même manifeste.
5. **Taille d'image** — `BR_IMG_FILE_MAX` vaut 65 536 octets. L'augmenter
   demande de vérifier la marge mémoire : le binaire navigateur occupe
   environ 11,7 Mio de BSS pour une limite de 12 MiB (`ELF_MAX_PAGES = 3072`
   pages, soit 3 072 pages de 4 Kio) — il reste moins de 1 Mio. Déplacer les
   gros tampons JPEG/PNG en mémoire partagée ou réduire `vidplay_embed.c`
   avant de monter à 128 Kio.
6. **Messages d'erreur** — `image_toggle()` affiche encore « DECODAGE JPEG
   IMPOSSIBLE » pour un PNG refusé ; remplacer par « DECODAGE IMAGE
   IMPOSSIBLE ».
7. **Régression Entrée (v0.1.239)** — `handle_key()` transforme Entrée en `v`
   dès que `yt_stream[0]` **ou** `video_url[0]` est non vide, avant de traiter
   `addr_edit` et `field_active`. Une page contenant `<video>` (même sans
   YouTube) ne soumet donc plus son formulaire : le scénario existant
   `browserfeatures` échoue sur `rich.html` (`browser: post ...` attendu).
   Proposition : ne déclencher ce raccourci que si `yt_stream[0] != '\0'` et
   `!addr_edit && !field_active`, ou déplacer le test après les branches
   adresse/champ.
