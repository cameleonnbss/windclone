# Architecture du navigateur WindClone

Mise a jour : lot 0.1.633 (gumbo-parser).

## Brique integree : gumbo-parser (HTML5)

- Source : https://github.com/google/gumbo-parser, version 0.10.1
  (archive `v0.10.1.tar.gz`), copiee dans `vendor/gumbo/`.
- Licence : Apache-2.0, texte complet dans `vendor/gumbo/COPYING`,
  credit dans `docs/CREDITS.md`.
- Role : le texte HTML de la page est analyse par gumbo-parser, un vrai
  analyseur HTML5 (etat d'insertion, elements implicites `html`/`head`/`body`,
  fermeture automatique de `p`, `li`, `tr`, `td`, correction des balises
  mal imbriquees, entites HTML5, mode texte brut pour `style`/`script`).
- Integration : `g_build_dom()` dans `src/browser/browser_gfx.c` appelle
  `gumbo_parse_with_options()`, puis recopie l'arbre HTML5 dans le pool DOM
  existant (`gd[]`, textes, attributs). L'ancien analyseur a la main reste
  en secours sous le nom `g_build_dom_legacy()` si l'arene est pleine ou si
  l'analyse echoue.
- Portage freestanding : `src/browser/gumbo_port.c` et
  `vendor/gumbo/shim/` fournissent un sous-ensemble minimal de libc
  (`malloc`/`free`, `strcasecmp`, `vsnprintf` nul, `assert` vide) et une
  arene statique de 512 Kio, remise a zero apres chaque page analysee.
  Aucun code n'est modifie dans le parseur lui-meme ; les en-tetes de
  compatibilite sont dans `vendor/gumbo/shim/`.
- Preuve : la ligne de journal
  `browser: gfx modern ... html5=gumbo` est emise apres chaque rendu ;
  scenario `edgechrome`, ISO 0.1.633, capture `captures/edge-gumbo.png`.

## Ce qui reste maison

- Le parseur CSS, la cascade et les styles calcules (`g_css_parse`,
  `g_style_for` dans `src/browser/browser_gfx.c`).
- La mise en page (blocs, en ligne, tableaux, flex/grid partiels) et la
  peinture dans le canevas 612x368.
- Le moteur JavaScript Duktape (MIT, `vendor/duktape/`) et le portage
  `src/browser/browser_js.c`.
- Le client HTTP/TLS du noyau (`src/kernel/net/tls.c`) : TLS 1.2 avec
  verification de la chaine, des dates et du nom d'hote, magasin de racines
  dans `src/kernel/fs/root_store.c` ; ce n'est pas encore une bibliotheque
  TLS tierce (mbedTLS/BearSSL/wolfSSL) portee.
- L'interface Edge : onglets arrondis avec favicons, barre d'adresse,
  barre d'outils, page nouvel onglet, menu trois points, barre laterale,
  theme sombre, fenetre sans cadre (une seule barre de titre).

## Limites connues

- litehtml (BSD-3) n'est toujours pas porte : il demande la bibliotheque
  standard C++ (std::string, std::vector, std::optional, std::function,
  std::unordered_map, etc.) absente du userland freestanding.
- libcss/libdom/hubbub (MIT, NetSurf) ne fournissent pas la mise en page
  ni la peinture ; les porter demanderait aussi de remplacer toute la
  cascade et le layout actuels.
- Le CSS et la mise en page ne sont donc pas encore ceux d'un moteur
  complet ; seule l'analyse HTML est confiee a un moteur libre existant.
