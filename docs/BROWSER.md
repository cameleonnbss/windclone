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
- Ctrl+clic / Maj+clic : voir le lot suivant.
