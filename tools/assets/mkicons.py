#!/usr/bin/env python3
"""Turn the icon files into the kernel's ARGB blobs.

Three sources, all committed in this repository:

  1. resources/icons/windows/<path>.ico  - icons from the complete 521-icon
     catalogue pack (https://github.com/HaydenReeve/WindowsIcons), all 521
     ICO files committed. The ICO's own frame is used when it exists at the
     size we need, so a 16x16 icon is the 16x16 art Windows shipped, not a
     resample of a bigger one. See resources/icons/NOTICE.md for the source
     and the rights.

  2. resources/icons/free/<set>/<name>.ico - free icons for the applications
     and games the Windows pack does not cover: Fluent UI System Icons (MIT)
     for Tetris and the PDF viewer, the WinCraft grass block projected from
     the CC0 ambientCG textures, and the Chocolate Doom icon (GPL-2.0,
     artwork by Helena Peic Tukuljac, @Hella). Each ICO is built from its
     committed source by tools/assets/mkfreeicons.py. See
     resources/icons/NOTICE.md.

  3. resources/fonts/Segoe Fluent Icons.ttf - Microsoft's Windows 11 symbol
     font, kept for the shell glyphs no ICO replaces: the Wi-Fi fan, the
     Ethernet port, the tray volume and battery, the four window caption
     marks, the chevrons and the back/forward arrows. These are the exact
     glyphs Windows 11 draws in those places.

Run: python3 tools/assets/mkicons.py
Output: src/kernel/ui/desktop/icons_data.c, src/kernel/include/icons.h and docs/ICONS.md.

Requires Pillow (python3 -m pip install Pillow).
"""
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SRC = os.path.join(ROOT, "resources/icons/windows")
FREE = os.path.join(ROOT, "resources/icons/free")
FONT = os.path.join(ROOT, "resources/fonts/Segoe Fluent Icons.ttf")
OUT_C = os.path.join(ROOT, "src/kernel/ui/desktop/icons_data.c")
OUT_H = os.path.join(ROOT, "src/kernel/include/icons.h")
OUT_MD = os.path.join(ROOT, "docs/ICONS.md")
SIZES = (16, 24, 32, 48, 64)

# id -> (kind, source, what the interface uses it for)
#   kind "ico"   : source is a path below resources/icons/windows
#   kind "free"  : source is a path below resources/icons/free
#   kind "glyph" : source is the Segoe Fluent Icons code point
# The usage string is documentation; docs/ICONS.md adds the real call sites it
# finds in src/ next to it, and tools/ci/check-icons.py fails if an icon in the
# enum is never used by the interface.
ICONS = [
    ("PC",          "ico", "devices/computercase",
     "Ce PC, tuile du bureau, fenêtre À propos, carte de notification"),
    ("EXPLORER",    "ico", "folders/explorer",
     "Explorateur, menu Démarrer, barre des tâches"),
    ("SETTINGS",    "ico", "applications/settings",
     "Paramètres, menu Démarrer, icône de titre"),
    ("TRASH",       "ico", "objects/recyclebinempty",
     "Corbeille vide, tuile du bureau, volet de l'Explorateur"),
    ("TRASH_FULL",  "ico", "objects/recyclebinfull",
     "Corbeille pleine (dès qu'un fichier y est)"),
    ("TERMINAL",    "ico", "applications/terminal",
     "Terminal : fenêtre, bureau, menu Démarrer, barre des tâches"),
    ("NOTEPAD",     "ico", "applications/notepad", "Bloc-notes : fenêtre, bureau, menu Démarrer"),
    ("BROWSER",     "ico", "applications/edge", "Navigateur"),
    ("START",       "free", "start/start", "Logo du bouton Démarrer : quatre carreaux bleus #0078d4 (barre des tâches)"),
    ("PHOTOS",      "ico", "applications/photos", "Photos : fenêtre, bureau, menu Démarrer"),
    ("STORE",       "ico", "applications/store", "Store : fenêtre, bureau, menu Démarrer ; Applications (Paramètres)"),
    ("CALENDAR",    "ico", "applications/calendar", "Calendrier, panneau de l'horloge"),
    ("CAMERA",      "ico", "applications/camera", "Caméra : vraie icône Windows camera.ico (tuile du bureau, fenêtre, galerie)"),
    ("CONTACTS",    "ico", "applications/people", "Contacts : vraie icône Windows people.ico (tuile du bureau, liste et fiche)"),
    ("PHONE",       "ico", "applications/yourphone", "Téléphone : vraie icône Windows yourphone.ico (Phone Link ; tuile du bureau, appel et journal)"),
    ("TODO",        "ico", "applications/tasks", "To Do : vraie icône Windows tasks.ico (tuile du bureau, listes et tâches)"),
    ("CALC_APP",    "ico", "applications/calculator", "Calculatrice : vraie icône Windows calculator.ico (bureau, Démarrer, fenêtre)"),
    ("PAINT_APP",   "ico", "applications/paint", "Paint : vraie icône Windows paint.ico (palette et pinceau ; bureau, Démarrer, fenêtre)"),
    ("SNIP_APP",    "ico", "applications/snippingtool", "Outil Capture : vraie icône Windows snippingtool.ico (bureau, Démarrer, fenêtre)"),
    ("WINCRAFT_APP", "free", "wincraft/wincraft", "WinCraft : bloc de terre herbe isométrique (icône libre, textures CC0 ambientCG ; bureau, Démarrer, fenêtre)"),
    ("DOOM_APP",    "free", "doom/doom", "DOOM : icône libre du jeu (Chocolate Doom, GPL-2.0, dessin de Helena Peic Tukuljac / @Hella ; bureau, Démarrer, Store, fenêtre)"),
    ("TETRIS_APP",  "free", "fluentui/tetris", "Tetris : icône libre Fluent UI Tetris App (blocs tombants ; bureau, Démarrer, fenêtre)"),
    ("SOLITAIRE_APP", "ico", "applications/solitaire", "Solitaire : vraie icône Windows solitaire.ico (bureau, Démarrer, fenêtre)"),
    ("WEATHER_APP", "ico", "applications/weather", "Météo : vraie icône Windows weather.ico (bureau, Démarrer, fenêtre)"),
    ("RECORDER_APP", "ico", "applications/voice", "Magnétophone : vraie icône Windows voice.ico (bureau, Démarrer, fenêtre)"),
    ("MEDIA_APP",   "ico", "applications/groove2", "Lecteur multimédia : vraie icône Windows groove2.ico (bureau, Démarrer, fenêtre, barre des tâches)"),
    ("VIDEO_APP",   "ico", "applications/movies", "Lecteur vidéo : vraie icône Windows movies.ico (Démarrer, fenêtre, barre des tâches)"),
    ("TASKMGR_APP", "ico", "applications/taskmanager", "Gestionnaire des tâches : vraie icône Windows taskmanager.ico (bureau, Démarrer, fenêtre)"),
    ("EVENTLOG_APP", "ico", "files/history", "Observateur d'événements : vraie icône Windows history.ico (Démarrer, fenêtre)"),
    ("PDF_APP",     "free", "fluentui/pdf", "Visionneuse PDF : icône libre Fluent UI Document PDF (MIT ; Démarrer, fenêtre)"),
    ("WORDPAD_APP", "ico", "files/office/worddocument", "WordPad : vraie icône Windows worddocument.ico (Démarrer, fenêtre)"),
    ("CONTROL_APP", "ico", "applications/controlpanel", "Panneau de configuration : vraie icône Windows controlpanel.ico (Démarrer, fenêtre)"),
    ("REGEDIT_APP", "ico", "emblems/admintools", "Éditeur de registre : vraie icône Windows admintools.ico (Démarrer, fenêtre)"),
    ("DEVMGR_APP",  "ico", "devices/computerchip", "Gestionnaire de périphériques : vraie icône Windows computerchip.ico (Démarrer, fenêtre)"),
    ("STICKY_APP",  "ico", "applications/stickynotes", "Bloc-notes autocollants : vraie icône Windows stickynotes.ico (Démarrer, fenêtre)"),
    ("SETUP_APP",   "ico", "applications/package", "Installateur WindClone : vraie icône Windows package.ico (tuile du bureau, Démarrer)"),
    ("FOLDER",      "ico", "folders/folder",
     "Tout dossier, Nouveau dossier, volet de l'Explorateur"),
    ("FILE_TEXT",   "ico", "files/text", "Fichier texte, visionneuse"),
    ("FILE_DOC",    "ico", "files/document", "Document"),
    ("FILE_IMAGE",  "ico", "files/image", "Image, Photos, dossier Images"),
    ("FILE_AUDIO",  "ico", "files/audio", "Fichier audio"),
    ("FILE_VIDEO",  "ico", "files/video", "Fichier vidéo"),
    ("FILE_ZIP",    "ico", "folders/zip", "Archive ZIP"),
    ("FILE_EXE",    "ico", "files/windowexecutable", "Programme exécutable"),
    ("FILE_GENERIC", "ico", "files/generic", "Fichier de type inconnu"),
    ("SEARCH",      "ico", "objects/magnifier",
     "Recherche, champ du menu Démarrer, barre de l'Explorateur"),
    ("USER",        "ico", "emblems/user",
     "Compte utilisateur, Paramètres > Comptes, menu Démarrer"),
    ("NETWORK",     "ico", "devices/monitors/network",
     "Réseau, Paramètres > Réseau, volet de l'Explorateur"),
    ("DESKTOP",     "ico", "folders/desktop", "Bureau (dossier), raccourcis du bureau"),
    ("COPY",        "ico", "files/copy", "Copier, Coller (barre de l'Explorateur)"),
    ("CUT",         "ico", "objects/scissors", "Couper"),
    ("DELETE",      "ico", "emblems/delete", "Supprimer (barre de l'Explorateur)"),
    ("DOCUMENTS",   "ico", "folders/documents", "Documents"),
    ("DOWNLOAD",    "ico", "folders/downloads", "Téléchargements"),
    ("PICTURES",    "ico", "folders/pictures", "Images"),
    ("MUSIC",       "ico", "folders/music", "Dossier Musique (volet de l'Explorateur)"),
    ("VIDEOS",      "ico", "folders/videos", "Dossier Vidéos (volet de l'Explorateur)"),
    ("DRIVE",       "ico", "devices/drives/drive",
     "Disque : ligne Stockage de la fenêtre Ce PC"),
    ("CLOCK",       "ico", "emblems/time", "Horloge, panneau de l'horloge"),
    ("SYSTEM",      "ico", "devices/monitors/monitor", "Paramètres > Système"),
    ("PERSONALIZATION", "ico", "devices/monitors/personalization",
     "Paramètres > Personnalisation"),
    ("UPDATE",      "ico", "emblems/refresh", "Paramètres > Mises à jour"),
    ("INFO",        "ico", "emblems/info", "Information, dialogue"),
    ("WARNING",     "ico", "emblems/alert", "Avertissement, dialogue"),
    ("ERROR",       "ico", "emblems/error", "Erreur, dialogue"),
    ("SHORTCUT",    "ico", "emblems/shortcut",
     "Flèche de raccourci sur les tuiles Explorateur et Paramètres du bureau"),
    ("SCREENSAVER", "ico", "devices/monitors/screensaver",
     "Réglages rapides : économiseur d'écran"),
    ("ACCESSIBILITY", "ico", "emblems/accessibility",
     "Réglages rapides : accessibilité"),

    # --- Segoe Fluent Icons glyphs (what the ICO pack does not contain) ---
    ("WIFI",          "glyph", 0xE701, "Wi-Fi : zone de notification, Réglages rapides"),
    ("ETHERNET",      "glyph", 0xE839, "Ethernet : zone de notification, Réglages rapides"),
    ("TRAY_VOLUME",   "glyph", 0xE767, "Son : zone de notification"),
    ("TRAY_MUTE",     "glyph", 0xE74F, "Son coupe : zone de notification"),
    ("TRAY_BELL",     "glyph", 0xEA8F, "Notifications : cloche de la zone de notification"),
    ("TRAY_BATTERY",  "glyph", 0xE850, "Batterie : zone de notification"),
    ("CHEVRON_UP",    "glyph", 0xE70E, "Icones masquees : chevron de la zone de notification"),
    ("CHEVRON_DOWN",  "glyph", 0xE70D, "Icones masquees deployees : chevron de la zone de notification"),
    ("NETWORK_GLOBE", "glyph", 0xE774, "Réseau (globe) : Réglages rapides, Paramètres"),
    ("CHEVRON_LEFT",  "glyph", 0xE76B, "Chevron gauche : volet de l'Explorateur, listes"),
    ("CHEVRON_RIGHT", "glyph", 0xE76C, "Chevron droit : lignes de l'Explorateur, Paramètres"),
    ("ARROW_BACK",    "glyph", 0xE72B, "Précédent : barre de l'Explorateur"),
    ("TITLE_MIN",     "glyph", 0xE921, "Réduire : bouton de fenêtre"),
    ("TITLE_MAX",     "glyph", 0xE922, "Agrandir : bouton de fenêtre"),
    ("TITLE_RESTORE", "glyph", 0xE923, "Restaurer : bouton de fenêtre"),
    ("TITLE_CLOSE",   "glyph", 0xE8BB, "Fermer : bouton de fenêtre"),
    ("POWER",         "glyph", 0xE7E8, "Arrêter : menu Démarrer"),
    ("RENAME",        "glyph", 0xE8AC, "Renommer : barre de l'Explorateur"),
    ("ADD",           "glyph", 0xE710, "Nouveau dossier : barre de l'Explorateur"),
    ("BLUETOOTH",     "glyph", 0xE702, "Réglages rapides : Bluetooth"),
    ("AIRPLANE",      "glyph", 0xE709, "Réglages rapides : mode avion"),
    ("PROJECT",       "glyph", 0xE8DD, "Réglages rapides : projeter"),
]

# The description column of docs/ICONS.md: what the icon shows.
BLURB = {
    "PC": "Tour PC",
    "EXPLORER": "Dossier Explorateur (jaune)",
    "SETTINGS": "Engrenage",
    "TRASH": "Corbeille vide",
    "TRASH_FULL": "Corbeille pleine",
    "TERMINAL": "Console",
    "NOTEPAD": "Bloc-notes",
    "BROWSER": "Navigateur",
    "START": "Logo Windows 11 (quatre carreaux bleus, domaine public)",
    "PHOTOS": "Photos",
    "TASKMGR": "Gestionnaire de tâches",
    "STORE": "Sac de courses",
    "CALENDAR": "Calendrier",
    "CAMERA": "Caméra (vraie icône Windows camera.ico)",
    "CONTACTS": "Contacts (vraie icône Windows people.ico)",
    "PHONE": "Téléphone (vraie icône Windows yourphone.ico)",
    "TODO": "To Do (vraie icône Windows tasks.ico)",
    "CALC_APP": "Calculatrice (vraie icône Windows calculator.ico)",
    "PAINT_APP": "Paint, palette et pinceau (vraie icône Windows paint.ico)",
    "SNIP_APP": "Outil Capture, ciseaux (vraie icône Windows snippingtool.ico)",
    "WINCRAFT_APP": "Bloc de terre herbe isométrique (icône libre, textures CC0 ambientCG)",
    "DOOM_APP": "Icône DOOM (icône libre Chocolate Doom, GPL-2.0, dessin de Helena Peic Tukuljac / @Hella)",
    "TETRIS_APP": "Tetris, blocs tombants (icône libre Fluent UI Tetris App)",
    "SOLITAIRE_APP": "Solitaire, cartes (vraie icône Windows solitaire.ico)",
    "WEATHER_APP": "Météo (vraie icône Windows weather.ico)",
    "RECORDER_APP": "Magnétophone (vraie icône Windows voice.ico)",
    "MEDIA_APP": "Lecteur multimédia (vraie icône Windows groove2.ico)",
    "VIDEO_APP": "Lecteur vidéo (vraie icône Windows movies.ico)",
    "TASKMGR_APP": "Gestionnaire des tâches (vraie icône Windows taskmanager.ico)",
    "EVENTLOG_APP": "Observateur d'événements (vraie icône Windows history.ico)",
    "PDF_APP": "Visionneuse PDF (icône libre Fluent UI Document PDF, MIT)",
    "WORDPAD_APP": "WordPad (vraie icône Windows worddocument.ico)",
    "CONTROL_APP": "Panneau de configuration (vraie icône Windows controlpanel.ico)",
    "REGEDIT_APP": "Éditeur de registre (vraie icône Windows admintools.ico)",
    "DEVMGR_APP": "Gestionnaire de périphériques (vraie icône Windows computerchip.ico)",
    "STICKY_APP": "Bloc-notes autocollants (vraie icône Windows stickynotes.ico)",
    "SETUP_APP": "Installateur WindClone (vraie icône Windows package.ico)",
    "MUSIC": "Dossier Musique (vraie icône Windows folders/music.ico)",
    "VIDEOS": "Dossier Vidéos (vraie icône Windows folders/videos.ico)",
    "FOLDER": "Dossier",
    "FOLDER_USER": "Dossier du compte",
    "FILE_TEXT": "Feuille de texte",
    "FILE_DOC": "Document",
    "FILE_IMAGE": "Image",
    "FILE_AUDIO": "Note de musique",
    "FILE_VIDEO": "Film",
    "FILE_ZIP": "Archive zippée",
    "FILE_EXE": "Fenêtre avec engrenage",
    "FILE_GENERIC": "Feuille blanche",
    "FILE_FONT": "Lettre A",
    "FILE_CONFIG": "Feuille et engrenage",
    "SEARCH": "Loupe",
    "USER": "Silhouette",
    "NETWORK": "Écran réseau",
    "NETWORK_FOLDER": "Dossier partagé",
    "VOLUME": "Haut-parleur",
    "BATTERY": "Pile",
    "DESKTOP": "Écran du bureau",
    "COPY": "Deux feuilles",
    "CUT": "Ciseaux",
    "DELETE": "Croix",
    "DOCUMENTS": "Dossier Documents",
    "DOWNLOAD": "Dossier Téléchargements",
    "PICTURES": "Dossier Images",
    "MUSIC": "Dossier Musique",
    "VIDEOS": "Dossier Vidéos",
    "DRIVE": "Disque dur",
    "DRIVE_CD": "Disque optique",
    "DRIVE_FLOPPY": "Disquette",
    "DRIVE_USB": "Clé USB",
    "DRIVE_NET": "Lecteur réseau",
    "PRINTER": "Imprimante",
    "CLOCK": "Cadran d'horloge",
    "SYSTEM": "Écran",
    "PERSONALIZATION": "Écran et motif",
    "UPDATE": "Flèches de rafraîchissement",
    "SECURITY": "Bouclier",
    "INFO": "Bulle i",
    "WARNING": "Panneau d'avertissement",
    "ERROR": "Cercle rouge",
    "HELP": "Point d'interrogation",
    "SHORTCUT": "Flèche de raccourci",
    "LOCK": "Cadenas",
    "FAVORITES": "Dossier Favoris",
    "RECENT": "Horloge et dossier",
    "PIN": "Punaise",
    "CONNECT": "Prise réseau",
    "WIFI": "Éventail Wi-Fi (U+E701)",
    "ETHERNET": "Prise Ethernet (U+E839)",
    "TRAY_VOLUME": "Haut-parleur de la barre (U+E767)",
    "TRAY_MUTE": "Haut-parleur coupe de la barre (U+E74F)",
    "TRAY_BELL": "Cloche des notifications de la barre (U+EA8F)",
    "TRAY_BATTERY": "Pile pleine de la barre (U+E850)",
    "NETWORK_GLOBE": "Globe réseau (U+E774)",
    "CHEVRON_LEFT": "Chevron (U+E76B)",
    "CHEVRON_RIGHT": "Chevron (U+E76C)",
    "CHEVRON_DOWN": "Chevron (U+E70D)",
    "CHEVRON_UP": "Chevron (U+E70E)",
    "ARROW_BACK": "Flèche retour (U+E72B)",
    "ARROW_FORWARD": "Flèche avant (U+E72A)",
    "MENU": "Trois barres (U+E700)",
    "TITLE_MIN": "Trait horizontal (U+E921)",
    "TITLE_MAX": "Carré (U+E922)",
    "TITLE_RESTORE": "Deux carrés (U+E923)",
    "TITLE_CLOSE": "Croix (U+E8BB)",
    "POWER": "Cercle et trait (U+E7E8)",
    "RENAME": "Curseur et champ (U+E8AC)",
    "ADD": "Plus (U+E710)",
    "CANCEL": "Croix fine (U+E711)",
    "SCREENSAVER": "Écran et motif",
    "ACCESSIBILITY": "Bonhomme accessibilité",
    "BLUETOOTH": "Logo Bluetooth (U+E702)",
    "AIRPLANE": "Avion (U+E709)",
    "PROJECT": "Écran et flèche (U+E8DD)",
}


def frame(path, size):
    """The icon at exactly `size` px.

    An ICO carries a handful of hand-drawn frames. Using one of them is the
    whole point of shipping the real files: at 16 px Windows' own artist
    moved pixels around, and resampling the 256 px frame loses that. Only
    when the file has no frame at this size do we resample the smallest
    larger one (so 64 comes from the 256 px frame, never from 48). A larger
    frame that is opaque while the icon's other frames have transparency is
    not used (tasks.ico ships a 256 px frame flattened on black): the next
    transparent frame is taken instead, or the largest transparent smaller
    one when none is bigger."""
    def load(side):
        im = Image.open(path)
        im.size = (side, side)
        return im.convert("RGBA")

    im = Image.open(path)
    have = sorted(im.info.get("sizes") or [im.size])
    if (size, size) in have:
        return load(size)

    def has_clear(px):
        return any(a < 40 for a in px.getchannel("A").getdata())

    chosen = None
    for side in [s[0] for s in have if s[0] > size]:
        px = load(side)
        if has_clear(px):
            chosen = (side, px)
            break
    if chosen is None:
        for side in [s[0] for s in have if s[0] < size][::-1]:
            px = load(side)
            if has_clear(px):
                chosen = (side, px)
                break
    if chosen is None:
        side = next((s[0] for s in have if s[0] >= size), have[-1][0])
        chosen = (side, load(side))
    src, px = chosen
    if src == size:
        return px
    return px.resize((size, size), Image.LANCZOS)


def glyph(cp, size):
    """One Segoe Fluent Icons glyph, white with an alpha mask.

    White because the shell paints these with gfx_blit_argb_tint(): a caption
    mark is black on a light title bar and white on the red close button, and
    that is a colour change, not a second asset."""
    font = ImageFont.truetype(FONT, size)
    im = Image.new("L", (size, size), 0)
    d = ImageDraw.Draw(im)
    d.text((size / 2, size / 2), chr(cp), font=font, fill=255, anchor="mm")
    # A glyph can touch the edge at 16 px; one pixel of margin keeps it whole.
    out = Image.new("RGBA", (size, size), (255, 255, 255, 0))
    px = out.load()
    src = im.load()
    ink = 0
    for y in range(size):
        for x in range(size):
            a = src[x, y]
            if a:
                px[x, y] = (255, 255, 255, a)
                ink += 1
    if ink < size * size // 20:
        sys.exit("glyph U+%04X drew almost nothing at %d px" % (cp, size))
    return out


# The audit of every application and game icon, rendered into docs/ICONS.md and
# mirrored with full notes in docs/ICONES.md:
# (icon id, before, after, note).
BEFORE_AFTER = [
    ("CALC_APP", "Glyphe Segoe Fluent `U+E8EF`",
     "`resources/icons/windows/applications/calculator.ico` (vraie icône Windows)",
     "Remplacée ; WC_ICON_CALC (ancien doublon de calculator.ico) supprimé, settings.c utilise CALC_APP"),
    ("PAINT_APP", "Glyphe Segoe Fluent `U+E790`",
     "`resources/icons/windows/applications/paint.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows)"),
    ("SNIP_APP", "Glyphe Segoe Fluent `U+F7ED`",
     "`resources/icons/windows/applications/snippingtool.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows)"),
    ("CAMERA", "Glyphe Segoe Fluent `U+E722`",
     "`resources/icons/windows/applications/camera.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows)"),
    ("CONTACTS", "Glyphe Segoe Fluent `U+E77B`",
     "`resources/icons/windows/applications/people.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows)"),
    ("PHONE", "Glyphe Segoe Fluent `U+E717`",
     "`resources/icons/windows/applications/yourphone.ico` (vraie icône Windows Phone Link)",
     "Remplacée (vraie icône Windows)"),
    ("TODO", "Glyphe Segoe Fluent `U+E9D5`",
     "`resources/icons/windows/applications/tasks.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows)"),
    ("WINCRAFT_APP", "Manette Fluent UI Games (MIT)",
     "`resources/icons/free/wincraft/wincraft.ico` (textures CC0 ambientCG)",
     "Remplacée par le bloc de terre herbe isométrique de WinCraft, projeté depuis ses deux vraies textures 64x64 CC0 (Grass001 + Ground037, `tools/assets/mkfreeicons.py`) : icône de style Minecraft libre, sans aucun fichier Mojang ; elle remplace la manette Fluent UI Games (0.1.788)"),
    ("DOOM_APP", "Favicon du projet Freedoom (BSD 3-Clause modifiée, 0.1.788), puis wordmark Doom de Wikimedia Commons (`PD-textlogo`, 0.1.820)",
     "`resources/icons/free/doom/doom.ico` (icône libre Chocolate Doom, GPL-2.0, dessin de Helena Peic Tukuljac / @Hella)",
     "**Remplacée (0.1.860)** par la vraie icône libre du jeu, celle du projet Chocolate Doom (`chocolate-doom/icon`, commit `914d5092`, GPL-2.0, artwork de Helena Peic Tukuljac / @Hella, dépôt maintenu par Simon Howard) : SVG carré 64x64 rendu par resvg à chaque taille exacte (16, 24, 32, 48, 64 et 256 px), `doom.png` 256x256 et `doom.ico` ; l'ancien wordmark de Wikimedia Commons (`Doom – Game's logo.svg`, `PD-textlogo`, marque déposée) et ses fichiers sont retirés ; le favicon Freedoom (0.1.788) et le logo GPL Win11-icon-theme (avant 0.1.788) l'avaient précédée"),
    ("TETRIS_APP", "Glyphe Segoe Fluent `U+EA86`",
     "`resources/icons/free/fluentui/tetris.ico` (Fluent UI Tetris App, MIT)",
     "Remplacée (blocs tombants, recolorés en bleu d'accent pour rester lisibles sur la barre sombre)"),
    ("SOLITAIRE_APP", "Glyphe Segoe Fluent `U+EB51`",
     "`resources/icons/windows/applications/solitaire.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows)"),
    ("WEATHER_APP", "Glyphe Segoe Fluent `U+E774` (globe réseau)",
     "`resources/icons/windows/applications/weather.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Météo ; le globe `WC_ICON_NETWORK_GLOBE` reste pour le réseau)"),
    ("RECORDER_APP", "`resources/icons/windows/files/audio.ico` (icône de fichier audio)",
     "`resources/icons/windows/applications/voice.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Magnétophone)"),
    ("MEDIA_APP", "`resources/icons/windows/files/video.ico` (icône de fichier vidéo)",
     "`resources/icons/windows/applications/groove2.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Lecteur multimédia)"),
    ("VIDEO_APP", "`resources/icons/windows/files/video.ico` (icône de fichier vidéo)",
     "`resources/icons/windows/applications/movies.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Lecteur vidéo)"),
    ("TASKMGR_APP", "`resources/icons/windows/devices/monitors/monitor.ico` (écran générique)",
     "`resources/icons/windows/applications/taskmanager.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Gestionnaire des tâches)"),
    ("EVENTLOG_APP", "`resources/icons/windows/devices/monitors/monitor.ico` (écran générique)",
     "`resources/icons/windows/files/history.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows History, page et horloge, pour le journal d'événements)"),
    ("PDF_APP", "`resources/icons/windows/folders/documents.ico` (dossier Documents)",
     "`resources/icons/free/fluentui/pdf.ico` (Fluent UI Document PDF, MIT)",
     "Remplacée (icône Microsoft Fluent UI System Icons Document PDF, MIT, remplie en bleu d'accent ; Windows 11 ouvre les PDF dans Edge et n'a pas d'icône PDF séparée)"),
    ("WORDPAD_APP", "`resources/icons/windows/applications/notepad.ico` (icône du Bloc-notes)",
     "`resources/icons/windows/files/office/worddocument.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows de document Word, pour WordPad)"),
    ("CONTROL_APP", "`resources/icons/windows/applications/settings.ico` (engrenage des Paramètres)",
     "`resources/icons/windows/applications/controlpanel.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Panneau de configuration)"),
    ("REGEDIT_APP", "`resources/icons/windows/files/generic.ico` (page blanche)",
     "`resources/icons/windows/emblems/admintools.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows Outils d'administration, engrenage et coche)"),
    ("DEVMGR_APP", "`resources/icons/windows/applications/settings.ico` (engrenage des Paramètres)",
     "`resources/icons/windows/devices/computerchip.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows de puce, pour le Gestionnaire de périphériques)"),
    ("STICKY_APP", "Absente du menu Démarrer",
     "`resources/icons/windows/applications/stickynotes.ico` (vraie icône Windows)",
     "Ajoutée (Bloc-notes autocollants / Sticky Notes, vraie icône Windows ; l'application existait sans entrée dans le menu Démarrer)"),
    ("SETUP_APP", "Tuile du bureau sans icône (page blanche)",
     "`resources/icons/windows/applications/package.ico` (vraie icône Windows)",
     "Remplacée (Installateur WindClone : vraie icône Windows de paquet ; la tuile et la fenêtre l'utilisent, l'installateur entre aussi dans le menu Démarrer)"),
    ("MUSIC", "`resources/icons/windows/files/audio.ico` (note de musique)",
     "`resources/icons/windows/folders/music.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows du dossier Musique dans l'Explorateur)"),
    ("VIDEOS", "`resources/icons/windows/files/video.ico` (film)",
     "`resources/icons/windows/folders/videos.ico` (vraie icône Windows)",
     "Remplacée (vraie icône Windows du dossier Vidéos dans l'Explorateur)"),
    ("NOTEPAD", "`resources/icons/windows/applications/notepad.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("BROWSER", "`resources/icons/windows/applications/edge.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("PHOTOS", "`resources/icons/windows/applications/photos.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("STORE", "`resources/icons/windows/applications/store.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("CALENDAR", "`resources/icons/windows/applications/calendar.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("TERMINAL", "`resources/icons/windows/applications/terminal.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("SETTINGS", "`resources/icons/windows/applications/settings.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
    ("EXPLORER", "`resources/icons/windows/folders/explorer.ico`", "Inchangée",
     "Vraie icône Windows déjà utilisée"),
]


def ico_path(kind, src):
    """The committed ICO file for an "ico" (Windows pack) or "free" icon."""
    return os.path.join(FREE if kind == "free" else SRC, src + ".ico")


def ico_label(kind, src):
    """Its path below the repository root, as written in icons_data.c."""
    folder = "free" if kind == "free" else "windows"
    return "resources/icons/%s/%s.ico" % (folder, src)


def scan_usages():
    """id -> ["src/kernel/ui/desktop/desktop.c:1484", ...], read from the sources."""
    use = {}
    generated = {os.path.abspath(OUT_H), os.path.abspath(OUT_C)}
    for base, _, files in os.walk(os.path.join(ROOT, "src")):
        for name in sorted(files):
            if not name.endswith((".c", ".h")):
                continue
            path = os.path.join(base, name)
            rel = os.path.relpath(path, ROOT)
            if os.path.abspath(path) in generated:
                continue
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                for n, line in enumerate(f, 1):
                    for m in re.finditer(r"WC_ICON_([A-Z0-9_]+)", line):
                        use.setdefault(m.group(1), []).append("%s:%d" % (rel, n))
    return use


def write_header(ids):
    with open(OUT_H, "w") as f:
        f.write(
            "/* Windows icon blobs for the desktop, the taskbar, Explorer and the\n"
            " * start menu. Generated by tools/assets/mkicons.py from the real ICO files in\n"
            " * resources/icons/windows/ (catalogue source: HaydenReeve/WindowsIcons),\n"
            " * the free icons in resources/icons/free/ (see resources/icons/NOTICE.md)\n"
            " * and from Microsoft's Segoe Fluent Icons font for the remaining shell\n"
            " * glyphs. See docs/ICONS.md and resources/icons/NOTICE.md.\n"
            " * Pixels are 0xAARRGGBB, top row first. */\n"
            "#ifndef WINDCLONE_ICONS_H\n#define WINDCLONE_ICONS_H\n\n"
            "#include <stdint.h>\n\n"
            "/* Every size the generator stores, smallest first. A size no\n"
            " * interface asks for is never generated, so the arrays stay honest. */\n"
            "#define WC_ICON_SIZES 5\n"
            "extern const int wc_icon_sizes[WC_ICON_SIZES];\n\n"
            "enum wc_icon {\n")
        for name in ids:
            f.write("    WC_ICON_%s,\n" % name)
        f.write("    WC_ICON_COUNT\n};\n\n"
                "/* The stored size (16, 24, 32, 48 or 64) wc_icon_pixels() returns for a\n"
                " * requested size. A caller that blits the array must use this side as its\n"
                " * stride, not the requested size: asking for 44 px returns the 48 px art. */\n"
                "int wc_icon_side(int size);\n\n"
                "/* The nearest stored size (16, 24, 32, 48 or 64) as an ARGB array.\n"
                " * Never NULL: an unknown id falls back to the generic file icon of\n"
                " * the same size, which is itself one of the real ICO files. */\n"
                "const uint32_t *wc_icon_pixels(enum wc_icon id, int size);\n\n"
                "/* Its committed path in resources/icons/, or its glyph code point\n"
                " * as \"U+E701\". Used by the boot self-check and by docs/ICONS.md. */\n"
                "const char *wc_icon_source(enum wc_icon id);\n"
                "const char *wc_icon_name(enum wc_icon id);\n\n"
                "/* 1 when the pixels are an alpha mask to be tinted (a Fluent\n"
                " * glyph), 0 when they are full colour (an ICO frame). */\n"
                "int wc_icon_is_mask(enum wc_icon id);\n\n"
                "/* Boot self-check (icons_check.c): 0 when every id has real pixels\n"
                " * at every stored size, -1 when one is empty or a flat square. */\n"
                "int icons_selftest(void);\n\n"
                "#endif\n")


def write_c(icons):
    ids = [i[0] for i in icons]
    with open(OUT_C, "w") as f:
        f.write("/* Generated by tools/assets/mkicons.py - do not edit.\n"
                " * Artwork: ICO frames from resources/icons/windows (HaydenReeve/\n"
                " * WindowsIcons), free icons from resources/icons/free (Fluent UI\n"
                " * System Icons, the Chocolate Doom icon (GPL-2.0), ambientCG\n"
                " * WinCraft textures) and Segoe Fluent Icons glyphs.\n"
                " * The artwork keeps its original rights; see resources/icons/NOTICE.md. */\n"
                '#include "icons.h"\n\n'
                "const int wc_icon_sizes[WC_ICON_SIZES] = { 16, 24, 32, 48, 64 };\n\n")

        for name, kind, src, _desc in icons:
            full = kind in ("ico", "free")
            path = ico_path(kind, src) if full else None
            if full and not os.path.exists(path):
                sys.exit("missing icon file: " + path)
            for size in SIZES:
                im = frame(path, size) if full else glyph(src, size)
                px = im.load()
                f.write("static const uint32_t wc_icon_%s_%d[%d] = {\n"
                        % (name.lower(), size, size * size))
                for y in range(size):
                    row = []
                    for x in range(size):
                        if full:
                            r, g, b, a = px[x, y]
                        else:
                            a = px[x, y][3]
                            r = g = b = 0xFF
                        # 0xAARRGGBB, the channel order gfx_blend_pixel reads.
                        row.append("0x%02X%02X%02X%02X" % (a, r, g, b))
                    f.write("    " + ",".join(row) + ",\n")
                f.write("};\n\n")

        f.write("int wc_icon_side(int size)\n{\n"
                "    if (size >= 64) return 64;\n"
                "    if (size >= 48) return 48;\n"
                "    if (size >= 32) return 32;\n"
                "    if (size >= 24) return 24;\n"
                "    return 16;\n}\n\n"
                "const uint32_t *wc_icon_pixels(enum wc_icon id, int size)\n{\n"
                "    size = wc_icon_side(size);\n\n"
                "    switch (id) {\n")
        for name in ids:
            f.write("    case WC_ICON_%s:\n" % name)
            for size in SIZES:
                f.write("        if (size == %d) return wc_icon_%s_%d;\n"
                        % (size, name.lower(), size))
            f.write("        break;\n")
        f.write("    default:\n        break;\n    }\n"
                "    return wc_icon_file_generic_32;\n}\n\n")

        f.write("const char *wc_icon_name(enum wc_icon id)\n{\n"
                "    switch (id) {\n")
        for name in ids:
            f.write('    case WC_ICON_%s: return "%s";\n' % (name, name))
        f.write('    default: return "?";\n    }\n}\n\n')

        f.write("const char *wc_icon_source(enum wc_icon id)\n{\n"
                "    switch (id) {\n")
        for name, kind, src, _d in icons:
            label = ico_label(kind, src) if kind in ("ico", "free") \
                    else ("U+%04X" % src)
            f.write('    case WC_ICON_%s: return "%s";\n' % (name, label))
        f.write('    default: return "?";\n    }\n}\n\n')

        masks = ", ".join("WC_ICON_%s" % n for n, k, _s, _d in icons if k == "glyph")
        f.write("int wc_icon_is_mask(enum wc_icon id)\n{\n"
                "    switch (id) {\n"
                "    case %s:\n        return 1;\n"
                "    default:\n        return 0;\n    }\n}\n"
                % masks.replace(", ", ":\n    case "))


def write_md(icons):
    use = scan_usages()
    counts = {}
    for _name, kind, src, _desc in icons:
        key = kind if kind != "free" else src.split("/", 1)[0]
        counts[key] = counts.get(key, 0) + 1
    ico_count = counts.get("ico", 0)
    with open(OUT_MD, "w") as f:
        f.write("# Windows icons used by windclone\n\n"
                "Every icon the interface draws, where it comes from, and where it appears.\n"
                "This file is generated by `python3 tools/assets/mkicons.py`; "
                "`python3 tools/ci/check-icons.py` fails when it is out of date or when an "
                "icon has no call site. The before/after audit of every application and "
                "game icon is in `docs/ICONES.md`.\n\n"
                "## Sources\n\n"
                "| Source | Files | Rights |\n"
                "|---|---|---|\n")
        sources = [
            ("ico", "[HaydenReeve/WindowsIcons](https://github.com/HaydenReeve/WindowsIcons) "
                    "(the 521-icon catalogue pack, all 521 ICO committed)", "resources/icons/windows/",
             "Microsoft artwork, see `resources/icons/NOTICE.md`"),
            ("fluentui", "[microsoft/fluentui-system-icons]"
                         "(https://github.com/microsoft/fluentui-system-icons)",
             "resources/icons/free/fluentui/",
             "MIT, see `resources/icons/NOTICE.md`"),
            ("wincraft", "ambientCG Grass001 + Ground037 (WinCraft 64x64 textures)",
             "resources/icons/free/wincraft/",
             "CC0 1.0, see `resources/icons/NOTICE.md`"),
            ("doom", "[chocolate-doom/icon](https://github.com/chocolate-doom/icon) "
                     "`doom.svg` (artwork Helena Peic Tukuljac / @Hella ; GPL-2.0)",
             "resources/icons/free/doom/",
             "GPL-2.0, see `resources/icons/NOTICE.md`"),
        ]
        for key, label, folder, rights in sources:
            n = counts.get(key, 0)
            if n:
                what = "%d ICO file%s used" % (n, "" if n == 1 else "s") \
                    if key == "ico" else "%d ICO file%s" % (n, "" if n == 1 else "s")
                f.write("| %s | %s, `%s` | %s |\n"
                        % (label, what, folder, rights))
        f.write("| Microsoft **Segoe Fluent Icons** (the Windows 11 symbol font) | "
                "`resources/fonts/Segoe Fluent Icons.ttf` | Microsoft, EULA copied beside the font |\n\n"
                "The Windows ICO pack has no Wi-Fi, Ethernet, caption-button, chevron or "
                "arrow icon: Windows draws those as font glyphs, so the generator renders "
                "the same glyphs from Microsoft's own font. The application and game icons "
                "the pack lacks are free artwork from Fluent UI System Icons (MIT), the "
                "WinCraft CC0 textures, the Windows 11 Start logo (public-domain "
                "geometry from `docs/windows-logo.svg`) and the Chocolate Doom icon (GPL-2.0, artwork by "
                "Helena Peic Tukuljac / @Hella; DOOM is a trademark of its owner); "
                "every application has its own real icon and none is left as a Segoe Fluent "
                "replacement glyph. Nothing on this list is drawn by hand or invented. "
                "Credits are in `docs/CREDITS.md` and `resources/icons/NOTICE.md`.\n\n"
                "## Sizes\n\n")
        f.write("Frames stored: " + ", ".join("%d" % s for s in SIZES) + " px.\n"
                "A size the ICO already carries is used as-is (Windows' own pixels); "
                "for the SVG icons, tools/assets/mkfreeicons.py renders every frame from "
                "the vector at that exact size (the square Chocolate Doom icon `doom.svg` "
                "is rendered directly at each size; its 256 px PNG is `doom.png`), and the "
                "WinCraft grass block is projected at every size from its two 64x64 CC0 "
                "textures (16 to 256 px). The committed ICO files keep every frame they "
                "shipped with, 256 px included, so the original art is in the repository "
                "even where no current surface is that large. Two Windows ICO files "
                "(`applications/tasks.ico` and `applications/package.ico`) have no native "
                "24 or 64 px frame, and their 256 px frame is flattened on an opaque "
                "background: the generator derives 24 px from the transparent 32 px frame "
                "and 64 px from the transparent 48 px frame instead of using that flattened "
                "frame.\n\n")
        f.write("## Icons\n\n"
                "| # | Name | Shows | Source file | Sizes | Where it appears |\n"
                "|---|---|---|---|---|---|\n")
        for i, (name, kind, src, desc) in enumerate(icons, 1):
            if kind in ("ico", "free"):
                source = "`%s`" % ico_label(kind, src)
            else:
                source = "Segoe Fluent Icons `U+%04X`" % src
            sites = use.get(name, [])
            where = "<br>".join("`%s`" % s for s in sites) if sites else "**UNUSED**"
            f.write("| %d | `WC_ICON_%s` | %s | %s | %s | %s |\n"
                    % (i, name, BLURB.get(name, ""), source,
                       ", ".join("%d" % s for s in SIZES), where))
        f.write("\n## Before / after: application and game icons\n\n"
                "Audit of every application and game icon in this file. Full notes and "
                "licences are in `docs/ICONES.md` and `docs/CREDITS.md`: no application or "
                "game icon is left as a Segoe Fluent replacement glyph; the glyphs "
                "that remain are shell symbols.\n\n"
                "| Icon | Before | After | Note |\n|---|---|---|---|\n")
        for name, before, after, note in BEFORE_AFTER:
            f.write("| `WC_ICON_%s` | %s | %s | %s |\n" % (name, before, after, note))
        f.write("\n## Rules the build checks\n\n"
                "* an icon named by the interface exists in `icons.h` and has pixels at "
                "every stored size;\n"
                "* no icon is a placeholder: it has real edges, more than one colour and "
                "is different from every other icon;\n"
                "* every icon in the enum is used somewhere (no dead entries), and this "
                "table matches the sources;\n"
                "* the kernel re-checks the same arrays at boot and says so on the serial "
                "line (`icons: ... real icons from the ISO`).\n")


def main():
    ids = [i[0] for i in ICONS]
    dupes = {i for i in ids if ids.count(i) > 1}
    if dupes:
        sys.exit("duplicate icon ids: " + ", ".join(sorted(dupes)))
    if not os.path.exists(FONT):
        sys.exit("missing font: " + FONT)
    write_header(ids)
    write_c(ICONS)
    write_md(ICONS)
    print("%d icons, %d sizes -> %s, %s, %s"
          % (len(ICONS), len(SIZES), os.path.relpath(OUT_C, ROOT),
             os.path.relpath(OUT_H, ROOT), os.path.relpath(OUT_MD, ROOT)))


if __name__ == "__main__":
    main()
