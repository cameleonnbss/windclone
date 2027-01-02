#ifndef WINDCLONE_VERSION_H
#define WINDCLONE_VERSION_H
/* 0.1.866 : lot applis Windows 11 (menus contextuels francais propres, flou
 * par application visible, Photos et Calculatrice graphique) ; rebase sur
 * main 0.1.865. */

/* 0.1.865 : navigateur, JS moderne (transformateur Duktape), CSS libcss et
 * glyphes Fluent de la barre d'outils ; integre sur main 0.1.864. */

/* 0.1.863 : WinCraft suite du rendu (eau et lave qui defilent, ombres douces,
 * ciel du Nether retravaille, SSAA plus rapide). */

/* 0.1.862 : base Unix, cinq manques (nl -b pREGEX, sed n/N/P/D et blocs,
 * grep --exclude, make $(origin)), shell POSIX, rejeu ISO release. */

/* 0.1.861 : navigateur (:checked, @supports, SVG inline, double-clic onglets). */
/* 0.1.867 : fidelite Windows 11 (Liens rapides Win+X, jumplist clavier, menus FR/EN, dialogues, logo Demarrer, glyphes navigateur). */

/* 0.1.868 : base Unix, shell classes POSIX/UTF-8, make override et define
 * calcule, awk do/while, length(tableau) et redirections print/printf,
 * uniq/cut longues lignes, gzip multi-membres, classes grecques/cyrilliques. */
/* 0.1.869 : lot langages (C++ STL/templates/exceptions /bin/cxxstl, Rust
 * wc_slice traits/iterateurs/slices, asm memchr/strchr/strrchr, MicroPython
 * module math, JVM classes de base String/StringBuilder/Character/Long/Math
 * et System.arraycopy). */

/* 0.1.870 : jeux/compat .exe : invocation reelle des handlers AddVectoredContinueHandler sur CONTINUE_EXECUTION, preuve I/O overlapped a offset non nul (4096, OffsetHigh refuse 87, trou zero), PeekNamedPipe reel, picol 2 libre. */
/* 0.1.871 : Solitaire fin de partie, banniere de victoire claire (4 fondations completes). */
/* 0.1.872 : chantier applis Windows 11 (ecran Arreter ou se connecter avec
 * liste des comptes, menus contextuels Explorateur et terminal avec
 * traductions dediees, boites Ouvrir / Enregistrer sous enrichies :
 * voisinage, colonnes Nom/Type/Taille, clic fichier -> champ Nom). */

/* 0.1.873 : base Unix, cinq manques UNIX.md (classes Unicode CJK/kana/hangul, awk system() et "cmd" | getline, make define calcule avec espaces, od types 1/2/4/8 octets), shell POSIX et divergences /bin/sh. */
/* 0.1.873 : compatibilite .exe : SEH dans les DLL, TLS/FLS dynamiques par
 * thread, GetThreadId/OpenThread, TryEnterCriticalSection et compteur de
 * rotation reels, references/DllMain/GetModuleHandle des DLL, imports entre
 * DLL maison, ordinaux et ressources de DLL ; picol 2 rejoue en temoin. */

/* 0.1.875 : correctifs shell sur ISO : gros tampons statiques (pile 512 Kio),
 * sauvegarde des descripteurs sans fuite, tr '\0' ; relance release issue #294. */

/* 0.1.876 : correction du build propre (regle Makefile build/libmodb.a
 * manquante depuis 0.1.874) ; reprend les correctifs shell ISO 0.1.875. */

/* 0.1.881 : Solitaire meilleur score annonce a l'ecran (NEW BEST) et double-clic strict (fondation si possible, sinon en place). */

/* 0.1.877 : SH_LIST_ITEMS 512. 0.1.878 : awk sans entree pour BEGIN
 * seul. 0.1.879 : printf %s sans troncature. 0.1.880 : awk lit stdin
 * quand aucun fichier n'est donne. */

/* 0.1.882 : WinCraft, combat a l'arc : arc, fleches, ficelle et plume (objets
 * CC0 Rosources, recettes de l'etabli, arc charge et fleche en vol, butins
 * des mobs : ficelle d'araignee, plume de poule, fleche de squelette). */

/* 0.1.883 : navigateur, iframe enfant reel, canvas 2D, details/summary, HTTP/2 mono-flux documente. */

/* 0.1.885 : noyau, lot 0.1.883 integre sur main 0.1.884 : MSTCP a fenetre
 * glissante 32 Kio (ACK differes, pompage dense sans hlt, RTL8139 64 Kio),
 * tas 28 classes (fragmentation reduite), ordonnanceur (CR0.TS conditionnel,
 * pick_ready rapide, attentes BLOCK_NET). */

/* 0.1.886 : memoire par processus (issue #296) : pages privees et table de
 * pages par processus (CR3, p->pages[]), ecriture hors page tuee proprement
 * (page fault ring 3, message clair, signal 11 / code -11, systeme intact),
 * copy-on-write pour fork (PTE_COW, copie a la premiere ecriture) ; preuves
 * QEMU memisol / memvictim / memattack et cowtest. */

/* 0.1.887 : WinCraft, fidelite visuelle : eclairage lisse par coin (ciel +
 * blocs separes, occlusion ambiante), brouillard de distance repousse a 60 %,
 * textures SSAA bilineaires des le mip 0. */

/* 0.1.888 : WinCraft, suite : durabilite de l'arc et icone d'arc tendu, fleche
 * plantee dans un mob, plume par cisaillement de mouton, poudre de Blaze,
 * melee (critique, recul, armure, bouclier), table d'enchantement (Puissance,
 * Protection), experience. */

/* 0.1.890 : noyau, multitache stable (preemption par vruntime a granularite
 * tick pour deux taches de meme niveau, issue #301) et signaux reels
 * (SIGTERM, SIGINT, SIGCHLD, Ctrl+C sensible a SIG_IGN et aux handlers,
 * statut recuperable via waitpid). */

/* 0.1.891 : noyau (lot developpe en 0.1.886, fusionne sur main 0.1.887 puis
 * sur main 0.1.890) : IRQ RX e1000 + secours de pompage dense, buddy au plus
 * juste avec reserve des grands blocs, rafales TCP bornees et ACK par lot,
 * chemin rapide de l'ordonnanceur (masque de bits, reveil sans attente). */

/* 0.1.892 : jeux et compatibilite .exe : LISTBOX/LISTVIEW, barres de
 * defilement, dialogues communs et enfants, StretchBlt/AlphaBlend/
 * TransparentBlt/SaveDC reels, executable libre c4, test-pe-seh stable. */

/* 0.1.893 : WinCraft, suite : minerai de lapis et verrues du Nether a leur
 * place reelle, table d'enchantement a 3 emplacements (tirage derive de la
 * graine, cout en niveaux et en lapis, 7 enchantements aux effets reels),
 * armure visible sur le bras en vue subjective. */

/* 0.1.894 : base Unix, shell POSIX (parametres speciaux en accolades, quoting
 * des mots de remplacement, $@ non quote et glob, here-doc/here-string,
 * traps EXIT/INT/TERM et listing) et rejeu ISO. */

/* 0.1.895 : jeux et compatibilite .exe : LISTBOX/LISTVIEW, dialogues
 * communs et enfants, StretchBlt/AlphaBlend/TransparentBlt/SaveDC reels,
 * executable libre c4, test-pe-seh stable ; rebase sur main 0.1.893. */

/* 0.1.896 : base Unix, correctif shell POSIX : here-doc contenant un
 * `$(case ... esac)` dans une substitution de commande, rejeu ISO release. */

/* 0.1.897 : base Unix, correction du test rootfs/shelltest.sh des traps
 * TERM/INT ($$ stable en substitution de commande, signaler un sh enfant),
 * rejeu ISO release. */

/* 0.1.899 : Bloc-notes, rechercher et remplacer : Entree ou bouton passe
 * au resultat suivant, Echap ferme la barre, Remplacer agit sur
 * l'occurrence courante, Remplacer tout change le document et le curseur
 * revient apres l'occurrence traitee. */

/* 0.1.900 : base Unix, archives ZIP et compression : zip/unzip reels
 * (creation, ajout, extraction, -l, -d, noms et dates conserves, interop
 * avec le zip hote), bzip2/bunzip2/bzcat et xz/unxz/xzcat au format reel
 * avec -d -c -k -t -1..-9 et interop avec les outils hotes, tar -z/-j/-J
 * passant par ces codecs. */

/* 0.1.901 : base Unix, gestionnaire de paquets .wpkg (ZIP avec control et
 * data/) : pkg install/remove/list/info/files/search/update/upgrade,
 * dependances et versions verifiees dans les deux sens, base locale
 * /var/lib/pkg/installed et depot local avec index. */
/* 0.1.902 : base Unix, correctifs du test rootfs/shelltest.sh (attentes
 * special_flags, tilde_quoted, trap_list, heredoc_nested_brace, boucle
 * here-string 30) apres le rejeu de v0.1.897, rejeu ISO release. */
/* 0.1.903 : navigateur, lot onglets/recherche/zoom : Ctrl+F surligne tous les
 * resultats et fait defiler la page jusqu'au resultat courant (y compris
 * apres culling), position i/N dans la barre, preuve QEMU du zoom reel
 * (echelle 100 -> 125 -> 100 %), onglets et historiques separes. */

/* 0.1.904 : base Unix, services au demarrage : /bin/service
 * start|stop|restart|status|--status-all (scripts reels /etc/init.d, code 3
 * arrete), /bin/chkconfig on|off (liens /etc/rc.d/S<NN>NOM + marque
 * persistante sans modifier le script), execution au boot des /etc/rc.d/S*
 * par ordre numerique puis /etc/rc.local, journalisation, et superviseur
 * PID 1 relancant les entrees respawn de /etc/inittab. */

/* 0.1.906 : base Unix, journaux systeme : syslogd sur /dev/log,
 * /etc/syslog.conf (daemon.*, auth.*, kern.*), logger -t/-p, logrotate
 * (.1.gz, .2.gz, rechargement du demon), /var/log/messages alimente par
 * le noyau, dmesg et journalctl -u/--since/-n. */

/* 0.1.905 : base Unix, comptes et droits : /etc/passwd, /etc/group,
 * /etc/shadow et /etc/sudoers inscriptibles (seed noyau, hors initrd),
 * useradd -m -s -G, userdel -r, passwd, groupadd, groupdel, usermod -aG,
 * groups, sudo reel avec regles utilisateur et %groupe, -u et mot de passe,
 * umask/chmod/chown (root uniquement), refus Permission denied. */

/* 0.1.907 : navigateur, lot telechargements/favoris/recherche : <a download>
 * declenche un vrai telechargement vers /Telechargements avec panneau,
 * progression et etat Termine/Echec persiste ; clic droit sur la barre de
 * favoris supprime ; moteur de recherche local configurable ([search] url=). */

/* 0.1.908 : base Unix, vrais sockets AF_UNIX (SOCK_DGRAM et SOCK_STREAM) :
 * socketpair, bind sur chemin (marqueur S_IFSOCK), connect, send/recv,
 * sendto/recvfrom, close qui retire le chemin, file listen/accept ;
 * syslogd et logger rebranches sur /dev/log AF_UNIX/SOCK_DGRAM ;
 * EADDRINUSE et ECONNREFUSED explicites. */
/* 0.1.909 : noyau leger, mmap/munmap/mprotect reels : mmap anonyme et fichier
 * (lecture seule, copie privee), adresses alignees et distinctes, munmap qui
 * rend les pages au PMM et fait fauter toute relecture, mprotect qui coupe la
 * VMA et refuse reellement l'ecriture en lecture seule, fork qui garde les
 * droits des zones ; sonde mmaptest (valeur relue, refus lecture seule, pages
 * liberees) et test hote du noyau mmap. */
/* 0.1.910 : base Unix, serveurs reseau : inetd sur /etc/inetd.conf (socket
 * transmis en stdin/stdout), httpd GET/HEAD avec codes 200/404/403 et
 * Content-Type, telnetd avec login sur /etc/shadow puis shell, ss et netstat
 * lus depuis le noyau (SYS_NET_SOCKETS), socket processus PFD_SOCK et
 * boucle locale TCP. */
/* 0.1.927 : noyau multiprocesseur, ordonnanceur par coeur et vol de travail :
 * etat courant, masques READY et pile/TSS/ancrages par coeur, tick LAPIC
 * periodique sur les AP, migration READY entre coeurs, kill differe d'un
 * processus RUNNING distant, /proc/stat par coeur et lignes de charge par
 * coeur dans top ; preuve QEMU -smp 2 (4 gourmands finis, deux coeurs charges,
 * kill -9 sur le second coeur) et -smp 1. */
/* 0.1.930 : Explorateur, vue Tuiles reelle : icone selon le type (dossier,
 * texte, image, executable), nom complet et taille lisible sous chaque
 * tuile, contenu lu dans le VFS, bascule Details/Tuiles qui garde le dossier
 * courant et la selection ; scenario QEMU explorerview et capture. */
/* 0.1.931 : noyau, systeme de fichiers ext2 reel sur disque (superbloc,
 * groupes, inodes, repertoires, ecriture/ajout/troncature/renommage/
 * suppression, ENOSPC propre, fsync, fstab, mount/umount/df, lecture seule,
 * deux disques simultanes) ; scenarios QEMU ext2rw et test hote. */
/* 0.1.932 : lot cmd 23 apres fusion 0.1.931 : findstr/for /f allouent la
 * taille reelle du fichier, tampons audio paresseux, exec_tmp AP paresseux. */
/* 0.1.933 : WinCraft, fidelite visuelle (issue #379) : couleur de lumiere
 * par face, brouillard 64 %, textures SSAA trilineaires des le mip 0 ;
 * rebase sur main 0.1.932. */
/* 0.1.934 : arret et redemarrage propres : FADT ACPI lu au demarrage, S5
 * reel par PM1a_CNT, reset ACPI/8042, bouton d'alimentation (court = arret
 * propre, long = coupure nette), sync de tous les FS dont ext2, arret des
 * services et demontage, message « Arret de WindClone... », confirmation du
 * menu Demarrer ; scenarios QEMU acpioff et acpireboot. */
/* 0.1.935 : WinCraft, fidelite visuelle (issue #379) : couleur de lumiere
 * par face (ciel froide, blocs chauds) et brouillard de distance a 64 % ;
 * le fondu trilineraire SSAA de 0.1.933 est retire (fidelite TCG trop
 * lente), la voie SSAA garde un seul prelevement bilineaire au mip. */
/* 0.1.942 : Explorateur, fichiers comme sous Windows : copier/couper/coller
 * multi-selection avec "nom (2).ext" au second collage, dossiers entiers,
 * Suppr vers la corbeille partagee (metadonnees .wc-trash-meta) y compris
 * entre volumes (/tmp -> /Corbeille : copie verifiee octet par octet puis
 * suppression de la source) et Maj+Suppr avec confirmation, renommage refuse
 * si vide ou caractere interdit, pied de fenetre elements + taille totale ;
 * scenario QEMU explorercopy. */
/* 0.1.943 : WinCraft lot jeux — Fortune et Toucher de soie (butin des
 * minerais, blocs qui se lachent eux-memes), verrue du Nether replantable
 * sur le sable des ames et posee apres la lave, « 1 niveau » au singulier
 * dans la table, armure sur le bras verifiee en capture ; rebase sur main
 * 0.1.942. */

/* 0.1.944 : WinCraft lot jeux — alambic et potions (fioles en verre, potion
 * d'eau, potion etrange a la verrue du Nether, soin, force, vitesse, duree
 * allongee a la redstone), effets temporises avec icones dans l'ATH,
 * consommation a la boisson, poudre de redstone du minerai de redstone. */
/* 0.1.945 : Corbeille visible comme sous Windows — icone Bureau vide/pleine,
 * fenetre Corbeille (nom, emplacement d'origine, date, taille, tri par date,
 * total, Restaurer / Restaurer tout / Vider avec confirmation, refus si vide),
 * menu contextuel Ouvrir / Vider la Corbeille, restauration avec dossiers
 * recrees et renommage si homonyme ; scenario QEMU trashwindow. */
/* 0.1.946 : navigateur, ecart Edge <dialog> : un dialogue ferme reste masque
 * et un dialogue ouvert s'affiche en boite bordee (compteurs dialog= et
 * dialogclosed= dans gfx modern) ; captures render3 avant/apres et test
 * edge-render3.py ; iframe 0.1.920 (JS et viewport separes) reverifie ;
 * fusion sur main 0.1.945 apres le lot WinCraft 0.1.943. */
/* 0.1.948 : WinCraft lot jeux — villageois passifs (villages ou /summon,
 * deplacement lent, aucune attaque), interface d'echange au clic droit
 * (20 ble -> 1 emeraude, 1 emeraude -> 3 pains, 3 emeraudes -> 1 pioche en
 * fer), emeraude ramassable avec icone 16x16 procedurale ; base main 0.1.947
 * (Base Unix). */
/* 0.1.949 : lot noyau/base Unix — rm/trash FIFO et cross-store, ulimit,
 * login home, champ awk vide final ; base main 0.1.948 (WinCraft). */
/* 0.1.950 : glisser-deposer comme sous Windows — fichier ou dossier de
 * l'Explorateur depose sur un dossier (contenu entier, homonyme renomme
 * "nom (2)", refus si dossier d'origine), dossier sur l'icone Corbeille
 * (icone pleine + message), texte sur Bloc-notes, image sur Paint et Photos,
 * depot sur le Bureau (Ctrl = copie), nom sous le curseur, cible mise en
 * evidence, Echap annule, zone interdite refusee et dite ; scenario QEMU
 * explorerdrag ; rebase sur main 0.1.949. */
/* 0.1.951 : WinCraft lot jeux — coffres de village (un coffre par maison,
 * butin pondere tire par graine : pain, ble, pommes, carottes, patates,
 * charbon, lingots de fer, outils en fer uses, emeraudes, seaux vides,
 * contenu garde par position pendant la session) et mobs hostiles
 * (zombie, squelette, creeper : butin chair pourrie, os et fleches, poudre
 * a canon, brulure au soleil, invulnerabilite courte, despawn au loin) ;
 * base main 0.1.950. */
/* 0.1.952 : WinCraft lot jeux — persistance des coffres (contenu, durabilite
 * et dimension dans world.wcd, version 13 ; un coffre jamais ouvert recoit
 * son butin a la premiere ouverture), armes portees par les mobs (zombie :
 * epee ou pelle en fer selon le hasard, squelette : arc visible, creeper :
 * aucun objet ; l'arme se voit dans le modele, sert a frapper et tombe
 * parfois a la mort) et coffres de forteresse du Nether avec butin pondere
 * proche de Minecraft (/weapontest pour les tests) ; base main 0.1.951. */
/* 0.1.953 : associations de fichiers et "Ouvrir avec" comme sous Windows —
 * double-clic .txt Bloc-notes, .png/.jpg Photos, .bmp Paint, .exe lance,
 * dossier dans l'Explorateur ; type inconnu -> dialogue Ouvrir avec
 * (Bloc-notes, Paint, Photos, editeur du terminal) avec case "Toujours
 * utiliser" ; table lisible /assoc.ini, modifiable dans Parametres >
 * Applications par defaut avec Reinitialiser ; clic droit Ouvrir / Ouvrir
 * avec... / application par defaut en gras ; fichier absent ou illisible
 * refuse avec message clair ; scenario QEMU openwith ; rebase sur main
 * 0.1.952. */
/* 0.1.954 : presse-papiers partage avec le bureau (CF_TEXT, CF_DIB,
 * CF_UNICODETEXT, EnumClipboardFormats) ; base main 0.1.953. */
/* 0.1.955 : messages de fenetre reels (WM_PAINT, WM_COMMAND, WM_NOTIFY,
 * SendMessage/PostMessage, timers) ; base main 0.1.954. */
/* 0.1.956 : noyau stable et rapide — .bss reduit de 115,7 Mo par allocations
 * paresseuses (net/http, tls, tmpfs net_big, disk dbuf, audio pcm, wincraft,
 * exec_tmp, bounce WAV), ordonnanceur qui sert les reveils frais avant
 * l'unwind et suspend les animations du bureau tant qu'un processus vit,
 * clic hors volet de survol non avale et focus rendu a la fenetre agrandie,
 * compteurs SMP atomiques, bornes anti-debordement ATA/AHCI avec attente de
 * port signalee, refus des longueurs 64 bits tronquees sur send/recv et
 * sommeil borne, journal sockets: released retabli a la sortie d'un
 * processus ; base main 0.1.955. */
#define WC_VERSION "0.1.956"
#endif
