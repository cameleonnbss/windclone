# Gestionnaire des tâches — application Windows 11 (0.1.555)

Le Gestionnaire des tâches (`src/kernel/taskmgr.c`) s'ouvre par
`Ctrl+Maj+Échap`, par la recherche du menu Démarrer ou par la commande
`taskmgr`. Il reprend la fenêtre Windows 11 : bandeau bleu, onglets
**Processus**, **Démarrage** et **Performances**, cartes claires et thème
sombre synchronisé avec le bureau (`desktop_theme()`), contraste élevé respecté.

## Onglet Processus

- **Liste des processus réels** lue par `proc_list` (PID, nom, CPU, priorité,
  mémoire, pile noyau). Le shell et chaque programme lancé (par exemple
  `calc`) apparaissent avec leur consommation réelle.
- **Tri par colonne** : un clic sur l'en-tête **Processus**, **CPU**, **PID**,
  **État** ou **Mémoire** trie la liste ; un second clic inverse l'ordre. Un
  chevron indique la colonne active et le sens. Chaque tri est journalisé
  (`taskmgr: sort cpu asc`, `taskmgr: sort mem asc`, …).
- **Graphique simple** : mini-courbe CPU (12 px de haut) dans l'en-tête,
  alimentée par l'historique `cpu_hist` ; le pourcentage CPU total est rappelé
  à côté.
- **Fin de tâche** : refuse proprement les tâches noyau
  (`taskmgr: cannot end this task`) et tue un programme utilisateur après
  confirmation (`taskmgr: killed`).
- **Actualiser** relit la liste et journalise `taskmgr: refresh`.
- **Utilisateurs** et **Détails** gardent leurs vues existantes.

## Onglet Performances

- Courbes CPU (0–100 %) et mémoire (libre / utilisée / totale) mises à jour
  chaque seconde, avec légende et valeurs (`taskmgr: perf sample …`).
- Cœur unique : le processeur émulé n'expose pas de cœurs séparés, la courbe
  globale est donc la seule courbe CPU réelle. Pas de graphiques par carte
  réseau, GPU ou disque (pas de télémétrie matérielle correspondante).

## Onglet Démarrage

- Liste en lecture seule des entrées de démarrage connues (tâches noyau et
  applications lancées au démarrage) ; **Fin de tâche** y est refusé, comme
  demandé par le test.
- Aucun désactivation persistante n'est proposée : le chargeur de démarrage
  n'a pas de mécanisme d'activation/désactivation par entrée, l'onglet le dit
  au lieu de simuler un interrupteur.

## Thème sombre

- Le thème suit `desktop_theme()` : basculer le bureau en sombre (Paramètres >
  Personnalisation > Couleurs > Sombre) repeint le gestionnaire en sombre sans
  redémarrage ; les couleurs sont relues à chaque trame.

## Test automatique

Scénario QEMU `taskwin11` (`tools/qemu-desktop.py`) sur l'ISO réelle :

1. lance `calc`, ouvre le gestionnaire par `Ctrl+Maj+Échap` et vérifie deux
   processus réels (`shell`, `calc`) ;
2. trie par CPU croissant, décroissant puis par mémoire et vérifie les
   journaux et les captures ;
3. ouvre **Performances** et attend un échantillon `perf sample` ;
4. ouvre **Démarrage**, vérifie qu'aucune fin de tâche n'y tue de processus ;
5. revient sur **Processus**, actualise, ferme ;
6. passe le bureau en thème sombre et rouvre le gestionnaire.

Captures réelles : `captures/taches-processus.png`,
`captures/taches-tri.png`, `captures/taches-performances.png`,
`captures/taches-sombre.png`.
