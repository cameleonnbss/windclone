# HTTP/2 dans le navigateur WindClone : pourquoi le mono-flux reste (0.1.883)

Etat : lot navigateur 0.1.883 (issue #295), base main 0.1.882.

## Decision

Le client HTTP/2 du navigateur reste **mono-flux** : une seule requete active a
la fois sur une connexion. Le client HTTP/2 du noyau sait deja ouvrir et
multiplexer deux flux (chemin `curl`, lot cmd 19 / 0.1.810), mais le chemin
navigateur ne l'utilise pas. Ce lot ne pousse donc pas au-dela du mono-flux ;
il documente la limite et sa preuve.

## Ce qui marche deja

- ALPN `h2` sur TLS pour les requetes navigateur HTTPS
  (`tls_set_http2(secure ? 1 : 0)`, remis a zero dans `st_finish`).
- Trames binaires HTTP/2 et compression d'en-tetes HPACK (RFC 7541), avec des
  bornes explicites : `HPACK_DYN_MAX` 72, `HPACK_NAME_MAX` 128,
  `HPACK_VALUE_MAX` 256 (valeurs tronquees au-dela).
- Memes crochets d'en-tetes qu'HTTP/1.1 : `http_cookie_observe_value()` pour
  `set-cookie`, `http_set_redirect()` pour les 3xx.
- Journal navigateur : `http2=N` ajoute a chaque statut (lu par `browser.c`),
  et `http2=1` pour une page chargee en HTTP/2.
- Repli HTTP/1.1 si ALPN ne negocie pas `h2`.

## Pourquoi le mono-flux reste

1. **Le navigateur charge deja une ressource a la fois.** `fetch_sync()` ouvre
   une requete, attend la reponse complete, puis passe a la suivante (document,
   feuilles, images). Un ordonnanceur multi-flux n'apporterait rien tant que le
   chargeur reste sequentiel.
2. **Le gain demanderait une refonte du chargeur.** Il faudrait un ordonnanceur
   de flux, le controle de flux par flux (fenetres `WINDOW_UPDATE`), l'ecriture
   entrelacee des trames `HEADERS`/`DATA`, l'annulation propre d'un flux et la
   gestion de plusieurs tampons reseau simultanes cote navigateur. C'est hors
   d'un lot de rendu et risque pour la limite CPU de 60 s sous QEMU.
3. **Aucun besoin fonctionnel immediat.** Les pages de reference (example.com,
   GitHub, Wikipedia) se chargent et se rendent avec un flux actif ; le
   navigateur n'utilise ni `PUSH_PROMISE` ni priorite ni `Accept-Encoding`
   HTTP/2 (corps `identity`), et les POST restent bornes comme en HTTP/1.1.
4. **Le client noyau multiplexe deja pour `curl`.** Le code de multiplexage
   existe et est teste par le chemin `curl --http2` ; le navigateur s'en tient
   volontairement a un flux actif par requete.

## Preuve du test (`http2=1`)

Le test reel `tools/tests/edge-v2-real.py` exige pour chaque site
`code=200 .* http2=1` dans le journal du navigateur. Il visite trois sites
HTTPS reels :

- `https://example.com/`
- `https://github.com/cameleonnbss/windclone`
- `https://fr.wikipedia.org/wiki/Windows_11`

Resultat verifie sur l'ISO de release v0.1.883 telechargee
(`windclone-v0.1.883.iso`, sha256
`dcf18f2664ef4059a18892e1e0b949c3819e9b84066c2208552c589ae1e993ee`) :
`edge-v2-real.py` rc=0 avec `EDGE V2 REAL HTTPS OK (3 sites, http2=1)` et,
pour les trois sites, `code=200 ... http2=1`. Le test `browserhttps` (rc=0)
verifie aussi `https: status 200 ... - h2` et `https: stored ... a page
installed from HTTP/2` ; `edge-fidelite` (rc=0) charge Wikipedia en
`alpn=h2` avec `http2=1`.

## Limites precisees

- un seul flux actif a la fois cote navigateur ;
- pas de `PUSH_PROMISE`, pas de priorite de flux ;
- pas d'`Accept-Encoding` HTTP/2 (corps `identity`), POST borne comme en
  HTTP/1.1 ;
- valeurs HPACK tronquees au-dela de 256 octets ;
- repli HTTP/1.1 si ALPN ne negocie pas `h2`.

## Quand reconsiderer

Un vrai multiplexage navigateur ne sera utile qu'avec un chargeur parallele
(plusieurs images ou feuilles en attente simultanement). Il faudra alors
ajouter l'ordonnanceur, le controle de flux par flux et des tests `http2=1`
prouvant au moins deux flux concurrents sur une meme connexion.

## Etat lot 0.1.943 (rejeu ISO locale)

Le multiplexage au-dela du mono-flux n'est toujours pas fait ; la
justification ci-dessus reste valable. Rejeu sur l'ISO locale 0.1.943
(release non jointe, file GitHub Actions saturee) : `edge-v2.py` rc=0 ;
`edge-v2-real.py` rc=1, example.com et github.com repondent bien
`http2=1`, puis fr.wikipedia.org echoue sur OOM memoire du navigateur
(`pmm_alloc_frame exhausted`) avant le titre, donc pas de nouveau verdict
HTTP/2 sur ce lot. L'ISO locale 0.1.920 rejoue `edge-v2-real.py` rc=0 avec
`EDGE V2 REAL HTTPS OK (3 sites, http2=1)`. Voir `docs/browser/BROWSER.md`
lot 0.1.943.

Note finale : fusion main 0.1.945 -> version 0.1.946, ISO locale finale
`windclone-0.1.946.iso` sha256
`11d877cb8cace33f08bb785adf5dbfb8f5207e68c6a3b7ba6b2e81dc65963743` ;
les mesures ci-dessus restent celles de l'ISO locale 0.1.943 (meme code
navigateur).

## Etat lot 0.1.961 : rejeu memoire, mono-flux inchange

Le multiplexage navigateur au-dela du mono-flux n'est toujours pas fait ;
le lot 0.1.961 corrige `showModal()`/`::backdrop` et rejoue la memoire, pas
HTTP/2. Sur l'ISO `windclone-0.1.961.iso` (sha256
`67874d37c59b41a134cae7a8d62439633154d905694b7d6dc9de047e88a5377c`),
`edge-v2-real.py` rc=0 avec `EDGE V2 REAL HTTPS OK (3 sites, http2=1)` :
example.com, github.com et fr.wikipedia.org/wiki/Windows_11 repondent tous
`code=200 ... http2=1` (l'OOM 0.1.946 a disparu avec les lots memoire
0.1.947/0.1.960). Le client HTTP/2 multi-flux du noyau
(`net_start_request_h2_multi`, 2 a 8 flux) n'est toujours pas branche sur le
chargeur du navigateur, qui reste sequentiel.
