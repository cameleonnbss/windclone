# Screenshots

Each PNG here is the framebuffer of a QEMU run, captured after real PS/2 mouse
and keyboard input (the monitor sequence of `tools/qemu/qemu-desktop.py`). They are
not mock-ups.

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

The real web set (0.1.713, scenario `realweb`, real pages over the
network, captured with the QEMU monitor; the browser window leaves the
left 34 px rail in front of the page; `web-wikipedia-sommaire.png` and
`web-wikipedia-article.png` are still the 0.1.656 captures because the
0.1.713 `realweb` run reports `wikipedia_scroll=0`: on this main base
(0.1.708+) the complete Wikipedia sheet puts the Vector menu first and
the article lower, and the wheel does not reach the page):

| File | Page |
|---|---|
| `web-github-windclone.png` | `github.com/cameleonnbss/windclone`: header, Sign in / Sign up, tabs, branch `main`, root files, Code button |
| `web-google-recherche.png` | Google search `?q=windclone` without JavaScript: the browser falls back to DuckDuckGo HTML (`windclone at DuckDuckGo`: « Including results for windclone », « Winclone 10 Standard - TwoCanoes ») |
| `web-youtube-accueil.png` | YouTube home: logo, search field, chips, real video thumbnails and titles |
| `web-youtube-lecture.png` | YouTube watch page `dQw4w9WgXcQ`: real thumbnail, title, playback bar (`v` plays the stream) |
| `web-wikipedia.png` | `fr.wikipedia.org/wiki/Windows_11` top: logo, search field, menu |
| `web-wikipedia-sommaire.png` | (0.1.656) Same page after a few wheel notches: infobox rows and styles from the Wikipedia `load.php` sheets (libcss) |
| `web-wikipedia-article.png` | (0.1.656) Same page further down: the article text with its blue links, spaces kept between inline words |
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
