# Gestionnaire des tâches — application Windows 11 (0.1.566)

Le Gestionnaire des tâches (`src/kernel/ui/desktop/taskmgr.c`) s'ouvre par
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

- Un vrai mécanisme d'autostart lit `/startup.ini` au démarrage : chaque ligne
  `run=<commande>` est lancée réellement par le shell (`startup: run <cmd>`),
  chaque ligne `off=<commande>` est ignorée (`startup: skipped <cmd>`).
- L'onglet **Démarrage** liste ces applications avec leur état Activé /
  Désactivé, sélection à la souris ou aux flèches ; **A** ou le bouton
  **Ajouter** saisit une commande, **D** / Entrée ou le bouton
  **Activer / Désactiver** bascule l'entrée et réécrit `/startup.ini`.
- Les tâches noyau restent listées en dessous (journal `startup_row pid`) et
  **Fin de tâche** reste refusé hors de l'onglet Processus.
- Le scénario `startup11` crée `calc`, redémarre : `startup: run calc` et la
  fenêtre Calculatrice s'ouvre ; la désactive, redémarre : `startup: skipped
  calc` et aucune fenêtre `calc`. Capture réelle : `captures/taches-demarrage.png`.

## Thème sombre

- Le thème suit `desktop_theme()` : basculer le bureau en sombre (Paramètres >
  Personnalisation > Couleurs > Sombre) repeint le gestionnaire en sombre sans
  redémarrage ; les couleurs sont relues à chaque trame.

## Test automatique

Scénario QEMU `taskwin11` (`tools/qemu/qemu-desktop.py`) sur l'ISO réelle :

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
