# Réparation du disque depuis les Paramètres

Le bouton **Réparer le disque** de la page SYSTEME du Panneau de configuration (commande `control`, ou « Informations système ») lance la vérification et la réparation du système de fichiers du magasin persistant (`/settings.ini`, fichiers, dossiers). Le module vit dans `src/kernel/ui/desktop/repairwin.c` (`repairwin.h`) ; la page SYSTEME de `controlwin.c` l'affiche et lui route clics et clavier.

## Fonctionnement

- L'opération appelle `disk_recovery_fsck()` : elle lit l'en-tête et l'index du magasin sur le disque, retire les entrées corrompues (nom invalide, taille hors limite, décalage non aligné, données hors capacité) et réécrit un index propre.
- Le résultat s'affiche dans le panneau : « Système de fichiers vérifié et réparé. Fichiers valides : N » ou « Échec : aucun disque ou magasin trouvé. »
- Il est journalisé sur le port série : `repair: start device=store`, puis `repair: result status=ok files=N` ou `repair: result status=error files=0` ; le détail vient ensuite de `recovery: fsck repaired X entries, files=N`. La fermeture du résultat journalise `repair: dialog closed`.

## Environnement de récupération

La même opération reste disponible dans la console de récupération (entrée « Console de récupération » du menu de démarrage) avec la touche **F** : « Vérifier et réparer le disque (fsck) ». Le statut affiché donne le nombre de fichiers conservés.

## Scénario QEMU

`tools/tests/repair-e2e.sh` (`tools/tests/repair_e2e.py`, étape `repair` du workflow `distro`) : installation sur disque vierge, réparation depuis la page SYSTEME avec capture du bouton et du résultat, réparation depuis la console de récupération (touche F), puis démarrage du disque installé sur le bureau.

Captures : `captures/reparation-disque.png`, `captures/reparation-resultat.png`, `captures/reparation-recuperation.png`.
