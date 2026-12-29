# Screenshots

Each PNG here is the framebuffer of a QEMU run, captured after real PS/2 mouse
and keyboard input (the monitor sequence of `tools/qemu/qemu-desktop.py`). They are
not mock-ups.

The 0.1.773–0.1.774 games set (real framebuffer captures from the QEMU
harnesses `tools/tests/wincraft-test.py` and `tools/tests/doom-test.py`, ISO
0.1.773/0.1.774; WinCraft crops 818x581 from `tools/shots/wc-ppm2png.py`,
DOOM captures the whole 1024x768 screen):

| File | Scenario |
|---|---|
| `wincraft-61-inventaire-fleches.png` | Inventory screen: slot cursor moved with the arrow keys, hint `Fleches/ZQSD : case  Espace/X : clic  E : fermer` |
| `wincraft-62-monde.png` | Fresh 0.1.773 world: 3D view, crosshair, hotbar, hearts and hunger (`/tmp/wc-b8-play.ppm`) |
| `doom-titre-demo.png` | DOOM window after launch: Freedoom title/attract demo (`/tmp/wc-b8-doom1.ppm`) |
| `doom-menu.png` | DOOM main menu / episode selection reached with Enter (`/tmp/wc-b8-doom2.ppm`) |
| `doom-e1m1.png` | DOOM E1M1 in game (`/tmp/wc-b8-doom5.ppm`) |
| `doom-tir.png` | DOOM after turning and firing with Ctrl (`/tmp/wc-b8-doom7.ppm`) |

The 0.1.762 icon audit set (`tools/shots/icons-shots.py`, ISO 0.1.762, same
icons and rendering as 0.1.765) verifies every replaced application and game
icon on screen, in the taskbar, the Start menu and Explorer:

| File | Scenario |
|---|---|
| `icones-bureau.png` | Desktop: the 10 replaced application and game icons plus the Windows pack icons |
| `icones-menu-demarrer.png` | Start menu pinned view: Calculator, Explorer, Settings, Paint and the other pinned tiles |
| `icones-menu-recherche-doom.png` | Start menu search `doom`: DOOM result at 16 px with its icon |
| `icones-menu-applis.png` | Start menu all-apps view (60 of 106 rows): every replaced app and game with its 16 px icon |
| `icones-explorateur.png` | Explorer: toolbar, quick-access, folder and file icons at 20 px |
| `icones-barre-taches-1.png` | Taskbar with Paint, Snipping Tool, Camera, Contacts and Phone open (native 24 px icons) |
| `icones-barre-taches-2.png` | Taskbar with To Do, WinCraft, DOOM, Tetris and Solitaire open (native 24 px icons) |
| `icones-zoom.png` | Nearest-neighbour zoom of real crops of the 10 replaced icons: desktop 44 px (3x), taskbar 24 px (4x), Start menu 16 px (6x) |

The 0.1.478 set (notification area, Windows 11 layout, scenario `traywin11`,
captured on the tray branch before the 0.1.478 release):

| File | Scenario |
|---|---|
| `barre-notification.png` | Full desktop with the new notification area: chevron, network, volume, FRA language, two-line right-aligned clock/date, bell and Show desktop |
| `barre-notification-zoom.png` | Right end of the taskbar enlarged 3x from the capture above |
| `barre-notification-survol.png` | Hover highlight on the volume slot |
| `barre-notification-cachees.png` | Hidden-icons flyout opened by the chevron: Recycle Bin and open windows |
| `barre-notification-quick.png` | Quick settings opened from the volume icon |
| `barre-notification-cloche.png` | Notification centre opened by the bell |
| `barre-notification-calendrier.png` | Calendar flyout opened by a click on the clock/date |

The 0.1.478 visual refresh set (rounded windows, Mica title bars, acrylic
taskbar, Start menu, context menus, light/dark themes and red accent) is in
`captures/look/`; see `captures/look/README.md` for the before/after table:

| File | View |
|---|---|
| `captures/look/avant-*.png` | Before the refresh (0.1.465 baseline): desktop, Explorer, Start menu |
| `captures/look/apres-bureau.png` | Desktop after the refresh: rounded windows, glass taskbar |
| `captures/look/apres-fenetre.png` | Explorer with the 38 px title bar |
| `captures/look/apres-fermer-survol.png` | Red Close button on hover |
| `captures/look/apres-menu.png` | Rounded, translucent Start menu |
| `captures/look/apres-menu-contexte.png` | Context menu on a Start menu app |
| `captures/look/apres-contexte.png` | Desktop context menu with rounded hover |
| `captures/look/apres-sombre-accent-rouge.png` | Dark theme with red accent #D13438 |
| `captures/look/apres-sombre-menu.png` | Dark Start menu |
| `captures/look/apres-sombre-contexte.png` | Dark Explorer and context menu |

The 0.1.430 set (beta):

| File | Scenario |
|---|---|
| `login.png` | Locked session screen with AZERTY/QWERTY and the optional password |
| `desktop.png` | Desktop after sign-in, Bloom wallpaper, Windows icons and taskbar |
| `wallpaper.png` | Wallpaper alone, with the windows hidden |
| `explorer.png` | File Explorer with sidebar, address bar and file list |
| `start-menu.png` | Start menu with pinned applications and search |
| `settings.png` | Settings |
| `notepad.png` | Notepad |
| `paint.png` | Paint |
| `github.png` | Browser showing github.com over HTTPS with a verified certificate |
| `youtube.png` | Browser showing the YouTube home page with its video grid (real WindClone screen capture, `captures/youtube-home.png`) |
| `youtube-play.png` | Browser showing the YouTube watch page with the decoded video picture and title (real WindClone screen capture, `captures/youtube-watch.png`) |
| `installer-sans-disque.png` | Installer: no ATA/AHCI disk detected |
| `installer-disque.png` | Installer: choosing the target disk |
| `installer-termine.png` | Installer: installation complete, disk boots without the CD |
| `securite-ecran.png` | Ctrl+Alt+Suppr security screen |
| `comptes-ajouter.png` | Settings > Comptes with the add-account form |
| `connexion-multi.png` | Sign-in screen with several accounts (user, bob, visiteur) |
| `connexion-verrou.png` | Locked session for the bob account |
| `theme-sombre.png` | Settings with the dark theme |
| `theme-menu-sombre.png` | Start menu with the dark theme |
| `theme-explorateur-sombre.png` | Explorer with the dark theme |
| `securite-gestionnaire.png` | Task Manager, Processus tab |
| `taches-performances.png` | Task Manager, Performances tab |
| `taches-demarrage.png` | Task Manager, Démarrage tab |
| `epingler-menu.png` | Start menu context menu with "Épingler à la barre des tâches" |
| `desepingler-menu.png` | Start menu context menu with "Désépingler" |
| `barre-volume.png` | Quick settings panel with the volume slider |
| `barre-calendrier.png` | Calendar and clock flyout |
| `explorateur-nouveau-dossier.png` | Explorer with a newly created folder |
| `explorateur-nouveau-dossier-dialogue.png` | New folder name dialog |
| `explorateur-proprietes-dossier.png` | Folder Properties dialog (Général tab) |
| `dialogue-bloc-notes-enregistrer.png` | Notepad Save As dialog |
| `dialogue-paint-enregistrer.png` | Paint Save As dialog |
| `corbeille-restaurer.png` | Recycle Bin with a selected item and the Restore command |
| `corbeille-vide.png` | Recycle Bin after emptying |
| `reseau-parametres.png` | Settings > Réseau with the manual DNS field |
| `reseau-navigateur.png` | Browser page loaded after applying the manual DNS |
| `bloc-notes-police-zoom.png` | Notepad with a larger font and zoom |
| `bloc-notes-zoom-menu-police.png` | Notepad with the Police menu open |
| `parametres-applications.png` | Settings > Applications (installed programs) |
| `parametres-son.png` | Settings > Son with the volume slider |
| `parametres-son-muet.png` | Settings > Son with mute enabled |

The real web set (after 0.1.750, real pages over the network, captured with
the QEMU monitor; the browser window leaves the left 34 px rail in front of
the page). The `web-avant-*.png` files are the 0.1.722 baseline captures:
single bitmap font and the wheel did not scroll Wikipedia
(`wikipedia_scroll=0`). After the five browser fixes (0.1.726 to 0.1.733,
rebased on 0.1.750): Selawik for sans-serif, Crimson Text for serif
(regular, bold, italic), JetBrains Mono for monospace, TTF/WOFF `@font-face`,
and Wikipedia scrolls (`wheel delta=24 down scroll=144`, `nodes=3797`).

| File | Version | Page |
|---|---|---|
| `web-avant-github-windclone.png` | 0.1.722 | Before: GitHub repository with the single Selawik bitmap atlas |
| `web-github-windclone.png` | 0.1.750 | After: `github.com/cameleonnbss/windclone`: header, Sign in / Sign up, tabs, branch `main`, root files, Code button in vector Selawik |
| `web-google-recherche.png` | 0.1.713 | Google search `?q=windclone` without JavaScript: fallback to DuckDuckGo HTML (`windclone at DuckDuckGo`: « Including results for windclone », « Winclone 10 Standard - TwoCanoes »). Kept from 0.1.713: on the 0.1.750 runs the DuckDuckGo stylesheet did not load cleanly |
| `web-youtube-accueil.png` | 0.1.713 | YouTube home (kept from 0.1.713: the 0.1.750 run got the skeleton page while YouTube hydrated) |
| `web-youtube-lecture.png` | 0.1.750 | YouTube watch page `dQw4w9WgXcQ`: real thumbnail, title, playback bar (`v` plays the stream) |
| `web-avant-wikipedia.png` | 0.1.722 | Before: `fr.wikipedia.org/wiki/Windows_11` top in the single bitmap font, Vector menu broken |
| `web-avant-wikipedia-defilement.png` | 0.1.722 | Before: same page after 24 wheel notches, still stuck on the top menu (`wikipedia_scroll=0`) |
| `web-wikipedia.png` | 0.1.750 | After: same page top, Vector menu, search box and serif/sans vector fonts |
| `web-wikipedia-sommaire.png` | 0.1.750 | After: 24 wheel notches scroll to the article (Crimson Text serif, blue links, `scroll=144`) |
| `web-wikipedia-article.png` | 0.1.750 | After: further down the article after more wheel notches |
| `web-polices-libres.png` | 0.1.750 | Local fixture for the five families: Selawik 17 px, Crimson Text 24 px (real bold and italic), JetBrains Mono 14 px, `@font-face` TTF Selawik and `@font-face` WOFF JetBrains Mono converted to sfnt (`gfx: font ok ... vector`) |
| `web-image-svg.png` | 0.1.750 | Direct navigation to a `.svg`: notice page « Image SVG : rendu statique seulement » with the decoded 160x80 preview |
| `web-image-avif.png` | 0.1.750 | Direct navigation to a `.avif`: notice page « Image AVIF non prise en charge », file saved to `/Telechargements` |
| `web-visibility-hidden.png` | 0.1.750 | Local fixture for `visibility:hidden` and `display:none` (class and inline): three contiguous green 40 px bars, hidden blocks and children removed from layout |
| `navigateur-0.1.713-edgecss.png` | `edgecss` scenario (ISO 0.1.713): CSS grid (1fr auto 2fr, rows, gap), flex-wrap, sticky, fixed, shadows, `@media` and `@font-face` (`flex=1/6 grid=1/6 media=1/2 fixed=1 sticky=1 shadow=6 fontface=1`, `css=libcss sheets=3 nodes=22 arena=283024`) |

The Unix base set, regenerated at 0.1.502 with the `unixshots` scenario
(captured from QEMU with the Windows cmd terminal still the default shell):

| File | Contents |
|---|---|
| `unix-shell.png` | `/bin/sh` in the cmd terminal: variables, `cd`/`pwd`, redirects, pipes, `&&`/`||`, globbing |
| `unix-tools.png` | Unix tools in `/bin`: `uname -a`, `which ls`, `wc -l`, `head -n`, and the Rust `/bin/rusthello` |
| `unix-proc-sys.png` | writable `/sys/kernel/hostname`, `/sys/class/*` and `/sys/devices/*` entries, and `/bin/systest` (which checks `/proc/<pid>/fd`, `/proc/<pid>/maps`, hostname write and the sysfs tree) |
| `unix-elf-rust.png` | ELF loader launching `/bin/hello`, the Rust component, `sed` and `ps` through `sh` |

The account names in the captures are the default local account `user` and the
test accounts `bob` and `visiteur`. No user name from a real person is stored
or shown.

The captures come from a 1024x768 framebuffer with builds from 0.1.42x up
to `0.1.713` (the browser capture set: 0.1.713; the Unix set: 0.1.502).
The Unix set is regenerated with
`python3 tools/qemu/qemu-desktop.py windclone.iso unixshots`. The source captures
are kept in `captures/`.
