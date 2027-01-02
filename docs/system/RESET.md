# Réinitialisation de Windows

Le bouton **Réinitialiser ce PC** de la page SYSTEME du Panneau de configuration (commande `control` dans la boîte Exécuter, ou « Informations système ») ouvre la réinitialisation en trois étapes : choix, confirmation, progression réelle. Le code vit dans `src/kernel/ui/desktop/resetwin.c` (`resetwin.h`) ; la page SYSTEME de `controlwin.c` l'appelle pour l'affichage, les clics et le clavier.

## Modes

| Choix | Effet | Fichiers utilisateur |
| --- | --- | --- |
| **Conserver mes fichiers** | retire les réglages et applications du magasin (`/settings.ini`, `tmp/`, `var/`, etc.), puis réécrit un `/settings.ini` vide | gardés (`/Documents*`, `/Users*`, `/Pictures*`, `/Music*`, `/Videos*`, `/Downloads*`, `/Desktop*`) |
| **Tout supprimer** | efface tout le magasin persistant | supprimés |

Les deux modes synchronisent le disque (`disk_save()`) puis redémarrent proprement (`power_reboot()`).

## Écrans et journal

1. **Choix** (`reset-choix.png`) : deux lignes cliquables et Annuler. Journal : `reset: choose keep` ou `reset: choose erase`.
2. **Confirmation** (`reset-confirmation.png`) : boutons Réinitialiser et Annuler. Journal : `reset: confirm mode=<keep|erase>`.
3. **Progression** (`reset-progression.png`) : barre de progression réelle, un élément du magasin supprimé par image, compteur `N/M`. Journaux : `reset: progress start mode=<m> items=<n>`, `reset: progress <i>/<n> mode=<m>`, puis `reset: done mode=<m> removed=<r> kept=<k> reboot=now`, `reset: reboot`, `power: reboot requested`.

Échap ou Q annule le choix ; Échap pendant la confirmation revient au choix. Fermer la fenêtre annule le dialogue.

## Scénario QEMU

`tools/tests/reset-e2e.sh` (`tools/tests/reset_e2e.py`, étape `reset` du workflow `distro`) : installation sur disque vierge, fichier `/Documents.txt` créé depuis le terminal, ouverture du panneau, choix « Conserver mes fichiers », confirmation, capture de la progression, redémarrage. Le contrôle du disque côté hôte vérifie que `Documents.txt` reste et que `/settings.ini` est vide, puis le disque installé démarre sur le bureau. Le second passage choisit « Tout supprimer » et vérifie que le magasin est vidé et que le disque démarre encore.

Captures : `captures/reset-choix.png`, `captures/reset-confirmation.png`, `captures/reset-progression.png`.
