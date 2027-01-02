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
/* 0.1.957 : barre des taches comme sous Windows 11 — apercu au survol
 * (une vignette par fenetre d'un groupe, clic active/restaure, rafraichissement
 * du titre et du contenu, disparition a la sortie du curseur), epinglage
 * persistant /taskbar.ini et lancement au clic sans voler la premiere place,
 * jumplist avec Fermer la fenetre et Fermer toutes les fenetres, chevron de
 * debordement des boutons, cloche de notification a gauche de l'horloge et
 * calendrier du mois ; scenario QEMU taskbarprev ; rebase sur main 0.1.956. */
/* 0.1.959 : Calculatrice scientifique et Securite Windows — factorielle n!
 * (bouton scientifique et clavier, entiers 0..14) en plus des fonctions
 * trigonometriques, logarithme, puissance, racine, parentheses, memoire et
 * historique ; Securite Windows avec base de signatures datee, protection en
 * temps reel activable et persistante, analyse rapide d'un dossier avec
 * lecture reelle des fichiers et signatures, historique des detections
 * conserve sur disque ; base main 0.1.957. */
#define WC_VERSION "0.1.959"
#endif
