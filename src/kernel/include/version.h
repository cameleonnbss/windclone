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
/* 0.1.959 : recherche recursive dans l'Explorateur de fichiers — loupe et
 * champ Rechercher en haut a droite, descente dans tous les sous-dossiers
 * reels du VFS sans la Corbeille, filtres par type (*.*, *.txt, *.png, *.jpg,
 * *.bmp, *.exe, Dossiers seulement), resultats dans la meme fenetre avec
 * colonne Emplacement et compteur "N resultats" dans la barre d'etat ;
 * Entree lance, Echap annule et revient au dossier, champ vide efface les
 * filtres ; F2 refuse avec message en vue de resultats, double-clic via les
 * associations, Suppr vers la Corbeille et clic droit normaux ; scenarios
 * QEMU exsearch/navsearch realignes, anciens scenarios du Gestionnaire de
 * taches (taskwin11, taskdetail, endtask, taskperf) realignes sur la
 * geometrie 0.1.958 ; base main 0.1.958. */
/* 0.1.958 : Gestionnaire des taches comme sous Windows 11 — onglets a
 * gauche en barre laterale, Processus groupes Applications / Processus
 * d'arriere-plan repliables avec tri par en-tete et colonne utilisateur,
 * rafraichissement 1 s ou 2 s sans perte de selection ni de defilement,
 * fin de tache reelle (bouton et clic droit) avec refus et message pour un
 * processus systeme critique, Performances avec courbes UC et memoire sur
 * 60 s plus disques et reseau lus du noyau, Demarrage persistant /startup.ini,
 * Utilisateurs avec session courante, taille minimale de fenetre ; scenario
 * QEMU taskmgr ; base main 0.1.957. */
/* 0.1.963 : WinCraft — donjons enterres complets (3 salles, 2 couloirs 3x3,
 * escalier et porte d'entree en surface, spawner de monstres dans la salle
 * 9x9, 5 coffres, genere par graine), armure en vraies textures par piece
 * (casque, plastron, jambieres, bottes) sur le modele du joueur et des mobs
 * avec cuir/fer/diamant/or (objets d'or et recettes, 77/112/105/91, 2/5/3/1),
 * villageois lies a leur maison (lit, metier : fermier, armurier, bibliothecaire,
 * clerc) avec routine jour/nuit, bloc spawner de monstre, capture de village
 * en vue d'ensemble ; base main 0.1.962 (lot cmd 24). */
/* 0.1.958 : WinCraft — index des coffres par chunk reconstruit au chargement
 * (coffres hors fenetre et chunks partages conserves), armure des mobs
 * (cuir/fer/diamant, reduction, usure, lacher, rendu), villages a chemins et
 * quatre maisons avec un villageois par maison, donjons enterres a coffres et
 * butin Java ; arene large du tas noyau portee a 112 Mio pour les buffers
 * WinCraft alloues depuis 0.1.953 ; base main 0.1.957. */
/* 0.1.960 : WinCraft lot jeux — fabrique et table de craft 3x3 : glisser-
 * deposer sans chute fantome (la grille n'est plus remplie par des clics
 * rapides, g_drag_moved), grille rendue a l'inventaire a la fermeture,
 * recettes decalees et miroir gauche-droite, four (minerais, sable,
 * cobblestone, nourriture, 150 ticks par cuisson, 1 combustible par
 * cuisson) ; base main 0.1.959. */
/* 0.1.961 : lot navigateur — rejeu memoire (0.1.947/0.1.960) et moteur
 * (voir docs/browser/BROWSER.md) ; base main 0.1.960. */
/* 0.1.962 : lot cmd.exe/batch 24 — rejeu des lots 13 a 22 sur main 0.1.961
 * (memoire 0.1.947/0.1.960 : les 3 rouges OOM passent au vert), corps curl
 * -d/-T porte a 16 Mio, fc /b en blocs de 64 Kio ; base main 0.1.961. */
/* 0.1.964 : compatibilite .exe — ressources de version PE et version.dll :
 * GetFileVersionInfoSize/GetFileVersionInfo/VerQueryValue A et W (Ex
 * compris), lecture du bloc RT_VERSION brut, des chaines StringFileInfo et
 * de VarFileInfo/Translation ; nom, version et editeur de l'application lus
 * dans la ressource RT_VERSION par le chargeur au demarrage ; base main
 * 0.1.963. */
#define WC_VERSION "0.1.964"
#endif
