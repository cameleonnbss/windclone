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
/* 0.1.911 : navigateur, lot usage quotidien (integre sur main 0.1.910) :
 * historique complet (edge://history, date par entree, filtre, suppression
 * unitaire, effacement total, persistance disque sans reactivation au
 * redemarrage), plein ecran F11 / Echap (chrome, onglets et favoris masques,
 * page sur tout l'ecran), apercu d'impression A4 pagine avec export PDF dans
 * /Documents, et ouverture d'un lien en onglet arriere-plan par Ctrl+clic ou
 * clic milieu. */
/* 0.1.912 : base Unix, partage de fichiers en reseau : ftpd (USER/PASS sur
 * /etc/shadow, anonyme si /etc/ftpusers l'autorise, PWD/CWD/LIST/RETR/STOR/
 * DELE/MKD/RMD, PASV/EPSV, refus 550 de toute sortie de la racine) et client
 * ftp (mode automatique/script et commandes interactives). */
/* 0.1.913 : noyau multiprocesseur : detection ACPI MADT + APIC local, reveil
 * des AP par INIT/SIPI, trampoline reel->32->64 bits, pile par coeur, memoire
 * et tables partagees protegees par spinlocks (PMM, kmalloc, VFS, processus,
 * serie), test de contention 2 coeurs sur 10 000 pages sans perte ni doublon,
 * /proc/cpuinfo multi-coeurs ; preuves QEMU -smp 2 et -smp 1. */
/* 0.1.914 : shell utilisable au quotidien : completion Tab (commandes du
 * PATH, fichiers, dossiers, chemin partiel, liste au second Tab), historique
 * persistant ~/.sh_history avec history, !!, !N, !$ et Ctrl+R, alias et
 * unalias avec liste, export/set/unset/fonctions, expansion ~ et ~utilisateur
 * lue dans /etc/passwd (cd, ls, redirections). */
/* 0.1.915 : applis Windows 11 et fidelite : barres d'onglets et volet details
 * de l'Explorateur translucides, Widgets meteo par requete reseau reelle,
 * flou local en pleine resolution lisant aussi les fenetres au-dessus. */
/* 0.1.916 : editeur de ligne du shell : curseur en milieu de ligne (fleches,
 * Debut/Fin, Ctrl+A/E, Retour arriere, Suppr, Ctrl+K/U), fleches haut/bas
 * pour l'historique, Ctrl+R avec apercu (Tab accepte, Echap restaure la
 * ligne), historique !-N, !prefixe et !?mot, completion des chemins avec
 * espaces echappes ou guillemets et des options connues (ls --all/--long). */
/* 0.1.917 : WinCraft, fidelite visuelle suite (issue #379) : couleur de
 * lumiere par face (ciel froide, blocs chauds), brouillard de distance a
 * 64 %, textures SSAA trilineaires des le mip 0. */
/* 0.1.918 : base Unix : options courtes et longues pour toutes les commandes
 * du shell (ls, cp, mv, rm, mkdir, tar, grep, ps, find...), option deja
 * presente non reproposee, -- seul liste tout, ligne longue redessinee sur
 * plusieurs lignes, scenario invite unixsh4 + test hote pty. */
/* 0.1.920 : navigateur, iframe avec JavaScript et viewport separes : contexte
 * Duktape propre a l'enfant, window.innerWidth/innerHeight = cadre, CSS scope
 * sous .wc-iframe-doc, cadre a defilement interne, placeholders avant/apres
 * les scripts parent, tests edge-render3 et preuves release. */
/* 0.1.921 : base Unix, controle des taches : Ctrl+Z suspend le premier plan
 * (job Stopped), fg/bg %N, jobs Done signale une fois puis retire, wait rend
 * les codes, kill %N, ps etat T, SIG_IGN conserve par exec pour nohup,
 * disown, scenario invite unixjobs + validateur et test hote pty. */
/* 0.1.922 : WinCraft, fidelite visuelle suite (issue #379) : couleur de
 * lumiere par face (ciel froide, blocs chauds), brouillard de distance a
 * 64 %, textures SSAA trilineaires des le mip 0. */
/* 0.1.923 : base Unix, editeur plein ecran /bin/edit : nom du fichier en
 * haut, raccourcis en bas, fleches/Debut/Fin/Page precedent/suivant, saisie
 * et corrections, Ctrl+O avec confirmation, Ctrl+X avec proposition de
 * sauvegarde, Ctrl+W recherche, Ctrl+K/U coupe/collage, Ctrl+L numeros de
 * ligne, Ctrl+G aide, dossier refuse et fichier d'origine intact si on
 * quitte sans enregistrer, scenario invite unixedit + test hote. */
/* 0.1.925 : Windows Update : historique persistant des mises a jour
 * (/update_history.ini, page Mise a jour), garde de demarrage avec essai
 * unique et retour arriere automatique (fichiers restaures, version
 * precedente retablie, paquet retire) quand le bureau ne demarre pas apres
 * application, confirmation par startup_run_pending() et journalisation
 * update: applied / boot guard armed / boot confirmed / rollback ; rebase
 * sur main 0.1.923. */
#define WC_VERSION "0.1.925"
#endif
