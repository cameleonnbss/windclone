# Navigateur WindClone (ressemblance avec Edge)

Document de reference des lots navigateur. Chaque fonction citee ici a ete
prouvee par un scenario QEMU sur l'ISO reelle et une capture quand le rendu
est visible.

## Livre

- 0.1.552 : clic milieu sur un lien -> onglet en arriere-plan.
- 0.1.554 : onglet d'arriere-plan charge immediatement (sequentiel), indicateur
  de chargement par onglet, fermeture propre, focus conserve. Scenario
  `edgetabbg`.
- 0.1.567 : page d'erreur reseau style Edge : titre court, texte, code d'erreur
  (`ERR_NAME_NOT_RESOLVED`, `ERR_CONNECTION_REFUSED`, `ERR_TIMED_OUT`,
  `ERR_INTERNET_DISCONNECTED`, `ERR_CONNECTION_CLOSED`, erreur HTTP), bouton
  bleu « Reessayer » qui relance vraiment la requete. Scenario `edgeerror`,
  capture `captures/edge-error.png`. Limite : `ERR_TIMED_OUT` et
  `ERR_INTERNET_DISCONNECTED` sont mappes mais pas exercés par le harnais.
- 0.1.582 : CSS : `grid-template-columns` en `fr`/`auto`/px/%, 
  `grid-template-rows` en px, `gap`/`row-gap`, `flex-wrap`, `align-items`,
  `position: sticky` et `fixed`, seuils `@media (min-width/max-width)`,
  `calc()` simple (meme unite px ou %), ombres, arrondis, `@font-face` compte.
  Scenario `edgecss`, capture `captures/edge-css.png`.
- 0.1.583 : modificateurs de clic : Ctrl+clic sur un lien ouvre la cible dans
  un onglet en arriere-plan (page active intacte), Maj+clic l'ouvre dans une
  nouvelle fenetre navigateur (`wc_spawn_window`, repli nouvel onglet si
  echec). `struct wc_pointer_info.reserved` expose Ctrl (bit 0) et Maj (bit 1)
  depuis `keyboard_ctrl_down()`/`keyboard_shift_down()` dans
  `src/kernel/ui/desktop/desktop.c` (seule retouche noyau). Scenario `edgemods`, capture
  `captures/edge-mods.png`.
- 0.1.585 : fin du navigateur : ecran Cookies (menu trois points > Cookies)
  listant les cookies du site courant avec suppression d'un cookie,
  suppression de tous ceux du site et blocage/deblocage du site
  (`[cookieblock]` dans `/browser.ini`) ; suggestions de la barre d'adresse
  favoris + historique avec titre de page ; gestionnaire de telechargements
  (taille, etat TERMINE/VIDE, ouvrir, bouton Supprimer) ; cache de page
  disque `/cache/c<hash>.html` (TTL 120 s, `Ctrl+R` force la requete) ;
  restauration de session des pages `about:` de l'onglet actif ; Ctrl+Maj+clic
  ouvre un lien dans un onglet au premier plan. Scenario `edgefin`, captures
  `captures/edge-cookies.png`, `captures/edge-cookies-block.png`,
  `captures/edge-suggest.png`, `captures/edge-downloads.png`,
  `captures/edge-cache.png`, `captures/edge-fin.png`.
- 0.1.584 : session restauree au redemarrage sans URL : les URL des onglets
  et l'onglet actif sont ecrits dans `[session]` de `/browser.ini` ; au
  lancement `browser` seul, l'onglet actif est recharge et les autres
  s'ouvrent en onglets d'arriere-plan. Historique effacable par le lien
  « Effacer » en tete de la page Historique (menu trois points > Historique) :
  la liste `[history]` est videe et sauvegardee. Scenario `edgenav`, capture
  `captures/edge-nav.png`.

- 0.1.586 : refonte visuelle et comportementale style Edge (cap de Matt) :
  fenetre complete avec barre de titre et bande d'onglets integree (onglet
  actif arrondi, favicon, croix, bouton +), boutons reduire/agrandir/fermer
  a droite ; barre d'outils large (precedent, suivant, recharger, accueil,
  omnibox avec loupe et cadenas, etoile, collections, profil, menu trois
  points) ; barre de favoris horizontale ; page Nouvel onglet (grand champ
  de recherche centre, grille de raccourcis a vignettes, bandeau degrade,
  theme clair/sombre lu dans `/settings.ini`) ; barre laterale Edge
  (Rechercher, Collections, Historique, Telechargements) avec panneau qui
  recouvre la page sans la casser ; menu trois points groupe avec raccourcis
  clavier a droite et sous-menus Zoom / Plus d'outils ; menu contextuel de
  page (Precedent, Suivant, Actualiser, Enregistrer la page, Cookies du site) ;
  info-bulle d'URL en bas a gauche au survol ; raccourcis Ctrl+T, Ctrl+W,
  Ctrl+Tab, Ctrl+L, Ctrl+D, F5 (retouche noyau : `keyboard.c` emet aussi
  `ESC[15~` pour F5). Scenario `edgechrome`, captures
  `captures/edge-window.png`, `captures/edge-newtab.png`,
  `captures/edge-sidebar.png`, `captures/edge-menu.png`,
  `captures/edge-submenu.png`, `captures/edge-tooltip.png`,
  `captures/edge-context.png`. Moteur HTML/CSS maison conserve ; evaluation
  de litehtml et des bibliotheques NetSurf dans `docs/CREDITS.md`.
- 0.1.586 (correctif d'integration) : remise en place de l'arborescence
  noyau (`src/kernel/include`, `src/kernel/net`, `src/kernel/kernel`), du
  `Makefile` restructure et des ajouts cookies (`SYS_COOKIE_CTL 109`) dans
  les bons fichiers apres la fusion precedente.

- 0.1.618 : fenetre navigateur sans cadre (cadre du gestionnaire de fenetres
  retire pour le navigateur) : la barre d'onglets Edge, les boutons
  reduire/agrandir/fermer dessines par le navigateur et la page occupent toute
  la fenetre, sans double barre de titre. Nouvel appel noyau
  `SYS_WM_CAPTION 110` (`desktop_window_caption`) : le bouton reduire minimise
  la vraie fenetre, le bouton agrandir bascule maximiser/restaurer, la croix
  ferme le processus ; le pointeur est remis a l'echelle du canvas 612x368
  quand la fenetre est maximisée ou plein ecran. Scenario `edgechrome` repare
  (chemin `tools/net/wcweb.py`) et etendu aux trois boutons ; capture
  `captures/edge-noframe.png`. Moteur HTML/CSS maison conserve : le portage de
  litehtml (BSD-3) reste bloque par son usage massif de la bibliotheque
  standard C++ (std::string/vector/map/unordered_map/variant/optional,
  std::mutex) absent du userland freestanding ; libcss/libdom/hubbub (MIT) ne
  fournissent ni mise en page ni peinture. Evaluation inchangee, aucun code
  tiers ajoute.

- 0.1.621 : rejeu des dix scenarios navigateur sur `main` (0.1.603) et
  correction des ecarts reels, sans baisser aucun seuil :
  `browser: navigate/back/forward/reload` sont journalises avant la lecture
  du cache disque (un retour vers une page en cache ne disait plus
  `browser: back`, scenario `browserreal` desormais vert) ; Ctrl+clic et
  Maj+clic sur un lien ouvrent de nouveau un onglet d'arriere-plan / une
  nouvelle fenetre (`click_mods` etait remis a zero avant `gfx_click` depuis
  la refonte 0.1.586) ; la lecture en flux YouTube ne brule plus le budget
  CPU du processus. Cause principale : le filtre serie du noyau
  (`serial_filtered`, `src/kernel/fs/vfs.c`) parcourait chaque octet RGB24
  des trames d'image a chaque `write(1)` (7,6 Mo/s a 25 i/s) et ce temps
  etait charge a l'auteur de l'ecriture ; il saute desormais le corps d'une
  image en un pas, ce qui fait tomber le CPU charge au navigateur de ~27 a
  ~1 tick/s (`cpu_ticks=` publie dans chaque ligne `vidplay: stream stats`).
  S'y ajoutent : `sp_wait_idle` et la boucle de `vp_stream_play` attendent
  en dormant (`wc_sleep`, jusqu'a la prochaine image due) au lieu de tourner
  en ring 3, copies d'anneaux video/audio et NAL en `memcpy` (plus de modulo
  par octet), conversion YUV->RGB par tables (deux pixels par paire chroma),
  journal de stats agrandi a 640 o avec `cpu_ticks=` et
  `prof_decode/emit/audio/proc/fetch`. Sans cela le noyau tuait le navigateur
  a 6000 ticks (60 s) vers 2 min 50 de video (`proc: pid N exceeded the
  per-process CPU limit`). Harnais : `edgenav`
  vise la barre Edge (menu trois points, ligne Historique), attend la fin de
  l'animation de la fenetre restauree en cascade apres Ctrl+Q ; `youtubeplay`
  accepte `vidplay: stream final` et exige position >= 200 s, plus de 5000
  images decodees, `decoded == images` et un flux audio non silencieux.
  Scenarios verts : `tabs`, `dlprogress`, `edgenav`, `youtubeplay`,
  `browserjs`, `browsertabs`, `browserreal`, `youtubelocal`, `vidplayh264`,
  `vidplayaudio`. Capture rafraichie : `captures/edge-nav.png`.

- release 0.1.616 : captures du README remplacees par de vraies captures WindClone :
  `docs/screenshots/youtube.png` = `captures/youtube-home.png` (accueil
  YouTube reel, 2 vignettes) et `docs/screenshots/youtube-play.png` =
  `captures/youtube-watch.png` (page de lecture Rick Astley : image video,
  titre, barre de lecture). Legendes mises a jour dans `README.md`,
  `README.fr.md` et `docs/screenshots/README.md`.

- 0.1.623 : vrai web teste sur les ISO 0.1.621 et 0.1.622 (fenetre Edge
  sans cadre), dans
  l'ordre demande, avec captures :
  - depot GitHub (`githubpages`, vert) : github.com/psf/requests, /issues,
    /releases et le README s'affichent avec l'en-tete, les onglets, la liste
    des fichiers racine, les issues numerotees avec leur libelle et les
    versions ; clic sur une issue OK. Captures `captures/web-github.png`,
    `captures/web-github-issues.png`.
  - page de recherche (`realsearch`, nouveau) : la vraie page de resultats
    DuckDuckGo HTML (`https://html.duckduckgo.com/html/?q=windows+11`) se
    charge en HTTPS (titre « windows 11 at DuckDuckGo »), rendue en mode
    lecteur pagine (`LECTEUR 1/4 - [ ] PAGINER`, espace pour la suite) : zone
    de recherche, bouton Submit, extrait « Windows 11 is the current major
    release of Microsoft's Windows NT ». Capture `captures/web-search.png`.
  - page YouTube (`youtubestep`, harnais corrige) : accueil YouTube reel avec
    logo, champ « Rechercher », bouton « Se connecter », rangee de chips et
    vignettes JPEG decodees ; le harnais clique la barre de recherche a la
    nouvelle position (canvas y=78+17 au lieu de 55+19, le clic tombait sur
    la barre de favoris depuis la refonte 0.1.586). Capture
    `captures/web-youtube.png`.
  - page de lecture (`youtubestep` puis `youtubeplay`) : la page watch donne
    le titre et la vignette, `v` lance la lecture en flux (H.264 240p +
    AAC), 213 s lues en entier (voir 0.1.621).
  Ce qui reste casse, page par page : le rail lateral Edge (34 px, opaque)
  recouvre le bord gauche de toutes les pages (onglet « Code » -> « de »,
  « requests » -> « equests », « Windows 11 » -> « indows 11 », chip « Tous »
  -> « us », debut du titre de la premiere video) ; pas de defilement
  horizontal (les lignes longues de code sont coupees a droite) ; les pages
  de plus de 16 ko sans chemin dedie (recherche) ne montrent qu'un morceau
  de 12 000 octets a la fois, a paginer avec espace ; pas de polices web ni
  de `background-image`.

## Deja present avant ces lots (0.1.528 a 0.1.537)

Chrome Edge (onglets, boutons retour/avance/recharger/arreter, favoris,
telechargements, liste, accueil, menu trois points), suggestions d'historique
dans la barre d'adresse, zoom page, mode lecture F9, plein ecran F11, cookies
persistants, formulaires POST, historique et favoris persistants dans
`/browser.ini`.

## Differences connues avec Edge

- Le rendu reste un moteur HTML/CSS interne (pas Chromium) : pas de
  `background-image: url(...)`, pas de police web telechargee (`@font-face`
  reconnu mais police bitmap interne), `calc()` ne melange pas px et %.
- Les URL longues en gras (titre h1) peuvent perdre une espace a cause du
  retour a la ligne du moteur ; les titres de page d'erreur sont gardes courts.
- Le noyau ne mene qu'une requete reseau a la fois : le chargement des onglets
  d'arriere-plan est immediat mais sequentiel.
- Ctrl+clic, Maj+clic et Ctrl+Maj+clic s'appliquent aux liens de page (pas de
  Maj+clic sur un favori ou l'historique), et une nouvelle fenetre s'ouvre
  sans position ni onglets repris de la fenetre source.
- Cookies : l'ecran Cookies ne liste que les cookies dont le domaine
  correspond au site courant ; les cookies sont stockes par le noyau dans
  `/Users/<user>/cookies.txt` et l'ecran passe par `SYS_COOKIE_CTL 109`.
  Cache : cache disque simple des pages HTTP GET hors YouTube, TTL 120 s,
  pas de cache pour HTTPS ni pour les images. Telechargements : pas de
  dossier ni de reprise de telechargement ; le bouton Supprimer efface le
  fichier. Restauration de session : l'onglet actif peut etre une page
  `about:` (`about:historique`, `about:cookies`), les onglets
  d'arriere-plan ne reprennent que les URL HTTP(S) ; pas d'etat de
  formulaire ni de defilement.

- 0.1.633 : analyse HTML5 confiee a gumbo-parser 0.10.1 (Apache-2.0,
  `vendor/gumbo/`), libre et integre au userland freestanding via
  `src/browser/gumbo_port.c` (arene 512 Kio) et `vendor/gumbo/shim/`.
  `g_build_dom()` construit le pool DOM depuis l'arbre gumbo ; l'ancien
  analyseur maison reste en secours. Journal `browser: gfx modern ...
  html5=gumbo`, scenario `edgechrome` rejoue sur l'ISO 0.1.633, capture
  `captures/edge-gumbo.png`. Le CSS, la cascade, le layout et la peinture
  restent WindClone ; TLS reste le client du noyau (pas de mbedTLS/BearSSL).
  Details : `docs/browser/ARCHITECTURE.md`.
