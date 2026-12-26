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
  `src/kernel/desktop.c` (seule retouche noyau). Scenario `edgemods`, capture
  `captures/edge-mods.png`.
- 0.1.584 : session restauree au redemarrage sans URL : les URL des onglets
  et l'onglet actif sont ecrits dans `[session]` de `/browser.ini` ; au
  lancement `browser` seul, l'onglet actif est recharge et les autres
  s'ouvrent en onglets d'arriere-plan. Historique effacable par le lien
  « Effacer » en tete de la page Historique (menu trois points > Historique) :
  la liste `[history]` est videe et sauvegardee. Scenario `edgenav`, capture
  `captures/edge-nav.png`.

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
- Ctrl+clic et Maj+clic ne s'appliquent qu'aux liens de page ; pas de
  Ctrl+Maj+clic, pas de Maj+clic sur un favori ou l'historique, et une nouvelle
  fenetre s'ouvre sans position ni onglets repris de la fenetre source.
- Cookies par site : le noyau les stocke (`/Users/<user>/cookies.txt`) mais
  le navigateur n'affiche ni n'efface pas les cookies d'un site precis (pas
  d'ecran `about:cookies`). Cache : aucun cache disque de page, chaque visite
  refait la requete. Restauration de session : seules les URL HTTP(S) des
  onglets sont repris (pas l'etat des formulaires, du defilement ni les
  onglets `about:`).
