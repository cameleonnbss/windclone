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

- Le rendu reste un moteur HTML/CSS interne (pas Chromium) : la liste exacte
  de ce qui est supporte et de ce qui manque, tenue a jour pour l'ISO 0.1.807,
  est en fin de document (section « Rendu exact : supporte et manquant ») ;
  les limitations historiques des sections precedentes peuvent avoir ete
  levees par les lots suivants.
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
  pas de cache pour HTTPS ni pour les images. Telechargements : le dossier `/Telechargements` est cree a la demande depuis
  0.1.801 ; pas de reprise de telechargement ; le bouton Supprimer efface le
  fichier. Restauration de session : l'onglet actif peut etre une page
  `about:` (`about:historique`, `about:cookies`), les onglets
  d'arriere-plan ne reprennent que les URL HTTP(S) ; pas d'etat de
  formulaire ni de defilement.

- 0.1.633 : analyse HTML5 confiee a gumbo-parser 0.10.1 (Apache-2.0,
  `vendor/gumbo/`), libre et integre au userland freestanding via
  `src/browser/css/gumbo_port.c` (arene 512 Kio) et `vendor/gumbo/shim/`.
  `g_build_dom()` construit le pool DOM depuis l'arbre gumbo ; l'ancien
  analyseur maison reste en secours. Journal `browser: gfx modern ...
  html5=gumbo`, scenario `edgechrome` rejoue sur l'ISO 0.1.633, capture
  `captures/edge-gumbo.png`. Le CSS, la cascade, le layout et la peinture
  restent WindClone ; TLS reste le client du noyau (pas de mbedTLS/BearSSL).
  Details : `docs/browser/ARCHITECTURE.md`.

- 0.1.638 : lot « vrai web » : pages reelles rendues par le moteur gfx et
  lecture video, verifies sur l'ISO 0.1.638 par le nouveau scenario `realweb`
  (ordre demande : GitHub, Google, YouTube + lecture, Wikipedia).
  - gumbo-parser : arene 512 Kio -> 5,5 Mio. Mesure sur
    `fr.wikipedia.org/wiki/Windows_11` (400 914 octets d'HTML, 4 288 elements,
    2 642 textes, 9 476 attributs) : l'analyse demande 4 645 920 octets ;
    avec 4 Mio l'analyse echouait et l'ancien analyseur tronquait la page.
    Pools DOM agrandis en consequence : 12 288 noeuds, 160 Kio de texte,
    640 Kio d'attributs (offsets `id/class/style/href/src/alt` passes en
    32 bits), 12 000 boites en liste d'affichage, texte des boites 65 280 o
    (offsets 16 bits). Le journal dit maintenant `html5=gumbo` ou
    `html5=legacy` selon l'analyseur qui a vraiment servi.
  - DOM JavaScript : quand le DOM JS (1 024 noeuds) deborde, sa
    serialisation n'ecrase plus le HTML brut dans `page` (sur Wikipedia elle
    ne contenait que le menu lateral : 37 Ko au lieu de 400 Ko). Le HTML
    complet est garde et rendu. `JS_SCRIPT_LIMIT` 8 -> 5 Mio (trois tampons
    de 5 Mio au lieu de 8) pour rester sous la limite memoire de 64 Mio par
    processus du noyau : binaire `browser` dec 62,9 Mo (limite 65 568 Kio).
  - URL : `BR_URL_MAX` 128 -> 512 octets (le lien de feuille de style de
    Wikipedia fait 393 octets, il etait coupe a 127 et la feuille demandee
    etait incomplete) ; `href` garde jusqu'a 500 octets ; les URL relatives
    au protocole (`//thumb.wikimedia.org/...`, toutes les images Wikipedia)
    donnent `https://...` et non plus `https//...` : les vignettes PNG de
    `thumb.wikimedia.org` se chargent (logo Windows 11 244x46, icones).
  - CSS de base avant celui de la page : `.vector-dropdown-content`,
    `.vector-dropdown-checkbox` et `[hidden]` masques (menus deroulants a
    case a cocher que le moteur n'ouvre pas faute de `:checked` ; sans cela
    la liste des 170 langues de Wikipedia remplissait deux ecrans).
  - Molette : 6 lignes (66 px) par cran au lieu de 3 (33 px).
  - Lecteur integre : Echap seul revient a la page, comme l'annonce le bas du
    lecteur (« ESC RETOUR ») ; la lecture en flux ignorait Echap
    (`vidplay_stream.h`) et la lecture de fichier attendait une suite de
    sequence (`vidplay_embed.c`). La page Wikipedia est ensuite atteinte dans
    le meme scenario.
  - Scenario `realweb` : depot `github.com/cameleonnbss/windclone`, recherche
    Google `search?q=windclone`, accueil YouTube, `watch?v=dQw4w9WgXcQ`
    (vignette + titre), touche `v` (lecture en flux : images decodees, audio,
    `stream stats pos_ms` > 0), Echap, `fr.wikipedia.org/wiki/Windows_11`
    (titre « Windows 11 — Wikipedia », 6 960 boites, 21 761 px de haut),
    48 crans de molette. Rapport `/tmp/wc-realweb.txt`, captures
    `docs/screenshots/web-github-windclone.png`, `web-google-recherche.png`,
    `web-youtube-accueil.png`, `web-youtube-lecture.png`, `web-wikipedia.png`
    (en-tete, logo, champ Rechercher), `web-wikipedia-sommaire.png` (sommaire,
    infobox), `web-wikipedia-article.png` (corps de l'article, liens bleus).
  - Ce qui s'affiche vraiment : GitHub (en-tete, onglets, fichiers, bouton
    Code), YouTube accueil (vignettes reelles) et watch (miniature + titre),
    lecture video (flux), Wikipedia (logo, recherche, sommaire, article).
    Google : seule la page de consentement (« Avant d'acceder a la recherche
    Google ») s'affiche ; la recherche elle-meme exige JavaScript (page
    « Activez JavaScript pour utiliser la recherche ») et n'est pas rendue.

- 0.1.650 (correctif CI) : le scenario `browserjs` echouait en boucle sur main
  (`serial never said browser: title Grande Page 600K`). La page geante de
  620 Kio depassait l'arene gumbo avant que le titre soit journalise ; le
  navigateur s'arretait dans l'analyse HTML. `g_build_dom()` garde gumbo
  jusqu'a 480 Kio (Wikipedia 400 Kio passe) et bascule sur l'analyseur simple
  au-dela, ce qui rend la page geante et rend le job `iso` vert.
  - Ce qui reste casse : bord gauche des pages sous le rail Edge de 34 px
    (titres et libelles commences coupes) ; pas de grille CSS (sur Wikipedia
    barre laterale, sommaire et infobox s'empilent avant l'article, il faut
    defiler) ; espaces parfois perdues entre segments en ligne
    (« nouvellegenerationde ») ; images WebP non decodees (placeholders
    « image » dans l'infobox) ; feuilles de style plafonnees a 160 regles et
    40 Kio, flex/grid partiels, pas de `background-image` ni de polices web ;
    DOM JavaScript limite a 1 024 noeuds (les scripts ne modifient pas une
    grande page) ; pas de resultats Google.

- 0.1.646 : rail Edge de 34 px pris en compte par toute la page (constantes
  `GFX_PAGE_X`/`GFX_PAGE_W`, peinture, liens, survol, formulaires et sites
  personnalises decales ; `SITE_W` vaut `GFX_PAGE_W`), espaces entre segments
  en ligne retablies apres un retour a la ligne (largeur des mots gras +1 px
  par glyphe, `last_space`/`last_silence` remis a zero), `background:none`
  ne peint plus en noir, pools CSS maison elargis (regles, selecteurs,
  declarations), `edgeui` vert sur l'ISO 0.1.646.

- 0.1.655 : memoire, DOM, scripts et WebP du navigateur.
  - DOM JavaScript : `JS_NODE_MAX` 1 024 -> 4 096 noeuds. `struct js_node`
    reutilise la meme place pour `attrs[200]` et `text[512]` (union) : un
    noeud pese 688 octets, soit 2,8 Mio pour 4 096 noeuds. `parse_attrs` ne
    boucle plus a l'infini sur un attribut cite de plus de 255 octets
    (`data-mw` de Wikipedia) : la valeur est sautee jusqu'au guillemet
    fermant, et un `>` isole fait toujours avancer le curseur.
  - Scripts : `JS_SCRIPT_LIMIT` 5 -> 7 Mio (tampon reseau), module ES
    `JS_MODULE_LIMIT` 2 Mio, tampon de transformation async/await 2 Mio
    (au-dela le source brut est compile). Tas Duktape 8 -> 4 Mio.
  - WebP : decodeur simplewebp (BSD-3, `vendor/simplewebp/`) enveloppe par
    `src/user/webp.h` (arene statique 2 Mio, sortie RGB24, reduction
    proportionnelle a `maxw` x `maxh`) et branche dans `jpeg_decode_ex()`
    pour le navigateur (`JPEG_WITH_WEBP`). Les images `//thumb.wikimedia.org`
    `.webp` se decodent (journal `gfx: image ok 86x54 ...Windows11abstract.webp`,
    PSNR 41,5 dB contre ffmpeg sur l'image de test 330x206).
  - CSS : pools maison reduits (1 024 regles, 32 Kio de selecteurs, 128 Kio
    de declarations) car libcss traite les feuilles reelles ; arene libcss
    2,5 -> 4,5 Mio et pool de feuilles 256 -> 384 Kio pour garder la feuille
    UA, les styles en ligne et les deux feuilles `load.php` de Wikipedia
    (193 Kio + 55 Kio) avec 1 024 elements calcules. Journal sur Wikipedia :
    `css=libcss sheets=5 nodes=1024 arena=4447696`, plus de repli sur un
    rendu non style.
  - Binaire `browser` : `size` dec 64 554 110 octets (texte 2 346 438,
    donnees 44 888, bss 62 162 784), sous la limite utile d'environ
    66,4 Mo du chargeur ELF.
  - Preuves : `edgecss` vert (`flex=1/6 grid=1/6 media=1/2 fixed=1 sticky=1
    shadow=6 fontface=1`), `browserjs` vert (tas 4 Mio, DOM 4 096 noeuds,
    page 600K, gzip/deflate), `realweb` vert sur le build 0.1.647 (avant
    rebase) et sur l'ISO 0.1.656.

- 0.1.656 : Google sans JavaScript. Quand une recherche
  `google.<tld>/search?q=...` renvoie la page `httpservice/retry/enablejs`
  sans resultat, le navigateur extrait `q=`, interroge
  `https://html.duckduckgo.com/html/?q=<requete>` et affiche a la place les
  resultats DuckDuckGo (journal `browser: google sans js -> ...`,
  `browser: duckduckgo html results`, titre « windclone at DuckDuckGo »,
  capture `docs/screenshots/web-google-recherche.png`). `realweb` vert sur
  l'ISO 0.1.656 (GitHub, Google -> DuckDuckGo, YouTube, lecture video,
  Wikipedia).

- 0.1.669 : passerelle libcss etendue (issue #100). Le style calcule par
  libcss fournit maintenant aussi `min-height` (px), `z-index`, 
  `list-style-type` (`none` herite compris), `font-family` monospace
  (generique ou nommee Consolas/Courier/Menlo/mono/code) et `overflow-y`,
  et la bordure dessinee est le cote le plus large dont le style n'est ni
  `none` ni `hidden` (un `border-bottom` de feuille externe s'affiche donc).
  Scenario autonome `tools/tests/edge-libcss.py` : feuille externe `/app.css`
  + `<style>`, attend `css=libcss sheets=3` et `h>=400` (min-height:420px),
  capture `captures/edge-libcss.png`.
  Meme lot : `background-repeat` (`repeat`, `repeat-x`, `repeat-y`,
  `no-repeat`) et `background-position` (`left`/`right`/`top`/`bottom`/
  `center` et longueurs px ; les pourcentages sont ignores) peignent une
  mosaique a taille naturelle decalee dans le cadre (drapeaux 0x40/0x80 du
  peintre `GI_IMG`, decalage dans `off`/`len`), y compris via le raccourci
  `background` ; `tools/tests/edge-bgimage.py` ajoute `.tile`
  (`background-repeat:repeat;background-position:center`) et attend `bgimg=4`.

- Ce qui reste : images SVG/GIF/BMP/AVIF non decodees (les logos SVG de
  Wikipedia gardent un cadre « image ») ; WebP source au-dela d'environ
  480x300 refuse (arene 2 Mio) ou tronque si le fichier depasse 64 Kio ;
  DOM JavaScript plafonne a 4 096 noeuds et libcss selectionne les 1 024
  premiers elements (Wikipedia ~6 900 noeuds : les scripts ne voient pas la
  fin de l'article) ; la grille maison (`display:grid`,
  `grid-template-columns`, `grid-template-rows`, `gap`, `grid-column`/`grid-row`
  avec lignes explicites ou `span`, `grid-template-areas` + `grid-area`)
  marche pour les `<style>` de page et pour les feuilles externes, avec
  placement explicite sans chevauchement et `grid-auto-flow: row dense`
  (pas de lignes negatives, pas de `auto-fit`/`minmax` en pistes, pas de
  `grid-auto-flow: column`) ;
  pas de
  polices web telechargees (`@font-face` est reconnu et compte seulement) ;
  `@import` et les media queries simples (`min-width`, `max-width`,
  `orientation`, ...) sont lus par le parseur maison dans les feuilles
  externes, mais les media queries fines ne reorganisent pas Wikipedia dans
  une fenetre de 612 px ; transforms
  au-dela de 2 Mio et scripts au-dela de 7 Mio limites ; GLM/AVIF etc.

- 0.1.667 : images de fond CSS peintes. Le CSS maison extrait `url(...)`
  (guillemets simples, doubles ou sans) de `background-image` et du raccourci
  `background`, resout l'URL contre la page courante (`resolve_link`) et la
  range dans un petit pool (`g_bgurls`, 8 URL par rendu ; `g_style` ne garde
  qu'un index). A la mise en page, le rectangle de repli (couleur ou degrade)
  est converti en image des que le slot `gfx_img_lookup` existe ; sinon le
  telechargement est mis en file (`g_pending`, partage avec `<img>`) et la
  couleur de repli reste peinte en attendant. Dimensions : etirement sur le
  cadre par defaut, `background-size: cover` (recadrage centre) et
  `contain` (image entiere centree). Compteur `bgimg=N` ajoute en fin de
  ligne `browser: gfx modern ...` (et dans la cle de journal, pour que le
  rendu soit journalise a nouveau apres chargement paresseux). Preuve :
  nouveau script autonome `tools/tests/edge-bgimage.py` (page dediee
  `bg.html` servie par `wcweb.py`) avec `.hero`
  (`background-image:url("/bg.png")` + `background-size:cover`), `.banner`
  (raccourci `background:#ffffff url('/bg.png') no-repeat center`) et un
  style en ligne `background:url(/bg.png)` : une seule requete pour le meme
  `bg.png` 32x32, journal `gfx: image ok 32x32 http://10.0.2.2:8080/bg.png`
  puis `browser: gfx modern ... bgimg=3`, capture
  `captures/edge-bgimage.png`. Limites : pas de repetition/mosaique ni de
  position fine (`no-repeat`/`center` sont acceptes mais l'image remplit le
  cadre), pas de `data:`/`about:`, pas de coins arrondis rognes sur l'image,
  elements bloc / cellules de tableau / enfants flex et grid seulement (pas
  les fragments en ligne). Capture non regeneree dans ce lot (pas de QEMU
  dans l'environnement de redaction).

- 0.1.670 : finitions des images de fond (suite de l'issue #100).
  `background-position` comprend les pourcentages (`50% 100%` = position du
  point d'ancrage, formule `(boite - image) * pct / 100`) et les ancrages
  avec decalage (`right 10px bottom 5px`, stockes dans `bg_ox`/`bg_oy`
  ajoutes a l'ancre) ; le raccourci `background` passe par le meme
  analyseur. `border-radius` rogne l'image de fond quand elle remplit la
  boite (`stretch`, `cover`, mosaique) : le peintre `GI_IMG` limite chaque
  ligne avec `gf_rr_span()` via `item.radius`. Image de fond sur un
  fragment en ligne : `g_inline_node()` pose un rectangle de fond avant les
  enfants puis le convertit en image sur la boite englobante des items emis
  (les rectangles de couleur par mot sont sautes dans ce cas). Image de fond
  sur les cellules de tableau : le chemin existant est complete (repli
  transparent sans couleur, coins arrondis). Scripts etendus :
  `tools/tests/edge-bgimage.py` (`.pct`, `.edge`, `.round`, `span.ibg`,
  `td.cell` -> `bgimg=9`) et `tools/tests/edge-libcss.py` (`.pct`,
  `.round`, `td.tcell` dans la feuille externe -> `bgimg=3`). Limites : un
  fragment en ligne qui passe a la ligne peint un seul rectangle
  englobant ; capture non regeneree (pas de QEMU dans l'environnement de
  redaction).

- `@font-face` telecharge (woff/ttf) : non fait, volontairement. Le
  systeme n'a qu'un jeu de polices bitmap internes (`gf_fonts`) et le
  peintre de texte sait seulement bliter ces bitmaps ; telecharger un
  woff/ttf ne servirait a rien sans un rasteriseur d'outlines TrueType
  (tables `cmap`, `glyf`/`CFF`, `hmtx`, mise a l'echelle et hinting),
  soit un gros composant a part. `@font-face` reste donc reconnu et compte
  (`fontface=N` dans le journal) sans telechargement.

- 0.1.676 : bordures par cote, fond des fragments en ligne par ligne,
  `@import` et media queries. Bordures : `border-top`/`right`/`bottom`/`left`
  (raccourci largeur/style/couleur, `-width`, `-color`, `-style`) sont lus
  par cote (`bw_s`, `bc_s`, `bs_s`, masques `bw_set`/`bc_set`) et recopies
  depuis libcss cote par cote ; `g_emit_borders()` peint un anneau quand les
  quatre cotes sont identiques et solides, sinon un `GI_BORDER` par cote
  (`flags = 0x10 | cote | style << 2`) que `gf_rrect_side()` dessine en
  suivant le contour arrondi (meme `gf_rr_span()` que le fond), les cotes
  droits `dashed`/`dotted` etant decoupes en segments. Le modele de boite
  reserve la largeur du cote le plus large sur les quatre cotes. Fonds des
  fragments en ligne : chaque item porte son numero de ligne (`g_item.line`,
  compteur `g_inl_line`), `g_inline_node()` pose un rectangle de fond pour
  toute couleur ou image de fond et le transforme apres les enfants en un
  rectangle par ligne (items decales dans `g_items[]` pour rester sous le
  texte) ; les rectangles de couleur par mot de `g_emit_text_run()`
  disparaissent, remplaces par ces bandes par ligne. `@import` :
  `g_css_parse()` lit `@import url("...") [media];` / `@import "..."`, resout
  l'URL contre la feuille importatrice (`g_css_base`, `g_css_resolve()`),
  applique la requete media et analyse la feuille importee avant la feuille
  importatrice si elle est en cache, sinon l'ajoute a `g_css_links`
  (`GCSS_LINKS` = 3) pour que `gfx_pump_css()` la telecharge. Les `@media`
  (deja lues par `g_media_match()`) s'appliquent donc aussi aux feuilles
  externes et importees. Scripts : `edge-bgimage.py` ajoute `.sides` et
  `.ml` (fragment colore multi-lignes) et garde `bgimg=9` ;
  `edge-libcss.py` sert `/extra.css` importe et attend `media=2/4`,
  `bgimg=4`, `h >= 400`. Limites : modele de boite uniforme sur la largeur
  max des cotes, pas de jointures biseautees, `double` peint en `solid` ;
  cote libcss la feuille importee passe apres l'importatrice ; capture non
  regeneree (pas de QEMU dans l'environnement de redaction).

- 0.1.681 : modele de boite par cote, coins carres en onglet, grille depuis
  les feuilles externes. `wc_browser_box_in` porte `bt/br/bb/bl`, `pt/pr/pb/pl`
  et `box_sizing` ; `block_box()` ajoute padding et bordures horizontaux a
  une largeur explicite en `content-box` (defaut CSS) et les inclut en
  `border-box` (`box-sizing: border-box` lu par `g_apply_decl()` et recopie
  par `g_lcss_apply()`), le contenu commence a `x0 + bl + pl` et
  `y0 + bt + pt` ; `height`/`min-height` suivent le meme modele ; cellules
  de tableau et `g_measure_node()` utilisent les bordures reelles par cote.
  Les coins carres des bordures par cote sont maintenant en onglet :
  `g_emit_borders()` passe les largeurs des cotes voisins dans `off`/`len` du
  `GI_BORDER` et `gf_rrect_side()` coupe le coin le long de la diagonale.
  `display:grid` avec `grid-template-columns: repeat(N, 1fr)` et `gap`
  fonctionne depuis les feuilles externes (parseur maison sur la feuille en
  cache + `display` et `column-gap`/`row-gap` recopies de libcss). Scripts :
  `edge-libcss.py` ajoute `.grid` (trois enfants, `grid=1/3` attendu dans le
  journal), `.bbox` (border-box, padding et bordures par cote) et `.mitre`
  (onglets) ; `edge-bgimage.py` ajoute `.sidebox`, `.cbox`/`.bbox2`
  (content-box contre border-box) et `.miter`, et garde `bgimg=9`. Limites :
  champs et boutons gardent une largeur approchee, pourcentages pris sur la
  largeur du contenant, `double` peint en `solid`, `dashed`/`dotted` sans
  onglet ; capture non regeneree (pas de QEMU dans l'environnement de
  redaction).

- 0.1.683 : lot « vrai navigateur type Edge ».
  - Moteur de mise en page maison complete : `float`/`clear` (flottants
    locaux par bloc dans `g_layout_contents`, lignes et blocs suivants
    retrecis/decalés, `clear` pousse sous le flottant), tableaux avec
    `colspan`/`rowspan` (grille 48x12, occupation `-2`, largeurs/hauteurs de
    rangees recalculees), `min-width`/`max-width` (px et %, clamp dans
    `g_layout_block` et report libcss), `position: fixed`/`sticky` (deja
    presents, conserves), `overflow: auto` avec boites de defilement
    internes (`g_scrolls[8]`, `g_scroll_sy[8]`, clip des items et des zones
    cliquables, molette via `gfx_scroll_at`, ascenseur dessine par
    `gfx_draw_scrollboxes`, journal `browser: scrollbox N scroll=S max=M`),
    `@media` sur la largeur de fenetre (612 px), `:hover` et `:focus`
    (callbacks libcss `lc_node_is_hover`/`lc_node_is_focus` + match maison ;
    `:hover` remonte aux ancetres), `@import` de feuilles locales
    (`g_css_import_add` -> `g_css_links` -> cache/fetch existant), et unites
    `%`, `em`, `rem`, `vw`, `vh` (`g_len_val`, base `g_root_fpx`). Les
    `url()` internes d'images et de fond restent resolus par `resolve_link`.
  - Formulaires reels : modele `g_fields[32]`/`g_forms[8]` dans
    `browser_gfx.c` (types texte, mot de passe, bouton, reset, case a
    cocher, radio, liste deroulante avec options, zone de texte, cache,
    champ cache ; action/methode par formulaire), valeurs conservees entre
    reconstructions du DOM (`g_keep_*`) et remises a zero au changement de
    page (`gfx_new_page_reset`). Saisie clavier (Tab, Espace, Entree),
    clic sur case/radio/liste (menu deroulant `gfx_select_option_at`),
    soumission GET (URL encodee, journal `browser: form <url>`) et POST
    (`application/x-www-form-urlencoded`, espaces `+`, reserves `%XX`,
    journal `browser: post <url> <n> bytes`). Les anciens tableaux
    `field_*` sont synchronises pour le rendu texte de secours. Aucun secret
    (mot de passe) n'est ecrit dans le journal.
  - Navigation : barre d'adresse editable (clic ou Ctrl+L), retour/avant/
    recharger actifs, historique par onglet, titre de page dans l'onglet,
    favoris (Ctrl+D), telechargement des fichiers vers
    `/Telechargements/`.
  - Deux onglets reels (`Ctrl+T`, clic sur l'onglet, `Ctrl+W`) avec titre et
    historique separes ; le modele de formulaire et les boites de defilement
    sont reinitialises proprement au changement de page/onglet.
  - Preuves (ISO 0.1.683, QEMU) : `tools/tests/edge-v2.py` vert
    (`css fixed=1 sticky=1 float=1 clear=1 span=3 minmax=1 import=1
    media=1/2`, `:hover` `hover=6`, scrollbox `scroll=3..9 max=134`,
    `:focus` `focus=4`, GET
    `?src=menu&q=user+test&agree=on&color=red&lang=fr&note=a+b%26c%3Dd`
    valide par le serveur, POST 73 octets valide par le serveur, lien,
    retour, avant, recharger, favori, telechargement 25 octets vers
    `/Telechargements/fichier.txt`, onglet 1 historique Page C -> Page D ->
    retour Page C, onglet 2 Page C independant). Captures
    `captures/edge-v2-css.png`, `edge-v2-scroll.png`, `edge-v2-focus.png`,
    `edge-v2-formget.png`, `edge-v2-formpost.png`, `edge-v2-nav.png`,
    `edge-v2-tabs.png`. `tools/tests/edge-v2-real.py` ouvre
    https://example.com, https://github.com/cameleonnbss/windclone et
    https://fr.wikipedia.org/wiki/Windows_11 en HTTPS avec captures
    `captures/edge-v2-real-{example,github,wikipedia}.png`.
  - Limites restantes : `overflow` seulement `auto` en bloc a hauteur fixe
    (pas `scroll`/`hidden`, pas de defilement horizontal), `float` sans
    `shape-outside` ni flottants traversant plusieurs blocs, `@media` sur la
    largeur logique 612 px (pas de redimensionnement dynamique du canevas),
    pas de `position: sticky` dans les tableaux, `select` sans recherche ni
    `multiple`, pas de validation HTML5, pas de televersement de fichiers,
    polices web et SVG/GIF/BMP/AVIF toujours absents.

- 0.1.698 : placement explicite dans la grille CSS et `calc()` mixte.
  - Grille : `grid-column: 2 / 4`, `grid-column: 3 / span 2`,
    `grid-column-start`/`grid-column-end`, `grid-row: 1 / span 2`,
    `grid-row-start`/`grid-row-end`, `grid-template-areas` (une chaine
    entre guillemets par rangee, un nom par case, `.` pour une case vide)
    et `grid-area: nom` sur les enfants. Les noms de zones sont internes
    par rendu (`g_area_names`, 16 noms) et resolus en lignes dans
    `g_style_for()` contre le modele du parent ; `grid-template-areas`
    fixe aussi le nombre de colonnes quand `grid-template-columns` manque
    (colonnes `1fr` par defaut). Le placement lui-meme est fait par
    `wcl::BrowserLayout::grid_place()` (C ABI `wc_browser_grid_place`) :
    une case explicite garde sa position si elle est libre, se decale vers
    la premiere case libre sinon (elle n'ecrase jamais une voisine), les
    cases automatiques avancent avec un curseur ligne/colonne ; `gap` et
    `row-gap` restent appliques, une case sur plusieurs rangees etire la
    derniere rangee de sa portee. Journal : `gplace=N` (cases placees a la
    main) ajoute en fin de ligne `browser: gfx modern`.
  - `calc()` : `wcl::BrowserLayout::calc_length()` (C ABI
    `wc_browser_calc`) evalue `calc()` avec `+` et `-` entre termes px et %
    (melange autorise : `calc(50% - 20px)` donne 50 % et -20 px) et `*`/`/`
    par un nombre pur. `width`/`height` gardent la part px dans
    `width_cpx`/`height_cpx` (ajoutee a `width_pct`/`height_pct` dans
    `block_box()` et dans le calcul des hauteurs), `margin*` et `padding*`
    gardent une part % resolue contre la largeur du contenant dans
    `g_layout_block()`. Une expression non supportee (unite `em`/`vw`,
    nombres purs additionnes, division par zero, `var()`, parentheses
    imbriquees, multiplication de deux longueurs) laisse `width`/`height`
    en `auto` et `margin`/`padding` a 0 sans casser la page. Compteur
    `calc=N` (boites mises en page avec une valeur calc) en fin de journal.
  - Tests : `tests/cxx/browser_layout_test.cpp` passe a 67 controles (calc :
    melange px/% , +, -, *, /, forms refusees, largeur calc dans
    `block_box()` ; grille : `2 / 4`, `1 / span 2`, remplissage auto,
    collision de deux cases explicites). `tools/tests/edge-libcss.py` ajoute
    `.garea` (zones nommees), `.gplace` (`grid-column: 2 / 4` sur .gp1,
    `grid-row: 1 / span 2` sur .gp2, .gp3 auto), `.calcbox` (quatre
    proprietes en calc mixte) et `.badcalc` (quatre formes refusees) ; il
    attend `grid=3/9 gplace=5 calc=1` en plus de `bgimg=4` et `h >= 400`.
  - Limites : pas de lignes negatives (`-1`), pas de `grid-auto-flow:
    dense`, pas de `grid-template` ni `grid` en raccourci, pas de
    `auto-fit`/`auto-fill`, une zone nommee doit etre un rectangle (les
    cellules d'un meme nom sont prises dans leur boite englobante), pas de
    `minmax()`/`fit-content()` dans `calc()`, `calc()` avec `em`/`rem`/`vw`
    non supporte, la part % des marges et paddings est resolue sur la
    largeur du contenant ; capture `captures/edge-libcss.png` non regeneree
    (pas de QEMU dans l'environnement de redaction).

- 0.1.704 : raccourcis de grille et calcul de taille moderne (issue #100).
  - Raccourcis : `grid-template: 100px 1fr / 1fr 2fr` et `grid: auto-flow
    dense / 1fr 1fr` (aussi `auto-flow`, `row`, `column`, `dense`, et
    `grid-template: "a a" 100px "b b" 50px / 1fr 1fr` avec zones nommees).
    Le decoupage est fait par `wcl::BrowserLayout::grid_shorthand()` (C ABI
    `wc_browser_grid_shorthand`, `struct wc_browser_grid_short` : rangees,
    colonnes, zones entre guillemets, drapeaux `auto_flow`/`dense`) ;
    `g_parse_grid_shorthand()` pousse le resultat dans les analyseurs
    existants (`g_parse_grid_tpl`, `g_parse_rows_tpl`, `g_parse_grid_areas`).
    Les deux raccourcis passent aussi la boite en `display:grid` ; `none`
    efface les pistes. `grid: auto-flow dense / ...` remet les rangees a
    zero (pistes implicites) et pose `grid-auto-flow dense`.
  - `grid-auto-flow: row dense` : `st->gflow_dense` est passe a
    `grid_place(..., dense)` (`wc_browser_grid_place_ex`). Une case sans
    place explicite cherche la premiere case libre depuis le coin haut
    gauche au lieu de suivre le curseur : elle comble un trou laisse par
    une case placee a la main (ou par une case a `span` qui a deborde a la
    rangee suivante), sans jamais chevaucher (table d'occupation 64x8
    inchangee). Compteur `dense=N` (conteneurs en flux dense) ajoute en fin
    de ligne `browser: gfx modern`.
  - `calc()` avec `em` et `rem` : `calc_length_ex(expr, parent_px, font_px,
    root_px)` (C ABI `wc_browser_calc_ex`) resout `em` sur la police du
    noeud (`st->fpx`) et `rem` sur la police du document (`g_root_fpx`,
    `font-size` de `<html>`). `min()`, `max()` et `clamp()` acceptent des
    expressions de longueur et comparent les pourcentages a la largeur du
    contenant ; `width` et `height` gardent l'expression dans un petit pool
    (`g_calc_expr`, champs `width_expr`/`height_expr`) quand elle a besoin
    de cette largeur, et `g_layout_block()` la resout contre `w` (hauteur :
    `GFX_BODY_H`, comme `height_pct`). Les marges/paddings en `calc()`
    comprennent `em`/`rem` et les `min()`/`max()`/`clamp()` sans `%`.
  - Tests : `tests/cxx/browser_layout_test.cpp` passe a 125 controles (em,
    rem, `min()`, `max()`, `clamp()`, largeur resolue, partage des
    raccourcis `grid-template`/`grid`/`none`, flux dense contre flux
    sparse avec verification d'absence de chevauchement).
    `tools/tests/edge-libcss.py` ajoute `.gshort` (`grid-template: 40px 1fr
    / 1fr 2fr`), `.gdense` (`grid: auto-flow dense / 1fr 1fr`), `.emcalc`
    (`calc(100% - 2em)`, `calc(2rem + 4px)`, `font-size:15px`) et `.fncalc`
    (`min(50%, 300px)`, `min(60px, 25%)`) ; il attend `grid=5/15 gplace=5
    calc=3 dense=1` en plus de `bgimg=4` et `h >= 400`.
  - Limites restantes : pas de lignes negatives (`-1`), pas de
    `grid-auto-flow: column` (traite comme `row`), pas de `auto-fit` /
    `auto-fill` / `minmax()` / `fit-content()` en pistes, pas de `dense`
    pour les cases a `grid-row`/`grid-column` partiel, un `span` ne cree
    pas de piste implicite au-dela de 8 colonnes ; `min()`/`max()`/`clamp()`
    ne s'imbriquent pas dans `calc()` ni entre eux, les pourcentages de
    `min()`/`max()`/`clamp()` sur `width` se comparent a la largeur du
    contenant (pas a la boite de bordure) et sur `height` a la hauteur du
    corps de page, `vw`/`vh`/`ch` restent refuses dans `calc()` ; capture
    `captures/edge-libcss.png` non regeneree (pas de QEMU dans
    l'environnement de redaction).


- 0.1.711 : decodeurs SVG, GIF et BMP et images plus grandes.
  - `src/user/gif.h` (LZW, palette locale/globale, transparence,
    entrelacement, premiere image), `src/user/bmp.h` (24/32 bits `BI_RGB`)
    et `src/user/svg.h` (sous-ensemble statique fixed-point 16.16 : viewBox,
    `<g>` matrix/translate/scale/rotate, chemins M/L/H/V/C/S/Q/T/A/Z, rect
    arrondi, circle, ellipse, polyline, polygon, line, remplissages,
    opacites, evenodd, degrades approximants) branches dans
    `jpeg_decode_ex()` derriere `JPEG_WITH_IMAGES`
    (`src/browser/browser.c`). Les logos Wikipedia (Wikimedia, MediaWiki,
    wordmark, tagline) ne tombent plus en carre blanc.
  - Plafonds d'image leves : `BR_IMG_FILE_MAX` 64 -> 256 Kio, `WEBP_ARENA`
    2 -> 3 Mio (les WebP au-dela de 480x300 se decodent) et 24 images
    chargees par page au lieu de 12 (`g_img_loads`, `browser_gfx_ui.c`).

- 0.1.712 : DOM JavaScript de 8 192 noeuds avec arene de chaines.
  - `JS_NODE_MAX` 4 096 -> 8 192 noeuds (Wikipedia en demande pres de
    6 900 : le HTML n'est plus tronque et les scripts voient la fin de
    l'article).
  - `struct js_node` : `attrs[200]`/`text[512]` ne sont plus une union de
    512 octets par noeud mais un offset de 4 octets dans une arene partagee
    `js_str` de 1,125 Mio (`jstr`, `jstr_set_n`, `jstr_append_n`,
    `jstr_copy`, remise a zero a chaque page). Le noeud passe de 688 a
    180 octets ; les bornes par chaine restent `JS_ATTR_MAX` 200 et
    `JS_TEXT_MAX` 512.
  - Binaire `browser` : dec 66 520 302 octets (texte 2 473 302, donnees
    44 912, bss 64 002 088) apres les ajouts CSS de 0.1.713, soit 16 370
    pages image+TLS+pile pour 16 392 autorisees : le DOM double sans
    depasser le plafond ELF de 64 Mio.

- 0.1.713 : polices web, `visibility:hidden` et `url()` libcss.
  - `@font-face` : `GFONTFACE_MAX` 8 familles gardees dans `g_fontfaces`
    (famille, URL) par `g_css_fontface_parse()` ; `gfx_pump_fonts()`
    (appelee dans la boucle de `browser.c` apres `gfx_pump_css()`) telecharge
    le fichier et reconnait TTF/OTF/WOFF/WOFF2 (journal `gfx: font ok
    ttf 124 /font.ttf`). Les glyphes restent ceux des polices bitmap
    integrees.
  - `visibility:hidden/collapse` : `g_style.vis_hidden` herite, branche
    `visibility` dans `g_apply_decl()`, bridge `css_computed_visibility()`
    dans libcss ; `g_style_for()` passe le noeud en `display:none`. Les
    menus deroulants Wikipedia (Vector 2022) ne s'affichent plus.
  - `lc_resolve()` (`browser_libcss.inc`) resout les `url()` relatives
    (absolues http(s)/data/about gardees, `lwc_intern_string`) au lieu de
    renvoyer `CSS_INVALID`.
  - La grille sur toutes les feuilles externes, `background-image` et
    `@import` etaient deja sur main (0.1.666-0.704) et restent en place.
  - Preuves (ISO 0.1.713, QEMU) : `edgecss` vert (`flex=1/6 grid=1/6
    media=1/2 fixed=1 sticky=1 shadow=6 fontface=1`, `css=libcss sheets=3
    nodes=22 arena=283024`), `browserjs` vert (`scripts=3 ok=2 erreurs=1`,
    DOM mute visible, XHR local, script externe port 8081, async fetch, gzip
    600K, deflate), `tabs`, `dlprogress`, `edgenav` verts, `youtubeplay`
    vert (flux complet, `vidplay: stream final`), `realweb` vert (GitHub,
    Google -> DuckDuckGo, YouTube, lecture video, Wikipedia).

- Ce qui reste : polices web reconnues et telechargees mais pas rasterisees
  (glyphes bitmap integres, WOFF/WOFF2 non decompresses) ; `visibility:hidden`
  traite comme `display:none` (un enfant `visibility:visible` sous un parent
  masque ne reapparait pas) ; libcss selectionne les 1 024 premiers elements
  (repli sur le parseur maison au-dela) ; la feuille Vector 2022 de Wikipedia
  reste dense dans la fenetre de 612 px (media queries fines) ; SVG limite au
  sous-ensemble statique (pas de `<text>`, clipPath, filtres ni CSS interne) ;
  GIF premiere image seulement ; pas d'AVIF ; transforms au-dela de 2 Mio et
  scripts au-dela de 7 Mio limites. Sur Wikipedia (main 0.1.708+), le rendu
  avec la feuille complete `load.php` place le menu Vector 2022 sur le premier
  ecran et le reste du document plus bas : dans `realweb`, la molette
  n'atteint pas la page (`wikipedia_scroll=0`) et les captures
  `web-wikipedia-sommaire.png` / `web-wikipedia-article.png` restent celles
  de 0.1.656.

- 0.1.714 : mise en page des pages reelles (issue #100).
  - Pistes de grille : `minmax(min, max)` (min `auto`/px/%, max
    `auto`/fr/px/%) et `fit-content(px)` (piste plafonnee a px, minimum
    auto) dans `grid-template-columns` et `grid-template-rows`. Le modele de
    piste est analyse et dimensionne par `wcl::BrowserLayout::tracks_parse()`,
    `tracks_ncol()` et `tracks_size()` (C ABI `wc_browser_tracks_parse`,
    `wc_browser_tracks_ncol`, `wc_browser_tracks_size`, `struct
    wc_browser_tracks` : par piste `mink`/`minv`, `maxk`/`maxv`, drapeaux
    `fit` et `mm`, genres 0 px, 1 %, 2 fr, 3 auto) ; `g_parse_grid_tpl()` et
    `g_parse_rows_tpl()` n'ont plus leur propre analyseur. Colonnes : une
    piste `minmax(240px, 1fr)` demarre a 240 px et recoit sa part de
    l'espace libre ; `minmax(px, px)` vaut le max quand il y a la place et se
    retracte vers le min quand le contenant est trop etroit ; les rangees
    sont bornees a `[min, max]` (`fit-content(px)` plafonne la hauteur au
    contenu).
  - `repeat(auto-fill, <piste>)` et `repeat(auto-fit, <piste>)` : le nombre
    de pistes vient de la largeur disponible, `(largeur + gap) / (min +
    gap)`, plafonne a 8 colonnes. `auto-fit` replie les pistes repetees
    qu'aucune case n'occupe (largeur 0, pas de gap) apres le placement ; les
    autres pistes `fr` prennent alors toute la place.
  - Texte long : `line-height` sans unite (`1.6`) et en `%` (facteurs de la
    police du noeud, aussi par libcss `CSS_LINE_HEIGHT_NUMBER` et
    pourcentage), `text-indent` (px/%), `word-spacing`, `letter-spacing`
    (mesure et dessin, glyphe par glyphe), `white-space:
    pre-wrap|nowrap|pre-line` (`pre-wrap` garde espaces et retours et replie
    a la largeur, `nowrap` ne replie jamais, `pre-line` replie et garde les
    retours), `overflow-wrap: break-word` (coupe les mots trop longs ;
    `normal` les laisse deborder ; `break-word` reste le defaut du moteur).
  - `max-width`/`min-width` : le bornage ne depasse plus la largeur du
    contenant. `aspect-ratio: W / H` derive la hauteur de la largeur (ou la
    largeur d'une hauteur fixe), plafonne a la hauteur de page et a la
    largeur utile, sur les blocs et les images. `box-sizing: border-box` est
    le defaut du moteur (padding et bordures compris dans une largeur
    explicite) ; `content-box` reste possible.
  - Journal : `... tracks=T autofit=A text=X aspect=R bbox=B` ajoute apres
    `dense=`.
  - Tests : `tests/cxx/browser_layout_test.cpp` passe a 174 controles
    (analyse `minmax()`/`fit-content()`/`repeat(auto-fill|auto-fit)`, nombre
    de colonnes, partage `fr`, retraction, repli `auto-fit`, pourcentages,
    colonnes forcees). Scenario QEMU `tools/tests/edge-blog.py` : page de blog
    longue servie en local (colonne de texte, galerie `auto-fit`, `auto-fill`,
    `fit-content`/`minmax`, `aspect-ratio`, `min-width: 900px`), attend
    `grid=4/10 tracks=4 autofit=3 text>=4 aspect>=1 bbox>=2 h>=1000`, captures
    `captures/edge-blog-<tag>-top.png` et `-gallery.png` (tag `before` sur
    l'ISO 0.1.710 pour la comparaison avant/apres).
  - Limites restantes : pas de lignes negatives (`-1`), pas de
    `grid-auto-flow: column`, `auto-fill`/`auto-fit` seulement en
    `grid-template-columns` et dans la limite de 8 colonnes, un min en `fr`
    dans `minmax()` est traite comme `auto`, `fit-content()` plafonne a px
    sans mesurer le contenu (`max-content`), les pistes `auto` valent 0
    quand une piste `fr` existe, `letter-spacing`/`word-spacing` ne
    s'appliquent pas aux marqueurs de liste ni aux champs de formulaire,
    `white-space: pre` replie encore les lignes trop longues (contrairement
    a CSS), `aspect-ratio` ne s'applique pas aux cellules de tableau,
    `overflow-wrap: anywhere` vaut `break-word` ; `edge-blog.py` et
    `edge-layout2.py` ont ete rejoues sur l'ISO 0.1.746 (QEMU portable) et
    les captures reelles sont dans `captures/`.

## Mise en page, suite (0.1.721)

- `grid-auto-flow: column` et `column dense` : les cases auto remplissent une
  colonne de haut en bas (autant de lignes que `grid-template-rows`, les
  colonnes suivantes sont implicites en `1fr`), puis passent a la droite ;
  `column dense` remplit d'abord le premier trou en balayant colonnes puis
  lignes. La hauteur d'une ligne implicite est celle de son contenu ; un
  element qui s'etend sur plusieurs lignes agrandit la derniere ligne de sa
  portee. `grid: auto-flow column [dense] / ...` passe par le meme chemin.
- `grid-template-areas` imbriquees : une grille placee dans une autre grille
  garde son propre modele d'aires ; `grid-area: nom` se resout sur la grille
  parente directe a chaque niveau (grille externe -> grille interne -> case
  nommee), et le pool de noms par frame passe a 64.
- `gap` en `%` : `gap: 2% 4%` (ligne puis colonne), `row-gap: 2%`,
  `column-gap: 4%` sont resolus contre la largeur utile du conteneur (la
  ligne aussi, faute de hauteur definie dans le moteur) et s'ajoutent a une
  eventuelle part px. En flexbox, `column-gap` espace les elements sur l'axe
  de ligne et entre les lignes repliees, `row-gap` espace les elements en
  `flex-direction: column`.
- Unites de fenetre dans `calc()`, `min()`, `max()` et `clamp()` : `vw` et
  `vh` contre la fenetre du navigateur (612 px de large), `vmin`/`vmax`
  contre la plus petite/plus grande dimension, `ch` = 3/5 em et `ex` = 1/2 em
  (approximations de la police du noeud) ; chaque unite se combine avec
  `px` et `%` dans une expression et les fonctions comparantes. `vmin`,
  `vmax`, `ch` et `ex` marchent aussi hors `calc()`.
- Pistes en lignes : `repeat(auto-fill|auto-fit, <piste>)` fonctionne dans
  `grid-template-rows` aussi bien que dans les colonnes ; le nombre de
  lignes vient de la hauteur explicite (`height` px ou %) et du minimum de
  la piste repetee ; sous `auto-fit`, une ligne repetee sans aucun element
  se replie (hauteur 0, pas de gap). Les pistes `fr` en ligne partagent la
  hauteur explicite du conteneur quand elle existe, sinon suivent le contenu.
- `fit-content(px)` : ne prend plus toujours son plafond ; la colonne epouse
  la largeur du texte de son contenu et reste bornee par le plafond (la
  largeur preferee est estimee sur le texte du sous-arbre, pas sur une mise
  en page multi-lignes mesuree). Meme regle en ligne, sur la hauteur du
  contenu.
- Journal : apres `bbox=` s'ajoutent `gcol= rowfit= gappct= vunits=`.
- Tests : `browser_layout_test.cpp` passe a 222 controles (unites de
  fenetre combines avec px/%, `min()`/`max()`/`clamp()` a unites mixtes,
  placement en colonnes discret et dense, `grid` shorthand `auto-flow
  column`, plafond `fit-content`, pistes `auto-fill`/`auto-fit` en lignes).
  Scenario QEMU `tools/tests/edge-layout2.py` : page servie en local (grille
  en colonnes et colonnes denses, grille imbriquee a aires nommees, `gap` en
  `%` en grille et en flex, `vw`/`vh`/`vmin`/`vmax`/`ch`/`ex` dans
  `calc()`/`min()`/`clamp()`, lignes `auto-fill`/`auto-fit` et
  `fit-content`), attend `gcol>=2 rowfit>=2 gappct>=2 vunits>=4 bbox>=1
  h>=700`, captures `captures/edge-layout2-<tag>-top.png` et `-mid.png`.
- Limites restantes : pas de lignes/colonnes negatives, 8 pistes au plus par
  axe, un minimum en `fr` dans `minmax()` vaut `auto`, `fit-content()`
  estime le contenu par la largeur du texte (plafond px seulement, pas de
  `fit-content(< longueur >)` en `%` de contenu), `gap` en `%` de ligne
  utilise la largeur du conteneur, les unites `ch`/`ex` sont approximatives
  (3/5 et 1/2 em), `auto-fit` en lignes exige une hauteur explicite pour
  compter plus d'une ligne repetee, les pistes `auto` valent leur contenu
  mais pas le reste de l'espace libre ; `edge-layout2.py` et les captures
  n'ont pas ete rejoues (pas de QEMU dans l'environnement de redaction).


## Defilement des pages (0.1.726)

- La molette est routée vers la **fenêtre visible la plus haute sous le
  pointeur** (ordre de z de `order[]`), plus seulement d'après le rectangle
  d'une fenêtre fixe. Le terminal (ou Photos, Explorateur, Bloc-notes) placé
  derrière la fenêtre du navigateur consommait auparavant la molette dès que
  le pointeur tombait dans leur rectangle : sur Wikipédia, la fenêtre du
  navigateur recouvre le terminal et `wikipedia_scroll` restait à 0.
- Chaque type de fenêtre garde son traitement : WinCraft (si focalisé),
  terminal (scrollback), Photos, Bloc-notes (Ctrl + molette si focalisé),
  Explorateur (les deux instances via `ex_inst`), programme (`WIN_PROGRAM`
  avec `pid > 0`, cumul dans `prog_wheel_pending`).
- Verification : sonde QEMU sur `fr.wikipedia.org/wiki/Windows_11` sans
  deplacer le pointeur (au centre, sur le navigateur) : la molette arrive
  apres le rendu complet (`browser: wheel delta=18 down scroll=108`), puis
  `delta=28 down scroll=276`.

## `visibility:hidden` en mise en page (0.1.727)

- `visibility:hidden` (et `collapse`) reste traite comme `display:none` pour
  la mise en page : le noeud ne reserve plus de place, ne peint rien et ses
  descendants ne sont pas visites.
- Le bridge libcss ne touche plus `vis_hidden` : `css_select_style()` ne
  recoit pas l'attribut `style` inline, donc son `VISIBLE` calcule effacait
  un `visibility:hidden` inline (un `<div style="visibility:hidden">` restait
  visible). `visibility` est desormais resolu par la cascade maison, qui voit
  les feuilles, les regles et l'attribut `style`.
- L'attribut `style` inline est re-applique apres `g_lcss_apply()` : un
  `display:none` ou `visibility:hidden` inline garde la priorite sur les
  valeurs calculees par libcss (qui ignore aussi l'inline pour `display`).
- Verification : page locale avec trois barres vertes de 40 px separees par
  un bloc `.hid{visibility:hidden;height:120px}` (feuille), un bloc
  `style="visibility:hidden"` avec enfant bleu de 90 px et un bloc
  `style="display:none"` de 50 px : les trois barres sont contigues, aucun
  bloc masque n'apparait (capture `/tmp/pvis.png`).

## Libcss sans plafond de 1 024 elements (0.1.728)

- `LCSS_MAX_NODES` passe de 1 024 a `GD_MAX` (12 288) : tous les elements du
  DOM sont selectionnes par libcss (Wikipedia : `nodes=3536` au lieu de
  `nodes=1024`).
- `libcss_port.c` : l'arene de 4,5 Mio en BSS (allocateur bump dont `free()`
  ne rendait rien) est remplacee par une zone anonyme `mmap` de 16 Mio avec
  un vrai allocateur first-fit (liste de blocs libres, fusion des voisins,
  `free()`/`realloc()` effectifs). Le pic mesure sur Wikipedia est de
  2,5 Mio (`arena=2506544`) pour 3 536 elements, contre 4,45 Mio pour
  1 024 elements avec l'ancien bump.
- Les tableaux de cache par noeud (`lcss_styles`, `lcss_res`,
  `lcss_composed`) ne sont plus des tableaux statiques de 1 024 entrees :
  ils sont alloues dans l'arene pour `gd_n` noeuds a chaque rendu. Le DOM
  peut donc grandir jusqu'a `GD_MAX` sans cout BSS.
- `g_lcss_style()` detruit le `css_select_results` brut des que le style
  compose est obtenu (le style compose est autonome) ; seuls les styles non
  composes (racine) gardent leur resultat jusqu'a la fin du rendu.
- Bilan ELF : `dec` 61 806 366 octets (texte 2 493 958, donnees 44 920, bss
  59 267 488) au lieu de 66 540 478 : 4,7 Mio de BSS liberes, 1 165 pages
  ELF disponibles sous le plafond de 16 392.
- Verification : page locale de 1 100 `<div></div>` vides suivis d'un bloc
  `.late` style par feuille (`nodes=1104`, `items=5`, `arena=534736`, texte
  « bloc tardif » rendu) ; Wikipedia en QEMU : `css=libcss sheets=5
  nodes=3536 items=6481 h=13336`, molette `delta=30 down scroll=180`.

## Images directes : message clair pour SVG, GIF et AVIF (0.1.729)

- Naviguer directement vers un fichier image ne renvoie plus une page vide :
  `image_body_kind()` classe le corps (magic GIF87a/GIF89a, marque `avif`/`avis`
  du `ftyp` ISO-BMFF, `<svg>` apres BOM, declaration XML, commentaires et
  `<!DOCTYPE svg>`).
- SVG : page « Image SVG : rendu statique seulement » qui explique la limite
  (formes, traits, chemins et couleurs de base affiches ; animations, texte
  `<text>`, clipPath, filtres et CSS interne non pris en charge) et affiche
  l'image via `<img src="URL">` (decodeur SVG statique existant).
- GIF : page « Image GIF : premiere image » avec l'image via `<img>` ; seule la
  premiere image est decodee, l'animation n'est pas jouee.
- AVIF : page « Image AVIF non prise en charge » (AV1 dans un conteneur ISO
  non decode), le fichier est enregistre dans `/Telechargements` et un lien
  « Adresse de l'image » reste disponible. Les JPEG/PNG/BMP/GIF/WebP continues
  gardent le telechargement existant.
- Journal : `browser: image notice svg|gif|avif URL`, titre de page explicite,
  puis `gfx: image ok 160x80` pour l'apercu SVG/GIF.
- Verification QEMU sur trois URL locales (`/dessin.svg`, `/anim.gif`,
  `/photo.avif`) : les trois pages s'affichent avec leur titre et leur texte
  (captures `/tmp/pimg-svg.png`, `/tmp/pimg-avif.png`), l'apercu SVG 160x80 est
  decode, l'AVIF est sauvegarde (88 octets).

## Polices libres vectorielles et @font-face (0.1.733)

- Le texte des pages n'utilise plus une police bitmap unique : un moteur
  TrueType entier (`src/browser/render/browser_fonts.inc`, point fixe 16.16
  sans flottant) lit `cmap` (formats 4 et 12), `head`, `hhea`, `maxp`, `hmtx`,
  `loca` et `glyf` (contours simples et composites), aplatit les courbes
  quadratiques, remplit en winding non nul avec 4 sous-lignes verticales et
  couverture horizontale exacte, et met en cache les glyphes (2 048 entrées,
  ~7 Mio de bitmaps) dans une zone anonyme `mmap` de 16 Mio.
- Trois familles libres sont embarquees dans l'initrd sous
  `/usr/share/fonts/windclone/` par `tools/build/mkinitrd.sh` :
  Selawik (`sans-serif`, regular, gras et italique synthetiques),
  Crimson Text regular/bold/italic (`serif`, vrais gras et vrais italiques)
  et JetBrains Mono (`monospace`). Licences dans `docs/CREDITS.md` et
  `resources/fonts/CRIMSONTEXT-OFL.txt` (SIL OFL 1.1).
- Correspondance CSS : `sans-serif`/`system-ui`/Arial/Helvetica/Segoe UI... ->
  Selawik ; `serif`/Georgia/Times/Cambria... -> Crimson Text ;
  `monospace`/Courier/Consolas/Menlo... -> JetBrains Mono ; les familles
  declarees par `@font-face` sont reconnues en priorite (noms avant la
  generique, comme libcss les conserve).
- `@font-face` : `gfx_pump_fonts()` telecharge le fichier, reconnait TTF,
  OTF, WOFF et WOFF2, puis `gf_dyn_register()` charge les TTF directement et
  convertit les WOFF 1.0 en sfnt (tables zlib decompressees par
  `inflate_bytes()`), avant de relancer le rendu. **OTF (CFF) et WOFF2
  (Brotli) ne sont pas decodes** : la famille retombe sur la police bitmap
  existante et le journal indique `bitmap` (`gfx: font ok woff ... vector`
  quand le decodage reussit). Les faces integrees servent de repli si un
  fichier est absent ou invalide (`browser: police illisible|invalide ...`).
- Verification QEMU : page locale avec Selawik 17 px, Crimson Text 24 px
  (gras + italique), JetBrains Mono 14 px, `@font-face` TTF (Selawik via
  HTTP) et `@font-face` WOFF (JetBrains Mono converti) : chaque ligne a sa
  police, `gfx: font ok ttf ... vector` et `gfx: font ok woff ... vector`
  (capture `/tmp/pfonts.png`) ; Wikipedia fr « Windows 11 » s'affiche en
  Crimson Text, `nodes=3536`, molette `delta=30 down scroll=180`, hauteur
  13 318 px ; `tools/tests/edge-libcss.py` passe (styles, grilles, images et
  `.mono` conserves) ; ELF navigateur : `dec` 61 862 110 octets (bss
  59 297 728), soit encore ~4,7 Mio sous le plafond.

## Mise en page, suite (0.1.746)

- `repeat(auto-fill, minmax(...))` : `tr_repeat_count` deduit d'abord les
  pistes explicites et les gaps de la largeur, puis compte les pistes
  repetees jusqu'a 8 ; `tr_track_min` donne le plancher de `minmax(min, max)`
  (un `minmax(auto, Npx)` utilise `Npx` comme minimum). Sous `auto-fill` les
  pistes repetees restent en place meme sans element (contrairement a
  `auto-fit` qui les replie) ; compteur `fill=` distinct de `autofit=`.
- `align-items` / `justify-items` / `place-items` et `align-self` /
  `justify-self` / `place-self` (`start`, `center`, `end`, `stretch`,
  `normal`) sur les elements de grille et de flex : valeurs `GFA_*`
  (`justify-items` par defaut `stretch`, `align-self` herite de
  `align-items` du conteneur). En grille, `justify-self` fixe la largeur et
  le decalage horizontal de la case, `align-self` le decalage vertical dans
  la rangee ; en flex, `justify-self`/`justify-items` decalent l'element sur
  l'axe principal (ligne ou colonne) et `align-self` sur l'axe transversal.
  Compteur `align=`.
- `gap`, `row-gap`, `column-gap` en `em` et `rem` (plafond porte a 240 px)
  en plus de px et `%`, en grille et en flex, avec `row-gap` et `column-gap`
  separes.
- `aspect-ratio` sur les blocs et sur les `<img>` : un bloc de largeur
  definie prend la hauteur `largeur / ratio` (padding et bordure compris) ;
  une `<img>` de largeur explicite et sans hauteur prend
  `largeur / ratio`, une image sans largeur ni hauteur est dimensionnee par
  le ratio dans la largeur disponible. Compteur `aspect=`.
- `overflow: auto` : barres de defilement internes dessinees dans les
  boites (piste et pouce), molette sur la boite sous le pointeur, clic sur
  la piste (page haut/bas), glisser du pouce, et clavier sur la derniere
  boite touchee (Page haut/bas, fleches, Debut/Fin). Chaque mouvement ecrit
  `browser: scrollbox N scroll=S max=M [key|page|drag]` ; les compteurs
  `scrollkey=` et `scrolldrag=` sont joints a la ligne `gfx modern`.
  Scenario QEMU `tools/tests/edge-css3.py` (port 8084, `scroll=2 fill=1
  align=10 aspect=5`, captures `captures/edge-css3-{top,scroll,align,bottom}.png`).
- Limites : `auto-fill`/`auto-fit` compte encore jusqu'a 8 pistes, pas de
  pourcentage dans `row-gap` de flex colonne au-dela du comportement 0.1.721,
  pas de defilement horizontal des boites `overflow: auto`, pas d'inertie
  ni de barres de defilement internes des iframes (cadre rogne).

## Lot navigateur 0.1.780

- **AVIF reel (0.1.780)** : les images `.avif` sont decodees par dav1d 1.5.0
  vendorise (`vendor/dav1d/`, BSD-2-Clause, credit `docs/CREDITS.md` et
  `NOTICE.md`) via `src/browser/avif/avif_decode.c` ; conteneur ISOBMFF,
  flux AV1, conversion YUV vers RGB, arene `mmap` de 6 Mio. Journal
  `gfx: image ok 64x48 .../pic.avif` ; scenario
  `tools/tests/navigateur-lot2.py`, capture `captures/navigateur-lot2-1-avif.png`.
- **Proxy HTTPS CONNECT (0.1.780)** : une URL `https://` passe desormais par
  un proxy HTTP avec `CONNECT hote:port HTTP/1.1` puis le handshake TLS
  BearSSL reste fait de bout en bout avec verification du certificat et du
  nom d'hote (`tls: proxy CONNECT ...`, `tls: proxy CONNECT established 200`,
  `tls: client hello sent`). `curl` accepte donc `--proxy http://...` et
  `HTTP_PROXY` pour `http://` (cible absolue) comme pour `https://` (tunnel
  CONNECT, `-k` pour un certificat auto-signe), journal
  `shell: curl url=https://... proxy=...`; scenario `cmd-test.py lot17d`
  (serveur proxy avec vrai `do_CONNECT`).
- **HTTP/2** : etat 0.1.780 (non implemente). Voir le lot 0.1.844 ci-dessous :
  le navigateur utilise maintenant un vrai HTTP/2 sur TLS (ALPN h2, trames
  binaires, HPACK), `curl --http2` garde son repli HTTP/1.1 explicite
  (`shell: curl http2 unsupported - using HTTP/1.1`).
- **Favoris editables (0.1.780)** : `about:favoris` affiche une ligne par
  favori avec boutons `[<] [>] [R] [X]` (zones cliquables) et clavier
  (fleches haut/bas pour selectionner, `R` renommer avec saisie en ligne,
  `X`/Suppr supprimer, `[`/`]` deplacer, Entree/1..8 ouvrir). Journal
  `browser: favorites page open N`, `browser: favorite rename URL -> titre`,
  `browser: favorite move A -> B`, `browser: favorite remove URL` ; etat
  sauvegarde dans `/browser.ini` (`[bookmarks]`).
- **Historique avec recherche (0.1.780)** : `about:historique` contient un
  formulaire `action="about:historique"` champ `q` ; `about:historique?q=...`
  filtre titres et URL sans tenir compte de la casse, affiche
  `Resultats pour '...'` ou `Aucun resultat.` et journalise
  `browser: history page N` puis `browser: history search q shown=M`.
- **Session et onglet ferme (0.1.780)** : la session `[session]` de
  `/browser.ini` est restauree au lancement de `browser` sans URL (onglet
  actif recharge, autres onglets en arriere-plan, journal
  `browser: tab restore URL`, `browser: tab background N/M`,
  `browser: tab loaded N/M titre`) ; `Ctrl+Shift+T` rouvre le dernier onglet
  ferme avec son historique (`browser: tab reopen URL`,
  `browser: tab reopen history=P/N`) et sauvegarde la session.
- **Telechargements** : barre de progression, pourcentage et vitesse reels
  dans la barre d'etat (`browser: download progress N% V o/s fichier`),
  Annuler supprime le partiel ; conserve et rejoue par le scenario
  `dlprogress` (`captures/dlprogress*.png`).
- **RAM et tampons fixes (0.1.780)** : page HTML, JavaScript, Gumbo, Duktape,
  WebP et vidbuffers passent par des allocations `mmap` a la demande
  (`src/user/wcbig.h`), l'arene dav1d est une `mmap` de 6 Mio remise a zero
  par image ; `size build/browser` mesure environ 35,9 Mio dont 31,4 Mio de
  bss, sous la limite de 72 Mio de RAM par processus du noyau (carte memoire
  reelle depuis 0.1.770). Limite : le navigateur reste monotache et le
  rendu moderne garde ses pools DOM/CSS dimensionnes pour une page de
  ~400 Kio.

## Mise en page CSS des pages reelles (0.1.789)

- `flex-wrap: wrap` reel : les elements sont repartis sur plusieurs lignes
  (ou plusieurs colonnes avec `flex-direction: column` et une hauteur fixe)
  par `wc_browser_flex_lines` ; `flex-grow` s'applique ligne par ligne.
- `align-content` (`flex-start`, `flex-end`, `center`, `space-between`,
  `space-around`, `space-evenly`, `stretch`) repartit l'espace libre en
  travers sur les lignes par `wc_browser_align_content`. Compteurs
  `flexline=` et `aligncont=` dans le journal `gfx modern`.
- `position: sticky` : decalage `top` et decalage `left` (l'element colle au
  bord gauche de la page ou de la boite a defilement, et s'arrete au bord
  droit de son bloc conteneur). La boite conteneur (bloc parent ou tableau)
  borne le sticky en bas et a droite ; un frere suivant ne coupe plus le
  conteneur. Compteur `stickyleft=` et `sticky=` existant.
- `z-index` : les elements positionnes (`relative`, `absolute`, `fixed`,
  `sticky`) sont tries par `wc_browser_stacking_cmp` (z-index puis ordre du
  document). Un z-index negatif est ramene a 0 : la couche reste au-dessus
  du fond de page et derriere les elements positionnes suivants.
- Media queries : `min-width`/`max-width`/`width`, `min-height`/`max-height`/
  `height` en `px`, `em` et `rem` (base = police racine du document), plus
  `orientation`, `prefers-*`, `hover`/`pointer`, listes avec virgules,
  `and`, `not`. Les regles `@media` sont evaluees par le parseur maison
  (`wc_browser_media_eval`, teste dans `browser_layout`) ; elles sont
  retirees des feuilles libcss (qui appliquait les blocs sans regarder le
  viewport) puis re-appliquees apres le pont libcss, avant le style inline.
- Cascade : a specificite egale la derniere regle gagne
  (`wc_browser_cascade_cmp`), y compris pour les regles dynamiques
  (`:valid`, `:invalid`, `:required`, `:optional`) qui sont desormais triees
  comme les autres.
- `srcset` + `sizes` : `wc_browser_srcset_pick` evalue `sizes` (conditions
  media et longueurs `vw`/`px`/`em`), puis choisit le plus petit candidat
  `w` qui couvre la largeur d'emplacement (ou le plus grand), ou le
  candidat `x` adapte. `sizes` est optionnel (`100vw` par defaut) ; `src`
  reste le repli. Compteur `srcset=`.
- `object-fit` : `fill`, `cover` (recadrage centre dans la boucle de
  peinture), `contain`, `scale-down`, `none`, sur `<img>` en ligne et en
  bloc, via `wc_browser_fit_rect`. Compteur `objfit=`.
- Tableaux : `table-layout: fixed` (largeurs explicites `px`/`%` des
  cellules ou attribut HTML `width`, le reste partage a egalite),
  `colspan`/`rowspan` conserves, `table-layout: auto` repartit selon le
  poids du contenu (`wc_browser_table_cols`). Compteur `tablefix=`.
- Limites : les contextes d'empilement ne sont pas isoles (un enfant avec
  z-index ne depasse pas le z-index de son parent positionne) ; le
  `z-index` negatif est traite comme 0 ; `sticky` ne s'applique qu'au `top`
  et au `left` (pas de `bottom`/`right`) ; `srcset` ne fait pas de rechargement
  sur redimensionnement de fenetre ; `table-layout: fixed` ne lit pas
  `<colgroup>`.
- Test `tools/tests/edge-css4.py` (QEMU, port 8085) : page `css4.html` avec
  wrap + space-between, wrap en colonne, cascade, media px/em, sticky
  top/left, z-index, srcset, object-fit, tableaux ; journal attendu
  `media=1/2 flexline=2 aligncont=2 stickyleft=1 srcset=2 tablefix=1` et
  `objfit=3`. Captures : `captures/edge-css4-{top,css,fit,mid,bottom}.png`.
## Lot navigateur 0.1.791 : solidite, navigation, fluidite, Google

### 1. Solidite : page degradee, navigateur vivant

- Compteurs de sante de page dans le moteur gfx (`browser_gfx.c`) :
  `g_css_err_n` (profondeur `@media`/`@supports` depassee, commentaire ou
  bloc non ferme hors fin d'une feuille externe tronquee a 32 Kio, echec
  libcss), `g_img_fail_n` (reseau, corps vide, decodeur
  en echec) et `br_js_error_count()` (erreur de syntaxe, exception, recursion,
  boucle infinie coupee par le delai de page, erreurs de timer/live).
  Reinitialises a chaque `load_fetched()`.
- Journal : `gfx: image echec <reseau|vide|illisible> <url>` (une ligne par
  image en echec) et `browser: page degradee js=N css=N img=N` (une ligne a
  chaque changement du total).
- Note discrete : petite pastille ambre « N alerte(s) » en bas a droite de
  la zone de page (dessinee dans `gfx_present`). Le texte et les images
  valides restent affiches ; rien d'autre ne bouge.
- Sondes QEMU (ISO 0.1.791, serveur local) :
  - `jsbad.html` (throw, recursion infinie, boucle infinie, erreur de
    syntaxe) : titre « Page JS cassee », `js: scripts=4 ok=0 erreurs=4
    time=8110ms`, `browser: page degradee js=4 css=0 img=0`, pastille
    « 4 alertes » ; la navigation suivante (`page1.html`) aboutit.
  - `cssbad.html` (`@media` imbriques et non fermes, commentaire ouvert,
    4 000 regles tronquees) : titre « CSS absurde »,
    `browser: page degradee js=0 css=2 img=0`, pastille « 2 alertes »,
    texte lisible.
  - `imgbad.html` (404 + faux PNG) : `gfx: image echec vide .../absente.png`,
    `gfx: image echec illisible .../notimage.png`,
    `browser: page degradee js=0 css=0 img=2`, pastille   « 2 alertes »,
    texte apres les images affiche.
- WebP : l'arene `WEBP_ARENA` passe de 4 a 6 Mio (`src/user/webp.h`).
  Avec le `srcset` de 0.1.789, Wikipedia choisit la vignette 960x600
  (3,3 Mio pour le decodeur + 1,7 Mio pour la copie RGB24) ; a 4 Mio elle
  etait marquee `illisible`, a 6 Mio elle s'affiche (20 images ok, 0 echec
  sur Wikipedia en 0.1.791).
- Limite : un `wc_port_fatal` interne de Duktape (etat de tas corrompu)
  appelle encore `wc_exit(1)` ; aucun des cas ci-dessus ne le declenche, les
  scripts etant encadres par `duk_pcall` et le delai de page.

### 2. Onglets et navigation

- Onglets, historique et rechargement existaient deja ; verifies en QEMU sur
  0.1.791 : fleche gauche -> `browser: back .../page2.html`, fleche droite ->
  `browser: forward .../page3.html`, `r` -> `browser: reload .../page3.html`,
  `Ctrl+T` -> `browser: tab new 2/2`, `Ctrl+Tab` -> `tab switch 1/2` puis
  `2/2`, `Ctrl+W` -> `browser: tab close`.
- Barre d'adresse : `10.0.2.2:8080/page2.html` (sans `http://`) donne
  `browser: navigate http://10.0.2.2:8080/page2.html`.
- Recherche simple : `address_is_search()` dans `browser.c` reconnait un mot
  ou une phrase (espace, pas de schema, pas de point/colonnes, pas de chemin
  commencant par `/`) ; `google_ddg_url()` (deja present) construit
  `https://html.duckduckgo.com/html/?q=...` ; journal
  `browser: address search <url>`. Sonde : taper `windclone navigateur`
  donne `browser: address search https://html.duckduckgo.com/html/?q=windclone+navigateur`,
  titre « windclone navigateur at DuckDuckGo », statut `code=200 bytes=31418
  duration=690ms cert=TLS 1.2 AES-128-GCM CN=*.duckduckgo.com`.

### 3. Fluidite : mesures avant/apres

Protocole : QEMU TCG (`-m 1024`), ISO 0.1.788 (avant) et 0.1.791 (apres),
memes sondes, serveur local pour les pages lourdes. Temps mesures par
l'horloge hote sur le journal serie et par `wc_ticks()` (10 ms) dans le
navigateur.

Changements :
- Instrumentation : `gfx_rebuild()` chronometre DOM, CSS/libcss et layout
  (`browser: perf build dom=.. css=.. layout=..`) ; `gfx_present()` chronometre
  peinture, emission et total (`browser: perf frame paint=.. emit=.. total=..`).
- Images : `gfx_pump_images()` charge tout le lot en attente (budget 24) puis
  ne fait qu'un rebuild, au lieu d'une image par tour de boucle et un rebuild
  complet par image ; 32 emplacements d'images et cache 1 Mio (contre 10 et
  768 Kio) pour ne plus perdre les logos quand une page depasse 10 images.
- Feuilles externes : `gfx_pump_css()` telecharge toutes les feuilles en
  attente avant son unique rebuild (au lieu d'une feuille = un rebuild).
- Peinture : ecretage vertical/horizontal dans `g_paint_items()` ; les items
  entierement hors zone visible, sans `fixed`/`sticky` ni `overflow` rogne,
  ne sont plus peints.
- Tentative ecartee : buffer d'emission de 16 Kio ; un `write(1)` de 16 Kio
  fige le bureau (le noyau traite 4 Kio de facon atomique), retour a 4 Kio.

Mesures :

| Mesure | 0.1.788 | 0.1.791 |
|---|---|---|
| Wikipedia `fr.wikipedia.org/wiki/Windows_11` (400 914 o, 6 738 items, h=22 169) : 1er rendu apres Entree | 14,63 s (layout ~1,8 s apres lecture) | 15,50 s : JS 1 510 ms, build dom=430 css=10 layout=1 610 ms, frame paint=0 emit=50 total=2 110 ms |
| Wikipedia : rendu complet (images + CSS externes) | 12 builds au total : 1er a 14,6 s puis 11 rebuilds (un par image/feuille), dernier a 101,5 s ; 8 a 10 s par rebuild | 3 a 4 builds au total selon l'arrivee des feuilles : lot d'images au 2e build a 29,5 s (dom=300 layout=1 240, total 1 550 ms ; 10 ok, 0 echec), puis build(s) CSS (6 feuilles, media=23/45, 6 276 items, h=15 263) ; plus aucun rebuild par image, aucune alerte sur la page finale |
| Page locale lourde (11 471 items, h=85 784) : build | ~1,7 s (lecture -> `gfx modern`) | dom=830 css=10 layout=1 510 ms ; frame paint=50 emit=10 total=2 410 ms |
| GitHub depot : Entree -> titre affiche | 12,34 s (statut 1 150 ms), rendu custom | 11,98 s (statut 770 ms), rendu custom |
| Molette, page lourde locale : latence par cran (8 crans) | 122,5 ms (max 126,1) | 121,6 ms (max 123,2) |
| Molette, GitHub (8 crans) | non mesure | 122,4 ms |
| Molette, Wikipedia | non mesure (rebuilds en cours) | 120,6 a 120,9 ms par cran une fois posee ; 593 a 7 751 ms pendant le chargement des images |

Lecture :
- Le rendu initial ne bouge pas : le layout libcss reste le cout principal
  (0,9 a 1,6 s par rebuild sous QEMU TCG). Le gain est sur le rendu complet
  des pages a images : 12 builds -> 3 ou 4, dernier vers 40-45 s au lieu de
  101,5 s (Wikipedia), les 10 images sont conservees et la page finale ne
  declenche aucune alerte (les feuilles externes coupees a 32 Kio ne sont
  pas comptees comme erreurs CSS).
- Le defilement est domine par la chaine de trame (675 648 octets par
  image 612x368, 165 ecritures de 4 Kio, copie noyau, composition WM et
  aller-retour PS/2 sous TCG) : la meme latence de ~120 ms sur GitHub (peu
  d'items, rendu custom) et sur la page lourde, alors que `perf frame` mesure
  peinture + emission a 10-60 ms, montre que l'ecretage ne change presque
  rien cote navigateur (122,5 -> 121,6 ms). La pastille de sante ajoute un
  coût negligeable. Piste restante : trame partielle cote noyau/WM.
- Les chiffres viennent de QEMU TCG, pas d'un CPU natif ; ils servent a
  comparer avant/apres dans le meme environnement.

### 4. Google : cause exacte et corrections

- Reproduction (0.1.788 et 0.1.791, QEMU) :
  `https://www.google.com/search?q=windclone` -> TLS 1.2
  CHACHA20-POLY1305, `certificat CN=www.google.com` valide (BearSSL, 15
  racines), cookies Google stockes (`__Secure-STRP`, `AEC`, `NID`), HTTP 200,
  93 766 o. La page contient
  `<meta http-equiv="refresh" content="0;url=/httpservice/retry/enablejs?sei=...">`
  et aucun resultat.
- En suivant la redirection (curl, cookies inclus) : « Enable JavaScript to
  use search », 17 Ko, aucun resultat. Avec un UA Chrome Android ou iPhone :
  meme page enablejs ; avec un vieux UA (Lynx, Nokia) : « Update your
  browser » (2 416 o) ou HTTP 403. Conclusion : depuis 2026, Google Search
  n'envoie plus de HTML de resultats sans JavaScript ; ce n'est ni TLS, ni
  cookies, ni redirections, ni en-tetes (meme resultat avec curl et tous les
  UA testes). Duktape ne peut pas executer le bundle JS moderne de Google et
  le plafond de 5 s par page l'empecherait aussi.
- Corrige ce tour :
  - `google_needs_js()` reconnait aussi `Enable JavaScript to use search`,
    `/httpservice/retry/`, `Please click here if you are not redirected`,
    `Our systems have detected unusual traffic`.
  - Repli DuckDuckGo existant conserve et corrige : apres le fetch DDG,
    `fetch_result()` rafraichit le statut (avant, la ligne `browser: status`
    montrait encore le certificat et les octets de Google) ; journal
    `browser: status url=https://html.duckduckgo.com/html/?q=windclone
    code=200 bytes=32411 duration=700ms cert=TLS 1.2 AES-128-GCM
    CN=*.duckduckgo.com - CERT VALIDE`.
  - Redirections `<meta http-equiv="refresh" content="0;url=...">` suivies
    (2 sauts max, delai <= 5 s, `javascript:`/`data:` refuses, resolution
    relative par `resolve_link()`), journaux `browser: meta refresh -> URL`
    et `browser: meta refresh suivi`. Test local : `/refresh.html` mene a
    `page2.html` (titre « Page Deux »). Pour une recherche Google, le repli
    DuckDuckGo reste prioritaire.
  - Accueil `https://www.google.com/` : la page statique s'affiche (titre
    « Google », logo, liens Gmail/Images/Sign in, champ de recherche, 19
    items, h=613) ; le formulaire poste vers `/search`, donc vers le repli
    DuckDuckGo.
- Ce qui reste : pas de resultats Google natifs (impossible sans moteur JS
  moderne et sans contourner la detection) ; le repli DuckDuckGo HTML reste
  la solution. Les favicons `.ico` non decodables de DuckDuckGo sont
  desormais comptes (`gfx: image echec illisible .../ip3/....ico`) et la
  pastille « N alertes » le signale sans bloquer.


## Lot navigateur 0.1.801 : memoire, fidelite Edge et rendu exact (integre sur main 0.1.807)

- **Lancement sous la main 0.1.800** : sur l'ISO 0.1.800 construite avec la
  carte memoire courante (~46 Mio utilisables en QEMU `-m 512`), le binaire
  `browser` decomposait encore environ 33 Mio de bss et echouait au chargement
  ELF (`out of physical frames`, puis `exceeds the per-process memory limit`).
  Sans toucher au noyau ni aux autres lots, les grands tampons du navigateur
  passent a la demande par `wc_mmap` (`src/user/wcbig.h`) : `page`,
  `last_html`, `img_file` et `img_rgb` dans `src/browser/browser.c`
  (`WC_BIG_JPEG`), `jpg_planes` dans `src/user/jpeg.h`, `png_dec_raw` dans
  `src/user/png.h` ; `read_big()` touche les pages par morceaux avant de lire
  `/net/fetched` (les copies noyau exigent des pages presentes). Les tampons
  video, H.264 et PCM du lecteur integre (`annexb_buf`, `h264bsd_heap`, `rgb`,
  `vp_scaled_pcm`, `vp_aac_pcm`, `pcm16_buf`) sont aussi des `wc_mmap` a la
  demande sous `WC_BIG_VIDEO` (`src/user/vidplay_embed.c`,
  `src/user/h264bsd_freestanding.h`, `src/browser/browser.c`) : le rendu d'une
  page reelle HTTPS longue (Wikipedia, 400 913 octets) ne epuise plus les
  ~46 Mio de RAM utilisables (avant ce deplacement : `OOM pmm_alloc_frame
  exhausted (free 0 frames)` pendant le rendu). Taille finale mesuree : texte
  2 957 022, donnees 44 952, bss 9 304 336, total `dec` 12 306 310 octets
  (contre 36 231 606 avant). Les captures de cette section sont des PNG reels
  produits par QEMU (`_shot_png`, en-tete PNG verifiee).
- **Fidelite Edge corrigee** : l'onglet Nouvel onglet s'intitule « Nouvel
  onglet » (et non « Accueil ») ; l'aide en bas du nouvel onglet est remontee
  dans la fenetre et decalee apres le rail lateral ; la barre de defilement de page n'apparait plus sur une
  page plus courte que la zone de contenu (`g_page_h` borne a `GFX_BODY_H`) ;
  les menus trois points, sous-menus, suggestions de l'omnibox et menus
  contextuels suivent le theme clair/sombre (blanc sous theme clair, sombre
  sous theme sombre) ; une URL saisie dans la barre d'adresse qui designe un
  fichier telechargeable (`.txt`, archive, document, sans etre une image ou
  une video) lance le telechargement sans quitter la page, par le meme chemin
  que les liens numerotes ; le dossier de destination est cree s'il manque
  (`wc_mkdir`), journal `browser: download url ...`, `browser: download start
  ...`, `browser: downloaded N bytes to /Telechargements/fichier.txt`.
- **HTTP/2** : etat 0.1.801 (non implemente). Voir le lot 0.1.844 ci-dessous :
  le navigateur fait maintenant du HTTP/2 reel sur TLS (ALPN h2, HPACK,
  `http2=1`) ; `curl --http2` garde son repli HTTP/1.1.
- **Preuves ISO 0.1.807** : main avait avance pendant le lot (0.1.804
  `4334e8e0`, 0.1.805 `8bb9ddd4`, 0.1.806 `ae1d8a16`, autres lots) ; la
  branche a fusionne `origin/main` jusqu'a 0.1.806 sans reecriture, puis
  `WC_VERSION` passe a 0.1.807 et le commit `5fb4ec99` est pousse sur main.
  ISO finale `windclone-0.1.807.iso` SHA-256
  `25c72d29632e7daede91801899ca566f740bc10e3b0cd9a6399cedfa8193b1a1`
  (164 409 344 octets, build `make -j4` rc=0 ; la documentation n'entre pas
  dans l'ISO). Les 13 scenarios navigateur rejoues sur cette ISO finale
  donnent tous rc=0 : `edge-v2.py` (`EDGE V2 TEST OK`, 9 ok) ; `edge-v2-real.py`
  (`EDGE V2 REAL HTTPS OK`, 3 ok : example.com, github.com,
  fr.wikipedia.org/wiki/Windows_11) ; `edgechrome` (1 ok, 0 echec) ;
  `edgecss` (rc=0, `flex=1/6 grid=1/6 media=1/2 fixed=1 sticky=1 shadow=6
  fontface=1`, 66 items) ; `edge-fidelite` (`EDGE FIDELITE TEST OK`, 6 groupes
  ok, 0 echec, Wikipedia 400 913 octets rendue et defilee) ; `browserjs`
  (`scripts=3 ok=2 erreurs=1` attendu, `title JS WindClone`) ; `tls` (rc=0,
  TLS 1.2) ; `tlscert` (rc=0, certificat auto-signe rejete) ; `browserhttps`
  (rc=0, `https: status 2`) ; `https_real` (rc=0, example.com et github.com en
  TLS 1.2 valide) ; `navigateur-lot2` (`NAVIGATEUR LOT2 TEST OK`, 7 ok) ;
  `navigateur-lot3` (`NAVIGATEUR LOT3 TEST OK`, 5 ok) ; `dlprogress` (barre,
  pourcentage, vitesse, Annuler supprime le partiel, telechargement normal
  termine). `test-python.py` rc=0 : `PYTHON TEST OK (59 script markers,
  MicroPython via /bin/sh)`.
  `make test-cxx` rc=2 : un seul echec, preexistant de l'autre lot unix 0.1.806
  dans `coreutils host tests` (`FAIL env_set`, `got: (vide)`, `want: FOO=baz`,
  121 passed, 1 failed ; zone unix non touchee par ce lot) ; tous les autres
  tests passent : pax 14/0, part 13/0, htmlui/expr/explorer nat/filter/detail/
  notewin OK, browser_layout 329 ok, taskmgr 23 ok, wincraft_logic OK,
  wincraft_survival OK, awk 91/0, tar 94/0, make 189/189, cron 299/299,
  dfdu 47/0, locale 143/143, wincraft_biomes 723 ok, wincraft_caves 194/0,
  cu 39/0, users 64/0, wcpkg 49/0, win32_seh 43/0, tmpfs 266 ok, sh_core
  57/0, top 17/0, utime 38 ok, sh 100/0, text 244/0, toybox 72 ok, tar 261/0,
  utimes 33/0.
  Captures : les captures du lot (`edge-v2-*.png`, `edge-v2-real-*.png`,
  `edge-fidelite-*.png`, `navigateur-lot2/3-*.png`, `edgechrome-0.1.801-*.png`,
  `edgecss-0.1.801.png`) et les 396 PNG de `captures/` scannes ont un en-tete
  PNG valide (`\x89PNG\r\n\x1a\n`) ; aucun PPM renomme. Captures cles ouvertes
  a l'oeil (edgechrome newtab/menus, edge-v2 tabs, edge-v2-real Wikipedia,
  edge-fidelite Wikipedia defilee) : pages ouvertes et lisibles.

### Rendu exact : supporte et manquant

Etat verifie par les scenarios de l'ISO 0.1.807 (les compteurs de chaque
scenario sont donnes avec les preuves ci-dessus). Cette liste est la reference
pour ce qui s'affiche ou non ; une fonction absente n'est pas simulee.

#### HTML

Supporte :
- HTML5 via gumbo-parser 0.10.1 (repli analyseur maison), documents, titres,
  paragraphes, blocs et lignes, listes, liens, tableaux (bordures, en-tetes,
  `colspan`/`rowspan`), sauts et entites courantes.
- Formulaires : `form` GET/POST `application/x-www-form-urlencoded`, `input`
  texte/mot de passe/cache/case/radio/nombre/e-mail/envoye, `select` simple et
  multiple (Ctrl+clic), `textarea`, `button`, `label`, `input type=file` avec
  selecteur de fichier du VFS ; validation HTML5 de base (`required`, `email`,
  `number` min/max, `pattern`, message d'erreur et `:invalid`).
- Images `img` (`src`, `alt`, `srcset`), feuilles `<style>`, `<link>` et
  `@import`, `meta http-equiv="refresh"` (2 sauts max, delai <= 5 s, schemas
  `javascript:`/`data:` refuses), pages `about:` internes, pages `edge://`
  internes (`edge://newtab`, `home`, `favorites`, `history`, `downloads`,
  `cookies`, `settings`, `version`, alias `about:version`) et page d'erreur
  `ERR_INVALID_URL` pour une adresse `edge://` inconnue (0.1.844), lecture
  video YouTube via lecteur integre, SVG inline rasterise sur place (0.1.859 :
  rectangle, cercle, ellipse, ligne, chemin, polygone, transformations, degrades
  simples via le rasterizer SVG existant), `iframe` avec document enfant reel
  charge par HTTP/HTTPS, JavaScript execute dans un heap Duktape separe (DOM
  parent et enfant invisibles entre eux) avec `window.innerWidth/innerHeight`
  egaux a la taille du cadre, CSS enfant scope sous `.wc-iframe-doc`, viewport
  fixe a defilement interne (`overflow:auto`), journal
  `browser: iframe child url=... bytes=... js=N ok=N err=N vw=W vh=H` et
  `browser: iframe finish frames=N` (0.1.920 ; document enfant simple en
  0.1.883), `canvas` 2D dessine par script
  (`getContext('2d')`, `fillRect`, `strokeRect`, `arc`/`fill`, `fillText`,
  compteur `canvas=N`, 0.1.883), `<details>/<summary>` interactif (ferme
  masque le contenu, clic sur `summary` bascule, fleche `>`/`v`, journal
  `browser: details toggle open=0|1`, 0.1.883), `dialog` non modal (attribut
  `open` : boite blanche bordee 1 px #767676, coins 6 px, padding 12/14 px,
  marges 10 px ; sans `open` le dialogue et tout son contenu restent masques ;
  compteurs `dialog=N dialogclosed=N` dans `gfx modern`, 0.1.943), `showModal()`
  JavaScript (boite fixe centree au-dessus d'un fond assombri `::backdrop`,
  `show()`/`close()`, aussi dans les documents enfant d'iframe ; compteurs
  `dialogmodal=N backdrop=N`, 0.1.961).

Manque :
- `frame`, `object`/`embed`, `audio`/`video` HTML natifs, MathML,
  `template`/Shadow DOM, composants web, `contenteditable`, glisser-deposer,
  Geolocation et APIs d'application ; les balises inconnues sont
  rendues comme blocs/lignes generiques sans comportement. Limites de
  l'`iframe` 0.1.920 : la navigation interne (`location`, liens de l'enfant)
  n'est pas suivie dans le cadre, pas de `postMessage` ni de
  `window.parent`/`top` reels, pas de `srcdoc` ni de `sandbox` ; le CSS enfant
  est scope pour les selecteurs simples, `@media`, `@supports` et `@layer`
  (les autres `@`-regles sont recopiees telles quelles) et la feuille parente
  peut encore styler un element enfant qui n'a pas sa propre regle.

#### CSS

Supporte :
- Cascade, styles en ligne, feuilles internes/externes/importees, libcss
  (1 024 premiers elements selectionnes, repli maison au-dela), selecteurs
  element/classe/id/descendants/groupe, `:hover`, `:focus`, `:link`/`:visited`
  et attributs simples ; couleurs, fonds couleur et `background-image: url()`
  avec `cover`/`contain`/`repeat`/position en pourcentage et coins arrondis
  rognant l'image.
- Boite : `margin`/`padding`/`border` par cote, `border-radius`, `box-shadow`,
  largeurs/hauteurs en px/%/em/rem/vw/vh, `min/max-width/height`, `box-sizing`
  content-box/border-box, `display` block/inline/inline-block/none/table/
  flex/grid, `float`, `clear`, `vertical-align`, `overflow` visible/hidden et
  `auto`/`scroll` vertical et horizontal des boites a taille fixe (barre
  dessinee, molette, clavier, glisser du pouce).
- Flex : lignes/colonnes, `wrap`, `grow`/`shrink`/`basis`, `justify-content`,
  `align-items`, `align-content`, `gap` ; grille : colonnes fr/auto/px/%,
  lignes px, `grid-template-areas`, placement explicite, `span`, `minmax`,
  `gap`, `dense`, `auto-fill`/`auto-fit` (8 pistes max).
- Positionnement : static, relative, absolute, fixed, sticky (top/left et
  bornes du conteneur), `z-index` (tri, negatif ramene a 0), `visibility:
  hidden/collapse`.
- Texte et polices : familles embarquees et `@font-face`, tailles, gras,
  italique, couleur, alignement, `line-height`, `list-style-type`,
  `text-decoration`, `white-space` simple, `@keyframes`/`animation` et
  `transform`/`transition` simples, `opacity`, `calc()` simple et mixte dans
  les cas documentes, `min()`/`max()`/`clamp()` partiels, unites `vw`/`vh`/
  `ch` hors `calc()`, `@media` (`min/max-width/height` en px/em/rem,
  `orientation`, `prefers-*`, `hover`, `pointer`) reevalue au redimensionnement,
  `@supports` reel (`not`/`and`/`or`, parentheses, proprietes/valeurs connues ;
  0.1.859), `:checked` sur case/radio avec etat vivant (0.1.859).

Manque :
- `calc()` avec unites melangees non documentees (les variables CSS `--nom`
  et `var(--nom, repli)`, les proprietes logiques et ES2015 sont traites
  depuis 0.1.826, voir section dediee),
  `:nth-child`/pseudo-elements avances, `content`, compteurs, filtres,
  `clip-path`, `mask`, `mix-blend-mode`, transformations 3D/matrices
  complexes, transitions animees de proprietes non gerees, `position: sticky`
  hors blocs/tableaux pris en charge, isolation des contextes d'empilement,
  defilement horizontal de la page entiere,
  `select` avec recherche, validation HTML5 avancee (`setCustomValidity`,
  `novalidate`), `background-attachment`, `background-clip`, mosaique fine
  d'images de fond, `@page` et impression.

#### JavaScript

Supporte :
- Duktape (MIT) : scripts inline et externes, exceptions sans tuer la page
  (`js: scripts=... ok=... erreurs=...`), DOM JavaScript jusqu'a 8 192 noeuds
  (arene de chaines 1,125 Mio), lecture/ecriture du DOM et evenements de base,
  `XMLHttpRequest`, `fetch` asynchrone local (HTTP/HTTPS via le noyau), JSON,
  transformations ES modules et `async`/`await` (tampon 2 Mio), syntaxe
  ES2015 transpilee vers ES5 (0.1.826), reponse gzip/deflate,
  minuterie/rendu apres script.

Manque :
- Pas de moteur ES2020+ complet : WebAssembly, Workers, SharedArrayBuffer,
  modules natifs dynamiques, `Proxy`/`Reflect` complets, APIs navigateur
  modernes (Canvas 2D/WebGL, IndexedDB, Service Worker, Geolocation,
  Notifications, Shadow DOM, ResizeObserver/IntersectionObserver), chargeurs
  de bundles type V8/Chromium. Les scripts au-dela de 7 Mio, modules au-dela
  de 2 Mio et pages dont le script depasse ~5 s sont refuses/tronques ; les
  sites qui exigent un bundle JS moderne (Google Search, applications SPA
  lourdes) ne s'affichent pas et gardent le repli documente.

#### Images

Supporte :
- JPEG (decodeur interne, orientations de base), PNG (RGBA/palette/transparence,
  decodeur interne), GIF (palette, transparence, entrelacement, animation
  multi-images horodatee), BMP 24/32 bits non compresse, WebP lossy/lossless
  simple (arene 6 Mio, environ 480x300 et 64 Kio par image, 24 images par
  page), SVG statique (sous-ensemble fixed-point : viewBox, groupes,
  transformations, chemins M/L/H/V/C/S/Q/T/A/Z, rect arrondi, circle, ellipse,
  polyline, polygon, line, remplissages, opacites, evenodd, degrades
  approximants), AVIF 8 bits via dav1d 1.5.0 (conteneur ISOBMFF, flux AV1,
  conversion YUV vers RGB), favicons `.ico` simples, `srcset`.

Manque :
- SVG dynamique : `<text>`, `clipPath`, filtres, CSS interne, animations SMIL
  et scripts SVG ; GIF anime uniquement en sequence d'images (pas de
  transparence dispose avancee), pas de WebP anime ni APNG ; JPEG progressif
  ou 12 bits, JPEG 2000, JPEG XL, HEIC/HEIF, TIFF, PSD, RAW ; AVIF 10/12 bits,
  sequences AVIF animees et alpha AVIF non garantis ; images de plus de
  256 Kio, WebP au-dela de l'arene, plus de 24 images chargees par page ;
  decodeurs `data:`/`about:` non geres pour les fonds.

#### Polices

Supporte :
- Trois familles vectorielles embarquees (Selawik pour `sans-serif`/systeme,
  Crimson Text pour `serif`, JetBrains Mono pour `monospace`) avec rasteriseur
  TrueType interne (point fixe 16.16, courbes quadratiques, gras/italique
  synthetiques ou faces reelles, cache de glyphes en `mmap` 16 Mio).
- `@font-face` : telechargement TTF/OTF/WOFF/WOFF2, chargement vectoriel TTF
  direct, conversion WOFF 1.0 en sfnt, journal `gfx: font ok ... vector`,
  repli police bitmap/embarquee si absent ou invalide.

Manque :
- OTF/CFF non decode, WOFF2/Brotli non decompresse (repli documente), polices
  variables, fontes couleur/emoji, kerning/ligatures avances, sous-ensemble
  Unicode au-dela des tables `cmap` 4/12 lues, telechargement de polices
  au-dela des 8 familles `@font-face` par page.

#### Limites generales connues

- Navigateur monotache, une seule requete reseau a la fois, pas de
  parallelisme des ressources ; rendu moderne dimensionne pour une page de
  ~400 Kio et un DOM de 12 288 noeuds (8 192 cote JS).
- Pas de cache disque HTTPS, cache HTTP GET TTL 120 s, pas de reprise de
  telechargement, pas de choix de dossier ; session restauree sans etat de
  formulaire ni defilement.
- Rendu non Chromium : pas de moteur de composition GPU, pas de composants
  natifs Edge (Collections/PDF/lecteur PDF), pas de DRM, pas de synchronisation
  de compte ; HTTP/2 navigateur livre en 0.1.844 (voir lot 0.1.844 ci-dessous).

## Lot 0.1.801 : trame partielle, repli Google confirme, Duktape non bloquant, sites reels

### 1. Defilement : trame partielle noyau/WM/navigateur

- Protocole raster : nouveau record RS `'P'` (0x1E `'P'` + 16 chiffres hex :
  x, y, w, h sur 16 bits chacun, puis RGB24 pour w*h pixels). Le noyau
  (`src/kernel/ui/desktop/shell.c`) ecrit le patch dans le raster existant,
  memorise ses rectangles sales (`rdmg`, 8 max, repli plein si debordement)
  et expose `shell_program_damage_rects()` / `shell_program_map_rect()`
  (`src/kernel/include/shell.h`). Le filtre serie (`src/kernel/fs/vfs.c`)
  reconnait aussi `'P'` et retire le payload de la sortie serie (sinon
  124 Kio de pixels par cran etaient recopies vers l'UART et le journal,
  ce qui coutait ~200 ms par cran sous TCG).
- WM (`src/kernel/ui/desktop/desktop.c`) : les fenetres `WIN_PROGRAM`
  endommagent les rectangles du patch (repli fenetre entiere si aucun).
  Une seule composition de scene par trame, ecretee sur la boite englobante
  des dommages, puis un flip par rectangle de dommage (`gfx: flip N rects,
  A px`). Rejouer la scene par rectangle coutait plus que les pixels gagnes.
- Navigateur (`src/browser/render/browser_gfx_ui.c`) : chemin rapide dans
  `gfx_present()` quand la page est simple (pas d'overlay, de champ actif,
  de menu, de sticky/fixed, d'alerte, meme page et meme digest). Le buffer
  est decale de `dpx` lignes, la bande exposee est peinte dans un clip, la
  barre de defilement est redessinee, puis 2 patches `'P'` sont emis
  (`browser: trame partielle dy=66 rects=2 sh=0 pt=0 em=0`). Un surface qui
  affiche un raster n'est plus marque sale par ses lignes de journal texte
  (sinon chaque log du navigateur redeclenchait une fenetre entiere).

Mesures (QEMU TCG, `-m 1024`, meme sonde, 12 crans de molette de suite,
page locale longue `long.html` : 37 376 o, 5 924 items, h=11 276 px,
fenetre 612x368, pas de 66 px par cran) :

| Mesure | 0.1.791 (trame pleine) | 0.1.801 (trame partielle) |
|---|---|---|
| Latence par cran (moyenne 12 crans, envoi HMP sans attente) | 72,2 ms | 46,1 ms |
| Images par seconde (1000 / latence) | 13,9 i/s | 21,7 i/s |
| Gain | - | x1,57 (+56 %) |
| Surface recomposee / flippee par cran | 225 600 px (fenetre entiere, 3 rects) | 41 432 px (bande + barre + horloge, 4 rects) |
| Travail navigateur par cran (horloge `wc_ticks`) | peinture + emission pleine | sh=0..10 ms, pt=0..10 ms, em=0..10 ms |
| Octets de pixels envoyes par cran | 676 800 o (S) | 124 296 o (2 P) |

Lecture : le plafond de ~120 ms des mesures precedentes venait de l'attente
de 0,12 s du moniteur HMP, pas du rendu ; en envoyant la molette sans cette
attente, la trame partielle divise la surface flippee par 5,4 et le temps
par cran par 1,57. Les chiffres restent ceux de QEMU TCG (pas un CPU natif).
Reste : le chemin rapide exige une page simple sans sticky/fixed/alerte ;
les pages degradees ou avec overlays gardent la trame pleine.

### 2. Recherche Google

- Cause reelle (confirmee en 0.1.801) : `https://www.google.com/search?q=...`
  redirige maintenant vers `https://consent.google.com/ml?continue=...`
  (consentement), puis vers la page « Enable JavaScript to use search » ;
  aucun resultat HTML sans JavaScript moderne. `google_needs_js()` reconnait
  deja `consent.google.com`, « Avant d'acc », « Before you continue to
  Google », `enablejs`, `/httpservice/retry/`, etc.
- Repli propre verifie en QEMU : Ctrl+L puis
  `https://www.google.com/search?q=windclone` donne
  `browser: navigate ...` -> `browser: session absente
  url=https://consent.google.com/ml?...` ->
  `browser: google sans js -> https://html.duckduckgo.com/html/?q=windclone`
  -> titre « windclone at DuckDuckGo », statut `code=200 bytes=32411
  duration=600ms cert=TLS 1.2 AES-128-GCM CN=*.duckduckgo.com - CERT VALIDE`,
  5 images ok. Si DuckDuckGo est bloque (challenge anti-robot), repli
  secondaire Bing puis page locale `search_unavailable_page()`.

### 3. Duktape : `wc_port_fatal` ne tue plus le navigateur

- `src/browser/js/duk_port.c` : `wc_port_fatal` journalise
  `duktape: fatal: <message>` sur stderr (8 fois max), incremente
  `wc_port_fatal_count()`, puis revient sans `wc_exit(1)` ; le contexte JS
  garde la main.
- `src/browser/js/browser_js.c` : `br_js_error_count()` inclut le compteur
  fatal, donc la pastille sante le signale ; remis a zero avec les autres
  erreurs JS. Compile et `make test-cxx` / `make test-rust` verts ; aucun
  test existant ne declenche ce chemin, il n'a donc pas ete vu en QEMU.

### 4. Sites reels testes en 0.1.801 (QEMU, RTC reelle)

| Site | Resultat | Ce qui casse / note |
|---|---|---|
| GitHub `https://github.com/` | rendu custom GH home, titre « GitHub - Change is constant... », code 200, 532 382 o, 830 ms, TLS 1.2 CHACHA20 CN=github.com | 9 erreurs JS (bundles modernes : SyntaxError, `landing-pages` 2,35 Mo > limite 4 Mio) -> pastille « 9 alertes » ; mise en page correcte (capture verifiee) |
| Wikipedia `fr.wikipedia.org/wiki/Windows_11` | 400 914 o, 6 130 ms, gfx 6 738 items, h=21 971, 2 builds, 10 images ok (logo, wordmark SVG, WebP/PNG), 0 echec | rien de casse ; layout libcss ~790 ms |
| YouTube `https://www.youtube.com/` | 957 846 o, 980 ms, gfx 6 276 items, h=15 059, 9 vignettes 160x120 ok | aucune erreur bloquante ; JS moderne ignore |
| Franceinfo `https://www.franceinfo.fr/` | 1 426 143 o, 500 ms, gfx 1 049 items, h=10 406, 46 erreurs JS, 1-2 erreurs CSS | avant : 3 alertes `gfx: image echec illisible https://www.franceinfo.fr/data:image/svg+xml,...` ; corrige : les URI `data:`, `about:`, `blob:` sont ignorees avant `resolve_link()` et `gfx_img_pending_add()` (`src/browser/render/browser_gfx.c`), re-test : img=0, 0 echec, plus de requete bidon ; reste : mise en page CSS moderne tres degradee (en-tete et liens, pas de grille de cartes) |
| Google Search | repli DDG propre (voir section 2) | pas de resultats Google natifs sans JS moderne |

- Aucune ressource tierce ajoutee ce lot : `docs/CREDITS.md` inchange.


## Lot 0.1.826 : CSS moderne (variables `var()`) et JavaScript ES2015

### 1. Variables CSS `--nom`, `var(--nom, repli)` et proprietes logiques

- `src/browser/render/browser_gfx.c` : chaque style garde une liste de
  proprietes personnalisees heritees (`struct g_style`, champ `cprop_head`).
  `g_apply_decl` capture les declarations `--nom: valeur` dans un pool de
  640 entrees (reinitialise par `g_frame_reset` avec le compteur `g_n_vars`)
  et etend `var(--nom, repli)` avant le traitement des proprietes ; les
  `var()` imbriques sont resolus recursivement (profondeur 6) avec repli si
  la variable est absente. Le nombre de variables vues est journalise en fin
  de `browser: gfx modern` (`vars=N`).
- `src/browser/css/browser_libcss_style.inc` : `g_lcss_src_add` recopie la
  feuille vers libcss en suivant chaines, commentaires et parentheses, et
  remplace par des espaces toute declaration contenant `var(` (libcss ne la
  connait pas et aurait garde une valeur invalide) ; les blocs `@media`
  restent traites par le chemin existant.
- Proprietes logiques et modernes ajoutees aux branches de `g_apply_decl` :
  `margin-inline`, `margin-block`, `padding-inline`, `padding-block` (et
  `-start`/`-end`), `inset`, `inset-inline`, `inset-block`,
  `place-content` (`g_place_tok_eq`).
- Limite connue : une variable redefinie dans `@media` n'est visible que
  dans les regles de ce meme `@media` ; les regles ordinaires deja etendues
  gardent la valeur de `:root`. Le rendu reste correct, sans cascade fine.

### 2. Moteur JavaScript : syntaxe ES2015 vers ES5

- Duktape 2.7 ne comprend aucune syntaxe ES6 (fleches, gabarits, `let`/`const`,
  classes, affectations par defaut, `for..of`, `?.`, `??`) : la reecriture
  se fait dans `src/browser/js/js_modern.h`, inclus par `browser_js.c` a la
  place de l'ancienne `xform_async`.
- `xform_async` reecrit : `let`/`const` en `var` ; litteraux gabarit en
  concatenation de chaines (gabarits imbriques, echappements `\n`) ;
  fonctions flechees (parametre simple, parenthese, corps bloc ou expression,
  parametres par defaut, `async`) en `(function(...){...}).bind(this)` ;
  virgules terminales avant `)`/`]` ; commentaires, chaines et regex suivis
  pour ne pas etre modifies. `async function`/`await` restent confies au
  wrapper Promise existant (`__wc_await`).
- `src/browser/js/js_prelude.h` : polyfills `globalThis`,
  `Array.prototype.flatMap`/`at`, `String.prototype.includes`/`at`,
  `Object.is`/`hasOwn`, `requestIdleCallback`/`cancelIdleCallback`.
- `tools/tests/edge-modern.py` : page locale `modern.html` avec variables
  `:root`, repli, `var()` imbrique, `@media`, proprietes logiques,
  `place-content` et script ES2015 (fleches, gabarits, defaut, `this`
  lexical, `async`/`await`) ; attend titre « Page moderne »,
  `js: scripts=1 ok=1 erreurs=0`, `vars>=4`, capture
  `captures/edge-modern.png`.

### 3. Verifications en QEMU (ISO 0.1.826)

| Test | Resultat |
|---|---|
| `make test-cxx` | vert |
| `make test-rust` | vert (4 tests) |
| `GAMES TEST` (`tools/tests/games-test.py windclone.iso`) | `GAMES TEST OK` |
| `tools/tests/edge-modern.py windclone.iso` | `EDGE MODERN TEST OK`, `vars=22`, `js: scripts=1 ok=1 erreurs=0` |
| `tools/tests/edge-bgimage.py windclone.iso` | `EDGE BGIMAGE TEST OK`, `bgimg=9` |
| `tools/tests/edge-libcss.py windclone.iso` | `EDGE LIBCSS TEST OK`, `grid=5/15 media=2/4 bgimg=4` |

Sites reels verifies avec RTC reelle dans cette version :
- GitHub `https://github.com/cameleonnbss/windclone` : titre GitHub, rendu
  propre du depot (en-tete, boutons `Code`, liste de fichiers) avec les
  variables de Primer ; capture `/tmp/real_github.png` (non versionnee).
- franceinfo `https://www.franceinfo.fr/` : titre « franceinfo - Actualites
  en temps reel et info en direct », 676 variables CSS vues, rendu encore
  degrade (grand titre bleu « nouveau », pas de grille de cartes) et
  `js: scripts=64 ok=19 erreurs=45`.
- Google `https://www.google.com/` : page d'accueil avec logo et liens ;
  la recherche passe toujours par le repli DuckDuckGo.

### 4. Ce qui reste

- YouTube : lecture video non rejouee dans ce lot ; le moteur JS moderne
  (polyfills + reecriture ES2015) est en place mais les bundles YouTube
  restent volumineux et partiellement hors limites.
- CSS : cascade fine des variables dans `@media`, `@layer`, `:is()`/
  `:where()`, `clamp()`/`min()`/`max()`, conteneurs et grilles complexes.
- Franceinfo : erreurs JS restantes (45) et mise en page degradee.
- Aucune nouvelle ressource tierce ajoutee ; voir `docs/CREDITS.md`.
## Lot 0.1.817 : formulaires reels et CSS restant

Base : main 0.1.837 (`d5a76e8`), lot integre sur main en 0.1.838. Page de demonstration locale servie par
`tools/tests/edge-forms.py` (port 8086) et test QEMU complet
(`python3 tools/tests/edge-forms.py windclone.iso`), captures
`captures/edge-forms-*.png`.

### 1. Saisie dans les champs

- `gf_field.cur` et `gf_field.sel` (curseur et ancre de selection) sont
  conserves d'un rebuild a l'autre (`g_keep_cur`, `g_keep_selcur` dans
  `browser_gfx.c`), bornes par `gf_cur_clamp()`.
- Edition : `gf_text_input()` (caractere, Retour arriere, Ctrl+A = octet 1),
  `gfx_field_edit_key()` (gauche/droite, Home/End, Delete, haut/bas dans un
  textarea, Ctrl+gauche/droite par mot ; Maj etend la selection).
- Peinture : dans `GI_FIELD` texte/mot de passe/textarea, la selection est
  surlignee (0xbcd7fb) et le curseur dessine (0x0969da) a la colonne calculee
  par `gf_caret_at()`.
- Souris : un clic place le curseur (`browser_gfx_ui.c`, `gfx_click`), un
  glisser (seuil de 2 px) selectionne du point de clic au curseur
  (`gfx_field_drag`, `g_field_drag_fi/anchor/x/y/moved`). Le seuil evite
  qu'un clic sur un champ vide remplace le premier caractere tape.
- Clavier : `browser.c` analyse les modificateurs CSI (`ESC [ 1 ; n D/C/H/F`,
  `ESC [ n ~`, `esc_mod`, `esc_mod_phase`) et route les fleches, Home/End,
  Delete et Ctrl+fleche vers `gfx_field_edit_key()` quand un champ texte est
  actif ; sans champ actif, le comportement precedent est conserve.
- `<label>` : les rectangles des mots d'un label sont enregistres
  (`g_lbl_hits`, `g_lbl_node`) ; un clic sur le label active le champ designe
  par `for=id`, ou le controle contenu dans le label
  (`gf_label_field()`) ; journal `browser: label click field=<nom>`. Une case
  a cocher ou un radio est coche/decoche, un champ texte prend le focus.
- Tab passe de champ en champ (journal `browser: tab field=<nom>`), la liste
  deroulante s'ouvre au clic et se choisit au clic sur une option
  (`browser: select open name=...`, `browser: select pick name=... value=...`).

### 2. Envoi de formulaire, onsubmit, document.title

- GET construit la chaine de requete sur l'URL d'action, POST envoie le corps
  (`gfx_submit_form`, `gfx_add_field_enc`, `fetch_post`) ; le serveur de test
  verifie la ligne recue (`GET /result?...` et `POST /post msg=...`).
- `onsubmit` : le prelude JS expose `__wc_dispatch_submit(idx, id)` qui
  appelle le gestionnaire `onsubmit` de l'element et annule le defaut si
  `preventDefault()` est appele (`defaultPrevented` ou retour `false`) ;
  `browser_js.c` expose `br_js_submit_event(form_index, form_id)` et
  `gfx_submit_form()` journalise `browser: form submit prevented` et n'envoie
  rien dans ce cas.
- `document.title` : `js_doc_set_title()` leve `title_dirty` ; a chaque poll
  `browser_js_live_poll()` appelle `br_js_take_title()` et, si le titre a
  change, met a jour `title`, `tab_title[tab_idx]`, l'onglet et journalise
  `browser: title <t>` sans re-serialiser le DOM (la copie serialisee du DOM
  live perd les feuilles de style de la page). Le titre HTML `<title>` met
  aussi a jour l'onglet.
- Un clic sur `<a href>` navigue vers la page cible (`browser: link click`).

### 3. CSS restant

Deja en place et verifies par la page de demonstration : `position:relative`
avec enfants `absolute` ancres au parent, `overflow:scroll` avec barre
verticale dont le pouce se glisse a la souris, `float`/`clear`,
`text-align:center/right`, `line-height`, `font-weight:bold`,
`text-decoration:underline`, `letter-spacing`, `white-space:nowrap/pre`,
listes `ul`/`ol` avec puces et numeros alignes. Le glissement du pouce
journalise `browser: scrollbox 1 scroll=<n> max=<m> drag`.

### 4. Historique

Boutons precedent/suivant/recharger de la barre d'outils et gestes clavier
associes (journal `browser: back`, `browser: forward`, `browser: reload`).
Le test ouvre `page2.html` par le lien, revient, avance et recharge.

### 5. Tests et limites

- `tools/tests/edge-forms.py` : test QEMU complet (page demo + serveur HTTP
  local), resultat et captures detailles dans le rapport du lot.
- Le navigateur a une limite CPU par processus (6000 ticks) : un scenario
  trop long ou trop de reconstructions de page le font tuer par le noyau
  (`proc: pid .. exceeded the per-process CPU limit`). Le test garde des
  saisies courtes et des clics directs pour rester sous cette limite.
- Non traite dans ce lot : glisser-deposer de texte, copier/coller dans les
  champs, `<select multiple>` a la souris, `position:relative` sur tableaux.

## Lot navigateur 0.1.844 : HTTP/2 reel, pages edge://, memoire et deux ecarts Edge

Base : main 0.1.843 (noyau reseau #261, release publique 0.1.841 `87a9df84` ;
lots navigateur 0.1.826/0.1.838 conserves), branche
`freebuff/navigateur-edge-0.1.844`, issue #262. ISO finale
ISO publiee de la release v0.1.844 `windclone-v0.1.844.iso` (167 903 232 o,
sha256 `812b39664f63aad7d1a38bc4c8929c8dc0dc93ffb7a7849577a42b9e781fb27f`,
construite par GitHub Actions sur le tag ; build local `make -j4` rc=0).
Les ameliorations de 0.1.826 (`var()`, ES2015) et 0.1.817/0.1.838
(formulaires reels, `document.title`, `onsubmit`) restent en place : la
matrice « Rendu exact : supporte et manquant » ci-dessus est completee par
ces sections et par les deux ecarts fermes ci-dessous.

### 1. Deux ecarts Edge corriges (captures avant/apres reelles)

- **Ecart 1 : adresse interne `edge://version`.** Sur l'ISO publiee 0.1.841,
  taper `edge://version` dans la barre d'adresse etait traite comme une URL
  relative au site courant (`browser: navigate http://10.0.2.2:8080/edge://version`)
  et finissait en `Connexion refusee` / `ERR_CONNECTION_REFUSED`
  (`captures/gap-before/before-edge-version.png`). En 0.1.844, `edge://` est
  reconnu avant la recherche et le reseau : `edge://version` (alias
  `about:version`) ouvre la page interne « Version de WindClone » (systeme,
  version 0.1.844, noyau, machine, moteur HTML5/CSS/JS/TLS/reseau/images/
  polices) avec journal `browser: edge url edge://version`,
  `browser: version page edge://version`, `browser: title Version`
  (`captures/gap-after/after-edge-version.png`). Les autres adresses internes
  suivent le schema Edge : `edge://newtab`/`edge://home`,
  `edge://favorites`, `edge://history`, `edge://downloads`,
  `edge://cookies`, `edge://settings` ; une adresse inconnue affiche la page
  d'erreur Edge `ERR_INVALID_URL` (`browser: edge unknown ...`) au lieu d'une
  requete reseau.
- **Ecart 2 : entree « A propos de WindClone » du sous-menu Plus d'outils.**
  Sur l'ISO 0.1.841, le sous-menu Plus d'outils ne contenait que deux lignes
  (« Mode lecture » et « Plein ecran »,
  `captures/gap-before/before-about-submenu.png`). En 0.1.844, la troisieme
  ligne « A propos de WindClone » ouvre la page `edge://version`
  (`browser: menu sub click 13`, puis `browser: version page edge://version`) ;
  capture `captures/gap-after/after-about-submenu.png`. Les deux captures
  avant/apres sont des PNG 1024x768 reels produits par QEMU et ouvertes a
  l'oeil.

### 2. HTTP/2 reel cote navigateur (preuve `http2=1`)

- Le client HTTP/2 du noyau (lot cmd 19, 0.1.810 : ALPN h2, trames binaires,
  HPACK RFC 7541, multiplexage) est active uniquement pour les requetes
  navigateur en HTTPS via `tls_set_http2(secure ? 1 : 0)` ; l'etat est remis a
  zero dans `st_finish` (`net.c`). `wc_net_status.reserved` devient `http2`,
  le journal navigateur ajoute `http2=N` a chaque statut et
  `fetch_http2` est lu dans `browser.c`.
- Les en-tetes HTTP/2 passent par les memes crochets que HTTP/1.1 :
  `http_cookie_observe_value()` pour `set-cookie` et `http_set_redirect()`
  pour les 3xx. Les limites HPACK sont explicites (`HPACK_DYN_MAX` 72,
  `HPACK_NAME_MAX` 128, `HPACK_VALUE_MAX` 256 : valeurs tronquees au-dela).
- Limites precises du HTTP/2 navigateur : un seul flux actif a la fois cote
  navigateur (le multiplexage 2 flux du client est utilise par `curl`), pas
  de PUSH_PROMISE ni de priorite, pas d'`Accept-Encoding` HTTP/2 (corps
  identity), POST borne comme en HTTP/1.1, repli HTTP/1.1 si ALPN ne negocie
  pas h2 ; `curl --http2` garde son repli documente.
- Preuves sur l'ISO finale : `edge-v2-real.py` rc=0, 3 sites HTTPS reels
  `http2=1` (`EDGE V2 REAL HTTPS OK (3 sites, http2=1)` : example.com,
  github.com/cameleonnbss/windclone, fr.wikipedia.org/wiki/Windows_11) ;
  `browserhttps` rc=0 avec `https: status 200, 577 bytes read - h2` puis
  `https: stored ... a page installed from HTTP/2` ; Wikipedia dans
  `edge-fidelite` 400 914 o en `alpn=h2` avec `http2=1`.

### 3. Memoire, CPU et fenetres sans cadre

- Les gros tableaux du navigateur (framebuffer 1024x768, DOM, attributs,
  declarations CSS, cache CSS, items, pool images, tampon image, pool libcss,
  noeuds/buffers JS, tas Duktape) passent en mmap paresseux initialise par
  `gfx_lazy_init()` au demarrage : la BSS du navigateur descend de ~9,3 Mio a
  ~2 Mio et laisse assez de frames PMM pour Wikipedia sur le rootfs 32 Mio.
- Les arenes Gumbo (4,6 Mio), libcss (16 Mio), Duktape et les buffers JS sont
  liberees (`wc_gumbo_release`, `wc_lcss_release`, `duk_port_release`,
  `js_bufs_release`) sur changement de document ou page lourde ; les petits
  rebuilds (frappe, survol, menus) gardent l'arene libcss mappee et les
  remaps se font a la meme adresse (`WC_MAP_FIXED`). Le tas Duktape et les
  buffers JS ne sont liberes que pour les pages > 100 Kio ou DOM JS tronque
  sans minuterie/rAF en attente : les petites pages gardent leur contexte pour
  `onsubmit`/`preventDefault` (edge-forms).
- `jpeg_decode_ex()` ne mappe les plans JPEG (2,7 Mio) qu'apres le test de
  signature JPEG (les PNG/SVG/GIF/BMP/WebP n'y touchent plus) et l'arene WebP
  (6 Mio) est demappee apres copie RGB24 (`webp.h`).
- La boucle principale du navigateur utilise `wc_sleep(1)` au lieu de
  `wc_sched_yield()` permanent : environ 70 % de CPU en moins au repos et plus
  de mort par limite `PROC_CPU_LIMIT_TICKS` (6000 ticks) pendant edge-v2 et
  edgechrome. L'attente de fin de requete passe de 4M a 12M de tours afin
  qu'une page locale de 1,2 Mio (navigateur-lot2) ne soit plus declaree en
  timeout avant les derniers segments TCP.
- `desktop.c` : le survol du bouton agrandir d'une fenetre sans cadre
  (`wins[i].frameless`) n'ouvre plus le snap layout du WM, qui interceptait le
  clic Edge `caption max` (edgechrome).

### 4. Suite complete sur l'ISO finale 0.1.844

Tous les scenarios sont rejoues sur l'ISO publiee de la release v0.1.844
(`windclone-v0.1.844.iso`, telechargee depuis la release, sha256
`812b3966...fb27f`) :
- `sh tests/host/tar_tests.sh build` rc=0 (261 passed, 0 failed) ;
  `test-python.py` rc=0 (`PYTHON TEST OK (59 script markers, MicroPython via /bin/sh)`).
- `edge-v2.py` rc=0 (`EDGE V2 TEST OK`, 9 ok) ; `edge-v2-real.py` rc=0
  (`EDGE V2 REAL HTTPS OK (3 sites, http2=1)`) ; `edgechrome` rc=0 (nouvel
  onglet, barre laterale, menu, sous-menu, info-bulle, menu contextuel,
  raccourcis, `edge://version`, `edge://inconnu`, A propos, onglets, boutons
  sans cadre) ; `edgecss` rc=0 (`flex=1/6 grid=1/6 media=1/2 abs=0 fixed=1
  sticky=1 rel=0 shadow=6 gradient=0 transform=0 transition=0 fontface=1`) ;
  `edge-fidelite.py` rc=0 (`EDGE FIDELITE TEST OK`, 6 groupes ok, Wikipedia
  lourde chargee et defilee) ; `browserjs` rc=0 (`BROWSERJS OK: scripts=3
  ok=2 erreurs=1, DOM mutations visible, XHR local, external script port
  8081, async fetch, gzip 600K and deflate`) ; `tls` rc=0 (`TLS CERT REJECT
  OK`) ; `tlscert` rc=0 (`TLS CERT BROWSER OK`) ; `browserhttps` rc=0 ;
  `https_real` rc=0 ; `navigateur-lot2.py` rc=0 (AVIF, HTML 1,16 Mio, script
  1,70 Mio, Ctrl+F, sticky, mute, zoom 110 %) ; `navigateur-lot3.py` rc=0
  (`NAVIGATEUR LOT3 TEST OK`) ; `dlprogress` rc=0 ; `edge-forms.py` rc=0
  (`EDGE FORMS TEST OK`, 9 ok).
- Captures : toutes les captures citees sont des PNG reels 1024x768 (en-tete
  PNG verifie, aucun PPM renomme) ; les captures avant/apres
  `captures/gap-before/*` et `captures/gap-after/*` et les captures cles
  `edge-v2-real-*`, `edge-fidelite-*` ont ete ouvertes a l'oeil.
- Reste hors lot (matrice inchangee sur ces points) : `iframe`, `canvas`,
  `audio`/`video` HTML natifs, SVG inline, Shadow DOM, `:checked`, `@supports`,
  filtres/masques, transformations 3D, APIs navigateur modernes, moteur
  Chromium/GPU/PDF/DRM/synchronisation de compte ; HTTP/2 navigateur limite au
  mono-flux decrit ci-dessus.

## Lot navigateur 0.1.858 : suite formulaires et CSS (listes deroulantes reelles)

Base : main 0.1.857 (`1844d07`), lot integre sur main en 0.1.858. Issue #280,
branche `freebuff/navigateur-forms-css-0.1.858`.

Le lot 0.1.838 (formulaires reels, envoi GET/POST, `onsubmit`/`preventDefault`,
CSS restant, historique, titre d'onglet) est en place sur cette base et rejoue
par `tools/tests/edge-forms.py` (`EDGE FORMS TEST OK`, 9 etapes). Cette suite
ferme le reste reel des listes deroulantes et le prouve par un second test QEMU.

- `<select>` : `GF_OPT_MAX` passe de 8 a 16 options ; la liste deroulante
  affiche au plus `GF_SELECT_ROWS` (10) lignes et defile quand elle en a plus
  (pouce dessine a droite, fleches haut/bas suivent la selection). Elle s'ouvre
  au-dessus du champ si elle depasserait le bas de la page. Journal
  `browser: select open name=<n> x=<x> y=<y> w=<w> rows=<r> top=<t> cur=<c>`.
- Molette sur la liste ouverte : `gfx_select_wheel()` fait defiler les options
  (`browser: select scroll name=<n> top=<t> vis=<v>`) au lieu de la page.
- Clavier dans la liste ouverte : haut/bas deplace le choix
  (`browser: select move name=<n> value=<v>`), Entree/Espace choisit
  (`browser: select pick name=<n> value=<v>`), Echap ferme sans choisir
  (`browser: select close name=<n>`). Sur un `<select>` ferme et focalise,
  Entree/Espace ouvre la liste.
- `<label for>` d'un `<select>` non multiple ouvre la liste (en plus du focus) ;
  une option `selected` est le choix de depart.
- `tools/tests/edge-forms-select.py` (QEMU, port 8087) : 16 options, label qui
  ouvre, molette (top=2), clic sur l'option 12 (v12, au-dela de 8), Tab puis
  Entree soumet GET `long=v12` recu par le serveur, retour, fleches v2 puis v3
  + Entree, Echap sans choix, petit select `selected=C` puis clic A. Resultat
  `EDGE FORMS SELECT TEST OK`.
- Captures reelles 1024x768 ouvertes a l'oeil :
  `captures/edge-forms-select-top.png` (page) et
  `captures/edge-forms-select-open.png` (liste 16 options ouverte, defilee de
  Option 3 a Option 12, pouce visible).
- Limites inchangees : pas de `<select multiple>` a la molette, pas de
  recherche par frappe dans la liste, pas de glisser-deposer de texte ni
  copier/coller dans les champs.

## Lot navigateur 0.1.865 (JS moderne, CSS libcss, glyphes Fluent)

Base : main 0.1.864. Integration du lot 0.1.861 sur main 0.1.864 ; version
0.1.865. Le moteur JavaScript maison (Duktape + transformateur
ES2015 -> ES5) progresse sur de vraies pages, le CSS libcss couvre de nouveaux
cas et les pictogrammes de la barre d'outils ne sont plus des masques 9x9.

- Transformateur `src/browser/js/js_modern.h` : declarations mixtes
  (`var a=..., [x]=...`), cles d'objet citees (`["key"]`), affectations par
  motif, `@layer`, `:is()/:where()/:not()`, pools et GCSS_LINKS cote rendu.
- Franceinfo (https://franceinfo.fr/, QEMU, 120 s) : avant ce lot
  `js: scripts=64 ok=48 erreurs=16 time=63760ms` ; apres
  `js: scripts=64 ok=58 erreurs=6 time=86050ms`. La page garde son CSS
  (`css=libcss sheets=4`, 2793 noeuds, hauteur 45686) et s'affiche stylee
  (`captures/browser-franceinfo-0.1.861.png`, capture reelle regardee).
  Erreurs restantes : 3 composants webpack (`addBannersLoading`, `.default`),
  `anchor-nav`, `page-2e54dba8` et module cmp ; budget JavaScript porte a
  8000 ticks pour laisser les 64 scripts se terminer.
- YouTube (https://www.youtube.com/) : porte d'entree 956520 octets, titre
  `YouTube - Accueil`, texte `ytInitialData` (29 lignes), pas de rendu CSS
  complet ni de lecture video (SPS H264 toujours hors lot) ;
  `captures/browser-youtube-0.1.861.png`.
- GitHub : route `github clean html` existante inchangee (page synthetique
  stylee), toujours validee par `edge-v2-real` (HTTP/2).
- Pictogrammes : `tools/assets/mkbrowsericons.py` genere 14 glyphes 16x16
  (masques alpha) depuis `resources/fonts/Segoe Fluent Icons.ttf` dans
  `src/browser/render/browser_icons.h` ; `browser_gfx_ui.c` utilise
  `gfx_icon`/`gfx_icon_s`/`gfx_icon_blend` pour barre d'outils, rail lateral,
  onglets et suggestions. Le masque generique `gfx_mask` reste pour le logo
  GitHub de `browser_sites.c`. Capture `captures/edge-modern.png` regardee :
  glyphes nets, pas de chevauchement.
- Tests : `edge-modern` OK (vars=22), `edge-libcss` OK (`css=libcss sheets=4
  h=1491 grid=5/15 media=2/4 bgimg=4 gplace=5 calc=3 dense=1`), `edge-forms`
  OK, `edge-forms-select` OK, `edge-v2-real` OK (3 sites HTTPS, http2=1).
  `edge-fidelite` echoue toujours avant le navigateur (aucune ligne
  `browser: title Fidelite rendu`, journal limite au bureau) : defaut de
  harnais/environnement anterieur a ce lot.
## Lot navigateur 0.1.864 : trois manques de rendu et un ecart Edge

Base : main 0.1.863 (`1e2aeffa`, rebase apres les lots DOOM, cmd 21, base Unix
et WinCraft), issue #282, branche `freebuff/navigateur-edge-0.1.859`. Test :
`tools/tests/edge-render2.py` (serveur local port 8087, QEMU), captures
reelles avant sur l'ISO 0.1.858 et apres sur l'ISO 0.1.864, ouvertes a l'oeil.

### 1. `:checked` reel (avant/apres)

- Avant : `lc_node_is_checked` et `g_match_compound` ne lisaient que
  l'attribut `checked` ; cocher une case ne changeait aucun style.
- Apres : `g_node_is_checked()` lit l'etat vivant de `g_fields` pour
  checkbox/radio (repli attribut), branche dans libcss et dans le selecteur
  maison ; les regles `:checked` sont re-appliquees apres libcss et le clic
  journalise `browser: checked field=<nom> value=<0|1>`.
- Preuve : `render2-before-checked*.png` (radio non colore, case grise) /
  `render2-after-checked.png` (case cochee, fond vert ; radio coche, fond
  violet), journal `checked=1` puis `checked=2`.

### 2. `@supports` correct (avant/apres)

- Avant : heuristique `have=1` par defaut, `(display: nonsense)` accepte ;
  de plus ses regles etaient perdues sous libcss.
- Apres : grammaire reelle `not`/`and`/`or`/parentheses et evaluation par
  declaration (liste de proprietes gerees, valeurs `display` connues, refus
  de `nonsense`/`subgrid`/`dvh`...) ; les regles retenues sont re-appliquees
  apres libcss comme `@media`. Journal `supports=<retenues>/<total>`.
- Preuve : `render2-before-supports.png` (aucun bloc) /
  `render2-after-supports.png` (vert `display:grid`, bleu
  `not (display:nonsense)`, orange `(flex and sticky) or nonsense` ; le bloc
  `(display:nonsense)` reste absent), journal `supports=3/4`.

### 3. SVG inline (avant/apres)

- Avant : `<svg>` et ses enfants etaient des elements generiques, aucun pixel.
- Apres : le sous-arbre SVG est serialise depuis le DOM puis rasterise par le
  decodeur SVG existant (`svg_decode` via `jpeg_decode_ex`) dans un slot image
  (`inline-svg:<hash>`), dimensions `width`/`height`/`viewBox`, journal
  `gfx: svg inline <l>x<h> <octets>` et compteur `svg=N`.
- Preuve : `render2-before-svg.png` (texte seul) / `render2-after-svg.png`
  (fond bleu clair, cercle vert, carre orange, texte apres), `svg=1`.

### 4. Ecart Edge : double-clic sur la zone vide de la bande d'onglets

- Avant : le double-clic sur la partie vide de la bande d'onglets ne faisait
  rien (`render2-before-edge.png`, un onglet).
- Apres : un double-clic (meme case, <= 600 ms) ouvre un nouvel onglet comme
  Edge ; journal `browser: tab strip dblclick` puis `browser: tab new 2/2`
  (`render2-after-edge.png`, deux onglets). Un clic simple et les controles
  (onglets, `+`, boutons de fenetre) gardent leur comportement.

### 5. HTTP/2 : limite documentee, pas d'extension dans ce lot

Le client HTTP/2 navigateur reste mono-flux volontairement : le noyau ouvre un
flux par requete et `http.c` ne garde qu'un flux actif pour le navigateur ; le
multiplexage, la priorite et PUSH_PROMISE demanderaient un ordonnanceur de
flux, le controle de flux par flux et l'ecriture des trames associees cote
navigateur, hors d'un lot de rendu. HPACK (compression d'en-tetes) est deja
en place ; pas d'`Accept-Encoding` HTTP/2, POST borne, repli HTTP/1.1 si ALPN
ne negocie pas h2. La limite precise reste celle du lot 0.1.844 ci-dessus.

### 6. Tests et limites

- `edge-render2.py` : rc=0 sur l'ISO locale 0.1.864 (et sur l'ISO de release,
  voir rapport), captures avant rc=0 sur l'ISO 0.1.858.
- Suite locale 0.1.864 : 17/17 rc=0 (`tar_tests`, `test-python.py` 72
  marqueurs, `edge-v2`, `edge-v2-real`, `edgechrome`, `edgecss`,
  `edge-fidelite`, `browserjs`, `tls`, `tlscert`, `browserhttps`,
  `https_real`, `navigateur-lot2`, `navigateur-lot3`, `dlprogress`,
  `edge-forms`, `edge-render2`) ; `edge-v2.py` suit la liste deroulante
  clavier 0.1.858 (Espace ouvre, Bas puis Entree choisit).
- Limites : SVG inline ne couvre que le sous-ensemble du decodeur SVG
  (pas de `<foreignObject>`, pas de styles SVG par feuille externe, texte SVG
  limite) ; `@supports` evalue une liste finie de proprietes/valeurs connues
  (une propriete inconnue est declaree non supportee, comportement voulu).

## Lot navigateur 0.1.883 : iframe enfant reel, canvas 2D, SVG inline et details/summary

Base : main 0.1.882 (`00d6eba2`), issue #295, branche
`freebuff/navigateur-rendu-0.1.883`. Test : `tools/tests/edge-render3.py`
(serveur local port 8088, QEMU), captures reelles avant sur l'ISO de release
0.1.880 et apres sur l'ISO 0.1.883, ouvertes a l'oeil.

### 1. iframe : document enfant reel (avant/apres)

- Avant : la balise `iframe` tombait sur le lecteur video factice (cadre sombre
  avec triangle de lecture), aucun document enfant n'etait demande au serveur
  (`render3-before-iframe.png`, journal serveur sans `/child.html`).
- Apres : `iframe_expand_page()` dans `browser.c` lit `src`, `width`, `height`,
  telecharge le document enfant en HTTP/HTTPS (`fetch_sync`), reprend son
  `<body>` et son `<style>` (place dans le `<head>` parent) et remplace la
  balise par un cadre borde `div.wc-iframe` de 300x120 ; journal
  `browser: iframe child url=http://10.0.2.2:8088/child.html bytes=340` ;
  `/child.html` est bien recu par le serveur. Capture
  `render3-after-iframe.png` : carte bleue, texte rouge gras et texte vert du
  document enfant, aucun triangle de lecture.
- Limite : DOM et CSS partages, pas de contexte JavaScript ni de viewport
  separe ; un seul `<style>` par enfant, 4 iframes maximum par page.

### 2. canvas 2D avec dessins reels

- Le chemin `getContext('2d')` de `js_prelude.h`/`browser_js.c` et
  `GI_CANVAS` du moteur de rendu etaient deja presents sur main 0.1.882 ;
  ce lot ajoute la preuve par capture et le compteur `canvas=N` dans
  `browser: gfx modern`.
- Capture `render3-after-canvas.png` : fond bleu clair, carre vert a bord
  rouge, disque violet et texte « dessin JS » dessines par le script ; journal
  `canvas=1` (`render3-before-canvas.png` montre deja le meme rendu sur 0.1.880,
  la matrice etant en retard).

### 3. SVG inline (rappel de preuve)

- Le rendu SVG inline livre en 0.1.864 reste operationnel : capture
  `render3-after-svg.png` (fond jaune, cercle bleu, carre vert), journal
  `gfx: svg inline 180x100` et `svg=1` (`render3-before-svg.png` sur 0.1.880
  montre le meme rendu).

### 4. Ecart Edge : `<details>/<summary>` interactif (avant/apres)

- Avant : le contenu du `<details>` restait toujours visible et un clic sur
  `summary` ne faisait rien (`render3-before-edge-details-avant.png`, aucune
  ligne `details toggle`).
- Apres : etat ouvert = attribut `open` XOR bit de bascule par noeud
  (`g_details_xor`), `summary` force en bloc (`libcss` le laissait en ligne),
  contenu masque quand ferme, fleche `>`/`v` peinte, zone de clic enregistree
  (`g_det_hits`) et clic qui bascule avec journal
  `browser: details toggle open=1` ; etat remis a zero quand le document
  change. Captures `render3-after-edge-details-avant.png` (contenu masque,
  fleche `>`) et `render3-after-edge-details.png` (contenu vert visible,
  fleche `v` apres clic).

### 5. HTTP/2 : mono-flux justifie dans `docs/browser/HTTP2.md`

- Le client navigateur reste mono-flux ; la justification noir sur blanc et
  la preuve `edge-v2-real.py` (`http2=1` sur 3 sites HTTPS reels) sont dans
  `docs/browser/HTTP2.md`.

### 6. Tests et limites

- `edge-render3.py` : rc=0 sur l'ISO locale 0.1.883 ; mode avant
  `WC_RENDER3_BEFORE=1` rc=0 sur l'ISO de release 0.1.880 (iframe sans enfant,
  details sans bascule).
- Rejeu sur l'ISO de release v0.1.883 telechargee
  (`windclone-v0.1.883.iso`, sha256
  `dcf18f2664ef4059a18892e1e0b949c3819e9b84066c2208552c589ae1e993ee`,
  `sha256sum -c SHA256SUMS` OK) : 14/14 rc=0 :
  `tar_tests` (261 passed, 0 failed), `test-python.py` (90 marqueurs,
  `PYTHON TEST OK`), `edge-v2`, `edge-v2-real` (`EDGE V2 REAL HTTPS OK
  (3 sites, http2=1)` : example.com, github.com/cameleonnbss/windclone,
  fr.wikipedia.org/wiki/Windows_11), `edgechrome`, `edgecss`,
  `edge-fidelite` (`EDGE FIDELITE TEST OK`), `edge-forms`
  (`EDGE FORMS TEST OK`), `browserjs`, `tls`, `tlscert`, `browserhttps`,
  `https_real`, `dlprogress`.
- Limites : iframe sans document isole ni JS/viewport propre ; SVG inline
  limite au sous-ensemble du decodeur SVG ; canvas 2D limite aux operations
  exposees par `js_prelude.h` ; HTTP/2 navigateur mono-flux.

## Lot navigateur 0.1.903 : onglets, recherche dans la page et zoom (suite)

Base : main 0.1.902 (`185d511`), lot integre sur main en 0.1.903.
Les onglets (`Ctrl+T`/`Ctrl+W`/`Ctrl+Tab`, 4 maximum, page et historique
propres a chaque onglet), la recherche `Ctrl+F` et le zoom
`Ctrl+plus`/`Ctrl+moins`/`Ctrl+0` (niveaux 50..200 %, memoire par site) sont
en place sur cette base ; ce lot corrige ce qui manquait encore pour que la
recherche atteigne reellement le resultat courant dans le rendu graphique :

- `src/browser/render/browser_gfx_ui.c` : `gfx_find_scroll_current()` recentre
  le defilement de la page (en lignes de 11 px) sur le resultat courant a
  partir de la position pixel de l'element `GI_TEXT` ; journal
  `browser: find current i/N y=Y scroll=S`. La barre affiche la position
  `i/N` (`2/7`) et non plus seulement le total.
- `src/browser/render/browser_gfx.c` : le compteur d'occurrences de peinture
  (`g_paint_find_ord`) reste aligne quand un element texte est elimine par le
  culling ; le resultat courant (orange) et les autres (jaune) restent justes
  apres un defilement. `browser_gfx_ui.c` : `g_gfx_seen` marque le rendu
  graphique actif.
- `src/browser/browser.c` : `render_screen()` recalcule `nlines` depuis la
  hauteur de page graphique (`g_page_h`) avant de borner `scroll`, pour qu'un
  saut vers un resultat bas ne soit pas ramene a l'ancienne hauteur texte.

Preuve QEMU dediee `tools/tests/edge-tabs-find-zoom.py` (port 8088, journal
`/tmp/wc-edge-tabs-find-zoom.log`, serveur local long.html/page2/page3) :
- zoom : le bloc rouge de 200x40 px passe de 8 000 px a 12 500 px a 125 %,
  puis revient a 8 000 px apres `Ctrl+moins` puis `Ctrl+0` (mesure sur les
  captures reelles) ;
- `Ctrl+F` sur « aiguille » : 7 resultats, 539 px jaunes et 540 px orange
  surlignes, Entree x4 -> `find next 5/7`, `find current 5/7 y=889 scroll=69`,
  resultat courant (orange) visible a l'ecran ; Echap ferme ;
- onglets : `Ctrl+T` -> onglet 2/2, `Ctrl+L` page2, `Ctrl+Tab` -> onglet 1/2
  avec long.html restaure, navigation vers page3 puis retour arriere ->
  long.html ; retour dans l'onglet 2 sans effet (une seule page) ; `Ctrl+W`
  ferme l'onglet actif et revient sur l'autre.
- resultat : `EDGE TABS FIND ZOOM TEST OK` (rc=0) ; captures reelles
  `captures/edge-tabs-find-zoom-{100,125,find,find-next,retour}.png` (1024x768)
  ouvertes a l'oeil apres le passage du test (zoom 125 % visible sur le titre
  et le bloc, surlignage jaune/orange, resultat courant centre apres Entree).

Limites : 4 onglets maximum ; le zoom est global au site (pas par onglet) ;
la recherche ne gere pas encore Maj+Entree pour le resultat precedent.
(`Ctrl+Shift+Tab` est distinct depuis 0.1.911 : sequence xterm `ESC [ Z`,
et `Ctrl+P` ouvre l'apercu d'impression.)

## Lot navigateur 0.1.907 : telechargements, favoris et recherche locale

Base : main 0.1.906 (`f02e33a`), lot integre sur main en 0.1.907.
Ce lot complete ce qui manquait a l'usage reel du navigateur :

- Telechargements : un lien `<a download href="...">` est marque dans le
  rendu graphique (`g_href_dl`, `g_href_register_ex`) et un clic dessus lance
  `download_url()` au lieu de naviguer ; le panneau Telechargements s'ouvre
  avec la carte de progression (nom, barre, pourcentage, vitesse, Pause /
  Annuler) puis la liste affiche le nom, la taille, la date, l'etat
  `Termine` / `Echec` et le bouton `Ouvrir` (bouton et nom décales hors de la
  barre laterale). Les echecs sont persistes dans `/browser.ini`
  (`[downloadfail]`) et reaffiches avec l'etat `Echec` apres redemarrage ;
  les entrees reussies restent lues sur le disque dans `/Telechargements/`.
  Les zones de clic Pause/Annuler suivent la nouvelle position des boutons.
- Favoris : `Ctrl+D` ajoute toujours titre + URL dans la barre sous la barre
  d'adresse ; le clic droit sur un element de la barre le supprime
  (`browser: favorite remove ...`) en plus de la page `about:favoris`. Le
  chargement au demarrage journalise `browser: favorites loaded N` et les
  favoris restent dans `/browser.ini` (`[bookmarks]`).
- Recherche : `/browser.ini` accepte une section `[search]` avec `url=...`
  (prefixe du moteur, par defaut DuckDuckGo HTML si vide) ; un mot sans point
  ni barre oblique tape dans la barre d'adresse interroge ce moteur local
  (`browser: address search <url>`), tandis qu'une vraie URL garde la
  navigation normale. La valeur est conservee par `ini_save()`.
- Harnais QEMU : `tools/qemu/qemu-desktop.py` mappe `[` et `]` dans `KEYMAP`
  pour taper les noms de sections de `/browser.ini` depuis le terminal.

Preuve QEMU dediee `tools/tests/edge-downloads-favoris-recherche.py` (port
8091, serveur local page.html/f2.html/fichier.bin/search, deux demarrages sur
le meme disque) :
- `<a download href="/fichier.bin">` : le serveur sert 400 000 octets, le
  panneau s'ouvre, la capture de progression montre la carte
  `Telechargement : fichier.bin` a 7 % (33 Ko/s), puis la liste affiche
  `fichier.bin 400000 o ... Termine` avec `Ouvrir` et `Supprimer` ;
- barre d'adresse : `ordinateur` (mot seul) -> `browser: address search
  http://10.0.2.2:8091/search?q=ordinateur` et page `Recherche locale:
  ordinateur` ; `http://10.0.2.2:8091/f2.html` navigue normalement ;
- favoris : `Ctrl+D` sur page.html puis f2.html -> deux elements dans la
  barre ; clic sur le premier -> `Page Telechargement`, clic sur le second ->
  `Favori Deux` ;
- redemarrage : `browser: favorites loaded 2`, `edge://downloads` relit
  `/Telechargements` sur le disque (`fichier.bin 400000 o TERMINE`), puis un
  clic droit sur le second favori le supprime (`browser: favorite remove
  http://10.0.2.2:8091/f2.html`) ;
- resultat : `EDGE DOWNLOADS FAVORIS RECHERCHE TEST OK` (rc=0) ; captures
  reelles `captures/edge-downloads-favoris-1-page.png`,
  `-2-progression.png`, `-3-liste-termine.png`, `-4-recherche-locale.png`,
  `-5-deux-favoris.png`, `-6-clic-favori-1.png`, `-7-retour-favori-2.png`,
  `-8-favoris-recharges.png`, `-9-fichier-sur-disque.png`,
  `-10-suppression-clic-droit.png` (1024x768) ouvertes apres le passage du
  test.

Limites : un seul telechargement actif a la fois (pas de file parallele) ;
`<a download>` n'utilise pas l'attribut `download="nom"` pour renommer le
fichier ; le moteur de recherche local de test n'est actif que si
`/browser.ini` contient `[search] url=...` (DuckDuckGo HTML par defaut) ;
la suppression par clic droit n'affiche pas de menu contextuel.

## Lot navigateur 0.1.911 : historique, plein ecran, impression et onglets

Base : main 0.1.910 (`f9d28d4`), lot integre sur main en 0.1.911.

- Historique : `Ctrl+H` ou `edge://history` ouvre `about:historique` ; la
  page liste les 24 dernieres pages (titre, URL, date `AAAA-MM-JJ HH:MM`,
  la plus recente en haut), un formulaire de recherche filtre la liste
  (`about:historique?q=...`), un lien `Supprimer` par entree
  (`about:historique-del:<i>`, `history_delete_idx`) et `Effacer tout`
  (`about:vider`, `history_clear_all`). Les entrees sont dans `/browser.ini`
  (`[recent]`, `date=`), donc rechargees au demarrage. La restauration des
  onglets au demarrage ne reajoute plus les pages dans l'historique
  (`session_restoring`). `resolve_link()` laisse passer `about:`, `edge:`,
  `file:`, `data:` et `ytsearch:` sans les prefixer par le proxy.
- Plein ecran : `F11` appelle `desktop_toggle_fullscreen` ; cote navigateur
  `g_fullscreen` masque la barre d'adresse, les onglets et les favoris,
  la page occupe tout l'ecran (`g_body_y`, `g_page_x` deviennent dynamiques,
  `GFX_BODY_Y`/`GFX_PAGE_X`). `F11` a nouveau ou `Echap` restaure la
  geometrie exacte. Cote noyau, `shell.c` etire la trame du programme sur
  toute la hauteur en plein ecran (`surf_draw_ex` et
  `shell_program_map_rect` ne reservent plus la grille de texte du stdout).
- Impression : `Ctrl+P` ouvre l'apercu `gfx_draw_print` (modele texte
  `PRINT_COLS 48`, `PRINT_ROWS 32`, 480 lignes max, pagination A4 avec
  `Precedent`/`Suivant`, compteur `X / N pages A4`, `Fermer`) ; le bouton
  `Enregistrer dans /Documents` ecrit un PDF 1.4 valide
  `/Documents/impression-<slug>.pdf` (Helvetica, MediaBox A4 595x842) et
  journalise `browser: print saved <chemin> pages=N bytes=B`.
- Onglets arriere-plan : `Ctrl+clic` et clic milieu sur un lien ouvrent la
  page dans un onglet en arriere-plan (`tab_load_in_background`) sans changer
  l'onglet actif ni son historique ; a la restauration, une page dont le
  HTML n'a pas ete sauvegarde (limite 1 Kio) est rechargee par son URL
  (`tab_restore_state`) pour eviter un melange de contenus entre onglets.

Preuve QEMU dediee `tools/tests/edge-history-fullscreen-print.py` (port
8092, pages p1/p2/p3 longue, deux demarrages sur le meme disque) :
- `Ctrl+clic` -> onglet 2 en arriere-plan, Page Un reste actif ; clic milieu
  -> onglet 3 en arriere-plan, Page Deux reste actif ;
- `Ctrl+P` -> apercu `9 pages A4` lisible, fichier
  `/Documents/impression-pagetrois.pdf` (12809 octets) ;
- `F11` x2 + `Echap` -> plein ecran active (page sur tout l'ecran, sans
  chrome) puis chrome restaure a l'identique ;
- `Ctrl+H` -> 3 entrees datees, filtre `Deux` -> 1 resultat, suppression
  d'une entree -> 2 entrees, redemarrage -> historique recharge avec 2
  entrees (Page Deux absente) ;
- resultat : `EDGE HISTORY FULLSCREEN PRINT TEST OK` (rc=0) ; captures
  reelles `captures/edge-history-fullscreen-*.png` (1024x768) ouvertes apres
  le passage du test.

Limites : l'apercu et le PDF tronquent le texte source a `BR_LINE_MAX`
(160 lignes) ; le PDF translittere les accents en ASCII ; 4 onglets maximum ;
la restauration de session ne reaffiche pas les entrees supprimees mais
l'onglet ouvert correspondant reste restaure.

## Lot navigateur 0.1.920 : iframe avec JavaScript et viewport separes

Base : main 0.1.913 (`21ad1232`), issue #383, branche
`freebuff/navigateur-iframe-isole-0.1.920`. Test : `tools/tests/edge-render3.py`
(serveur local port 8088, QEMU), captures reelles avant sur l'ISO de release
telechargee 0.1.902 et apres sur l'ISO 0.1.920, ouvertes a l'oeil.

### 1. iframe : contexte JavaScript separe (avant/apres)

- Avant (0.1.902) : le document enfant etait substitue dans la page parente
  et ses `<script>` n'etaient jamais executes (le parent les avait deja
  ignores) ; la capture `render3-before-iframe-isole.png` montre
  « avant js enfant » et le journal n'a aucune ligne `js: console child`.
- Apres (0.1.920) : `iframe_prepare_page()` dans `src/browser/iframe_child.inc`
  telecharge l'enfant, appelle `br_js_run_page()` sur le document enfant seul
  (nouveau heap Duktape, DOM enfant uniquement), puis detruit ce heap
  (`br_js_live_reset()`). Les scripts du parent tournent ensuite sur la page
  parente ou l'iframe est remplacee par un marqueur opaque ; le corps enfant
  n'est injecte qu'apres (`iframe_finish_page()`). Preuve journal :
  `js: console child tag=CHILD parent=null vw=300x120`, puis
  `js: console parent tag=PARENT child=null`, et
  `browser: iframe child url=.../child2.html bytes=... js=1 ok=1 err=0 vw=300 vh=120`.
  Capture `render3-after-iframe-isole.png` : le parent affiche
  `parent js tag=PARENT child=null`, l'enfant affiche
  `enfant js tag=CHILD parent=null vw=300x120`.

### 2. iframe : viewport separe et defilement interne (ecart Edge)

- Avant : le contenu enfant debordait dans la page (fond jaune sur toute la
  page, aucun cadre a hauteur fixe, pas de barre de defilement).
- Apres : le cadre est un conteneur fixe
  `div.wc-iframe` (`width:Wpx;height:Hpx;box-sizing:border-box;overflow:auto`)
  avec un fils `.wc-iframe-doc` de largeur 100 % ; l'enfant est mis en page a
  la largeur du cadre et defile seul. La molette dans le cadre journalise
  `browser: scrollbox 1 scroll=... max=...` sans faire defiler la page
  parente. Captures `render3-after-iframe-isole.png` (lignes 1-2 visibles,
  pouce en haut) et `render3-after-iframe-isole-scroll.png` (lignes 1-3,
  pouce deplace). `window.innerWidth/innerHeight` de l'enfant valent 300x120
  (`br_js_set_viewport()`), le parent garde ses valeurs.

### 3. iframe : CSS enfant scope (ecart Edge)

- Avant : les regles `<style>` de l'enfant etaient recopiees telles quelles
  dans le `<head>` parent ; `.t{color:#b91c1c}` de l'enfant colorait le
  `PARENT` du parent en rouge (`render3-before-iframe-isole.png`).
- Apres : `ifr_scope_css()` prefixe chaque selecteur par `.wc-iframe-doc`
  (et remplace `html`/`body`/`:root` par `.wc-iframe-doc`), y compris dans
  `@media`/`@supports`/`@layer` ; le `PARENT` reste bleu et le `CHILD` est
  rouge. Les styles sont injectes dans un `<style>` du `<head>` apres les
  scripts parent.

### 4. Tests et limites

- `edge-render3.py` : rc=0 sur l'ISO locale 0.1.920 (iframe simple, iframe
  isole + molette, canvas 2D `canvas=1`, SVG inline, details/summary) ; mode
  avant `WC_RENDER3_BEFORE=1` rc=0 sur l'ISO de release 0.1.902
  (`before iframe isole: child console=False js_fields=False`).
- Limites : pas de navigation interne de l'enfant ni de `postMessage` ;
  `window.parent`/`top` restent l'objet global de l'enfant ; CSS scope limite
  aux selecteurs simples et `@media`/`@supports`/`@layer` ; 4 iframes maximum
  par page, 512 Kio par document enfant, pas de `srcdoc`/`sandbox` ; un seul
  `<style>` par enfant reste la limite pratique en taille (192 Kio cumules).
- HTTP/2 inchange (mono-flux) ; preuve `http2=1` rejouee sur l'ISO de release
  0.1.920 (voir `docs/browser/HTTP2.md`).

## Lot navigateur 0.1.943 : ecart Edge `<dialog>` et verification iframe

Base : main 0.1.942 (`7e533128`), issue #478, branche
`freebuff/navigateur-edge-0.1.943`. Rejeu sur l'ISO locale 0.1.943
(`windclone-0.1.943.iso`, sha256
`9b776972c1979d73d4d3d1876cecd1f85b7d9dfc3da2e9eb27c12ef58122552c`) : la
file GitHub Actions reste saturee (192 runs en file), donc l'ISO de release
n'est pas jointe a la release v0.1.943.

### 1. iframe isole 0.1.920 verifie sur 0.1.943

- `tools/tests/edge-render3.py` sur l'ISO locale 0.1.943 : rc=0, avec
  `browser: iframe child url=.../child2.html ... js=1 ok=1 err=0 vw=300 vh=120`,
  `js: console child tag=CHILD parent=null vw=300x120`,
  `js: console parent tag=PARENT child=null`, `browser: iframe finish frames=1`
  et molette -> `browser: scrollbox 1 scroll=...`.
- Captures copiees dans `docs/screenshots/` : avant
  `render3-before-iframe-isole.png` (ISO de release 0.1.902 : PARENT rouge
  par fuite CSS, script enfant non execute, fond jaune sur toute la page,
  aucun cadre) et apres `render3-after-iframe-isole.png` (ISO locale 0.1.943 :
  PARENT bleu, CHILD rouge dans cadre 300x120 jaune avec barre de defilement,
  `enfant js tag=CHILD parent=null vw=300x120`). Les deux captures ont ete
  ouvertes a l'oeil.

### 2. Ecart Edge `<dialog>` : mesure avant/apres

- Avant (ISO locale 0.1.920, `WC_RENDER3_BEFORE=1`, rc=0) : la page
  `/dialog.html` contient un `<dialog open>` (note jaune de 220 px) et un
  `<dialog>` ferme (bloc rouge de 200 px). Aucun des deux n'est mis en page :
  le dialogue ouvert manque a l'ecran, comme le contenu ferme ; journal
  `h=290` (minimum de page) et pas de compteur `dialog=`. Cause : libcss n'a
  pas de style HTML par defaut pour cette balise et la laissait en ligne,
  ses enfants bloc n'etant alors pas mis en page.
- Apres (0.1.943) : `g_style_ua()` et `g_style_for()` dans
  `src/browser/render/browser_gfx.c` forcent `<dialog>` en bloc bordé quand
  `open` est present (fond blanc, bord 1 px #767676, coins 6 px, padding
  12/14 px, marges 10 px) et en `display:none` sinon. Journal
  `dialog=1 dialogclosed=1` et `h=332` (note ouverte 220 px + padding + bord ;
  le bloc ferme de 200 px n'ajoute rien) ; la capture montre la boite jaune
  bordee « dialogue ouvert » sans le contenu ferme.
- Test : `tools/tests/edge-render3.py` rc=0 sur l'ISO locale 0.1.943 ; mode
  avant rc=0 sur 0.1.920 (`before dialog: h=290 open=False closed=False`).
  Captures `docs/screenshots/render3-{before,after}-dialog.png` ouvertes a
  l'oeil.
- Limites : pas de fermeture par Echap ni de formulaire `method=dialog` ;
  `showModal()`, `show()`, `close()` et `::backdrop` (couleur et opacite via
  `background`/`background-color` en hex, rgb() ou rgba()) sont fournis depuis
  0.1.961 (voir lot 0.1.961 ci-dessous).

## Lot reduit 0.1.924 : Ctrl+Shift+T et pile des onglets fermes

Base : main 0.1.923 (`d336092`), lot integre sur main en 0.1.924.

- `Ctrl+Shift+T` (`tab_reopen`) depile une pile LIFO de 8 onglets fermes
  (`closed_store[8]`, `closed_hist[8][BR_HIST_MAX]`). Chaque entree garde la
  page sauvegardee (`tab_store`), l'adresse, le titre, l'historique
  avant/arriere (`hist`, `hist_pos`) et l'etat muet. Fermeture par `Ctrl+W`,
  clic sur la croix, clic milieu ou menu d'onglet alimente la meme pile
  (`closed_capture`, `closed_capture_of`) ; au-dela de 8 entrees, la plus
  ancienne est oubliee.
- `BR_TAB_MAX` passe a 8 pour permettre de rouvrir plusieurs onglets a la
  suite ; la bande d'onglets se resserre (largeur minimale 48 px) et affiche
  `MAXIMUM 8 ONGLETS` si elle est pleine.
- Pile vide : le journal affiche `browser: tab reopen none`, un bandeau
  court `AUCUN ONGLET FERME A ROUSVRIR` s'affiche 1,8 s en bas de la page
  (et la barre d'etat texte prend le meme message) ; le navigateur reste
  utilisable. `tab_restore_state` remet `ui_newtab`/`ui_sidebar` a 0 pour que
  la page restauree s'affiche au lieu de l'accueil nouvel onglet.

Preuve QEMU dediee `tools/tests/edge-tab-reopen-stack.py` (port 8094, une
session) : 3 pages ouvertes (l'onglet 1 a deux pages d'historique p1a -> p1b),
3 fermetures `Ctrl+W` (p3, p2, p1b), 3 `Ctrl+Shift+T` qui rouvrent dans
l'ordre inverse p1b (`history=2/2`, retour vers p1a verifie), p2 puis p3 ;
un 4e `Ctrl+Shift+T` sur pile vide affiche le message puis une navigation
`Ctrl+L` vers p1a reussit. Resultat `EDGE TAB REOPEN STACK TEST OK` ; captures
reelles `captures/edge-tab-reopen-stack-*.png`.

Limites : la pile n'est pas persistee dans `/browser.ini` (vidage au
redemarrage) ; les entrees non sauvegardees (nouvel onglet vide) ne sont pas
empilees comme avant.

### 3. Rejeu des 14 suites sur l'ISO locale 0.1.943

Commande : chaque suite sur `windclone-0.1.943.iso` (sha256
`9b776972c1979d73d4d3d1876cecd1f85b7d9dfc3da2e9eb27c12ef58122552c`) via
`timeout 480 python3 tools/tests/...` ou `tools/qemu/qemu-desktop.py <iso> <scenario>`,
sauf `tar_tests` : `sh tests/host/tar_tests.sh build`. Resultats : 10 rc=0,
4 rc=1.

| Suite | rc | Sortie cle |
|---|---|---|
| `edge-v2.py` | 0 | `EDGE V2 TEST OK` (9 ok, deux onglets) |
| `edge-v2-real.py` | 1 | example.com et github.com ok `http2=1` ; echec wikipedia : OOM `pmm_alloc_frame exhausted (free 0 frames)` dans `/bin/browser` (pid 50, t=77s) |
| `edgechrome` | 0 | `edgechrome` ok (onglets, menu, raccourcis, fenetre) |
| `edgecss` | 0 | `flex=1/6 grid=1/6 media=1/2 fixed=1 sticky=1 shadow=6 fontface=1` |
| `edge-fidelite.py` | 1 | rendu/grille/formulaires ok ; echec wikipedia : OOM `pmm_alloc_frame exhausted` |
| `edge-forms.py` | 0 | `EDGE FORMS TEST OK` |
| `browserjs` | 1 | `js.html` ok (`title JS WindClone`) ; echec `huge.html` : OOM `pmm_alloc_frame exhausted` a t=45s |
| `tls` | 0 | `TLS CERT REJECT OK` |
| `tlscert` | 0 | `TLS CERT BROWSER OK` |
| `browserhttps` | 0 | `https: status 2` |
| `https_real` | 0 | example.com et github.com `https: status 2` |
| `dlprogress` | 1 | `download cancel click` non journalise aux deux passages (telechargement deja a 100 % avant le clic, delai QEMU ; `slow.bin` termine 524288 o) |
| `test-python.py` | 0 | `PYTHON TEST OK (90 script markers, MicroPython via /bin/sh)` |
| `tar_tests.sh` | 0 | `tar host tests: 261 passed, 0 failed` |

Cause des OOM : sur main 0.1.942, l'initrd fait 76 646 400 octets
(597 fichiers) contre 71 905 280 (582 fichiers) sur l'ISO 0.1.920 et le PMM
ne laisse que 6 952 frames libres au boot (contre 9 140 sur 0.1.920, QEMU
`-m 512`) ; `rootfs/tmp/lot23big.txt` (4 570 907 octets, fixture cmd lot 23)
en est la principale hausse. Controle : `edge-v2-real.py` sur l'ISO 0.1.920
locale passe rc=0 (`EDGE V2 REAL HTTPS OK (3 sites, http2=1)`). Aucun
changement memoire n'est fait dans ce lot.

### 4. Fusion sur main 0.1.945 et ISO finale 0.1.946

Apres le rejeu ci-dessus, main a avance jusqu'a 0.1.945 (Corbeille visible,
WinCraft 0.1.943/0.1.944) ; `0.1.943` etait deja pris par WinCraft. La
branche a fusionne `main` sans reecriture et `version.h` passe a `0.1.946`.
ISO locale finale reconstruite : `windclone-0.1.946.iso`, 184 688 640 octets
environ, sha256
`11d877cb8cace33f08bb785adf5dbfb8f5207e68c6a3b7ba6b2e81dc65963743`
(`make -j4 windclone.iso` rc=0). `edge-render3.py` rejoue rc=0 sur cette ISO
finale (iframe isole + dialogue). Les rc des 14 suites du paragraphe 3 ont
ete mesures sur l'ISO locale 0.1.943, construite avec le meme code navigateur
et le meme initrd, avant le bump de version.

## Lot navigateur 0.1.961 : rejeu memoire et `showModal()` / `::backdrop`

Base : main 0.1.960 (`e06f89da`), issue #539, branche
`freebuff/navigateur-http2-dialog-0.1.961`.

### 1. Rejeu memoire sur l'ISO 0.1.961 (lots 0.1.947 et 0.1.960)

ISO construite : `windclone-0.1.961.iso`, sha256
`67874d37c59b41a134cae7a8d62439633154d905694b7d6dc9de047e88a5377c`
(`rm -rf build/initrd-root build/windclone.iso && make -j4 windclone.iso`
rc=0). Les suites ont ete rejouees sur l'ISO avant le correctif moteur
(paragraphe 2), avec le meme noyau 0.1.961 :

| Suite | rc 0.1.946 | rc 0.1.961 | Preuve |
|---|---|---|---|
| `edge-v2-real.py` (http2=1) | 1 (OOM) | 0 | `EDGE V2 REAL HTTPS OK (3 sites, http2=1)` : example.com, github.com et fr.wikipedia.org/wiki/Windows_11, tous `code=200 ... http2=1` |
| `edge-fidelite.py` | 1 (OOM) | 0 | `EDGE FIDELITE TEST OK` ; `ok: wikipedia https lourde chargee et defilee` |
| `browserjs` | 1 (OOM) | 0 | `BROWSERJS OK` ; `browser: title Grande Page 600K` (`huge.html` charge) |
| `edgecss` | 0 | 0 | `flex=1/6 grid=1/6 media=1/2 fixed=1 sticky=1 shadow=6 fontface=1` |
| `edgechrome` | 0 | 0 | onglets, menu, raccourcis, fenetre sans cadre |
| `edge-forms.py` | 0 | 0 | `EDGE FORMS TEST OK` |
| `tls` | 0 | 0 | `TLS CERT REJECT OK` |
| `tlscert` | 0 | 0 | `TLS CERT BROWSER OK` |
| `browserhttps` | 0 | 0 | `https: status 2` |
| `https_real` | 0 | 0 | example.com et github.com `https: status 2` |
| `dlprogress` | 1 | 1 | `serial never said browser: download cancel click after byte 103333` : pas un OOM, le clic Annuler arrive apres `download progress 100% ... done` et `download list slow.bin 524288 TERMINE` (delai QEMU) |
| `edge-render3.py` | 0 | 0 | rc=0 sur l'ISO finale apres correctif (iframe isole, canvas, SVG, details, dialog, modal, iframe modal) |

Les trois echecs memoire passent au vert : `wikipedia` et `huge.html` se
chargent (titres `Windows` et `Grande Page 600K`, `http2=1` sur Wikipedia
via `edge-v2-real.py` rc=0). Aucun OOM restant dans ces suites. Seul
`dlprogress` reste rouge pour une raison de chronometrage, pas de memoire.

### 2. Moteur : `showModal()`, `show()`, `close()` et `::backdrop`

- JavaScript (`src/browser/js/browser_js.c`) : `showModal()` pose `open` et
  `data-wc-modal=1`, `show()` pose `open` seul, `close()` retire les deux ;
  le DOM serialise est reinjecte tel quel dans la page parente et dans le
  document enfant d'iframe (contexte Duktape separe).
- Rendu (`src/browser/render/browser_gfx.c`) : `g_dialog_modal()` detecte le
  dialogue modal ; il passe en `position: fixed`, z-index 10, centre
  horizontalement et verticalement (dans le cadre pour un enfant d'iframe) ;
  un `GI_FILL` fixe z-index 8 couvre le viewport (couleur 0x000000, alpha
  110 par defaut). `dialog::backdrop { background: ... }` lit hex, `rgb()`
  et `rgba()` (couleur et opacite). Journal `gfx modern` :
  `dialogmodal=N backdrop=1` (N compte les fonds peints).
- Avant (ISO 0.1.946, `WC_RENDER3_BEFORE=1`, rc=0) : `/dialog2.html`
  (bouton `showModal()` en script) reste vide, `dialog=0 dialogclosed=2
  dialogmodal=0 backdrop=0` ; `/iframe3.html` : le dialogue modal enfant
  n'apparait pas (`js: console child modal` absent).
- Apres (ISO finale 0.1.961, `tools/tests/edge-render3.py` rc=0) :
  `js: console modal open=true modal=1`, `dialog=1 dialogclosed=1
  dialogmodal=1 backdrop=1`, capture `render3-after-dialog-modal.png`
  (fond gris assombri, boite jaune centree) ; dans l'iframe :
  `js: console child modal=1 open=true`, `iframe child ... js=1 ok=1 err=0
  vw=300 vh=120`, `iframe finish frames=1`, `dialogmodal=1`, capture
  `render3-after-iframe-modal.png` (dialogue bleu dans le cadre jaune sur
  fond assombri). Captures copiees dans `docs/screenshots/` :
  `render3-{before,after}-{dialog-modal,iframe-modal}.png`, ouvertes a
  l'oeil.
- HTTP/2 : le navigateur reste mono-flux ; ce lot n'ajoute pas le
  multiplexage navigateur (voir `docs/browser/HTTP2.md`). Le rejeu memoire
  rend de nouveau verte la preuve `http2=1` sur les trois sites reels.

### 3. Non-regression

`edge-v2-real.py` rejoue rc=0 sur l'ISO finale apres correctif ;
`sh tests/host/tar_tests.sh build` rc=0 (`261 passed, 0 failed`) ; les 90
marqueurs `WINDCLONE-PC` de `tools/tests/test-python.py` sont inchanges.

