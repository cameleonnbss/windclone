/* WindClone - version (surcouche lots 0.1.956).
 * Le journal historique reste dans version_base.h ; seule WC_VERSION change.
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_VERSION_EXT_H
#define WINDCLONE_VERSION_EXT_H
#include "version_base.h"
#undef WC_VERSION

/* 0.1.956 : gestion des fenetres au clavier et a la souris comme sous
 * Windows 11 — Alt+F4 ferme la fenetre active (confirmation si document
 * modifie) ou ouvre la boite Arreter l'ordinateur depuis le Bureau ;
 * Alt+Espace ouvre le menu systeme complet (Restaurer, Deplacer, Taille,
 * Reduire, Agrandir, Fermer) aux fleches/Entree/Echap ; double-clic titre
 * agrandit/restaure, bord ignore, glisser une fenetre agrandie la restaure
 * sous le curseur ; F10 ou Alt ouvre le menu de l'application ; Tab change
 * de fenetre sans focus interne ; bordure et ombre distinctes pour la
 * fenetre active ; clic sur fenetre inactive l'active sans cliquer son
 * contenu ; Win+Shift+fleche deplace sur l'autre moitie sans changer la
 * taille, Win+Home reduit/restaure tout sauf l'active, Win+Echap annule le
 * glisser en cours ; scenario QEMU winkeys ; rebase sur main 0.1.955. */
/* 0.1.957 : noyau stable et rapide — .bss reduit de 115,7 Mo par allocations
 * paresseuses (net/http, tls, tmpfs net_big, disk dbuf, audio pcm, wincraft,
 * exec_tmp, bounce WAV), ordonnanceur qui sert les reveils frais avant
 * l'unwind et suspend les animations du bureau tant qu'un processus vit,
 * clic hors volet de survol non avale et focus rendu a la fenetre agrandie,
 * compteurs SMP atomiques, bornes anti-debordement ATA/AHCI avec attente de
 * port signalee, refus des longueurs 64 bits tronquees sur send/recv et
 * sommeil borne, journal sockets: released retabli a la sortie d'un
 * processus ; base main 0.1.956. */
/* 0.1.959 : Bureau et coquille Windows 11 — confirmation modale avant de
 * supprimer une icone ou des fichiers du bureau (Oui/Non, Entree/Echap,
 * boutons Supprimer/Annuler, journaux wm: delete confirm/confirmed/cancel),
 * menu bureau (Nouveau dossier/document texte, Affichage, Actualiser), menu
 * d'icone (Ouvrir, Renommer, Supprimer), menu d'appli de la barre des taches
 * (epingler, fermer), glisser-deposer fichier Explorateur -> Bloc-notes et
 * icone de bureau -> dossier avec deplacement reel ; scenario QEMU ctxdrop958 ;
 * rebase sur main 0.1.957. */
#define WC_VERSION "0.1.959"
#endif
