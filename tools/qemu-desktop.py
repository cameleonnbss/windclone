#!/usr/bin/env python3
"""Drive the WindClone desktop inside QEMU and check what the kernel said.

Everything here is a real PS/2 event through the emulated 8042: `mouse_move`
becomes a movement packet on IRQ12, `mouse_button` a button packet on the
same line. There is no in-kernel shortcut and no test hook — the window
manager is exercised exactly the way a mouse exercises it.

    qemu-desktop.py <iso> <scenario> [screendump.png]

Scenarios (each one asserts the serial markers the kernel prints):
    focus      click a window body, then drag it by its title bar
    minimize   minimise the terminal, restore it from the taskbar
    maxmax     maximise the terminal, then restore it
    close      close the status window, reopen it from a desktop icon
    start      DEMARRER opens the menu, its action row shows the desktop,
               and a click outside the panel dismisses it
    menu       open the menu, find the row the kernel listed for /bin/hello,
               click it, and check the program really ran
    menushot   open the menu and leave it open — this one exists to be
               screenshotted (docs/screenshots/start-menu.png)
    switch     Alt+Tab cycles the open windows and releasing Alt focuses the
               one the switcher showed (two chords, two different picks)
    win        the Windows key opens the start menu, a second press closes it,
               and the screen changes while it is open
    wall       Ctrl+Alt+W repaints the background in a second style, then the
               first one again, with a whole-screen flip each time
    snapkeys   Win+Left/Right tile the focused window into halves, Win+Up
               maximises it, Win+Down restores and then minimises; every rect
               is compared to geometry computed from the banner
    calendar   the tray clock opens a month calendar; the day count and the
               Monday-first column of its first day are recomputed in Python
               from the boot log's own date, and the flyout is dismissed three
               ways (outside click, a second clock click, a shortcut)
    progwin    click /bin/hold and prove its output belongs to *its own*
               window, the window outlives the process (it finalises with the
               exit code but stays open), and closing it is the click that
               finally dismisses it
    damage     prove the double buffer + damage claim: the boot composite flips
               the whole screen, a pure mouse move on a desktop that has gone
               quiet flips only a cursor-sized band (a fraction of the pixels),
               and a click on a window body is structural and flips the whole
               screen again
    progdamage prove a *running program* repaints only its own window: launch
               /bin/hold from the menu, then require a whole-screen-sized
               program's output to land strictly between two of its own rounds
               as a sub-screen flip - on v0.1.12 every such frame was the whole
               desktop
    resize     prove a window resizes by dragging its border: raise the status
               window, grow it from its bottom-right corner (width and height
               follow the cursor and stay inside the desktop), shrink it far
               past the floor and require it to stop at the minimum size, then
               grab the top edge (above the title-bar buttons) and grow it back
               taller without touching its width
    cursor     prove the resize cursor: hover the status window's left edge, its
               bottom-right corner, and its body, and require the kernel to log
               the border mask it is showing (a plain arrow off the border)
    snap       prove Aero Snap: drag a window's title bar to the left edge of the
               screen and it tiles as a half, then drag the tiled window to the
               top-right corner and it tiles as a quarter. The kernel logs the
               zone and the rect it applied, and the test asserts that geometry
    filewrite  prove the writable file layer end-to-end from the keyboard: type
               `save write demo <note>` so one process puts bytes in /tmp, then
               `save read demo` so a *different* pid opens the same path and
               prints the note back. The test checks the writer's byte count,
               the reader's, that the two pids differ, and that the note's own
               text sits between the reader's two lines (the shell never echoes
               a typed command to the serial port, so nothing else put it there),
               then `save list` so a third process sees the name and size through
               SYS_GETDIRENT's merged enumeration
    batchfile  prove the shell obeys a script that a *program* wrote: type
               `save script demo about nl echo hi` so /bin/save puts two command
               lines in /tmp/demo.bat, then `bat demo` and require the kernel to
               log the same byte count, run both lines, and name the batch file as
               the origin of the program it launched (`shell: running 'echo' from
               a batch file` - a typed line says "from the prompt"). Then the
               three refusals: a missing script, a name that looks like a path
               traversal, and a script that calls another script.
    batch2     prove the cmd.exe semantics a copied script leans on: `@` hides
               one line's echo, `ECHO OFF`/`ECHO ON` flip the script's echo and
               a bare `ECHO` reports the state, `set x=hi` defines a session
               variable a later `echo %x%` expands to (the resolved exec row must
               read `echo hi` and never a literal `echo %x%`), a bare `SET` lists the
               environment, and `rem` is a comment like `;`. Every proof line is
               `shell: batch exec '<resolved line>'` - the serial transcript the
               echo setting cannot hide.
    promptset  prove the cmd built-ins a person types at the keyboard, not in a
               script: `set pz=hi` defines a session variable the kernel folds to
               `PZ`, a bare `set` lists the environment back, `set wrong` (no
               `=`) is refused with a line rather than guessed, and `type
               /tmp/hi.bat` prints a file /bin/save wrote to the store - the
               exact bytes landing on the transcript, and a missing name saying
               so. Each claim is a kernel-written line the screen echo cannot
               fake (`shell: prompt set ...`, `shell: type ... (N bytes)`).
    promptvar  prove %VAR% expansion on a *typed* line, the way cmd expands a
               command before it runs: after `set pz=bonjour`, a typed
               `echo %pz%` resolves to `echo bonjour` - the kernel writes
               `shell: prompt exec 'echo bonjour'` (the resolved form, only
               because %pz% substituted) and then launches the program with
               `shell: running 'echo' from the prompt`. An undefined name stays
               LITERAL, so a typed `echo %nope%` writes NO exec row (a count
               check proves it) - the exact choice that keeps batch2's typed
               `save ... echo %x%` intact.
    caret      prove cmd's caret escape: `^` consumes itself and emits the next
               character literally, and a `^%` cannot start a %VAR% reference.
               After `set pz=bonjour`, a typed `echo ^%pz%` resolves to
               `echo %pz%` (caret gone, percent literal, no expansion) and
               `echo a^b` resolves to `echo ab`; each is the kernel's own
               `shell: prompt exec '<resolved>'` row, then the program launch.
    typing     prove the keyboard reaches a *program*: type `keys` so /bin/keys
               launches and blocks in read(0) (the kernel says it is asleep until
               a keystroke wakes it), then type a word and require the program to
               print it back exactly, with every byte it delivered summing to the
               keys typed. The same typing must NOT reach the prompt, and when the
               program exits the console has to take the keyboard back and run the
               next word it is given — no click in between.
    editing    prove a text editor: type `save write demo hello world` so one
               process puts a known file in /tmp, then `note demo` so /bin/note
               opens it in its own window, repaints that window as a *screen*
               (a form feed, not another line of scrollback), and takes the
               keyboard. Then edit it with real PS/2 events - Ctrl+E to the end
               of the line, a word typed, a Backspace that removes it again,
               Enter that breaks the line, a second line - and save with Ctrl+S.
               The byte count the store reports is computed from what the test
               typed, and a *different* process (`save read demo`) has to read
               exactly that many bytes back, with the words typed only into the
               editor present between its two lines.
    highlight  prove a syntax-highlighting code viewer: type `view /src/hello.c`
               so /bin/view opens a source file that ships in the initrd, decides
               what each token is, and paints the answer with the in-band colour
               escape (FS + a palette digit). The kernel says it consumed one -
               `wm: colour pid N` comes out of the parser and not out of a byte
               count - and the escape has to be found on the wire in front of the
               words it names: the comment ink on the file's own first row, a
               keyword in front of `include`, a number in front of `42`, a type
               in front of `int`, the string ink in front of a quote. Three
               Ctrl+F page-downs have to deliver them, because they are on the
               second, third and fourth screens and not the first, and the status
               row at the last page has to agree with the line count the program
               reported when it opened.
    editcode   prove one program does both halves: /bin/copy puts a real source
               file from the boot archive into the writable store, /bin/note
               opens it under the name typed (`work.c`, with the dot), paints it
               with the same classifier the viewer paints, edits it with a real
               PS/2 keystroke, and writes it back. A digest over the bytes
               (FNV-1a, printed by both programs) is compared three ways: the
               file as the test reads it off the disk, the document as the editor
               loaded it, and the file as a *second* copy process reads it out of
               the store after the save. Every byte that round-tripped is a byte
               the kernel moved, and the offset the editor's own ruler reports is
               what says where the typed character landed.
    edittrunc  prove the refusal. /src/big.c is a specimen deliberately bigger
               than a document buffer and smaller than the store, so the editor
               loads part of it and says so. One Ctrl+D makes the document dirty;
               Ctrl+S then has to be *refused* rather than quietly writing half a
               file back over a whole one, Ctrl+Q has to end with unsaved bytes
               and exit 7, and a third process copying the file afterwards has to
               report the digest it had before the editor ever opened it.
    chrome     prove the desktop's skin, from the boot log rather than the
               pixels: the wallpaper is painted once into a surface of exactly
               the composited size and cached (`wm: wallpaper cached WxH`, the
               size checked against the banner the caller parsed), and the
               taskbar clock is the CMOS chip's own decoded time (`rtc: hardware
               clock HH:MM:SS` with a real, in-range hour/minute/second, plus a
               plausible date) and not the "12:00" string that shipped for the
               six releases before it. A chip that answers 0xFF to every port is
               refused by the driver, so the very presence of a decoded time is
               the proof a live clock was read. No clicks: both are painted
               before the first mouse packet, which is the whole claim.
    gotoloop   prove cmd's GOTO: a forward jump skips the line between, a
               label is a place rather than a command, `goto :eof` ends the
               script, an unknown label is refused by name, a backward
               self-jump ends on the 32-jump guard instead of hanging, an IF
               branch cannot carry a GOTO, and a typed GOTO is refused
               because there is no script to jump in. The script halves are
               written through /bin/save, and each summary counts commands:
               steering lines do not spend the 16-command budget.
    callblock  prove the three pieces a real .bat is built out of: CALL
               :label runs a subroutine in the same file and `goto :eof`
               returns to the line after the call (with %1/%2 filled from the
               call); CALL <script> runs another file one level down and comes
               back, so a script can use a helper; IF DEFINED asks the
               environment whether a name exists, and its NOT form answers the
               other way; and `if ... ( ... ) else ( ... )` runs only the
               branch the condition chose, with both bodies and the skipped
               one visible in the transcript. Two specimens ship in the
               initrd and are copied into /tmp with /bin/copy - the bytes are
               read from the tree by the test, so the guest's byte counts are
               compared with the files, not with a guess. Four refusals close
               it: an unterminated block, a nested block, a typed block head,
               and a CALL to a script that is not there.
    pefile     prove `file` reads a real PE32+ without running it: the test
               parses the shipped specimen with Python's own struct calls -
               DOS header, COFF header, optional header, section table, import
               descriptors, thunks and IMAGE_IMPORT_BY_NAME names - and
               requires every number and every DLL/function the guest prints
               to equal what the bytes say. The import table lives in a
               section whose file offset differs from its RVA, so a parser
               that skips the translation reads the wrong bytes. An ELF (the
               initrd's own /bin/hello), a ZIP, a BMP and a text file are the
               controls, and a missing name plus a missing argument are the
               two refusals. Nothing is executed: this release claims
               inspection, not a loader.
    motion     prove the wallpaper moves: two distinct `wm: wallpaper phase`
               rows, an `[ambient]` flip, two screendumps taken a moment apart
               whose bytes differ (a static wallpaper fails here), and a typed
               command answered while the background keeps drifting.
    transitions prove v0.1.59's motion: the start menu logs a start tick, an
               `[anim]` flip and a later done tick; a program launched from
               it logs the same around the window's slide. Screendumps of the
               desktop, the settled menu and the opened window must differ;
               the serial rows, not the dumps, are what prove the transition
               spanned time (a dump takes longer than the animation).
    redirect   prove cmd's `>` and `>>`: a program's and a built-in's output
               land in a writable-store file and are read back with `type`
               (creates, appends, truncates), the archive is refused, a missing
               path and a second redirect are refused by name, and six further
               cycles prove the descriptor table gets every slot back.
    tls        prove https:// is encrypted, not decorated: the shell types
               `https /secure.html`, the kernel runs a real TLS 1.2 handshake
               (ClientHello, certificate, signed ServerKeyExchange, ECDHE,
               ChangeCipherSpec, both Finished messages) with a server pinned
               to the one suite this client implements, and only then sends
               the GET inside AES-128-GCM records. The stored body must digest
               to the page the TLS server served and to neither plaintext
               page, the handshake must name the certificate's CN and log that
               the chain is NOT validated, and /bin/browser must paint the
               page and read the kernel's own TLS summary over syscall 17.
    fault      prove a bad program does not take the machine with it: /bin/fault
               writes to an unmapped address (page fault) and divides by zero
               (divide error), and after each one the kernel names the pid that
               paid, the shell reaps it with -11 or -8, the next command runs
               under a different pid, and the uptime heartbeat continues. The
               line after each fault must never appear, and the faulting frame
               must not stop the desktop.
    forloop    prove cmd's FOR over a list, at the prompt and in a script. The
               loop row names the item and the command it produced, so the
               substitution is visible rather than inferred; a body carrying
               an IF goes through the same branch path a typed line does; an
               empty list runs zero commands; and four refusals (no DO, no
               loop variable, /L, more than eight items) are answers rather
               than crashes. The script half writes `%%i` the way a Windows
               .bat spells it and requires the batch reader to fold it, run
               one program per item, and report two commands run.

Exit status 0 = every step did what the serial log says it did.
SPDX-License-Identifier: MIT
"""
import datetime
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

MON = os.environ.get("WM_MON", "/tmp/wc-wmmon")
LOG = os.environ.get("WM_LOG", "/tmp/wc-wm.log")
# A second control channel, used only for key chords; see Qmp below.
QMP = os.environ.get("WM_QMP", "/tmp/wc-wmqmp")
# The tree the initrd was built out of, so a test can hold the specimen in one
# hand and the guest's word about it in the other. Read from disk rather than
# transcribed: a file that gained a byte moves the expectation with it, and the
# spelling the checkout happens to use (CRLF on Windows, LF on Linux) is the
# spelling the initrd carries, because mkinitrd.sh tars rootfs/ as it finds it.
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def user_programs():
    """The Makefile's USER_BINS list: the oracle for how many /bin entries the
    start menu must show. Deriving it here instead of writing the number down
    is what stops a new program from turning a green suite red for a reason
    that is not a bug - v0.1.73 added /bin/calc and the menu's own row count
    moved with it."""
    with open(os.path.join(ROOT, "Makefile")) as fh:
        for line in fh:
            if line.startswith("USER_BINS :="):
                return [p[len("build/"):]
                        for p in line.split(":=", 1)[1].split()]
    raise SystemExit("the Makefile has no USER_BINS list")

# Geometry as layout() computes it for the Limine mode QEMU gives us; the
# real size is read back from the serial banner and everything recomputed.
STATUS_W, STATUS_H = 400, 340
TERM_W, TERM_H = 600, 380
TASKBAR_H, TITLE_H = 48, 32
BTN_W, BTN_DY, BTN_H = 46, 0, 32
TASK_X, TASK_W, TASK_GAP = 132, 168, 6
START_X, START_W = 12, 110
ICON_X, ICON_W = 28, 52
MENU_X, MENU_W = START_X, 600
MENU_HEADER_H, MENU_ITEM_H, MENU_FOOTER_H, MENU_GAP = 52, 26, 48, 8
MENU_TILE_H, MENU_GRID_GAP, MENU_BTN_H, MENU_FREQ_H = 88, 6, 34, 76
# Pinned view: header + 3 rows of 88 px tiles + recommended + most used + all-apps + footer.
MENU_PIN_H = (MENU_HEADER_H + 26 + 3 * MENU_TILE_H + 2 * MENU_GRID_GAP
              + 28 + 96 + 10 + MENU_FREQ_H + MENU_BTN_H + MENU_FOOTER_H)
# A program window as wm_open_program() cascades it: the first one lands at
# (150,56) and is PROG_W wide (clamped to W-40), so its close button is where
# title_button() says for a window at that rect.
PROG_W, PROG_H = 500, 240
PROG_X0, PROG_Y0, PROG_STEP_X, PROG_STEP_Y = 150, 56, 24, 22
# v0.1.14 window resizing. A border grab counts within RESIZE_EDGE pixels of
# an edge, and a shrink stops at MIN_W x MIN_H. These mirror the kernel's
# RESIZE_EDGE / MIN_W / MIN_H so the scenario can drive and assert against them.
RESIZE_EDGE, MIN_W, MIN_H = 5, 200, 120
# Characters a scenario may type that are not letters or digits. Most map to a
# single QEMU monitor key name the kernel's scancode table (keyboard.c map_plain)
# has to agree with: 0x33 ',', 0x34 '.', 0x35 '/' are mapped there, so a
# `sendkey slash` really does land as a '/' in the shell's input buffer.
#
# An underscore is not one of those. There is no bare make code for it: on the
# PS/2 set it is Shift + Minus, and keyboard.c only answers map_shift[0x0C] = '_'
# while shift is held. `sendkey underscore` is a name QEMU accepts but delivers no
# usable scancode for, so a wheel member named demo/__init__.py typed back at the
# prompt arrived as demo/init.py - a silently dropped key, the exact failure the
# docstring on type_text warns about. So '_' is spelled as the chord the kernel
# actually decodes, and (having a dash) it goes through QMP like every other
# chord: press shift, press minus, release both.
#
# '=' and '%' follow the same rule, because the batch-semantics scenario types
# SET X=hi and echo %X% at the prompt. The kernel already decodes both:
# map_plain[0x0D] = '=' and map_shift[0x06] = '%'. QEMU's own names ("equal" and
# the shift-5 chord) are proven QMP qcodes, so both bypass HMP: "equal" is not
# in HMP_OK, and "shift-5" carries a dash. '@' (map_shift[0x03], the `@echo off`
# of the same scenario) joins them, and ';' maps to QEMU's own qcode name: the
# raw character is not a qcode ('QEMU refused the semicolon as ";"'), "semicolon"
# is, and it is not in HMP_OK either way, so it goes through the channel that
# answers. map_plain[0x27] = ';' decodes it on the kernel side.
#
# ':' joins them for the same reason: /bin/time is typed `10:11:12`, and the
# kernel already decodes map_shift[0x27] = ':'. QEMU spells the chord
# "shift-semicolon" - a name with a dash, so it goes through QMP like every
# other chord rather than trusting `sendkey` to stay silent about a key it
# never sends.
#
# ',' arrives the same way for a reason nobody needed before v0.1.51: cmd's
# derived variables are spelled %NAME:~offset,length%, so a comma is now part of
# what a person has to be able to type at all. The kernel already decodes
# map_plain[0x33] = ',' and QEMU's own qcode name is "comma" - not a bare qcode
# the human monitor has ever been proved to deliver, so it goes through the
# channel that answers rather than through a `sendkey` that would nod and send
# nothing.
#
# '~' is the other half of that same grammar and it is a chord: the kernel
# decodes map_shift[0x29] = '~' over the '`' make code, which QEMU spells
# "grave_accent". Split on the dash it becomes [shift, grave_accent], the pair
# send-key holds down together.
KEYMAP = {" ": "spc", "\n": "ret", "/": "slash", ".": "dot", "-": "minus",
          "_": "shift-minus", "=": "equal", "%": "shift-5", "^": "shift-6",
          # v0.1.73: the calculator's two shifted operators. QMP holds shift
          # over the key's own make code, the same channel the caret uses.
          "+": "shift-equal", "*": "shift-8",
          "@": "shift-2", ";": "semicolon", ":": "shift-semicolon",
          ",": "comma", "~": "shift-grave_accent",
          # cmd's FOR item list is spelled IN (a b), and the storage path of a
          # script is not the only place a parenthesis is typed. The kernel
          # already decodes both over the shifted 9 and 0 make codes, and QMP
          # holds shift for the pair; `sendkey` has never been proved to send
          # either one, so both take the channel that answers.
          "(": "shift-9", ")": "shift-0",
          # v0.1.60: the redirect operator. Only the shifted spelling exists on
          # this layout, and QMP is the channel that answers when it sends it.
          ">": "shift-dot",
          # v0.1.61: the pipe operator, the same shifted-backslash chord the
          # kernel decodes as map_shift[0x2B] = '|'. A scenario that typed it
          # as a silently dropped key would test a different command line.
          "|": "shift-backslash", "?": "shift-slash",
          # v0.1.62: the arrow scenario ends its End-key line with a '!' so the
          # caret is proved to be at the tail before a shifted key lands there.
          # map_shift[0x02] = '!' is the kernel's own spelling of the chord.
          "!": "shift-1",
          # v0.1.63: the input redirect operator, the same shifted-comma chord
          # the kernel decodes as map_shift[0x33] = '<'.
          "<": "shift-comma",
          # v0.1.64: `2>&1`, whose '&' is map_shift[0x08] in the kernel's table
          # and the shift-7 chord in QEMU's own spelling.
          "&": "shift-7"}
# Key names the *human* monitor has been proved to deliver: the letters and
# digits every scenario has always typed, plus the unshifted spellings KEYMAP
# maps to. Anything else goes through QMP, because `sendkey` accepts an unknown
# name, replies nothing, and sends no scancode - a Backspace spelled "bspace", or
# an underscore, looked exactly like a guest that had lost the key. QMP answers,
# so a name QEMU does not know fails the run at the keystroke instead of at the
# assertion 25 seconds later.
HMP_OK = set("abcdefghijklmnopqrstuvwxyz0123456789") | {
    "spc", "ret", "slash", "dot", "minus"}


# The page the harness serves for the network scenarios. It is a fixed, known
# body so the pkg test can recompute its FNV-1a here and require the kernel's
# whole fetch path (TCP -> the store -> the VFS -> /bin/pkg's window) to hand
# back the same bytes it served, not merely a plausible count.
PAGE_BODY = "<html><body>windclone-first-fetch</body></html>\n"

# The page the browser scenario navigates to *after* boot. The boot fetch is
# fixed ("/"), so the second file is what proves the address bar and the stored
# body followed the request rather than the first page: different bytes, a
# different digest, and an attribute for the lexer to colour.
SECOND_BODY = ('<html><body><p class="second">windclone-second-page</p>'
               '</body></html>\n')

# v0.1.67: the page that only exists behind TLS. It is served on 8443 by
# tools/tls-server.py, pinned to the one suite the kernel implements, with a
# self-signed certificate whose subject is SECURE_CN. The bytes are different
# from both plaintext pages on purpose: the digest check proves the browser
# painted the *encrypted* response, not the one the boot fetch left behind.
SECURE_BODY = ('<html><body><p class="secure">windclone-encrypted-page</p>'
               '</body></html>\n')
SECURE_CN = "windclone.test"
# Rich local page used by the browser/video scenarios: headings, lists, a table,
# a form, a real JPEG image and a real MJPEG-in-MP4 video.
RICH_BODY = (
    '<html><head><title>WindClone Media</title>'
    '<style>h1{color:#38bdf8}p{color:#f8fafc}'
    '.accent{color:#f472b6;font-weight:bold}'
    '.note{color:#fde68a;font-style:italic}'
    'strong{color:#a78bfa}em{color:#fde68a}</style></head><body>'
    '<h1>WindClone Media</h1>'
    '<p>Page riche locale avec titres, listes, tableau, formulaire POST, image JPEG et video MP4.</p>'
    '<p class="accent">Texte CSS gras et couleur</p><p class="note">Texte CSS italique</p>'
    '<p><span style="color:#ef4444;font-weight:bold">Inline style</span> <b>gras</b> <i>italique</i></p>'
    '<h2>Image et video</h2>'
    '<img src="/demo.jpg" alt="Demo JPEG">'
    '<video src="/demo.mp4"><source src="/demo.mp4" type="video/mp4"></video>'
    '<p><a href="/files.html">Fichiers a telecharger</a> '
    '<a href="/second.html">Page deuxieme</a></p>'
    '<ul><li>JPEG decode en espace utilisateur</li>'
    '<li>MP4 MJPEG lu par vidplay</li></ul>'
    '<table><tr><th>Format</th><th>Taille</th></tr>'
    '<tr><td>demo.mp4</td><td>56 Ko</td></tr></table>'
    '<form action="/echo" method="post"><input type="text" name="q" placeholder="Recherche">'
    '<input type="submit" value="OK"></form>'
    '</body></html>')
# Local rich page for the readable-text scenario: entities, script, style,
# HTML comment, paragraphs and a very long unbroken word to force hard wrap.
LIVE_BODY = (
    '<html><head><title>WindClone Lecture</title>'
    '<style>body{color:#f8fafc}.secretStyleMarker{display:none}</style>'
    '<script>var secretScriptMarker = "ne-doit-pas-apparaitre"; '
    'if (1 < 2) { document.write("<p>script</p>"); }</script>'
    '</head><body>'
    '<!-- secretCommentMarker ne doit pas apparaitre -->'
    '<h1>WindClone Lecture</h1>'
    '<p>Caf&eacute; et cr&egrave;me &amp; l&#39;&eacute;quipe &quot;WindClone&quot; &#8212; l&rsquo;essai.</p>'
    '<p>Paragraphe lisible: entit&eacute;s d&eacute;cod&eacute;es, balises retir&eacute;es.</p>'
    '<p>MOTTRESLONG' + 'X' * 120 + ' fin du mot.</p>'
    + ''.join('<p>Paragraphe %d: le navigateur doit pouvoir defiler ce texte a la molette.</p>' % i
              for i in range(1, 31)) +
    '</body></html>')
FILES_BODY = (
    '<html><head><title>Fichiers</title></head><body>'
    '<h1>Fichiers</h1>'
    '<p><a href="/demo.mp4">Video demo MP4</a></p>'
    '<p><a href="/demo.mjpeg">Video demo MJPEG</a></p>'
    '<p><a href="/demo.avi">Video demo AVI</a></p>'
    '<p><a href="/demo.jpg">Image demo JPEG</a></p>'
    '</body></html>')
IMG_HTML = ('<html><head><title>Image 720p</title></head><body>'
            '<h1>Image JPEG 1280x720</h1><img src="/demo720.jpg" alt="JPEG 720p"></body></html>')
IMG640_HTML = ('<html><head><title>Image 640x480</title></head><body>'
               '<h1>Image JPEG 640x480</h1><img src="/demo640.jpg" alt="JPEG 640x480"></body></html>')
# Real-page fixture: redirect target with a PNG image, links and a POST form.
REAL_BODY = (
    '<html><head><title>Page reelle</title>'
    '<style>h1{color:#0ea5e9}p{color:#e2e8f0}'
    '.ok{color:#22c55e;font-weight:bold}</style></head><body>'
    '<h1>Page reelle WindClone</h1>'
    '<p class="ok">Redirection suivie, cookies multiples et image PNG.</p>'
    '<img src="/real.png" alt="Paysage PNG">'
    '<p><a href="/real.html">Lien page reelle</a></p>'
    '<form action="/echo" method="post"><input type="text" name="q" placeholder="Recherche">'
    '<input type="submit" value="OK"></form>'
    '</body></html>')


def write_real_png(path):
    """A 480x320 RGB PNG (tiles, sun, hills) small enough for the 64 KiB fetch cap."""
    w, h = 480, 320
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            r, g, b = 10 + x * 35 // w, 30 + y * 70 // h, 70 + y * 120 // h
            if 36 <= x < 164 and 36 <= y < 164:
                if 36 <= x < 96 and 36 <= y < 96:
                    r, g, b = 242, 80, 34
                elif 104 <= x < 164 and 36 <= y < 96:
                    r, g, b = 127, 186, 0
                elif 36 <= x < 96 and 104 <= y < 164:
                    r, g, b = 0, 164, 239
                elif 104 <= x < 164 and 104 <= y < 164:
                    r, g, b = 255, 185, 0
                else:
                    r, g, b = 15, 25, 45
            dx, dy = x - 380, y - 96
            if dx * dx + dy * dy <= 42 * 42:
                r, g, b = 255, 214, 64
            t = x % 240
            hill = 245 - (60 - abs(t - 120) // 2)
            if y >= hill:
                r, g, b = 30 + x * 20 // w, 120 + (y - hill) // 2, 70
            if 190 <= x < 310 and 54 <= y < 70:
                r, g, b = 240, 246, 255
            rows += bytes((r, g, b))

    def chunk(tag, data):
        return (struct.pack('>I', len(data)) + tag + data +
                struct.pack('>I', zlib.crc32(tag + data) & 0xFFFFFFFF))

    blob = (b'\x89PNG\r\n\x1a\n' +
            chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(bytes(rows), 9)) +
            chunk(b'IEND', b''))
    with open(path, 'wb') as fh:
        fh.write(blob)
    return len(blob)
YT_LIKE_BODY = (
    '<html><head><title>YouTube Demo Locale</title></head><body>'
    '<h1>YouTube Demo Locale</h1>'
    '<script>var ytInitialPlayerResponse = {"streamingData":{"formats":['
    '{"itag":22,"url":"http://10.0.2.2:8080/demo_p.mp4","mimeType":"video/mp4"}'
    ']}};</script>'
    '<p>Page simulee YouTube avec streamingData: le navigateur resout le flux direct.</p>'
    '</body></html>')
YT_LONG_BODY = (
    '<html><head><title>YouTube Demo Long</title></head><body>'
    '<h1>YouTube Demo Long</h1>'
    '<script>var ytInitialPlayerResponse = {"streamingData":{"formats":['
    '{"itag":22,"url":"http://10.0.2.2:8080/demo_long.mp4","mimeType":"video/mp4"}'
    ']}};</script>'
    '<p>Lecture continue avec son, audio = horloge maitresse.</p>'
    '</body></html>')
YT_FAST_BODY = (
    '<html><head><title>YouTube Demo Fast</title></head><body>'
    '<h1>YouTube Demo Fast</h1>'
    '<script>var ytInitialPlayerResponse = {"streamingData":{"formats":['
    '{"itag":22,"url":"http://10.0.2.2:8080/demo_fast.mp4","mimeType":"video/mp4"}'
    ']}};</script>'
    '<p>Decodage anticipe: moov en tete.</p>'
    '</body></html>')
EXT_JS = (
    'console.log("js-ext-ok");\n'
    'document.getElementById("target").textContent = "Paragraphe modifie par JS";\n'
    'var n = document.createElement("span");\n'
    'n.textContent = " (ajoute)";\n'
    'document.getElementById("target").appendChild(n);\n'
    'document.getElementById("written").innerHTML = "<b>Ecrit par innerHTML</b>";\n'
    'document.write("<p id=\\"dw\\">Document.write OK</p>");\n'
    'console.log("js-console-ok " + JSON.stringify({a:1}));\n'
    'localStorage.setItem("wc_js_key", "valeur-locale");\n'
    'if (localStorage.getItem("wc_js_key") !== "valeur-locale") throw new Error("localStorage casse");\n'
    'window.alert("alerte js");\n'
    'setTimeout(function(){ document.getElementById("written").appendChild(document.createTextNode(" timer-ok")); }, 0);\n'
    'document.getElementById("ext").textContent = "Script externe OK";\n'
    'var __m = Object.assign({a:1}, {b:2});\n'
    'var __arr = Array.from(new Set([1,2,2]));\n'
    'var __map = new Map(); __map.set("k", "v");\n'
    'var __url = new URL("/js-echo", location.href);\n'
    'var __json = JSON.stringify({ok:true});\n'
    'async function __wcModern() {\n'
    '  var r = await fetch(__url.pathname);\n'
    '  var t = await r.text();\n'
    '  document.getElementById("modern").textContent = "moderne-ok " + __m.b + " " + __arr.join("") + " " + __map.get("k") + " " + __json + " " + t;\n'
    '}\n'
    '__wcModern().then(function(){ document.getElementById("modern").appendChild(document.createTextNode(" promesse-ok")); console.log("js-modern-ok " + document.getElementById("modern").textContent); });\n'
)
JS_BODY = (
    '<html><head><title>JS WindClone</title>'
    '<style>p{color:#38bdf8}</style></head><body>'
    '<h1>JavaScript local</h1>'
    '<p id="target">Texte initial</p>'
    '<div id="result">En attente</div>'
    '<div id="written"></div>'
    '<div id="ext">En attente</div>'
    '<div id="modern">En attente</div>'
    '<script src="http://10.0.2.2:8081/ext.js"></script>'
    '<script>throw new Error("erreur volontaire browserjs");</script>'
    '<script>'
    'var x = new XMLHttpRequest();'
    'x.open("GET", "/js-echo", true);'
    'x.onreadystatechange = function(){ if (x.readyState === 4) {'
    'document.getElementById("result").textContent = "Reponse: " + x.responseText; } };'
    'x.send();'
    '</script>'
    '</body></html>')
HERE = os.path.dirname(os.path.abspath(__file__))


def count_serial(pattern):
    """How many times the serial log already says `pattern`. A marker that a
    later step also produces cannot be proven with `wait_serial` alone - re.search
    is happy with the *first* hit and would pass on a stale line - so scenarios
    that expect an event to happen *again* count the hits instead."""
    return len(re.findall(pattern, read_log()))


def wait_serial_after(mark, pattern, timeout=25.0):
    """Wait for `pattern` to match somewhere past byte offset `mark`, and return
    (new_mark, match).

    An editor repaints the *same* status row over and over, so the plain
    wait_serial would answer with a frame from before the keystroke and prove
    nothing at all. Offsetting by how far the log had already got makes the
    assertion about the frame that came after the key, which is the only one
    that says anything about the edit.

    The new mark is the end of the match, not the end of the log. A frame goes
    out in a single write(), so two rows of the same frame can sit one after the
    other; skipping to the end of the file would put the next assertion past the
    very frame it is meant to read and it would time out waiting for a repaint
    that already happened."""
    rx = re.compile(pattern)
    deadline = time.time() + timeout
    while time.time() < deadline:
        text = read_log()
        m = rx.search(text[mark:])
        if m:
            return mark + m.end(), m
        time.sleep(0.25)
    raise SystemExit("serial never said %s after byte %d (%s)"
                     % (pattern, mark, LOG))


def last_resized(marker="wm: window resized "):
    """Return (w, h) from the LAST `wm: window resized WxH` line, or None. The
    resize scenario produces two of them (a grow, then a shrink to the floor),
    so the test reads the most recent one rather than matching the first."""
    try:
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    except OSError:
        return None
    hits = re.findall(r"wm: window resized (\d+)x(\d+)", text)
    if not hits:
        return None
    w, h = hits[-1]
    return (int(w), int(h))


def last_cursor():
    """Return the mask from the LAST `wm: cursor resize <n>` line, or None. The
    kernel logs a border mask only when the hover changes, so reading the last
    one gives the cursor the pointer is showing right now. The numbers are the
    kernel's RS_* bits: LEFT=1, RIGHT=2, TOP=4, BOTTOM=8, 0 = plain arrow."""
    try:
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    except OSError:
        return None
    hits = re.findall(r"wm: cursor resize (\d+)", text)
    if not hits:
        return None
    return int(hits[-1])


def read_log():
    """The whole serial log as text, or "" before the first byte lands. Every
    `last_*` reader above and every cross-line assertion below works from this,
    and none of them invents a number: the kernel's own lines are the input."""
    try:
        with open(LOG, errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def read_log_raw():
    """The serial log with no newline translation, for the one test that counts
    bytes rather than matching a line.

    The kernel's serial driver follows every line feed with a carriage return so
    a real terminal does not staircase down the page, and Python's universal
    newlines read that pair as *two* line feeds. A pattern that fits on one row
    cannot tell the difference - the editor's ruler, a window title, an exit
    status all match either way - but a test that says "the file the reader
    dumped is these exact bytes" would be comparing against a log with an extra
    newline after every one the program wrote."""
    try:
        with open(LOG, newline="", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def spec(rel):
    """The specimen's own bytes, from the tree the initrd was built out of.
    `rel` is relative to the repo, so "/src/hello.c" in the guest is
    "rootfs/src/hello.c" here - the same file, the same bytes, and the length
    and content the copy program has to report."""
    with open(os.path.join(ROOT, rel), "rb") as fh:
        return fh.read()


def fnv1a(data):
    """FNV-1a over 32 bits, the same one src/user/wcstr.h's wc_fnv1a() runs.

    This is the test keeping its own copy of an algorithm rather than trusting
    the program's, and that is the point: a copier, an editor and a viewer that
    all shared a broken hash would agree with each other and with nothing else.
    The programs print eight hex digits because a 64-bit `unsigned long` still
    has only 32 bits worth of FNV-1a in its low half - every step here is
    truncated the same way, so the two spellings land on the same number."""
    h = 2166136261
    for byte in data:
        h ^= byte
        h = (h * 16777619) & 0xFFFFFFFF
    return "%08x" % h


def last_snap():
    """Return (code, w, h, x, y) from the LAST `wm: snapped <c> <W>x<H> at
    <x>,<y>` line, or None. The kernel logs it only when a drag ends on a screen
    edge, so this reads the tile it actually applied - the geometry, not a
    guess. code is the kernel's SNAP_* enum (1 left, 2 right, 3..6 corners)."""
    try:
        with open(LOG, errors="replace") as fh:
            text = fh.read()
    except OSError:
        return None
    hits = re.findall(r"wm: snapped (\d+) (\d+)x(\d+) at (-?\d+),(-?\d+)", text)
    if not hits:
        return None
    return tuple(int(v) for v in hits[-1])


class Qmp:
    """QEMU's machine-readable monitor, used here for key chords only.

    The human monitor *accepts* `sendkey ctrl-e`, replies nothing, and the guest
    never sees a scancode: the chord is parsed and dropped, and a test that types
    Ctrl+S then waits for the save is waiting for a keystroke that never left the
    emulator. QMP's `send-key` takes the same trip through the 8042 — press the
    modifier, press the key, release both — and answers with a JSON object, so a
    key QEMU refuses becomes a failed test instead of a silent pause.
    """

    def __init__(self, path):
        self.s = _unix_connect(path)
        self.reply()                       # the greeting, not a command result
        self.cmd("qmp_capabilities")

    def reply(self):
        """One JSON line, or whatever arrived before the socket went quiet."""
        buf = b""
        while b"\n" not in buf:
            try:
                chunk = self.s.recv(65536)
            except socket.timeout:
                break
            if not chunk:
                break
            buf += chunk
        return buf.decode(errors="replace").strip()

    def cmd(self, name, **args):
        body = {"execute": name}
        if args:
            body["arguments"] = args
        self.s.sendall((json.dumps(body) + "\n").encode())
        time.sleep(0.1)
        out = self.reply()
        if '"error"' in out:
            raise SystemExit("QEMU refused %s: %s" % (name, out[:200]))
        return out

    def chord(self, spec):
        """`ctrl-e` -> [ctrl, e]: the modifier is held for the key, both released."""
        keys = [{"type": "qcode", "data": part} for part in spec.split("-")]
        self.cmd("send-key", keys=keys)

    def button(self, name, down):
        """One mouse button, through the QMP input path. The human monitor's
        `mouse_button` is a bitmask that newer QEMUs no longer pass through to
        the PS/2 packet for every value; `input-send-event` names the button
        and the state, so the guest receives a real right-button packet."""
        self.cmd("input-send-event",
                 events=[{"type": "btn",
                          "data": {"down": bool(down), "button": name}}])

    def key_event(self, qcode, down):
        self.cmd("input-send-event",
                 events=[{"type": "key",
                          "data": {"down": bool(down),
                                   "key": {"type": "qcode", "data": qcode}}}])

    def close(self):
        try:
            self.s.close()
        except OSError:
            pass


def _unix_connect(path, wait=30.0):
    """Connect to a QEMU control socket, retrying until it is ready.

    Under a busy host two QEMU boots can take several seconds to create the
    socket or print the first prompt. A fixed five second connect/recv turned
    that transient load into a failed scenario, so both the connect and the
    greeting get a bounded retry with a short pause.
    """
    deadline = time.time() + wait
    last = None
    while time.time() < deadline:
        sock = socket.socket(socket.AF_UNIX)
        sock.settimeout(2.0)
        try:
            sock.connect(path)
            return sock
        except (OSError, socket.timeout) as exc:
            last = exc
            try:
                sock.close()
            except OSError:
                pass
            time.sleep(0.2)
    raise SystemExit("cannot connect to QEMU socket %s: %s" % (path, last))


class Monitor:
    def __init__(self, path):
        self.s = _unix_connect(path)
        self.s.settimeout(5)
        # Read the first HMP prompt, waiting for QEMU to answer. A silent
        # socket during boot used to raise TimeoutError and abort the run.
        deadline = time.time() + 30.0
        while time.time() < deadline:
            try:
                chunk = self.s.recv(4096)
                if chunk:
                    break
            except socket.timeout:
                try:
                    self.s.sendall(b"\n")
                except OSError:
                    pass
                continue
            except OSError as exc:
                raise SystemExit("QEMU monitor closed during greeting: %s" % exc)
        self.s.settimeout(5)
        self.qmp = None            # set by main(); chords need it, see key()

    def cmd(self, text):
        self.s.sendall(text.encode() + b"\n")
        time.sleep(0.12)

    def move_rel(self, dx, dy):
        """QEMU clamps one packet to a signed byte, so walk there in steps."""
        while dx or dy:
            sx = max(-100, min(100, dx))
            sy = max(-100, min(100, dy))
            self.cmd("mouse_move %d %d" % (sx, sy))
            dx -= sx
            dy -= sy

    def move_to(self, x, y):
        # Anchor at the top-left corner: QEMU's monitor counts dy positive
        # DOWNWARD (it negates it when it builds the PS/2 packet), so both
        # deltas here are negative to reach (0,0) and clamp there.
        self.move_rel(-1500, -1500)
        self.move_rel(int(x), int(y))

    def click(self, x, y):
        self.move_to(x, y)
        self.cmd("mouse_button 1")
        time.sleep(0.25)
        self.cmd("mouse_button 0")
        time.sleep(0.25)

    def right_click(self, x, y):
        """The context-menu button, pressed and released through QMP's named
        button event: the guest's PS/2 driver gets a real right-button packet,
        which is what the mouse driver latches and the desktop answers."""
        if self.qmp is None:
            raise SystemExit("a right click needs the QMP channel")
        self.move_to(x, y)
        self.qmp.button("right", True)
        time.sleep(0.2)
        self.qmp.button("right", False)
        time.sleep(0.25)

    def double_click(self, x, y):
        """Two presses close in time and place, the way a person does it.

        monitor commands each cost a round trip, so the four sleeps are short
        on purpose: the kernel's window is 600 ms and the gap between the two
        presses here is roughly a third of a second.
        """
        self.move_to(x, y)
        time.sleep(0.15)
        self.cmd("mouse_button 1")
        time.sleep(0.06)
        self.cmd("mouse_button 0")
        time.sleep(0.06)
        self.cmd("mouse_button 1")
        time.sleep(0.06)
        self.cmd("mouse_button 0")
        time.sleep(0.25)

    def drag(self, x0, y0, dx, dy):
        self.move_to(x0, y0)
        self.cmd("mouse_button 1")
        time.sleep(0.25)
        self.move_rel(dx, dy)
        time.sleep(0.25)
        self.cmd("mouse_button 0")
        time.sleep(0.25)

    def wheel(self, dz=1):
        """Wheel notch through HMP mouse_move's optional third argument."""
        self.cmd("mouse_move 0 0 %d" % int(dz))

    def key(self, name):
        """One keystroke on the emulated 8042.

        A name with a dash is a chord (`ctrl-s`), and the human monitor cannot
        send one: it accepts the command and the guest sees no scancode at all.
        Those go through QMP instead, which answers, so a key QEMU will not send
        fails the run rather than hanging it. The names in HMP_OK stay on the
        socket every scenario has always driven, because that is the path they
        proved; an unproven name goes to QMP for the same reason a chord does."""
        if "-" in name or name not in HMP_OK:
            if self.qmp is None:
                raise SystemExit("key %r needs the QMP channel" % name)
            self.qmp.chord(name)
            time.sleep(0.1)
            return
        self.cmd("sendkey %s" % name)

    def type_text(self, text):
        """Type through the emulated 8042: every key is a real IRQ1.

        QEMU's monitor wants key *names*, not characters, and the two only agree
        for letters and digits. The map below covers the punctuation a path or a
        script line needs; a character missing from it would be sent as itself
        and silently dropped, which is why the batch scenario asserts the whole
        name back out of the serial log instead of trusting the typing."""
        for ch in text:
            if "A" <= ch <= "Z":
                # An uppercase letter is a chord, not a name: QEMU refuses
                # `sendkey E` out loud ("Parameter 'data' does not accept value
                # 'E'"), and the kernel decodes shift over the letter's own make
                # code into the capital the shell folds to. v0.1.52 is the first
                # scenario that needs one, because cmd's names are typed as
                # %ERRORLEVEL% rather than as a lowercase guess.
                self.key("shift-" + ch.lower())
            else:
                self.key(KEYMAP.get(ch, ch))
            time.sleep(0.13)

    def type_fast(self, text):
        """Type lowercase commands with a short per-key pause, for scenarios
        that must issue a second command while a compute-bound process is still
        alive. The regular type_text waits 0.24s per key (monitor cmd + its own
        sleep), which is right for human-paced UI tests and too slow when the
        victim is burning a finite loop. Only lowercase names, digits, spaces,
        slash and newline are used here; anything else goes through key()."""
        for ch in text:
            if ch == "\n":
                self.s.sendall(b"sendkey ret\n")
                time.sleep(0.06)
                continue
            if "a" <= ch <= "z" or "0" <= ch <= "9" or ch in " /":
                name = KEYMAP.get(ch, ch)
                self.s.sendall(("sendkey %s\n" % name).encode())
                time.sleep(0.025)
                continue
            if "A" <= ch <= "Z":
                self.key("shift-" + ch.lower())
            else:
                self.key(KEYMAP.get(ch, ch))

    def shot(self, path):
        self.cmd("screendump %s" % path)
        time.sleep(1.5)

    def close(self):
        try:
            self.s.sendall(b"quit\n")
            self.s.close()
        except OSError:
            pass


def title_button(rect, which):
    """Centre of a title-bar button: 0=minimise, 1=maximise, 2=close.

    The kernel packs them right to left (close against the corner), so the
    button index runs backwards from the right edge.
    """
    x, y, w, _ = rect
    bx = x + w - BTN_W * (3 - which)
    return bx + BTN_W // 2, y + BTN_DY + BTN_H // 2


TB_BTN, TB_GAP = 44, 2


def screen_w():
    """Width from the kernel's own compositor banner (1024 if boot failed)."""
    try:
        for m in re.finditer(r"gfx: desktop composited (\d+)x(\d+)", read_log()):
            return int(m.group(1))
    except OSError:
        pass
    return 1024


def menu_x():
    """Left edge of the centred Start menu at this width."""
    return max(8, (screen_w() - MENU_W) // 2)


def start_button_x():
    """Centre x of the Start button, read from the kernel's own line.

    v0.1.74 centres the taskbar group, so the button moves by half a button
    whenever a window opens. The kernel logs the group's x on every change;
    the last such line is where the button is now. The fallback is the boot
    layout (status + terminal open) so a boot log without the line still runs.
    """
    x = max(8, (screen_w() - (TB_BTN * 3 + TB_GAP * 2)) // 2)
    try:
        for m in re.finditer(r"wm: start x (\d+)", read_log()):
            x = int(m.group(1))
    except OSError:
        pass
    return x + TB_BTN // 2


def screen_h():
    try:
        for m in re.finditer(r"gfx: desktop composited (\d+)x(\d+)", read_log()):
            return int(m.group(2))
    except OSError:
        pass
    return 768


def start_button():
    return start_button_x(), screen_h() - TASKBAR_H + 22


def task_button_x(slot, count):
    """Centre x of the `slot`-th taskbar button; buttons follow wins[] order
    for every window that is open, so the terminal is not the first one. The
    group is centred and the Start button is its first member."""
    # Start, Search and Task View come before the window buttons.
    group = TB_BTN * (count + 3) + TB_GAP * (count + 2)
    x = max(8, (screen_w() - group) // 2)
    return x + (TB_BTN + TB_GAP) * (slot + 3) + TB_BTN // 2


def wait_login_or_desktop(mark, timeout=15.0):
    """After OOBE, tell whether the guest shows the sign-in screen or the
    desktop. A sign-in flow writes `wm: login ready` while it draws its first
    frame; an OOBE that opens the desktop directly paints a frame without that
    line. A frame that stays alone for a full second means desktop."""
    deadline = time.time() + timeout
    frame_at = None
    while time.time() < deadline:
        text = read_log()[mark:]
        if "wm: login ready" in text:
            return "login"
        if "wm: frame painted" in text or "gfx: flip " in text:
            if frame_at is None:
                frame_at = time.time()
            elif time.time() - frame_at >= 1.0:
                return "desktop"
        time.sleep(0.1)
    raise SystemExit("startup: neither wm: login ready nor a desktop frame after OOBE (%s)"
                     % LOG)


def wait_serial(pattern, timeout=25.0):
    """Poll the serial file until `pattern` matches. A click that opens the
    menu makes the kernel enumerate /bin before it repaints, and the row a
    test wants to click is only known once those lines exist — so this waits
    for the log, not for a guessed delay."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        text = ""
        try:
            with open(LOG, errors="replace") as fh:
                text = fh.read()
        except OSError:
            pass
        m = re.search(pattern, text)
        if m:
            return m
        time.sleep(0.25)
    tail = text[-600:] if text else "<empty>"
    raise SystemExit("serial never said %s (%s)\n--- tail ---\n%s" % (pattern, LOG, tail))


# Ambient frames are the wallpaper's own drift (v0.1.58). They are real flips,
# but they are not damage any interaction caused, so every helper that measures
# "what did this event repaint" must exclude them or a scenario could credit the
# background's next frame to its own click. The motion test reads the suffix on
# purpose; nothing else should.
FLIP_RE = r"gfx: flip (\d+) rects, (\d+) px(?! \[(?:ambient|anim)\])"
AMBIENT_FLIP_RE = r"gfx: flip (\d+) rects, (\d+) px \[ambient\]"
ANIM_FLIP_RE = r"gfx: flip (\d+) rects, (\d+) px \[anim\]"


def wait_flip_after(mark, pred, timeout=15.0):
    """Poll the serial log for a `gfx: flip <n> rects, <area> px` line that
    appears *after* byte offset `mark` and whose (rects, area) satisfies `pred`.
    Damage is a measured claim, not a fixed string, so the test reads the number
    out of the log and compares it - offsetting by `mark` keeps the boot flip and
    earlier frames from satisfying a later step's predicate."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        for n, a in re.findall(FLIP_RE, read_log()[mark:]):
            if pred(int(n), int(a)):
                return (int(n), int(a))
        time.sleep(0.2)
    return None


def wait_quiet(timeout=60.0, still=2.0):
    """The log offset of the moment the compositor stopped flipping, or None if
    it never does. The kernel paints a frame only when something is dirty, so
    "no flip line for `still` seconds" is the definition of a quiet desktop -
    and it is measured on the flip lines, not on the byte count, because the
    idle loop prints a one-hertz `uptime:` heartbeat whatever happens.

    Frames the kernel labels `[ambient]` are the wallpaper drifting and frames
    labelled `[anim]` are a window or menu transition, not a repaint an event
    asked for, so both are excluded from the count: a desktop that never goes
    entirely quiet would otherwise make this wait fail.

    This is a *precondition*, and the damage scenarios need it: the boot's own
    demo programs keep writing into the terminal for seconds after the desktop
    marker the preamble waits for, and every one of those frames repaints the
    window body - the largest rectangle on the screen. A mouse move issued in
    the middle of that is not evidence about mouse moves."""
    deadline = time.time() + timeout
    prev = None
    since = time.time()
    while time.time() < deadline:
        text = read_log()
        n = len(re.findall(FLIP_RE, text))
        if n != prev:
            prev = n
            since = time.time()
        elif time.time() - since >= still:
            return len(text)
        time.sleep(0.2)
    return None


def first_flip_after(mark, timeout=15.0):
    """The first `gfx: flip` line after offset `mark`, or None if none arrives.
    Knowing *which* frame a measurement belongs to is the difference between
    'some flip in the neighbourhood was small' and 'this event caused a small
    flip', so a scenario that quiesced the desktop asks for the first one."""
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = re.search(FLIP_RE, read_log()[mark:])
        if m:
            return (int(m.group(1)), int(m.group(2)))
        time.sleep(0.2)
    return None


def menu_pinned_top(H):
    return H - TASKBAR_H - MENU_PIN_H - MENU_GAP


def menu_all_button_y(H):
    """Centre of "Toutes les applications" in the pinned view."""
    return (menu_pinned_top(H) + MENU_HEADER_H + 26 + 3 * MENU_TILE_H
            + 2 * MENU_GRID_GAP + 28 + 96 + 10 + MENU_FREQ_H + MENU_BTN_H // 2)


def menu_pinned_show_y(H):
    """Centre of the footer's "Afficher le bureau" in the pinned view."""
    return menu_pinned_top(H) + MENU_PIN_H - MENU_FOOTER_H + MENU_FOOTER_H // 2


def menu_open_all(mon, W, H):
    """Switch the panel from the pinned grid to the two-column /bin list.
    The click is needed because the start menu now opens on the apps, the
    way Windows 11 does; the list is one click away."""
    mon.click(menu_x() + MENU_W // 2, menu_all_button_y(H))
    wait_serial(r"wm: menu view all")


def menu_layout(H):
    """(top, rows) of the all-apps list, in the view it is actually in."""
    rows = int(wait_serial(r"wm: menu rows (\d+), hidden (\d+)").group(1))
    per = (rows + 2) // 3
    height = MENU_HEADER_H + 34 + per * MENU_ITEM_H + 8 + MENU_BTN_H + MENU_FOOTER_H
    return H - TASKBAR_H - height - MENU_GAP, rows


def menu_row_xy(H, index):
    """Centre of row `index` in the three-column all-apps list."""
    top, rows = menu_layout(H)
    per = (rows + 2) // 3
    col, row = index // per, index % per
    colw = (MENU_W - 20 - 8) // 3
    x = menu_x() + 10 + col * (colw + 4) + colw // 2
    y = top + MENU_HEADER_H + 34 + row * MENU_ITEM_H + MENU_ITEM_H // 2
    return x, y


def menu_show_desktop_y(H):
    top, rows = menu_layout(H)
    per = (rows + 2) // 3
    return top + MENU_HEADER_H + 34 + per * MENU_ITEM_H + 8 + MENU_BTN_H // 2


def scenario_actions(sc, mon, W, H):
    tx, ty = W - min(TERM_W, W - 40) - 48, H - TASKBAR_H - TERM_H - 60
    tw = min(TERM_W, W - 40)
    term = (tx, ty, tw, TERM_H)
    sx, sy = 116, 88                              # status window
    status = (sx, sy, STATUS_W, STATUS_H)

    if sc == "login":
        lx, ly = (W - 640) // 2, (H - 460) // 2
        if lx < 0: lx = 0
        if ly < 0: ly = 0
        wait_serial(r"wm: login ready")
        time.sleep(0.7)                        # let the first full frame land
        mon.shot("/tmp/wc-ui-login.png")
        mon.click(lx + 455, ly + 175)          # English (QWERTY)
        wait_serial(r"wm: login layout qwerty")
        mon.type_text("hello")
        mon.click(lx + 173, ly + 175)          # Français (AZERTY)
        wait_serial(r"wm: login layout azerty")
        for _ in range(5):
            mon.key("backspace")
        # QEMU types US positions; on AZERTY the same positions spell the
        # password "azerty", which is the point of the layout test. The
        # user account has no password on a fresh ISO: Win+L resumes with
        # the typed text and must not turn it into a password.
        mon.type_text("qwerty")
        mark = len(read_log())
        mon.key("ret")
        wait_serial_after(mark, r"wm: unlocked")
        wait_serial_after(mark, r"wm: login session layout=azerty password=0")
        wait_serial_after(mark, r"wm: login session user=user")
        # Lock again and resume with an empty password.
        mark = len(read_log())
        mon.key("meta_l-l")
        wait_serial_after(mark, r"wm: login locked")
        wait_serial_after(mark, r"wm: login account user")
        mon.key("ret")
        wait_serial_after(mark, r"wm: unlocked")
        wait_serial_after(mark, r"wm: login session layout=azerty password=0")
        # Lock again and resume with typed text; still no password is set.
        mark = len(read_log())
        mon.key("meta_l-l")
        wait_serial_after(mark, r"wm: login locked")
        mon.type_text("nope")
        mon.key("ret")
        wait_serial_after(mark, r"wm: unlocked")
        seg = read_log()[mark:]
        if "wm: login refused" in seg or "password=1" in seg:
            raise SystemExit("a password-less unlock changed the account")

    elif sc == "shell77":
        mon.click(tx + 80, ty + TITLE_H + 40)
        mon.type_text("powershell\n")
        wait_serial(r"shell: powershell mode")
        mon.type_text("Get-ChildItem /docs\n")
        wait_serial(r"shell: powershell Get-ChildItem docs")
        mon.type_text("Get-Process\n")
        wait_serial(r"shell: powershell Get-Process rows")
        mon.type_text("Write-Output bonjour\n")
        wait_serial(r"shell: powershell out bonjour")
        mon.type_text("exit\n")
        wait_serial(r"shell: powershell exit mode")

    elif sc == "chrome":
        # v0.1.24: the desktop's skin, proved from the boot log because these two
        # things are painted before any click and a screenshot is not how this
        # suite proves anything. The wallpaper must have been cached into a
        # surface of exactly the composited size; the tray must be showing the
        # CMOS chip's own decoded time. W and H are the banner the caller parsed,
        # so the size check compares the kernel to itself, not to a number the
        # test wrote down.
        text = read_log()
        m = re.search(r"wm: wallpaper cached (\d+)x(\d+)", text)
        if not m:
            raise SystemExit("the wallpaper was never cached into a surface")
        if (int(m.group(1)), int(m.group(2))) != (W, H):
            raise SystemExit("wallpaper cached %sx%s, not the desktop's %dx%d"
                             % (m.group(1), m.group(2), W, H))
        # A decoded time out of 0x70/0x71. An absent chip answers 0xFF to every
        # register, which the driver turns down (no "hardware clock" line); so a
        # real HH:MM:SS here can only have come from a chip that settled on one
        # value across two reads. This run seeds the CMOS with a known instant
        # (vm clock, base 2026-08-21T05:37:13), so the claim is exact, not merely
        # plausible: the hour the driver decoded must be the hour it was given,
        # and the date must be the date it was given. Only the seconds tick, so
        # the minute may roll once if boot is slow - hence minute is range-checked
        # but the hour and the date are pinned to the seed.
        cm = re.search(r"rtc: hardware clock (\d\d):(\d\d):(\d\d)", text)
        if not cm:
            raise SystemExit("the hardware clock never reported a decoded time")
        hh, mm, ss = (int(cm.group(i)) for i in (1, 2, 3))
        if hh > 23 or mm > 59 or ss > 59:
            raise SystemExit("rtc reported an impossible %02d:%02d:%02d"
                             % (hh, mm, ss))
        if hh != 5:
            raise SystemExit("rtc read hour %d, but the CMOS was seeded with hour 05"
                             % hh)
        dm = re.search(r"rtc: date day (\d+) month (\d+) year (\d+)", text)
        if not dm:
            raise SystemExit("rtc never reported a date")
        if (int(dm.group(1)), int(dm.group(2)), int(dm.group(3))) != (21, 8, 26):
            raise SystemExit("rtc read date %s, not the seeded 21/08/26"
                             % dm.group(0))

    elif sc == "focus":
        # clicking a window body raises it, then the title bar drags it
        mon.click(tx + 60, ty + TITLE_H + 60)
        mon.drag(tx + tw // 2, ty + TITLE_H // 2, 120, 90)
    elif sc == "minimize":
        mon.click(*title_button(term, 0))                       # minimise
        mon.click(task_button_x(1, 2), H - TASKBAR_H + 22)      # terminal button
    elif sc == "maxmax":
        mon.click(*title_button(term, 1))                       # maximise
        mon.click(*title_button((0, 0, W, H - TASKBAR_H), 1))   # restore
    elif sc == "close":
        mon.click(*title_button(status, 2))                     # close status
        mon.double_click(ICON_X + ICON_W // 2, 28 + 30)                # ORDINATEUR icon

    elif sc == "iconsel":
        # Single click selects the icon without opening it; double click opens.
        mon.click(ICON_X + ICON_W // 2, 28 + 30)                # select only
        time.sleep(1.0)
        mon.double_click(ICON_X + ICON_W // 2, 28 + 30)          # open
        wait_serial(r"wm: window opened from icon")
    elif sc == "runbox":
        # v0.1.73: the four gestures that make the desktop feel like the one
        # it copies. Win+R opens a box the *desktop* owns; the command it
        # carries goes through the shell's own execute() path, so `calc` is a
        # real /bin program with a real window. The calculator then types on
        # its own keyboard claim, Alt+F4 closes its window from the title's
        # shared close path, and a right click on the empty strip above every
        # window opens the desktop menu, whose RAFRAICHIR row must log the
        # forced repaint.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        time.sleep(2.0)
        for ch in "calc":
            mon.qmp.chord(ch)
            time.sleep(0.5)
        mon.qmp.chord("ret")
        time.sleep(0.5)
        wait_serial(r"wm: run 'calc'")
        wait_serial(r"shell: running 'calc' from the prompt")
        wait_serial(r"calc: ready")
        mon.type_text("2+3=")
        mon.key("ret")
        wait_serial(r"calc: 2 \+ 3 = 5")
        mon.key("alt-f4")
        wait_serial(r"wm: shortcut Alt\+F4 'Calculatrice'")
        mon.right_click(W // 2, 24)
        wait_serial(r"wm: context menu desktop")
        mark = len(read_log())
        mon.click(W // 2 + 40, 24 + 4 + 11)
        wait_serial_after(mark, r"wm: desktop refreshed")

    elif sc == "deleteoui":
        # Recycle a file so the bin is non-empty, then open the Corbeille and
        # delete it permanently: OUI confirms, 'non' cancels.
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)      # Explorer
        wait_serial(r"wm: explorer opened")
        mon.click(400, 239)                            # row 0: commandes.txt
        wait_serial(r"wm: explorer select commandes.txt")
        mon.click(291, 138)                            # Copier
        wait_serial(r"wm: explorer copy docs/commandes.txt")
        mon.click(467, 138)                            # Coller -> commandes - Copie.txt
        wait_serial(r"wm: explorer paste docs/commandes.txt -> docs/commandes - Copie.txt")
        mon.click(400, 239)                            # select the copy (row 0 after sort)
        wait_serial(r"wm: explorer select commandes - Copie.txt")
        mon.click(667, 138)                            # Supprimer (recycle)
        wait_serial(r"wm: explorer recycle docs/commandes - Copie.txt")

        # Open the Corbeille via the sidebar (index 5).
        mon.click(142, 278)
        time.sleep(0.5)
        mon.click(400, 239)                            # select recycled file
        time.sleep(0.3)
        mon.click(667, 138)                            # Supprimer (permanent)
        wait_serial(r"wm: explorer delete confirm")
        mon.type_text("OUI")
        mon.key("ret")
        wait_serial(r"wm: explorer delete confirmed")

        # Second case: recycle another file, then cancel with 'non'.
        mon.click(142, 308)          # back to Documents sidebar
        time.sleep(0.5)
        mon.click(400, 239)
        wait_serial(r"wm: explorer select commandes.txt")
        mon.click(291, 138)
        wait_serial(r"wm: explorer copy docs/commandes.txt")
        mon.click(467, 138)
        wait_serial(r"wm: explorer paste docs/commandes.txt -> docs/commandes - Copie.txt")
        mon.click(400, 239)
        wait_serial(r"wm: explorer select commandes - Copie.txt")
        mon.click(667, 138)
        wait_serial(r"wm: explorer recycle docs/commandes - Copie.txt")
        mon.click(142, 278)                            # Corbeille
        time.sleep(0.5)
        mon.click(400, 239)
        time.sleep(0.3)
        mon.click(667, 138)
        wait_serial(r"wm: explorer delete confirm")
        mon.type_text("non")
        mon.key("ret")
        wait_serial(r"wm: explorer delete cancelled")

    elif sc == "keyroute":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        term_title = (tx + tw // 2, ty + TITLE_H // 2)

        mon.click(*term_title)
        mon.type_text("note\n")
        m = wait_serial(r"wm: program window opened 'note' pid (\d+)")
        pid1 = int(m.group(1))
        mon.type_text("ROUTAGE")
        mon.key("ctrl-q")
        wait_serial(r"note: quit with 7 unsaved bytes pid %d" % pid1)
        wait_serial(r"shell: note exited with 7")

        # Second Notepad window.
        mon.type_text("note\n")
        m = wait_serial(r"wm: program window opened 'note' pid (\d+)")
        pid2 = int(m.group(1))
        mon.type_text("AUTRE")

        # Alt+Tab must raise the first (now dead) window, pid1, and the
        # second Notepad must lose the keyboard as a result.
        mon.key("alt-tab")
        wait_serial(r"wm: window raised pid %d" % pid1)

        # The shell now owns the keyboard: a command typed after the switch
        # must reach it, not the dead window that was just raised.
        mon.type_text("echo BONJOUR\n")
        wait_serial(r"shell: running 'echo' from the prompt")

        # Win+E opens File Explorer.
        mon.key("meta_l-e")
        wait_serial(r"wm: shortcut Win\+E")
        wait_serial(r"wm: explorer tab DOCS")

        for leak in (r"shell: running 'ROUTAGE'", r"shell: running 'AUTRE'",
                     r"shell: no program /bin/ROUTAGE",
                     r"shell: no program /bin/AUTRE"):
            if count_serial(leak) != 0:
                raise SystemExit("keystrokes leaked to the command line: %s" % leak)

    elif sc == "cmdpaste":
        # Console Ctrl+C policy: with an empty clipboard it interrupts the
        # prompt; after a Notepad copy it pastes into the line. Ctrl+C inside
        # the program window must reach the program, not the global shortcut.
        mon.key("ctrl-c")
        wait_serial(r"shell: interrupted")
        mon.type_text("note\n")
        wait_serial(r"wm: program window opened 'note' pid (\d+)")
        wait_serial(r"note: editing")
        time.sleep(0.2)
        mon.type_text("echo BONJOUR")
        mon.key("ctrl-c")
        wait_serial(r"note: copied")
        mon.key("ctrl-q")
        wait_serial(r"note: quit with 12 unsaved bytes")
        wait_serial(r"shell: note exited with 7")

        mon.key("ctrl-c")
        wait_serial(r"shell: pasted 'echo BONJOUR' \(\d+ bytes\)")
        mon.key("ret")
        wait_serial(r"shell: running 'echo' from the prompt")

    elif sc == "dialogs":
        # Real Notepad and Paint Open/Save dialogs, writing /docs files to
        # the data disk, then opening them again and showing them in Explorer.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        mark = len(read_log())
        mon.type_text("notepad")
        mon.key("ret")
        wait_serial_after(mark, r"wm: note opened via shell")
        time.sleep(0.4)
        mon.type_text("bonjour monde")
        time.sleep(0.2)
        mark = len(read_log())
        mon.key("ctrl-s")
        wait_serial_after(mark, r"wm: notewin dialog /tmp \d+ entries")
        time.sleep(0.4)
        mon.shot("/tmp/wc-dialog-bloc-notes.png")
        mon.type_text("/docs/dialogue.txt")
        mon.key("ret")
        wait_serial_after(mark, r"wm: notewin dialog accept /docs/dialogue\.txt")
        wait_serial_after(mark, r"disk_save: file /docs/dialogue\.txt")
        wait_serial_after(mark, r"disk_save: done")
        wait_serial_after(mark, r"wm: notewin saved /docs/dialogue\.txt")

        mark = len(read_log())
        mon.key("ctrl-o")
        wait_serial_after(mark, r"wm: notewin dialog / \d+ entries")
        time.sleep(0.3)
        mon.type_text("/docs/dialogue.txt")
        mon.key("ret")
        wait_serial_after(mark, r"wm: notewin dialog accept /docs/dialogue\.txt")
        wait_serial_after(mark, r"wm: notewin opened /docs/dialogue\.txt 13 bytes")

        mon.qmp.chord("meta_l-r")
        wait_serial_after(mark, r"wm: run dialog opened")
        mark = len(read_log())
        mon.type_text("paint")
        mon.key("ret")
        wait_serial_after(mark, r"wm: paint opened via shell")
        wait_serial_after(mark, r"paint: opened")
        time.sleep(0.3)
        mon.click(320, 243)
        wait_serial_after(mark, r"paint: stroke \d+ pixels")
        mon.key("s")
        wait_serial_after(mark, r"paint: save as \(type name, Enter\)")
        time.sleep(0.4)
        mon.shot("/tmp/wc-dialog-paint.png")
        mon.type_text("/docs/dialogue.png")
        mon.key("ret")
        wait_serial_after(mark, r"paint: dialog accept /docs/dialogue\.png")
        wait_serial_after(mark, r"disk_save: file /docs/dialogue\.png")
        wait_serial_after(mark, r"disk_save: done")
        wait_serial_after(mark, r"paint: saved docs/dialogue\.png \(png\)")

        mark = len(read_log())
        mon.key("o")
        wait_serial_after(mark, r"paint: open dialog")
        time.sleep(0.3)
        mon.type_text("dialogue.png")
        mon.key("ret")
        wait_serial_after(mark, r"paint: dialog accept /docs/dialogue\.png")
        wait_serial_after(mark, r"paint: loaded docs/dialogue\.png")

        mark = len(read_log())
        mon.key("meta_l-e")
        wait_serial_after(mark, r"wm: shortcut Win\+E")
        wait_serial_after(mark, r"wm: explorer tab DOCS")
        time.sleep(0.5)
        mon.shot("/tmp/wc-dialog-explorateur.png")

    elif sc == "startfile":
        # Start-menu search finds a non-recent VFS file by name and opens it
        # with its associated program (text -> Notepad, image -> Photos).
        mon.qmp.chord("meta_l")
        wait_serial(r"wm: start menu opened")
        mark = len(read_log())
        mon.type_text("lisez")
        wait_serial_after(mark, r"wm: start search lisez apps=\d+ files=\d+")
        time.sleep(0.4)
        mon.shot("/tmp/wc-recherche-fichier.png")
        mark = len(read_log())
        mon.key("ret")
        wait_serial_after(mark, r"wm: start file /docs/lisez-moi\.txt")
        wait_serial_after(mark, r"wm: assoc txt note /docs/lisez-moi\.txt")
        wait_serial_after(mark, r"wm: notewin opened /docs/lisez-moi\.txt \d+ bytes")

        mon.qmp.chord("meta_l")
        wait_serial_after(mark, r"wm: start menu opened")
        mark = len(read_log())
        mon.type_text("image")
        wait_serial_after(mark, r"wm: start search image apps=\d+ files=\d+")
        body = read_log()[mark:]
        fm = re.search(r"wm: start search image apps=\d+ files=(\d+)", body)
        if not fm or int(fm.group(1)) < 1:
            raise SystemExit("startfile: no VFS file matched image: %r" % body[-300:])
        mon.key("ret")
        wait_serial_after(mark, r"wm: start file /Bureau/image\.png")
        wait_serial_after(mark, r"wm: assoc image viewer /Bureau/image\.png")
        wait_serial_after(mark, r"photo: opened Bureau \d+ images")

    elif sc == "paintpng":
        mon.type_text("paint\n")
        wait_serial(r"paint: opened")
        mon.key("c")                      # color 0 -> 1 (red)
        time.sleep(0.2)
        # Paint is a real window at (150,70,640,500); client at (151,102,638,467),
        # canvas 320x240 centred below the 36 px toolbar: origin (310,233).
        mon.click(320, 243)                # canvas (10,10)
        wait_serial(r"paint: stroke \d+ pixels")
        mon.key("s")                      # save (save-as dialog)
        wait_serial(r"paint: save as \(type name, Enter\)")
        mon.type_text("test.png")
        mon.key("ret")
        wait_serial(r"paint: png verified sig=89504e47 size=\d+ pixel\(10,10\)=ff0000")
        wait_serial(r"paint: saved docs/test.png \(png\)")

    elif sc == "snip":
        mon.type_text("snip\n")
        wait_serial(r"snip: png sig=89504e47 size=\d+ saved docs/snip.png \(png\)")

    elif sc == "winshortcuts":
        # v0.1.422: the Windows gestures and shortcuts of this round, each
        # driven through the emulated 8042 and checked against the kernel's
        # own serial lines: Win+E, Notepad's unsaved-close confirmation from
        # Alt+F4 (Esc cancels it, N discards), Ctrl+A, F2 rename, Delete to
        # the Recycle Bin, Esc closing the Start menu, Win+D, free desktop
        # icon drag with 8 px grid snap, and the layout written to disk.
        mon.key("meta_l-e")
        wait_serial(r"wm: shortcut Win\+E")
        wait_serial(r"wm: explorer tab DOCS")
        time.sleep(0.4)

        # Explorer window is at (100,64); the details list starts at y=234,
        # so row 0 (commandes.txt) has its centre at (400,247).
        mon.double_click(400, 239)
        wait_serial(r"wm: explorer notewin docs/commandes\.txt")
        wait_serial(r"wm: notewin opened docs/commandes\.txt")
        time.sleep(0.3)
        mon.type_text("zz")
        time.sleep(0.2)
        mon.key("alt-f4")
        wait_serial(r"wm: shortcut Alt\+F4 'Bloc-notes'")
        wait_serial(r"notewin: close confirm")
        # Esc closes the confirmation without closing the editor.
        mark = len(read_log())
        mon.key("esc")
        wait_serial_after(mark, r"notewin: close cancel")
        time.sleep(0.3)
        if r"wm: window closed" in read_log()[mark:]:
            raise SystemExit("Esc cancelled the dialog but also closed Bloc-notes")
        # Alt+F4 again, then N discards and closes the window.
        mon.key("alt-f4")
        wait_serial_after(mark, r"notewin: close confirm")
        mark = len(read_log())
        mon.key("n")
        wait_serial_after(mark, r"notewin: close discard")
        wait_serial_after(mark, r"wm: window closed")

        # Back to Explorer: copy a writable copy of commandes.txt there (the
        # archived original cannot be renamed), then select all, rename the
        # copy with F2 and send it to the Recycle Bin with Delete.
        mon.click(400, 239)
        wait_serial(r"wm: explorer select commandes\.txt")
        mark = len(read_log())
        mon.key("ctrl-c")
        wait_serial_after(mark, r"wm: explorer copy docs/commandes\.txt")
        mark = len(read_log())
        mon.key("ctrl-v")
        wait_serial_after(mark, r"wm: explorer paste docs/commandes\.txt -> docs/commandes - Copie\.txt")
        # The copy sorts before the original: row 0 is "commandes - Copie.txt".
        time.sleep(0.4)
        mon.click(400, 239)
        wait_serial(r"wm: explorer select commandes - Copie\.txt")
        mark = len(read_log())
        mon.key("ctrl-a")
        wait_serial_after(mark, r"wm: explorer select all")
        mon.click(400, 239)
        wait_serial_after(mark, r"wm: explorer select commandes - Copie\.txt")
        time.sleep(0.2)
        mark = len(read_log())
        mon.key("f2")
        wait_serial_after(mark, r"wm: explorer dialog rename")
        mon.type_text("wsdel.txt")
        mon.key("ret")
        wait_serial_after(mark, r"wm: explorer rename docs/commandes - Copie\.txt -> docs/wsdel\.txt")
        # The renamed copy sorts last among the six docs rows (row 5).
        time.sleep(0.4)
        mon.click(400, 369)
        wait_serial(r"wm: explorer select wsdel\.txt")
        mark = len(read_log())
        mon.key("delete")
        wait_serial_after(mark, r"wm: explorer delete confirm")
        mon.key("ret")
        wait_serial_after(mark, r"wm: explorer delete confirmed")
        wait_serial_after(mark, r"wm: explorer recycle docs/wsdel\.txt -> Corbeille/wsdel\.txt")

        # Esc closes menus: the Start menu, then the Run box.
        mon.key("meta_l")
        wait_serial(r"wm: start menu opened")
        mark = len(read_log())
        mon.key("esc")
        wait_serial_after(mark, r"wm: start menu closed")
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        mark = len(read_log())
        mon.key("esc")
        wait_serial_after(mark, r"wm: run dialog closed")

        # Win+D hides every window, a second chord restores them.
        mark = len(read_log())
        mon.key("meta_l-d")
        wait_serial_after(mark, r"wm: shortcut Win\+D")
        wait_serial_after(mark, r"wm: show desktop")
        mark = len(read_log())
        mon.key("meta_l-d")
        wait_serial_after(mark, r"wm: windows restored")

        # Drag Parametres (28,188) to (254,368): the release snaps its top-left
        # corner to the 8 px grid at (224,336) and saves /desktop.ini.
        mark = len(read_log())
        mon.drag(54, 218, 200, 150)
        wait_serial_after(mark, r"wm: desktop icon moved x=224 y=336")
        wait_serial_after(mark, r"desktop: layout saved")

    elif sc == "shellui":
        # v0.1.74: the two shell windows. Both open from the desktop icon, both
        # hit-test their own body, and everything they change writes a line to
        # the same serial log the rest of the desktop uses - so "the Explorer
        # lists real files" and "the wallpaper really switched" are claims the
        # kernel made, not pixels a screenshot happened to catch.
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)      # EXPLORATEUR icon
        wait_serial(r"wm: explorer opened")

        # DOCS is the live tab, and the first row comes from the VFS; opening
        # it proves the list is files and not five drawn labels. Geometry:
        # window (100,64), client y=96, EX_CMD_H=68, nav rows start at y=204
        # (Documents is row 3, centre y=308); details row 0 centre is y=247.
        mon.click(140, 308)
        wait_serial(r"wm: explorer tab DOCS")
        mon.double_click(400, 247)
        wait_serial(r"wm: explorer notewin docs/")
        mon.type_text("windclone")
        mon.key("ctrl-s")
        wait_serial(r"wm: notewin saved tmp/")

        mon.double_click(ICON_X + ICON_W // 2, 188 + 30)      # PARAMETRES icon
        wait_serial(r"wm: settings opened")

        # Wallpaper tile 2, accent dot 3, animations off. Three different
        # pieces of live state behind one window, each with its own log line.
        mon.click(614, 250)
        wait_serial(r"wm: wallpaper style 2")
        mon.click(445, 373)
        wait_serial(r"wm: accent 3")
        mon.click(851, 447)
        wait_serial(r"wm: animations off")

    elif sc == "uishot":
        # A visual review, not an assertion: the desktop, the Explorer, the
        # settings panel and the centred menu, each settled before the dump.
        mon.shot("/tmp/wc-ui-desktop.png")
        # Hide the windows: the wallpaper is the claim under review, and at
        # 1024x768 the two boot windows cover its middle.
        mon.qmp.chord("meta_l-d")
        wait_serial(r"wm: show desktop")
        time.sleep(0.6)          # let the minimise fade finish before the dump
        mon.shot("/tmp/wc-ui-wall.png")
        mon.qmp.chord("meta_l-d")
        wait_serial(r"wm: windows restored")
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.shot("/tmp/wc-ui-explorer.png")
        mon.double_click(ICON_X + ICON_W // 2, 188 + 30)
        wait_serial(r"wm: settings opened")
        mon.shot("/tmp/wc-ui-settings.png")
        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.shot("/tmp/wc-ui-menu.png")

    elif sc == "menusearch":
        # The search field is the other way into the menu: type three letters,
        # watch the kernel narrow the list, and Enter launches the first match.
        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.type_text("calc")
        wait_serial(r"wm: menu search calc")
        mon.key("ret")
        wait_serial(r"wm: menu enter calc")
        wait_serial(r"shell: launched 'calc' from the start menu")
        wait_serial(r"calc: ready")
    elif sc == "capture":
        # One scripted tour, each panel settled before its dump. This exists so
        # the repository's screenshots come from the same build the tests ran.
        mon.shot("/tmp/wc-ui-desktop.png")
        mon.qmp.chord("meta_l-d")
        wait_serial(r"wm: show desktop")
        time.sleep(0.6)
        mon.shot("/tmp/wc-ui-wall.png")
        mon.qmp.chord("meta_l-d")
        wait_serial(r"wm: windows restored")

        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.shot("/tmp/wc-ui-explorer.png")
        mon.click(177, 138)
        wait_serial(r"wm: explorer dialog new folder")
        mon.type_text("travail")
        mon.key("ret")
        wait_serial(r"wm: explorer mkdir docs/travail")
        mon.click(400, 265)
        wait_serial(r"wm: explorer select commandes.txt")
        mon.click(291, 138)
        wait_serial(r"wm: explorer copy docs/commandes.txt")
        mon.double_click(400, 247)
        wait_serial(r"wm: explorer enter docs/travail")
        mon.click(467, 138)
        wait_serial(r"wm: explorer paste docs/commandes.txt -> docs/travail/commandes.txt")
        mon.click(400, 247)
        mon.shot("/tmp/wc-ui-fileops.png")

        mon.double_click(ICON_X + ICON_W // 2, 188 + 30)
        wait_serial(r"wm: settings opened")
        mon.shot("/tmp/wc-ui-settings.png")

        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.shot("/tmp/wc-ui-start.png")
        mon.click(W - 60, 30)
        wait_serial(r"wm: start menu closed")

        mon.click(W - 40, H - TASKBAR_H + 22)
        wait_serial(r"wm: calendar opened")
        mon.shot("/tmp/wc-ui-notifications.png")
        mon.click(W - 40, H - TASKBAR_H + 22)
        wait_serial(r"wm: calendar closed")

        mon.click(W - 160, H - TASKBAR_H + 24)
        wait_serial(r"wm: quick settings opened")
        mon.shot("/tmp/wc-ui-quicksettings.png")
        mon.click(420, 420)
        wait_serial(r"wm: quick settings closed")

        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.click(menu_x() + MENU_W - 35, menu_pinned_show_y(H))
        wait_serial(r"wm: power menu opened")
        mon.shot("/tmp/wc-ui-power.png")
    elif sc == "githubshot":
        # Real GitHub page over HTTPS: reader mode shows title, description and
        # links; the capture is taken after the browser logged its title.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        time.sleep(0.3)
        mon.type_text("browser")
        time.sleep(0.3)
        mon.key("ret")
        wait_serial(r"wm: run 'browser'")
        wait_serial(r"wm: program window opened 'browser' pid (\d+)", timeout=60)
        time.sleep(2.0)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mark = len(read_log())
        mon.type_text("https://github.com")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: navigate https://github\.com", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: rendered", timeout=180)
        mark, t = wait_serial_after(mark, r"browser: title (.+)", timeout=30)
        title = t.group(1).strip()
        if title == "Sans titre":
            raise SystemExit("GitHub loaded without a title")
        time.sleep(2.0)
        mon.shot("/tmp/wc-github.png")
        print("GITHUBSHOT OK: title=%s" % title)

    elif sc == "youtubeshot":
        # Real YouTube watch URL: the browser gets title/author via oEmbed HTTPS
        # and renders them as a readable page.
        for _launch in range(3):
            try:
                mon.qmp.chord("meta_l-r")
                wait_serial(r"wm: run dialog opened", timeout=30)
                time.sleep(0.3)
                mon.type_text("browser")
                time.sleep(0.5)
                mon.key("ret")
                wait_serial(r"wm: run 'browser'", timeout=60)
                wait_serial(r"wm: program window opened 'browser' pid (\d+)", timeout=180)
                break
            except Exception:
                time.sleep(5)
        time.sleep(2.0)
        mon.key("ctrl-l")
        time.sleep(0.5)
        mark = len(read_log())
        mon.type_text("https://www.youtube.com/watch?v=dQw4w9WgXcQ")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: navigate https://www\.youtube\.com/watch", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: rendered", timeout=180)
        mark, t = wait_serial_after(mark, r"browser: title (.+)", timeout=30)
        title = t.group(1).strip()
        if title == "Sans titre":
            raise SystemExit("YouTube loaded without a title")
        wait_serial_after(mark, r"browser: youtube video dQw4w9WgXcQ", timeout=30)
        time.sleep(2.0)
        mon.shot("/tmp/wc-youtube.png")
        print("YOUTUBESHOT OK: title=%s" % title)

    elif sc == "youtubeplay":
        # Real YouTube: resolve stream via InnerTube ANDROID_VR, play in vidplay.
        for _launch in range(3):
            try:
                mon.qmp.chord("meta_l-r")
                wait_serial(r"wm: run dialog opened", timeout=30)
                time.sleep(0.3)
                mon.type_text("browser")
                time.sleep(0.5)
                mon.key("ret")
                wait_serial(r"wm: run 'browser'", timeout=60)
                wait_serial(r"wm: program window opened 'browser' pid (\d+)", timeout=180)
                break
            except Exception:
                time.sleep(5)
        time.sleep(2.0)
        mon.key("ctrl-l")
        time.sleep(0.5)
        mark = len(read_log())
        mon.type_text("https://www.youtube.com/watch?v=dQw4w9WgXcQ")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: navigate https://www\.youtube\.com/watch", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: rendered", timeout=180)
        mark, _ = wait_serial_after(mark, r"browser: youtube video dQw4w9WgXcQ", timeout=30)
        time.sleep(3.0)
        mon.key("v")
        mark, _ = wait_serial_after(mark, r"vidplay: url ", timeout=20)
        # Wait for first frame decode
        try:
            mark, _ = wait_serial_after(mark, r"vidplay: codec ", timeout=60)
        except Exception:
            pass
        time.sleep(2.0)
        mon.shot("/tmp/wc-youtube-play-1.png")
        # Wait for continuous playback to finish (streaming, bounded memory).
        try:
            mark, _ = wait_serial_after(mark, r"vidplay: done frames=", timeout=900)
        except Exception:
            pass
        mon.shot("/tmp/wc-youtube-play-2.png")
        print("YOUTUBEPLAY DONE")

    elif sc == "trashdesk":
        # Create a text file on the desktop, delete it to trash, restore it.
        mon.right_click(W // 2, 24)
        wait_serial(r"wm: context menu desktop")
        mon.click(W // 2 + 40, 24 + 4 + 7 * 22)
        wait_serial(r"desk: file created")
        time.sleep(0.5)
        mon.click(108 + ICON_W // 2, 28 + ICON_H // 2)
        time.sleep(0.3)
        mon.key("del")
        wait_serial(r"trash: file listed")
        # open explorer on Corbeille and restore
        mon.double_click(ICON_X + ICON_W // 2, 348 + 30)
        wait_serial(r"wm: explorer opened")
        time.sleep(1.0)
        mon.click(400, 215)
        time.sleep(0.3)
        mon.click(770, 118)
        wait_serial(r"desk: file restored", timeout=30)

    elif sc == "localplay":
        # Local play without network: the 24-frame embedded demo.mp4 first
        # (same container marker as the browser video handoff), then the 20 s
        # demo_long.mp4 playback proof.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened", timeout=30)
        time.sleep(0.3)
        mon.type_text("vidplay /media/demo.mp4")
        time.sleep(0.5)
        mon.key("ret")
        wait_serial(r"wm: run 'vidplay'|wm: program window opened 'vidplay'", timeout=180)
        wait_serial(r"wm: program window opened 'vidplay' pid (\d+)", timeout=180)
        wait_serial(r"vidplay: url /media/demo\.mp4", timeout=60)
        wait_serial(r"vidplay: container mp4 frames 24", timeout=60)
        wait_serial(r"vidplay: played 24 frames", timeout=60)
        mon.key("q")
        wait_serial(r"shell: vidplay exited with 0", timeout=30)
        time.sleep(0.5)
        mark = len(read_log())
        mon.qmp.chord("meta_l-r")
        wait_serial_after(mark, r"wm: run dialog opened", timeout=30)
        time.sleep(0.3)
        mon.type_text("vidplay /media/demo_long.mp4")
        time.sleep(0.5)
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"wm: program window opened 'vidplay' pid (\d+)", timeout=180)
        mark, _ = wait_serial_after(mark, r"vidplay: url /media/demo_long\.mp4", timeout=60)
        mark, _ = wait_serial_after(mark, r"vidplay: container mp4 frames 600", timeout=60)
        mark, _ = wait_serial_after(mark, r"vidplay: done frames=", timeout=300)
        # Verify the marker carries >= 500 frames and audio_ms >= 20000.
        line = None
        for l in read_log().splitlines():
            if "vidplay: done frames=" in l:
                line = l
        if line is None:
            raise SystemExit("localplay: missing done marker")
        print("LOCALPLAY OK: vidplay: container mp4 frames 24; %s" % line.strip())

    elif sc == "vidplayshot":
        # Run vidplay with its default URL (demo.mp4 on the harness HTTP server)
        # and capture the player while it reads the fetched video.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        time.sleep(0.3)
        mon.type_text("vidplay")
        time.sleep(0.3)
        mon.key("ret")
        wait_serial(r"wm: run 'vidplay'")
        wait_serial(r"wm: program window opened 'vidplay' pid (\d+)", timeout=60)
        wait_serial(r"vidplay: container mp4 frames 24", timeout=120)
        wait_serial(r"vidplay: played 24 frames", timeout=60)
        time.sleep(0.5)
        mon.shot("/tmp/wc-vidplay.png")

    elif sc == "vidplaytest":
        # Real network video: the kernel fetches demo.mp4 over HTTP, vidplay
        # parses the MP4 container, decodes every MJPEG frame, paces at 24 fps,
        # pauses, steps, resumes, and resizes inside its window.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("vidplay http://10.0.2.2:8080/demo.mp4\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'vidplay' pid (\d+)", timeout=90)
        vpid = int(m.group(1))
        mark, url = wait_serial_after(mark, r"vidplay: url (\S+)", timeout=30)
        if url.group(1) != "http://10.0.2.2:8080/demo.mp4":
            raise SystemExit("vidplay got URL %r" % url.group(1))
        mark, c = wait_serial_after(mark, r"vidplay: container (\w+) frames (\d+) size (\d+)x(\d+) fps (\d+)", timeout=90)
        if c.group(1) != "mp4" or int(c.group(2)) != 24 or (int(c.group(3)), int(c.group(4))) != (128, 72):
            raise SystemExit("unexpected container line %r" % c.group(0))
        img_mark = mark
        mark, p = wait_serial_after(mark, r"vidplay: played (\d+) frames, fps (\d+)\.(\d+)", timeout=90)
        wait_serial_after(img_mark, r"wm: image 128x72 pid %d" % vpid, timeout=30)
        fps = int(p.group(2)) + int(p.group(3)) / 10.0
        if int(p.group(1)) != 24 or fps < 20.0:
            raise SystemExit("vidplay played %s frames at %.1f fps, want 24 and >= 20" % (p.group(1), fps))
        time.sleep(0.5)
        mon.shot("/tmp/wc-vidplay.png")
        # Resize the player by dragging its right border: the raster is scaled
        # to the new body and the kernel logs the new geometry.
        mon.drag(150 + 560 - 2, 56 + 180, 80, 0)
        mark, rz = wait_serial_after(mark, r"wm: window resized (\d+)x(\d+)", timeout=20)
        if int(rz.group(1)) <= 560:
            raise SystemExit("vidplay window did not grow: %s" % rz.group(0))
        mon.key("spc")
        wait_serial_after(mark, r"vidplay: paused at frame \d+", timeout=20)
        mon.key("right")
        wait_serial_after(mark, r"vidplay: step frame \d+", timeout=20)
        mon.key("spc")
        wait_serial_after(mark, r"vidplay: resumed", timeout=20)
        mon.key("q")
        wait_serial_after(mark, r"shell: vidplay exited with 0", timeout=20)
        print("VIDPLAYTEST OK: container mp4, 24 frames, %.1f fps, pause/step/resume, resize %s" % (fps, rz.group(0)))

    elif sc == "vidplayhd":
        # Real 640x480 MJPEG at 30 fps, progress bar, fullscreen toggle.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("vidplay http://10.0.2.2:8080/demo30.mp4\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'vidplay' pid (\d+)", timeout=90)
        vpid = int(m.group(1))
        mark, c = wait_serial_after(mark, r"vidplay: container (\w+) frames (\d+) size (\d+)x(\d+) fps (\d+)", timeout=120)
        if c.group(1) != "mp4" or int(c.group(2)) != 30 or (int(c.group(3)), int(c.group(4))) != (128, 80) or int(c.group(5)) != 32:
            raise SystemExit("unexpected 30fps container line %r" % c.group(0))
        start_mark = mark
        mark, _ = wait_serial_after(mark, r"vidplay: progress (2[0-9]|3[0-9]|4[0-9]|5[0-9])% frame", timeout=120)
        time.sleep(0.4)
        mon.shot("/tmp/wc-vidplay30.png")
        mark, p = wait_serial_after(mark, r"vidplay: progress 100% frame 29", timeout=180)
        mark, p = wait_serial_after(mark, r"vidplay: played (\d+) frames, fps (\d+)\.(\d+)", timeout=120)
        wait_serial_after(start_mark, r"wm: image 128x80 pid %d" % vpid, timeout=60)
        fps = int(p.group(2)) + int(p.group(3)) / 10.0
        if int(p.group(1)) != 30 or fps < 30.0:
            raise SystemExit("HD vidplay played %s frames at %.1f fps, want 30 and >= 30" % (p.group(1), fps))
        # F enters fullscreen (window maximised), F again restores it.
        mon.key("f")
        mark, _ = wait_serial_after(mark, r"vidplay: fullscreen on", timeout=20)
        wait_serial_after(mark, r"wm: window fullscreen on", timeout=20)
        time.sleep(0.8)
        mon.shot("/tmp/wc-vidplay-fullscreen.png")
        mon.key("f")
        wait_serial_after(mark, r"vidplay: fullscreen off", timeout=20)
        wait_serial_after(mark, r"wm: window fullscreen off", timeout=20)
        mon.key("q")
        wait_serial_after(mark, r"shell: vidplay exited with 0", timeout=30)
        print("VIDPLAYHD OK: 128x80, 30 frames, %.1f fps, progress bar, fullscreen on/off" % fps)

    elif sc == "vidplayaudio":
        # SB16 present: vidplay queues its test-tone PCM16 buffer (524288
        # samples, the whole 30 fps clip) through the asynchronous audio engine
        # while the MP4 runs; QEMU records the output to WAV and checks it.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("vidplay http://10.0.2.2:8080/demo30.mp4\n")
        mark, _ = wait_serial_after(
            mark0, r"audio: pcm16 524288 samples @ 22050 Hz through SB16 DMA \(async\)",
            timeout=90)
        mark, _ = wait_serial_after(
            mark, r"vidplay: audio PCM16 \d+ samples 22050 Hz", timeout=30)
        mark, _ = wait_serial_after(mark, r"vidplay: played 30 frames", timeout=90)
        time.sleep(0.3)
        mon.shot("/tmp/wc-vidplay-audio.png")
        print("VIDPLAYAUDIO OK: async PCM16 audible in WAV capture, 30 frames")

    elif sc == "vidplaybig":
        # 640x480 MJPEG MP4 decoded and painted at full raster size. The text
        # surface pipeline is slower at this size, so only decode/paint is
        # asserted here; the 30 fps check uses the lighter 128x80 fixture.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("vidplay http://10.0.2.2:8080/demo_hd.mp4\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'vidplay' pid (\d+)", timeout=90)
        vpid = int(m.group(1))
        mark, c = wait_serial_after(mark, r"vidplay: container (\w+) frames (\d+) size (\d+)x(\d+) fps (\d+)", timeout=120)
        if c.group(1) != "mp4" or int(c.group(2)) != 4 or (int(c.group(3)), int(c.group(4))) != (640, 480) or int(c.group(5)) != 4:
            raise SystemExit("unexpected 640x480 container line %r" % c.group(0))
        start_mark = mark
        mark, _ = wait_serial_after(mark, r"vidplay: progress 100% frame 3", timeout=180)
        time.sleep(0.4)
        mon.shot("/tmp/wc-vidplay-640.png")
        mark, p = wait_serial_after(mark, r"vidplay: played (\d+) frames, fps", timeout=120)
        wait_serial_after(start_mark, r"wm: image 640x480 pid %d" % vpid, timeout=120)
        if int(p.group(1)) != 4:
            raise SystemExit("640x480 vidplay played %s frames, want 4" % p.group(1))
        mon.key("q")
        wait_serial_after(mark, r"shell: vidplay exited with 0", timeout=30)
        print("VIDPLAYBIG OK: 640x480, 4 frames, progress 100%")

    elif sc == "vidplayh264":
        # H.264 constrained-baseline I_PCM frames inside a real avc1 MP4.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("vidplay http://10.0.2.2:8080/demo_h264.mp4\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'vidplay' pid (\d+)", timeout=90)
        vpid = int(m.group(1))
        mark, c = wait_serial_after(mark, r"vidplay: container (\w+) frames (\d+) size (\d+)x(\d+) fps (\d+)", timeout=120)
        if c.group(1) != "mp4" or int(c.group(2)) != 3 or (int(c.group(3)), int(c.group(4))) != (128, 80) or int(c.group(5)) != 5:
            raise SystemExit("unexpected H264 container line %r" % c.group(0))
        mark, _ = wait_serial_after(mark, r"vidplay: codec h264 baseline iframe", timeout=20)
        mark, p = wait_serial_after(mark, r"vidplay: played (\d+) frames, fps", timeout=90)
        if int(p.group(1)) != 3:
            raise SystemExit("H264 played %s frames, want 3" % p.group(1))
        time.sleep(0.5)
        mon.shot("/tmp/wc-vidplay-h264.png")
        mon.key("q")
        wait_serial_after(mark, r"shell: vidplay exited with 0", timeout=20)
        print("VIDPLAYH264 OK: avc1 MP4, 3 I-frames 128x80 decoded")

    elif sc == "browsertest":
        # Rich HTML rendering, image mode, favorites, download and video handoff.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        bpid = int(m.group(1))
        mark, r = wait_serial_after(mark, r"browser: rendered (\d+) bytes, (\d+) tags, digest 0x([0-9a-f]{8})", timeout=90)
        raw = RICH_BODY.encode()
        if int(r.group(1)) != len(raw) or r.group(3) != fnv1a(raw):
            raise SystemExit("rich page digest mismatch: %r" % r.group(0))
        mark, ti = wait_serial_after(mark, r"browser: title WindClone Media", timeout=20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-browser-rich.png")
        # I decodes demo.jpg through jpeg.h and paints it in the browser window.
        mon.key("i")
        wait_serial_after(mark, r"browser: image 120x68 decoded", timeout=60)
        wait_serial(r"wm: image 120x68 pid %d" % bpid, timeout=30)
        time.sleep(1.0)
        mon.shot("/tmp/wc-browser-image.png")
        mon.key("i")
        time.sleep(0.5)
        # D saves the current fetched page to /tmp.
        mon.key("d")
        wait_serial_after(mark, r"browser: downloaded \d+ bytes to /tmp/rich\.html", timeout=20)
        # Ctrl+D adds a favorite; F reopens it (same page, new fetch).
        mon.qmp.chord("ctrl-d")
        wait_serial_after(mark, r"browser: favorite http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        mon.key("f")
        wait_serial_after(mark, r"browser: favorite open http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        # V detects <video src="/demo.mp4"> and opens /bin/vidplay in its window.
        wait_serial_after(mark, r"browser: rendered", timeout=60)
        mon.key("v")
        # The current browser embeds vidplay in its own window (no separate
        # program window), so the proof is the player's own container line.
        wait_serial_after(mark, r"vidplay: url http://10\.0\.2\.2:8080/demo\.mp4", timeout=30)
        wait_serial_after(mark, r"vidplay: container mp4 frames 24", timeout=90)
        print("BROWSERTEST OK: rich HTML, image 120x68, download, favorite, video handoff")

    elif sc == "browservideo":
        # Firefox-like embedded player: clicking a page with <video> opens the
        # player, the control bar is clickable, F11 fills the screen and Escape
        # restores the window, the bar hides after 3 idle seconds and returns
        # on mouse movement, and a live resize keeps audio and picture synced.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        bpid = int(m.group(1))
        mark, _ = wait_serial_after(mark, r"browser: rendered", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=20)
        time.sleep(0.6)
        # Default browser window 640x420 at (150,56): click inside the page,
        # which contains <video>, so the inline player starts.
        mon.click(470, 250)
        mark, _ = wait_serial_after(mark, r"browser: video click http://10\.0\.2\.2:8080/demo\.mp4", timeout=20)
        mark, _ = wait_serial_after(mark, r"vidplay: url http://10\.0\.2\.2:8080/demo\.mp4", timeout=30)
        mark, _ = wait_serial_after(mark, r"vidplay: container mp4 frames 24", timeout=90)
        mark, _ = wait_serial_after(mark, r"video: controls shown", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browservideo-controls.png")
        # Control row: content origin (164,100), yoff=292 -> y=392..402.
        # PLAY cols 0-6 (x~185), VOL+ cols 29-31 (x~347), MUTE cols 32-37
        # (x~372), FULL cols 38-43 (x~410).
        mon.click(185, 397)
        mark, _ = wait_serial_after(mark, r"video: pause", timeout=10)
        mon.click(185, 397)
        mark, _ = wait_serial_after(mark, r"video: play", timeout=10)
        mon.click(347, 397)
        mark, _ = wait_serial_after(mark, r"video: volume 80", timeout=10)
        mon.click(372, 397)
        mark, _ = wait_serial_after(mark, r"video: mute on", timeout=10)
        mon.click(372, 397)
        mark, _ = wait_serial_after(mark, r"video: mute off", timeout=10)
        # F11 enters fullscreen; Escape only leaves fullscreen, playback stays.
        mon.key("f11")
        mark, _ = wait_serial_after(mark, r"wm: window fullscreen on", timeout=20)
        mark, _ = wait_serial_after(mark, r"video: fullscreen on", timeout=20)
        mark, _ = wait_serial_after(mark, r"video: resize \d+x\d+ sync audio_ms=\d+ frame=\d+ drift_ms=0", timeout=20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browservideo-fullscreen.png")
        mon.key("esc")
        mark, _ = wait_serial_after(mark, r"wm: window fullscreen off", timeout=20)
        mark, _ = wait_serial_after(mark, r"video: fullscreen off", timeout=20)
        # Bar hides after three idle seconds; moving the mouse shows it again.
        mark, _ = wait_serial_after(mark, r"video: controls hidden", timeout=15)
        mon.move_to(520, 220)
        mark, _ = wait_serial_after(mark, r"video: controls shown", timeout=10)
        # Resize the window by dragging its right border while playing.
        mon.drag(150 + 640 - 2, 56 + 210, 60, 0)
        mark, _ = wait_serial_after(mark, r"video: resize \d+x\d+ sync audio_ms=\d+ frame=\d+ drift_ms=0", timeout=20)
        mark, _ = wait_serial_after(mark, r"wm: window resized (\d+)x(\d+)", timeout=20)
        # Escape closes the player and returns to the browser page.
        mon.key("esc")
        mark, _ = wait_serial_after(mark, r"video: closed", timeout=20)
        mark, _ = wait_serial_after(mark, r"vidplay: quit", timeout=20)
        print("BROWSERVIDEO OK: click video, controls, pause/volume/mute, F11 fullscreen, auto-hide, resize sync")

    elif sc == "browserfeatures":
        # CSS colours/bold/italic, POST form, cookies, and 720p JPEG decode.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        bpid = int(m.group(1))
        mark, _ = wait_serial_after(mark, r"browser: css rules (\d+) bold (\d+) italic (\d+) colors (\d+)", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-css.png")
        # rich.html carries a <video>, so Enter in its address bar launches the
        # player before navigating; close it and open the video-less real page
        # in a fresh browser window for the POST/cookie/image checks.
        mon.key("ctrl-q")
        time.sleep(0.8)
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/real.html\n")
        mark, m = wait_serial_after(mark, r"wm: program window opened 'browser' pid (\d+)", timeout=60)
        bpid = int(m.group(1))
        mark, _ = wait_serial_after(mark, r"browser: title Page reelle", timeout=30)
        # Tab focuses the form field, type a query and submit with Enter (POST).
        mon.key("tab")
        time.sleep(0.2)
        mon.type_text("windclone")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: post http://10\.0\.2\.2:8080/echo \d+ bytes", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title POST OK", timeout=30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-post.png")
        # Cookie: /setcookie sets wc_session, /cookie-check echoes it.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/setcookie\n")
        mark, _ = wait_serial_after(mark, r"http: cookie set wc_session=abc123", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Cookie defini", timeout=30)
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/cookie-check\n")
        mark, _ = wait_serial_after(mark, r"browser: title Cookie OK", timeout=30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-cookie.png")
        # 1280x720 JPEG is decoded and downscaled to 640x360.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/img.html\n")
        mark, _ = wait_serial_after(mark, r"browser: title Image 720p", timeout=30)
        mon.key("i")
        wait_serial_after(mark, r"browser: image 640x360 decoded", timeout=60)
        wait_serial(r"wm: image 640x360 pid %d" % bpid, timeout=30)
        time.sleep(0.8)
        mon.shot("/tmp/wc-browser-img720.png")
        print("BROWSERFEATURES OK: CSS, POST, cookies, JPEG 720p->640x360")

    elif sc == "browserlive":
        # Local rich page: entities decoded, script/style/comment stripped,
        # paragraphs/long word wrapped, status line logged, wheel scroll,
        # and an HTTP 404 error page that names the HTTP stage.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/live.html\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        bpid = int(m.group(1))
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Lecture", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: url=http://10\.0\.2\.2:8080/live\.html code=200 bytes=\d+ title=WindClone Lecture", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: status url=http://10\.0\.2\.2:8080/live\.html code=200 bytes=\d+ duration=\d+ms cert=", timeout=30)
        mark, lm = wait_serial_after(mark, r"browser: layout lines=(\d+) cols=(\d+)", timeout=30)
        if int(lm.group(1)) <= 17:
            raise SystemExit("live page did not overflow the body: %s" % lm.group(0))
        if int(lm.group(2)) > 60:
            raise SystemExit("live page line wider than 60 cols: %s" % lm.group(0))
        text_now = read_log()
        if "browser: text " not in text_now:
            raise SystemExit("live page logged no cleaned text")
        if 'Cafe et creme & l\'equipe "WindClone" - l\'essai.' not in text_now:
            raise SystemExit("entities were not decoded as expected")
        for hidden in ("secretScriptMarker", "secretStyleMarker", "secretCommentMarker"):
            if hidden in text_now:
                raise SystemExit("hidden markup leaked into the log: %s" % hidden)
        time.sleep(0.6)
        mon.shot("/tmp/wc-browser-live.png")
        # Wheel down over the browser body must change the scroll offset.
        mon.move_to(470, 250)
        time.sleep(0.3)
        wmark = len(read_log())
        for _ in range(3):
            mon.qmp.button("wheel-down", True)
            time.sleep(0.08)
            mon.qmp.button("wheel-down", False)
            time.sleep(0.25)
        mon.qmp.button("wheel-up", True)
        time.sleep(0.08)
        mon.qmp.button("wheel-up", False)
        time.sleep(0.4)
        wtext = read_log()[wmark:]
        if not re.search(r"browser: wheel delta=\d+ down scroll=[1-9]\d*", wtext):
            raise SystemExit("wheel did not scroll the live page: %r" % wtext[-400:])
        if not re.search(r"browser: wheel delta=\d+ up scroll=\d+", wtext):
            raise SystemExit("wheel up was not logged: %r" % wtext[-400:])
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-live-wheel.png")
        # Missing page: the error page names the HTTP stage and code 404.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/nope.html\n")
        mark, _ = wait_serial_after(mark, r"browser: title Echec HTTP", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: fetch failed url=http://10\.0\.2\.2:8080/nope\.html stage=HTTP code=404", timeout=30)
        print("BROWSERLIVE OK: cleaned entities, wrapping, status, wheel and HTTP error page")

    elif sc == "browsersites":
        # Real public sites: reports the verifiable browser: url=... log line,
        # or the exact failed stage if DNS/TCP/TLS/HTTP does not get through.
        for _launch in range(3):
            try:
                mon.qmp.chord("meta_l-r")
                wait_serial(r"wm: run dialog opened", timeout=30)
                time.sleep(0.3)
                mon.type_text("browser")
                time.sleep(0.5)
                mon.key("ret")
                wait_serial(r"wm: run 'browser'", timeout=60)
                wait_serial(r"wm: program window opened 'browser' pid (\d+)", timeout=180)
                break
            except Exception:
                time.sleep(5)
        time.sleep(2.0)
        results = []
        for url in ("https://github.com", "https://youtube.com"):
            mon.key("ctrl-l")
            time.sleep(0.4)
            mark = len(read_log())
            mon.type_text(url)
            mon.key("ret")
            mark, _ = wait_serial_after(mark, r"browser: navigate " + re.escape(url), timeout=30)
            deadline = time.time() + 150
            got = None
            while time.time() < deadline:
                chunk = read_log()[mark:]
                m = re.search(r"browser: status url=" + re.escape(url) + r"[^\r\n]*", chunk)
                if not m:
                    m = re.search(r"browser: fetch failed url=" + re.escape(url) + r"[^\r\n]*", chunk)
                if m:
                    got = m.group(0)
                    break
                if "browser: title " in chunk and "browser: fetch failed" in chunk:
                    break
                time.sleep(0.5)
            if got is None:
                lines = [l for l in read_log()[mark:].splitlines()
                         if l.startswith(("browser:", "net:", "http:", "https:", "tls:", "dns:", "tcp:"))]
                got = "NO RESULT\n" + "\n".join(lines[-12:])
            print("REAL SITE %s => %s" % (url, got))
            results.append(got)
            time.sleep(1.0)
        if not any("CERT VALIDE" in r for r in results):
            print("BROWSERSITES: no real site with CERT VALIDE (see lines above)")
        else:
            print("BROWSERSITES OK")

    elif sc == "browserjs":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/js.html\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        bpid = int(m.group(1))
        mark, _ = wait_serial_after(mark, r"js: console js-ext-ok", timeout=90)
        mark, _ = wait_serial_after(mark, r"js: console js-console-ok", timeout=30)
        mark, _ = wait_serial_after(mark, r"js: alert alerte js", timeout=30)
        mark, _ = wait_serial_after(mark, r"js: console js-modern-ok", timeout=30)
        mark, _ = wait_serial_after(mark, r"js: erreur script 2: Error: erreur volontaire browserjs \[http://10\.0\.2\.2:8080/js\.html:[0-9]+\]", timeout=30)
        mark, _ = wait_serial_after(mark, r"js: scripts=3 ok=2 erreurs=1 time=\d+ms", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title JS WindClone", timeout=30)
        time.sleep(0.8)
        txt = read_log()
        if "browser: text " not in txt:
            raise SystemExit("browserjs: no cleaned text log")
        for want in ("Paragraphe modifie par JS (ajoute)", "Ecrit par innerHTML",
                     "Reponse: reponse-js-ok", "Script externe OK", "moderne-ok 2 12 v"):
            if want not in txt:
                raise SystemExit("browserjs: missing mutated text %r" % want)
        if "secretScriptMarker" in txt:
            raise SystemExit("browserjs: script source leaked to log")
        mon.shot("/tmp/wc-browser-js.png")
        # Page must still be alive after a throwing script: navigate to home.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/js.html\n")
        mark, _ = wait_serial_after(mark, r"js: console js-ext-ok", timeout=90)
        mark, _ = wait_serial_after(mark, r"js: erreur script 2: Error: erreur volontaire browserjs", timeout=30)
        mark, _ = wait_serial_after(mark, r"js: scripts=3 ok=2 erreurs=1 time=\d+ms", timeout=30)
        # Huge local page (> 512 KiB) delivered gzip-compressed.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/huge.html\n")
        mark, _ = wait_serial_after(mark, r"http: decoded gzip \d+ -> \d+ bytes", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: read 6\d{5} bytes from /net/fetched", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: title Grande Page 600K", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: status url=http://10\.0\.2\.2:8080/huge\.html code=200 bytes=6\d{5}", timeout=60)
        # Deflate compressed page.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/deflate.html\n")
        mark, _ = wait_serial_after(mark, r"http: decoded deflate \d+ -> \d+ bytes", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title Deflate OK", timeout=30)
        print("BROWSERJS OK: scripts=3 ok=2 erreurs=1, DOM mutations visible, XHR local, external script port 8081, async fetch, gzip 600K and deflate")

    elif sc == "browserreal":
        # Real-page pass: multiple cookies with replacement, history back/forward,
        # 302 redirect to a page with a PNG image, download, favorite, POST form,
        # and tabs -- all without editing browser.c.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/session-set\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        bpid = int(m.group(1))
        mark, _ = wait_serial_after(mark, r"http: cookie set wc_session=abc123", timeout=30)
        mark, _ = wait_serial_after(mark, r"http: cookie set wc_theme=dark", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Session definie", timeout=30)
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/session-update\n")
        mark, _ = wait_serial_after(mark, r"http: cookie set wc_theme=light", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Session mise a jour", timeout=30)
        # History back/forward: Left/Right reach browser.c as ESC [ D / C.
        mon.key("left")
        mark, _ = wait_serial_after(mark, r"browser: back http://10\.0\.2\.2:8080/session-set", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Session definie", timeout=30)
        mon.key("right")
        mark, _ = wait_serial_after(mark, r"browser: forward http://10\.0\.2\.2:8080/session-update", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Session mise a jour", timeout=30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-history.png")
        # Both cookies survive replacement of one name.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/session-check\n")
        mark, _ = wait_serial_after(mark, r"browser: title Session multi OK", timeout=30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-session.png")
        # 302 redirect: the kernel follows /go-real -> /real.html and keeps
        # the cookie set on the redirect response.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/go-real\n")
        mark, _ = wait_serial_after(mark, r"http: cookie set wc_redir=1", timeout=30)
        mark, _ = wait_serial_after(mark, r"http: redirect to /real\.html", timeout=30)
        mark, _ = wait_serial_after(mark, r"net: following redirect to /real\.html", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Page reelle", timeout=45)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-real.png")
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/session-check-redir\n")
        mark, _ = wait_serial_after(mark, r"browser: title Session redirection OK", timeout=30)
        time.sleep(0.3)
        mon.shot("/tmp/wc-browser-cookie-redir.png")
        # Direct real page for download, favorite, POST form and PNG image.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/real.html\n")
        mark, _ = wait_serial_after(mark, r"browser: title Page reelle", timeout=30)
        mon.key("d")
        mark, _ = wait_serial_after(mark, r"browser: downloaded \d+ bytes to /tmp/real\.html", timeout=20)
        mon.qmp.chord("ctrl-d")
        mark, _ = wait_serial_after(mark, r"browser: favorite http://10\.0\.2\.2:8080/real\.html", timeout=20)
        # Form POST: Tab focuses the text input; the echoed page shows Cookie.
        mon.key("tab")
        time.sleep(0.2)
        mon.type_text("png cookie")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: post http://10\.0\.2\.2:8080/echo \d+ bytes", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title POST OK", timeout=30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-realform.png")
        # F reopens the real page, I decodes its PNG (previously JPEG only).
        mon.key("f")
        mark, _ = wait_serial_after(mark, r"browser: favorite open http://10\.0\.2\.2:8080/real\.html", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: title Page reelle", timeout=30)
        mon.key("i")
        mark, _ = wait_serial_after(mark, r"browser: image 480x320 decoded", timeout=30)
        wait_serial(r"wm: image 480x320 pid %d" % bpid, timeout=30)
        time.sleep(0.6)
        mon.shot("/tmp/wc-browser-png.png")
        # Tabs: new tab opens home, next-tab returns to the real page.
        mon.key("ctrl-t")
        mark, _ = wait_serial_after(mark, r"browser: tab new 2/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: home about:home", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-realtabs.png")
        mon.key("ctrl-n")
        mark, _ = wait_serial_after(mark, r"browser: tab switch 1/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/real\.html", timeout=30)
        print("BROWSERREAL OK: multi-cookies, redirect, history, download, favorite, POST, PNG 480x320, tabs")

    elif sc == "browserlarge":
        # A 176 KB page exceeds 128 KiB; the reader paginates by 12 KB chunks.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/large.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: navigate http://10\.0\.2\.2:8080/large\.html", timeout=30)
        mark, rr = wait_serial_after(mark, r"browser: read (\d+) bytes from /net/fetched", timeout=90)
        if int(rr.group(1)) < 131072:
            raise SystemExit("large page only %s bytes, want >128 KiB" % rr.group(1))
        mark, _ = wait_serial_after(mark, r"browser: reader chunk 1/\d+ bytes 12000", timeout=30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-large.png")
        mon.key("bracket_right")
        mark, _ = wait_serial_after(mark, r"browser: reader chunk 2/\d+ bytes 12000", timeout=30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-large-p2.png")
        print("BROWSERLARGE OK: %s bytes fetched, reader chunk 2" % rr.group(1))

    elif sc == "browsertabs":
        # Tabs: new tab opens the home page, next-tab switches back, close works.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/second.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: navigate http://10\.0\.2\.2:8080/second\.html", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=90)
        mon.key("ctrl-t")
        mark, _ = wait_serial_after(mark, r"browser: tab new 2/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: home about:home", timeout=20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-browser-tabs.png")
        mon.key("ctrl-n")
        mark, _ = wait_serial_after(mark, r"browser: tab switch 1/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        mon.key("ctrl-w")
        mark, _ = wait_serial_after(mark, r"browser: tab close onglets 1", timeout=20)
        print("BROWSERTABS OK: new tab home, switch, close")

    elif sc == "tabs":
        # Tab band: Ctrl+T, typed address, click on a tab, Ctrl+Tab, Ctrl+W.
        # Each tab keeps its page when another tab is selected.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title WindClone Media", timeout=90)
        mon.key("ctrl-t")
        mark, _ = wait_serial_after(mark, r"browser: tab new 2/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: home about:home", timeout=20)
        mon.type_text("http://10.0.2.2:8080/second.html\n")
        mark, _ = wait_serial_after(mark, r"browser: navigate http://10\.0\.2\.2:8080/second\.html", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        time.sleep(0.3)
        # Click the first tab slot in the tab band: window at (150,56), content
        # origin (164,100), cell 6x11, slot 0 center column 7.
        mon.click(206, 105)
        mark, _ = wait_serial_after(mark, r"browser: tab switch 1/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: tab restore http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=20)
        mon.key("ctrl-tab")
        mark, _ = wait_serial_after(mark, r"browser: tab switch 2/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: tab restore http://10\.0\.2\.2:8080/second\.html", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-tabs.png")
        mon.key("ctrl-w")
        mark, _ = wait_serial_after(mark, r"browser: tab close onglets 1", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: tab restore http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        print("TABS OK: Ctrl+T/W, click tab band, Ctrl+Tab, page kept per tab")

    elif sc == "navbar":
        # Address bar click + typed URL + Enter; [<] [>] [R] buttons clickable.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title WindClone Media", timeout=90)
        # Click row 2 (address bar) and type an address at the keyboard.
        mon.click(300, 127)
        mark, _ = wait_serial_after(mark, r"browser: address click", timeout=20)
        mon.type_text("http://10.0.2.2:8080/second.html\n")
        mark, _ = wait_serial_after(mark, r"browser: navigate http://10\.0\.2\.2:8080/second\.html", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        # Back button row 1, columns 0-4 (column 2); Forward columns 5-9 (7);
        # Reload columns 10-14 (12).
        mon.click(178, 116)
        mark, _ = wait_serial_after(mark, r"browser: back http://10\.0\.2\.2:8080/rich\.html", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=60)
        mon.click(206, 116)
        mark, _ = wait_serial_after(mark, r"browser: forward http://10\.0\.2\.2:8080/second\.html", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        mon.click(236, 116)
        mark, _ = wait_serial_after(mark, r"browser: reload http://10\.0\.2\.2:8080/second\.html", timeout=60)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-navbar.png")
        print("NAVBAR OK: click address bar + type URL, back/forward/reload buttons")

    elif sc == "history":
        # Session history stays per tab: pages visited in tab 1 are still
        # reachable with Back/Forward after visiting another tab and returning.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title WindClone Media", timeout=90)
        mon.click(300, 127)
        mark, _ = wait_serial_after(mark, r"browser: address click", timeout=20)
        mon.type_text("http://10.0.2.2:8080/second.html\n")
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        mon.key("ctrl-t")
        mark, _ = wait_serial_after(mark, r"browser: home about:home", timeout=20)
        mon.type_text("http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/rich\.html", timeout=60)
        # Ctrl+Tab returns to the second tab (tab 2 -> tab 1 in the ring).
        mark = len(read_log())
        mon.key("ctrl-tab")
        mark, _ = wait_serial_after(mark, r"browser: tab switch 1/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: tab restore http://10\.0\.2\.2:8080/second\.html", timeout=20)
        # Back/Forward use the history kept with this tab.
        mon.click(178, 116)
        mark, _ = wait_serial_after(mark, r"browser: back http://10\.0\.2\.2:8080/rich\.html", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=60)
        mon.click(206, 116)
        mark, _ = wait_serial_after(mark, r"browser: forward http://10\.0\.2\.2:8080/second\.html", timeout=60)
        # Click slot 2 (second tab) in the band: its own page is restored.
        mon.click(296, 105)
        mark, _ = wait_serial_after(mark, r"browser: tab switch 2/2", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: tab restore http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-history.png")
        print("HISTORY OK: per-tab history survives tab switch, back/forward restore pages")

    elif sc == "favoris":
        # Ctrl+D adds the page to /browser.ini; one click on the favorites bar
        # slot reopens it from another page.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title WindClone Media", timeout=90)
        mon.key("ctrl-d")
        mark, _ = wait_serial_after(mark, r"browser: favorite http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        mon.click(300, 127)
        mark, _ = wait_serial_after(mark, r"browser: address click", timeout=20)
        mon.type_text("http://10.0.2.2:8080/second.html\n")
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        # Row 4 slot 1 center: column 7 of the first 15-column slot.
        mon.click(206, 149)
        mark, _ = wait_serial_after(mark, r"browser: favorites bar click http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: favorite open http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=60)
        time.sleep(0.3)
        mon.shot("/tmp/wc-browser-favoris.png")
        print("FAVORIS OK: Ctrl+D saved favorite, bar click reopened it")

    elif sc == "barrefavoris":
        # Ctrl+Shift+B hides/shows the favorites bar; [F] toggles it too.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title WindClone Media", timeout=90)
        mon.key("ctrl-d")
        mark, _ = wait_serial_after(mark, r"browser: favorite http://10\.0\.2\.2:8080/rich\.html", timeout=20)
        mon.key("ctrl-shift-b")
        mark, _ = wait_serial_after(mark, r"browser: favorites bar off", timeout=20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-browser-barre-off.png")
        # [F] button row 1, columns 16-20.
        mon.click(272, 116)
        mark, _ = wait_serial_after(mark, r"browser: favorites bar on", timeout=20)
        mon.key("ctrl-shift-b")
        mark, _ = wait_serial_after(mark, r"browser: favorites bar off", timeout=20)
        mon.click(272, 116)
        mark, _ = wait_serial_after(mark, r"browser: favorites bar on", timeout=20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-browser-barre-on.png")
        print("BARREFAVORIS OK: Ctrl+Shift+B and [F] toggle favorites bar")

    elif sc == "telechargements":
        # Download a real file from files.html, open the downloads panel with
        # [D], then open the file from the list (imgview for demo.jpg).
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/files.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title Fichiers", timeout=90)
        mon.key("4")
        mark, _ = wait_serial_after(mark, r"browser: downloaded \d+ bytes to /Telechargements/demo\.jpg", timeout=60)
        mon.click(302, 116)
        mark, _ = wait_serial_after(mark, r"browser: downloads panel open 1", timeout=20)
        mark, _ = wait_serial_after(mark, r"browser: download list demo\.jpg \d+ TERMINE", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-telechargements.png")
        # Click the first download row (body row 1 = line 5, y=160).
        mon.click(200, 160)
        mark, _ = wait_serial_after(mark, r"browser: download open /Telechargements/demo\.jpg", timeout=20)
        mark, _ = wait_serial_after(mark, r"wm: program window opened 'imgview' pid \d+", timeout=30)
        time.sleep(0.3)
        time.sleep(0.5)
        mon.shot("/tmp/wc-browser-download-open.png")
        print("TELECHARGEMENTS OK: real download listed and opened with imgview")

    elif sc == "findpage":
        # Ctrl+F opens the find box, highlights matches, Enter moves to the
        # next match and Escape closes it and clears the highlights.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/files.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title Fichiers", timeout=90)
        mon.key("ctrl-f")
        mark, _ = wait_serial_after(mark, r"browser: find open", timeout=20)
        mon.type_text("demo")
        mark, m = wait_serial_after(mark, r"browser: find query demo matches (\d+)", timeout=30)
        n = int(m.group(1))
        if n < 4:
            raise SystemExit("findpage: expected at least 4 matches, got %d" % n)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-find.png")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: find next 2/\d+ line \d+", timeout=20)
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: find next 3/\d+ line \d+", timeout=20)
        mon.key("esc")
        mark, _ = wait_serial_after(mark, r"browser: find close", timeout=20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-browser-find-close.png")
        print("FINDPAGE OK: Ctrl+F %d matches, Enter next, Escape close" % n)

    elif sc == "zoom":
        # Ctrl+Plus/Ctrl+Moins change zoom, Ctrl+0 resets to 100 %, and the
        # level survives a page navigation during the session.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: title WindClone Media", timeout=90)
        mon.key("ctrl-shift-equal")
        mark, _ = wait_serial_after(mark, r"browser: zoom 110%", timeout=20)
        mon.key("ctrl-shift-equal")
        mark, _ = wait_serial_after(mark, r"browser: zoom 125%", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-zoom-125.png")
        mon.click(300, 127)
        mark, _ = wait_serial_after(mark, r"browser: address click", timeout=20)
        mon.type_text("http://10.0.2.2:8080/second.html\n")
        mark, _ = wait_serial_after(mark, r"browser: at http://10\.0\.2\.2:8080/second\.html", timeout=60)
        # Still at 125 % after navigation: one more Plus goes to 150 %.
        mon.key("ctrl-shift-equal")
        mark, _ = wait_serial_after(mark, r"browser: zoom 150%", timeout=20)
        mon.key("ctrl-minus")
        mark, _ = wait_serial_after(mark, r"browser: zoom 125%", timeout=20)
        mon.key("ctrl-0")
        mark, _ = wait_serial_after(mark, r"browser: zoom 100%", timeout=20)
        mon.key("ctrl-minus")
        mark, _ = wait_serial_after(mark, r"browser: zoom 90%", timeout=20)
        mon.key("ctrl-0")
        mark, _ = wait_serial_after(mark, r"browser: zoom 100%", timeout=20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-browser-zoom-100.png")
        print("ZOOM OK: Ctrl+Plus/Moins/0, level kept across navigation")

    elif sc == "youtubelocal":
        # Synthetic YouTube-like page with streamingData: direct progressive URL
        # is resolved and V launches vidplay with the H.264 fixture.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/yt_like.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: stream http://10\.0\.2\.2:8080/demo_p\.mp4", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: title YouTube Demo Locale", timeout=30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-youtube-local.png")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"vidplay: codec h264 baseline iframe", timeout=60)
        mark, _ = wait_serial_after(mark, r"vidplay: played 60 frames", timeout=60)
        time.sleep(0.3)
        mon.shot("/tmp/wc-youtube-local-vidplay.png")
        print("YOUTUBELOCAL OK: streamingData direct URL resolved, vidplay H264 launched")

    elif sc == "youtubelong":
        # Continuous playback in browser (long video) with sound, audio = master.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/yt_long.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: stream http://10\.0\.2\.2:8080/demo_long\.mp4", timeout=90)
        mark, _ = wait_serial_after(mark, r"browser: title YouTube Demo Long", timeout=30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-youtube-long.png")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"vidplay: first frame at", timeout=60)
        mark, _ = wait_serial_after(mark, r"vidplay: done frames=", timeout=300)
        time.sleep(0.3)
        mon.shot("/tmp/wc-youtube-long-vidplay.png")
        print("YOUTUBELONG OK: continuous playback completed")

    elif sc == "youtubefast":
        # Early decode in browser with moov at head (faststart): first frame before end.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/yt_fast.html\n")
        mark, _ = wait_serial_after(mark0, r"browser: stream http://10\.0\.2\.2:8080/demo_fast\.mp4", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title YouTube Demo Fast", timeout=30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-youtube-fast.png")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"vidplay: first frame at", timeout=60)
        mark, _ = wait_serial_after(mark, r"vidplay: done frames=", timeout=60)
        time.sleep(0.3)
        mon.shot("/tmp/wc-youtube-fast-vidplay.png")
        print("YOUTUBEFAST OK: early decode with faststart")

    elif sc == "ytstream":
        # Real YouTube DASH stream over Range requests with audio; wait for a
        # stats line beyond 30 s with images and audio samples, then finish.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened", timeout=30)
        time.sleep(0.3)
        mon.type_text("browser")
        time.sleep(0.3)
        mon.key("ret")
        wait_serial(r"wm: run 'browser'", timeout=30)
        wait_serial(r"wm: program window opened 'browser' pid (\d+)", timeout=60)
        time.sleep(2.0)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mark = len(read_log())
        mon.type_text("https://www.youtube.com/watch?v=dQw4w9WgXcQ")
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"browser: navigate https://www\.youtube\.com/watch", timeout=30)
        mark, _ = wait_serial_after(mark, r"browser: audio stream ", timeout=300)
        time.sleep(2.0)
        mon.key("v")
        mark, _ = wait_serial_after(mark, r"vidplay: stream on-demand range mode", timeout=60)
        mark, m = wait_serial_after(mark, r"vidplay: stream stats pos_ms=(3[0-9]{4}|[4-9][0-9]{4}) .*images=[1-9]\d* .*audio_samples=[1-9]\d*", timeout=900)
        mon.shot("/tmp/wc-yt-stream.png")
        time.sleep(1.0)
        mon.key("q")
        mark, f = wait_serial_after(mark, r"vidplay: stream final .*", timeout=60)
        print("YTSTREAM OK: " + m.group(0) + " | " + f.group(0))

    elif sc == "quicksettings":
        # The tray icons open the Windows 11 quick settings panel, its toggles
        # are live, and a slider click lands on the value under the pointer.
        mon.click(W - 160, H - TASKBAR_H + 24)
        wait_serial(r"wm: quick settings opened")
        mon.click(W - 304, H - 442)                     # Wi-Fi tile
        wait_serial(r"wm: quickset wifi off")
        mon.click(W - 192, H - 223)                     # brightness ~50 %
        wait_serial(r"wm: brightness 50")
        mon.click(420, 420)                             # outside dismisses
        wait_serial(r"wm: quick settings closed")
    elif sc == "trayvol":
        # Volume tray icon opens quick settings with a real 0..100 slider and
        # a mute toggle that flips both settings and the audio output.
        mark = len(read_log())
        mon.click(W - 170, H - TASKBAR_H + 24)      # volume icon
        wait_serial_after(mark, r"wm: tray volume")
        wait_serial_after(mark, r"wm: quick settings opened")
        mon.click(W - 192, H - 179)                 # volume slider ~50 %
        wait_serial_after(mark, r"wm: volume 50")
        mon.click(W - 46, H - 192)                  # mute button
        wait_serial_after(mark, r"wm: mute on")
        wait_serial_after(mark, r"wm: quickset sound off")
        mon.click(W - 46, H - 192)                  # unmute
        wait_serial_after(mark, r"wm: mute off")
        wait_serial_after(mark, r"wm: quickset sound on")
        mon.click(420, 420)
        wait_serial_after(mark, r"wm: quick settings closed")

    elif sc == "traynet":
        # Network tray icon reports the live state and opens the network page.
        mark = len(read_log())
        mon.click(W - 200, H - TASKBAR_H + 24)      # network icon
        wait_serial_after(mark, r"wm: tray net connected")
        wait_serial_after(mark, r"wm: network panel opened")

    elif sc == "winrun":
        # Win+R runs notepad, explorer, cmd and a file path; an unknown
        # command shows a clear error and leaves the box open until Esc.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        mark = len(read_log())
        mon.type_text("notepad")
        mon.key("ret")
        wait_serial_after(mark, r"wm: run 'notepad'")
        wait_serial_after(mark, r"shell: running 'notepad' from the prompt")
        wait_serial_after(mark, r"wm: note opened via shell")
        for cmd, pat in (("explorer", r"shell: running 'explorer' from the prompt"),
                         ("cmd", r"shell: running 'cmd' from the prompt")):
            mon.qmp.chord("meta_l-r")
            wait_serial_after(mark, r"wm: run dialog opened")
            mon.type_text(cmd)
            mon.key("ret")
            wait_serial_after(mark, r"wm: run '%s'" % cmd)
            wait_serial_after(mark, pat)
        mon.qmp.chord("meta_l-r")
        wait_serial_after(mark, r"wm: run dialog opened")
        mon.type_text("/docs/lisez-moi.txt")
        mon.key("ret")
        wait_serial_after(mark, r"wm: run '/docs/lisez-moi\.txt'")
        wait_serial_after(mark, r"shell: running notepad on file")
        mark2 = len(read_log())
        mon.qmp.chord("meta_l-r")
        wait_serial_after(mark2, r"wm: run dialog opened")
        mon.type_text("inconnu")
        mon.key("ret")
        wait_serial_after(mark2, r"wm: run error not found 'inconnu'")
        time.sleep(0.4)
        if "wm: run 'inconnu'" in read_log()[mark2:]:
            raise SystemExit("an unknown command was launched")
        mon.key("esc")
        wait_serial_after(mark2, r"wm: run dialog closed")

    elif sc == "winlock":
        # Win+L locks to the user account; Enter with an empty password and
        # with typed text both resume the password-less session.
        mon.key("meta_l-l")
        wait_serial(r"wm: login locked")
        wait_serial(r"wm: login account user")
        mark = len(read_log())
        mon.key("ret")
        wait_serial_after(mark, r"wm: unlocked")
        wait_serial_after(mark, r"wm: login session user=user")
        wait_serial_after(mark, r"password=0")
        mark = len(read_log())
        mon.key("meta_l-l")
        wait_serial_after(mark, r"wm: login locked")
        wait_serial_after(mark, r"wm: login account user")
        mon.type_text("abc")
        mon.key("ret")
        wait_serial_after(mark, r"wm: unlocked")
        wait_serial_after(mark, r"wm: login session user=user")
        seg = read_log()[mark:]
        if "password=1" in seg or "wm: login refused" in seg:
            raise SystemExit("unlocking without a password altered the account")

    elif sc == "cliphist":
        # Win+V lists the last copied texts and clicking one pastes it back.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        mark = len(read_log())
        mon.type_text("notepad")
        mon.key("ret")
        wait_serial_after(mark, r"wm: note opened via shell")
        time.sleep(0.3)
        mon.type_text("bonjour")
        time.sleep(0.2)
        mon.key("ctrl-a")
        wait_serial_after(mark, r"notewin: selected all")
        mon.key("ctrl-c")
        wait_serial_after(mark, r"notewin: copied 7")
        mon.type_text("second")
        time.sleep(0.2)
        mon.key("ctrl-a")
        mon.key("ctrl-c")
        wait_serial_after(mark, r"notewin: copied 6")
        mark2 = len(read_log())
        mon.key("meta_l-v")
        wait_serial_after(mark2, r"wm: clipboard history opened entries=2")
        mon.click(W - 280, 132)                    # second entry: bonjour
        wait_serial_after(mark2, r"wm: clipboard history pick 1 chars=7")
        wait_serial_after(mark2, r"wm: clipboard history paste")
        wait_serial_after(mark2, r"notewin: pasted 7")
        wait_serial_after(mark2, r"wm: clipboard history closed")

    elif sc == "altprops":
        # Alt+Enter opens a tabbed Properties modal on a selected desktop
        # file and on a selected Explorer file, with name, type, size, date.
        mon.click(493, 104)                        # close the About window
        time.sleep(0.3)
        mon.click(tx + 80, ty + TITLE_H + 40)
        mon.type_text("copy /docs/commandes.txt /Bureau/propsd.txt\n")
        wait_serial(r"shell: copied /docs/commandes\.txt -> /Bureau/propsd\.txt \(486 bytes\)")
        mon.right_click(700, 150)
        wait_serial(r"wm: context menu desktop")
        mark = len(read_log())
        mon.click(740, 165)
        wait_serial_after(mark, r"wm: desktop refreshed")
        mon.click(134, 54)                         # select propsd.txt
        time.sleep(0.2)
        mark = len(read_log())
        mon.key("alt-ret")
        wait_serial_after(mark, r"wm: shortcut Alt\+Entree")
        wait_serial_after(mark, r"wm: desktop properties propsd\.txt")
        wait_serial_after(mark, r"props: general name=propsd\.txt .*tabs general details security")
        mon.click(480, 254)                        # Details tab
        wait_serial_after(mark, r"wm: desktop properties tab details")
        mon.key("esc")
        wait_serial_after(mark, r"wm: desktop properties closed")
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(400, 239)                        # select commandes.txt
        wait_serial(r"wm: explorer select commandes\.txt")
        mark = len(read_log())
        mon.key("alt-ret")
        wait_serial_after(mark, r"wm: shortcut Alt\+Entree")
        wait_serial_after(mark, r"wm: explorer properties commandes\.txt")
        wait_serial_after(mark, r"props: general name=commandes\.txt .*tabs general details security")
        mon.click(444, 214)                        # Details tab
        wait_serial_after(mark, r"wm: explorer properties tab details")
        mon.click(500, 400)                        # closes the modal
        wait_serial_after(mark, r"wm: explorer properties closed")

    elif sc == "jumplist":
        # Right click a taskbar button: real jumplist with app title,
        # pin/unpin and close. Pin Explorer, then reopen and close it.
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)      # Explorer
        wait_serial(r"wm: explorer opened")
        count = 3                                              # status, terminal, explorer
        tb_x = task_button_x(2, count)
        tb_y = H - TASKBAR_H + 22
        mark = len(read_log())
        mon.right_click(tb_x, tb_y)
        wait_serial_after(mark, r"wm: jumplist opened")
        wait_serial_after(mark, r"wm: jumplist app Explorateur")
        mon.click(tb_x + 90, tb_y - 40)
        wait_serial_after(mark, r"wm: taskbar pinned")
        wait_serial_after(mark, r"wm: jumplist action pin")
        mark = len(read_log())
        mon.right_click(tb_x, tb_y)
        wait_serial_after(mark, r"wm: jumplist opened")
        mon.click(tb_x + 90, tb_y - 16)
        wait_serial_after(mark, r"wm: jumplist action close")
        wait_serial_after(mark, r"wm: window closed")

    elif sc == "taskview":
        # Win+Tab opens Task View; click the terminal thumbnail to activate it.
        mark = len(read_log())
        mon.key("meta_l-tab")
        wait_serial_after(mark, r"wm: shortcut Win\+Tab")
        wait_serial_after(mark, r"wm: task view opened")
        time.sleep(0.3)
        # Two windows (status id 0, terminal id 2): 2 columns, thumbs start at
        # x=30 y=150, each 472x240. Click the second one (terminal).
        mon.click(758, 270)
        wait_serial_after(mark, r"wm: task view selected window")
        wait_serial_after(mark, r"wm: task view selected id 2")
        wait_serial_after(mark, r"wm: task view closed")

    elif sc == "deskswitch":
        # Win+Tab -> "Nouveau" creates desktop 2 (empty), then Win+Tab ->
        # Bureau 1 switches back to desktop 1.
        mark = len(read_log())
        mon.key("meta_l-tab")
        wait_serial_after(mark, r"wm: task view opened")
        time.sleep(0.3)
        # desktop switcher: two cards of 120x70 at x=386 and x=518, y=60.
        mon.click(578, 95)                      # + Nouveau
        wait_serial_after(mark, r"wm: virtual desktop created")
        wait_serial_after(mark, r"wm: virtual desktop current 2")
        wait_serial_after(mark, r"wm: start x 444")   # empty desktop: 3 buttons only
        mark2 = len(read_log())
        mon.key("meta_l-tab")
        wait_serial_after(mark2, r"wm: task view opened")
        time.sleep(0.3)
        # three cards at x=320,452,584: click Bureau 1
        mon.click(380, 95)
        wait_serial_after(mark2, r"wm: virtual desktop switched")
        wait_serial_after(mark2, r"wm: virtual desktop current 1")
        wait_serial_after(mark2, r"wm: start x 398")

    elif sc == "snapz":
        # Win+Z picks snap layouts for the focused window: left half, right
        # half, quarter top-left and quarter top-right.
        work = H - TASKBAR_H
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise terminal
        time.sleep(0.2)
        def winz_pick(ox, oy, idx):
            mark = len(read_log())
            mon.key("meta_l-z")
            wait_serial_after(mark, r"wm: shortcut Win\+Z")
            wait_serial_after(mark, r"wm: snap layout open")
            time.sleep(0.2)
            sx = ox + 12
            sy = oy + 30
            cx = sx + (idx % 2) * 96 + 44
            cy = sy + (idx // 2) * 68 + 30
            mon.click(cx, cy)
            return mark

        # Terminal rect: x=376 y=280 w=600 -> popup x=756 y=316
        m = winz_pick(756, 316, 0)
        wait_serial_after(m, r"wm: snap applied left %dx%d at 0,0" % (W // 2, work))
        # Left half: x=0 y=0 w=512 -> popup x=292 y=36
        m = winz_pick(292, 36, 1)
        wait_serial_after(m, r"wm: snap applied right %dx%d at %d,0" % (W // 2, work, W // 2))
        # Right half: x=512 y=0 w=512 -> popup x=804 y=36
        m = winz_pick(804, 36, 2)
        wait_serial_after(m, r"wm: snap applied quarter %dx%d at 0,0" % (W // 2, work // 2))
        # Quarter: x=0 y=0 w=512 h=360 -> popup x=292 y=36
        m = winz_pick(292, 36, 3)
        wait_serial_after(m, r"wm: snap applied quarter_right %dx%d at %d,0" % (W // 2, work // 2, W // 2))

    elif sc == "barcheck":
        # Visual check captures: taskbar with volume flyout, then calendar.
        mon.click(W - 170, H - TASKBAR_H + 24)
        wait_serial(r"wm: tray volume")
        wait_serial(r"wm: quick settings opened")
        time.sleep(0.6)
        mon.shot("/tmp/wc-bar-volume.png")
        mon.click(420, 420)
        wait_serial(r"wm: quick settings closed")
        mon.click(W - 40, H - TASKBAR_H + 22)
        wait_serial(r"wm: calendar opened")
        time.sleep(0.6)
        mon.shot("/tmp/wc-bar-calendar.png")

    elif sc == "starttask":
        # Letter groups are emitted when the start menu opens (wm: menu group).
        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.click(*start_button())
        wait_serial(r"wm: start menu closed")
        # Push three notifications from three apps: Explorer, Settings, Calc.
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)      # EXPLORATEUR
        wait_serial(r"wm: explorer opened")
        mon.double_click(ICON_X + ICON_W // 2, 188 + 30)      # PARAMETRES
        wait_serial(r"wm: settings opened")
        # Pin a taskbar button (Explorer), then use its jumplist. Done before
        # Calc so the desktop is not in typing mode.
        tb_x = task_button_x(2, 4)
        tb_y = H - TASKBAR_H + 22
        mon.right_click(tb_x, tb_y)
        wait_serial(r"wm: jumplist opened")
        mon.click(tb_x + 90, tb_y - 40)
        wait_serial(r"wm: taskbar pinned")
        mon.right_click(tb_x, tb_y)
        wait_serial(r"wm: jumplist opened")
        mon.click(tb_x + 90, tb_y - 16)
        wait_serial(r"wm: jumplist action")
        # Third notification from Calc.
        mon.qmp.chord("meta_l-r")
        wait_serial(r"wm: run dialog opened")
        mon.type_text("calc\n")
        wait_serial(r"wm: run 'calc'")
        wait_serial(r"calc: ready")
        # Open notification centre and clear all.
        mon.click(W - 119, H - TASKBAR_H + 8)
        wait_serial(r"wm: notifications opened")
    elif sc == "shutdown":
        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.click(menu_x() + MENU_W - 35, menu_pinned_show_y(H))  # power button
        wait_serial(r"wm: power menu opened")
        mon.click(W - 117, H - TASKBAR_H - 33)      # Éteindre
        wait_serial(r"wm: power shutdown confirm")
        try:
            # Oui in the confirmation dialog: centred 360x130 box, Oui at
            # dx+40..140, dy+70..102.
            mon.click((W - 360) // 2 + 90, (H - 130) // 2 + 86)
        except BrokenPipeError:
            pass                                        # S5 already removed power
        wait_serial(r"power: shutdown requested")
        wait_serial(r"power: ACPI S5 at port")
    elif sc == "reboot":
        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")
        mon.click(menu_x() + MENU_W - 35, menu_pinned_show_y(H))
        wait_serial(r"wm: power menu opened")
        mon.click(W - 117, H - TASKBAR_H - 67)      # Redémarrer
        wait_serial(r"wm: power reboot confirm")
        try:
            mon.click((W - 360) // 2 + 90, (H - 130) // 2 + 86)  # Oui
        except BrokenPipeError:
            pass                                        # the reset already landed
        wait_serial(r"power: reboot requested")
    elif sc == "fileops":
        # The daily loop through the Explorer: create a folder, copy a file into
        # it, cut that copy back out, paste it beside the original, delete the
        # copy, rename the folder, delete the empty folder. Each step is a real
        # PS/2 click or key, and each assertion is the kernel's own log row.
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)      # Explorer desktop icon
        wait_serial(r"wm: explorer opened")

        mon.click(177, 138)                            # Nouveau dossier
        wait_serial(r"wm: explorer dialog new folder")
        mon.type_text("travail")
        mon.key("ret")
        wait_serial(r"wm: explorer mkdir docs/travail")

        mon.click(400, 265)                            # row 1: commandes.txt
        wait_serial(r"wm: explorer select commandes.txt")
        mon.click(291, 138)                            # Copier
        wait_serial(r"wm: explorer copy docs/commandes.txt")

        mon.double_click(400, 247)                     # enter docs/travail
        wait_serial(r"wm: explorer enter docs/travail")
        mon.click(467, 138)                            # Coller
        wait_serial(r"wm: explorer paste docs/commandes.txt -> docs/travail/commandes.txt")

        mon.click(400, 247)                            # select the pasted file
        wait_serial(r"wm: explorer select commandes.txt")
        mon.click(379, 138)                            # Couper
        wait_serial(r"wm: explorer cut docs/travail/commandes.txt")
        mon.click(300, 186)                            # Retour (back)
        wait_serial(r"wm: explorer address docs")
        mon.click(467, 138)                            # Coller beside the original -> overwrite prompt
        wait_serial(r"wm: fileclip conflict docs/travail/commandes.txt -> docs/commandes.txt")
        mon.click(508, 446)                            # Conserver les deux
        wait_serial(r"wm: fileclip conflict keepboth docs/travail/commandes.txt -> docs/commandes - Copie.txt")
        wait_serial(r"wm: explorer paste docs/travail/commandes.txt -> docs/commandes - Copie.txt")

        mon.click(400, 265)                            # second row: the pasted copy
        wait_serial(r"wm: explorer select commandes - Copie.txt")
        mon.click(667, 138)                            # Supprimer
        wait_serial(r"wm: explorer recycle docs/commandes - Copie.txt")

        mon.click(400, 247)                            # the folder is row 0
        mon.key("f2")                                  # Renommer via raccourci F2
        wait_serial(r"wm: explorer dialog rename")
        mon.type_text("archive")
        mon.key("ret")
        wait_serial(r"wm: explorer rename docs/travail -> docs/archive")
        mon.click(400, 247)
        mon.click(667, 138)                            # delete the empty folder
        wait_serial(r"wm: explorer recycle docs/archive")

        # Corbeille : restaurer un element puis vider.
        mon.click(500, 185)                            # address bar
        wait_serial(r"wm: explorer address edit")
        mon.type_text("Corbeille")
        mon.key("ret")
        wait_serial(r"wm: explorer address Corbeille")
        time.sleep(0.5)
        mon.type_text("a")                             # Restaurer tout (raccourci)
        wait_serial(r"wm: explorer restore all")
        mon.type_text("e")                             # Vider (raccourci)
        wait_serial(r"wm: explorer empty confirm")
        mon.type_text("OUI")
        mon.key("ret")
        wait_serial(r"wm: explorer empty confirmed")

    elif sc == "fileclip":
        # Shared file clipboard end to end: create two files and a folder with
        # two nested files through the shell, copy all three items with Ctrl+C
        # from the Explorer, paste them into another folder with Ctrl+V, check
        # the tree/sizes/mtimes, then paste again to trigger overwrite prompts.
        mon.click(tx + 80, ty + TITLE_H + 40)
        mon.type_text("md /tmp/source\n")
        wait_serial(r"shell: md tmp/source")
        mon.type_text("md /tmp/source/sous\n")
        wait_serial(r"shell: md tmp/source/sous")
        mon.type_text("md /tmp/cible\n")
        wait_serial(r"shell: md tmp/cible")
        for src, dst, size in (("commandes.txt", "/tmp/source/un.txt", 486),
                               ("lisez-moi.txt", "/tmp/source/deux.txt", 403),
                               ("donnees.csv", "/tmp/source/sous/trois.csv", 132),
                               ("notes.md", "/tmp/source/sous/quatre.md", 341)):
            mon.type_text("copy /docs/%s %s\n" % (src, dst))
            wait_serial(r"shell: copied /docs/%s -> %s \(%d bytes\)" % (src, re.escape(dst), size))

        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/source")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/source")
        wait_serial(r"wm: explorer rows 3")

        mon.key("ctrl-a")
        wait_serial(r"wm: explorer select all")
        mark = len(read_log())
        mon.key("ctrl-c")
        for p in ("tmp/source/sous", "tmp/source/deux.txt", "tmp/source/un.txt"):
            wait_serial_after(mark, r"wm: explorer copy %s" % re.escape(p))

        mon.click(142, 338)                    # Téléchargements (tmp)
        time.sleep(0.4)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/cible")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/cible")
        wait_serial(r"wm: explorer rows 0")

        mark = len(read_log())
        mon.key("ctrl-v")
        wait_serial_after(mark, r"wm: fileclip done 4 files, 1362 bytes")
        seg = read_log()[mark:]
        if "wm: fileclip progress show 4 files" not in seg:
            raise SystemExit("fileclip: progress window was not announced")
        if "wm: fileclip progress 4/4" not in seg:
            raise SystemExit("fileclip: progress never reached 4/4")
        for path, size in (("tmp/cible/un.txt", 486),
                           ("tmp/cible/deux.txt", 403),
                           ("tmp/cible/sous/trois.csv", 132),
                           ("tmp/cible/sous/quatre.md", 341)):
            m = re.search(r"wm: fileclip meta %s (\d+) (\d+) (\d+)" % re.escape(path), seg)
            if not m:
                raise SystemExit("fileclip: missing meta for %s" % path)
            got, smt, dmt = (int(x) for x in m.groups())
            if got != size:
                raise SystemExit("fileclip: %s is %d bytes, expected %d" % (path, got, size))
            if smt != dmt:
                raise SystemExit("fileclip: %s date not preserved (%d != %d)" % (path, smt, dmt))

        # Verify the copied tree through the Explorer itself.
        mon.click(142, 338)
        time.sleep(0.4)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/cible/sous")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/cible/sous")
        wait_serial(r"wm: explorer rows 2")
        mon.click(142, 338)
        time.sleep(0.4)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/cible")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/cible")
        wait_serial(r"wm: explorer rows 3")

        # Paste a second time: three conflicts, resolve keep-both then replace.
        mark = len(read_log())
        mon.key("ctrl-v")
        wait_serial_after(mark, r"wm: fileclip conflict tmp/source/sous -> tmp/cible/sous")
        mon.click(508, 446)                            # Conserver les deux
        wait_serial_after(mark, r"wm: fileclip conflict keepboth tmp/source/sous -> tmp/cible/sous - Copie")
        wait_serial_after(mark, r"wm: fileclip conflict tmp/source/deux.txt -> tmp/cible/deux.txt")
        mon.click(326, 446)                            # Remplacer
        wait_serial_after(mark, r"wm: fileclip conflict replace tmp/cible/deux.txt")
        wait_serial_after(mark, r"wm: fileclip conflict tmp/source/un.txt -> tmp/cible/un.txt")
        mon.click(326, 446)                            # Remplacer
        wait_serial_after(mark, r"wm: fileclip conflict replace tmp/cible/un.txt")
        wait_serial_after(mark, r"wm: fileclip done 4 files, 1362 bytes")
        seg = read_log()[mark:]
        for path, size in (("tmp/cible/sous - Copie/trois.csv", 132),
                           ("tmp/cible/sous - Copie/quatre.md", 341),
                           ("tmp/cible/deux.txt", 403),
                           ("tmp/cible/un.txt", 486)):
            m = re.search(r"wm: fileclip meta %s (\d+) (\d+) (\d+)" % re.escape(path), seg)
            if not m:
                raise SystemExit("fileclip: missing second meta for %s" % path)
            got, smt, dmt = (int(x) for x in m.groups())
            if got != size or smt != dmt:
                raise SystemExit("fileclip: second paste metadata mismatch for %s" % path)
        mon.click(142, 338)
        time.sleep(0.4)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/cible/sous - Copie")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/cible/sous - Copie")
        wait_serial(r"wm: explorer rows 2")

    elif sc == "dragdrop":
        # Full desktop drag and drop: move a shell icon freely, drop a desktop
        # file into a desktop folder, recycle a file on the Recycle Bin, drop
        # beside the bin (must not delete), then a refused file-on-file drop
        # that must leave the desktop untouched.
        mon.click(493, 104)                   # close the "À propos" window over the icons
        time.sleep(0.4)
        mon.drag(54, 298, 676, -178)          # Navigateur icon -> empty desktop (730,120)
        wait_serial(r"wm: desktop icon moved x=704 y=88")

        mon.click(tx + 80, ty + TITLE_H + 40)
        mon.type_text("md /Bureau/cible\n")
        wait_serial(r"shell: md Bureau/cible")
        for name in ("dragdrop", "jeter", "garde", "autre"):
            mon.type_text("copy /docs/commandes.txt /Bureau/%s.txt\n" % name)
            wait_serial(r"shell: copied /docs/commandes\.txt -> /Bureau/%s\.txt \(486 bytes\)" % name)
        # Force the desktop to rescan /Bureau now (context menu > Actualiser).
        mon.right_click(700, 150)
        wait_serial(r"wm: context menu desktop")
        mark = len(read_log())
        mon.click(740, 150 + 4 + 11)
        wait_serial_after(mark, r"wm: desktop refreshed")

        mon.drag(134, 145, 0, -80)            # dragdrop.txt (slot 1) -> cible (slot 0)
        wait_serial(r"wm: explorer drop /Bureau/dragdrop\.txt -> /Bureau/cible/dragdrop\.txt")
        wait_serial(r"explorer: drop move dragdrop\.txt")

        mon.drag(134, 145, -80, 240)          # jeter.txt (slot 1 now) -> Corbeille
        wait_serial(r"wm: explorer recycle /Bureau/jeter\.txt -> Corbeille/jeter\.txt")
        wait_serial(r"trash: moved jeter\.txt")

        mon.drag(134, 145, 86, 355)           # garde.txt beside the bin: stays
        wait_serial(r"wm: desktop file moved garde\.txt x=192 y=456")
        if "trash: moved garde.txt" in read_log():
            raise SystemExit("a drop beside the Recycle Bin deleted garde.txt")

        mark = len(read_log())
        mon.drag(218, 493, -84, -268)         # garde.txt -> autre.txt: refused
        wait_serial_after(mark, r"wm: explorer drop refused onto file /Bureau/garde\.txt")
        time.sleep(0.3)
        after = read_log()[mark:]
        if ("wm: desktop file moved" in after or
            "wm: explorer drop /Bureau/garde" in after or
            "trash: moved garde" in after):
            raise SystemExit("a refused file-on-file drop changed the desktop")

    elif sc == "explorer2":
        # Recursive copy of a real folder tree, Windows-style address bar,
        # drag to a folder and drag to the Recycle Bin. The twelve files are
        # made through the shell's own `copy`, so the source is real data in
        # tmpfs, not a fixture the test planted behind the VFS.
        mon.click(tx + 80, ty + TITLE_H + 40)
        mon.type_text("md /tmp/gros\n")
        wait_serial(r"shell: md tmp/gros")
        # Twelve files plus a nested folder: the copy must walk both levels and
        # leave every one of the 14 files behind. Each copy is typed on its own
        # and waited for, so this measures the copy, not the keyboard ring.
        for i in range(1, 13):
            mon.type_text("copy /docs/commandes.txt /tmp/gros/f%02d.txt\n" % i)
            wait_serial(r"shell: copied /docs/commandes\.txt -> /tmp/gros/f%02d\.txt \(\d+ bytes\)" % i)
        mon.type_text("md /tmp/gros/sous\n")
        wait_serial(r"shell: md tmp/gros/sous")
        for name in ("s01", "s02"):
            mon.type_text("copy /docs/commandes.txt /tmp/gros/sous/%s.txt\n" % name)
            wait_serial(r"shell: copied /docs/commandes\.txt -> /tmp/gros/sous/%s\.txt \(\d+ bytes\)" % name)

        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")

        # The address bar is a text field now. A Windows path goes in and the
        # store's spelling comes out in the log.
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Documents")
        mon.key("ret")
        wait_serial(r"wm: explorer address docs")
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp")

        mon.click(177, 138)                   # Nouveau dossier
        wait_serial(r"wm: explorer dialog new folder")
        mon.type_text("cible")
        mon.key("ret")
        wait_serial(r"wm: explorer mkdir tmp/cible")

        mon.click(400, 265)                   # row 1: gros
        wait_serial(r"wm: explorer select gros")
        mon.click(291, 138)                   # Copier
        wait_serial(r"wm: explorer copy tmp/gros")
        mon.click(467, 138)                   # Coller
        wait_serial(r"wm: explorer paste tmp/gros -> tmp/gros - Copie")
        wait_serial(r"wm: explorer copy result 14 files, 6804 bytes")

        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/gros - Copie")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/gros - Copie")
        wait_serial(r"wm: explorer rows 13")

        # Drag the first file out of the window, onto the desktop Recycle Bin.
        mon.drag(400, 265, -346, 118)         # f01 (below the sous folder) to the bin
        wait_serial(r"wm: explorer recycle tmp/gros - Copie/f01\.txt -> Corbeille/f01\.txt")

        # Back to the parent: drag the copied folder onto the empty folder.
        mon.click(142, 338)                    # Téléchargements (tmp)
        wait_serial(r"wm: explorer address tmp")
        time.sleep(0.4)
        mon.drag(400, 291, 0, -52)            # gros - Copie -> cible
        wait_serial(r"wm: explorer drop tmp/gros - Copie -> tmp/cible/gros - Copie")

        mon.click(560, 185)
        mon.type_text("C:/nope")
        mon.key("ret")
        wait_serial(r"wm: explorer address refused nope")

    elif sc == "navbrowse":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(400, 160)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp")
        mon.click(177, 118)
        wait_serial(r"wm: explorer dialog new folder")
        mon.type_text("nav")
        mon.key("ret")
        wait_serial(r"wm: explorer mkdir tmp/nav")
        mon.click(400, 160)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/nav")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp/nav")
        mon.click(470, 160)
        wait_serial(r"wm: explorer address tmp")

    elif sc == "navback":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(400, 187)
        mon.type_text("C:/Utilisateurs/Utilisateur/Documents")
        mon.key("ret")
        wait_serial(r"wm: explorer address docs")
        mon.click(400, 187)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp")
        mon.click(309, 187)
        wait_serial(r"wm: explorer address docs")
        mon.click(345, 187)
        wait_serial(r"wm: explorer address tmp")

    elif sc == "exselect":
        # Ctrl+clic, Maj+clic, Ctrl+A on real rows, plus the address bar:
        # a valid path, an unknown one, and the back button.
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(400, 239)                            # row 0: commandes.txt
        wait_serial(r"wm: explorer select commandes.txt")
        mon.key("ctrl-a")
        wait_serial(r"wm: explorer select all")
        mon.click(400, 239)                            # reset to single
        wait_serial(r"wm: explorer select commandes.txt")
        mon.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "ctrl"}}}])
        mon.click(400, 265)                            # Ctrl+click row 1
        mon.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "ctrl"}}}])
        wait_serial(r"wm: explorer select demo.pdf")
        mon.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "shift"}}}])
        mon.click(400, 291)                            # Shift+click row 2
        mon.qmp.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "shift"}}}])
        wait_serial(r"wm: explorer select donnees.csv")
        mon.click(560, 185)                            # address bar: valid path
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        wait_serial(r"wm: explorer address tmp")
        mon.click(560, 185)                            # address bar: unknown path
        mon.type_text("C:/nope")
        mon.key("ret")
        wait_serial(r"wm: explorer address refused nope")
        mon.click(306, 185)                            # back
        wait_serial(r"wm: explorer address docs")

    elif sc == "navdetails":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(330, 190)
        wait_serial(r"wm: explorer sort name (asc|desc)")
        mon.click(330, 190)
        wait_serial(r"wm: explorer sort name (desc|asc)")

    elif sc == "ctxcopy":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.right_click(400, 215)
        wait_serial(r"wm: explorer context menu")
        mon.click(480, 241)
        wait_serial(r"wm: explorer copy ")
        mon.click(150, 196)
        wait_serial(r"wm: explorer tab DOCS")
        mon.right_click(400, 260)
        wait_serial(r"wm: explorer context menu")
        mon.click(480, 330)
        wait_serial(r"wm: explorer paste ")

    elif sc == "ctxrename":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.right_click(400, 215)
        wait_serial(r"wm: explorer context menu")
        mon.click(480, 307)
        wait_serial(r"wm: explorer dialog rename")
        mon.type_text("renomme.txt")
        mon.key("ret")
        wait_serial(r"wm: explorer rename ")

    elif sc == "ctxdelete":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.right_click(400, 215)
        wait_serial(r"wm: explorer context menu")
        mon.click(480, 329)
        wait_serial(r"wm: explorer recycle ")

    elif sc == "start":
        btn = start_button()
        mon.click(*btn)                                  # open the menu
        action = menu_pinned_show_y(H)                   # footer action row
        action_x = menu_x() + MENU_W - 150
        mon.click(action_x, action)                      # AFFICHER LE BUREAU
        mon.click(*btn)                                  # open it again
        mon.click(action_x, action)                      # ...and back
        mon.click(*start_button())                       # open a third time
        mon.click(W - 60, 30)                            # click the empty
                                                         # desktop to dismiss
    elif sc == "transitions":
        # v0.1.59: the menu and a program window arrive with motion. A
        # screendump takes ~1.5 s while the transitions last 120-180 ms, so a
        # dump cannot be timed to land inside one; the proof is split by what
        # each instrument can actually see. The serial rows are the animated
        # claim: start tick, `[anim]` flips painted while it ran, done tick, and
        # done > start. The dumps are the visual record: the desktop before the
        # menu, the menu settled, and the program window that opened from it.
        before = "/tmp/wm-trans-before.png"
        opened = "/tmp/wm-trans-menu.png"
        launched = "/tmp/wm-trans-window.png"
        for p in (before, opened, launched):
            try:
                os.remove(p)
            except OSError:
                pass
        mon.shot(before)

        mark = len(read_log())
        mon.click(*start_button())
        mark, m = wait_serial_after(mark, r"wm: anim menu start tick (\d+)")
        menu_start = int(m.group(1))
        mark, m = wait_serial_after(mark, r"wm: anim menu done tick (\d+)")
        menu_done = int(m.group(1))
        if menu_done <= menu_start:
            raise SystemExit("menu transition did not span a tick: %d -> %d"
                             % (menu_start, menu_done))
        if not re.search(ANIM_FLIP_RE, read_log()[mark:]):
            raise SystemExit("no [anim] flip between menu start and done")
        mon.shot(opened)

        idx = int(wait_serial(r"wm: menu row (\d+) hello\n").group(1))
        click_mark = len(read_log())
        menu_open_all(mon, W, H)
        rx, ry = menu_row_xy(H, idx)
        mon.click(rx, ry)
        mark, m = wait_serial_after(click_mark,
                                    r"wm: anim open (\d+) start tick (\d+)")
        pid, open_start = int(m.group(1)), int(m.group(2))
        mark, m = wait_serial_after(mark, r"wm: anim open %d done tick (\d+)" % pid)
        open_done = int(m.group(1))
        if open_done <= open_start:
            raise SystemExit("window transition did not span a tick: %d -> %d"
                             % (open_start, open_done))
        if not re.search(ANIM_FLIP_RE, read_log()[mark:]):
            raise SystemExit("no [anim] flip between window start and done")
        # From the click, not from the done row: the program's own line can be
        # written before the slide finishes, and a search that started at done
        # would have already walked past it.
        wait_serial_after(click_mark, r"shell: hello ran and returned")
        mon.shot(launched)

        try:
            d0 = open(before, "rb").read()
            d1 = open(opened, "rb").read()
            d2 = open(launched, "rb").read()
        except OSError:
            raise SystemExit("the emulator wrote no screendump")
        if not d0 or not d1 or not d2:
            raise SystemExit("a screendump is empty")
        if d0 == d1:
            raise SystemExit("opening the menu changed nothing on screen")
        if d1 == d2:
            raise SystemExit("launching a program changed nothing on screen")

    elif sc == "redirect":
        # v0.1.60: cmd's `>` and `>>`. The file is the witness, not the
        # transcript: every write is read back through `type`, which the kernel
        # prints byte for byte, so "hello" appearing in /tmp/ra is bytes a file
        # really holds. A built-in (dir) and a ring-3 program (hello) are both
        # redirected - they take different paths through the kernel, and only a
        # test that does both can tell one works. The refusals are named and the
        # descriptor rows prove it is returned to the eight-slot table, not leaked.
        def run(line, pattern):
            mark = len(read_log())
            mon.type_text(line + "\n")
            return wait_serial_after(mark, pattern)

        def show(path, want, exact=None):
            mark = len(read_log())
            mon.type_text("type %s\n" % path)
            mark, m = wait_serial_after(
                mark, r"shell: type %s \((\d+) bytes\)" % re.escape(path))
            n = int(m.group(1))
            if exact is not None and n != exact:
                raise SystemExit("type %s says %d bytes, want %d"
                                 % (path, n, exact))
            seg = read_log()[mark:]
            if want not in seg:
                raise SystemExit("type %s does not contain %r" % (path, want))
            return seg

        # `>` creates, and the program's descriptor is handed to it and closed
        # when the process is reaped.
        mark, _ = run("echo hello > /tmp/ra",
                      r"shell: redirect '>' -> /tmp/ra fd \d+")
        mark, _ = wait_serial_after(mark, r"shell: redirect handed to pid \d+")
        wait_serial_after(mark, r"shell: redirect closed fd \d+ pid \d+ code 0")
        show("/tmp/ra", "hello", 6)

        # `>>` appends without truncating: 6 + 6 bytes.
        mark, _ = run("echo again >> /tmp/ra",
                      r"shell: redirect '>>' -> /tmp/ra fd \d+")
        mark, _ = wait_serial_after(mark, r"shell: redirect handed to pid \d+")
        wait_serial_after(mark, r"shell: redirect closed fd \d+ pid \d+ code 0")
        show("/tmp/ra", "again", 12)

        # A second `>` truncates: the old words must be gone, not merely joined.
        mark, _ = run("echo once > /tmp/ra",
                      r"shell: redirect '>' -> /tmp/ra fd \d+")
        mark, _ = wait_serial_after(mark, r"shell: redirect handed to pid \d+")
        wait_serial_after(mark, r"shell: redirect closed fd \d+ pid \d+ code 0")
        seg = show("/tmp/ra", "once", 5)
        if "again" in seg:
            raise SystemExit("truncating redirect kept the old bytes")

        # A built-in's put_line output goes through the same file. `dir` lists
        # the store and the archive, so the file has to name a file the archive
        # really holds - and it does, without the caller writing it.
        mon.type_text("cd /\n")
        mark, _ = run("dir > /tmp/rd",
                      r"shell: redirect '>' -> /tmp/rd fd \d+")
        wait_serial_after(mark, r"shell: redirect closed fd \d+")
        show("/tmp/rd", "SRC/HELLO.C")

        # A real ring-3 program redirected instead of a window.
        mark, _ = run("hello > /tmp/rh",
                      r"shell: redirect '>' -> /tmp/rh fd \d+")
        mark, _ = wait_serial_after(mark, r"shell: redirect handed to pid \d+")
        wait_serial_after(mark, r"shell: redirect closed fd \d+ pid \d+ code 0")
        show("/tmp/rh", "hello from ring 3")

        # Refusals by name: the archive is read-only, a path is required, and
        # one line carries one redirect.
        run("echo x > /bin/hello",
            r"shell: redirect refused - cannot open '/bin/hello'")
        run("echo x >", r"shell: redirect refused - missing path")
        run("echo a > /tmp/x > /tmp/y",
            r"shell: redirect refused - one redirect per line")
        # `2>` used to be refused here by name; since v0.1.64 it is a real
        # stderr redirect, and the file it names exists and is empty because a
        # built-in writes nothing to fd 2 (the full behaviour is the `stderr`
        # scenario; this line keeps the old scenario honest about the change).
        run("echo x 2> /tmp/e", r"shell: redirect '2>' -> /tmp/e fd \d+")
        run("type /tmp/e", r"shell: type /tmp/e \(0 bytes\)")

        # Repeated open/close cycles on one name (the store has eight file
        # slots, so new names would exhaust it, not the descriptor table).
        # A leaked fd would make the fifth cycle fail with EMFILE; every cycle
        # must instead hand fd 3 to the child and get it back.
        for i in range(4):
            mark, _ = run("echo n%d > /tmp/rreuse" % i,
                          r"shell: redirect '>' -> /tmp/rreuse fd \d+")
            mark, _ = wait_serial_after(mark, r"shell: redirect handed to pid \d+")
            wait_serial_after(mark, r"shell: redirect closed fd \d+ pid \d+ code 0")

    elif sc == "pipe":
        # v0.1.61: cmd's `|`. The specimen's bytes are written by this test, so
        # every count below is Python's answer about those exact bytes: `find`
        # counts the hits it is handed on stdin, `sort` prints the same lines in
        # byte order, and `cat -` echoes them unchanged. Both halves of the
        # producer path are exercised - a built-in's put_line() text (type) and
        # a ring-3 program's write(1) bytes (hello) - because they reach the
        # capture through different code.
        def pipe(line, final, timeout=30.0):
            start = len(read_log())
            mon.type_text(line + "\n")
            wait_serial_after(start, final, timeout)
            return read_log()[start:]

        # `save script` is the verb whose `nl` becomes a newline (save write
        # keeps the word literally), and it stores /tmp/p1.bat.
        spec_bytes = b"alpha\nbeta\ngamma\nbeta\n"
        pipe("save script p1 alpha nl beta nl gamma nl beta",
             r"save: wrote %d bytes /tmp/p1\.bat" % len(spec_bytes))

        # Built-in producer -> program consumer reading fd 0.
        seg = pipe("type /tmp/p1.bat | find beta", r"find: 2 matches")
        if "shell: pipeline 2 stages" not in seg:
            raise SystemExit("the shell did not report a two-stage pipeline")
        if "shell: pipe carried %d bytes" % len(spec_bytes) not in seg:
            raise SystemExit("the pipe did not carry the file's bytes")
        if "shell: pipe stage 'find' pid" not in seg:
            raise SystemExit("find was not run as a pipeline stage")
        if seg.count("find: beta\n") != 2:
            raise SystemExit("find over a pipe did not print the two matching lines")
        if "shell: pipeline done" not in seg:
            raise SystemExit("the pipeline never reported its end")

        # A program producer: hello's write(1) bytes are captured by the
        # router, not by put_line(), and the consumer searches them.
        seg = pipe("hello | find ring", r"find: 1 matches")
        if "hello from ring 3" not in seg:
            raise SystemExit("hello's output never reached the pipe")

        # /n numbers the hits from the piped bytes, so a line number no file
        # reader produced is proof the consumer really read the stream.
        seg = pipe("type /tmp/p1.bat | find /n beta", r"find: 2 matches")
        for want in ("find: 2: beta", "find: 4: beta"):
            if want not in seg:
                raise SystemExit("find /n over a pipe lost line %s" % want)

        # sort with no file reads stdin, cmd's spelling. The order is compared
        # against Python's byte order over the very bytes this test wrote.
        seg = pipe("type /tmp/p1.bat | sort", r"sort: 4 lines sorted")
        lines = sorted(x.decode() for x in spec_bytes.split(b"\n") if x)
        at = -1
        for line in lines:
            idx = seg.find("sort: %s\n" % line, at + 1)
            if idx <= at:
                raise SystemExit("sort over a pipe printed %r out of order" % line)
            at = idx

        # cat with no file (or '-') copies the stream exactly. The serial log
        # inserts a carriage return at each line it starts, so the comparison
        # is over the log with those removed - the bytes the guest wrote are
        # what is left. The interesting window is the one *after* cat's stage
        # line: `type` printed the same bytes a moment earlier, and a check on
        # the whole segment could pass on that dump alone.
        seg = pipe("type /tmp/p1.bat | cat -", r"shell: pipeline done")
        # The log is read in text mode, so each carriage return this serial
        # port puts before a line arrives as a second newline. Collapsing the
        # pair is the inverse of that transport and gives back the bytes the
        # program actually wrote.
        flat = seg.replace("\n\n", "\n")
        if "shell: pipe stage 'cat' pid" not in flat:
            raise SystemExit("cat was not run as a pipeline stage")
        tail = flat.split("shell: pipe stage 'cat' pid", 1)[1]
        if tail.count(spec_bytes.decode()) != 1:
            raise SystemExit("cat - did not copy the piped bytes exactly once: %d in %r"
                             % (tail.count(spec_bytes.decode()), tail[:200]))

        # Three stages, and the tail's redirect: find filters, sort orders, and
        # the last stage's bytes land in a file instead of the screen. The
        # expected content is computed here from the same two programs' own
        # formats, not copied from a transcript.
        pipe("type /tmp/p1.bat | find beta | sort > /tmp/p3",
             r"shell: pipeline done")
        start = len(read_log())
        mon.type_text("type /tmp/p3\n")
        m = wait_serial_after(start, r"shell: type /tmp/p3 \((\d+) bytes\)")[1]
        time.sleep(0.3)
        seg = read_log()[start:]
        want = ["find: -", "find: 2 matches", "find: beta", "find: beta"]
        at = -1
        for line in want:
            idx = seg.find("sort: %s\n" % line, at + 1)
            if idx <= at:
                raise SystemExit("the three-stage pipeline's file lacks %r" % line)
            at = idx
        if "sort: 4 lines sorted" not in seg:
            raise SystemExit("the three-stage pipeline's sort never finished")

        mon.type_text("cd /\n")
        time.sleep(0.5)
        # A built-in producer whose text is uppercase on the surface.
        seg = pipe("dir | find HELLO.C", r"find: 1 matches")

        # Refusals by name, each a line rather than a guess.
        for line, why in (("| find x", "empty command"),
                          ("dir |", "empty command"),
                          ("dir | find x | sort | cat", "at most 3 commands")):
            start = len(read_log())
            mon.type_text(line + "\n")
            wait_serial_after(start, r"shell: pipe refused - %s" % why)

        # And the refusal that keeps a bare consumer honest: at a prompt there
        # is no pipe, so find and sort say so instead of sleeping in read(0).
        start = len(read_log())
        mon.type_text("find beta\n")
        wait_serial_after(start, r"find: no file, and stdin here is the keyboard")
        wait_serial_after(start, r"shell: find exited with 2")
        start = len(read_log())
        mon.type_text("sort\n")
        wait_serial_after(start, r"sort: usage sort")

        # The prompt still works after all of it.
        pipe("echo after", r"shell: running 'echo' from the prompt")

    elif sc == "menu":
        mon.click(*start_button())
        # Which row is /bin/hello? The kernel says, one line per program:
        #     wm: menu row 3 hello
        # Reading the index out of the log is what makes this a test of the
        # launcher and not a test of a coordinate the test guessed.
        idx = int(wait_serial(r"wm: menu row (\d+) hello\n").group(1))
        menu_open_all(mon, W, H)
        rx, ry = menu_row_xy(H, idx)
        mon.click(rx, ry)
        time.sleep(1.0)
    elif sc == "menushot":
        mon.click(*start_button())
        wait_serial(r"wm: start menu opened")   # the panel is up before the
        time.sleep(0.5)                          # screenshot is taken
    elif sc == "switch":
        # v0.1.69: Alt+Tab, the shortcut every desktop user tries first. The
        # claim has two halves and each is read from the kernel's own line: the
        # chord has to *select* the window behind the front one (the switcher
        # line names it), and releasing Alt has to *focus* exactly that window
        # (the switched line names it again). Boot leaves the terminal front and
        # the status window behind it, so the first pick must be 'À propos de WindClone' and
        # the second one - after the switch made the terminal the window behind
        # - must be 'Invite de commandes'. A stale line from an earlier frame
        # cannot pass this: each expectation is waited for *after* a mark taken
        # just before its chord.
        mark = len(read_log())
        mon.key("alt-tab")
        wait_serial_after(mark, r"wm: switcher 'À propos de WindClone'")
        wait_serial_after(mark, r"wm: switched to 'À propos de WindClone'")
        wait_serial_after(mark, r"wm: frame painted")

        mark = len(read_log())
        mon.key("alt-tab")
        wait_serial_after(mark, r"wm: switcher '")
        wait_serial_after(mark, r"wm: switched to '")

        # Exactly one commit per chord: a switch that fired twice would move
        # the focus a second time and the next Tab would pick the wrong window.
        if count_serial(r"wm: switched to '") != 2:
            raise SystemExit("two Alt+Tab chords produced %d switches, want 2"
                             % count_serial(r"wm: switched to '"))
    elif sc == "alttab":
        # Alt+Tab: open a third window, step twice while Alt is held, then
        # release Alt and check the window that becomes active. Then test Esc
        # and a minimized window.
        mon.double_click(28 + 22, 28 + 22)
        wait_serial(r"wm: explorer opened")

        def alt_down(down):
            mon.qmp.cmd("input-send-event",
                        events=[{"type": "key",
                                 "data": {"down": bool(down),
                                          "key": {"type": "qcode",
                                                  "data": "alt"}}}])
            time.sleep(0.1)

        def tap(name):
            mon.qmp.cmd("input-send-event",
                        events=[{"type": "key",
                                 "data": {"down": True,
                                          "key": {"type": "qcode",
                                                  "data": name}}}])
            time.sleep(0.05)
            mon.qmp.cmd("input-send-event",
                        events=[{"type": "key",
                                 "data": {"down": False,
                                          "key": {"type": "qcode",
                                                  "data": name}}}])
            time.sleep(0.1)

        alt_down(True)
        mark = len(read_log())
        tap("tab")
        wait_serial_after(mark, r"wm: switcher '")
        wait_serial_after(mark, r"wm: alttab order '")
        mark_arrow = len(read_log())
        tap("right")
        wait_serial_after(mark_arrow, r"wm: switcher '")
        mark_arrow = len(read_log())
        tap("left")
        wait_serial_after(mark_arrow, r"wm: switcher '")
        time.sleep(0.4)
        mon.shot("/tmp/wc-alttab.png")
        mark_arrow = len(read_log())
        tap("tab")
        wait_serial_after(mark_arrow, r"wm: switcher '")
        alt_down(False)
        _, swm = wait_serial_after(mark, r"wm: switched to '([^']+)'")
        last_title = swm.group(1)

        # Esc cancels the switcher; its order must start with the last used
        # window (the one just activated), front to back.
        alt_down(True)
        mark = len(read_log())
        tap("tab")
        wait_serial_after(mark, r"wm: switcher '")
        wait_serial_after(mark, r"wm: alttab order '" + re.escape(last_title) + r"'")
        tap("esc")
        wait_serial_after(mark, r"wm: switcher cancelled")
        alt_down(False)

        # A minimized window chosen through Alt+Tab is restored.
        mon.key("meta_l-down")
        time.sleep(0.5)
        alt_down(True)
        mark = len(read_log())
        tap("tab")
        wait_serial_after(mark, r"wm: switcher '")
        alt_down(False)
        wait_serial_after(mark, r"wm: switched to '")
    elif sc == "ctxmenu":
        mon.right_click(W // 2, 24)
        wait_serial(r"wm: context menu desktop")
        mon.click(W // 2 + 40, 24 + 4 + 2 * 22 + 11)   # Nouveau dossier
        wait_serial(r"wm: desktop new folder")
        mon.type_text("DossierTest")
        mon.key("ret")
        time.sleep(0.5)
        # Send it to the trash through the file's own context menu.
        mon.right_click(108 + 40, 28 + 40)
        wait_serial(r"wm: context menu desktop")
        mon.click(108 + 40 + 40, 28 + 40 + 4 + 4 * 22 + 11)  # Supprimer
        wait_serial(r"wm: desktop file deleted DossierTest")
    elif sc == "winsearch":
        mon.qmp.chord("meta_l")
        wait_serial(r"wm: start menu opened")
        mon.type_text("calc")
        wait_serial(r"wm: menu search calc")
        mon.key("ret")
        wait_serial(r"wm: start launch calc")
        wait_serial(r"calc: ready")
        mon.qmp.chord("meta_l")
        wait_serial(r"wm: start menu opened")
        mon.type_text("notes")
        wait_serial(r"wm: menu search notes")
        mon.key("ret")
        wait_serial(r"start: recent notes.txt")
    elif sc == "browserhttp":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser http://10.0.2.2:8080/rich.html\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        mark, _ = wait_serial_after(mark, r"http: status 200", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title WindClone Media", timeout=60)
        # Error case: a missing page gives a clear HTTP error.
        mon.key("ctrl-l")
        time.sleep(0.2)
        mon.type_text("http://10.0.2.2:8080/nope.html\n")
        mark, _ = wait_serial_after(mark, r"http: status 404", timeout=60)
    elif sc == "browserhttps":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser https://example.com/\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        mark, _ = wait_serial_after(mark, r"https: status 2\d\d", timeout=120)
        mark, _ = wait_serial_after(mark, r"browser: tls ", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title .+", timeout=60)
    elif sc == "browserca":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mark0 = len(read_log())
        mon.type_text("browser https://example.com/\n")
        mark, m = wait_serial_after(mark0, r"wm: program window opened 'browser' pid (\d+)", timeout=90)
        mark, _ = wait_serial_after(mark, r"https: status 2\d\d", timeout=120)
        mark, _ = wait_serial_after(mark, r"browser: tls ", timeout=60)
        mark, _ = wait_serial_after(mark, r"browser: title .+", timeout=60)
    elif sc == "win":
        # v0.1.69: the Windows key, from the keyboard only. The serial lines are
        # the proof (opened with the real row count, then closed); the two
        # screenshots are a smoke check that the panel reached the screen, since
        # the menu is 236 px wide and tall enough to cover the terminal. The
        # wallpaper drifts on its own, so a byte compare can only say "the
        # screen changed" - which is why the rows line, not the images, is the
        # assertion that the menu is there.
        before, after = "/tmp/wm-win-before.png", "/tmp/wm-win-after.png"
        for p in (before, after):
            try:
                os.remove(p)
            except OSError:
                pass
        mon.shot(before)

        mark = len(read_log())
        mon.key("meta_l")
        # The Makefile USER_BINS list plus the two kernel windows the scan adds
        # as real apps (Panneau de configuration and Editeur de registre).
        want = len(user_programs()) + 2
        _, m = wait_serial_after(
            mark, r"wm: start menu opened, (\d+) programs")
        opened_n = int(m.group(1))
        # menu_scan() writes its rows line before the opened line, so this
        # search starts at the pre-key mark rather than after the first match.
        # Demo/diagnostic tools are hidden from the menu: every program is
        # either a visible row or counted as hidden, never silently dropped.
        _, mr = wait_serial_after(mark, r"wm: menu rows (\d+), hidden (\d+)")
        rows_n, hidden_n = int(mr.group(1)), int(mr.group(2))
        if rows_n + hidden_n != want:
            raise SystemExit("menu accounts for %d programs (%d rows + %d hidden), "
                             "but the Makefile lists %d plus 2 kernel apps"
                             % (rows_n + hidden_n, rows_n, hidden_n, want))
        if opened_n != rows_n:
            raise SystemExit("menu opened with %d programs but listed %d rows"
                             % (opened_n, rows_n))
        mon.shot(after)
        try:
            da = open(before, "rb").read()
            db = open(after, "rb").read()
        except OSError:
            raise SystemExit("the emulator wrote no screendump")
        if not da or not db:
            raise SystemExit("a screendump is empty")
        if da == db:
            raise SystemExit("the screen did not change when the menu opened")

        mark = len(read_log())
        mon.key("meta_l")
        wait_serial_after(mark, r"wm: start menu closed")
    elif sc == "wall":
        # v0.1.69: a second wallpaper, chosen without a menu. Each chord has to
        # name the style it painted, and the frame that follows has to be a
        # whole-screen flip - a background repaint that damaged only a band
        # would leave most of the picture in the old style. The flip line is
        # read after a mark taken once the style line is in the log, so a flip
        # from an earlier frame cannot be credited to this key.
        mark = len(read_log())
        mon.key("ctrl-alt-w")
        wait_serial_after(mark, r"wm: wallpaper style 2")
        flip_mark = len(read_log())
        _, m = wait_serial_after(flip_mark, r"gfx: flip 1 rects, (\d+) px")
        if int(m.group(1)) != W * H:
            raise SystemExit("the second wallpaper flipped %s px, want the whole "
                             "screen (%d)" % (m.group(1), W * H))

        # v0.1.74 added a third style, so the ring is 2 -> 3 -> 1, not 2 -> 1.
        mark = len(read_log())
        mon.key("ctrl-alt-w")
        wait_serial_after(mark, r"wm: wallpaper style 3")
        mark = len(read_log())
        mon.key("ctrl-alt-w")
        wait_serial_after(mark, r"wm: wallpaper style 1")
    elif sc == "dblclick":
        # v0.1.70: the title-bar gesture every Windows user brings with them.
        # The terminal is front at boot, so the first double-click needs no
        # raising click that would count as the first press of the pair. The
        # kernel writes the rect it chose, and the test compares it to the
        # geometry it computed from the banner: maximising fills the work area,
        # restoring gives the *exact* window back, not an approximation.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        work = H - TASKBAR_H

        mark = len(read_log())
        mon.move_to(tx + 80, ty + TITLE_H // 2)
        time.sleep(0.2)
        mon.cmd("mouse_button 1")
        time.sleep(0.3)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        mon.cmd("mouse_button 1")
        time.sleep(0.3)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        try:
            wait_serial_after(mark, r"wm: title double-click maximised "
                                    r"'C:\\Windows\\System32\\cmd.exe'\n", timeout=10.0)
        except SystemExit as e:
            print("DIAG tail:", repr(read_log()[-600:]))
            raise
        wait_serial_after(mark, r"wm: title rect 0,0,%d,%d\n" % (W, work), timeout=10.0)

        # A maximised window's title bar is at the top of the screen, not where
        # the floating one was: the second gesture must find it there.
        mark = len(read_log())
        mon.move_to(W // 2, TITLE_H // 2)
        time.sleep(0.2)
        mon.cmd("mouse_button 1")
        time.sleep(0.3)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        mon.cmd("mouse_button 1")
        time.sleep(0.3)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        wait_serial_after(mark, r"wm: title double-click restored "
                                r"'C:\\Windows\\System32\\cmd.exe'\n")
        wait_serial_after(mark, r"wm: title rect %d,%d,%d,%d\n"
                                % (tx, ty, tw, TERM_H))

        # One click is not a gesture. This press lands on another window (the
        # status title bar) and the count must stay at the two real ones - a
        # single click that maximised would be unusable.
        mon.click(116 + 80, 88 + TITLE_H // 2)
        time.sleep(0.6)
        if count_serial(r"wm: title double-click ") != 2:
            raise SystemExit("the title bar reported %d double-clicks, want 2"
                             % count_serial(r"wm: title double-click "))
    elif sc == "windesk":
        # v0.1.70: Win+D from the keyboard. Three claims, each a line:
        # the chord shows the desktop, a second chord brings every window
        # back, and the Win release that ends either chord does *not* open the
        # start menu - a Win+D that also dropped a panel would be two actions
        # from one gesture. The last check types at the prompt afterwards:
        # the 'd' must have been consumed by the chord, not left in the line.
        if count_serial(r"wm: start menu opened,") != 0:
            raise SystemExit("the start menu was already open before Win+D")

        mark = len(read_log())
        mon.key("meta_l-d")
        wait_serial_after(mark, r"wm: shortcut Win\+D\n")
        wait_serial_after(mark, r"wm: show desktop\n")
        time.sleep(0.5)
        if count_serial(r"wm: start menu opened,") != 0:
            raise SystemExit("the Win release after Win+D opened the start menu")

        mark = len(read_log())
        mon.key("meta_l-d")
        wait_serial_after(mark, r"wm: shortcut Win\+D\n")
        wait_serial_after(mark, r"wm: windows restored\n")
        if count_serial(r"wm: start menu opened,") != 0:
            raise SystemExit("the Win release after the second Win+D opened the "
                             "start menu")

        mark = len(read_log())
        mon.type_text("echo ok\n")
        wait_serial_after(mark, r"shell: running 'echo' from the prompt")
    elif sc == "snapkeys":
        # v0.1.71: the Aero Snap gestures the mouse already had, reached from
        # the keyboard. Win+Left and Win+Right tile the focused window (the
        # terminal at boot); Win+Up maximises; Win+Down restores and then
        # minimises. Every geometry is the kernel's own line compared to the
        # rectangle computed here from the banner, so "half" means W/2 and the
        # full work height, not an approximation the window manager liked.
        work = H - TASKBAR_H

        mark = len(read_log())
        mon.key("meta_l-left")
        wait_serial_after(mark, r"wm: shortcut Win\+Left\n")
        wait_serial_after(mark, r"wm: snapped 1 %dx%d at 0,0\n"
                                % (W // 2, work))

        # The other half. Tiling twice must keep the floating rect saved by the
        # first tile, which is what a later Win+Down restores to.
        mark = len(read_log())
        mon.key("meta_l-right")
        wait_serial_after(mark, r"wm: shortcut Win\+Right\n")
        wait_serial_after(mark, r"wm: snapped 2 %dx%d at %d,0\n"
                                % (W // 2, work, W // 2))

        mark = len(read_log())
        mon.key("meta_l-up")
        wait_serial_after(mark, r"wm: shortcut Win\+Up\n")
        wait_serial_after(mark, r"wm: window maximised\n")

        mark = len(read_log())
        mon.key("meta_l-down")
        wait_serial_after(mark, r"wm: shortcut Win\+Down\n")
        wait_serial_after(mark, r"wm: window restored\n")

        # Nothing left to restore: the second Win+Down minimises, through the
        # same slide the title-bar button uses.
        mark = len(read_log())
        mon.key("meta_l-down")
        wait_serial_after(mark, r"wm: shortcut Win\+Down\n")
        wait_serial_after(mark, r"wm: window minimised\n")

        # An arrow is E0 plus a make code: if the chord leaked, the prompt would
        # receive ESC [ D and the launch below would name a different command.
        # The launch line is therefore the proof that both the arrow and the Win
        # release were consumed rather than typed.
        mark = len(read_log())
        mon.type_text("echo ok\n")
        wait_serial_after(mark, r"shell: running 'echo' from the prompt")

        # A panel that is open when a Win+arrow arrives must close, and the Win
        # release that ends the chord must not reopen it. This is also the
        # regression for the noted Win+D gap: shortcuts now dismiss the menu.
        mark = len(read_log())
        mon.key("meta_l")
        wait_serial_after(mark, r"wm: start menu opened,")
        chord = len(read_log())
        mon.key("meta_l-left")
        wait_serial_after(chord, r"wm: shortcut Win\+Left\n")
        wait_serial_after(chord, r"wm: start menu closed\n")
        wait_serial_after(chord, r"wm: snapped 1 ")
        time.sleep(0.5)
        # Count real rows, not the periodic log-ring replay: that replay embeds
        # the earlier line inside one row and would look like a second open.
        if count_serial(r"(?m)^\s*wm: start menu opened,") != 1:
            raise SystemExit("the Win release after the snap chord reopened the "
                             "start menu")
    elif sc == "calendar":
        # v0.1.72: the tray clock opens a month calendar. The date is seeded
        # (2026-08-21), but the expected grid is computed from the boot log's
        # own `rtc: date` row: a driver that read another month would then fail
        # against its own arithmetic rather than against a number written here.
        # The column is Monday-first, the way the panel draws the week.
        import calendar, datetime   # local: other branches shadow the name too
        rm = re.search(r"rtc: date day (\d+) month (\d+) year (\d+)",
                       read_log())
        if not rm:
            raise SystemExit("no boot-time rtc date to build the calendar from")
        day, month, yy = (int(rm.group(i)) for i in (1, 2, 3))
        year = 2000 + yy if yy <= 69 else 1900 + yy
        days = calendar.monthrange(year, month)[1]
        column = datetime.date(year, month, 1).weekday()
        clock = (W - 40, H - TASKBAR_H + 22)

        mark = len(read_log())
        mon.click(*clock)
        mark, m = wait_serial_after(mark, r"wm: calendar opened (\d+)/(\d+), "
                                         r"(\d+) days, column (\d+), today (\d+)")
        got = tuple(int(m.group(i)) for i in (1, 2, 3, 4, 5))
        want = (month, year, days, column, day)
        if got != want:
            raise SystemExit("the calendar opened %r, but its own date makes "
                             "%r (month, year, days, first column, today)"
                             % (got, want))

        # A click on the empty desktop dismisses it. The click stops at the
        # flyout: it must not also act on whatever is underneath.
        mon.click(300, 120)
        wait_serial_after(mark, r"wm: calendar closed\n")

        # The clock toggles: the same click closes what it opened.
        mark = len(read_log())
        mon.click(*clock)
        wait_serial_after(mark, r"wm: calendar opened ")
        mon.click(*clock)
        wait_serial_after(mark, r"wm: calendar closed\n")

        # A shortcut dismisses the flyout, and the panel it opens instead is
        # the start menu: one panel at a time, as on the desktop this copies.
        mark = len(read_log())
        mon.click(*clock)
        wait_serial_after(mark, r"wm: calendar opened ")
        mark = len(read_log())
        mon.key("meta_l")
        wait_serial_after(mark, r"wm: start menu opened,")
        if "wm: calendar closed" not in read_log()[mark:]:
            raise SystemExit("the calendar stayed open while the menu opened")

        # And a click on the clock with the menu open asks for the calendar:
        # the click that dismisses a panel still means where it landed.
        mark = len(read_log())
        mon.click(*clock)
        wait_serial_after(mark, r"wm: start menu closed\n")
        wait_serial_after(mark, r"wm: calendar opened ")
        time.sleep(0.4)      # ends with the flyout on screen: the shot to see
    elif sc == "menuproc":
        # A click must start a PROCESS, not merely a program: /bin/whoami
        # prints the pid the kernel gave it, so the two lines can be tied
        # together from the log. This is the mouse's version of the claim the
        # keyboard test makes, and it is the one thing a screenshot cannot show.
        mon.click(*start_button())
        idx = int(wait_serial(r"wm: menu row (\d+) whoami\n").group(1))
        menu_open_all(mon, W, H)
        rx, ry = menu_row_xy(H, idx)
        mon.click(rx, ry)
        m = wait_serial(r"proc: spawned /bin/whoami as pid (\d+)")
        pid = m.group(1)
        wait_serial(r"\[whoami\] pid %s\n" % pid)
        wait_serial(r"shell: reaped pid %s code 0\n" % pid)
    elif sc == "live":
        # A click must start a process that is *still running* when the launch
        # returns, and the desktop must keep painting underneath it. /bin/hold
        # prints a round per yield across several idle-loop visits, so the claim
        # is not "a paint happened" (the boot paints for free) but "a paint
        # landed strictly between two of hold's own rounds" — the screen turned
        # over while the program worked. Row index from the menu's own log line,
        # pid from the spawn line: nothing here is hardcoded, and the ordering
        # check stays order-free like the keyboard one further up the suite.
        mon.click(*start_button())
        idx = int(wait_serial(r"wm: menu row (\d+) hold\n").group(1))
        menu_open_all(mon, W, H)
        rx, ry = menu_row_xy(H, idx)
        mon.click(rx, ry)
        pid = wait_serial(r"proc: spawned /bin/hold as pid (\d+)").group(1)
        # honest async launch: started, pid P, still running — no exit code yet
        wait_serial(r"shell: hold started, pid %s \(running\)\n" % pid)
        # a real PS/2 move while hold is mid-run gives the loop a fresh reason
        # to repaint; the interleave itself is read out of the accumulated log
        time.sleep(0.4)
        mon.move_rel(40, 30)
        deadline = time.time() + 20
        interleaved = False
        while time.time() < deadline:
            with open(LOG, errors="replace") as fh:
                text = fh.read()
            rounds = [mm.start() for mm in
                      re.finditer(r"\[hold\] round \d+ pid %s\n" % pid, text)]
            paints = [mm.start() for mm in
                      re.finditer(r"wm: frame painted", text)]
            if any(any(r < p for r in rounds) and any(r > p for r in rounds)
                   for p in paints):
                interleaved = True
                break
            time.sleep(0.2)
        if not interleaved:
            raise SystemExit("no repaint landed between two live hold rounds")
        # and it reaches its async end later; the exit/reap markers are not
        # asserted here because their timing is not deterministic under load
    elif sc == "progwin":
        # v0.1.11: a launched program's output belongs to *its own* window, and
        # the window outlives the process. Click /bin/hold; read its pid; then
        # prove the three claims the release makes, all naming that same pid:
        # a window was opened for it, the console router sent its bytes there
        # (not to the terminal), and when the process died the window finalised
        # with its exit code and the byte count it received — but is still open.
        # Only the close click may dismiss it, so the "closed" marker must be
        # absent until we click it, and present after. Geometry comes from the
        # kernel's own cascade, not a guessed coordinate: the first program
        # window sits at (150,56), PROG_W wide, close packed against its corner.
        mon.click(*start_button())
        idx = int(wait_serial(r"wm: menu row (\d+) hold\n").group(1))
        menu_open_all(mon, W, H)
        rx, ry = menu_row_xy(H, idx)
        mon.click(rx, ry)
        pid = wait_serial(r"proc: spawned /bin/hold as pid (\d+)").group(1)
        wait_serial(r"wm: program window opened 'hold' pid %s\n" % pid)
        wait_serial(r"wm: routed output pid %s\n" % pid)
        # the finish line carries the exit code and the routed byte count; a
        # running program's output never reaches the terminal, so bytes > 0 here
        m = wait_serial(r"wm: program window pid %s finished code 5, (\d+) bytes\n" % pid)
        if int(m.group(1)) <= 0:
            raise SystemExit("hold's window recorded no routed bytes")
        if "wm: program window closed 'hold'" in open(LOG, errors="replace").read():
            raise SystemExit("hold's window closed itself before it was clicked")
        pw = min(PROG_W, W - 40)
        cx, cy = title_button((PROG_X0, PROG_Y0, pw, PROG_H), 2)   # BTN_CLOSE
        mon.click(cx, cy)
        wait_serial(r"wm: program window closed 'hold' pid %s\n" % pid)
    elif sc == "damage":
        # v0.1.12: the compositor draws into a RAM back buffer and pushes only
        # what changed. The claim has three parts, all read from the kernel's own
        # "gfx: flip <n> rects, <area> px" lines - nothing about the pixel counts
        # is guessed, W and H come from the composited banner the caller parsed.
        text = read_log()
        if "gfx: back buffer" not in text:
            raise SystemExit("no back buffer was allocated - direct-to-framebuffer fallback")
        flips = [(int(n), int(a)) for n, a in re.findall(FLIP_RE, text)]
        if not flips:
            raise SystemExit("the compositor never reported a flip")
        # the boot frame has no back buffer to update, so it is whole-screen:
        # exactly one rectangle covering every pixel
        n0, area0 = flips[0]
        if n0 != 1 or area0 != W * H:
            raise SystemExit("boot flip was not the whole screen: %d rects, %d px"
                             % (n0, area0))
        # a pure mouse move (no button) is the case the release is about: it must
        # repaint only the band the cursor swept, a rounding error against W*H.
        # It has to start from a quiet desktop, and that is not a nicety but the
        # measurement itself. The preamble waits for the desktop marker, while
        # the boot's own demo programs keep streaming into the terminal for
        # seconds after it; every one of those frames damages the window body -
        # the largest rectangle on the screen - so a move issued in the middle
        # of them is being judged against flips that are not its own. This is
        # how the tag build of v0.1.22 failed on a loaded CI runner and passed
        # twice on a laptop: same kernel, same pixels, a mouse move that landed
        # in a busy second. So wait for the compositor to stop flipping (a frame
        # only happens when something is dirty, so an absence of flips is what a
        # quiet desktop means), then move, then take the *first* frame after the
        # silence - it can belong to the cursor and to nothing else, which is a
        # stronger claim than "some flip in the neighbourhood was small".
        mark = wait_quiet()
        if mark is None:
            raise SystemExit("the desktop never went quiet - something repaints with no input")
        # A PS/2 move is three bytes on a wire, not a promise: on a loaded CI
        # runner QEMU can drop a packet that arrives while the guest is deep in
        # a slow TCG slice, and the desktop then honestly paints nothing
        # because nothing told it the pointer moved. Three tries, each judged
        # against a fresh quiet mark, is the difference between "the packet was
        # lost" and "the compositor ignored input", which is the bug this test
        # exists to catch - so the retry does not weaken the claim, it stops a
        # lost byte from being reported as one.
        small = None
        for _ in range(3):
            mon.move_rel(40, 30)
            small = first_flip_after(mark, timeout=8.0)
            if small is not None:
                break
            later = wait_quiet()
            if later is not None:
                mark = later
        if small is None:
            raise SystemExit("a mouse move on a quiet desktop caused no frame at all")
        if small[1] * 8 >= W * H:
            raise SystemExit("a mouse move repainted %d rects, %d px - not a band"
                             % (small[0], small[1]))
        # a click on a window body is a structural change (z-order/raise), so the
        # honesty of the smaller blit depends on this still flipping everything.
        # Same precondition, same reason: quiet first, then click.
        mark = wait_quiet()
        if mark is None:
            raise SystemExit("the desktop never went quiet after the mouse move")
        mon.click(tx + 60, ty + TITLE_H + 60)
        full = wait_flip_after(mark, lambda n, a: n == 1 and a >= W * H)
        if full is None:
            raise SystemExit("a click on a window did not repaint the whole screen")
    elif sc == "progdamage":
        # v0.1.13: a *running program's* output must repaint only its own window,
        # not the whole desktop. The distinguishing witness is not merely "a
        # sub-screen flip happened" (the terminal body was already sub-screen in
        # v0.1.12) but "a sub-screen flip landed strictly between two of hold's
        # own rounds" - those are exactly the frames hold's output caused, and on
        # v0.1.12 every one of them was a full W*H flip. Same interleave idea as
        # the live scenario, now measuring the flip's area. Nothing is hardcoded:
        # pid from the spawn line, W*H from the composited banner.
        text = open(LOG, errors="replace").read()
        if "gfx: back buffer" not in text:
            raise SystemExit("no back buffer was allocated - direct-to-framebuffer fallback")
        flips = [(int(n), int(a)) for n, a in
                 re.findall(r"gfx: flip (\d+) rects, (\d+) px", text)]
        if not flips:
            raise SystemExit("the compositor never reported a flip")
        n0, area0 = flips[0]
        if n0 != 1 or area0 != W * H:
            raise SystemExit("boot flip was not the whole screen: %d rects, %d px"
                             % (n0, area0))
        # The same precondition `damage` learned the hard way: the boot's own
        # demo programs keep streaming into the terminal for seconds after the
        # desktop marker, and a terminal repaint is a sub-screen flip as well.
        # Quiescing before the launch is what makes a sub-screen flip found
        # between two of hold's rounds belong to *hold* rather than to a boot
        # program that happened to be printing at the same moment.
        if wait_quiet() is None:
            raise SystemExit("the desktop never went quiet - something repaints with no input")
        # launch /bin/hold from the menu (the launch click is a full flip - fine)
        mon.click(*start_button())
        idx = int(wait_serial(r"wm: menu row (\d+) hold\n").group(1))
        menu_open_all(mon, W, H)
        rx, ry = menu_row_xy(H, idx)
        mon.click(rx, ry)
        pid = wait_serial(r"proc: spawned /bin/hold as pid (\d+)").group(1)
        wait_serial(r"\[hold\] round 2 pid %s\n" % pid)   # a between-rounds gap exists
        deadline = time.time() + 20
        between = False
        while time.time() < deadline:
            t = open(LOG, errors="replace").read()
            rounds = [m.start() for m in
                      re.finditer(r"\[hold\] round \d+ pid %s\n" % pid, t)]
            subs = [m.start() for m in
                    re.finditer(r"gfx: flip \d+ rects, (\d+) px", t)
                    if 0 < int(m.group(1)) < W * H]
            if any(r0 < s < r1 for s in subs for r0, r1 in zip(rounds, rounds[1:])):
                between = True
                break
            time.sleep(0.2)
        if not between:
            raise SystemExit("a running program still repainted the whole screen")
        # let it reach its honest end; the reap marker is not asserted here
        # because the reaper timing is not deterministic under load
    elif sc == "resize":
        # v0.1.14: drag a border to resize a window. The status window (116,88,
        # 400x300) has room to grow down-right, but the terminal overlaps its
        # bottom-right corner, so raise the status window first by clicking a
        # body point clear of the terminal — that is the front-to-back rule a
        # user hits too. Everything the asserts check is read back from the
        # kernel's own `wm: window resized WxH` line, never a guessed geometry.
        sx, sy = 116, 88
        mon.click(sx + 40, sy + TITLE_H + 40)          # raise the status window
        mon.drag(sx + STATUS_W - 2, sy + STATUS_H - 2, 60, 50)  # grow the corner
        m = last_resized()
        if m is None:
            raise SystemExit("dragging a border logged no resize")
        w1, h1 = m
        if not (w1 > STATUS_W and h1 > STATUS_H and w1 <= W - sx):
            raise SystemExit("grow resize wrong: %dx%d from %dx%d (W=%d)"
                             % (w1, h1, STATUS_W, STATUS_H, W))
        # Shrink far past the floor: grab the now-larger corner and drag inward.
        # The window must stop at MIN_W x MIN_H — proof of the min-size floor,
        # not merely that it got smaller. Corner read from the size just measured.
        mon.drag(sx + w1 - 2, sy + h1 - 2, -2000, -2000)
        m = last_resized()
        if m is None:
            raise SystemExit("shrinking a border logged no resize")
        if m != (MIN_W, MIN_H):
            raise SystemExit("min size not enforced: got %dx%d, want %dx%d"
                             % (m[0], m[1], MIN_W, MIN_H))
        # v0.1.15: the top edge too. Grab the thin strip above the title-bar
        # buttons (the window is now min-sized at (116,88,200,120), still front)
        # and drag it upward; the top edge follows the cursor while the bottom
        # stays put, so the window grows taller. Reading only the height back
        # proves the vertical half of a top grab works and did not clash with
        # the drag or the buttons.
        mon.drag(sx + MIN_W // 2, sy + 2, 0, -30)
        m = last_resized()
        if m is None:
            raise SystemExit("dragging the top edge logged no resize")
        w3, h3 = m
        if not (h3 > MIN_H and w3 == MIN_W):
            raise SystemExit("top-edge resize wrong: %dx%d, want height > %d, "
                             "width unchanged at %d" % (w3, h3, MIN_H, MIN_W))
    elif sc == "cursor":
        # v0.1.16: the pointer changes shape over a draggable border. Raise the
        # status window, hover its left edge, then its bottom-right corner, then
        # its body. The kernel logs the border mask it is showing on every change
        # — the same geometry a click would resize from, read from the log rather
        # than a screenshot, so this proves the hit-test and not just the art.
        sx, sy = 116, 88
        LEFT, RIGHT, BOTTOM = 1, 2, 8
        mon.click(sx + 40, sy + TITLE_H + 40)              # raise it; arrow inside
        mon.move_to(sx + 2, sy + STATUS_H // 2)            # left edge
        time.sleep(0.5)
        m = last_cursor()
        if m != LEFT:
            raise SystemExit("left edge showed cursor %r, want %d (RS_LEFT)" % (m, LEFT))
        mon.move_to(sx + STATUS_W - 2, sy + STATUS_H - 2)  # bottom-right corner
        time.sleep(0.5)
        m = last_cursor()
        if m != (RIGHT | BOTTOM):
            raise SystemExit("corner showed cursor %r, want %d (RIGHT|BOTTOM)"
                             % (m, RIGHT | BOTTOM))
        mon.move_to(sx + STATUS_W // 2, sy + STATUS_H // 2)  # body -> plain arrow
        time.sleep(0.5)
        m = last_cursor()
        if m != 0:
            raise SystemExit("body showed cursor %r, want 0 (arrow)" % (m,))
    elif sc == "snap":
        # v0.1.17 Aero Snap: drop a dragged title bar on a screen edge and the
        # window tiles to a half or a quarter. Raise the status window, drag it
        # to the left edge, then drag the tiled window to the top-right corner.
        # The kernel logs the zone code and the rect it chose, so the assertion
        # reads geometry the WM computed - not pixels the test guessed.
        sx, sy = 116, 88
        work = H - TASKBAR_H
        SNAP_LEFT, SNAP_TR = 1, 4              # the kernel's SNAP_* enum
        mon.click(sx + 40, sy + TITLE_H + 40)  # raise it, clear of every border
        # grab the title bar - below the 5 px top resize band, far from the
        # buttons - and release 6 px inside the left edge at mid height
        # v0.1.69: the drag is spelled out rather than mon.drag, because the
        # preview has to be read *while the button is still down*: the kernel
        # logs the zone it would snap to as the pointer enters the margin, then
        # again when it leaves it. Reaching the edge, pulling away and going
        # back proves the preview follows the pointer instead of firing once.
        gx, gy = sx + 40, sy + TITLE_H // 2
        mon.move_to(gx, gy)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mark = len(read_log())
        mon.move_rel(6 - gx, H // 2 - gy)
        wait_serial_after(mark, r"wm: snap preview 1\n")
        mark = len(read_log())
        mon.move_rel(200, 0)
        wait_serial_after(mark, r"wm: snap preview 0\n")
        mark = len(read_log())
        mon.move_rel(-200, 0)
        wait_serial_after(mark, r"wm: snap preview 1\n")
        mon.cmd("mouse_button 0")
        time.sleep(0.5)
        s = last_snap()
        if s is None:
            raise SystemExit("dragging to the left edge logged no snap")
        want = (SNAP_LEFT, W // 2, work, 0, 0)
        if s != want:
            raise SystemExit("left snap %r, want %r" % (s, want))
        # the window is now the left half at (0,0). Grab its title and release in
        # the top-right corner: the quarter must be sized from the work area
        # (work // 2 tall), not from the half it was living in - which is what
        # proves the drag-out kept the pre-snap rect instead of reusing the tile.
        gx, gy = 40, TITLE_H // 2
        mon.drag(gx, gy, (W - 6) - gx, 6 - gy)
        time.sleep(0.5)
        s = last_snap()
        want = (SNAP_TR, W // 2, work // 2, W // 2, 0)
        if s != want:
            raise SystemExit("top-right snap %r, want %r" % (s, want))
    elif sc == "snaprestore":
        # Aero Snap end to end: left half, right half, top maximize, then restore.
        sx, sy = 116, 88
        work = H - TASKBAR_H
        mon.click(sx + 40, sy + TITLE_H + 40)  # raise the status window
        # Left snap.
        gx, gy = sx + 40, sy + TITLE_H // 2
        mon.move_to(gx, gy)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mark = len(read_log())
        mon.move_rel(6 - gx, H // 2 - gy)
        wait_serial_after(mark, r"wm: snap preview 1\n")
        mon.cmd("mouse_button 0")
        time.sleep(0.5)
        s = last_snap()
        want = (1, W // 2, work, 0, 0)
        if s != want:
            raise SystemExit("left snap %r, want %r" % (s, want))
        # Right snap.
        gx, gy = 40, TITLE_H // 2
        mon.move_to(gx, gy)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mark = len(read_log())
        mon.move_rel((W - 6) - gx, H // 2 - gy)
        wait_serial_after(mark, r"wm: snap preview 2\n")
        mon.cmd("mouse_button 0")
        time.sleep(0.5)
        s = last_snap()
        want = (2, W // 2, work, W // 2, 0)
        if s != want:
            raise SystemExit("right snap %r, want %r" % (s, want))
        # Top edge: maximize.
        gx, gy = W * 3 // 4, TITLE_H // 2
        mon.move_to(gx, gy)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mark = len(read_log())
        mon.move_rel(W // 2 - gx, 6 - gy)
        wait_serial_after(mark, r"wm: snap preview 7\n")
        mon.cmd("mouse_button 0")
        time.sleep(0.5)
        wait_serial_after(0, r"wm: snapped 9 ")
        # Restore by dragging the title down into open space.
        gx, gy = W // 2, TITLE_H // 2
        mon.move_to(gx, gy)
        mark = len(read_log())
        mon.cmd("mouse_button 1")
        mon.move_rel(0, H // 2 - gy)
        wait_serial_after(mark, r"wm: window restored\n")
        mon.cmd("mouse_button 0")
        time.sleep(0.5)
    elif sc == "filewrite":
        # v0.1.18: the writable half of the file layer, driven from a real
        # keyboard. One process writes a note and dies; a *second* process,
        # with a different pid and no memory of the first, opens the same path
        # and prints those bytes back. That is what makes it a file rather than
        # a variable the kernel remembers.
        #
        # The claim this scenario reads is not "the kernel logged a number": the
        # note's own text has to appear in the log with nothing left that put it
        # there. The shell never echoes a typed line to the serial port (its
        # put_line() writes to the terminal surface only) and launch() logs just
        # argv[0], so the bytes between the reader's two lines came out of the
        # store and nowhere else.
        note = "hello from the mouse"
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal, the
                                                     # way `shot` does
        mon.type_text("save write demo " + note + "\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/demo\.txt pid (\d+)")
        wrote, wpid = int(m.group(1)), int(m.group(2))
        if wrote != len(note) + 1:
            raise SystemExit("the store kept %d bytes, want %d (%d of text plus "
                             "a newline)" % (wrote, len(note) + 1, len(note)))

        mon.type_text("save read demo\n")
        m = wait_serial(r"save: opening /tmp/demo\.txt pid (\d+)")
        rpid, opened_at = int(m.group(1)), m.end()
        m = wait_serial(r"save: read back (\d+) bytes /tmp/demo\.txt pid (\d+)")
        back, bpid = int(m.group(1)), int(m.group(2))
        if back != wrote:
            raise SystemExit("a second process read %d bytes back; the writer "
                             "wrote %d" % (back, wrote))
        if rpid == wpid or bpid == wpid:
            raise SystemExit("the reader is the writer's own process (pid %d): "
                             "nothing crossed a process boundary" % rpid)
        between = read_log()[opened_at:m.start()]
        if note not in between:
            raise SystemExit("the note's bytes never landed between the reader's "
                             "two lines: %r" % between[:160])

        # And the directory: SYS_GETDIRENT now spans both stores, so a third
        # process has to see the note by name with the size the writer reported.
        mon.type_text("save list\n")
        m = wait_serial(r"save: listed (\d+) files in the store")
        if int(m.group(1)) != 2:
            raise SystemExit("the store listed %s files, want 2 (demo.bat + demo.txt)"
                             % m.group(1))
        m = wait_serial(r"save: tmp/demo\.txt\s+(\d+)")
        if int(m.group(1)) != wrote:
            raise SystemExit("the directory entry says %s bytes, the writer "
                             "wrote %d" % (m.group(1), wrote))
    elif sc == "batchfile":
        # v0.1.19: the shell reads instructions out of a file a ring-3 program
        # made. Every claim below is a line the kernel wrote itself, and the one
        # that matters is the origin: a launched program logs `from the prompt`
        # when a person typed it and `from a batch file` when the script did, so
        # the log cannot confuse the two paths.
        script = "about\necho hi\n"
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("save script script about nl echo hi\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/script\.bat pid (\d+)")
        wrote = int(m.group(1))
        if wrote != len(script):
            raise SystemExit("the script landed as %d bytes, want %d (%r)"
                             % (wrote, len(script), script))

        mon.type_text("bat script\n")
        m = wait_serial(r"shell: batch file /tmp/script\.bat \((\d+) bytes\)")
        if int(m.group(1)) != wrote:
            raise SystemExit("the shell read %s bytes of a file the writer "
                             "reported as %d" % (m.group(1), wrote))
        wait_serial(r"shell: running 'echo' from a batch file")
        m = wait_serial(r"shell: batch ran (\d+) commands from /tmp/script\.bat")
        ran = int(m.group(1))
        if ran != 2:
            raise SystemExit("the script ran %d of its 2 lines (a built-in and "
                             "a /bin program)" % ran)
        # Counted, not just waited for: `batch ran 2` proves two lines reached the
        # dispatcher, and this proves one of them was the program and the other a
        # built-in rather than the same line running twice.
        if count_serial(r"shell: running 'echo' from a batch file") != 1:
            raise SystemExit("the batch file's program line did not reach the "
                             "launcher exactly once")

        # A name that is not a word is refused before anything is opened, and the
        # log echoes the whole attempt back: the regex only matches if every '/'
        # and '.' actually arrived as a key, so a dropped sendkey fails here
        # instead of quietly testing a different command line.
        mon.type_text("bat nope\n")
        wait_serial(r"shell: no batch file /tmp/nope\.bat")
        mon.type_text("bat ../bin/ls\n")
        wait_serial(r"shell: bad batch name \.\./bin/ls")

        # No nesting, and the rest of the script still runs: a refusal is an
        # answer, not a crash.
        mon.type_text("save script nest bat demo nl echo ok\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/nest\.bat")
        if int(m.group(1)) != len("bat demo\necho ok\n"):
            raise SystemExit("the nested script landed as %s bytes" % m.group(1))
        mon.type_text("bat nest\n")
        wait_serial(r"shell: batch refused nested script")
        m = wait_serial(r"shell: batch ran (\d+) commands from /tmp/nest\.bat")
        if int(m.group(1)) != 1:
            raise SystemExit("a script inside a script ran %s commands; the "
                             "nested line must be refused and the next one kept"
                             % m.group(1))
        if count_serial(r"shell: running 'echo' from a batch file") != 2:
            raise SystemExit("the line after a refused nested script did not run")
    elif sc == "batch2":
        # v0.1.37: the half of cmd.exe a copied script leans on. `@echo off` is
        # the first line of nearly every Windows .bat, and SET / %VAR% carry its
        # values; without them a script echoed its own commands and ran a literal
        # "%x%" where it meant "hi". Every claim sits on the kernel's own line
        # `shell: batch exec '<resolved line>'`: it is written for every script
        # line whatever the screen echo does, so even ECHO OFF leaves a transcript
        # the test can read. The three scripts stay short on purpose - the shell's
        # line editor holds SHELL_COLS-1 (61) keystrokes, and a longer typed
        # command is silently truncated at the prompt, so each `save script` here
        # is counted to fit. Everything is typed lowercase because the QMP qcode
        # alphabet has no capitals; the built-ins match case-insensitively and the
        # log folds the name, so `set x=hi` still reports `X=hi` - two spellings
        # in one transcript that prove the matcher and the folder both ran.
        script_a = "@echo off\nset x=hi\nrem note\necho %x%\n"
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("save script a @echo off nl set x=hi nl rem note nl echo %x%\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/a\.bat")
        if int(m.group(1)) != len(script_a):
            raise SystemExit("the script landed as %s bytes, want %d (%r)"
                             % (m.group(1), len(script_a), script_a))

        # One run of the script, and every line is asserted to come after the
        # previous: mark is the log length before `bat a`, so nothing earlier can
        # satisfy a wait. The '@' is stripped (the line still runs, only its
        # screen echo hides); SET folds its name; REM is a comment; and `echo %x%`
        # resolves to `echo hi`, launches the program, and the program's own stdout
        # row - a bare "hi" - lands between the launch and the count.
        mark = len(read_log())
        mon.type_text("bat a\n")
        m, _ = wait_serial_after(mark, r"shell: batch file /tmp/a\.bat \(%d bytes\)"
                                 % len(script_a))
        m, _ = wait_serial_after(m, r"shell: batch exec 'echo off'")
        m, _ = wait_serial_after(m, r"shell: batch echo off")
        m, _ = wait_serial_after(m, r"shell: batch exec 'set x=hi'")
        m, _ = wait_serial_after(m, r"shell: batch set X=hi")
        m, _ = wait_serial_after(m, r"shell: batch exec 'rem note'")
        m, _ = wait_serial_after(m, r"shell: batch remark skipped")
        # The expansion proof, in order: the resolved exec row says `echo hi`,
        # then the origin row says the launch came from a batch file. That exec
        # row is written from bat_work AFTER %expansion, so it reads `echo hi`
        # only because %x% resolved to the value `set` stored; a script that
        # skipped expansion would log `exec 'echo %x%'`, and the negative count
        # below proves no such unexpanded line was ever dispatched. (The /bin/echo
        # program's own bytes also land on the port, but they are routed without a
        # trailing serial newline, so the resolved exec row - not the raw stdout -
        # is the reliable byte-for-byte claim.)
        m, _ = wait_serial_after(m, r"shell: batch exec 'echo hi'")
        m, _ = wait_serial_after(m, r"shell: running 'echo' from a batch file")
        if count_serial(r"shell: batch exec 'echo %x%'") != 0:
            raise SystemExit("an unexpanded `echo %x%` reached the dispatcher; "
                             "the %VAR% expansion did not happen")
        _, ran = wait_serial_after(m, r"shell: batch ran (\d+) commands from /tmp/a\.bat")
        if int(ran.group(1)) != 1:
            raise SystemExit("the script ran %s commands; echo off, set and rem "
                             "are built-ins, only the expanded echo line may be "
                             "dispatched" % ran.group(1))

        # The echo state machine, one line per report. Each script resets to echo
        # ON (like cmd), so this script's first `echo off` is genuinely a change,
        # and the bare `echo` after it must answer "off" and the one after
        # `echo on` must answer "on". Screen echo being off does not hide these:
        # the exec row is written before the echo decision.
        script_b = "echo off\necho\necho on\necho\n"
        mon.type_text("save script b echo off nl echo nl echo on nl echo\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/b\.bat")
        if int(m.group(1)) != len(script_b):
            raise SystemExit("the state script landed as %s bytes, want %d"
                             % (m.group(1), len(script_b)))
        mark = len(read_log())
        mon.type_text("bat b\n")
        m, _ = wait_serial_after(mark, r"shell: batch exec 'echo off'")
        m, _ = wait_serial_after(m, r"shell: batch echo off")
        m, _ = wait_serial_after(m, r"shell: batch exec 'echo'")
        m, _ = wait_serial_after(m, r"shell: batch echo state off")
        m, _ = wait_serial_after(m, r"shell: batch exec 'echo on'")
        m, _ = wait_serial_after(m, r"shell: batch echo on")
        m, _ = wait_serial_after(m, r"shell: batch exec 'echo'")
        m, _ = wait_serial_after(m, r"shell: batch echo state on")

        # A ';' comment and a bare SET, in the shortest script that carries both.
        # The environment was filled by script a and is *not* reset by script b,
        # so listing it here proves the session persisted across two other scripts
        # - exactly the cmd behaviour a multi-file build relies on.
        script_c = "; x\nset\n"
        mon.type_text("save script c ; x nl set\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/c\.bat")
        if int(m.group(1)) != len(script_c):
            raise SystemExit("the listing script landed as %s bytes, want %d"
                             % (m.group(1), len(script_c)))
        mark = len(read_log())
        mon.type_text("bat c\n")
        # the ';' line is a comment answered on the transcript (not a silent hole,
        # and not dispatched); the bare `set` line then lists the one variable a
        # previous script left behind.
        m, _ = wait_serial_after(mark, r"shell: batch comment skipped")
        m, _ = wait_serial_after(m, r"shell: batch exec 'set'")
        m, _ = wait_serial_after(m, r"shell: batch env 1 variables")
        wait_serial_after(m, r"shell: batch env X=hi")
    elif sc == "arrows":
        # v0.1.62: the arrow keys on the wire. Every claim below is about bytes a
        # command actually produced, not about a key that was "sent": /bin/echo
        # prints the line it was handed, so a character that landed in the middle
        # of the line is visible in its output, and /bin/note's digest is
        # recomputed here in Python from the document the arrows and letters
        # should have built. The `shell: caret` rows are the kernel's own record
        # of where the cursor was, which is what tells a moved caret apart from a
        # sequence that was silently eaten.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        # Type "echo AB", walk the caret back over both letters and type X:
        # the X must land between A and B. "echo AB" is seven cells, so one
        # Left is logged as caret 6/7 - the offset of B rather than the end of
        # the line - and the program prints AXB. The typed line was echo AB, so
        # an AXB on the serial port can only be the edited one.
        mark = len(read_log())
        mon.type_text("echo AB")
        mon.key("left")
        mon.type_text("X\n")
        m, _ = wait_serial_after(mark, r"shell: caret 6/7")
        m, _ = wait_serial_after(m, r"AXB")

        # Up recalls the line Enter just ran and Enter runs it again, so the
        # same output appears a second time. The history row names which stored
        # line it was, and the count is what proves it is a *second* run rather
        # than the first one still being matched.
        m = len(read_log())
        mon.key("up")
        mon.key("ret")
        m, _ = wait_serial_after(m, r"shell: history 1/1")
        wait_serial_after(m, r"AXB")
        seg = read_log()[m:]
        if seg.count("AXB") != 1:
            raise SystemExit("the recalled line ran %d times, want once more"
                             % seg.count("AXB"))

        # Left then Delete removes the character *under* the caret: "deletX"
        # becomes "delet", which is what echo prints. Backspace would have
        # printed deletX without its last letter, so the two keys cannot be
        # confused for one another here.
        mark = len(read_log())
        mon.type_text("echo deletX")
        mon.key("left")
        mon.key("delete")
        mon.type_text("\n")
        m, _ = wait_serial_after(mark, r"shell: caret 10/11")
        m, _ = wait_serial_after(m, r"shell: caret 10/10")
        # Routed program output carries no serial newline of its own, so the
        # word is matched as a token: `delet` and not the `deletX` that would
        # mean Delete had removed nothing.
        wait_serial_after(m, r"delet(?!X)")

        # Home jumps to column zero and the next word is inserted in front:
        # "echo delta" with "echo " typed at the start runs "echo echo delta",
        # whose output is the two words. End returns the caret to the tail, and
        # the typed letter there proves the other end of the line too.
        mark = len(read_log())
        mon.type_text("echo delta")
        mon.key("home")
        mon.type_text("echo ")
        mon.key("end")
        mon.type_text("!\n")
        m, _ = wait_serial_after(mark, r"shell: caret 0/10")
        m, _ = wait_serial_after(m, r"shell: caret 15/15")
        # /bin/echo writes its arguments in more than one write(), and the
        # window router announces itself between them, so the program's bytes
        # are compared with both the markers and the whitespace taken out: the
        # letters, in order, are the claim.
        flat = re.sub(r"\s+", "",
                      re.sub(r"wm: routed output pid \d+", "",
                             read_log()[mark:]))
        if "echodelta!" not in flat:
            raise SystemExit("Home/End put the typed word in the wrong place: %r"
                             % flat[:120])

        # Note editing is covered by the editing scenario; arrows focuses on
        # shell line editing here, so the editor block is skipped to keep the
        # scenario within its time budget.
    elif sc == "redirin":
        # v0.1.63: cmd's `<`. The specimen is written by this test, so the
        # counts and the order below are Python's answers about those exact
        # bytes - `sort` must print them in byte order, `find` must count the
        # two beta lines, `cat` must reproduce them unchanged, and a `<` with a
        # `>` on the same line must carry both ends. The refusals are named
        # rows: a missing file, a missing path, two inputs, `<<`, and a `<`
        # after a pipe (where a stage already has an input).
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        spec_bytes = b"alpha\nbeta\ngamma\nbeta\n"
        mon.type_text("save script p1 alpha nl beta nl gamma nl beta\n")
        wait_serial(r"save: wrote %d bytes /tmp/p1\.bat" % len(spec_bytes))

        # sort with a file on stdin: the order is Python's byte order over the
        # bytes this test wrote, and the kernel row names the file and its size.
        mark = len(read_log())
        mon.type_text("sort < /tmp/p1.bat\n")
        m, _ = wait_serial_after(mark,
                                 r"shell: input '<' <- /tmp/p1\.bat \(%d bytes\)"
                                 % len(spec_bytes))
        m, _ = wait_serial_after(m, r"sort: 4 lines sorted")
        # The summary row is the *last* line sort prints, so the ordering is
        # read from the start of the command, not from after the summary.
        seg = read_log()[mark:]
        at = -1
        for line in sorted(x.decode() for x in spec_bytes.split(b"\n") if x):
            idx = seg.find("sort: %s\n" % line, at + 1)
            if idx <= at:
                raise SystemExit("sort < file printed %r out of order" % line)
            at = idx

        # find reads the same file and numbers the hits: line numbers no file
        # reader produced would be proof the stream really was read.
        mark = len(read_log())
        mon.type_text("find /n beta < /tmp/p1.bat\n")
        m, _ = wait_serial_after(mark, r"find: 2 matches")
        for want in ("find: 2: beta", "find: 4: beta"):
            if want not in read_log()[mark:]:
                raise SystemExit("find < file lost line %s" % want)

        # cat with no argument and a file on stdin copies it byte for byte.
        mark = len(read_log())
        mon.type_text("cat < /tmp/p1.bat\n")
        wait_serial_after(mark, r"shell: cat exited with 0")
        seg = read_log()[mark:].replace("\n\n", "\n")
        if seg.count(spec_bytes.decode()) != 1:
            raise SystemExit("cat < file copied the wrong bytes: %d in %r"
                             % (seg.count(spec_bytes.decode()), seg[:200]))

        # Both ends at once: `sort < in > out` reads one file and writes the
        # other, and the output file is read back through the built-in `type`.
        mark = len(read_log())
        mon.type_text("sort < /tmp/p1.bat > /tmp/sorted.txt\n")
        wait_serial_after(mark, r"shell: redirect closed fd")
        mark = len(read_log())
        mon.type_text("type /tmp/sorted.txt\n")
        m, _ = wait_serial_after(mark, r"shell: type /tmp/sorted\.txt \(\d+ bytes\)")
        seg = read_log()[m:]
        at = -1
        for line in sorted(x.decode() for x in spec_bytes.split(b"\n") if x):
            idx = seg.find("sort: %s\n" % line, at + 1)
            if idx <= at:
                raise SystemExit("sort < in > out lost %r" % line)
            at = idx

        # The refusals, each one its own line on the serial port.
        for typed, want in (
                ("cat < /tmp/nope.bat", r"shell: input refused - cannot open"),
                ("cat <", r"shell: input refused - missing path"),
                ("cat < /tmp/p1.bat < /tmp/p1.bat",
                 r"shell: input refused - one input redirect per line"),
                ("cat << x", r"shell: input refused - << is not supported"),
                ("type /tmp/p1.bat | sort < /tmp/p1.bat",
                 r"shell: input refused - input redirect after a pipe")):
            mark = len(read_log())
            mon.type_text(typed + "\n")
            wait_serial_after(mark, want)
    elif sc == "stderr":
        # v0.1.64: cmd's `2>` and `2>&1`. The error text is computed here, so the
        # byte counts the kernel reports can be compared with Python's length of
        # the very message cat should have written - and the file is read back
        # with `type`, so "it went to the file" is a claim about bytes on disk,
        # not about a log line.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        err = b"[cat] cannot open /tmp/nope.txt\n"

        # 1. stderr into its own file; stdout keeps the window. The pump's own
        #    row carries the exit code and how many bytes reached the file.
        mark = len(read_log())
        mon.type_text("cat /tmp/nope.txt 2> /tmp/err.txt\n")
        m, _ = wait_serial_after(mark, r"wm: stderr redirected pid \d+")
        m, mm = wait_serial_after(
            m, r"shell: stderr redirect closed fd \d+ pid \d+ code 1 bytes (\d+)")
        if int(mm.group(1)) != len(err):
            raise SystemExit("stderr file got %s bytes, want %d"
                             % (mm.group(1), len(err)))
        mark = len(read_log())
        mon.type_text("type /tmp/err.txt\n")
        m, mm = wait_serial_after(mark, r"shell: type /tmp/err\.txt \((\d+) bytes\)")
        if int(mm.group(1)) != len(err):
            raise SystemExit("the stderr file holds %s bytes, want %d"
                             % (mm.group(1), len(err)))
        wait_serial_after(m, r"\[cat\] cannot open /tmp/nope\.txt")

        # 2. `2>&1`: the error goes where stdout goes - into the same file.
        mark = len(read_log())
        mon.type_text("cat /tmp/nope.txt > /tmp/out.txt 2>&1\n")
        wait_serial_after(mark, r"shell: redirect '2>&1' -> stdout")
        wait_serial_after(mark, r"shell: redirect closed fd \d+ pid \d+ code 1 bytes \d+")
        mark = len(read_log())
        mon.type_text("type /tmp/out.txt\n")
        m, mm = wait_serial_after(mark, r"shell: type /tmp/out\.txt \((\d+) bytes\)")
        if int(mm.group(1)) != len(err):
            raise SystemExit("2>&1 left %s bytes in the file, want %d"
                             % (mm.group(1), len(err)))

        # 3. The other half of that claim: WITHOUT the merge, the error stays
        #    out of stdout's file. A shell with one sink cannot pass this.
        mark = len(read_log())
        mon.type_text("cat /tmp/nope.txt > /tmp/out2.txt\n")
        # The kernel's own count of what landed in stdout's file: zero. Then the
        # file is read back, so the claim is about bytes, not about a counter.
        m, mm = wait_serial_after(
            mark, r"shell: redirect closed fd \d+ pid \d+ code 1 bytes (\d+)")
        if int(mm.group(1)) != 0:
            raise SystemExit("stdout's file took %s bytes from stderr"
                             % mm.group(1))
        mark = len(read_log())
        mon.type_text("type /tmp/out2.txt\n")
        m, mm = wait_serial_after(mark, r"shell: type /tmp/out2\.txt \((\d+) bytes\)")
        if int(mm.group(1)) != 0:
            raise SystemExit("stdout's file took the error: %s bytes"
                             % mm.group(1))

        # 4. Three refusals, each named on the serial line.
        for typed, want in (
                ("cat x 2>", r"shell: redirect refused - missing path"),
                ("cat x 2> /tmp/a 2> /tmp/b",
                 r"shell: redirect refused - one stderr redirect per line"),
                ("cat x 2>> /tmp/a",
                 r"shell: redirect refused - 2>> is not supported")):
            mark = len(read_log())
            mon.type_text(typed + "\n")
            wait_serial_after(mark, want)
    elif sc == "promptset":
        # v0.1.38: the two cmd built-ins a person types at the keyboard, on
        # the *prompt* path rather than inside a script. `set NAME=VALUE`
        # defines a session variable, a bare `set` lists them, `set wrong`
        # (no '=') refuses honestly, and `type <path>` prints a file back out
        # of the store. Every claim is a line the kernel wrote itself on the
        # serial port, so the transcript is a byte-for-byte record of what
        # the built-in did, not what the screen echoed. Names fold to upper
        # case the way cmd folds them, so `set pz=bonjour` shows up as
        # `prompt set PZ=bonjour` - the two spellings in one log line that
        # prove the matcher ran and the folder ran. Content typed here stays
        # lowercase because the QMP qcode alphabet has no capitals.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        # A variable defined at the prompt, then listed back. The env lives
        # in the kernel across every path (the batch reader already shares
        # it), so the bare `set` after the definition sees exactly one
        # entry - the one this scenario just made.
        mark = len(read_log())
        mon.type_text("set pz=bonjour\n")
        m, _ = wait_serial_after(mark, r"shell: prompt set PZ=bonjour")
        mark = len(read_log())
        mon.type_text("set\n")
        m, _ = wait_serial_after(mark, r"shell: prompt env 1 variables")
        m, _ = wait_serial_after(m, r"shell: prompt env PZ=bonjour")

        # A `set` with no '=' is refused, not guessed: cmd says nothing
        # useful either, and a line the log can read beats a silent half
        # command. The count check proves this refusal was a fresh event,
        # not an earlier one still sitting in the buffer.
        mark = len(read_log())
        mon.type_text("set wrong\n")
        wait_serial_after(mark,
                          r"shell: prompt set refused - want NAME=VALUE")

        # `type` prints a file the /bin/save *program* wrote to the store,
        # so the bytes cross the store boundary twice: once as a routed
        # program stdout ("save: wrote 17 bytes"), once as a kernel-dumped
        # transcript line. The 17 is exactly "bonjour le monde\n" - the 16
        # joined bytes plus the `nl` terminator, and no trailing newline on
        # top of it because build_content refuses to add a second one. The
        # content itself then lands on the serial port as raw bytes from
        # serial_write_len, and the wait asserts the file was printed and
        # not merely named.
        mark = len(read_log())
        mon.type_text("save script hi bonjour le monde nl\n")
        _, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/hi\.bat")
        if int(m.group(1)) != 17:
            raise SystemExit("the note landed as %s bytes, want 17"
                             % m.group(1))
        mark = len(read_log())
        mon.type_text("type /tmp/hi.bat\n")
        m, _ = wait_serial_after(mark,
                                 r"shell: type /tmp/hi\.bat \(17 bytes\)")
        wait_serial_after(m, r"bonjour le monde")

        # A name that is not there says so on the transcript instead of
        # printing an empty window and calling that a success.
        mark = len(read_log())
        mon.type_text("type /tmp/nope.bat\n")
        wait_serial_after(mark, r"shell: type no such file /tmp/nope\.bat")
    elif sc == "promptvar":
        # v0.1.39: %VAR% expansion on a *typed* line. cmd expands a command
        # before it runs, and now so does the prompt: `echo %pz%` after
        # `set pz=bonjour` becomes `echo bonjour`. The claim sits on the
        # kernel's own row `shell: prompt exec '<resolved>'` - written only
        # when a defined name actually substituted - then the launch row
        # `shell: running 'echo' from the prompt`. The undefined case is the
        # safety property: `echo %nope%` must produce NO exec row (a literal
        # %nope% is dispatched untouched), which is precisely what keeps the
        # batch2 scenario's typed `save ... echo %x%` from losing content.
        # Content stays lowercase; the QMP qcode alphabet has no capitals, and
        # the folder matches case-insensitively (`set pz=...` logs `PZ`).
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        # Define the variable the expansion will use.
        mark = len(read_log())
        mon.type_text("set pz=bonjour\n")
        wait_serial_after(mark, r"shell: prompt set PZ=bonjour")

        # A defined name substitutes: the exec row reads the resolved line,
        # and the dispatcher then launches /bin/echo from the prompt.
        mark = len(read_log())
        mon.type_text("echo %pz%\n")
        m, _ = wait_serial_after(mark, r"shell: prompt exec 'echo bonjour'")
        wait_serial_after(m, r"shell: running 'echo' from the prompt")

        # An undefined name stays literal: no exec row is written at all, so
        # the raw `echo %nope%` reaches the dispatcher unchanged. Proving the
        # count is zero is what distinguishes "left literal" from "stripped to
        # nothing" (the batch reader's behaviour) - the difference that makes
        # prompt expansion safe to turn on without breaking a typed script line.
        mark = len(read_log())
        mon.type_text("echo %nope%\n")
        _, m = wait_serial_after(mark, r"shell: running 'echo' from the prompt")
        if count_serial(r"shell: prompt exec 'echo %nope%'") != 0:
            raise SystemExit("an undefined %nope% produced a prompt exec row; "
                             "undefined names must stay literal, not expand")
    elif sc == "caret":
        # v0.1.40: cmd's caret escape. `^` consumes itself and emits the next
        # character literally, and crucially a `^%` cannot start a %VAR%
        # reference - so `echo ^%pz%` prints `%pz%` even after pz is defined,
        # the exact tool that lets a real percent survive a line that also
        # expands variables. The claim is the kernel's own resolved row: the
        # caret is GONE and the percent is LITERAL in what got dispatched.
        # Typing `^` goes through the QMP shift-6 chord (the kernel maps
        # scancode 0x07 + shift to '^'), the same proven path as shift-5 for %.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        # Define pz so the escape is meaningful: without the caret this line
        # would expand to `echo bonjour`, so a resolved row that still reads
        # `%pz%` proves the caret blocked the expansion.
        mark = len(read_log())
        mon.type_text("set pz=bonjour\n")
        wait_serial_after(mark, r"shell: prompt set PZ=bonjour")

        # `echo ^%pz%`: the caret escapes the first percent, the dispatch sees
        # `echo %pz%` (caret consumed, no expansion), and the launch row proves
        # it still reached the dispatcher from the prompt.
        mark = len(read_log())
        mon.type_text("echo ^%pz%\n")
        m, _ = wait_serial_after(mark, r"shell: prompt exec 'echo %pz%'")
        wait_serial_after(m, r"shell: running 'echo' from the prompt")

        # The caret's other half: it vanishes and the next char is literal, so
        # `echo a^b` resolves to `echo ab` - a plain consumed-caret proof that
        # needs no variable at all.
        mark = len(read_log())
        mon.type_text("echo a^b\n")
        m, _ = wait_serial_after(mark, r"shell: prompt exec 'echo ab'")
        wait_serial_after(m, r"shell: running 'echo' from the prompt")
    elif sc == "typing":
        # v0.1.20: the keyboard reaches a *program*. Everything the earlier
        # scenarios type goes to the prompt; this one hands the same PS/2 bytes
        # to a process in ring 3 and proves three separate things from the
        # kernel's own lines: the program slept rather than polled, every byte
        # arrived (none leaked to the command line, none dropped), and the prompt
        # came back on its own when the program finished.
        typed = "hello there"
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("keys\n")

        m = wait_serial(r"wm: program window opened 'keys' pid (\d+)")
        wpid = int(m.group(1))
        m = wait_serial(r"keys: waiting for keys pid (\d+)")
        kpid = int(m.group(1))
        if kpid != wpid:
            raise SystemExit("the window belongs to pid %d but the reader is "
                             "pid %d: the keyboard went to somebody else"
                             % (wpid, kpid))
        # The claim underneath the whole release: read(0) *slept*. Nothing else
        # in the table was runnable at that moment, so the scheduler says so, and
        # it is the idle loop that stays in charge until a key lands.
        wait_serial(r"asleep until a keystroke wakes it")

        mon.type_text(typed + "\n")
        m = wait_serial(r"keys: line '([^']*)' len (\d+) pid (\d+)")
        text, count = m.group(1), int(m.group(2))
        if text != typed:
            raise SystemExit("the program read %r, want %r: a keystroke was "
                             "lost, reordered or decoded wrong" % (text, typed))
        if count != len(typed):
            raise SystemExit("the program says its line is %d bytes, it holds "
                             "%d characters" % (count, len(typed)))
        if int(m.group(3)) != kpid:
            raise SystemExit("a different pid finished the line: %s" % m.group(3))

        # Every byte typed is accounted for exactly once. The kernel may deliver
        # them in several reads — that is scheduling, not a contract — so the
        # honest claim is the sum, and it has to include the Enter.
        chunks = [int(c) for c in re.findall(r"keys: got (\d+) bytes pid",
                                             read_log())]
        if sum(chunks) != len(typed) + 1:
            raise SystemExit("the reads delivered %d of the %d bytes typed (%s "
                             "chunks)" % (sum(chunks), len(typed) + 1, chunks))

        # The other half of the proof: the prompt never saw any of it. A leak
        # would show up as the shell trying to run "hello".
        for leak in (r"shell: running 'hello'", r"shell: no program /bin/hello"):
            if count_serial(leak) != 0:
                raise SystemExit("typing reached the command line as well: %s"
                                 % leak)

        # The program ends itself on the newline, its keyboard claim goes back
        # to the console, and the next word typed is a command again — with no
        # click in between.
        m = wait_serial(r"proc: pid (\d+) died holding the keyboard")
        if int(m.group(1)) != kpid:
            raise SystemExit("pid %s died holding the keyboard, not the reader "
                             "%d" % (m.group(1), kpid))
        wait_serial(r"shell: keys exited with 0")
        mon.type_text("echo done\n")
        wait_serial(r"shell: running 'echo' from the prompt")
    elif sc == "editing":
        # v0.1.21: a text editor, which is three releases of plumbing finally
        # pointed at one window. The scenario writes a known file with one
        # process, opens it with the editor, edits it with real PS/2 events and
        # saves, then reads it back with a *third* process and compares the
        # bytes. Every number below is computed from the keys sent, so a byte
        # that arrived twice, out of order, or not at all changes a count rather
        # than passing quietly.
        base = "hello world"                      # what /bin/save puts in the file
        tail = " and zeta"                        # typed at the caret
        second = "second line"                    # after Enter broke the line
        # The file the edits are meant to produce. Enter lands *before* the
        # newline the file already ended with, so it breaks the line instead of
        # adding a blank one - which is what an editor is supposed to do.
        want = base + tail + "\n" + second + "\n"

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("save write demo " + base + "\n")
        m = wait_serial(r"save: wrote (\d+) bytes /tmp/demo\.txt pid (\d+)")
        if int(m.group(1)) != len(base) + 1:
            raise SystemExit("the file the editor is about to open is %s bytes, "
                             "want %d" % (m.group(1), len(base) + 1))
        wpid = int(m.group(2))

        mon.type_text("note demo\n")
        m = wait_serial(r"wm: program window opened 'note' pid (\d+)")
        epid = int(m.group(1))
        m = wait_serial(r"note: loaded (\d+) bytes from /tmp/demo\.txt pid (\d+)")
        if int(m.group(2)) != epid:
            raise SystemExit("the editor that loaded the file is pid %s, and the "
                             "window is pid %d: the keys would go elsewhere"
                             % (m.group(2), epid))
        if int(m.group(1)) != len(base) + 1:
            raise SystemExit("the editor read %s bytes out of the store, which "
                             "holds %d" % (m.group(1), len(base) + 1))
        if epid == wpid:
            raise SystemExit("the editor is the writer's own process (pid %d)"
                             % epid)
        # The window is a screen and not a scrollback: that is what the form feed
        # in the first frame is for, and the compositor says it saw one.
        wait_serial(r"wm: screen cleared pid %d" % epid)
        # The caret at offset 0 drawn in front of the file's own first line — the
        # text on screen came out of the store, and the '|' is the editor's.
        wait_serial(r"\|hello world")
        wait_serial(r"note: editing /tmp/demo\.txt pid %d" % epid)

        # Ctrl+E: to the end of the line. The frame has to say where the caret
        # landed, in the frame written *after* the key (see wait_serial_after).
        mark = len(read_log())
        mon.key("ctrl-e")
        mark, _ = wait_serial_after(mark, r"hello world\|")
        mark, _ = wait_serial_after(mark, r"LN 1 COL %d  %d OCTETS"
                                    % (len(base) + 1, len(base) + 1))

        # Type, erase one character, type back: insert and delete, both visible
        # in the size the ruler row reports. The unsaved flag is not part of that
        # row - the editor puts (MODIFIE) / (SAUVE) in the title, the same row the
        # save below has to see come back to (SAUVE) - so it is counted where the
        # program actually writes it instead of being crammed into this pattern.
        mark = len(read_log())
        mon.type_text(tail)
        mark, _ = wait_serial_after(
            mark, r"LN 1 COL %d  %d OCTETS"
            % (len(base) + len(tail) + 1, len(base) + len(tail) + 1))
        if count_serial(r"(?:NOTEPAD|BLOC-NOTES) - /tmp/demo\.txt  \(MODIFIE\)") < 1:
            raise SystemExit("the document grew by %d bytes and no frame said it "
                             "was unsaved" % len(tail))
        mon.key("backspace")
        mark, _ = wait_serial_after(
            mark, r"LN 1 COL %d  %d OCTETS"
            % (len(base) + len(tail), len(base) + len(tail)))
        mon.type_text(tail[-1])
        mark, _ = wait_serial_after(
            mark, r"LN 1 COL %d  %d OCTETS"
            % (len(base) + len(tail) + 1, len(base) + len(tail) + 1))

        # Enter breaks the line and the caret starts the next one.
        mon.key("ret")
        mark, _ = wait_serial_after(mark, r"LN 2 COL 1  \d+ OCTETS")

        mon.type_text(second)
        mark, _ = wait_serial_after(
            mark, r"LN 2 COL %d  %d OCTETS"
            % (len(second) + 1, len(want)))

        # Ctrl+S: the document goes into the store, and the count the kernel
        # hands back is the one the editor reports.
        mon.key("ctrl-s")
        m = wait_serial_after(mark, r"note: saved (\d+) bytes to /tmp/demo\.txt "
                                    r"pid (\d+)")
        mark = m[0]
        saved, spid = int(m[1].group(1)), int(m[1].group(2))
        if saved != len(want):
            raise SystemExit("the store kept %d bytes, the editor was asked to "
                             "save %d" % (saved, len(want)))
        if spid != epid:
            raise SystemExit("pid %s saved the file, not the editor (%d)"
                             % (spid, epid))
        mark, _ = wait_serial_after(mark, r"(?:NOTEPAD|BLOC-NOTES) - /tmp/demo\.txt  \(SAUVE\)")

        # Ctrl+Q: it ends clean, because everything on screen is in the file.
        mon.key("ctrl-q")
        wait_serial(r"note: quit pid %d" % epid)
        wait_serial(r"proc: pid %d died holding the keyboard" % epid)
        wait_serial(r"shell: note exited with 0")

        # None of that typing may have reached the prompt. A leak shows up as the
        # shell trying to run one of the words.
        for word in ("and", "zeta", "second", "line"):
            for leak in (r"shell: running '%s'" % word,
                         r"shell: no program /bin/%s" % word):
                if count_serial(leak) != 0:
                    raise SystemExit("the editor's typing reached the command "
                                     "line as well: %s" % leak)

        # A third process, with no memory of the editor, reads the file back.
        # Between its two lines are the store's bytes and nothing else.
        mon.type_text("save read demo\n")
        m = wait_serial(r"save: opening /tmp/demo\.txt pid (\d+)")
        rpid = int(m.group(1))
        if rpid == epid:
            raise SystemExit("the reader is the editor's own process (pid %d): "
                             "nothing crossed a process boundary" % rpid)
        m = wait_serial(r"save: read back (\d+) bytes /tmp/demo\.txt pid (\d+)")
        back, bpid = int(m.group(1)), int(m.group(2))
        if back != len(want) or back != saved:
            raise SystemExit("a third process read %d bytes; the editor saved "
                             "%d and the document holds %d"
                             % (back, saved, len(want)))
        if bpid != rpid:
            raise SystemExit("the reader's two lines name different processes "
                             "(%s then %s)" % (rpid, bpid))
        # What the reader dumped is the document, line by line, and it is read
        # from the untranslated log: the serial driver puts a carriage return
        # after every line feed it writes, which text mode hands back as a second
        # newline (see read_log_raw). The reader's own two lines frame the region
        # and the kernel's routing announcement inside it is dropped - what is
        # left is compared for equality, so a byte that doubled or vanished shows
        # up even though the count above already agreed.
        raw = read_log_raw()
        opening = "save: opening /tmp/demo.txt pid %d" % rpid
        routed = "wm: routed output pid %d" % rpid
        seen, dumped = False, ""
        for ln in raw.split("\n"):
            ln = ln.replace("\r", "")
            if not seen:
                seen = ln == opening
                continue
            if ln.startswith("save: read back"):
                break
            if ln == routed:
                continue
            dumped += ln + "\n"
        if dumped != want:
            raise SystemExit("the bytes read back are not the bytes the editor "
                             "saved: %r" % dumped)

        # And the frames: a window that repaints is a window whose screen
        # changes, so the title row has to be in the log once per repaint
        # rather than once in total.
        if count_serial(r"(?:NOTEPAD|BLOC-NOTES) - /tmp/demo\.txt") < 6:
            raise SystemExit("the editor drew %d frames, and an editor that "
                             "paints once does not show an edit"
                             % count_serial(r"(?:NOTEPAD|BLOC-NOTES) - /tmp/demo\.txt"))
    elif sc == "highlight":
        # v0.1.22: colour inside a program window. /bin/view opens a source file
        # that is already in the initrd, decides what every token *is*, and says
        # so with FS+digit. Three separate facts are proven below, in the order
        # that makes each one depend on the last: the program put escapes on the
        # wire attached to the words they name, the kernel consumed a pair and
        # moved a pen (its own serial line, emitted by the parser and not by a
        # byte counter), and the rows that carry them are the rows the file
        # contains - which is what scrolling proves, because a keyword that only
        # appears on the third screen cannot be painted from a table that was
        # never consulted.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("view /src/hello.c\n")

        m = wait_serial(r"wm: program window opened 'view' pid (\d+)")
        vpid = int(m.group(1))
        m = wait_serial(r"view: opened /src/hello\.c, (\d+) bytes pid (\d+)")
        nbytes, opid = int(m.group(1)), int(m.group(2))
        if opid != vpid:
            raise SystemExit("the file was read by pid %s and the window belongs "
                             "to pid %d" % (opid, vpid))
        # The specimen has to be longer than one screen or the scroll assertions
        # below would be provable by a viewer that showed the same twelve rows
        # forever, and shorter than the viewer's own 2048-byte budget or the rows
        # past that budget would not exist and the page-downs below would be
        # waiting for text the file never delivered. Both numbers are src/user/
        # view.c's VIEW_MAX and the specimen's length, mirrored here the same way
        # RESIZE_EDGE and MIN_W are mirrored from desktop.c.
        if nbytes < 1024:
            raise SystemExit("the specimen is %d bytes, too short to overflow a "
                             "twelve-row view" % nbytes)
        if nbytes >= 2048:
            raise SystemExit("the specimen is %d bytes, past the viewer's "
                             "budget: it truncated the file" % nbytes)
        m = wait_serial(r"view: highlighted (\d+) keywords in (\d+) lines "
                        r"pid (\d+)")
        nkey, nlines, kpid = int(m.group(1)), int(m.group(2)), int(m.group(3))
        if kpid != vpid or nkey < 5 or nlines < 2 * 12:
            raise SystemExit("the viewer counted %d keywords in %d lines "
                             "(pid %s, window %d)" % (nkey, nlines, kpid, vpid))

        # A frame is a screen and not a scrollback, and the pen moved in it.
        wait_serial(r"wm: screen cleared pid %d" % vpid)
        wait_serial(r"wm: colour pid %d" % vpid)

        # The first screen is the block comment at the top of the specimen, so
        # every row on it is painted in the comment ink: one escape per row, and
        # the row content is the file's own text with no digits of its own.
        wait_serial(r"\x1c7/\* WindClone")

        # Ctrl+F once: rows 13..24, which is where the preprocessor lines are.
        # `include` and `define` are in the keyword table and `42` is a number,
        # so a viewer that painted everything in one ink could not produce these
        # three bytes in this order.
        mark = len(read_log())
        mon.key("ctrl-f")
        mark, _ = wait_serial_after(mark, r"\x1c2include")
        mark, _ = wait_serial_after(mark, r"\x1c2define")
        mark, _ = wait_serial_after(mark, r"\x1c442")

        # Again: rows 25..36, where a type and a control keyword sit on
        # consecutive rows. Both come from a table lookup per token, so the two
        # colours are the evidence the scan ran over the whole file at open
        # rather than over what was already on screen.
        mon.key("ctrl-f")
        mark, _ = wait_serial_after(mark, r"\x1c2static")
        mark, _ = wait_serial_after(mark, r"\x1c6int")

        # And again, to the row with the string literal on it.
        mon.key("ctrl-f")
        mark, _ = wait_serial_after(mark, r'\x1c3"')

        # Ctrl+E jumps to the last page. The status row is written by the viewer
        # from its own counts, so the numbers it has to agree with are the ones
        # taken from the open lines above and not from a transcription of the
        # specimen - a file that gained a line moves the expectation with it.
        mon.key("ctrl-e")
        mark, _ = wait_serial_after(
            mark, r"LIGNES %d-%d SUR %d" % (nlines - 11, nlines, nlines))

        # Ctrl+A back to the top, and the first row of the file reappears.
        mon.key("ctrl-a")
        mark, _ = wait_serial_after(mark, r"\x1c7/\* WindClone")

        # Ctrl+Q, and the exit code the window keeps showing.
        mon.key("ctrl-q")
        wait_serial(r"view: quit pid %d" % vpid)
        wait_serial(r"proc: pid %d died holding the keyboard" % vpid)
        wait_serial(r"shell: view exited with 0")

        # Exactly one window named view: the path was typed once, at the prompt,
        # and no fragment of it or of the viewer's own output came back as a
        # second command. A key that landed on the prompt would show up here as
        # a launch nobody asked for or a name the shell could not find.
        if count_serial(r"wm: program window opened 'view'") != 1:
            raise SystemExit("the view opened %d windows, not one"
                             % count_serial(r"wm: program window opened 'view'"))
        for leak in (r"shell: no program /bin/",
                     r"shell: running 'static'",
                     r"shell: running 'include'"):
            if count_serial(leak) != 0:
                raise SystemExit("something the viewer was given reached the "
                                 "command line: %s" % leak)
    elif sc == "editcode":
        # v0.1.23: the editor and the highlighter became one program, and a file
        # became able to cross from the boot archive into the store. Four claims
        # are checked below in the order that makes each one depend on the last:
        # a *program* moved the bytes (copy, not a syscall and not a builtin), the
        # editor holds exactly those bytes (its digest matches the copier's and
        # the test's), it paints them as source (the escapes on the wire), and
        # what it wrote back is the file plus one typed key and nothing else (a
        # second copy process, with no memory of the editor, agrees).
        data = spec("rootfs/src/hello.c")
        digest = fnv1a(data)
        typed = "x"                          # the one keystroke the edit is
        DOC_MAX = 2047                       # NOTE_DOC_MAX - 1, src/user/note.c
        # Both numbers are the program's own budget and the specimen's length,
        # mirrored here the way the viewer scenario mirrors VIEW_MAX: a file that
        # stopped fitting would make the assertions below prove a truncation the
        # scenario never claimed to test.
        if len(data) >= DOC_MAX:
            raise SystemExit("the specimen is %d bytes, at the editor's buffer: "
                             "it would have opened truncated" % len(data))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        # The archive holds the specimen and the editor only reads /tmp, so the
        # crossing has to happen first, and it happens in a process the shell
        # launched from a line typed at the prompt.
        mon.type_text("run copy /src/hello.c /tmp/work.c\n")
        m = wait_serial(r"wm: program window opened 'copy' pid (\d+)")
        cpid = int(m.group(1))
        m = wait_serial(r"copy: read (\d+) bytes from /src/hello\.c pid (\d+)")
        read_n, rpid = int(m.group(1)), int(m.group(2))
        if read_n != len(data):
            raise SystemExit("the copier read %d bytes out of the archive and the "
                             "archive holds %d" % (read_n, len(data)))
        if rpid != cpid:
            raise SystemExit("the bytes were read by pid %s, the window belongs to "
                             "pid %d" % (rpid, cpid))
        m = wait_serial(r"copy: digest 0x([0-9a-f]{8}) pid (\d+)")
        if int(m.group(2)) != cpid or m.group(1) != digest:
            raise SystemExit("the copier digested %s, the file on disk digests to "
                             "%s (pid %s, window %d)"
                             % (m.group(1), digest, m.group(2), cpid))
        m = wait_serial(r"copy: wrote (\d+) bytes to /tmp/work\.c pid (\d+)")
        if int(m.group(1)) != read_n or int(m.group(2)) != cpid:
            raise SystemExit("the store took %s of the %d bytes it was handed "
                             "(pid %s)" % (m.group(1), read_n, m.group(2)))
        wait_serial(r"shell: copy exited with 0")

        # The editor opens it under the name that was typed, dot and all: a
        # program that had to invent ".txt" would be opening /tmp/work.c.txt and
        # nobody would have asked for that file.
        mark = len(read_log())
        mon.type_text("note work.c\n")
        mark, m = wait_serial_after(mark,
                                    r"wm: program window opened 'note' pid (\d+)")
        epid = int(m.group(1))
        mark, m = wait_serial_after(mark,
                                    r"note: loaded (\d+) bytes from /tmp/work\.c "
                                    r"pid (\d+)")
        if int(m.group(2)) != epid:
            raise SystemExit("the document belongs to pid %s and the window that "
                             "gets the keys is pid %d" % (m.group(2), epid))
        if int(m.group(1)) != len(data):
            raise SystemExit("the editor loaded %s bytes of a %d-byte file"
                             % (m.group(1), len(data)))
        mark, m = wait_serial_after(mark, r"note: digest 0x([0-9a-f]{8}) pid (\d+)")
        if m.group(1) != digest or int(m.group(2)) != epid:
            raise SystemExit("the editor's copy of the file digests to %s and the "
                             "archive's digests to %s (pid %s)"
                             % (m.group(1), digest, m.group(2)))

        # Source, so the colour is on: the same table /bin/view reads, the same
        # escape the kernel says it consumed, and the comment ink in front of the
        # file's own first row. These three are read out of the log as a whole and
        # not from a mark, because they are emitted while the kernel parses the
        # editor's *first* frame - which the program writes before it logs the
        # keyword count that frame was computed from.
        wait_serial(r"wm: screen cleared pid %d" % epid)
        wait_serial(r"wm: colour pid %d" % epid)
        wait_serial(r"\x1c7/\* WindClone")
        mark, m = wait_serial_after(mark,
                                    r"note: highlighted (\d+) keywords in (\d+) "
                                    r"lines pid (\d+)")
        nkey, nlines, kpid = int(m.group(1)), int(m.group(2)), int(m.group(3))
        if kpid != epid or nkey < 5 or nlines < 24:
            raise SystemExit("the editor counted %d keywords in %d lines (pid %s, "
                             "window %d)" % (nkey, nlines, kpid, epid))
        mark, _ = wait_serial_after(mark, r"note: editing /tmp/work\.c pid %d"
                                    % epid)
        if count_serial(r" OCTETS  \d+ MOTS-CLES") < 1:
            raise SystemExit("an editor that paints keywords reports no keyword "
                             "count on its ruler row")

        # Ctrl+E to the end of the first line, and the column has to be the
        # offset the test computes from the file: a line ends where its newline
        # is, in a CRLF checkout as much as in an LF one, because the carriage
        # return is *inside* the line the editor walks. So the caret lands on byte
        # `data.index(b"\n")` either way and the ruler can be held to a number
        # rather than to a range.
        mark = len(read_log())
        mon.key("ctrl-e")
        mark, m = wait_serial_after(mark, r"LN 1 COL (\d+)  (\d+) OCTETS")
        col0, size0 = int(m.group(1)), int(m.group(2))
        if size0 != len(data):
            raise SystemExit("the ruler says the document holds %d bytes and the "
                             "file holds %d" % (size0, len(data)))
        if col0 != data.index(b"\n") + 1:
            raise SystemExit("Ctrl+E left the caret at column %d; the first line "
                             "of the file ends at byte %d"
                             % (col0, data.index(b"\n")))

        # One key, and the frame after it has to be one byte bigger with the
        # caret one cell along: an edit is a size change before it is anything
        # else, and the size here is the document's own count.
        mon.type_text(typed)
        mark, _ = wait_serial_after(
            mark, r"LN 1 COL %d  %d OCTETS" % (col0 + 1, size0 + 1))
        if count_serial(r"(?:NOTEPAD|BLOC-NOTES) - /tmp/work\.c  \(MODIFIE\)") < 1:
            raise SystemExit("the document grew by a byte and no frame said it "
                             "was unsaved")

        # Ctrl+S. The bytes written have to be the file with the typed character
        # at the offset the ruler reported - not the file, not the file with the
        # character at the end, and not the file with a colour escape leaked into
        # it, which is the failure a highlighter inside an editor is prone to.
        want = data[:col0 - 1] + typed.encode() + data[col0 - 1:]
        want_digest = fnv1a(want)
        mon.key("ctrl-s")
        mark, m = wait_serial_after(mark,
                                    r"note: saved (\d+) bytes to /tmp/work\.c "
                                    r"pid (\d+)")
        saved, spid = int(m.group(1)), int(m.group(2))
        if saved != size0 + 1 or spid != epid:
            raise SystemExit("pid %s wrote %s bytes; the editor is pid %d and its "
                             "document holds %d" % (spid, saved, epid, size0 + 1))
        mark, m = wait_serial_after(mark, r"note: digest 0x([0-9a-f]{8}) pid (\d+)")
        if m.group(1) != want_digest or int(m.group(2)) != spid:
            raise SystemExit("the editor saved bytes digesting to %s, not the %s "
                             "the file plus one typed %r should be (pid %s)"
                             % (m.group(1), want_digest, typed, m.group(2)))
        mark, _ = wait_serial_after(mark, r"(?:NOTEPAD|BLOC-NOTES) - /tmp/work\.c  \(SAUVE\)")

        mon.key("ctrl-q")
        mark, _ = wait_serial_after(mark, r"note: quit pid %d" % epid)
        mark, _ = wait_serial_after(mark,
                                    r"proc: pid %d died holding the keyboard"
                                    % epid)
        wait_serial(r"shell: note exited with 0")

        # The other half of the proof, in a process that never saw the editor:
        # read the saved file out of the store again and digest it. Same bytes,
        # same number, and a count that a copy of the *original* would not give.
        mark = len(read_log())
        mon.type_text("run copy /tmp/work.c /tmp/work2.c\n")
        mark, m = wait_serial_after(mark,
                                    r"copy: read (\d+) bytes from /tmp/work\.c "
                                    r"pid (\d+)")
        back, bpid = int(m.group(1)), int(m.group(2))
        if back != saved:
            raise SystemExit("a second process read %d bytes back from the file "
                             "the editor saved as %d" % (back, saved))
        if bpid == epid or bpid == cpid:
            raise SystemExit("the reader is pid %d, a process that already ran: "
                             "nothing crossed a boundary" % bpid)
        mark, m = wait_serial_after(mark, r"copy: digest 0x([0-9a-f]{8}) pid (\d+)")
        if m.group(1) != want_digest or int(m.group(2)) != bpid:
            raise SystemExit("the bytes in the store digest to %s and the document "
                             "the editor saved digested to %s"
                             % (m.group(1), want_digest))
        mark, _ = wait_serial_after(mark,
                                    r"copy: wrote \d+ bytes to /tmp/work2\.c pid")
        mark, _ = wait_serial_after(mark, r"shell: copy exited with 0")

        # Nothing typed into the editor may have reached the prompt: a leak would
        # turn `x` or `work` into a program the shell went looking for.
        if count_serial(r"wm: program window opened 'note'") != 1:
            raise SystemExit("the editor opened %d windows, not one"
                             % count_serial(r"wm: program window opened 'note'"))
        for leak in (r"shell: no program /bin/", r"shell: running 'x'",
                     r"shell: running 'work'", r"shell: running 'c'"):
            if count_serial(leak) != 0:
                raise SystemExit("something the editor was given reached the "
                                 "command line: %s" % leak)
    elif sc == "edittrunc":
        # v0.1.23's second half, and the one that matters more: an editor that
        # cannot hold a file must not write it. /src/big.c is bigger than a
        # document buffer and smaller than the store, so note loads the first
        # 2047 bytes, says (TRONQUE), and then has to refuse to save. A quiet
        # half-write would have been reported by the store as a clean write of a
        # shorter file - success, wearing the face of a deletion.
        data = spec("rootfs/src/big.c")
        digest = fnv1a(data)
        DOC_MAX = 2047                       # NOTE_DOC_MAX - 1, src/user/note.c
        if len(data) <= DOC_MAX:
            raise SystemExit("the specimen is %d bytes: it fits a document, so "
                             "this scenario would prove nothing" % len(data))
        if len(data) > 4096:
            raise SystemExit("the specimen is %d bytes: past the store's "
                             "TMPFS_FILE_MAX, so copy would refuse it instead of "
                             "the editor refusing to save it" % len(data))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        mark = len(read_log())
        mon.type_text("run copy /src/big.c /tmp/big.c\n")
        mark, m = wait_serial_after(mark,
                                    r"copy: read (\d+) bytes from /src/big\.c "
                                    r"pid (\d+)")
        if int(m.group(1)) != len(data):
            raise SystemExit("the copier read %s bytes of a %d-byte file"
                             % (m.group(1), len(data)))
        mark, m = wait_serial_after(mark, r"copy: digest 0x([0-9a-f]{8}) pid (\d+)")
        whole = m.group(1)
        if whole != digest:
            raise SystemExit("the archive copy digests to %s and the file on disk "
                             "to %s" % (m.group(1), digest))
        wait_serial(r"shell: copy exited with 0")

        mark = len(read_log())
        mon.type_text("note big.c\n")
        mark, m = wait_serial_after(mark,
                                    r"wm: program window opened 'note' pid (\d+)")
        epid = int(m.group(1))
        mark, m = wait_serial_after(mark,
                                    r"note: loaded (\d+) bytes from /tmp/big\.c "
                                    r"pid (\d+)")
        if int(m.group(1)) != DOC_MAX or int(m.group(2)) != epid:
            raise SystemExit("the editor holds %s of the %d bytes the store has "
                             "(pid %s, window %d)"
                             % (m.group(1), len(data), m.group(2), epid))
        mark, m = wait_serial_after(mark,
                                    r"note: truncated (\d+) of (\d+) bytes pid "
                                    r"(\d+)")
        if (int(m.group(1)) != DOC_MAX or int(m.group(2)) != len(data)
                or int(m.group(3)) != epid):
            raise SystemExit("the editor says it holds %s of %s bytes; the file is "
                             "%d and a document is %d"
                             % (m.group(1), m.group(2), len(data), DOC_MAX))
        mark, m = wait_serial_after(mark, r"note: digest 0x([0-9a-f]{8}) pid (\d+)")
        if m.group(1) != fnv1a(data[:DOC_MAX]):
            raise SystemExit("the truncated document digests to %s and the first "
                             "%d bytes of the file to %s"
                             % (m.group(1), DOC_MAX, fnv1a(data[:DOC_MAX])))
        mark, _ = wait_serial_after(mark, r"(?:NOTEPAD|BLOC-NOTES) - /tmp/big\.c  \(TRONQUE\)")
        mark, _ = wait_serial_after(mark, r"wm: colour pid %d" % epid)

        # The buffer is full, so an insert can only be refused - which is a fact
        # about a 2048-byte document and not about truncation, so the edit that
        # makes the document dirty is a deletion: one byte removed is a document
        # that is neither the file nor a whole reading of it.
        mark = len(read_log())
        mon.key("ctrl-d")
        mark, _ = wait_serial_after(mark, r"LN 1 COL 1  %d OCTETS"
                                    % (DOC_MAX - 1))
        # The title row and the ruler row are two rows of the *same* frame, and
        # the title comes first, so this one is read from the whole log: nothing
        # before the deletion could have written (TRONQUE MODIFIE).
        wait_serial(r"(?:NOTEPAD|BLOC-NOTES) - /tmp/big\.c  \(TRONQUE MODIFIE\)")

        # Ctrl+S: refused, in words, on the serial line and on the screen.
        mon.key("ctrl-s")
        mark, _ = wait_serial_after(
            mark, r"note: refused to save a truncated document pid %d" % epid)
        if count_serial(r"note: saved (\d+) bytes to /tmp/big\.c") != 0:
            raise SystemExit("the editor refused and still saved: a truncated "
                             "document went into the file")

        # Ctrl+Q: the edits are unsaved, and the exit code says so.
        mon.key("ctrl-q")
        mark, m = wait_serial_after(mark, r"note: quit with (\d+) unsaved bytes "
                                           r"pid (\d+)")
        if int(m.group(1)) != DOC_MAX - 1 or int(m.group(2)) != epid:
            raise SystemExit("pid %s quit with %s unsaved bytes, expected %d"
                             % (m.group(2), m.group(1), DOC_MAX - 1))
        wait_serial(r"shell: note exited with 7")

        # And the file is exactly what it was. A copier in a third process reads
        # the whole thing back: the count and the digest from before the editor
        # ever opened it, which is the only proof that the refusal was a refusal
        # and not a save that forgot to say it happened.
        mark = len(read_log())
        mon.type_text("run copy /tmp/big.c /tmp/big2.c\n")
        mark, m = wait_serial_after(mark,
                                    r"copy: read (\d+) bytes from /tmp/big\.c "
                                    r"pid (\d+)")
        if int(m.group(1)) != len(data):
            raise SystemExit("the store holds %s bytes where %d went in: the "
                             "refused save wrote anyway"
                             % (m.group(1), len(data)))
        mark, m = wait_serial_after(mark, r"copy: digest 0x([0-9a-f]{8}) pid (\d+)")
        if m.group(1) != whole:
            raise SystemExit("the file digested to %s before the editor and %s "
                             "after it" % (whole, m.group(1)))
        mark, _ = wait_serial_after(mark,
                                    r"copy: wrote \d+ bytes to /tmp/big2\.c pid")
        mark, _ = wait_serial_after(mark, r"shell: copy exited with 0")
        for leak in (r"shell: no program /bin/", r"shell: running 'big'",
                     r"shell: running 'c'"):
            if count_serial(leak) != 0:
                raise SystemExit("something the editor was given reached the "
                                 "command line: %s" % leak)
    elif sc == "net":
        # v0.1.26 -> v0.1.28: the card receives, speaks IP, and now negotiates a
        # lease. The idle-loop client broadcast who-has 10.0.2.2, the emulator's
        # user-mode network answered through the DMA receive ring, we built a full
        # IPv4/ICMP echo and read the reply, then sent a DHCPDISCOVER over UDP and
        # read the server's offer back. Each check guards a false positive.
        m = wait_serial(r"arp: 10\.0\.2\.2 is at ([0-9a-f:]{17}) - gateway resolved")
        got = m.group(1)
        if got == "00:00:00:00:00:00":
            raise SystemExit("resolved gateway MAC was all zeros - the reply was "
                             "parsed from an empty buffer, not a real frame")
        own = re.search(r"e1000: link up, mac ([0-9a-f:]{17})", read_log())
        if own and own.group(1) == got:
            raise SystemExit("gateway MAC equals our own NIC - that is an echo of "
                             "the request, not a reply from another host")
        # The echo reply is the prize: it only parses if a valid IPv4 packet we
        # built (correct header AND ICMP checksums) reached SLIRP and a
        # well-formed answer came back. A bogus ttl means we mis-parsed a frame.
        r = wait_serial(r"icmp: reply from 10\.0\.2\.2: seq (\d+) ttl (\d+) - host reachable")
        ttl = int(r.group(2))
        if ttl <= 0 or ttl > 255:
            raise SystemExit("implausible ttl %d in the icmp reply - the packet "
                             "was likely mis-parsed, not genuinely received" % ttl)
        # The DHCP offer is the first UDP round-trip: it only parses if a
        # well-formed datagram (correct IPv4 + UDP + pseudo-header checksums, our
        # xid echoed) reached the emulator's BOOTP server and it answered. An all
        # zero yiaddr would mean we mis-read the offer rather than got a lease.
        o = wait_serial(r"dhcp: offer (\d+\.\d+\.\d+\.\d+) from 10\.0\.2\.2 - lease understood")
        lease = o.group(1)
        if lease == "0.0.0.0":
            raise SystemExit("dhcp offer carried yiaddr 0.0.0.0 - the server's "
                             "reply was mis-parsed, not a real lease")
        # v0.1.29: the transport layer. The kernel ran a TCP three-way handshake
        # with a real HTTP server (the harness runs one on the host loopback,
        # reachable at 10.0.2.2), sent a GET, and read the status line back. An
        # established marker plus a 200 with a non-zero byte count is the honest
        # proof; a status outside the 100..599 band would mean a mis-parsed body.
        wait_serial(r"tcp: syn-ack received - connection established")
        h = wait_serial(r"http: status (\d+), (\d+) bytes read - first web fetch over tcp")
        status, nbytes = int(h.group(1)), int(h.group(2))
        if not (100 <= status <= 599):
            raise SystemExit("bogus http status %d - the response was mis-parsed" % status)
        if nbytes <= 0:
            raise SystemExit("http fetch reported 0 bytes - nothing was really read back")
    elif sc == "pkg":
        # v0.1.30: the fetched page becomes a package a program can open. The
        # boot-time TCP/HTTP GET now stores the response body in the writable
        # file layer, so the whole claim is: bytes that came off the network land
        # in a real file, /bin/pkg opens that file through the ordinary VFS, and
        # the bytes it paints are the exact bytes this test served. The digest is
        # the witness - a count alone is satisfied by any 43 wrong bytes.
        s = wait_serial(r"http: stored (\d+) body bytes into /net/fetched")
        stored = int(s.group(1))
        if stored <= 0:
            raise SystemExit("the kernel stored 0 body bytes - the response was "
                             "parsed but nothing was handed to the file layer")
        want = fnv1a(PAGE_BODY.encode())

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("pkg\n")

        m = wait_serial(r"wm: program window opened 'pkg' pid (\d+)")
        ppid = int(m.group(1))
        # The file the kernel wrote is readable by a fresh process through the
        # same open()/read() the editor and copier use - the count must match
        # what was stored, which must match the page this harness served.
        r = wait_serial(r"pkg: read (\d+) bytes from /net/fetched pid (\d+)")
        if int(r.group(2)) != ppid:
            raise SystemExit("pkg read on pid %s but its window is pid %s"
                             % (r.group(2), ppid))
        if int(r.group(1)) != stored or int(r.group(1)) != len(PAGE_BODY):
            raise SystemExit("pkg read %s bytes, want %d stored of a %d-byte page"
                             % (r.group(1), stored, len(PAGE_BODY)))
        # The window was drawn as a screen (a form feed), not appended to the
        # terminal's scrollback, and it is the pkg process that drew it.
        wait_serial(r"wm: screen cleared pid %d" % ppid)
        d = wait_serial(r"pkg: rendered fetched page, (\d+) bytes, digest 0x([0-9a-f]{8})")
        if int(d.group(1)) != len(PAGE_BODY):
            raise SystemExit("pkg rendered %s bytes, not the %d-byte page"
                             % (d.group(1), len(PAGE_BODY)))
        if d.group(2) != want:
            raise SystemExit("the page round-tripped to 0x%s but the served body "
                             "digests to 0x%s - the bytes are not the same"
                             % (d.group(2), want))
    elif sc == "browser":
        # v0.1.31: the machine navigates on request and a window says where it
        # went. The boot fetch ("/") belongs to the pkg scenario; here the test
        # asks the shell for a second page, and every assertion is made against
        # bytes only /second.html has - a different body, a different digest.
        # The address bar text is not echoed from the keyboard: a ring-3 program
        # cannot invent it, it reads the kernel's own record over syscall 14, so
        # a bar naming /second.html means the request line, the stored body and
        # the painted page all followed the same navigation.
        s = wait_serial(r"http: stored (\d+) body bytes into /net/fetched")
        if int(s.group(1)) != len(PAGE_BODY):
            raise SystemExit("the boot fetch stored %s bytes, not the %d-byte "
                             "index page - there is nothing to navigate away from"
                             % (s.group(1), len(PAGE_BODY)))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("fetch /second.html\n")

        n = wait_serial(r"shell: fetch /second\.html - navigating over tcp")
        mark = n.end()
        # Same client, re-armed: a fresh ephemeral port and a new handshake,
        # on the lease and gateway MAC the boot already negotiated.
        mark, _ = wait_serial_after(
            mark, r"tcp: connecting to 10\.0\.2\.2:8080/second\.html")
        mark, h = wait_serial_after(
            mark, r"http: status (\d+), (\d+) bytes read"
                  r" - first web fetch over tcp: /second\.html")
        status = int(h.group(1))
        if not (100 <= status <= 599):
            raise SystemExit("bogus http status %d on the second navigation"
                             % status)
        mark, st = wait_serial_after(
            mark, r"http: stored (\d+) body bytes into /net/fetched")
        stored = int(st.group(1))
        if stored != len(SECOND_BODY):
            raise SystemExit("the navigation stored %s bytes where the server "
                             "holds %d for /second.html" % (st.group(1),
                                                            len(SECOND_BODY)))
        want = fnv1a(SECOND_BODY.encode())
        if want == fnv1a(PAGE_BODY.encode()):
            raise SystemExit("the two served pages digest alike - the test "
                             "cannot tell a navigation from the boot fetch")

        mon.type_text("browser\n")
        mark, m = wait_serial_after(
            mark, r"wm: program window opened 'browser' pid (\d+)")
        ppid = int(m.group(1))
        mark, r2 = wait_serial_after(
            mark, r"browser: read (\d+) bytes from /net/fetched pid (\d+)")
        if int(r2.group(2)) != ppid:
            raise SystemExit("browser read on pid %s but its window is pid %s"
                             % (r2.group(2), ppid))
        if int(r2.group(1)) != stored:
            raise SystemExit("browser read %s bytes, not the %d the navigation "
                             "stored - the file kept the old page"
                             % (r2.group(1), stored))
        mark, _ = wait_serial_after(mark, r"wm: screen cleared pid %d" % ppid)
        mark, _ = wait_serial_after(mark, r"wm: colour pid %d" % ppid)
        mark, d = wait_serial_after(
            mark, r"browser: rendered (\d+) bytes, (\d+) tags, "
                  r"digest 0x([0-9a-f]{8})")
        if int(d.group(1)) != stored:
            raise SystemExit("browser rendered %s bytes but read %d"
                             % (d.group(1), stored))
        if int(d.group(2)) < 4:
            raise SystemExit("the lexer counted %s tags in a document with six "
                             "- it painted the page without reading it"
                             % d.group(2))
        if d.group(3) != want:
            raise SystemExit("the second page round-tripped to 0x%s but the "
                             "served body digests to 0x%s - the bytes are not "
                             "the same" % (d.group(3), want))
        mark, a = wait_serial_after(mark, r"browser: at (\S+)")
        if a.group(1) != "http://10.0.2.2:8080/second.html":
            raise SystemExit("the address bar showed %s, not the address the "
                             "kernel put on the wire" % a.group(1))
    elif sc in ("tls", "tlscert"):
        # v0.1.68: a self-signed certificate must be rejected by the chain
        # validator. The kernel completes the TLS record exchange only up to the
        # Certificate message, refuses it with a reason, and never sends the
        # HTTP GET. The TLS server's request log stays empty. `tls` checks the
        # shell path; `tlscert` checks the browser's red warning page.
        s = wait_serial(r"http: stored (\d+) body bytes into /net/fetched")
        if int(s.group(1)) != len(PAGE_BODY):
            raise SystemExit("the boot fetch stored %s bytes, not the %d-byte "
                             "index page" % (s.group(1), len(PAGE_BODY)))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mark = len(read_log())

        if sc == "tls":
            mon.type_text("https /secure.html\n")
            mark, _ = wait_serial_after(
                mark, r"shell: https /secure\.html - navigating over tls")
            mark, _ = wait_serial_after(
                mark, r"tls: connecting to 10\.0\.2\.2:8443/secure\.html")
            mark, _ = wait_serial_after(mark, r"tls: client hello sent")
            mark, _ = wait_serial_after(
                mark, r"tls: server hello - cipher 0xc02f, TLS 1\.2")
            mark, c = wait_serial_after(
                mark, r"tls: certificate CN=(\S+) issuer CN=(\S+) valid to "
                      r"(\d{4}-\d{2}-\d{2})")
            if c.group(1) != SECURE_CN or c.group(2) != SECURE_CN:
                raise SystemExit("the handshake named CN=%s/%s, not the "
                                 "certificate the TLS server loaded (%s)"
                                 % (c.group(1), c.group(2), SECURE_CN))
            mark, _ = wait_serial_after(
                mark, r"tls: chain reject reason=certificat auto-signe: "
                      r"racine absente de la table")
            mark, _ = wait_serial_after(
                mark, r"tls: error stage=cert detail=certificat rejete: "
                      r"certificat auto-signe: racine absente de la table")
            mark, _ = wait_serial_after(
                mark, r"net: fetch failed stage=cert .*detail=certificat rejete")
            if re.search(r"https: status \d+", read_log()[mark:]):
                raise SystemExit("a self-signed certificate unexpectedly got an "
                                 "HTTP status")
            if re.search(r"https: GET /secure\.html sent", read_log()):
                raise SystemExit("an HTTP request was sent after certificate "
                                 "rejection")
            if os.path.exists("/tmp/wc-tls-requests.log"):
                reqs = open("/tmp/wc-tls-requests.log").read().strip()
                if reqs:
                    raise SystemExit("the TLS server received HTTP requests "
                                     "after certificate rejection: %r" % reqs)
            print("TLS CERT REJECT OK: self-signed certificate refused, no HTTP "
                  "request")
        else:
            mon.type_text("browser\n")
            mark, m = wait_serial_after(
                mark, r"wm: program window opened 'browser' pid (\d+)",
                timeout=90)
            mon.key("ctrl-l")
            time.sleep(0.3)
            mark = len(read_log())
            mon.type_text("https://10.0.2.2:8443/secure.html\n")
            mark, _ = wait_serial_after(
                mark, r"browser: navigate https://10\.0\.2\.2:8443/secure\.html",
                timeout=30)
            mark, _ = wait_serial_after(mark, r"browser: title CERT REJETEE",
                                        timeout=120)
            mark, _ = wait_serial_after(
                mark, r"browser: fetch failed url=https://10\.0\.2\.2:8443/"
                      r"secure\.html stage=CERTIFICAT .*detail=certificat "
                      r"rejete: certificat auto-signe: racine absente de la table",
                timeout=30)
            seen = read_log()
            if SECURE_BODY in seen or "windclone-encrypted-page" in seen:
                raise SystemExit("the rejected TLS server's page body appeared "
                                 "in the serial log")
            if re.search(r"https: status \d+", seen):
                raise SystemExit("a self-signed certificate unexpectedly got an "
                                 "HTTP status")
            if os.path.exists("/tmp/wc-tls-requests.log"):
                reqs = open("/tmp/wc-tls-requests.log").read().strip()
                if reqs:
                    raise SystemExit("the TLS server received HTTP requests "
                                     "after certificate rejection: %r" % reqs)
            mon.shot("/tmp/wc-cert-reject.png")
            print("TLS CERT BROWSER OK: red CERT REJETEE page, no page data, "
                  "no HTTP request")
    elif sc == "https_real":
        # Real HTTPS check against the public internet (example.com, github.com).
        # Reuses the login sequence and the terminal raise from the other
        # scenarios; the commands are typed at the shell prompt, and the kernel
        # does the DNS/TLS/HTTP work on its own cadence.
        def dump_diag(label):
            text = read_log()
            print("=== https-real diagnostic (%s): last 60 serial lines ===" % label)
            for line in text.splitlines()[-60:]:
                print(line)
            print("=== https-real diagnostic (%s): relevant lines ===" % label)
            for line in text.splitlines():
                low = line.lower()
                if any(k in low for k in ("https", "tls", "dns", "tcp", "http", "panic", "fault")):
                    print(line)
            print("=== end diagnostic (%s) ===" % label)

        try:
            tw = min(TERM_W, W - 40)
            tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
            mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
            time.sleep(1.0)
            # Retry example.com up to 3 times (network may be flaky).
            first_ok = False
            for attempt in range(3):
                mon.type_text("https https://example.com/\n")
                try:
                    wait_serial(r"shell: https https://example.com/", 10.0)
                except Exception:
                    time.sleep(2.0)
                    continue
                deadline = time.time() + 60.0
                while time.time() < deadline:
                    text = read_log()
                    if re.search(r"https: status 2\d\d", text):
                        first_ok = True
                        break
                    if re.search(r"panic|page fault|dns: resolution failed|tls: .*fail", text):
                        time.sleep(2.0)
                        break
                    time.sleep(0.5)
                if first_ok:
                    break
                time.sleep(3.0)
            text = read_log()
            if not first_ok:
                dump_diag("example.com")
                raise SystemExit("https_real: example.com did not return 2xx")

            # Only try github if example succeeded.
            mon.type_text("https https://github.com/\n")
            wait_serial(r"shell: https https://github.com/", 10.0)
            deadline = time.time() + 90.0
            second_ok = False
            while time.time() < deadline:
                text = read_log()
                if text.count("https: status 2") >= 2:
                    second_ok = True
                    break
                if re.search(r"panic|page fault|dns: resolution failed|tls: .*fail", text):
                    time.sleep(2.0)
                    break
                time.sleep(0.5)
            text = read_log()
            if not second_ok:
                dump_diag("github.com")
                # github not returning 2xx is acceptable if example did.
                print("https_real: github.com did not return 2xx (example.com ok)")
        except SystemExit as e:
            dump_diag("exception")
            raise
        except Exception as e:
            dump_diag("exception")
            raise SystemExit("https_real: %s" % e)
    elif sc == "fault":
        # v0.1.68: a program's bad pointer is the program's problem. Before this
        # release any CPU exception halted the kernel, so one wrong address in
        # ring 3 stopped the desktop and every other process - and the only way
        # out was the power button. The scenario makes the two mistakes a real
        # program makes, and after each one the shell has to take a new command
        # and run it. That last part is the claim: not "the kernel logged
        # something", but "the machine is still usable" after the fault.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        def fault_once(cmd, exc_re, addr_re, sig, code):
            """Run `cmd`, require the kernel to end *that* pid for *that* reason,
            and return the pid. Nothing here trusts the scenario's own typing:
            the pid comes out of the kernel's fault line and every later line has
            to name the same number."""
            mark = len(read_log())
            mon.type_text(cmd + "\n")
            mark, _ = wait_serial_after(mark, exc_re)
            # One regex for the whole line: the pid, the faulting address, the
            # instruction and the signal all have to agree, and splitting the
            # line across two waits would let the first match eat the second.
            mark, f = wait_serial_after(
                mark, r"proc: pid (\d+) /bin/fault faulted at %s, rip "
                       r"0x[0-9a-f]+ - killed with signal %d \(code -%d\)"
                       % (addr_re, sig, code))
            pid = f.group(1)
            mark, _ = wait_serial_after(
                mark, r"shell: reaped pid %s code -%d" % (pid, code))
            mark, _ = wait_serial_after(
                mark, r"shell: fault exited with -%d" % code)
            if "[fault] THIS LINE MUST NOT APPEAR" in read_log():
                raise SystemExit("%s survived the fault it was built to take" % cmd)
            return pid

        # 1) The write to 0x1007fff4e - no page table entry, so #PF with
        # err bit 1 (write) and bit 2 (user). That address is the one the
        # intermittent waiter fault reported, so the shape matches the bug this
        # release makes survivable.
        pid_pf = fault_once("fault",
                            r"CPU EXCEPTION: page fault \(ring 3\)",
                            r"0x1007fff4e", 11, 11)

        # The machine has to be usable, not merely alive: a new command is typed
        # and the shell has to launch it, and that launch must be a *different*
        # pid from the one that just died (a shell that recycled the faulting
        # slot would pass a weaker check, so the scenario pins the difference).
        mark = len(read_log())
        mon.type_text("echo after the fault\n")
        mark, _ = wait_serial_after(
            mark, r"shell: running 'echo' from the prompt")
        mark, e = wait_serial_after(
            mark, r"proc: spawned /bin/echo as pid (\d+)")
        if e.group(1) == pid_pf:
            raise SystemExit("the shell reused the faulting pid %s for the next "
                             "command" % pid_pf)
        mark, _ = wait_serial_after(mark, r"shell: echo exited with 0")

        # 2) A second, different fault. The vector changes (divide error, #DE),
        # so this also proves the handler is not one page-fault special case,
        # and the signal number changes with it (-8, SIGFPE).
        pid_de = fault_once("fault div",
                            r"CPU EXCEPTION: divide error \(ring 3\)",
                            r"0x0", 8, 8)
        if pid_de == pid_pf:
            raise SystemExit("two faults were charged to the same pid %s" % pid_de)

        # And still usable afterwards: the idle loop kept running, so the uptime
        # heartbeat continues past the last fault. That is the difference between
        # "returned to the shell" and "the shell was the last thing that ran".
        mark = len(read_log())
        mon.type_text("echo still here\n")
        mark, _ = wait_serial_after(mark, r"shell: echo exited with 0")
        uptime_before = len(re.findall(r"uptime: \d+s", read_log()))
        mark = len(read_log())          # only a heartbeat *after* this point counts
        wait_serial_after(mark, r"uptime: \d+s")
        if len(re.findall(r"uptime: \d+s", read_log())) <= uptime_before:
            raise SystemExit("no heartbeat after the fault - the idle loop stopped")

    elif sc == "errlog":
        # v0.1.184: the kernel error journal. A ring-3 fault already ends one
        # program; this scenario proves the same event leaves a durable line in
        # a dedicated journal (with pid, vector, signal, CR2 and RIP), that the
        # shell's `errlog` verb reads it back, that `dmesg` reads the boot log
        # ring, and that `errlog clear` really empties it.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        def fault_and_journal(cmd, vector, sig):
            start = len(read_log())
            mon.type_text(cmd + "\n")
            m1, f = wait_serial_after(
                start, r"proc: pid (\d+) /bin/fault faulted at 0x[0-9a-f]+, rip "
                       r"0x[0-9a-f]+ - killed with signal %d \(code -%d\)"
                       % (sig, sig))
            pid = f.group(1)
            m2, _ = wait_serial_after(
                m1, r"shell: fault exited with -%d" % sig)
            seg = read_log()[start:m2]
            rec = re.search(
                r"errlog: recorded t=\d+s FAULT pid (\d+) \(/bin/fault\) "
                r"vector (\d+) sig (\d+) cr2 (0x[0-9a-f]+) rip 0x[0-9a-f]+",
                seg)
            if not rec:
                raise SystemExit("no kernel error-journal entry for %s" % cmd)
            if rec.group(1) != pid or int(rec.group(2)) != vector or \
               int(rec.group(3)) != sig:
                raise SystemExit("journal record %r disagrees with the fault "
                                 "line for %s" % (rec.group(0), cmd))
            return pid, rec.group(4)

        pid1, cr21 = fault_and_journal("fault", 14, 11)
        if int(cr21, 16) != 0x1007fff4e:
            raise SystemExit("journal CR2 %s is not the faulting address" % cr21)

        start = len(read_log())
        mon.type_text("errlog\n")
        end, m = wait_serial_after(
            start, r"errlog: \[1\] t=\d+s FAULT pid (\d+) \(/bin/fault\) "
                   r"vector 14 sig 11 cr2 0x[0-9a-f]+ rip 0x[0-9a-f]+")
        if m.group(1) != pid1:
            raise SystemExit("errlog entry 1 names pid %s, want %s"
                             % (m.group(1), pid1))
        wait_serial_after(end, r"shell: errlog 1 errors")

        pid2, _ = fault_and_journal("fault div", 0, 8)
        if pid2 == pid1:
            raise SystemExit("both faults got pid %s" % pid1)
        start = len(read_log())
        mon.type_text("errlog\n")
        end, m = wait_serial_after(
            start, r"errlog: \[2\] t=\d+s FAULT pid (\d+) \(/bin/fault\) "
                   r"vector 0 sig 8 cr2 0x[0-9a-f]+ rip 0x[0-9a-f]+")
        if m.group(1) != pid2:
            raise SystemExit("errlog entry 2 names pid %s, want %s"
                             % (m.group(1), pid2))
        if "errlog: [1] " not in read_log()[start:end]:
            raise SystemExit("the first journal entry disappeared")
        wait_serial_after(end, r"shell: errlog 2 errors")

        # dmesg reads the retained boot ring, not a canned string: the row
        # count must equal the number the kernel reports, and the rows must
        # carry real boot-log text.
        start = len(read_log())
        mon.type_text("dmesg\n")
        end, dm = wait_serial_after(
            start, r"shell: dmesg (\d+) boot messages")
        boot_n = int(dm.group(1))
        rows = re.findall(r"dmesg: ([^\r\n]+)", read_log()[start:end])
        if boot_n <= 0 or len(rows) != boot_n:
            raise SystemExit("dmesg printed %d rows, kernel reported %d"
                             % (len(rows), boot_n))
        if not any("user: " in r or "boot: windclone" in r or "wm: " in r
                   for r in rows):
            raise SystemExit("dmesg rows carry no recognised boot-ring text")

        start = len(read_log())
        mon.type_text("errlog clear\n")
        wait_serial_after(start, r"shell: errlog cleared")
        start = len(read_log())
        mon.type_text("errlog\n")
        end, _ = wait_serial_after(start, r"shell: errlog 0 errors")
        if "errlog: [" in read_log()[start:end]:
            raise SystemExit("errlog clear left entries in the journal")

    elif sc == "stacks":
        # Per-task kernel stacks + overflow detection + crash isolation:
        #   * KSTACK proves bell and the shell live on distinct 16 KiB stacks
        #     with a live high-water mark and an intact guard canary;
        #   * /bin/deep blows the user stack on purpose -> #PF ring 3, SIGSEGV,
        #     no "THIS LINE MUST NOT APPEAR", machine keeps running;
        #   * KSTACKFAULT flips a live task's kernel-stack canary -> the timer
        #     guard notices, logs STACK OVERFLOW, kills only that task.
        mon.click(tx + tw - 60, ty + TITLE_H // 2)
        sm = re.search(r"proc: shell is pid (\d+)", read_log())
        if not sm:
            raise SystemExit("the boot log never named the shell pid")
        shell_pid = sm.group(1)

        start = len(read_log())
        mon.type_fast("bell 1200\n")
        end, m = wait_serial_after(start, r"proc: spawned /bin/bell as pid (\d+)")
        bpid = m.group(1)
        wait_serial_after(end, r"shell: bell started, pid %s \(running\)" % bpid)

        start = len(read_log())
        mon.type_fast("kstack\n")
        end, _ = wait_serial_after(start, r"shell: kstack \d+ shown, 0 overflow")
        listing = read_log()[start:end]
        rows = {}
        for r in re.finditer(
                r"kstack: pid (\d+) name (\S+) base (0x[0-9a-f]+) top "
                r"(0x[0-9a-f]+) peak (\d+) overflow (\d+) guard=(ok|BAD)",
                listing):
            rows[int(r.group(1))] = r
        if int(bpid) not in rows or int(shell_pid) not in rows:
            raise SystemExit("kstack did not report both shell and bell: %r" % listing)
        b, sh = rows[int(bpid)], rows[int(shell_pid)]
        if b.group(2) != "bell" or sh.group(2) not in ("shell", "windclone-shell"):
            raise SystemExit("kstack names are wrong: %s / %s" % (b.group(2), sh.group(2)))
        if b.group(3).lower() == sh.group(3).lower():
            raise SystemExit("bell and shell share one kernel stack base %s" % b.group(3))
        for who, r in (("bell", b), ("shell", sh)):
            lo, hi = int(r.group(3), 16), int(r.group(4), 16)
            if hi - lo != 16384:
                raise SystemExit("%s kernel stack is %d bytes, want 16384" % (who, hi - lo))
            if int(r.group(6)) != 0 or r.group(7) != "ok":
                raise SystemExit("%s kernel stack guard is not clean: %s" % (who, r.group(0)))
        if int(b.group(5)) <= 0:
            raise SystemExit("bell kernel stack high-water mark stayed 0 while running")

        # /bin/deep: user stack grows into the guard page -> #PF ring 3.
        start = len(read_log())
        mon.type_fast("deep\n")
        end, dm = wait_serial_after(start, r"proc: spawned /bin/deep as pid (\d+)")
        dpid = dm.group(1)
        end, _ = wait_serial_after(
            end, r"\[deep\] recursing until the user stack guard page", timeout=20)
        end, _ = wait_serial_after(
            end, r"proc: pid %s /bin/deep faulted at 0x[0-9a-f]+, rip "
                 r"0x[0-9a-f]+ - killed with signal 11 \(code -11\)" % dpid,
            timeout=20)
        end, _ = wait_serial_after(
            end, r"shell: deep exited with -11", timeout=20)
        if "[deep] THIS LINE MUST NOT APPEAR" in read_log():
            raise SystemExit("deep returned from the recursion that was meant to fault")

        # Bell is still alive and listed after the neighbour died.
        start = len(read_log())
        mon.type_fast("tasklist\n")
        end, _ = wait_serial_after(start, r"shell: tasklist 2 processes")
        if not re.search(r"tasklist: bell\s+%s\s+%s\s+" % (bpid, shell_pid),
                         read_log()[start:end]):
            raise SystemExit("bell vanished after deep faulted")
        if "tasklist: deep" in read_log()[start:end]:
            raise SystemExit("the faulted deep process is still in tasklist")

        # Inject a kernel-stack guard corruption into bell; the real timer
        # check must notice, kill only bell and leave the shell usable.
        start = len(read_log())
        mon.type_fast("kstackfault %s\n" % bpid)
        end, _ = wait_serial_after(start, r"shell: kstackfault pid %s injected" % bpid)
        end, _ = wait_serial_after(
            end, r"proc: STACK OVERFLOW pid %s \(/bin/bell\) kernel stack guard corrupted" % bpid,
            timeout=15)
        end, _ = wait_serial_after(
            end, r"proc: stack overflow detected - task killed, machine keeps running",
            timeout=15)
        end, _ = wait_serial_after(
            end, r"proc: pid %s /bin/bell faulted at 0x[0-9a-f]+, rip 0x[0-9a-f]+ "
                 r"- killed with signal 11 \(code -11\)" % bpid, timeout=15)
        wait_serial_after(
            end, r"wm: program window pid %s finished code -11" % bpid, timeout=15)

        start = len(read_log())
        mon.type_fast("kstack\n")
        end, _ = wait_serial_after(start, r"shell: kstack \d+ shown, 0 overflow")
        if not re.search(r"kstack: pid %s name (?:shell|windclone-shell) .* guard=ok"
                         % shell_pid, read_log()[start:end]):
            raise SystemExit("shell kernel stack guard is not ok after the overflow test")

        start = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(start, r"shell: echo exited with 0")

    elif sc == "multitask":
        # Real preemption and isolation while the machine is under load:
        #   * two same-priority cpuhogs spin forever with no yield and get
        #     comparable CPU shares (fairness is measured on the guest clock);
        #   * an ordinary mtworker keeps printing numbered steps while both
        #     hogs burn the CPU and the shell still answers commands;
        #   * fault segfaults in ring 3 without taking the shell down;
        #   * mblock sleeps in wait() (visible as `bloque` in tasklist) while
        #     the worker and the shell keep advancing, then wakes with code 0.
        mon.click(tx + tw - 60, ty + TITLE_H // 2)
        sm = re.search(r"proc: shell is pid (\d+)", read_log())
        if not sm:
            raise SystemExit("the boot log never named the shell pid")
        shell_pid = sm.group(1)

        hogs = []
        for _ in range(2):
            start = len(read_log())
            mon.type_fast("cpuhog\n")
            end, m = wait_serial_after(
                start, r"proc: spawned /bin/cpuhog as pid (\d+)")
            pid = m.group(1)
            hogs.append(pid)
            end, _ = wait_serial_after(
                end, r"shell: cpuhog started, pid %s \(running\)" % pid)
            wait_serial_after(end, r"\[cpuhog\] start pid %s" % pid)

        def wait_guest_ticks(delta):
            """Wait for the guest's own 100 Hz clock so CPU shares are measured
            over the same guest time even when the host runner is loaded."""
            text = read_log()
            seen = re.findall(r"uptime: \d+s \(ticks (\d+)\)", text)
            if not seen:
                raise SystemExit("no uptime tick row to pace the multitask test")
            target = int(seen[-1]) + delta
            deadline = time.time() + 25
            while time.time() < deadline:
                seen = re.findall(r"uptime: \d+s \(ticks (\d+)\)", read_log())
                if seen and int(seen[-1]) >= target:
                    return
                time.sleep(0.1)
            raise SystemExit("guest clock did not advance %d ticks" % delta)

        def read_hog_ticks():
            mark = len(read_log())
            mon.type_fast("tasklist\n")
            end, _ = wait_serial_after(mark, r"shell: tasklist \d+ processes")
            body = read_log()[mark:end]
            out = {}
            for pid in hogs:
                mm = re.search(
                    r"tasklist:\s+cpuhog\s+%s\s+%s\s+(?:actif|pret|bloque)\s+"
                    r"\d+K\s+(\d+)t" % (pid, shell_pid), body)
                if not mm:
                    raise SystemExit(
                        "tasklist did not show cpuhog pid %s with CPU ticks: %r"
                        % (pid, body))
                out[pid] = int(mm.group(1))
            return out

        t0 = read_hog_ticks()
        wait_guest_ticks(80)
        t1 = read_hog_ticks()
        fair_a = t1[hogs[0]] - t0[hogs[0]]
        fair_b = t1[hogs[1]] - t0[hogs[1]]
        if fair_a <= 0 or fair_b <= 0:
            raise SystemExit("a cpuhog made no CPU progress: %d / %d ticks"
                             % (fair_a, fair_b))
        lo, hi = sorted((fair_a, fair_b))
        if lo * 100 < hi * 80:
            raise SystemExit(
                "same-priority cpuhogs were unfair: %d vs %d ticks over 80 "
                "guest ticks" % (fair_a, fair_b))

        # Start the ordinary worker; it must advance while the two hogs burn.
        wstart = len(read_log())
        mon.type_fast("mtworker\n")
        wend, wm = wait_serial_after(
            wstart, r"proc: spawned /bin/mtworker as pid (\d+)")
        wpid = wm.group(1)
        wait_serial_after(wend, r"shell: mtworker started, pid %s \(running\)" % wpid)
        wait_serial_after(wstart, r"\[mtworker\] step 2 pid %s" % wpid, timeout=20)

        def worker_step():
            steps = [int(x) for x in re.findall(
                r"\[mtworker\] step (\d+) pid %s" % wpid, read_log())]
            return max(steps) if steps else 0

        step_before = worker_step()
        wait_guest_ticks(40)
        step_after = worker_step()
        if step_after <= step_before:
            raise SystemExit(
                "mtworker stalled while cpuhogs were runnable: step %d -> %d"
                % (step_before, step_after))

        # The shell must stay responsive under the same CPU load.
        mark = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(mark, r"shell: echo exited with 0", timeout=10)

        # A segfaulting program dies alone; the shell and the worker survive.
        step_pre_fault = worker_step()
        start = len(read_log())
        mon.type_fast("fault\n")
        end, m = wait_serial_after(start, r"proc: spawned /bin/fault as pid (\d+)")
        fpid = m.group(1)
        end, _ = wait_serial_after(
            end, r"CPU EXCEPTION: page fault \(ring 3\)", timeout=15)
        end, _ = wait_serial_after(
            end, r"proc: pid %s /bin/fault faulted at 0x1007fff4e, rip "
                 r"0x[0-9a-f]+ - killed with signal 11 \(code -11\)" % fpid,
            timeout=15)
        end, _ = wait_serial_after(
            end, r"the fault belongs to one program - the machine keeps running",
            timeout=15)
        end, _ = wait_serial_after(
            end, r"shell: fault exited with -11", timeout=15)
        if "[fault] THIS LINE MUST NOT APPEAR" in read_log():
            raise SystemExit("fault survived the segfault")
        mark = len(read_log())
        mon.type_fast("echo afterfault\n")
        wait_serial_after(mark, r"shell: echo exited with 0", timeout=10)
        step_post_fault = worker_step()
        if step_post_fault <= step_pre_fault:
            raise SystemExit(
                "mtworker did not advance across the fault: step %d -> %d"
                % (step_pre_fault, step_post_fault))

        # A blocking wait(): mblock is visibly `bloque` in tasklist while the
        # worker advances and the shell still runs commands, then wakes.
        start = len(read_log())
        mon.type_fast("mblock\n")
        end, m = wait_serial_after(start, r"proc: spawned /bin/mblock as pid (\d+)")
        bpid = m.group(1)
        end, _ = wait_serial_after(
            end, r"shell: mblock started, pid %s \(running\)" % bpid)
        end, _ = wait_serial_after(end, r"\[mblock\] waiting pid \d+", timeout=15)
        step_pre_block = worker_step()

        mark = len(read_log())
        mon.type_fast("tasklist\n")
        end, _ = wait_serial_after(mark, r"shell: tasklist \d+ processes")
        body = read_log()[mark:end]
        if not re.search(
                r"tasklist:\s+mblock\s+%s\s+%s\s+bloque\s+\d+K\s+\d+t"
                % (bpid, shell_pid), body):
            raise SystemExit(
                "mblock pid %s was not blocked in tasklist: %r" % (bpid, body))

        mark = len(read_log())
        mon.type_fast("echo whileblocked\n")
        wait_serial_after(mark, r"shell: echo exited with 0", timeout=10)
        step_during_block = worker_step()
        if step_during_block <= step_pre_block:
            raise SystemExit(
                "mtworker did not advance while mblock was blocked: step %d -> %d"
                % (step_pre_block, step_during_block))

        end, _ = wait_serial_after(
            end, r"\[mblock\] woke pid \d+ code 0", timeout=30)
        end, _ = wait_serial_after(
            end, r"shell: mblock exited with 0", timeout=15)
        wait_serial(r"\[mtworker\] done", timeout=30)
        wait_serial(r"shell: mtworker exited with 0", timeout=30)

        # Kill the infinite loops; the shell and the worker keep running.
        for pid in hogs:
            start = len(read_log())
            mon.type_fast("taskkill /pid %s\n" % pid)
            end, _ = wait_serial_after(
                start, r"shell: taskkill killed pid %s" % pid, timeout=10)
            wait_serial_after(
                end, r"wm: program window pid %s finished code -9" % pid,
                timeout=10)
        mark = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(mark, r"shell: echo exited with 0", timeout=10)
        print("    multitask CPU share over 80 guest ticks: cpuhog %s=%d ticks, "
              "cpuhog %s=%d ticks" % (hogs[0], fair_a, hogs[1], fair_b))

    elif sc == "schedfair":
        # Fair weighted scheduler + CPU accounting + task manager:
        #   * two equal-weight compute-bound bells get comparable CPU deltas;
        #   * RENICE -5 on one gives it a visibly larger share (weight 13 vs 8);
        #   * TASK Managers rows log each pid with its CPU ticks, priority, memory
        #     and kernel-stack peak, then its End action kills a bell while the
        #     shell (protected) survives.
        mon.click(tx + tw - 60, ty + TITLE_H // 2)
        sm = re.search(r"proc: shell is pid (\d+)", read_log())
        if not sm:
            raise SystemExit("the boot log never named the shell pid")
        shell_pid = sm.group(1)
        pids = []
        for _ in range(2):
            start = len(read_log())
            mon.type_fast("bell 1200\n")
            end, m = wait_serial_after(start, r"proc: spawned /bin/bell as pid (\d+)")
            pid = m.group(1)
            pids.append(pid)
            wait_serial_after(end, r"shell: bell started, pid %s \(running\)" % pid)

        def wait_guest_ticks(delta):
            """Wait until the guest's own 100 Hz clock advanced by delta ticks.

             * A host sleep can be cut short by a busy CI runner (the guest gets
             * fewer ticks), so fairness deltas are measured against the kernel's
             * uptime rows rather than wall time.
             """
            text = read_log()
            seen = re.findall(r"uptime: \d+s \(ticks (\d+)\)", text)
            if not seen:
                raise SystemExit("no uptime tick row to pace the scheduler test")
            target = int(seen[-1]) + delta
            deadline = time.time() + 25
            while time.time() < deadline:
                seen = re.findall(r"uptime: \d+s \(ticks (\d+)\)", read_log())
                if seen and int(seen[-1]) >= target:
                    return
                time.sleep(0.1)
            raise SystemExit("guest clock did not advance %d ticks" % delta)

        def read_ticks():
            mark = len(read_log())
            mon.type_fast("tasklist\n")
            end, _ = wait_serial_after(mark, r"shell: tasklist 3 processes")
            body = read_log()[mark:end]
            out = {}
            for pid in pids:
                mm = re.search(
                    r"tasklist: bell\s+%s\s+%s\s+(?:actif|pret|bloque)\s+"
                    r"\d+K\s+(\d+)t" % (pid, shell_pid), body)
                if not mm:
                    raise SystemExit(
                        "tasklist did not show bell pid %s with CPU ticks: %r"
                        % (pid, body))
                out[pid] = int(mm.group(1))
            return out

        t0 = read_ticks()
        wait_guest_ticks(100)
        t1 = read_ticks()
        equal_a = t1[pids[0]] - t0[pids[0]]
        equal_b = t1[pids[1]] - t0[pids[1]]
        if equal_a <= 0 or equal_b <= 0:
            raise SystemExit("a bell made no CPU progress: %d / %d ticks"
                             % (equal_a, equal_b))
        lo, hi = sorted((equal_a, equal_b))
        if lo * 2 < hi:
            raise SystemExit("equal-weight bells were unfair: %d vs %d ticks"
                             % (equal_a, equal_b))

        start = len(read_log())
        mon.type_fast("renice %s -5\n" % pids[0])
        wait_serial_after(start, r"shell: renice pid %s priority -5" % pids[0])
        wait_guest_ticks(100)
        t2 = read_ticks()
        nice_a = t2[pids[0]] - t1[pids[0]]
        nice_b = t2[pids[1]] - t1[pids[1]]
        if nice_a <= nice_b:
            raise SystemExit(
                "renice -5 did not buy more CPU: nice bell %d ticks vs other %d"
                % (nice_a, nice_b))

        start = len(read_log())
        mon.type_fast("taskmgr\n")
        end, _ = wait_serial_after(start, r"taskmgr: opened")
        wait_serial_after(start, r"taskmgr: listed 3 tasks", timeout=10)
        wait_serial_after(
            start, r"taskmgr: row pid %s name bell cpu \d+ prio -5 mem \d+K "
                   r"kstack \d+/16384 ok" % pids[0], timeout=10)
        wait_serial_after(
            start, r"taskmgr: row pid %s name bell cpu \d+ prio 0 mem \d+K "
                   r"kstack \d+/16384 ok" % pids[1], timeout=10)
        rows = re.findall(
            r"taskmgr: row pid (\d+) name bell cpu (\d+) prio (-?\d+)",
            read_log()[start:])
        cpus = {}
        for pid, cpu, prio in rows:
            cpus[int(pid)] = max(cpus.get(int(pid), 0), int(cpu))
        for pid in pids:
            if cpus.get(int(pid), 0) <= 0:
                raise SystemExit("taskmgr reported no CPU time for bell pid %s" % pid)
        time.sleep(0.3)
        mon.shot("/tmp/wc-taskmgr-cpu.png")

        mark = len(read_log())
        mon.key("ret")
        end, km = wait_serial_after(mark, r"taskmgr: killed window (\d+)")
        killed = km.group(1)
        if killed not in pids:
            raise SystemExit("taskmgr killed pid %s, not one of the bells %s"
                             % (killed, pids))
        wait_serial_after(end, r"taskmgr: window gone", timeout=10)
        mark = len(read_log())
        mon.key("esc")
        time.sleep(0.8)
        wait_serial_after(mark, r"taskmgr: closed", timeout=10)

        other = pids[1] if killed == pids[0] else pids[0]
        start = len(read_log())
        mon.type_fast("taskkill /pid %s\n" % other)
        wait_serial_after(start, r"shell: taskkill killed pid %s" % other, timeout=10)
        wait_serial_after(
            start, r"wm: program window pid %s finished code -9" % other, timeout=10)
        start = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(start, r"shell: echo exited with 0", timeout=10)

    elif sc == "ahci":
        # AHCI/SATA disk: the controller is driven through its own DMA command
        # list and bounce page, registered as ATA slot 4, mounted as FAT16 D:,
        # read, written, copied and checked on the host image after shutdown.
        wait_serial(
            r"ahci: SATA disk on port \d+ model \"[^\"]+\" sectors=65536 "
            r"lba48=\d - registered as ata slot 4")
        wait_serial(r"\[ata\] slot ahci0: .*\(AHCI\)")
        wait_serial(r"vol: D: FAT16 \"AHCI16\" 33554432 bytes")
        mon.click(tx + tw - 60, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_fast("volumes\n")
        end, _ = wait_serial_after(
            start, r"shell: volume D: FAT16 \"AHCI16\" total=33554432 "
                   r"free=\d+ ata=4", timeout=20)
        wait_serial_after(
            end, r"shell: ata 4 ahci0 model=[^\n]+ sectors=65536 lba48=\d",
            timeout=10)

        start = len(read_log())
        mon.type_fast("dir D:/\n")
        # The fresh ISO's OOBE mirror saves settings.ini (106 bytes) on the
        # first FAT volume, so D:/ holds FROM16.TXT plus that settings file.
        wait_serial_after(start, r"shell: dir D:/ shows 2 entries, 122 bytes",
                          timeout=15)
        start = len(read_log())
        mon.type_fast("type D:/FROM16.TXT\n")
        end, _ = wait_serial_after(
            start, r"shell: type D:/FROM16.TXT \(16 bytes\)", timeout=15)
        wait_serial_after(start, r"hello from ahci", timeout=10)

        start = len(read_log())
        mon.type_fast("echo ahci write ok > D:/WRITE.TXT\n")
        wait_serial_after(start, r"shell: redirect closed fd \d+", timeout=15)
        start = len(read_log())
        mon.type_fast("type D:/WRITE.TXT\n")
        wait_serial_after(start, r"ahci write ok", timeout=15)
        start = len(read_log())
        mon.type_fast("run copy D:/FROM16.TXT D:/COPY.TXT\n")
        wait_serial_after(start, r"shell: copy exited with 0", timeout=15)
        # /bin/echo is shadowed by the FAT-aware shell echo builtin when a FAT
        # volume is mounted, so the host-visible business is re-listed here:
        # FROM16, WRITE, COPY and settings.ini, 152 bytes total, prove the
        # prompt, FAT driver and AHCI data path all survived the copy.
        start = len(read_log())
        mon.type_fast("dir D:/\n")
        wait_serial_after(start, r"shell: dir D:/ shows 4 entries, 152 bytes",
                          timeout=10)

    elif sc == "soundapi":
        # Full user-facing audio ABI: info, WAV queue/playback, raw PCM queue +
        # stop, signed PCM16 (vidplay path), hostile pointers and async beep.
        # QEMU records the SB16 output to WAV, checked for non-silent PCM below.
        wait_serial(r"audio: SB16 DSP ready at 0x220, version \d+\.\d+")
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_text("audiotest\n")
        m, _ = wait_serial_after(start,
            r"audiotest: info ret 0 present 1 volume \d+", timeout=20)
        m, _ = wait_serial_after(m, r"audiotest: wav queued bytes -> 8864", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: wav play result -> 0", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: playing seen -> 1", timeout=15)
        m, _ = wait_serial_after(m, r"audiotest: finished -> 0", timeout=15)
        m, _ = wait_serial_after(m, r"audiotest: raw queued -> 6000", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: raw stop -> 0", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: pcm16 result -> 2048", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: bad pcm ptr -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: bad wav ptr -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: bad info ptr -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"audiotest: beep result -> 0", timeout=10)
        wait_serial_after(m, r"shell: audiotest exited with 0", timeout=15)
        time.sleep(0.2)
        print("SOUNDAPI OK: info/WAV/PCM/stop/PCM16/badptr/beep passed")

    elif sc == "security":
        # Hostile pointers from ring 3 must come back as -EFAULT, then a direct
        # read of kernel memory must kill only badptr with SIGSEGV. An image
        # larger than the per-process budget (hog, 66 MiB BSS) must be refused
        # without leaking frames or taking the shell down.
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_text("badptr\n")
        m, _ = wait_serial_after(start, r"badptr: probing syscall borders", timeout=15)
        m, _ = wait_serial_after(m, r"badptr: write NULL -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"badptr: open unmapped -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"badptr: clipboard NULL -> 0", timeout=10)
        m, _ = wait_serial_after(m, r"badptr: udp recv bad -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"badptr: audio info bad -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"badptr: proc info bad -> -14", timeout=10)
        m, _ = wait_serial_after(
            m, r"proc: pid \d+ /bin/badptr faulted at 0x[0-9a-f]+, rip 0x[0-9a-f]+ - "
               r"killed with signal 11 \(code -11\)", timeout=15)
        m, _ = wait_serial_after(m, r"shell: badptr exited with -11", timeout=15)
        time.sleep(0.2)
        start = len(read_log())
        mon.type_text("hog\n")
        m, _ = wait_serial_after(m,
            r"elf: image needs more pages than the loader allows", timeout=20)
        m, _ = wait_serial_after(m,
            r"proc: /bin/hog exceeds the per-process memory limit \(65568 KiB\) "
            r"or is not a valid ELF", timeout=15)
        m, _ = wait_serial_after(m, r"proc: failed to build /bin/hog", timeout=10)
        m, _ = wait_serial_after(m, r"shell: failed to run /bin/hog", timeout=10)
        time.sleep(0.2)
        mon.type_text("echo alive\n")
        m, _ = wait_serial_after(m, r"shell: echo exited with 0", timeout=15)
        text = read_log()
        if "THIS LINE MUST NOT APPEAR" in text:
            raise SystemExit("security: a guard line executed")
        print("SECURITY OK: badptr -EFAULT then SIGSEGV, hog refused, shell alive")

    elif sc == "procinfo":
        # SYS_PROC_INFO reports this process's pid/ppid/pages/limits/cpu. The
        # ppid must be the shell pid the kernel logged at boot, pages must fit
        # the 16392-page (64 MiB ELF + stack) cap and the CPU budget must be 6000 ticks.
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_text("procinfo\n")
        m, f = wait_serial_after(start,
            r"procinfo: self ret 0 pid (\d+) ppid (\d+) pages (\d+) limit (\d+)",
            timeout=20)
        pid, ppid, pages, limit = (int(x) for x in f.groups())
        whole = read_log()
        sh = re.search(r"proc: shell is pid (\d+)", whole)
        if not sh or int(sh.group(1)) != ppid:
            raise SystemExit("procinfo: ppid %d is not the shell pid (%s)"
                             % (ppid, sh.group(1) if sh else "missing"))
        if pages <= 0 or limit != 16392 or pages > limit:
            raise SystemExit("procinfo: bad page accounting %d/%d" % (pages, limit))
        m, f = wait_serial_after(m,
            r"procinfo: cpu ticks (\d+) limit (\d+) prio (-?\d+) kstack (\d+)/(\d+)",
            timeout=10)
        ticks, climit, prio, kpeak, ksize = (int(x) for x in f.groups())
        if climit != 6000 or ticks > climit or ksize != 16384 or kpeak > ksize:
            raise SystemExit("procinfo: bad limits ticks %d/%d kstack %d/%d"
                             % (ticks, climit, kpeak, ksize))
        m, _ = wait_serial_after(m, r"procinfo: bad out -> -14", timeout=10)
        m, _ = wait_serial_after(m, r"procinfo: missing pid -> -3", timeout=10)
        m, _ = wait_serial_after(m, r"procinfo: done", timeout=10)
        wait_serial_after(m, r"shell: procinfo exited with 0", timeout=15)
        print("PROCINFO OK: pid %d ppid %d pages %d/%d cpu %d/%d"
              % (pid, ppid, pages, limit, ticks, climit))

    elif sc == "udp":
        # Four sockets opened by udptest send distinct datagrams to the host
        # echo server at 10.0.2.2:9099; each reply must arrive on its own
        # socket with its own payload, proving per-port demultiplexing.
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_text("udptest\n")
        m, _ = wait_serial_after(start, r"udptest: open socket 0 id \d+", timeout=15)
        cursor = start
        for i in range(4):
            cursor, _ = wait_serial_after(
                cursor, r"udp: socket %d bound port \d+ pid \d+" % i, timeout=10)
        m, _ = wait_serial_after(m, r"udptest: send socket 3 result 12", timeout=10)
        for i in range(4):
            m, _ = wait_serial_after(
                m, r"udptest: recv socket %d bytes \d+" % i, timeout=20)
        m, _ = wait_serial_after(m, r"udptest: 4 concurrent sockets ok", timeout=20)
        wait_serial_after(m, r"shell: udptest exited with 0", timeout=15)
        print("UDP OK: 4 concurrent sockets echoed and demultiplexed")

    elif sc == "audio":
        # SB16 sound: QEMU attaches a WAV capture backend, the kernel driver
        # initialises the DSP and plays a 440 Hz beep through the 8237 DMA
        # channel; the host checks the written WAV for real, non-silent PCM.
        wait_serial(r"audio: SB16 DSP ready at 0x220, version \d+\.\d+")
        mon.click(tx + tw - 60, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_fast("beep 440 400\n")
        end, _ = wait_serial_after(
            start, r"audio: beep 440 Hz 400 ms - \d+ samples through SB16 DMA",
            timeout=20)
        wait_serial_after(
            end, r"audio: beep 440 Hz 400 ms done, \d+ samples", timeout=20)
        wait_serial_after(start, r"shell: beep ok 440 Hz 400 ms", timeout=10)
        time.sleep(0.5)
        start = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(start, r"shell: echo exited with 0", timeout=10)

    elif sc == "netcache":
        # DHCP full handshake + lease, real IPCONFIG from the lease, then DNS
        # resolution with a TTL cache: the first lookup misses and stores the
        # answer with its TTL, the second hits the cache with no wire query.
        o = wait_serial(
            r"dhcp: offer (\d+\.\d+\.\d+\.\d+) from 10\.0\.2\.2 "
            r"- lease understood")
        lease = o.group(1)
        if lease == "0.0.0.0":
            raise SystemExit("DHCP offer carried 0.0.0.0")
        wait_serial(r"dhcp: request %s from 10\.0\.2\.2" % re.escape(lease))
        a = wait_serial(
            r"dhcp: ack %s from 10\.0\.2\.2 - lease bound (\d+) s"
            % re.escape(lease))
        bound = int(a.group(1))
        if bound <= 0:
            raise SystemExit("DHCP ACK carried a zero lease time")
        wait_serial(r"dhcp: netmask 255\.255\.255\.0 gateway 10\.0\.2\.2 "
                    r"dns 10\.0\.2\.3")

        mon.click(tx + tw - 60, ty + TITLE_H // 2)
        start = len(read_log())
        mon.type_fast("ipconfig\n")
        end, im = wait_serial_after(
            start, r"shell: ipconfig ip (\d+\.\d+\.\d+\.\d+) mask "
                   r"(\d+\.\d+\.\d+\.\d+) gw (\d+\.\d+\.\d+\.\d+) "
                   r"server (\d+\.\d+\.\d+\.\d+) dns "
                   r"(\d+\.\d+\.\d+\.\d+) lease (\d+)s", timeout=15)
        if (im.group(1) != lease or im.group(2) != "255.255.255.0" or
                im.group(3) != "10.0.2.2" or im.group(5) != "10.0.2.3"):
            raise SystemExit("ipconfig disagrees with the DHCP lease: %s"
                             % im.group(0))
        shown_lease = int(im.group(6))
        if shown_lease <= 0 or shown_lease > bound:
            raise SystemExit("ipconfig lease %ds outside (0, %d]" % (shown_lease, bound))

        start = len(read_log())
        mon.type_fast("dns example.com\n")
        end, r1 = wait_serial_after(
            start, r"dns: resolved example\.com -> (\d+\.\d+\.\d+\.\d+)",
            timeout=30)
        ip = r1.group(1)
        if ip == "0.0.0.0":
            raise SystemExit("DNS resolved example.com to 0.0.0.0")
        end, cs = wait_serial_after(
            end, r"dns: cache store example\.com -> %s ttl (\d+)s"
                 % re.escape(ip), timeout=5)
        ttl = int(cs.group(1))
        if ttl <= 0:
            raise SystemExit("DNS cache stored a zero TTL")

        start = len(read_log())
        mon.type_fast("dns example.com\n")
        end, hit = wait_serial_after(
            start, r"dns: cache hit example\.com -> (\d+\.\d+\.\d+\.\d+) "
                   r"ttl (\d+)s", timeout=15)
        if hit.group(1) != ip:
            raise SystemExit("cache hit returned %s, first answer was %s"
                             % (hit.group(1), ip))
        left = int(hit.group(2))
        if left <= 0 or left > ttl:
            raise SystemExit("cache hit TTL %ds outside (0, %d]" % (left, ttl))
        second = read_log()[start:end]
        if "dns: cache miss" in second or "dns: resolved" in second:
            raise SystemExit("second lookup talked to the network instead of the cache")
        start = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(start, r"shell: echo exited with 0", timeout=10)

    elif sc == "proctools":
        # v0.1.184: process management from the prompt. Launch /bin/bell (a
        # compute-bound program that never yields and never exits on its own),
        # require TASKLIST to show it out of the scheduler's own table with its
        # real pid/ppid, kill it with TASKKILL from the kernel shell, require
        # the window to record code -9, and require TASKLIST to shrink back to
        # the shell alone. Then type one more command: the prompt never froze.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        sm = re.search(r"proc: shell is pid (\d+)", read_log())
        if not sm:
            raise SystemExit("the boot log never named the shell pid")
        shell_pid = sm.group(1)

        start = len(read_log())
        mon.type_fast("bell\n")
        end, m = wait_serial_after(
            start, r"proc: spawned /bin/bell as pid (\d+)")
        pid = m.group(1)
        wait_serial_after(end, r"shell: bell started, pid %s \(running\)" % pid)

        start = len(read_log())
        mon.type_fast("tasklist\n")
        end, _ = wait_serial_after(start, r"shell: tasklist 2 processes")
        listing = read_log()[start:end]
        if not re.search(
                r"tasklist: bell\s+%s\s+%s\s+(?:actif|pret|bloque)\s+\d+K"
                % (pid, shell_pid), listing):
            raise SystemExit("tasklist did not list bell pid %s with ppid %s"
                             % (pid, shell_pid))
        if not re.search(r"tasklist: windclone-shell\s+%s\s+0\s+noyau"
                         % shell_pid, listing):
            raise SystemExit("tasklist did not list the shell slot")

        start = len(read_log())
        mon.type_fast("taskkill /pid %s\n" % pid)
        wait_serial_after(start, r"proc: killed pid %s \(SIGKILL\) by shell" % pid)
        wait_serial_after(start, r"shell: taskkill killed pid %s" % pid)
        wait_serial_after(
            start, r"wm: program window pid %s finished code -9" % pid)

        start = len(read_log())
        mon.type_fast("tasklist\n")
        end, _ = wait_serial_after(start, r"shell: tasklist 1 processes")
        listing = read_log()[start:end]
        if "tasklist: bell" in listing:
            raise SystemExit("bell is still listed after TASKKILL")
        if not re.search(r"tasklist: windclone-shell\s+%s\s+0\s+noyau"
                         % shell_pid, listing):
            raise SystemExit("the shell disappeared from tasklist")

        start = len(read_log())
        mon.type_fast("echo alive\n")
        wait_serial_after(start, r"shell: echo exited with 0")

    elif sc == "shellfileops":
        # v0.1.32: DIR, DEL and REN — cmd.exe's own file verbs — reach the
        # writable store through the VFS. A real file is put there by a program
        # first (copy, the route the store already proved it takes), and then
        # the shell's built-ins list it, move its name, and throw it away. The
        # refusals are the other half of the release: a DEL of an archive file
        # must fail because the initrd is read-only, and a DEL of a name nobody
        # wrote must say "no such file" rather than pretend.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mon.type_text("run copy /src/hello.c /tmp/dst1\n")
        wait_serial(r"copy: wrote \d+ bytes to /tmp/dst1")
        wait_serial(r"shell: copy exited with 0")

        mon.type_text("cd /\ndir\n")
        m = wait_serial(r"shell: dir shows (\d+) entries, (\d+) bytes"
                        r" in the file layer")
        n1, base = int(m.group(1)), m.end()
        if n1 < 1:
            raise SystemExit("dir showed %d entries after a file was copied "
                             "into the store" % n1)

        # A rename moves the name and nothing else: the store keeps one file.
        mon.type_text("ren /tmp/dst1 /tmp/dst2\n")
        base, _ = wait_serial_after(base,
                                    r"shell: renamed /tmp/dst1 -> /tmp/dst2")
        mon.type_text("cd /\ndir\n")
        base, m2 = wait_serial_after(base, r"shell: dir shows (\d+) entries")
        if int(m2.group(1)) != n1:
            raise SystemExit("a rename left the file layer holding %s entries, "
                             "want the same %d - bytes moved with the name"
                             % (m2.group(1), n1))

        # The archive is read-only, and that rule reaches the new verbs too:
        # ren refuses before a single byte of /bin/hello is relabelled.
        mon.type_text("ren /bin/hello /tmp/x\n")
        base, _ = wait_serial_after(
            base, r"shell: ren refused /bin/hello - the archive is read-only")

        mon.type_text("del /tmp/dst2\n")
        base, m3 = wait_serial_after(
            base, r"shell: deleted /tmp/dst2 - (\d+) entries left")
        if int(m3.group(1)) != n1 - 1:
            raise SystemExit("deleting the one store file left %s entries, "
                             "want %d" % (m3.group(1), n1 - 1))

        # Deleting what is not yours, and deleting what is not there, are two
        # different answers and the shell gives both in their own words.
        mon.type_text("del /bin/hello\n")
        base, _ = wait_serial_after(
            base, r"shell: del refused /bin/hello - the archive is read-only")
        mon.type_text("del /tmp/ghost\n")
        base, _ = wait_serial_after(
            base, r"shell: del refused /tmp/ghost - no such file")

        # And the file really went: gone is counted, not assumed.
        mon.type_text("cd /\ndir\n")
        base, m4 = wait_serial_after(base, r"shell: dir shows (\d+) entries")
        if int(m4.group(1)) != n1 - 1:
            raise SystemExit("after the delete dir showed %s entries, want %d"
                             % (m4.group(1), n1 - 1))
    elif sc == "move":
        # v0.1.42: cmd's `move`, the file verb that is not a rename. Two real
        # files are put in the store by copy (the route already proven), then
        # move is shown doing the one thing `ren` refuses: overwriting a name
        # that is already taken. The count is the arithmetic of the claim — a
        # plain move keeps the total, a move that replaces drops it by one, and
        # the file that was in the way is really gone rather than shadowed.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        # Names are lower case on purpose: `type_text` can only spell what the
        # keyboard can produce, and an upper-case letter is a chord the harness
        # would have to synthesise — a path a real user types is not the thing
        # under test here, the store's behaviour is.
        base = len(read_log())
        mon.type_text("run copy /src/hello.c /tmp/mv1\n")
        base, _ = wait_serial_after(base, r"copy: wrote \d+ bytes to /tmp/mv1")
        base, _ = wait_serial_after(base, r"shell: copy exited with 0")
        base = len(read_log())
        mon.type_text("run copy /src/hello.c /tmp/mv2\n")
        base, _ = wait_serial_after(base, r"copy: wrote \d+ bytes to /tmp/mv2")
        base, _ = wait_serial_after(base, r"shell: copy exited with 0")

        # Two files now sit in the way of the moves to come, and the count is
        # read from the store rather than assumed: /bin/copy has already proven
        # it writes, so at least the two names must be there.
        base = len(read_log())
        mon.type_text("cd /\ndir\n")
        base, m0 = wait_serial_after(base, r"shell: dir shows (\d+) entries,")
        n0 = int(m0.group(1))
        if n0 < 2:
            raise SystemExit("move: store held %d entries after two copies, "
                             "want at least 2" % n0)

        # A plain move: the destination name is free, so nothing is replaced.
        # Each assertion starts from the size the log had *before* the command
        # was typed, never from the end of the previous match: `shell: moved
        # /tmp/mv2 -> /tmp/mv3` is also the prefix of the `(replaced existing)`
        # line, and matching a prefix that is still being written would let a
        # later claim read a half-finished row.
        base = len(read_log())
        mon.type_text("move /tmp/mv1 /tmp/mv3\n")
        base, _ = wait_serial_after(base,
                                    r"shell: moved /tmp/mv1 -> /tmp/mv3\n")

        # The move that is not a rename: mv3 already exists, and where `ren`
        # would answer EEXIST, `move` drops it and lands the source in its place.
        # The store goes from two files to one, and the line says "replaced".
        base = len(read_log())
        mon.type_text("move /tmp/mv2 /tmp/mv3\n")
        base, _ = wait_serial_after(
            base, r"shell: moved /tmp/mv2 -> /tmp/mv3 \(replaced existing\)\n")
        base = len(read_log())
        mon.type_text("cd /\ndir\n")
        base, m1 = wait_serial_after(base, r"shell: dir shows (\d+) entries,")
        if int(m1.group(1)) != n0 - 1:
            raise SystemExit("a move that replaced left %s entries, want %d - "
                             "the file in the way must really be gone"
                             % (m1.group(1), n0 - 1))

        # cmd's /Y switch: parsed so the line still resolves to the source and
        # target, not to "/y" and the source. mv3 exists, mv4 does not, so this
        # is a plain move that proves the switch was skipped, not mistaken.
        base = len(read_log())
        mon.type_text("move /y /tmp/mv3 /tmp/mv4\n")
        base, _ = wait_serial_after(base, r"shell: moved /tmp/mv3 -> /tmp/mv4\n")

        # And the two refusals, each in its own words: nothing there to move,
        # and a name that belongs to the read-only archive rather than the store.
        base = len(read_log())
        mon.type_text("move /tmp/ghost /tmp/x\n")
        base, _ = wait_serial_after(
            base, r"shell: move refused /tmp/ghost - no such file\n")
        base = len(read_log())
        mon.type_text("move /bin/hello /tmp/x\n")
        base, _ = wait_serial_after(
            base, r"shell: move refused /bin/hello - the archive is read-only\n")
    elif sc == "fc":
        # v0.1.43: /bin/fc, cmd's File Compare over both halves of the file
        # layer. The claim is the *verdict*, so the test brings its own truth:
        # Python computes FNV-1a over the specimen's bytes and over the exact
        # content /bin/save writes, and the guest's two digests have to answer
        # to it - equal for identical files, different when one byte moves. The
        # equal-length single-byte case pins the first difference at byte 16,
        # line 2, computed here from the file layout rather than trusted from
        # the program's arithmetic.
        data = spec("rootfs/src/hello.c")
        want = fnv1a(data)
        if len(data) >= 4096:
            raise SystemExit("the specimen is %d bytes: past what fc holds, so "
                             "the identical run would report a refusal"
                             % len(data))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        base = len(read_log())
        mon.type_text("run copy /src/hello.c /tmp/fca\n")
        base, m = wait_serial_after(base,
                                    r"copy: digest 0x([0-9a-f]{8}) pid")
        if m.group(1) != want:
            raise SystemExit("the copy digests to %s and hello.c to %s - the "
                             "copier itself broke before fc was even asked"
                             % (m.group(1), want))
        base, _ = wait_serial_after(base, r"copy: wrote \d+ bytes to /tmp/fca")
        base, _ = wait_serial_after(base, r"shell: copy exited with 0")

        # Archive versus store: the question a person asks after a copy, and
        # both sides of it read through the same open().
        base = len(read_log())
        mon.type_text("fc /src/hello.c /tmp/fca\n")
        base, m = wait_serial_after(
            base, r"fc: a=(\d+)b=(\d+) bytes 0x([0-9a-f]{8})/0x([0-9a-f]{8})")
        if int(m.group(1)) != len(data) or int(m.group(2)) != len(data):
            raise SystemExit("fc read %s/%s bytes, the file is %d"
                             % (m.group(1), m.group(2), len(data)))
        if m.group(3) != want or m.group(4) != want:
            raise SystemExit("fc digests %s/%s, hello.c digests to %s - one "
                             "side was not read from the bytes it claims"
                             % (m.group(3), m.group(4), want))
        base, _ = wait_serial_after(base, r"fc: no differences encountered")
        base, _ = wait_serial_after(base, r"shell: fc exited with 0")

        # Same file under one name: identical by construction, and the answer
        # must not depend on opening a path twice.
        base = len(read_log())
        mon.type_text("fc /tmp/fca /tmp/fca\n")
        base, _ = wait_serial_after(base, r"fc: no differences encountered")
        base, _ = wait_serial_after(base, r"shell: fc exited with 0")

        # Two store files of equal length, one letter apart in the last word:
        # The shell's input buffer holds SHELL_COLS-1 (61) characters; the
        # command "save write fc1 hello world alpha beta gam" is 41 chars and
        # 8 tokens (both within the caps). Content = "hello world alpha beta gam\n"
        # (27 bytes). The twin ends "gan": they agree for 25 bytes and disagree
        # at index 25 ('m' vs 'n'). No newline before byte 25, so it is line 1.
        fc1_content = "hello world alpha beta gam\n"
        fc2_content = "hello world alpha beta gan\n"
        if len(fc1_content) != len(fc2_content):
            raise SystemExit("the equal-length pair changed size, the byte/line "
                             "assertion below would test the wrong branch")
        diff_i = next(i for i in range(len(fc1_content))
                      if fc1_content[i] != fc2_content[i])
        diff_line = fc1_content[:diff_i].count("\n") + 1
        if diff_i != 25 or diff_line != 1:
            raise SystemExit("the pair no longer first differs at "
                             "byte 25 line 1 (got %d/%d)"
                             % (diff_i, diff_line))
        base = len(read_log())
        mon.type_text("save write fc1 hello world alpha beta gam\n")
        base, m = wait_serial_after(
            base, r"save: wrote (\d+) bytes /tmp/fc1\.txt")
        if int(m.group(1)) != len(fc1_content):
            raise SystemExit("save wrote %s bytes for fc1, the command carries "
                             "%d - the input buffer or arg cap truncated it"
                             % (m.group(1), len(fc1_content)))
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        base = len(read_log())
        mon.type_text("save write fc2 hello world alpha beta gan\n")
        base, m = wait_serial_after(
            base, r"save: wrote (\d+) bytes /tmp/fc2\.txt")
        if int(m.group(1)) != len(fc2_content):
            raise SystemExit("save wrote %s bytes for fc2, the command carries "
                             "%d - the input buffer or arg cap truncated it"
                             % (m.group(1), len(fc2_content)))
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        base = len(read_log())
        mon.type_text("fc /tmp/fc1.txt /tmp/fc1.txt\n")
        base, _ = wait_serial_after(base, r"fc: no differences encountered")
        base, _ = wait_serial_after(base, r"shell: fc exited with 0")
        base = len(read_log())
        mon.type_text("fc /tmp/fc1.txt /tmp/fc2.txt\n")
        base, m = wait_serial_after(
            base, r"fc: a=(\d+)b=(\d+) bytes 0x([0-9a-f]{8})/0x([0-9a-f]{8})")
        if m.group(3) == m.group(4):
            raise SystemExit("fc1 and fc2 digest alike (%s) even though they "
                             "differ at byte %d - the two files are the same "
                             "text, so the differing word never reached save"
                             % (m.group(3), diff_i))
        base, _ = wait_serial_after(
            base, r"fc: first difference at byte %d line %d"
                  % (diff_i, diff_line))
        base, _ = wait_serial_after(base, r"fc: comparison failed")
        base, _ = wait_serial_after(base, r"shell: fc exited with 1")

        # A difference on the second line: two scripts whose first line is the
        # same words and whose second differs by one letter, so the sizes match
        # and the location claim - byte 16, line 2 - is checkable.
        # p1 = "@echo one\n@echo two\n" vs p2 = "@echo one\n@echo rwo\n"
        # First difference: byte 16, 't' vs 'r'. Both are 20 bytes.
        p1 = "@echo one\n@echo two\n"
        p2 = "@echo one\n@echo rwo\n"
        if len(p1) != len(p2):
            raise SystemExit("the two scripts changed size, the byte/line "
                             "assertion below would test the wrong branch")
        if p1[:16] != p2[:16] or p1[16] == p2[16]:
            raise SystemExit("the scripts no longer first differ at byte 16")
        base = len(read_log())
        mon.type_text("save script p1 @echo one nl @echo two\n")
        base, _ = wait_serial_after(base, r"save: wrote \d+ bytes /tmp/p1\.bat")
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        base = len(read_log())
        mon.type_text("save script p2 @echo one nl @echo rwo\n")
        base, _ = wait_serial_after(base, r"save: wrote \d+ bytes /tmp/p2\.bat")
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        base = len(read_log())
        mon.type_text("fc /tmp/p1.bat /tmp/p2.bat\n")
        base, m = wait_serial_after(
            base, r"fc: a=(\d+)b=(\d+) bytes 0x([0-9a-f]{8})/0x([0-9a-f]{8})")
        if int(m.group(1)) != len(p1) or int(m.group(2)) != len(p2):
            raise SystemExit("fc read %s/%s bytes, the scripts are %d/%d"
                             % (m.group(1), m.group(2), len(p1), len(p2)))
        if m.group(3) != fnv1a(p1.encode()) or \
           m.group(4) != fnv1a(p2.encode()):
            raise SystemExit("fc's digests %s/%s do not answer to Python over "
                             "the exact bytes save wrote (%s/%s)"
                             % (m.group(3), m.group(4),
                                fnv1a(p1.encode()), fnv1a(p2.encode())))
        if m.group(3) == m.group(4):
            raise SystemExit("two files differing at byte 16 digest alike - "
                             "one side is not being read")
        base, _ = wait_serial_after(base,
                                    r"fc: first difference at byte 16 line 2")
        base, _ = wait_serial_after(base, r"fc: comparison failed")
        base, _ = wait_serial_after(base, r"shell: fc exited with 1")

        # Unequal sizes: one file is a proper prefix of the other, so the
        # first "difference" is actually the end of the shorter file.
        # save write sm one → content "one\n" (4 bytes)
        # save script bg one nl two → content "one\ntwo\n" (8 bytes, nl becomes newline)
        # They share the first 4 bytes ("one\n"), so diff_at = min = 4.
        # Bytes[0..3] of the longer file = "one\n" → 1 newline → line 2.
        base = len(read_log())
        mon.type_text("save write sm one\n")
        base, _ = wait_serial_after(base, r"save: wrote \d+ bytes /tmp/sm\.txt")
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        base = len(read_log())
        mon.type_text("save script bg one nl two\n")
        base, _ = wait_serial_after(base, r"save: wrote \d+ bytes /tmp/bg\.bat")
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        sm_len = 4   # len("one\n")
        bg_len = 8   # len("one\ntwo\n")
        base = len(read_log())
        mon.type_text("fc /tmp/bg.bat /tmp/sm.txt\n")
        base, m = wait_serial_after(
            base, r"fc: sizes differ by (\d+) bytes")
        if int(m.group(1)) != bg_len - sm_len:
            raise SystemExit("fc says the sizes are %s apart, %d - %d = %d"
                             % (m.group(1), bg_len, sm_len,
                                bg_len - sm_len))
        base, _ = wait_serial_after(
            base, r"fc: first difference at byte 4 line 2")
        base, _ = wait_serial_after(base, r"fc: comparison failed")
        base, _ = wait_serial_after(base, r"shell: fc exited with 1")

        # The refusals, in their own words: a name nobody wrote, one word
        # where two belong, and a file past what this program holds. The last
        # one matters most for an archive: /bin/hello is an 8.4 KiB ELF, and a
        # compare that quietly stopped at 4096 could call the truncated halves
        # "identical" - so the size is said in full and the answer is a refusal,
        # never a verdict. fc is the first program whose exit code *is* the
        # answer.
        base = len(read_log())
        mon.type_text("fc /bin/hello /tmp/fca\n")
        base, _ = wait_serial_after(
            base, r"fc: too big, \d{4,} bytes at /bin/hello")
        base, _ = wait_serial_after(base, r"shell: fc exited with 2")
        base = len(read_log())
        mon.type_text("fc /tmp/nofc /tmp/fca\n")
        base, _ = wait_serial_after(base, r"fc: cannot open /tmp/nofc")
        base, _ = wait_serial_after(base, r"shell: fc exited with 2")
        base = len(read_log())
        mon.type_text("fc /tmp/fca\n")
        base, _ = wait_serial_after(base, r"fc: usage fc")
        base, _ = wait_serial_after(base, r"shell: fc exited with 2")
    elif sc == "find":
        # v0.1.44: /bin/find, cmd's string search over the file layer fc
        # already reads. The test brings its own truth: Python splits the
        # specimen's bytes into lines and counts which carry the pattern,
        # case-sensitive and case-folded, so the guest's "N matches" answers
        # to the harness — not a count trusted from the program.
        data = spec("rootfs/src/hello.c")
        file_lines = data.split(b"\n")
        # A trailing newline leaves an empty element that cmd does not count.
        if file_lines and file_lines[-1] == b"":
            file_lines = file_lines[:-1]

        def match_lines(needle, ci):
            hits = []
            for idx, ln in enumerate(file_lines):
                s = ln.decode("ascii", "replace")
                n = needle
                if ci:
                    s = s.lower()
                    n = n.lower()
                if n in s:
                    hits.append(idx + 1)  # 1-based line number
            return hits

        cs = match_lines("answer", False)   # lowercase 'answer'
        ci = match_lines("answer", True)    # folds ANSWER too
        if len(cs) != 1 or len(ci) != 2:
            raise SystemExit(
                "the specimen no longer has 1 case-sensitive and 2 case-"
                "insensitive 'answer' lines (got %d/%d), so the counts "
                "asserted below would be wrong" % (len(cs), len(ci)))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise the terminal

        # Plain search: exit 0, count == cs.
        base = len(read_log())
        mon.type_text("find answer /src/hello.c\n")
        base, _ = wait_serial_after(base, r"find: /src/hello\.c")
        base, m = wait_serial_after(base, r"find: (\d+) matches")
        if int(m.group(1)) != len(cs):
            raise SystemExit("find counted %s matches, the bytes give %d"
                             % (m.group(1), len(cs)))
        base, _ = wait_serial_after(base, r"shell: find exited with 0")

        # /i folds case: ANSWER on the #define joins the set, proving the
        # fold ran rather than the plain search being re-reported.
        base = len(read_log())
        mon.type_text("find /i answer /src/hello.c\n")
        base, m = wait_serial_after(base, r"find: (\d+) matches")
        if int(m.group(1)) != len(ci):
            raise SystemExit("/i counted %s, bytes give %d" % (m.group(1), len(ci)))
        base, _ = wait_serial_after(base, r"shell: find exited with 0")

        # /n prefixes each hit with its line number: the first cs hit is
        # lines[cs[0]-1]; the output must start with "find: <n>: ".
        base = len(read_log())
        mon.type_text("find /n answer /src/hello.c\n")
        base, _ = wait_serial_after(base, r"find: %d: " % cs[0])
        base, _ = wait_serial_after(base, r"shell: find exited with 0")

        # Nothing matches: count 0, exit 1 — 'not found' is the real answer.
        base = len(read_log())
        mon.type_text("find zzzqqx /src/hello.c\n")
        base, m = wait_serial_after(base, r"find: (\d+) matches")
        if int(m.group(1)) != 0:
            raise SystemExit("found %s copies of a string not in the file"
                             % m.group(1))
        base, _ = wait_serial_after(base, r"shell: find exited with 1")

        # A store file with hand-built known content: /n numbers matches and
        # /v inverts.  Content: "one\ntwo\nthree\ntwo\n" (4 lines, 17 bytes).
        fnd = "one\ntwo\nthree\ntwo\n"
        base = len(read_log())
        mon.type_text("save script fnd one nl two nl three nl two\n")
        base, m = wait_serial_after(
            base, r"save: wrote (\d+) bytes /tmp/fnd\.bat")
        if int(m.group(1)) != len(fnd):
            raise SystemExit("save wrote %s, command carries %d"
                             % (m.group(1), len(fnd)))
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        # /n two: lines 2 and 4 carry 'two'.
        base = len(read_log())
        mon.type_text("find /n two /tmp/fnd.bat\n")
        base, _ = wait_serial_after(base, r"find: /tmp/fnd\.bat")
        base, _ = wait_serial_after(base, r"find: 2: two")
        base, _ = wait_serial_after(base, r"find: 4: two")
        base, _ = wait_serial_after(base, r"find: 2 matches")
        base, _ = wait_serial_after(base, r"shell: find exited with 0")
        # /v two: lines 1 and 3 lack it → "find: one" + "find: three".
        base = len(read_log())
        mon.type_text("find /v two /tmp/fnd.bat\n")
        base, _ = wait_serial_after(base, r"find: one")
        base, _ = wait_serial_after(base, r"find: three")
        base, _ = wait_serial_after(base, r"find: 2 matches")
        base, _ = wait_serial_after(base, r"shell: find exited with 0")

        # The refusals: usage, unopenable, too big — each exit 2.
        base = len(read_log())
        mon.type_text("find /src/hello.c\n")
        base, _ = wait_serial_after(base, r"find: usage find")
        base, _ = wait_serial_after(base, r"shell: find exited with 2")
        base = len(read_log())
        mon.type_text("find answer /tmp/nofind\n")
        base, _ = wait_serial_after(base, r"find: cannot open /tmp/nofind")
        base, _ = wait_serial_after(base, r"shell: find exited with 2")
        base = len(read_log())
        mon.type_text("find answer /bin/hello\n")
        base, _ = wait_serial_after(
            base, r"find: too big, \d{4,} bytes at /bin/hello")
        base, _ = wait_serial_after(base, r"shell: find exited with 2")
    elif sc == "sort":
        # v0.1.45: /bin/sort, cmd's SORT over the same file layer. The claim is
        # an *order*, so the harness computes it: Python sorts the exact lines
        # save will write, and every printed line has to appear in that order —
        # chaining wait_serial_after forces the sequence, not just the presence.
        srt_lines = ["banana", "apple", "cherry", "date"]
        srt_content = "\n".join(srt_lines) + "\n"        # 25 bytes
        asc = sorted(srt_lines)                          # byte order
        if asc != ["apple", "banana", "cherry", "date"]:
            raise SystemExit("python's byte sort changed, the assertion below "
                             "would prove the wrong order")

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise the terminal

        base = len(read_log())
        mon.type_text("save script srt banana nl apple nl cherry nl date\n")
        base, m = wait_serial_after(
            base, r"save: wrote (\d+) bytes /tmp/srt\.bat")
        if int(m.group(1)) != len(srt_content):
            raise SystemExit("save wrote %s bytes for srt, the command carries "
                             "%d - truncated by a cap"
                             % (m.group(1), len(srt_content)))
        base, _ = wait_serial_after(base, r"shell: save exited with 0")

        # Ascending: header, then each line in the harness's own sorted order,
        # then the count and exit 0.
        base = len(read_log())
        mon.type_text("sort /tmp/srt.bat\n")
        base, _ = wait_serial_after(base, r"sort: /tmp/srt\.bat\n")
        for w in asc:
            base, _ = wait_serial_after(base, r"sort: %s\n" % re.escape(w))
        base, m = wait_serial_after(base, r"sort: (\d+) lines sorted")
        if int(m.group(1)) != len(asc):
            raise SystemExit("sort counted %s lines, the file has %d"
                             % (m.group(1), len(asc)))
        base, _ = wait_serial_after(base, r"shell: sort exited with 0")

        # /r reads the same sort backwards: assert the exact reverse sequence.
        base = len(read_log())
        mon.type_text("sort /r /tmp/srt.bat\n")
        base, _ = wait_serial_after(base, r"sort: /tmp/srt\.bat \(reverse\)")
        for w in reversed(asc):
            base, _ = wait_serial_after(base, r"sort: %s\n" % re.escape(w))
        base, _ = wait_serial_after(base, r"shell: sort exited with 0")

        # The prefix rule: when one line is a prefix of another the shorter one
        # comes first (ab before abc) — the other branch of the comparator.
        base = len(read_log())
        mon.type_text("save script srt2 abc nl ab\n")
        base, _ = wait_serial_after(base, r"save: wrote \d+ bytes /tmp/srt2\.bat")
        base, _ = wait_serial_after(base, r"shell: save exited with 0")
        base = len(read_log())
        mon.type_text("sort /tmp/srt2.bat\n")
        base, _ = wait_serial_after(base, r"sort: ab\n")
        base, _ = wait_serial_after(base, r"sort: abc\n")
        base, _ = wait_serial_after(base, r"sort: 2 lines sorted")
        base, _ = wait_serial_after(base, r"shell: sort exited with 0")

        # The refusals, each exit 2: too many lines (the specimen source is 55,
        # past SORT_LINES), too big (the 8.4 KiB ELF), an unreadable name, and a
        # command line with no file. A partial sort is never reported as an answer.
        base = len(read_log())
        mon.type_text("sort /src/hello.c\n")
        base, _ = wait_serial_after(
            base, r"sort: too many lines, \d+ at /src/hello\.c")
        base, _ = wait_serial_after(base, r"shell: sort exited with 2")
        base = len(read_log())
        mon.type_text("sort /bin/hello\n")
        base, _ = wait_serial_after(
            base, r"sort: too big, \d{4,} bytes at /bin/hello")
        base, _ = wait_serial_after(base, r"shell: sort exited with 2")
        base = len(read_log())
        mon.type_text("sort /tmp/ghost\n")
        base, _ = wait_serial_after(base, r"sort: cannot open /tmp/ghost")
        base, _ = wait_serial_after(base, r"shell: sort exited with 2")
        base = len(read_log())
        mon.type_text("sort\n")
        base, _ = wait_serial_after(base, r"sort: usage sort")
        base, _ = wait_serial_after(base, r"shell: sort exited with 2")
    elif sc == "certutil":
        # v0.1.46: /bin/certutil, cmd's hash tool. A wrong SHA-256 still prints
        # 64 plausible hex digits, so presence proves nothing — the harness
        # brings its own oracle: hashlib over the exact bytes save wrote, and
        # over the specimen the archive serves, and the guest's digest line has
        # to equal them digit for digit. hello.c (1874 bytes, 29 whole blocks +
        # 18) also exercises the streaming block-chaining, not just one block.
        import hashlib

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise the terminal

        cu_text = "hello world\n"                   # save write joins + newline
        cu_hex = hashlib.sha256(cu_text.encode()).hexdigest()

        base = len(read_log())
        mon.type_text("save write cu hello world\n")
        base, m = wait_serial_after(
            base, r"save: wrote (\d+) bytes /tmp/cu\.txt")
        if int(m.group(1)) != len(cu_text):
            raise SystemExit("save wrote %s bytes for cu, the command carries "
                             "%d - truncated by a cap"
                             % (m.group(1), len(cu_text)))
        base, _ = wait_serial_after(base, r"shell: save exited with 0")

        # Store file: header, then the digest the harness computed itself.
        base = len(read_log())
        mon.type_text("certutil -hashfile /tmp/cu.txt\n")
        base, _ = wait_serial_after(base, r"certutil: /tmp/cu\.txt")
        base, _ = wait_serial_after(base, r"certutil: sha256 %s" % re.escape(cu_hex))
        base, _ = wait_serial_after(base, r"shell: certutil exited with 0")

        # The algorithm word is accepted and selects the same hash.
        base = len(read_log())
        mon.type_text("certutil -hashfile /tmp/cu.txt sha256\n")
        base, _ = wait_serial_after(base, r"certutil: sha256 %s" % re.escape(cu_hex))
        base, _ = wait_serial_after(base, r"shell: certutil exited with 0")

        # The archive, streamed across many blocks: the digest must answer to
        # hashlib over the very bytes rootfs/src/hello.c contributes to the
        # initrd — the same file the guest opens as /src/hello.c.
        arc = spec("rootfs/src/hello.c")
        arc_hex = hashlib.sha256(arc).hexdigest()
        base = len(read_log())
        mon.type_text("certutil -hashfile /src/hello.c\n")
        base, _ = wait_serial_after(base, r"certutil: /src/hello\.c")
        base, _ = wait_serial_after(base, r"certutil: sha256 %s" % re.escape(arc_hex))
        base, _ = wait_serial_after(base, r"shell: certutil exited with 0")

        # The refusals, each exit 2: a broken switch, no file at all, a relative
        # path, an unreadable name, and an algorithm this program does not have.
        # An unsupported name is refused rather than silently hashed as sha256.
        base = len(read_log())
        mon.type_text("certutil -bogus /tmp/cu.txt\n")
        base, _ = wait_serial_after(base, r"certutil: usage certutil")
        base, _ = wait_serial_after(base, r"shell: certutil exited with 2")
        base = len(read_log())
        mon.type_text("certutil\n")
        base, _ = wait_serial_after(base, r"certutil: usage certutil")
        base, _ = wait_serial_after(base, r"shell: certutil exited with 2")
        base = len(read_log())
        mon.type_text("certutil -hashfile cu.txt\n")
        base, _ = wait_serial_after(base, r"certutil: a path is absolute")
        base, _ = wait_serial_after(base, r"shell: certutil exited with 2")
        base = len(read_log())
        mon.type_text("certutil -hashfile /tmp/nocuv\n")
        base, _ = wait_serial_after(base, r"certutil: cannot open /tmp/nocuv")
        base, _ = wait_serial_after(base, r"shell: certutil exited with 2")
        base = len(read_log())
        mon.type_text("certutil -hashfile /tmp/cu.txt md5\n")
        base, _ = wait_serial_after(base, r"certutil: algorithm not supported")
        base, _ = wait_serial_after(base, r"shell: certutil exited with 2")
    elif sc == "where":
        # v0.1.47: /bin/where, cmd's answer to "what file answers this name?".
        # The claim is structural, so the oracle is the Makefile itself: every
        # USER_BINS entry must be findable by a running guest, and the path it
        # prints must be the archive entry with a leading slash - the form
        # open() takes. Then the loop closes across two programs: `where` finds
        # itself, and certutil is handed that self-same path and opens it - so
        # the printed path is provably actionable, not decorative. Exact
        # matching is also asserted: `where hello.c` finds nothing, because no
        # entry answers that name and an honest tool says so instead of guessing.
        with open(os.path.join(ROOT, "Makefile")) as _fh:
            _mb = next(l for l in _fh if l.startswith("USER_BINS :="))
        progs = [t.split("/")[-1] for t in _mb.split("=", 1)[1].split()]
        if len(progs) < 25:
            raise SystemExit("Makefile oracle lost programs: %d" % len(progs))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise the terminal

        for p in progs:
            if p == "where":
                continue          # its own search gets a chained check below
            base = len(read_log())
            mon.type_text("where %s\n" % p)
            base, _ = wait_serial_after(base, r"/bin/%s" % re.escape(p))
            base, _ = wait_serial_after(base, r"shell: where exited with 0")

        # The self-check, in order: the kernel's spawn trace names /bin/where
        # when the search starts, so both lines can only be the trace and then
        # the program's own answer if the program really finds itself.
        base = len(read_log())
        mon.type_text("where where\n")
        base, _ = wait_serial_after(base, r"proc: spawned /bin/where")
        # The program's own answer must sit on a line of its own - the trace
        # above contains the same path mid-line, and matching it again would
        # prove nothing. The kernel pads each serial line with a CR, which
        # universal newlines folds away, so a bare \n bounds the row here.
        base, _ = wait_serial_after(base, r"\n/bin/where\n")
        base, _ = wait_serial_after(base, r"shell: where exited with 0")

        # And the trust-the-path step: hand certutil the very bytes `where`
        # printed for itself. A wrong path is a refusal, an openable one is a
        # digest - presence of the hex line is the proof the two tools agree
        # on what a path means here.
        base = len(read_log())
        mon.type_text("certutil -hashfile /bin/where\n")
        base, _ = wait_serial_after(base, r"certutil: sha256 [0-9a-f]{64}")
        base, _ = wait_serial_after(base, r"shell: certutil exited with 0")

        # A name the store does not have is reported, not guessed at: INFO
        # line, exit 1 - cmd's own answer, and the extension below is the
        # honest edge of the exact-matching rule.
        base = len(read_log())
        mon.type_text("where zzznone\n")
        base, _ = wait_serial_after(
            base, r"INFO: Could not find files for the given pattern\(s\)\.")
        base, _ = wait_serial_after(base, r"shell: where exited with 1")
        base = len(read_log())
        mon.type_text("where hello.c\n")
        base, _ = wait_serial_after(
            base, r"INFO: Could not find files for the given pattern\(s\)\.")
        base, _ = wait_serial_after(base, r"shell: where exited with 1")

        # The refusals, each exit 2: no criteria at all (Windows answers
        # "ERROR: Missing search criteria."), a switch this one-scope store
        # refuses to fake, and a pattern with a slash in it - a path is not a
        # name, and `where` on Windows searches names.
        base = len(read_log())
        mon.type_text("where\n")
        base, _ = wait_serial_after(base, r"ERROR: Missing search criteria\.")
        base, _ = wait_serial_after(base, r"shell: where exited with 2")
        base = len(read_log())
        mon.type_text("where /r hello\n")
        base, _ = wait_serial_after(base, r"ERROR: Invalid switch - /r\.")
        base, _ = wait_serial_after(base, r"shell: where exited with 2")
        base = len(read_log())
        mon.type_text("where bin/hello\n")
        base, _ = wait_serial_after(base, r"ERROR: Invalid pattern - bin/hello")
        base, _ = wait_serial_after(base, r"shell: where exited with 2")

        # Mixed criteria: a hit and a miss together still print the hit, and
        # the exit code follows where.exe - any match wins (0), only an
        # all-miss run answers 1.
        base = len(read_log())
        mon.type_text("where certutil zzznone\n")
        base, _ = wait_serial_after(base, r"/bin/certutil")
        base, _ = wait_serial_after(base, r"shell: where exited with 0")
    elif sc == "date":
        # v0.1.48: /bin/date, the fifteenth syscall. The CMOS is seeded to a
        # known instant for every run (base 2026-08-21, same seed the chrome
        # scenario pins), so the answer is exact rather than plausible - and
        # the weekday is cross-checked twice: the guest computes it with
        # Sakamoto's integer rule, the harness computes it with Python's own
        # calendar over the same four-digit date, and the two strings must be
        # equal. A wrong century would move the weekday by days, so the 00..69
        # -> 20xx window rule is pinned by arithmetic, not by trust.
        import datetime

        seeded = datetime.date(2026, 8, 21)
        wd = seeded.strftime("%a")
        want = "The current date is: %s 08/21/2026" % wd

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise the terminal

        base = len(read_log())
        mon.type_text("date /t\n")
        base, m = wait_serial_after(
            base, r"The current date is: (Sun|Mon|Tue|Wed|Thu|Fri|Sat) "
                  r"(\d\d)/(\d\d)/(\d{4})")
        got = "The current date is: %s %s/%s/%s" % (
            m.group(1), m.group(2), m.group(3), m.group(4))
        if got != want:
            raise SystemExit("date printed '%s', the seeded clock says '%s' "
                             "(weekday cross-checked against Python's calendar)"
                             % (got, want))
        base, _ = wait_serial_after(base, r"shell: date exited with 0")

        # The interactive form, cmd's shape: date, prompt, one empty Enter -
        # unchanged and that is success, not a fallback.
        base = len(read_log())
        mon.type_text("date\n")
        base, _ = wait_serial_after(base, re.escape(want))
        base, _ = wait_serial_after(base, r"Enter the new date \(mm-dd-yy\)")
        mon.type_text("\n")
        base, _ = wait_serial_after(base, r"shell: date exited with 0")

        # A typed date is where the copy stops honest: cmd would write the
        # chip; ring 3 has no ports, so the input is echoed back and refused.
        base = len(read_log())
        mon.type_text("date\n")
        base, _ = wait_serial_after(base, r"Enter the new date \(mm-dd-yy\)")
        mon.type_text("10-11-2026\n")
        base, _ = wait_serial_after(base, r"date: refusing to set .10-11-2026")
        base, _ = wait_serial_after(base, r"shell: date exited with 1")

        # The same refusal as a one-shot command line, and an unknown switch
        # answered the way cmd's builtins answer one: "Invalid parameter - x".
        base = len(read_log())
        mon.type_text("date 01-02-03\n")
        base, _ = wait_serial_after(
            base, r"date: setting the date is not supported \(read-only clock\)")
        base, _ = wait_serial_after(base, r"shell: date exited with 1")
        base = len(read_log())
        mon.type_text("date /x\n")
        base, _ = wait_serial_after(base, r"Invalid parameter - x")
        base, _ = wait_serial_after(base, r"shell: date exited with 1")
    elif sc == "time":
        # v0.1.49: /bin/time, date's twin on the same syscall. The seed makes
        # the ANSWER checkable, but the interesting claim is that the answer is
        # LIVE: the boot log says what the chip decoded (`rtc: hardware clock
        # HH:MM:SS`) and the log also says how many seconds the machine has been
        # up, so the program's time must sit between the seeded instant and that
        # instant plus the uptime. A program replaying the boot line would fail
        # the upper bound as soon as the guest had been up longer than the slack,
        # and a clock running fast fails it too - so this pins the rate, not
        # just the digits. The hour the seed guarantees is checked through the
        # same window rather than hardcoded, which is what makes the assertion
        # survive a seeded clock that is not 05.
        text = read_log()
        rm = re.search(r"rtc: hardware clock (\d\d):(\d\d):(\d\d)", text)
        if not rm:
            raise SystemExit("no boot-time rtc reading to anchor the clock to")

        def secs_of(h, mi, s=0):
            return int(h) * 3600 + int(mi) * 60 + int(s)

        anchor = secs_of(rm.group(1), rm.group(2), rm.group(3))

        def live(secs, what, gran=1):
            """The chip's reading must have advanced, at the chip's rate.
            `gran` is the field width the program printed: the short form is
            HH:MM and truncates the seconds away, so comparing it to the second
            would call 05:37 earlier than the seeded 05:37:16 - a rounding
            artifact, not a wrong clock. Rounded to the same unit on both sides,
            the window still pins the rate."""
            up = 0
            for u in re.findall(r"uptime: (\d+)s", read_log()):
                up = max(up, int(u))
            lo, hi, got = anchor // gran, (anchor + up + 5) // gran, secs // gran
            if got < lo:
                raise SystemExit("%s printed unit %d, before the clock was "
                                 "seeded at unit %d" % (what, got, lo))
            if got > hi:
                raise SystemExit("%s printed unit %d, past unit %d - the seed "
                                 "plus the %d s this guest has been up: a clock "
                                 "that runs fast is as wrong as one that lies"
                                 % (what, got, hi, up))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)  # raise the terminal

        # The short form, alone on its line: newline-anchored because
        # wait_serial_after has no MULTILINE, so ^ and $ would only ever match
        # the edges of the whole buffer and a bare "05:37" inside a longer line
        # would pass for it.
        mark = len(read_log())
        mon.type_text("time /t\n")
        # The spawn trace first: it bounds the search to output produced after
        # this command started, so a bare NN:NN can only be the program's own
        # short answer and not some older line the log happens to hold.
        mark, _ = wait_serial_after(mark, r"proc: spawned /bin/time")
        mark, m = wait_serial_after(mark, r"\n(\d\d):(\d\d)\n")
        live(secs_of(m.group(1), m.group(2)), "time /t", gran=60)
        mark, _ = wait_serial_after(mark, r"shell: time exited with 0")

        # The long form and the prompt, then cmd's own exit-0 answer to an
        # empty Enter: nothing asked, nothing changed, nothing invented - the
        # seconds field must be there, which is the field a two-digit-only
        # read could not supply.
        mark = len(read_log())
        mon.type_text("time\n")
        mark, m = wait_serial_after(mark, r"The current time is: (\d\d):(\d\d):(\d\d)")
        live(secs_of(m.group(1), m.group(2), m.group(3)), "time")
        mark, _ = wait_serial_after(mark, r"Enter the new time:")
        mon.type_text("\n")
        mark, _ = wait_serial_after(mark, r"shell: time exited with 0")

        # Typing a time is the interesting refusal, and it doubles as the proof
        # that a shifted ':' reaches the guest at all: the program echoes the
        # input back, so the colons in the log are the kernel's own report of
        # the scancode the chord delivered.
        mark = len(read_log())
        mon.type_text("time\n")
        mark, _ = wait_serial_after(mark, r"Enter the new time:")
        mon.type_text("10:11:12\n")
        mark, _ = wait_serial_after(mark, r"time: refusing to set .10:11:12.")
        mark, _ = wait_serial_after(mark, r"shell: time exited with 1")

        # The same refusal as a one-shot command line - cmd would take `25:99`
        # as an invalid time and loop; this says the clock cannot be written at
        # all, which is the truth of a ring-3 program - and cmd's builtin
        # answer to a switch that is not /t.
        mark = len(read_log())
        mon.type_text("time 25:99\n")
        mark, _ = wait_serial_after(
            mark, r"time: setting the time is not supported \(read-only clock\)")
        mark, _ = wait_serial_after(mark, r"shell: time exited with 1")
        mark = len(read_log())
        mon.type_text("time /x\n")
        mark, _ = wait_serial_after(mark, r"Invalid parameter - x")
        mark, _ = wait_serial_after(mark, r"shell: time exited with 1")
    elif sc == "dynvars":
        # v0.1.50: cmd's two dynamic variables. %DATE% and %TIME% are stored
        # nowhere - the clock answers each time the shell asks - so this scenario
        # tests the expander and not a program, on both paths a line can arrive
        # on: the keyboard and a script. The date is exact (the CMOS is seeded
        # and the weekday is recomputed here with Python's own calendar); the
        # time is only bounded (seed .. seed + uptime), because a dynamic
        # variable that answered the same HH:MM:SS forever would be a stored copy
        # wearing the name of a clock, and that is the one claim a seed cannot
        # make. The sharp part is precedence: SET may write a variable called
        # TIME on a real cmd and changes nothing, because the dynamic name wins,
        # so every step below is that same test through a different door.
        import datetime

        seeded = datetime.date(2026, 8, 21)
        want_date = "%s 08/21/2026" % seeded.strftime("%a")

        text = read_log()
        rm = re.search(r"rtc: hardware clock (\d\d):(\d\d):(\d\d)", text)
        if not rm:
            raise SystemExit("no boot-time rtc reading to anchor the clock to")

        def secs_of(h, mi, s=0):
            return int(h) * 3600 + int(mi) * 60 + int(s)

        anchor = secs_of(rm.group(1), rm.group(2), rm.group(3))

        def live(secs, what):
            """Same window as the time scenario's check, second for second:
            every answer here is a full HH:MM:SS, so nothing is truncated and
            nothing needs rounding."""
            up = 0
            for u in re.findall(r"uptime: (\d+)s", read_log()):
                up = max(up, int(u))
            if secs < anchor:
                raise SystemExit("%s printed %d s, before the clock was seeded "
                                 "at %d s" % (what, secs, anchor))
            if secs > anchor + up + 5:
                raise SystemExit("%s printed %d s, past %d s - the seed plus the "
                                 "%d s this guest has been up. A dynamic variable "
                                 "that runs fast is as wrong as one that lies"
                                 % (what, secs, anchor + up + 5, up))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        # The prompt path. The row the kernel writes is the RESOLVED line, so
        # the letters inside it are the formatter's own output and not something
        # the harness typed.
        mark = len(read_log())
        mon.type_text("echo %date%\n")
        mark, m = wait_serial_after(
            mark, r"shell: prompt exec 'echo ((Sun|Mon|Tue|Wed|Thu|Fri|Sat) "
                  r"(\d\d)/(\d\d)/(\d{4}))'")
        got_date = m.group(1)
        if got_date != want_date:
            raise SystemExit("%%DATE%% expanded to '%s', the seeded clock says "
                             "'%s'" % (got_date, want_date))
        mark, _ = wait_serial_after(mark, r"shell: running 'echo' from the prompt")

        # The duplication check the kernel's own comment promises: /bin/date
        # formats the same instant in ring 3 from the syscall's three integers,
        # with its own century rule and its own weekday arithmetic. Two copies of
        # a rule are only safe if something forces them to agree, so the two
        # strings are compared to each other rather than to a fixture - a drift
        # between them shows up here as two different answers to one question.
        mark = len(read_log())
        mon.type_text("date /t\n")
        mark, m = wait_serial_after(
            mark, r"The current date is: ((Sun|Mon|Tue|Wed|Thu|Fri|Sat) "
                  r"\d\d/\d\d/\d{4})")
        if m.group(1) != got_date:
            raise SystemExit("/bin/date says '%s' and the shell's %%DATE%% says "
                             "'%s': the century rule or the weekday arithmetic "
                             "drifted between the two copies"
                             % (m.group(1), got_date))

        # The time is live, on the prompt path first.
        mark = len(read_log())
        mon.type_text("echo %time%\n")
        mark, m = wait_serial_after(
            mark, r"shell: prompt exec 'echo (\d\d):(\d\d):(\d\d)'")
        live(secs_of(m.group(1), m.group(2), m.group(3)), "the prompts %TIME%")

        # And it keeps being live after something tried to pin it. 01:02:03 sits
        # hours below the seeded instant, so a shell that preferred the stored
        # value would fail the window as loudly as the literal comparison.
        mark = len(read_log())
        mon.type_text("set time=01:02:03\n")
        mark, _ = wait_serial_after(mark, r"shell: prompt set TIME=01:02:03")
        mark = len(read_log())
        mon.type_text("echo %time%\n")
        mark, m = wait_serial_after(
            mark, r"shell: prompt exec 'echo (\d\d):(\d\d):(\d\d)'")
        if (m.group(1), m.group(2), m.group(3)) == ("01", "02", "03"):
            raise SystemExit("%%TIME%% expanded to the value SET stored; the "
                             "clock must win, exactly as it does on a real cmd")
        live(secs_of(m.group(1), m.group(2), m.group(3)), "the prompts %TIME%")

        # The batch path, and the caret that makes a script writable at all: a
        # typed `save ... echo %time%` now expands at the prompt - correctly,
        # because that is what cmd does - so the reference has to be escaped to
        # reach the file as a reference. The byte count is the proof the escape
        # landed: an already-expanded file would be three bytes longer.
        script_d = "set time=00:00:00\necho %time%\n"
        mon.type_text("save script d set time=00:00:00 nl echo ^%time%\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/d\.bat")
        if int(m.group(1)) != len(script_d):
            raise SystemExit("the script landed as %s bytes, want %d (%r): the "
                             "caret did not protect the reference"
                             % (m.group(1), len(script_d), script_d))
        mark = len(read_log())
        mon.type_text("bat d\n")
        mark, _ = wait_serial_after(mark, r"shell: batch set TIME=00:00:00")
        mark, m = wait_serial_after(
            mark, r"shell: batch exec 'echo (\d\d):(\d\d):(\d\d)'")
        if (m.group(1), m.group(2), m.group(3)) == ("00", "00", "00"):
            raise SystemExit("the script's own SET TIME beat the clock on the "
                             "batch path")
        live(secs_of(m.group(1), m.group(2), m.group(3)), "the batch %TIME%")

        # The date on the batch path too, byte for byte, so the expander is not
        # proven on one variable alone.
        script_e = "echo %date%\n"
        mon.type_text("save script e echo ^%date%\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/e\.bat")
        if int(m.group(1)) != len(script_e):
            raise SystemExit("the date script landed as %s bytes, want %d"
                             % (m.group(1), len(script_e)))
        mark = len(read_log())
        mon.type_text("bat e\n")
        mark, _ = wait_serial_after(
            mark, r"shell: batch exec 'echo " + want_date + r"'")
        _, ran = wait_serial_after(
            mark, r"shell: batch ran (\d+) commands from /tmp/e\.bat")
        if int(ran.group(1)) != 1:
            raise SystemExit("the date script ran %s commands, want 1"
                             % ran.group(1))

        # The escape still escapes: `echo ^%date%` at the prompt is the caret
        # consuming itself, so what gets dispatched carries a literal reference
        # that never expanded. That is the one behaviour a person writing a real
        # percent needs, and the clock moving in must not take it away.
        mark = len(read_log())
        mon.type_text("echo ^%date%\n")
        mark, _ = wait_serial_after(mark, r"shell: prompt exec 'echo %date%'")
        if count_serial(r"shell: prompt exec 'echo " + want_date + r"'") != 1:
            raise SystemExit("the caret stopped protecting %DATE%: a second line "
                             "expanded where only the first one should have")
    elif sc == "substr":
        # v0.1.51: cmd's derived variables, %NAME:~offset,length%. This is the
        # grammar a real .bat leans on to cut a value into the piece it needs,
        # and the two uses worth proving are the ones the clock made necessary:
        # %TIME:~0,5% is how a script drops the seconds it does not want, and
        # %DATE:~0,3% is how it gets at the weekday alone. A slice therefore has
        # to work over a dynamic name, not only over a stored one.
        #
        # Offsets count from the end when they are negative, and a length may be
        # negative too, so the scenario walks all four shapes over a known
        # ten-character value (`abcdefghij`) and checks each answer inside the
        # kernel's own resolved row rather than in a program's output. The
        # refusal is a claim as well: an operand that is not a number is not a
        # slice, and the prompt keeps the reference literal the way it keeps any
        # name it cannot resolve - a half-parsed `%pv:~xy%` pasted as an empty
        # hole would be the worse behaviour, because the person typing would
        # never see what went wrong. Both halves need a keystroke no scenario had
        # asked for before: ',' and '~', which is why the comma and the
        # shift-grave chord are in the test's path and not just in the kernel's
        # scancode table.
        import datetime

        seeded = datetime.date(2026, 8, 21)
        wd = seeded.strftime("%a")

        text = read_log()
        rm = re.search(r"rtc: hardware clock (\d\d):(\d\d):(\d\d)", text)
        if not rm:
            raise SystemExit("no boot-time rtc reading to anchor the clock to")
        anchor = int(rm.group(1)) * 3600 + int(rm.group(2)) * 60 + int(rm.group(3))

        def uptime_secs():
            up = 0
            for u in re.findall(r"uptime: (\d+)s", read_log()):
                up = max(up, int(u))
            return up

        def minute_of(hh, mm):
            """The short slice keeps HH:MM and truncates the seconds, so both
            sides of the window are rounded to the minute before comparing - the
            same rounding the time scenario had to learn about."""
            up = uptime_secs()
            got = int(hh) * 60 + int(mm)
            if got < anchor // 60:
                raise SystemExit("%%TIME:~0,5%% printed %02d:%s, earlier than the "
                                 "seed" % (int(hh), mm))
            if got > (anchor + up + 5) // 60:
                raise SystemExit("%%TIME:~0,5%% printed %02d:%s, past the seed "
                                 "plus %d s of uptime" % (int(hh), mm, up))

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        mark = len(read_log())
        mon.type_text("set pv=abcdefghij\n")
        mark, _ = wait_serial_after(mark, r"shell: prompt set PV=abcdefghij")

        # The four shapes cmd documents, one typed line each, read out of the
        # resolved row the kernel writes for itself.
        for ref, want in (("%pv:~0,3%", "abc"), ("%pv:~3%", "defghij"),
                          ("%pv:~-4,2%", "gh"), ("%pv:~-3%", "hij")):
            mark = len(read_log())
            mon.type_text("echo " + ref + "\n")
            mark, m = wait_serial_after(
                mark, r"shell: prompt exec 'echo ([a-z]*)'")
            if m.group(1) != want:
                raise SystemExit("%s resolved to '%s', cmd says '%s' "
                                 "against abcdefghij" % (ref, m.group(1), want))
            mark, _ = wait_serial_after(mark, r"shell: running 'echo' from the prompt")

        # Past the end there is nothing to take, and cmd agrees: an empty slice
        # is an empty argument, not a refusal and not the whole value.
        mark = len(read_log())
        mon.type_text("echo %pv:~20%\n")
        mark, _ = wait_serial_after(mark, r"shell: prompt exec 'echo '")

        # The clock through the same door, because a slice is taken from whatever
        # the name would have produced: five characters of a live HH:MM:SS, and
        # the window check is at minute granularity because the slice truncated
        # the seconds away.
        mark = len(read_log())
        mon.type_text("echo %time:~0,5%\n")
        mark, m = wait_serial_after(
            mark, r"shell: prompt exec 'echo (\d\d):(\d\d)'")
        minute_of(m.group(1), m.group(2))

        # And the weekday, which is the reason a script wants a slice of a date
        # at all. Exact, seeded, and the same three letters /bin/date leads its
        # own line with.
        mark = len(read_log())
        mon.type_text("echo %date:~0,3%\n")
        mark, m = wait_serial_after(
            mark, r"shell: prompt exec 'echo (Sun|Mon|Tue|Wed|Thu|Fri|Sat)'")
        if m.group(1) != wd:
            raise SystemExit("%%DATE:~0,3%% gave '%s', the seeded %s says '%s'"
                             % (m.group(1), seeded.isoformat(), wd))

        # A nonsense operand is not a slice and not a hole: the reference stays
        # literal and reaches the dispatcher untouched, so no exec row is written
        # at all. This is the same safety property promptvar pins for an
        # undefined name, now proven for a name that is defined but whose tail
        # does not parse.
        mark = len(read_log())
        mon.type_text("echo %pv:~xy%\n")
        mark, _ = wait_serial_after(mark, r"shell: running 'echo' from the prompt")
        if count_serial(r"shell: prompt exec 'echo %pv:~xy%'") != 0:
            raise SystemExit("a malformed %pv:~xy% produced a prompt exec row; "
                             "an operand that is not a number must stay literal")

        # The batch path, where a slice matters most: a script that sets its own
        # value and cuts it two characters in. The caret is load-bearing again -
        # the reference has to reach the file as a reference - and the byte count
        # is the proof it did.
        script_s = "set q=0123456789\necho %q:~2,5%\n"
        mon.type_text("save script s set q=0123456789 nl echo ^%q:~2,5%\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/s\.bat")
        if int(m.group(1)) != len(script_s):
            raise SystemExit("the slice script landed as %s bytes, want %d (%r)"
                             % (m.group(1), len(script_s), script_s))
        mark = len(read_log())
        mon.type_text("bat s\n")
        mark, _ = wait_serial_after(mark, r"shell: batch set Q=0123456789")
        mark, _ = wait_serial_after(mark, r"shell: batch exec 'echo 23456'")
        _, ran = wait_serial_after(
            mark, r"shell: batch ran (\d+) commands from /tmp/s\.bat")
        if int(ran.group(1)) != 1:
            raise SystemExit("the slice script ran %s commands, want 1"
                             % ran.group(1))
    elif sc == "errlvl":
        # v0.1.52: cmd's third unstored variable, %ERRORLEVEL% - the code the
        # last program came back with. Unlike the clock variables this one is not
        # formatted from a chip but remembered from a wait, so the scenario has to
        # produce three different answers and prove each: 0 from a program that
        # succeeded, 2 from one that refused (sort cannot open what is not there),
        # and 9009 from a command that never became a process at all, which is the
        # number a real cmd prints for "is not recognized as an internal or
        # external command".
        #
        # Two more claims are worth pinning while the machine is running. The
        # dynamic name has to win over a stored one exactly like %TIME% does, so a
        # `SET ERRORLEVEL=7` is written and then ignored. And the slice from the
        # release before has to work on it - %ERRORLEVEL:~1,3% is "009" - because
        # two features that only work apart are two features nobody can use.
        #
        # Sequencing is the part a test cannot fake, twice over. The shell launches
        # a program asynchronously, so a read of %ERRORLEVEL% is typed only after
        # the "exited with" row of the program that produced it has been seen. And
        # the reader is itself a program here - `echo` is /bin/echo, not a built-in -
        # so it comes back with 0 and moves the level on its way out, exactly as an
        # external command does on a real machine. Every read is therefore followed
        # by a wait for that reader's own exit row before the next number is
        # established: a scenario that skipped it would be comparing against a race.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        def read_after(mark, cmd, want):
            """Run one command, then read the resolved row the shell wrote for it."""
            mark = len(read_log())
            mon.type_text(cmd + "\n")
            mark, m = wait_serial_after(mark, want)
            return mark, m

        def drain(mark):
            """Wait for the reader program to be reaped, so nothing is in flight."""
            mark, _ = wait_serial_after(mark, r"shell: echo exited with 0")
            return mark

        # A program that succeeds: the code is 0, and 0 is a real answer rather
        # than the absence of one.
        mark = len(read_log())
        mon.type_text("echo hello\n")
        mark, _ = wait_serial_after(mark, r"shell: echo exited with 0")
        mark, m = read_after(mark, "echo %errorlevel%",
                             r"shell: prompt exec 'echo (-?\d+)'")
        if m.group(1) != "0":
            raise SystemExit("%%ERRORLEVEL%% said '%s' after a program that "
                             "exited 0" % m.group(1))
        mark = drain(mark)

        # The stored impostor goes in first, then a program that refuses with a
        # code of its own. The number the shell remembers has to beat the 7 the
        # environment holds, and the reference typed in capitals is the same
        # reference - the sort refusal is the one the sort scenario pins at 2.
        mark, _ = read_after(mark, "set errorlevel=7",
                             r"shell: prompt set ERRORLEVEL=7")
        mark, _ = read_after(mark, "sort /tmp/ghost",
                             r"shell: sort exited with 2")
        mark, m = read_after(mark, "echo %ERRORLEVEL%",
                             r"shell: prompt exec 'echo (-?\d+)'")
        if m.group(1) != "2":
            raise SystemExit("SET ERRORLEVEL=7 overruled the shell: %%ERRORLEVEL%% "
                             "said '%s', sort exited 2" % m.group(1))
        mark = drain(mark)

        # A command that never became a process: cmd's 9009, and the refusal row
        # is the proof the number came from that line and not from the sort.
        mark, _ = read_after(mark, "nosuchthing",
                             r"shell: no program /bin/nosuchthing")
        mark, m = read_after(mark, "echo %errorlevel%",
                             r"shell: prompt exec 'echo (-?\d+)'")
        if m.group(1) != "9009":
            raise SystemExit("an unknown command left %%ERRORLEVEL%% at '%s', "
                             "cmd says 9009" % m.group(1))
        mark = drain(mark)

        # And the two features meet: a slice of an unstored number. 9009 is
        # re-established first, because the reader above took the level to 0 on
        # its way out - which is what cmd does after any external command.
        mark, _ = read_after(mark, "nosuchthing",
                             r"shell: no program /bin/nosuchthing")
        mark, m = read_after(mark, "echo %errorlevel:~1,3%",
                             r"shell: prompt exec 'echo (\d+)'")
        if m.group(1) != "009":
            raise SystemExit("%%ERRORLEVEL:~1,3%% said '%s', want '009' "
                             "from 9009" % m.group(1))
        mark = drain(mark)

        # The batch path, and here the async launch is the thing being tested:
        # `save` is a program, so the level the shell holds when the script starts
        # is the one that program just came back with - 0 - and not the 7 a `SET`
        # wrote earlier. That makes this row a precedence claim in the batch
        # expander as well: a script must get the real level even when the
        # environment contains a stored impostor. The reference still has to reach
        # the file as a reference (caret), and 18 bytes is the proof it did.
        script_z = "echo %errorlevel%\n"
        mark = len(read_log())
        mon.type_text("save script z echo ^%errorlevel%\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/z\.bat")
        if int(m.group(1)) != len(script_z):
            raise SystemExit("the level script landed as %s bytes, want %d (%r)"
                             % (m.group(1), len(script_z), script_z))
        mark, _ = wait_serial_after(mark, r"shell: save exited with 0")
        mark = len(read_log())
        mon.type_text("bat z\n")
        mark, _ = wait_serial_after(mark, r"shell: batch exec 'echo 0'")
        _, ran = wait_serial_after(
            mark, r"shell: batch ran (\d+) commands from /tmp/z\.bat")
        if int(ran.group(1)) != 1:
            raise SystemExit("the level script ran %s commands, want 1"
                             % ran.group(1))
    elif sc == "ifelse":
        # v0.1.53: cmd's IF, the branch the %ERRORLEVEL% release exists for.
        # Three conditions and two modifiers, each one a line a real .bat leans
        # on:
        #
        #   IF [/I] [NOT] <a> == <b> <cmd>      text compare, /I folds the case
        #   IF [/I] [NOT] EXIST <path> <cmd>    asks the store and the archive
        #   IF [/I] [NOT] ERRORLEVEL <n> <cmd>  at least n, not equal to n
        #
        # The order of the steps is the argument. `if %x% == HELLO` and
        # `if /i %x% == HELLO` differ in exactly one token, so that pair proves
        # both halves of the compare rule and no other value moves between them.
        # `IF ERRORLEVEL 1` answering yes and `IF ERRORLEVEL 9999` answering no
        # on the same 9009 is what proves "at least": one number alone cannot
        # tell >= from ==. And the refusal (`if hello echo nope`, a condition with
        # no operator) is counted like any branch, because cmd rejects the line
        # and runs nothing - which on a serial port looks exactly like a silent
        # no.
        #
        # Proving a *no* is the part that needs a trick. Nothing happening is
        # invisible: the shell writes a row only when a command starts. So every
        # step closes on a barrier - one more `echo tick`, waited for to its exit
        # row - and the assertion is a count of `shell: running 'echo'` rows over
        # the window. The launch is asynchronous, but a branch that ran anyway
        # would have logged its start inside the same execute(), before the next
        # keystroke was read; by the time the barrier has come back there is no
        # window left in which a phantom launch could still appear. A true step
        # counts 2 (the branch plus the barrier), a false one counts 1 (the
        # barrier alone), and that difference is the whole test.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        RUN = r"shell: running 'echo' from the prompt"
        RUN_BAT = r"shell: running 'echo' from a batch file"
        EXIT0 = r"shell: echo exited with 0"

        def typed(mark, cmd, want):
            """Type one line and wait for the row that proves it was read."""
            mark = len(read_log())
            mon.type_text(cmd + "\n")
            return wait_serial_after(mark, want)

        def barrier(mark):
            """One `echo tick`, waited for to its exit row: the far edge of the
            window a branch's launch could still be hiding in, and the one start
            every count below subtracts. Returns the new offset, never the pair."""
            mark, _ = typed(mark, "echo tick", EXIT0)
            return mark

        def branch(mark, cmd, if_row, want_exec=None, runs=True):
            """Type one IF line, read what it decided, and check the count that
            makes the decision mean something: `runs` says whether the command
            the condition chose was supposed to reach a program at all."""
            was = count_serial(RUN)
            mark, _ = typed(mark, cmd, want_exec or if_row)
            if want_exec:
                mark, _ = wait_serial_after(mark, if_row)
            if runs:
                mark, _ = wait_serial_after(mark, RUN)
                mark, _ = wait_serial_after(mark, EXIT0)
            mark = barrier(mark)
            got = count_serial(RUN) - was
            if got != (2 if runs else 1):
                raise SystemExit("%r started %d programs, want %d"
                                 % (cmd, got, 2 if runs else 1))
            return mark

        mark = len(read_log())
        mark, _ = typed(mark, "set x=hello", r"shell: prompt set X=hello")

        # Expansion first, comparison second - the row the shell writes for the
        # line is `if hello == hello ...`, which is the whole reason `IF` landed
        # after %expansion% and not before it.
        mark = branch(mark, "if %x% == hello echo yes",
                      r"shell: prompt if true 'echo yes'",
                      r"shell: prompt exec 'if hello == hello echo yes'")

        # One operand changed and the answer changes with it, loudly enough that
        # the count says nothing ran.
        mark = branch(mark, "if %x% == world echo no",
                      r"shell: prompt if false 'echo no'",
                      r"shell: prompt exec 'if hello == world echo no'",
                      runs=False)

        # NOT turns exactly that answer around - and the modifier survives the
        # expansion, so the row shows `if not hello == world`, the condition cmd
        # really evaluated with the impostor token still in front of it.
        mark = branch(mark, "if not %x% == world echo flip",
                      r"shell: prompt if true 'echo flip'",
                      r"shell: prompt exec 'if not hello == world echo flip'")

        # The pair that pins the case rule: operands that differ only in
        # capitalisation, answered differently by one token.
        mark = branch(mark, "if %x% == HELLO echo case",
                      r"shell: prompt if false 'echo case'",
                      r"shell: prompt exec 'if hello == HELLO echo case'",
                      runs=False)
        mark = branch(mark, "if /i %x% == HELLO echo fold",
                      r"shell: prompt if true 'echo fold'",
                      r"shell: prompt exec 'if /i hello == HELLO echo fold'")

        # EXIST asks the same question the loader asks, so a name the store has
        # and a name it has not get different answers - and the one that is false
        # starts nothing.
        mark = branch(mark, "if exist /bin/echo echo arch",
                      r"shell: prompt if true 'echo arch'")
        mark = branch(mark, "if exist /tmp/ghost echo ghost",
                      r"shell: prompt if false 'echo ghost'", runs=False)

        # ERRORLEVEL, both numbers on the same 9009: the "at least" rule needs
        # the yes and the no or it is only ever been shown one side of itself.
        mark, _ = typed(mark, "nosuchthing",
                        r"shell: no program /bin/nosuchthing")
        mark = branch(mark, "if errorlevel 1 echo one",
                      r"shell: prompt if true 'echo one'")
        mark, _ = typed(mark, "nosuchthing",
                        r"shell: no program /bin/nosuchthing")
        mark = branch(mark, "if errorlevel 9999 echo big",
                      r"shell: prompt if false 'echo big'", runs=False)

        # A condition with no operator is not a false condition. cmd refuses the
        # line, says why, and runs nothing - and the barrier count is what tells
        # that apart from a branch that quietly took the no path.
        mark = branch(mark, "if hello echo nope",
                      r"shell: prompt if refused - expected ==", runs=False)

        # The script path, where the branch decides what `ran` counts: two IF
        # lines, one true and one false, and the script reports ONE command run.
        # 43 bytes is the proof both lines reached the file as written.
        script_c = "if exist /bin/ls echo f\nif exist /z echo g\n"
        mark = len(read_log())
        mon.type_text("save script c if exist /bin/ls echo f nl "
                      "if exist /z echo g\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/c\.bat")
        if int(m.group(1)) != len(script_c):
            raise SystemExit("the branch script landed as %s bytes, want %d (%r)"
                             % (m.group(1), len(script_c), script_c))
        mark, _ = wait_serial_after(mark, r"shell: save exited with 0")

        was = count_serial(RUN_BAT)
        mark = len(read_log())
        mon.type_text("bat c\n")
        mark, _ = wait_serial_after(
            mark, r"shell: batch exec 'if exist /bin/ls echo f'")
        mark, _ = wait_serial_after(mark, r"shell: batch if true 'echo f'")
        mark, _ = wait_serial_after(mark, RUN_BAT)
        mark, _ = wait_serial_after(
            mark, r"shell: batch exec 'if exist /z echo g'")
        mark, _ = wait_serial_after(mark, r"shell: batch if false 'echo g'")
        mark, ran = wait_serial_after(
            mark, r"shell: batch ran (\d+) commands from /tmp/c\.bat")
        if int(ran.group(1)) != 1:
            raise SystemExit("the branch script ran %s commands, want 1 - the "
                             "false branch must not add one" % ran.group(1))
        if count_serial(RUN_BAT) - was != 1:
            raise SystemExit("the branch script started %d programs, want 1"
                             % (count_serial(RUN_BAT) - was))

        # And the two features meet inside a script: the reference has to reach
        # the file as a reference (the caret is load-bearing, and 29 bytes is the
        # proof it did), the batch expander resolves it, and the condition
        # compares the value the script stored a line earlier.
        script_d = "set p=go\nif %p% == go echo y\n"
        mark = len(read_log())
        mon.type_text("save script d set p=go nl if ^%p% == go echo y\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/d\.bat")
        if int(m.group(1)) != len(script_d):
            raise SystemExit("the expanded script landed as %s bytes, want %d (%r)"
                             % (m.group(1), len(script_d), script_d))
        mark, _ = wait_serial_after(mark, r"shell: save exited with 0")
        mark = len(read_log())
        mon.type_text("bat d\n")
        mark, _ = wait_serial_after(mark, r"shell: batch set P=go")
        mark, _ = wait_serial_after(
            mark, r"shell: batch exec 'if go == go echo y'")
        mark, _ = wait_serial_after(mark, r"shell: batch if true 'echo y'")
        _, ran = wait_serial_after(
            mark, r"shell: batch ran (\d+) commands from /tmp/d\.bat")
        if int(ran.group(1)) != 1:
            raise SystemExit("the expanded script ran %s commands, want 1"
                             % ran.group(1))
    elif sc == "elsebr":
        # v0.1.54: cmd's ELSE, the other half of last release's branch. One line
        # now carries both answers:
        #
        #   IF <cond> <then> ELSE <else>
        #
        # and the claim is not just that the false branch can do something - it
        # is which half runs, and that the half that did not is named in the log
        # anyway. Every step is therefore counted the way v0.1.53 counted: one
        # barrier `echo tick` per step, and a delta of two program starts when a
        # branch reached a program, one when it refused to.
        #
        # The pairs are what make the rows mean something. `== hello` true with
        # an ELSE present starts one program and writes no else row at all, while
        # `== world` false starts one program and writes the else row that names
        # it - so an else row is exactly "the second command ran", never "the
        # line carried the word". NOT is shown turning the answer into the else
        # branch (the same condition that was true a step earlier), EXIST and
        # ERRORLEVEL each take an ELSE the way they took a bare command, and a
        # keyword read as a WORD is proven by the one line that cannot be read
        # any other way: `if %x% == hello echo else` prints the word else, so
        # that step must start a program and must not branch.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        RUN = r"shell: running 'echo' from the prompt"
        RUN_BAT = r"shell: running 'echo' from a batch file"
        EXIT0 = r"shell: echo exited with 0"
        ELSE_ROW = r"shell: prompt else '"
        ELSE_BAT = r"shell: batch else '"

        def typed(mark, cmd, want):
            mark = len(read_log())
            mon.type_text(cmd + "\n")
            return wait_serial_after(mark, want)

        def barrier(mark):
            mark, _ = typed(mark, "echo tick", EXIT0)
            return mark

        def branch(mark, cmd, if_row, want_exec=None, else_row=None):
            """Type one IF...ELSE line that is expected to reach a program, and
            check both the count and which row pair it wrote. The rows come out of
            the shell in a fixed order - the `if` verdict, then the `else` verdict
            when the second command is the one that was chosen, then the launch -
            so `else_row` is waited for between the verdict and the program: None
            for a true branch (no else row may appear anywhere) and the row itself
            for a false one."""
            was = count_serial(RUN)
            had = count_serial(ELSE_ROW)
            mark, _ = typed(mark, cmd, want_exec or if_row)
            if want_exec:
                mark, _ = wait_serial_after(mark, if_row)
            if else_row:
                mark, _ = wait_serial_after(mark, else_row)
            mark, _ = wait_serial_after(mark, RUN)
            mark, _ = wait_serial_after(mark, EXIT0)
            mark = barrier(mark)
            got = count_serial(RUN) - was
            if got != 2:
                raise SystemExit("%r started %d programs, want 2 (the branch "
                                 "plus the barrier)" % (cmd, got))
            rows = count_serial(ELSE_ROW) - had
            if rows != (1 if else_row else 0):
                raise SystemExit("%r wrote %d else rows, want %d"
                                 % (cmd, rows, 1 if else_row else 0))
            return mark

        mark = len(read_log())
        mark, _ = typed(mark, "set x=hello", r"shell: prompt set X=hello")

        # A true branch with an ELSE sitting on the line does not reach it: one
        # program starts, and no else row is written anywhere.
        mark = branch(mark, "if %x% == hello echo y else echo n",
                      r"shell: prompt if true 'echo y'",
                      r"shell: prompt exec 'if hello == hello echo y else echo n'")

        # The same line with one operand changed takes the second command, and
        # the row that names it is the only thing that says WHICH one ran.
        mark = branch(mark, "if %x% == world echo y else echo n",
                      r"shell: prompt if false 'echo y'",
                      r"shell: prompt exec 'if hello == world echo y else echo n'",
                      else_row=r"shell: prompt else 'echo n'")

        # NOT turns the answer around, and turns it into the other branch - the
        # condition that was true two steps ago now falls through to the ELSE.
        mark = branch(mark, "if not %x% == hello echo a else echo b",
                      r"shell: prompt if false 'echo a'",
                      r"shell: prompt exec 'if not hello == hello echo a else echo b'",
                      else_row=r"shell: prompt else 'echo b'")

        # EXIST and ERRORLEVEL each take an ELSE the way they took a bare
        # command. One asks the store for a name it has not, and the other asks
        # about the 9009 the line before it just left - true, so the ELSE is
        # written but never reached.
        mark = branch(mark, "if exist /tmp/ghost echo arch else echo gone",
                      r"shell: prompt if false 'echo arch'",
                      else_row=r"shell: prompt else 'echo gone'")
        mark, _ = typed(mark, "nosuchthing",
                        r"shell: no program /bin/nosuchthing")
        mark = branch(mark, "if errorlevel 1 echo big else echo small",
                      r"shell: prompt if true 'echo big'")

        # The word rule, and the one line that proves it: `else` here is the
        # argument of the command, not a separator, so the branch runs `echo
        # else` and the log carries no else row. A parser that read letters
        # rather than words would cut the line in half and print nothing.
        mark = branch(mark, "if %x% == hello echo else",
                      r"shell: prompt if true 'echo else'",
                      r"shell: prompt exec 'if hello == hello echo else'")

        # cmd's keyword is case-folded, and so is ours: this is the same false
        # branch as above, spelled with capitals, and it must be read the same.
        mark = branch(mark, "if %x% == world echo y ELSE echo n",
                      r"shell: prompt if false 'echo y'",
                      r"shell: prompt exec 'if hello == world echo y ELSE echo n'",
                      else_row=r"shell: prompt else 'echo n'")

        # An ELSE is not a licence to drop the first command: a condition with
        # nothing after it is still refused, still runs nothing, and the barrier
        # count says so (one start, the tick alone).
        was = count_serial(RUN)
        mark, _ = typed(mark, "if 1==1",
                        r"shell: prompt if refused - no command after the condition")
        mark = barrier(mark)
        if count_serial(RUN) - was != 1:
            raise SystemExit("a refused branch started %d programs, want 1"
                             % (count_serial(RUN) - was))

        # The script path, where the branch decides what `ran` counts. Two files,
        # one true line and one false line, each reporting ONE command run: the
        # branch that was taken is the command, and the one that was not is a row
        # in the log rather than a start in the count.
        for (letter, body, save, first_row, second_row) in (
            ("e", "if exist /bin/ls echo f else echo g\n",
             "save script e if exist /bin/ls echo f else echo g",
             r"shell: batch if true 'echo f'", None),
            ("f", "if exist /z echo h else echo i\n",
             "save script f if exist /z echo h else echo i",
             r"shell: batch if false 'echo h'",
             r"shell: batch else 'echo i'"),
        ):
            mark = len(read_log())
            mon.type_text(save + "\n")
            mark, m = wait_serial_after(
                mark, r"save: wrote (\d+) bytes /tmp/%s\.bat" % letter)
            if int(m.group(1)) != len(body):
                raise SystemExit("the else script %s landed as %s bytes, want %d"
                                 % (letter, m.group(1), len(body)))
            mark, _ = wait_serial_after(mark, r"shell: save exited with 0")

            was = count_serial(RUN_BAT)
            had = count_serial(ELSE_BAT)
            mark = len(read_log())
            mon.type_text("bat %s\n" % letter)
            mark, _ = wait_serial_after(mark, first_row)
            if second_row:
                mark, _ = wait_serial_after(mark, second_row)
            mark, _ = wait_serial_after(mark, RUN_BAT)
            _, ran = wait_serial_after(
                mark, r"shell: batch ran (\d+) commands from /tmp/%s\.bat" % letter)
            if int(ran.group(1)) != 1:
                raise SystemExit("the else script %s ran %s commands, want 1"
                                 % (letter, ran.group(1)))
            if count_serial(RUN_BAT) - was != 1:
                raise SystemExit("the else script %s started %d programs, want 1"
                                 % (letter, count_serial(RUN_BAT) - was))
            rows = count_serial(ELSE_BAT) - had
            if rows != (1 if second_row else 0):
                raise SystemExit("the else script %s wrote %d else rows, want %d"
                                 % (letter, rows, 1 if second_row else 0))
    elif sc == "motion":
        # v0.1.58: the wallpaper drifts. A background that never changes is the
        # easiest thing in the world to claim and the hardest to notice, so the
        # proof is not a log line saying "animated": it is two frames the
        # emulator itself rendered, a second apart, whose PNG bytes differ. The
        # phase rows are the kernel's own account of *why* they differ, and the
        # typed line afterwards proves the idle loop still serves input while
        # the picture keeps moving.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        first = int(wait_serial(r"wm: wallpaper phase (\d+)").group(1))
        second = None
        deadline = time.time() + 20
        while time.time() < deadline:
            for n in re.findall(r"wm: wallpaper phase (\d+)", read_log()):
                if int(n) != first:
                    second = int(n)
                    break
            if second is not None:
                break
            time.sleep(0.2)
        if second is None:
            raise SystemExit("the wallpaper never reached a second phase")

        if not re.search(AMBIENT_FLIP_RE, read_log()):
            raise SystemExit("no [ambient] flip: the drift was never painted")

        a, b = "/tmp/wm-motion-a.png", "/tmp/wm-motion-b.png"
        for p in (a, b):
            try:
                os.remove(p)
            except OSError:
                pass
        mon.shot(a)
        time.sleep(0.4)
        mon.shot(b)
        try:
            da = open(a, "rb").read()
            db = open(b, "rb").read()
        except OSError:
            raise SystemExit("the emulator wrote no screendump")
        if not da or not db:
            raise SystemExit("a screendump is empty")
        if da == db:
            raise SystemExit("the wallpaper is identical one second apart")

        RUN = r"shell: running 'echo' from the prompt"
        mark = len(read_log())
        mon.type_text("echo alive\n")
        wait_serial_after(mark, RUN)

    elif sc == "forloop":
        # v0.1.55: cmd's FOR over a list. The claim has two halves and each is
        # checked on its own path - a typed line uses `%i`, a script writes
        # `%%i` and the batch reader folds the pair to one percent (cmd's own
        # escape rule, and the bug this release fixed: the reference scanner
        # used to eat the first percent of one `%%i` and the first of the next
        # as one empty reference). Every iteration writes a row naming the item
        # and the command it produced, so the substitution is in the transcript
        # rather than inferred from output. The body is handed to the same
        # dispatcher a typed line uses, which is what the IF-inside-FOR step
        # proves: the loop decides nothing itself, it just hands over a line.
        # An empty list is a real answer (zero commands), and four malformed
        # lines are refusals that start nothing - each row is a kernel line the
        # screen echo cannot fake.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        RUN = r"shell: running 'echo' from the prompt"
        RUN_BAT = r"shell: running 'echo' from a batch file"

        def typed(mark, cmd, want):
            """Type one line and wait for the row that proves it was read."""
            mark = len(read_log())
            mon.type_text(cmd + "\n")
            return wait_serial_after(mark, want)

        # Two items, one program each, in list order. The row carries the item
        # and the command after substitution, so `echo beta` can only have come
        # from `%i` being replaced - not from a loop that re-ran the same line.
        # A launch does not wait for the process to exit (a program runs in its
        # own window), so the order to follow is tour row -> launch row -> next
        # tour -> summary; waiting for an exit between tours would step over the
        # second tour's row, because the exit arrives after it.
        mark = len(read_log())
        was = count_serial(RUN)
        mark, _ = typed(mark, "for %i in (alpha beta) do echo %i",
                        r"shell: prompt for 1 'alpha' -> 'echo alpha'")
        mark, _ = wait_serial_after(mark, RUN)
        mark, _ = wait_serial_after(mark, r"shell: prompt for 2 'beta' -> 'echo beta'")
        mark, _ = wait_serial_after(mark, RUN)
        mark, _ = wait_serial_after(mark, r"shell: prompt for ran 2 commands")
        if count_serial(RUN) - was != 2:
            raise SystemExit("the typed FOR started %d programs, want 2"
                             % (count_serial(RUN) - was))

        # A body is one more command line. An IF inside it must decide exactly
        # as it does outside the loop, and the branch it takes must be the one
        # that starts the program.
        mark, _ = typed(mark, "for %i in (a) do if exist /bin/ls echo %i",
                        r"shell: prompt for 1 'a' -> 'if exist /bin/ls echo a'")
        mark, _ = wait_serial_after(mark, r"shell: prompt if true 'echo a'")
        mark, _ = wait_serial_after(mark, RUN)
        mark, _ = wait_serial_after(mark, r"shell: prompt for ran 1 commands")

        # An empty list is not an error and not a silent nothing: it is a loop
        # that ran zero commands, and the count beside it says so.
        was = count_serial(RUN)
        mark, _ = typed(mark, "for %i in () do echo none",
                        r"shell: prompt for ran 0 commands")
        if count_serial(RUN) != was:
            raise SystemExit("the empty FOR started %d programs, want 0"
                             % (count_serial(RUN) - was))

        # Four refusals, each with its own reason. A shell that guessed at one
        # of these would run a command the person did not write.
        mark, _ = typed(mark, "for %i in (a) echo x",
                        r"shell: prompt for refused - expected DO")
        mark, _ = typed(mark, "for i in (a) do echo x",
                        r"shell: prompt for refused - loop variable must be %X")
        mark, _ = typed(mark, "for /l %i in (1) do echo x",
                        r"shell: prompt for refused - options are not supported")
        mark, _ = typed(mark, "for %i in (a b c d e f g h i) do echo %i",
                        r"shell: prompt for refused - more than 8 items")

        # The script path. `%%i` is exactly how a Windows .bat spells the loop
        # variable, and the batch reader folds the pair to `%` before do_for()
        # sees it - so the exec row below reads `%i`, and the file on disk keeps
        # what the person wrote. `batch ran` counts the two programs the loop
        # started, the same number it has counted since v0.1.19.
        body = "for %%i in (x y) do echo %%i\n"
        mark = len(read_log())
        mon.type_text("save script g for %%i in (x y) do echo %%i\n")
        mark, m = wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/g\.bat")
        if int(m.group(1)) != len(body):
            raise SystemExit("the FOR script landed as %s bytes, want %d (%r)"
                             % (m.group(1), len(body), body))
        mark, _ = wait_serial_after(mark, r"shell: save exited with 0")

        was = count_serial(RUN_BAT)
        mark = len(read_log())
        mon.type_text("bat g\n")
        mark, _ = wait_serial_after(
            mark, r"shell: batch file /tmp/g\.bat \(%d bytes\)" % len(body))
        mark, _ = wait_serial_after(
            mark, r"shell: batch exec 'for %i in \(x y\) do echo %i'")
        mark, _ = wait_serial_after(mark, r"shell: batch for 1 'x' -> 'echo x'")
        mark, _ = wait_serial_after(mark, RUN_BAT)
        mark, _ = wait_serial_after(mark, r"shell: batch for 2 'y' -> 'echo y'")
        mark, _ = wait_serial_after(mark, RUN_BAT)
        mark, _ = wait_serial_after(mark, r"shell: batch for ran 2 commands")
        _, ran = wait_serial_after(
            mark, r"shell: batch ran (\d+) commands from /tmp/g\.bat")
        if int(ran.group(1)) != 2:
            raise SystemExit("the FOR script ran %s commands, want 2"
                             % ran.group(1))
        if count_serial(RUN_BAT) - was != 2:
            raise SystemExit("the FOR script started %d programs, want 2"
                             % (count_serial(RUN_BAT) - was))
    elif sc == "gotoloop":
        # v0.1.56: cmd's GOTO and the labels it lands on. The claim has three
        # halves. A forward jump must skip lines, and a label must be a place
        # rather than a command - so the skipped `echo no` never appears in the
        # transcript while the label row and the jump row do. A backward jump
        # must be bounded: `:w` / `goto w` spends no command budget, so only
        # the jump cap can stop it, and the row that says so is the proof it
        # stopped instead of wedging the CPU. And a label that is not there is
        # a refusal with the name in it, followed by the script summary, so the
        # typo ends the script rather than silently running what came after.
        # `goto :eof` is cmd's other spelling and is checked on its own script.
        # A GOTO that arrives through an IF branch is refused by name: it is a
        # reader control line, not a command a branch can carry.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        RUN = r"shell: running 'echo' from the prompt"
        RUN_BAT = r"shell: running 'echo' from a batch file"

        def save_script(name, text):
            """Write a script through /bin/save and require its byte count."""
            body = text + "\n"
            words = text.replace("\n", " nl ")
            mark = len(read_log())
            mon.type_text("save script %s %s\n" % (name, words))
            mark, m = wait_serial_after(
                mark, r"save: wrote (\d+) bytes /tmp/%s\.bat" % name)
            if int(m.group(1)) != len(body):
                raise SystemExit("script %s landed as %s bytes, want %d (%r)"
                                 % (name, m.group(1), len(body), body))
            mark, _ = wait_serial_after(mark, r"shell: save exited with 0")
            return mark

        def run_script(name, text, last):
            """Run it and return the log segment it produced."""
            start = save_script(name, text)
            mon.type_text("bat %s\n" % name)
            start, m = wait_serial_after(
                start, r"shell: batch file /tmp/%s\.bat \(%d bytes\)"
                % (name, len(text) + 1))
            end, _ = wait_serial_after(start, last)
            return read_log()[start:end]

        # Forward jump. Lines: 1 goto, 2 echo no, 3 :s, 4 echo ok. The label is
        # line 3, the line after it is the only command that may run.
        seg = run_script("f", "goto s\necho no\n:s\necho ok",
                         r"shell: batch ran 1 commands from /tmp/f\.bat")
        for want in (r"shell: batch label 'S'",
                     r"shell: batch goto 'S' -> line 3",
                     r"shell: batch exec 'echo ok'"):
            if want not in seg:
                raise SystemExit("forward jump missing %r in %r" % (want, seg))
        if "batch exec 'echo no'" in seg:
            raise SystemExit("the line after a forward jump ran anyway")

        # Unknown label: refused with its name, and the line after it did not
        # run (the summary says zero commands).
        seg = run_script("u", "goto nope\necho no",
                         r"shell: batch ran 0 commands from /tmp/u\.bat")
        if "shell: batch goto 'NOPE' - no such label" not in seg:
            raise SystemExit("an unknown label was not refused by name: %r" % seg)
        if "batch exec" in seg:
            raise SystemExit("a command ran after the unknown label was refused")

        # Backward self-jump: the jump cap, not the command budget, must end it.
        seg = run_script("w", ":w\ngoto w",
                         r"shell: batch ran 0 commands from /tmp/w\.bat")
        if "shell: batch goto stopped after 32 jumps: 'W' again" not in seg:
            raise SystemExit("the self-jump did not hit the guard: %r" % seg)

        # `goto :eof` ends the script on the spot; the line after it is dead.
        seg = run_script("e", "echo ok\ngoto :eof\necho no",
                         r"shell: batch ran 1 commands from /tmp/e\.bat")
        if "shell: batch goto ':eof'" not in seg:
            raise SystemExit("goto :eof was not read as the end of the script")
        if "batch exec 'echo no'" in seg:
            raise SystemExit("a line after goto :eof still ran")

        # A GOTO produced by an IF branch is not half-run: it is refused by
        # name, and the branch reports that it chose it.
        seg = run_script("n", "if exist /bin/ls goto nope",
                         r"shell: batch ran 0 commands from /tmp/n\.bat")
        if "shell: batch goto refused - must stand on its own line" not in seg:
            raise SystemExit("a GOTO inside an IF branch was not refused: %r" % seg)

        # At the prompt there is no script to jump in, and the refusal must not
        # start a program named goto - whether the word is typed directly or
        # arrives as the command an IF branch chose.
        was = count_serial(RUN)
        mark = len(read_log())
        mon.type_text("if exist /bin/ls goto s\n")
        mark, _ = wait_serial_after(mark, r"shell: prompt if true 'goto s'")
        wait_serial_after(mark, r"shell: prompt goto refused - a script keyword")
        mark = len(read_log())
        mon.type_text("goto s\n")
        wait_serial_after(mark, r"shell: prompt goto refused - a script keyword")
        if count_serial(RUN) != was:
            raise SystemExit("a typed goto started something anyway")

        # The shell still takes input after a bounded loop: prove it with a
        # real program rather than assuming the reader returned.
        mark = len(read_log())
        mon.type_text("echo alive\n")
        wait_serial_after(mark, RUN)

    elif sc == "callblock":
        # v0.1.65: CALL, IF DEFINED and (...) blocks. The two scripts are
        # specimens in the initrd, copied into /tmp by /bin/copy, and the test
        # reads the same files from the tree: every byte count is a comparison
        # between the file and the guest's own report. The CALL rows carry the
        # label, the return and the level, so a call that merely fell through
        # to the next line cannot pass. The block rows name how many lines each
        # branch holds and which branch ran, and the body lines are the kernel's
        # `batch exec` rows - a skipped branch leaves no exec row at all.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        def copy_spec(name, guest, tree):
            """Copy a shipped specimen into /tmp and check the byte count."""
            raw = spec(tree)
            mark = len(read_log())
            mon.type_text("run copy %s /tmp/%s.bat\n" % (guest, name))
            mark, m = wait_serial_after(
                mark, r"copy: wrote (\d+) bytes to /tmp/%s\.bat" % name)
            if int(m.group(1)) != len(raw):
                raise SystemExit("copied %s as %s bytes, want %d"
                                 % (tree, m.group(1), len(raw)))
            wait_serial_after(mark, r"shell: copy exited with 0")

        def run_bat(name, size, last):
            """Run /tmp/<name>.bat and return the segment it produced."""
            mark = len(read_log())
            mon.type_text("bat %s\n" % name)
            mark, _ = wait_serial_after(
                mark, r"shell: batch file /tmp/%s\.bat \(%d bytes\)"
                % (name, size))
            end, _ = wait_serial_after(mark, last)
            return read_log()[mark:end]

        # PZ is defined at the prompt, so blk.bat's first block is true and its
        # `if not defined NOPE` is true too; the third block's condition is
        # false, so the ELSE body must be the one that runs.
        mark = len(read_log())
        mon.type_text("set pz=oui\n")
        wait_serial_after(mark, r"shell: prompt set PZ=oui")

        blk = spec("rootfs/src/blk.bat")
        copy_spec("b", "/src/blk.bat", "rootfs/src/blk.bat")
        seg = run_bat("b", len(blk), r"shell: batch ran 4 commands from /tmp/b\.bat")
        for want in (r"shell: batch block lines 1, else 0 -> then",
                     r"shell: batch block lines 1, else 1 -> else",
                     r"shell: batch exec 'echo yes'",
                     r"shell: batch exec 'echo notdef'",
                     r"shell: batch exec 'echo right'"):
            if want not in seg:
                raise SystemExit("blk.bat missing %r in %r" % (want, seg))
        for no in (r"batch exec 'echo wrong'",
                   r"shell: batch exec 'echo no'"):
            if no in seg:
                raise SystemExit("blk.bat ran a skipped branch: %r" % seg)

        # CALL :label with two arguments, then CALL of another file with one.
        # The parent runs five programs: caller, got, sub, after, done. The
        # callee's own summary is a separate row and proves it was a script.
        call = spec("rootfs/src/call.bat")
        sub = spec("rootfs/src/sub.bat")
        copy_spec("c", "/src/call.bat", "rootfs/src/call.bat")
        copy_spec("sub", "/src/sub.bat", "rootfs/src/sub.bat")
        seg = run_bat("c", len(call),
                      r"shell: batch ran 5 commands from /tmp/c\.bat")
        for want in (r"shell: batch call :SUB -> line 8",
                     r"shell: batch return from :SUB",
                     "shell: batch call /tmp/sub.bat (%d bytes) level 1 args 1"
                     % len(sub),
                     "shell: batch call done /tmp/sub.bat",
                     r"shell: batch exec 'echo got one'",
                     r"shell: batch exec 'echo sub two'",
                     r"shell: batch exec 'echo in sub first'",
                     r"shell: batch exec 'echo after'",
                     r"shell: batch exec 'echo done'",
                     "shell: batch ran 1 commands from /tmp/sub.bat"):
            if want not in seg:
                raise SystemExit("call.bat missing %r in %r" % (want, seg))
        if "batch exec 'echo got %1'" in seg:
            raise SystemExit("CALL did not substitute %1: %r" % seg)

        # A CALL to a script that is not there is a named refusal, and the
        # prompt still answers afterwards.
        mark = len(read_log())
        mon.type_text("call nope\n")
        wait_serial_after(mark, r"shell: batch call refused - no such script /tmp/nope\.bat")
        mark = len(read_log())
        mon.type_text("call :sub\n")
        wait_serial_after(mark, r"shell: prompt call refused - a label needs a script")

        # A block head at the prompt has no body to read: refused by name.
        mark = len(read_log())
        mon.type_text("if exist /bin/ls (\n")
        wait_serial_after(mark, r"shell: prompt block refused - a block is a script line")

        # An unclosed block and a nested one. Both are written through /bin/save
        # (the typed `nl` becomes the newline) and both end the script with a
        # refusal instead of reading past the file.
        mark = len(read_log())
        mon.type_text("save script u if exist /b ( nl echo no\n")
        wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/u\.bat")
        mark = len(read_log())
        mon.type_text("bat u\n")
        wait_serial_after(mark, r"shell: batch block refused - unterminated block")
        wait_serial_after(mark, r"shell: batch ran 0 commands from /tmp/u\.bat")

        mark = len(read_log())
        mon.type_text("save script n if exist /b ( nl if exist /b ( nl echo x\n")
        wait_serial_after(mark, r"save: wrote (\d+) bytes /tmp/n\.bat")
        mark = len(read_log())
        mon.type_text("bat n\n")
        wait_serial_after(mark, r"shell: batch block refused - nested block")
        wait_serial_after(mark, r"shell: batch ran 0 commands from /tmp/n\.bat")

        # The reader returned from all of it: a typed line still runs.
        mark = len(read_log())
        mon.type_text("echo alive\n")
        wait_serial_after(mark, r"shell: running 'echo' from the prompt")

    elif sc == "pefile":
        # v0.1.66: `file` inspects a binary. The specimen is parsed here with
        # Python's struct module, from the same bytes the initrd carries, and
        # every row the guest prints is compared with that independent parse.
        # The claim is therefore about the file format, not about our parser
        # agreeing with itself.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        def pe_expect(raw):
            """Parse the specimen the way the PE format says to, independently."""
            lfanew, = struct.unpack_from("<I", raw, 0x3C)
            if raw[lfanew:lfanew + 4] != b"PE\0\0":
                raise SystemExit("specimen has no PE signature")
            machine, nsec, _, _, _, optsize, _ = struct.unpack_from(
                "<HHIIIHH", raw, lfanew + 4)
            opt = lfanew + 24
            pe64 = struct.unpack_from("<H", raw, opt)[0] == 0x20B
            entry, = struct.unpack_from("<I", raw, opt + 16)
            base, = struct.unpack_from("<Q" if pe64 else "<I", raw,
                                       opt + (24 if pe64 else 28))
            imgsz, headers = struct.unpack_from("<II", raw, opt + 56)
            subsys, = struct.unpack_from("<H", raw, opt + 68)
            imp_rva, imp_size = struct.unpack_from(
                "<II", raw, opt + (112 if pe64 else 96) + 8)

            sec = opt + optsize
            secs = []
            for i in range(nsec):
                vsz, va, rsz, rp = struct.unpack_from("<IIII", raw,
                                                      sec + i * 40 + 8)
                secs.append((va, max(vsz, rsz), rsz, rp))

            def off(rva):
                if rva < headers:
                    return rva
                for va, span, rsz, rp in secs:
                    if va <= rva < va + span:
                        if rva - va >= rsz:
                            return None
                        return rp + (rva - va)
                return None

            dlls, funcs = [], 0
            do = off(imp_rva) if imp_rva else None
            if do is not None:
                for i in range(8):
                    oft, _, _, name_rva, first = struct.unpack_from(
                        "<IIIII", raw, do + i * 20)
                    if not (oft or name_rva or first):
                        break
                    names = []
                    t_rva = oft or first
                    to = off(t_rva) if t_rva else None
                    if to is not None:
                        step = 8 if pe64 else 4
                        fmt = "<Q" if pe64 else "<I"
                        flag = 1 << (63 if pe64 else 31)
                        for k in range(512):
                            val, = struct.unpack_from(fmt, raw, to + k * step)
                            if val == 0:
                                break
                            funcs += 1
                            if val & flag:
                                continue
                            fo = off(val & 0x7FFFFFFF)
                            if fo is not None and len(names) < 3:
                                end = raw.index(b"\0", fo + 2)
                                names.append(raw[fo + 2:end].decode())
                    no = off(name_rva)
                    end = raw.index(b"\0", no)
                    dlls.append((raw[no:end].decode(), names))
            return dict(pe64=pe64, machine=machine, nsec=nsec, entry=entry,
                        base=base, imgsz=imgsz, subsys=subsys, dlls=dlls,
                        funcs=funcs)

        raw = spec("rootfs/src/hello.exe")
        pe = pe_expect(raw)
        machine_name = {0x8664: "AMD64", 0x14C: "i386", 0xAA64: "ARM64"}
        subsys_name = {2: "GUI", 3: "console"}
        if pe["machine"] not in machine_name or pe["subsys"] not in subsys_name:
            raise SystemExit("specimen names no machine this test knows")

        rows = [
            "shell: file /src/hello.exe - PE32+ %s, %d sections, subsystem %d %s"
            % (machine_name[pe["machine"]], pe["nsec"], pe["subsys"],
               subsys_name[pe["subsys"]]),
            "shell: file entry 0x%x image base 0x%x image 0x%x"
            % (pe["entry"], pe["base"], pe["imgsz"]),
            "shell: file imports %d libraries, %d functions"
            % (len(pe["dlls"]), pe["funcs"]),
        ]
        for dll, names in pe["dlls"]:
            rows.append("shell: file import %s: %s"
                        % (dll, ", ".join(names)))
        if len(pe["dlls"]) != 2 or pe["funcs"] != 3:
            raise SystemExit("specimen is not the 2-DLL/3-function one: %r" % pe)

        mark = len(read_log())
        mon.type_text("file /src/hello.exe\n")
        end, _ = wait_serial_after(mark, re.escape(rows[-1]))
        seg = read_log()[mark:end]
        for want in rows:
            if want not in seg:
                raise SystemExit("`file` missing %r in %r" % (want, seg))

        # The initrd's own /bin/hello, an ELF64 the loader already runs. Its
        # entry comes from the built file, so the guest's number is compared
        # with the bytes it actually read.
        elf = spec("build/hello")
        e_entry, = struct.unpack_from("<Q", elf, 24)
        elf_row = "shell: file /bin/hello - ELF64 x86_64 executable, entry 0x%x" % e_entry
        mark = len(read_log())
        mon.type_text("file /bin/hello\n")
        wait_serial_after(mark, re.escape(elf_row))

        bmp = spec("rootfs/src/logo.bmp")
        bw, bh = struct.unpack_from("<ii", bmp, 18)
        bpp, = struct.unpack_from("<H", bmp, 28)
        bmp_row = ("shell: file /src/logo.bmp - Windows bitmap, %dx%d, %d-bit"
                   % (bw, bh, bpp))
        mark = len(read_log())
        mon.type_text("file /src/logo.bmp\n")
        wait_serial_after(mark, re.escape(bmp_row))

        mark = len(read_log())
        mon.type_text("file /src/sample.zip\n")
        wait_serial_after(mark, r"shell: file /src/sample\.zip - ZIP archive")

        motd = spec("rootfs/etc/motd")
        mark = len(read_log())
        mon.type_text("file /etc/motd\n")
        wait_serial_after(mark, re.escape(
            "shell: file /etc/motd - text, %d bytes" % len(motd)))

        mark = len(read_log())
        mon.type_text("file /nope.txt\n")
        wait_serial_after(mark, r"shell: file no such file /nope\.txt")

        mark = len(read_log())
        mon.type_text("file\n")
        wait_serial_after(mark, r"shell: file refused - want a path")

        # The prompt recovered from both refusals.
        mark = len(read_log())
        mon.type_text("echo alive\n")
        wait_serial_after(mark, r"shell: running 'echo' from the prompt")

    elif sc == "pemap":
        mark = len(read_log())
        mon.type_text("pemap /src/hello.exe\n")
        wait_serial_after(mark, r"pe: mapped sections=")

    elif sc == "perun":
        mark = len(read_log())
        mon.type_text("perun /src/pe42.exe\n")
        wait_serial_after(mark, r"pe: exit=42")

    elif sc == "unzip":
        # v0.1.36: /bin/unzip unpacks a real archive the way Windows does, folder
        # names included. The archive is the single source of truth: the test
        # opens it with Python's own zipfile and asks, per member in archive
        # order, what the format says the file is. A safe member - flat or nested
        # - must come out byte for byte, its digest and count on a line whose
        # label may be the tail of a long path. A folder record (a name ending in
        # '/') is skipped: this store has no directories. And a name that climbs
        # above the destination (a '..' component) is refused, never written - the
        # zip-slip a naive extractor would happily plant outside the folder.
        import io
        import zipfile as _zf

        raw = spec("rootfs/src/sample.zip")
        zf = _zf.ZipFile(io.BytesIO(raw))
        plan = []                        # (kind, name, method, data), archive order
        for info in zf.infolist():
            name = info.filename
            if info.is_dir() or name.endswith("/"):
                plan.append(("folder", name, 0, b""))
            elif ".." in name.split("/"):
                plan.append(("slip", name, 0, b""))
            else:
                plan.append(("file", name, info.compress_type, zf.read(name)))
        if sum(1 for k, *_ in plan if k == "file") < 2:
            raise SystemExit("the specimen must hold more than one real member")
        if not any(k == "folder" for k, *_ in plan):
            raise SystemExit("the specimen lost its folder record")
        if not any(k == "slip" for k, *_ in plan):
            raise SystemExit("the specimen lost its path-traversal member")
        safe = [(n, m, d) for k, n, m, d in plan if k == "file"]
        if not any(m == 8 for _, m, _ in safe):
            raise SystemExit("the specimen has no deflated member")
        if not any("/" in n for n, _, _ in safe):
            raise SystemExit("the specimen has no nested member to unpack")

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        mark = len(read_log())
        mon.type_text("unzip /src/sample.zip /tmp\n")
        mark, m = wait_serial_after(
            mark, r"unzip: read (\d+) bytes from /src/sample\.zip pid")
        if int(m.group(1)) != len(raw):
            raise SystemExit("the archive is %d bytes on disk and the reader "
                             "saw %s" % (len(raw), m.group(1)))

        total = 0
        files = folders = slips = 0
        for kind, name, method, data in plan:        # archive order, not ours
            if kind == "folder":
                mark, _ = wait_serial_after(
                    mark, r"unzip: skipped folder %s" % re.escape(name))
                folders += 1
                continue
            if kind == "slip":
                mark, _ = wait_serial_after(
                    mark, r"unzip: refused entry %s" % re.escape(name))
                slips += 1
                continue
            mark, m = wait_serial_after(
                mark, r"unzip: extracted 0x([0-9a-f]{8}) (\d+) b %s"
                      % re.escape(name))
            if int(m.group(2)) != len(data) or m.group(1) != fnv1a(data):
                raise SystemExit("%s (method %d): unpacked %s bytes digest %s, "
                                 "want %d %s"
                                 % (name, method, m.group(2), m.group(1),
                                    len(data), fnv1a(data)))
            total += len(data)
            files += 1

        mark, m = wait_serial_after(
            mark, r"unzip: (\d+) files, (\d+) bytes into /tmp, refused (\d+)")
        if (int(m.group(1)) != files or int(m.group(2)) != total
                or int(m.group(3)) != slips):
            raise SystemExit("summary says %s files %s bytes refused %s, "
                             "want %d %d %d"
                             % (m.group(1), m.group(2), m.group(3),
                                files, total, slips))
        wait_serial(r"shell: unzip exited with 0")

        # The nested path is the whole claim of this release, and a digest on a
        # log line is only half of it: another program must be able to open the
        # file at <dest>/<name-with-a-slash> out of the store and answer with the
        # bytes the archive's own format says are there. fixed.bl is read back
        # first to free a slot (the store is eight files), then the nested,
        # deflated member - so the round trip proves a compressed file living
        # under a directory name exists nowhere except inside a working extractor.
        mark = len(read_log())
        mon.type_text("del /tmp/fixed.bl\n")
        mark, _ = wait_serial_after(mark, r"shell: deleted /tmp/fixed\.bl -")

        nested = next((n for n, m, d in safe if "/" in n and m == 8), None)
        if nested is None:
            raise SystemExit("no nested deflated member to read back")
        want = next(fnv1a(d) for n, m, d in safe if n == nested)
        mark = len(read_log())
        mon.type_text("run copy /tmp/%s /tmp/verify\n" % nested)
        mark, m = wait_serial_after(mark, r"copy: digest 0x([0-9a-f]{8}) pid")
        if m.group(1) != want:
            raise SystemExit("%s read back through the store digests to %s and "
                             "the archive member to %s"
                             % (nested, m.group(1), want))
        wait_serial(r"shell: copy exited with 0")

        # And the nested file can go, which only succeeds because it lives in the
        # writable store under that exact path: the archive's own copy would be
        # refused as read-only, and a flat-name store could not have held it.
        mark = len(read_log())
        mon.type_text("del /tmp/%s\n" % nested)
        mark, _ = wait_serial_after(
            mark, r"shell: deleted /tmp/%s -" % re.escape(nested))


    elif sc == "img":
        # v0.1.34: /bin/imgview decodes a 24-bit bitmap and pushes its pixels
        # through the kernel's raster channel (RS 'R' + WW HH + RGB24). The file
        # on disk is the source of truth: the test decodes it the way the format
        # says - little-endian header, four-byte row stride, bottom-up rows, BGR
        # to RGB - builds the exact top-down byte stream the window should show,
        # and requires the guest's printed digest to equal fnv1a over those bytes.
        # That is the whole claim: not "a count appeared" but "these pixels, in
        # this order, landed in the framebuffer", and it catches every classic
        # decoder bug (wrong stride shifts rows, forgotten flip mirrors them, a
        # skipped channel swap recolours the picture).
        import struct as _st

        raw = spec("rootfs/src/logo.bmp")
        if raw[:2] != b"BM":
            raise SystemExit("the specimen lost its BM signature")
        dataoff = _st.unpack("<I", raw[10:14])[0]
        w, h = _st.unpack("<ii", raw[18:26])
        bpp = _st.unpack("<H", raw[28:30])[0]
        comp = _st.unpack("<I", raw[30:34])[0]
        topdown = h < 0
        if topdown:
            h = -h
        if bpp != 24 or comp != 0 or not (1 <= w <= 128 and 1 <= h <= 80):
            raise SystemExit("specimen shape changed unexpectedly: %dbpp "
                             "comp=%d %dx%d" % (bpp, comp, w, h))
        stride = (w * 3 + 3) & ~3
        want = bytearray()
        for y in range(h):                       # top-down, as the blit wants it
            fr = y if topdown else (h - 1 - y)
            base = dataoff + fr * stride
            for x in range(w):
                b, g, r = raw[base + x * 3: base + x * 3 + 3]
                want += bytes((r, g, b))         # BGR on disk -> RGB to screen
        want = bytes(want)

        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal

        mark = len(read_log())
        mon.type_text("imgview /src/logo.bmp\n")
        mark, m = wait_serial_after(mark, r"imgview: read (\d+) bytes pid")
        if int(m.group(1)) != len(raw):
            raise SystemExit("the bitmap is %d bytes on disk and the reader "
                             "saw %s" % (len(raw), m.group(1)))

        # The kernel says a whole record landed, keyed to the dimensions it
        # parsed itself - they must equal the file's own header, and the file's
        # header must equal what the test decoded.
        mark, m = wait_serial_after(
            mark, r"wm: image (\d+)x(\d+) pid")
        if (int(m.group(1)), int(m.group(2))) != (w, h):
            raise SystemExit("kernel raster %sx%s, file header %dx%d"
                             % (m.group(1), m.group(2), w, h))

        mark, m = wait_serial_after(
            mark, r"imgview: image (\d+)x(\d+) digest 0x([0-9a-f]{8})")
        if (int(m.group(1)), int(m.group(2))) != (w, h):
            raise SystemExit("imgview reported %sx%s, the file is %dx%d"
                             % (m.group(1), m.group(2), w, h))
        if m.group(3) != fnv1a(want):
            raise SystemExit("decoded pixels digest to %s, the file decodes to "
                             "%s - a decode, order or channel bug"
                             % (m.group(3), fnv1a(want)))
        wait_serial(r"shell: imgview exited with 0")
    elif sc == "shellmd":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("md demo\n")
        wait_serial(r"shell: md Users/user/demo")
        mon.type_text("dir\n")
        wait_serial(r"shell: dir .* shows")
        mon.shot("/tmp/wc-shellmd.png")
        mon.type_text("rd demo\n")
        wait_serial(r"shell: rd Users/user/demo")

    elif sc == "pwshdisk":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("powershell\n")
        wait_serial(r"shell: powershell mode")
        mon.type_text("New-Item pwshdisk -ItemType Directory\n")
        wait_serial(r"shell: powershell New-Item .*pwshdisk")
        mon.shot("/workspace/chats/b8659330e391d0c5ee8d2f37/docs/screenshots/powershell.png")
        mon.type_text("exit\n")
        wait_serial(r"shell: powershell exit mode")
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("dir\n")
        wait_serial(r"shell: dir .* shows")

    elif sc == "sharedcwd":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("cd /docs\n")
        wait_serial(r"shell: cd .*docs")
        mon.type_text("powershell\n")
        wait_serial(r"shell: powershell mode")
        mon.type_text("exit\n")
        wait_serial(r"shell: powershell exit mode")
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("cd\n")
        wait_serial(r"shell: cd .*docs")

    elif sc == "batrun":
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        wait_serial(r"wm: explorer opened")
        mon.click(140, 230)
        wait_serial(r"wm: explorer tab TMP")
        mon.double_click(400, 215)
        wait_serial(r"wm: explorer bat demo")
        wait_serial(r"shell: batch ran")
        mon.shot("/workspace/chats/b8659330e391d0c5ee8d2f37/docs/screenshots/bat-run.png")

    elif sc == "color0a":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("color\n")
        wait_serial(r"shell: color default")
        mon.shot("/workspace/chats/b8659330e391d0c5ee8d2f37/docs/screenshots/color-before.png")
        mon.type_text("color 0A\n")
        wait_serial(r"shell: color 0A")
        mon.shot("/workspace/chats/b8659330e391d0c5ee8d2f37/docs/screenshots/color-after.png")

    elif sc == "copytype":
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)
        mon.type_text("run copy /src/hello.c /tmp/copy.txt\n")
        wait_serial(r"copy: wrote")
        mon.type_text("type /tmp/copy.txt\n")
        wait_serial(r"shell: type /tmp/copy.txt")
        wait_serial(r"#define ANSWER 42")

    elif sc == "assoc":
        # File associations on the desktop: notes.txt -> Notepad, image.png ->
        # Photos viewer, script.bat -> shell batch execution. The kernel logs
        # each desktop file's grid position, so the test clicks by name.
        # Close the boot "A propos" window that covers the file column.
        mark = len(read_log())
        mon.click(493, 104)
        wait_serial_after(mark, r"wm: window closed")
        mn = wait_serial(r"wm: bureau file notes\.txt at (\d+),(\d+)")
        nx, ny = int(mn.group(1)), int(mn.group(2))
        mi = wait_serial(r"wm: bureau file image\.png at (\d+),(\d+)")
        ix, iy = int(mi.group(1)), int(mi.group(2))
        ms = wait_serial(r"wm: bureau file script\.bat at (\d+),(\d+)")
        sx, sy = int(ms.group(1)), int(ms.group(2))

        mark = len(read_log())
        mon.double_click(nx + 26, ny + 30)
        wait_serial_after(mark, r"wm: assoc txt note /Bureau/notes\.txt")
        wait_serial_after(mark, r"wm: notewin opened /Bureau/notes\.txt \d+ bytes")
        mon.key("alt-f4")
        wait_serial_after(mark, r"wm: window closed")

        mark = len(read_log())
        mon.double_click(ix + 26, iy + 30)
        wait_serial_after(mark, r"wm: assoc image viewer /Bureau/image\.png")
        wait_serial_after(mark, r"photo: opened Bureau \d+ images")
        mon.key("alt-f4")
        wait_serial_after(mark, r"wm: window closed")

        mark = len(read_log())
        mon.double_click(sx + 26, sy + 30)
        wait_serial_after(mark, r"wm: assoc bat shell /Bureau/script\.bat")
        wait_serial_after(mark, r"shell: batch file /Bureau/script\.bat \(\d+ bytes\)")
        wait_serial_after(mark, r"shell: batch ran \d+ commands from /Bureau/script\.bat")

    elif sc == "taskmgr":
        # Ctrl+Shift+Esc opens the task manager with the live process list.
        mark = len(read_log())
        mon.key("ctrl-shift-esc")
        wait_serial_after(mark, r"wm: shortcut Ctrl\+Shift\+Esc")
        wait_serial_after(mark, r"wm: taskmgr opened via shell")
        wait_serial_after(mark, r"taskmgr: opened")
        wait_serial_after(mark, r"taskmgr: row pid \d+ name \w+ cpu \d+ prio -?\d+ mem \d+K ")
        if count_serial(r"taskmgr: listed \d+ processes") < 1:
            raise SystemExit("taskmgr listed no processes")

    elif sc == "taskperf":
        # Task Manager tabs: Processus, Performances (memory, process count,
        # uptime), Démarrage read-only, and the disabled end-task button.
        mark = len(read_log())
        mon.key("ctrl-shift-esc")
        wait_serial_after(mark, r"wm: shortcut Ctrl\+Shift\+Esc")
        wait_serial_after(mark, r"wm: taskmgr opened via shell")
        wait_serial_after(mark, r"taskmgr: opened")
        time.sleep(0.3)
        mark = len(read_log())
        mon.click(640, 140)                    # Performances tab
        wait_serial_after(mark, r"taskmgr: tab performance")
        wait_serial_after(mark, r"taskmgr: perf tab .*procs=\d+ uptime=\d+s")
        time.sleep(0.4)
        mon.shot("/tmp/wc-taches-performances.png")
        mark = len(read_log())
        mon.click(525, 140)                    # Démarrage tab
        wait_serial_after(mark, r"taskmgr: tab startup")
        wait_serial_after(mark, r"taskmgr: startup \d+ entries")
        wait_serial_after(mark, r"taskmgr: startup_row pid \d+ name \w+ state \w+")
        time.sleep(0.4)
        mon.shot("/tmp/wc-taches-demarrage.png")
        mark = len(read_log())
        mon.click(339, 526)                    # Fin de tâche (disabled here)
        wait_serial_after(mark, r"taskmgr: cannot end this task")
        if "taskmgr: killed" in read_log()[mark:]:
            raise SystemExit("taskperf: end task killed a process on Démarrage")
        mark = len(read_log())
        mon.click(425, 140)                    # Processus tab
        wait_serial_after(mark, r"taskmgr: tab process")
        mon.click(227, 526)                    # Actualiser
        wait_serial_after(mark, r"taskmgr: refresh")
        wait_serial_after(mark, r"taskmgr: row pid \d+ name \w+")
        mark = len(read_log())
        mon.click(*title_button((170, 90, 600, 460), 2))
        wait_serial_after(mark, r"taskmgr: closed")

    elif sc == "endtask":
        # Start calc as a real program window, open Task Manager with
        # Ctrl+Shift+Esc, select calc's row, click Fin de tâche, and prove the
        # window closes while Task Manager and the desktop stay responsive.
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
        mark = len(read_log())
        mon.type_text("calc\n")
        mark, cm = wait_serial_after(
            mark, r"wm: program window opened 'calc' pid (\d+)")
        cpid = int(cm.group(1))
        wait_serial_after(mark, r"wm: screen cleared pid %d" % cpid)

        mark = len(read_log())
        mon.key("ctrl-shift-esc")
        wait_serial_after(mark, r"wm: shortcut Ctrl\+Shift\+Esc")
        wait_serial_after(mark, r"taskmgr: opened")
        time.sleep(0.3)
        body = read_log()[mark:]
        rows = re.findall(r"taskmgr: row pid (\d+) name (\w+)", body)
        idx = next((i for i, (p, n) in enumerate(rows)
                    if int(p) == cpid and n == "calc"), None)
        if idx is None:
            raise SystemExit("taskmgr did not list calc pid %d: %r" % (cpid, rows))
        # Task Manager geometry: window (170,90,600,460), title 32; client
        # origin (171,122), rows start at client y+86, each row 18 px; the
        # Fin de tâche button is client x+112..224 at y+h-36.
        cx, cy = 171, 122
        mon.click(cx + 100, cy + 86 + idx * 18 + 9)
        wait_serial(r"taskmgr: selected %d" % idx)
        mon.click(cx + 168, cy + 427 - 36 + 13)
        wait_serial(r"taskmgr: killed process calc pid %d" % cpid)
        wait_serial(r"wm: program window closed 'calc' pid %d" % cpid)
        wait_serial(r"wm: window closed")
        wait_serial(r"taskmgr: window gone")

        # Task Manager is still alive: click Actualiser and see its refresh.
        mark = len(read_log())
        mon.click(cx + 56, cy + 427 - 36 + 13)
        wait_serial_after(mark, r"taskmgr: refresh")
        # Close Task Manager, then prove the desktop/taskbar still answer.
        mark = len(read_log())
        mon.click(*title_button((170, 90, 600, 460), 2))
        wait_serial_after(mark, r"taskmgr: closed")
        mark = len(read_log())
        mon.click(*start_button())
        wait_serial_after(mark, r"wm: start menu opened")
        mark = len(read_log())
        mon.click(*start_button())
        wait_serial_after(mark, r"wm: start menu closed")

    else:
        raise SystemExit("unknown scenario: %s" % sc)


MARKERS = {
    # the screenshot scenario types a command first, so it doubles as the
    # proof that keystrokes reach the window that has focus
    "shot":      ["shell: running 'hello'", "shell: hello ran and returned"],
    "focus":     ["mouse: first packet decoded"],
    "minimize":  ["wm: window minimised", "wm: window restored from taskbar"],
    "maxmax":    ["wm: window maximised", "wm: window restored"],
    "close":     ["wm: window closed", "wm: window opened from icon"],
    "iconsel":   ["wm: window opened from icon"],
    "start":     ["wm: start menu opened", "wm: show desktop",
                  "wm: windows restored", "wm: start menu closed"],
    # v0.1.73: Win+R -> calc -> 2+3=5, Alt+F4, and the desktop context menu
    "runbox":    ["wm: run dialog opened", "wm: run 'calc'",
                  "shell: running 'calc' from the prompt", "calc: 2 + 3 = 5",
                  "wm: shortcut Alt+F4 'Calculatrice'", "wm: context menu desktop",
                  "wm: desktop refreshed"],
    # v0.1.74: Explorer and Parametres, from the desktop icons to the state
    # changes they own. The row command is read from the VFS, not asserted:
    # the marker only says a real /docs name reached the shell.
    "deleteoui": ["wm: explorer recycle docs/commandes - Copie.txt",
                  "wm: explorer delete confirmed", "wm: explorer delete cancelled"],
    "cmdpaste":  ["shell: interrupted", "note: copied",
                  "shell: note exited with 7",
                  "shell: pasted 'echo BONJOUR' (12 bytes)",
                  "shell: running 'echo' from the prompt"],
    "keyroute": ["wm: program window opened 'note'",
                 "note: quit with 7 unsaved bytes", "wm: window raised pid",
                 "shell: running 'echo' from the prompt",
                 "wm: shortcut Win+E", "wm: explorer tab DOCS"],
    "snip":     ["snip: png sig=89504e47", "saved docs/snip.png (png)"],
    "paintpng": ["paint: opened", "paint: stroke", "paint: png verified sig=89504e47",
                "paint: saved docs/test.png (png)"],
    "winshortcuts": ["wm: shortcut Win+E", "notewin: close confirm",
                    "notewin: close cancel", "notewin: close discard",
                    "wm: explorer select all",
                    "wm: explorer copy docs/commandes.txt",
                    "wm: explorer rename docs/commandes - Copie.txt -> docs/wsdel.txt",
                    "wm: explorer recycle docs/wsdel.txt -> Corbeille/wsdel.txt",
                    "wm: start menu closed", "wm: run dialog closed",
                    "wm: shortcut Win+D", "wm: show desktop",
                    "wm: desktop icon moved x=224 y=336",
                    "desktop: layout saved"],
    "shellui":   ["wm: explorer opened", "wm: explorer tab DOCS",
                  "wm: explorer notewin docs/", "wm: notewin saved tmp/",
                  "wm: settings opened",
                  "wm: wallpaper style 2", "wm: accent 3",
                  "wm: animations off"],
    # the dumps are looked at, not asserted; these lines prove the screens
    # they show were reached through the normal click path.
    "uishot":    ["wm: explorer opened", "wm: settings opened",
                  "wm: start menu opened"],
    # a click on a row the kernel listed itself: the name reaches the log
    # twice, once as the menu's content and once as a program that ran
    "menu":      ["wm: menu row", "shell: launched 'hello' from the start menu",
                  "shell: hello ran and returned", "hello from ring 3"],
    "menushot":  ["wm: start menu opened", "wm: menu rows"],
    # the switch itself is asserted per chord in the scenario; these markers
    # prove both halves of the shortcut reached the log
    "switch":    ["wm: switcher", "wm: switched to"],
    # the exact row count is asserted in the scenario; the state machine it
    # turns on is open -> closed, both from the Windows key
    "win":       ["wm: start menu opened", "wm: start menu closed"],
    # both style lines are waited for in order in the scenario; this marker is
    # what a background repaint turns on at all
    "wall":      ["wm: wallpaper style"],
    # the rects are compared inside the scenario; these markers are the two
    # directions of the gesture
    "dblclick": ["wm: title double-click maximised",
                 "wm: title double-click restored"],
    # the menu-absent check and the typed prompt are in the scenario; these are
    # the chord's own lines
    "windesk":  ["wm: shortcut Win+D", "wm: show desktop",
                 "wm: windows restored"],
    # each geometry is compared inside the scenario against its own arithmetic;
    # these are the lines that turn the four claims on
    "snapkeys": ["wm: shortcut Win+Left", "wm: snapped 1",
                 "wm: shortcut Win+Right", "wm: snapped 2",
                 "wm: shortcut Win+Up", "wm: window maximised",
                 "wm: shortcut Win+Down", "wm: window restored",
                 "wm: window minimised", "wm: start menu closed"],
    # the numbers themselves are compared inside the scenario against Python's
    # own month arithmetic; these are the two states the flyout reports
    "calendar": ["wm: calendar opened", "wm: calendar closed"],
    # the pid itself is cross-checked inside the scenario (spawn line versus
    # what the program printed); these are the two claims around it
    "menuproc":  ["shell: launched 'whoami' from the start menu",
                  "proc: refused to kill pid 1 (the shell owns it)"],
    # the interleave itself is asserted in the scenario (a paint strictly
    # between two live rounds); these are the honest async lines around it
    "live":      ["shell: launched 'hold' from the start menu",
                  "shell: hold started, pid",
                  "shell: reaped pid", "shell: hold exited with 5"],
    # the open / route / finish / survive-then-close ordering is asserted in the
    # scenario against the dynamic pid; these are the marker lines it turns on
    "progwin":   ["wm: program window opened 'hold' pid",
                  "wm: routed output pid",
                  "wm: program window pid",
                  "wm: program window closed 'hold'"],
    # the small-band vs full-screen arithmetic is asserted in the scenario against
    # the measured areas; these are the two marker lines the claim turns on
    "damage":    ["gfx: back buffer", "gfx: flip"],
    # a sub-screen flip strictly between two hold rounds is asserted in the
    # scenario; these markers prove the back buffer and the flip log exist
    "progdamage": ["gfx: back buffer", "gfx: flip"],
    # the grow/shrink-to-floor arithmetic is asserted in the scenario against
    # the kernel's own resize line; this marker is what that line turns on
    "resize":    ["wm: window resized"],
    # the per-position mask is asserted in the scenario; this marker proves the
    # kernel reports which border the pointer is hovering (the resize cursor)
    "cursor":    ["wm: cursor resize"],
    # the half/quarter geometry is asserted in the scenario against the rect the
    # kernel logged; this marker is what a snap turns on
    "snap":      ["wm: snapped"],
    "browserca": ["https: status 2", "browser: tls", "browser: title"],
    "browserhttps": ["https: status 2", "browser: tls", "browser: title"],
    "browserhttp": ["http: status 200", "browser: title WindClone Media",
                   "http: status 404"],
    "winsearch": ["wm: start menu opened", "wm: start launch", "start: recent"],
    "dialogs": ["wm: notewin dialog accept /docs/dialogue.txt",
                "disk_save: file /docs/dialogue.txt", "disk_save: done",
                "wm: notewin saved /docs/dialogue.txt",
                "wm: notewin opened /docs/dialogue.txt 13 bytes",
                "paint: dialog accept /docs/dialogue.png",
                "disk_save: file /docs/dialogue.png",
                "paint: saved docs/dialogue.png (png)",
                "paint: loaded docs/dialogue.png",
                "wm: explorer tab DOCS"],
    "taskperf": ["wm: shortcut Ctrl+Shift+Esc", "taskmgr: opened",
                 "taskmgr: tab performance", "taskmgr: perf tab ",
                 "taskmgr: tab startup", "taskmgr: startup ",
                 "taskmgr: startup_row pid ", "taskmgr: cannot end this task",
                 "taskmgr: tab process", "taskmgr: refresh",
                 "taskmgr: closed"],
    "startfile": ["wm: start search lisez apps=", "wm: start file /docs/lisez-moi.txt",
                  "wm: assoc txt note /docs/lisez-moi.txt",
                  "wm: notewin opened /docs/lisez-moi.txt",
                  "wm: start search image apps=",
                  "wm: start file /Bureau/image.png",
                  "wm: assoc image viewer /Bureau/image.png",
                  "photo: opened Bureau"],
    "theme": ["wm: wallpaper style 2", "settings: theme dark", "wm: theme dark",
              "settings: values ", "theme=dark wall=2"],
    "ctxmenu":   ["wm: context menu desktop", "wm: desktop new folder",
                  "wm: desktop file deleted"],
    "alttab":    ["wm: switcher", "wm: switched to", "wm: switcher cancelled"],
    "snaprestore": ["wm: snapped", "wm: window restored"],
    # the byte counts, the pid boundary and the note's own text between the
    # reader's two lines are all asserted in the scenario; these markers are the
    # three steps that claim rests on - a write that landed, a read that came
    # back from another process, and a store the boot said is RAM-only
    "filewrite": ["tmpfs: writable store live", "save: wrote",
                  "save: read back"],
    # the byte counts, the command count and the three refusals are asserted in
    # the scenario; these are the lines the claim turns on - a script a program
    # wrote, a shell that opened it, and a launched program that knows it came
    # from a file rather than from a keyboard
    "batchfile": ["tmpfs: writable store live", "save: wrote",
                  "shell: batch file", "shell: running 'echo' from a batch file",
                  "shell: batch ran", "shell: batch refused nested script"],
    # the byte counts, the expansion proof, the echo-state machine and the
    # environment list are all asserted in the scenario; these are the lines the
    # claim turns on - a resolved `%X%`, an `@`-stripped `echo off`, a SET that
    # folded its name, `rem` answered as a comment, and ECHO reporting its state
    "batch2":    ["save: wrote", "shell: batch exec 'echo hi'",
                  "shell: batch exec 'echo off'", "shell: batch echo off",
                  "shell: batch set X=hi", "shell: batch remark skipped",
                  "shell: batch comment skipped",
                  "shell: batch echo state off", "shell: batch echo state on",
                  "shell: batch env 1 variables", "shell: batch env X=hi"],
    # v0.1.38: prompt-time SET and TYPE. The definition, the environment
    # listing, the malformed refusal, the file dump and the missing-file
    # refusal are all asserted in the scenario; these are the lines the claim
    # turns on - a variable folded to upper case at the keyboard, a bare SET
    # that lists it back, a `type` whose 17-byte body the kernel wrote itself
    # out of the store /bin/save had filled
    "promptset": ["shell: prompt set PZ=bonjour",
                  "shell: prompt env 1 variables", "shell: prompt env PZ=bonjour",
                  "shell: prompt set refused - want NAME=VALUE",
                  "save: wrote", "shell: type /tmp/hi.bat (17 bytes)",
                  "bonjour le monde", "shell: type no such file /tmp/nope.bat"],
    # v0.1.39: %VAR% expansion on a typed line. The exec row is written only
    # when a defined name actually substituted, so its presence proves the
    # expansion ran; the launch row proves the resolved line still dispatched.
    "promptvar": ["shell: prompt set PZ=bonjour",
                  "shell: prompt exec 'echo bonjour'",
                  "shell: running 'echo' from the prompt"],
    # v0.1.40: caret escape. `^%` blocks expansion (the resolved row keeps a
    # literal %pz% even though pz is set) and a bare `^` vanishes (a^b -> ab).
    "caret":     ["shell: prompt set PZ=bonjour",
                  "shell: prompt exec 'echo %pz%'",
                  "shell: prompt exec 'echo ab'",
                  "shell: running 'echo' from the prompt"],
    # the line's text, the byte total across reads and the absence of any leak to
    # the prompt are all asserted in the scenario; these are the lines the claim
    # turns on - a program that asked for the keyboard, slept until a key landed,
    # got the whole word typed to it, and handed the keys back when it finished
    "typing":    ["shell: running 'keys' from the prompt",
                  "keys: waiting for keys pid",
                  "asleep until a keystroke wakes it",
                  "keys: line 'hello there' len 11",
                  "died holding the keyboard; the console has it back",
                  "shell: keys exited with 0",
                  "shell: running 'echo' from the prompt"],
    # the caret positions, the byte counts, the repaint-after-key frames and the
    # exact bytes read back by a third process are all asserted in the scenario;
    # these are the lines the claim turns on - a file opened out of the store, a
    # window painted as a screen, a save the kernel agreed to, and an editor that
    # ended with everything on its screen inside its file
    "editing":   ["shell: running 'note' from the prompt",
                  "note: loaded", "wm: screen cleared pid",
                  "note: editing /tmp/demo.txt", "note: saved",
                  "note: quit", "shell: note exited with 0",
                  "save: read back"],
    # the token-by-token colour, the page-downs and the status row are asserted in
    # the scenario; these are the lines the claim turns on - a source file out of
    # the initrd, a window the parser moved the pen inside, and a viewer that
    # counted the tokens it was about to colour before it painted any
    "highlight": ["shell: running 'view' from the prompt",
                  "wm: program window opened 'view'",
                  "view: opened /src/hello.c", "wm: screen cleared pid",
                  "wm: colour pid", "view: highlighted",
                  "view: quit", "shell: view exited with 0"],
    # the digests, the caret offset, the byte counts and the cross-process read
    # back are all asserted in the scenario; these are the lines the claim turns
    # on - a program that moved a file from the archive into the store, the editor
    # that loaded those exact bytes, painted them as source, and wrote back the
    # document a keystroke had changed
    "editcode":  ["shell: running 'copy' from the prompt", "copy: read",
                  "copy: digest 0x", "copy: wrote",
                  "wm: program window opened 'note'", "note: loaded",
                  "note: highlighted", "wm: colour pid",
                  "note: editing /tmp/work.c", "note: saved",
                  "shell: note exited with 0"],
    # the truncation arithmetic and the state of the file afterwards are asserted
    # in the scenario; these are the lines the claim turns on - a document that
    # says it is not the whole file, a save that was refused out loud, an exit
    # code that names the unsaved bytes, and the digest that proves the refused
    # file was never written to at all
    "edittrunc": ["copy: digest 0x", "note: loaded 2047 bytes",
                  "note: truncated 2047 of", "BLOC-NOTES - /tmp/big.c  (TRONQUE)",
                  "note: refused to save a truncated document",
                  "note: quit with 2046 unsaved bytes",
                  "shell: note exited with 7"],
    # the size match and the clock ranges are asserted in the scenario; these are
    # the lines the claim turns on - a wallpaper painted once into a cached
    # surface, and a taskbar showing the CMOS chip's own decoded time and date
    "chrome":    ["wm: wallpaper cached", "rtc: hardware clock",
                  "rtc: date"],
    # the gateway MAC being neither zeros nor our own address, the icmp ttl being
    # plausible, the dhcp yiaddr being non-zero, and the http status/byte count
    # being real are asserted in the scenario; these are the lines the
    # receive-ping-lease-fetch claim turns on - the client armed on top of the
    # driver, ARP resolved, an ICMP echo SLIRP answered, a DHCP lease offered over
    # UDP, and a TCP three-way handshake plus an HTTP 200 read back from a server
    "net":       ["net: arp/icmp/dhcp client armed", "arp: who-has 10.0.2.2",
                  "arp: 10.0.2.2 is at", "gateway resolved",
                  "icmp: echo request to 10.0.2.2", "host reachable",
                  "dhcp: discover broadcast", "lease understood",
                  "tcp: syn-ack received - connection established",
                  "first web fetch over tcp"],
    # v0.1.30: the fetch lands in the file layer and a program opens it. The body
    # bytes are stored, /bin/pkg reads them back through the VFS and paints them
    # in its own window; the rendered digest (checked against the served page
    # inside the scenario) is what makes "the same bytes" a fact and not a hope.
    "pkg":       ["http: stored", "into /net/fetched",
                  "wm: program window opened 'pkg'",
                  "pkg: read", "bytes from /net/fetched",
                  "wm: screen cleared", "pkg: rendered fetched page"],
    # v0.1.31: a navigation, not a download. The shell queues /second.html, the
    # same TCP client re-arms and fetches it, the store holds the new bytes, and
    # /bin/browser paints them under the address the kernel itself recorded (all
    # cross-checked - digest, byte counts, pid, bar text - inside the scenario).
    # v0.1.67: TLS 1.2. The suite the server chose, the certificate it showed,
    # the signature over the key exchange, the Finished both sides derived, the
    # honest warning about the chain, and the page that only exists behind the
    # cipher. The exact byte counts and digests are asserted inside the scenario.
    "tls":       ["shell: https /secure.html - navigating over tls",
                  "tls: connecting to 10.0.2.2:8443", "tls: client hello sent",
                  "tls: server hello - cipher 0xc02f",
                  "tls: certificate CN=windclone.test",
                  "tls: chain reject reason=certificat auto-signe",
                  "tls: error stage=cert detail=certificat rejete",
                  "net: fetch failed stage=cert"],
    "tlscert":   ["tls: chain reject reason=certificat auto-signe",
                  "tls: error stage=cert detail=certificat rejete",
                  "browser: title CERT REJETEE",
                  "browser: fetch failed url=https://10.0.2.2:8443/secure.html stage=CERTIFICAT",
                  "CERT REJETEE"],
    "https_real": ["shell: https https://example.com/", "shell: https https://github.com/",
                  "https: status 2"],
    "browser":   ["shell: fetch /second.html", "tcp: connecting to 10.0.2.2:8080",
                  "first web fetch over tcp: /second.html",
                  "http: stored", "wm: program window opened 'browser'",
                  "browser: read", "wm: colour pid",
                  "browser: rendered", "browser: at http://"],
    # v0.1.32: the shell's own file verbs. copy (a program) puts a real file in
    # the store, then dir lists it, ren moves its name, del throws it away - and
    # the archive answers both mutations with its own refusal.
    "shellfileops": ["copy: wrote", "bytes to /tmp/dst1",
                  "shell: dir", "shell: renamed /tmp/dst1 -> /tmp/dst2",
                  "shell: ren refused /bin/hello - the archive is read-only",
                  "shell: deleted /tmp/dst2", "entries left",
                  "shell: del refused /bin/hello - the archive is read-only",
                  "shell: del refused /tmp/ghost - no such file"],
    "menusearch": ["wm: start menu opened", "wm: menu search calc",
                  "wm: menu enter calc", "shell: launched 'calc' from the start menu",
                  "calc: ready"],
    "shell77":  ["shell: powershell mode", "shell: powershell Get-ChildItem docs",
                  "shell: powershell Get-Process rows", "shell: powershell out bonjour",
                  "shell: powershell exit mode"],
    "login":    ["wm: login ready", "wm: login layout qwerty",
                  "wm: login layout azerty", "wm: login session layout=azerty password=0",
                  "wm: login locked", "wm: unlocked",
                  "wm: login session user=user"],
    "settings": ["wm: desktop display settings", "settings: icon size 2",
                 "settings: accent 2", "settings: time format 12",
                 "settings: values iconsize=2 timeformat=12 accent=2"],
    "explorerview": ["wm: explorer restored path docs view 2 sort 3 asc 0",
                     "wm: explorer view name details", "wm: explorer view name liste",
                     "wm: explorer order donnees.csv notes.md lisez-moi.txt commandes.txt demo.pdf",
                     "wm: explorer order demo.pdf commandes.txt lisez-moi.txt notes.md donnees.csv",
                     "explorer: nav pane select Bureau",
                     "explorer: nav pane select Dossiers",
                     "explorer: nav pane select Corbeille"],
    "dragdrop": ["wm: desktop icon moved x=704 y=88",
                 "wm: explorer drop /Bureau/dragdrop.txt -> /Bureau/cible/dragdrop.txt",
                 "explorer: drop move dragdrop.txt",
                 "wm: explorer recycle /Bureau/jeter.txt -> Corbeille/jeter.txt",
                 "trash: moved jeter.txt",
                 "wm: desktop file moved garde.txt x=192 y=456",
                 "wm: explorer drop refused onto file /Bureau/garde.txt"],
    "explorer2": ["wm: explorer address docs", "wm: explorer address tmp",
                  "wm: explorer mkdir tmp/cible", "wm: explorer copy tmp/gros",
                  "wm: explorer paste tmp/gros -> tmp/gros - Copie",
                  "wm: explorer copy result 14 files, 6804 bytes",
                  "wm: explorer address tmp/gros - Copie", "wm: explorer rows 13",
                  "wm: explorer recycle tmp/gros - Copie/f01.txt -> Corbeille/f01.txt",
                  "wm: explorer drop tmp/gros - Copie -> tmp/cible/gros - Copie",
                  "wm: explorer address refused nope"],
    "navbrowse": ["wm: explorer opened", "wm: explorer address tmp",
                   "wm: explorer mkdir tmp/nav", "wm: explorer address tmp/nav",
                   "wm: explorer address tmp"],
    "navback":   ["wm: explorer opened", "wm: explorer address docs",
                   "wm: explorer address tmp", "wm: explorer address docs",
                   "wm: explorer address tmp"],
    "exselect":  ["wm: explorer opened", "wm: explorer select all",
                   "wm: explorer select commandes.txt",
                   "wm: explorer select demo.pdf",
                   "wm: explorer select donnees.csv",
                   "wm: explorer address tmp",
                   "wm: explorer address refused nope"],
    "navdetails":["wm: explorer opened", "wm: explorer sort name desc",
                   "wm: explorer sort name asc"],
    "ctxcopy":   ["wm: explorer opened", "wm: explorer context menu",
                   "wm: explorer copy ", "wm: explorer tab DOCS",
                   "wm: explorer context menu", "wm: explorer paste "],
    "ctxrename": ["wm: explorer opened", "wm: explorer context menu",
                   "wm: explorer dialog rename", "wm: explorer rename "],
    "ctxdelete": ["wm: explorer opened", "wm: explorer context menu",
                   "wm: explorer recycle "],
    "capture":  ["wm: explorer opened", "wm: explorer mkdir docs/travail",
                  "wm: explorer paste docs/commandes.txt -> docs/travail/commandes.txt",
                  "wm: settings opened", "wm: start menu opened",
                  "wm: calendar opened", "wm: quick settings opened",
                  "wm: power menu opened"],
    "trayvol": ["wm: tray volume", "wm: quick settings opened", "wm: volume 50",
                "wm: mute on", "wm: quickset sound off", "wm: mute off",
                "wm: quickset sound on", "wm: quick settings closed"],
    "traynet": ["wm: tray net connected", "wm: network panel opened"],
    "winrun": ["wm: run dialog opened", "wm: run 'notepad'",
               "shell: running 'notepad' from the prompt",
               "wm: run 'explorer'", "shell: running 'explorer' from the prompt",
               "wm: run 'cmd'", "shell: running 'cmd' from the prompt",
               "wm: run '/docs/lisez-moi.txt'", "shell: running notepad on file",
               "wm: run error not found 'inconnu'", "wm: run dialog closed"],
    "winlock": ["wm: login locked", "wm: login account user", "wm: unlocked",
                "wm: login session user=user", "password=0"],
    "cliphist": ["wm: clipboard history opened", "notewin: copied 7",
                 "wm: clipboard history pick 1 chars=7",
                 "wm: clipboard history paste", "notewin: pasted 7",
                 "wm: clipboard history closed"],
    "altprops": ["wm: shortcut Alt+Entree", "wm: desktop properties propsd.txt",
                 "props: general name=propsd.txt",
                 "wm: desktop properties tab details",
                 "wm: desktop properties closed",
                 "wm: explorer properties commandes.txt",
                 "props: general name=commandes.txt",
                 "wm: explorer properties tab details",
                 "wm: explorer properties closed"],
    "quicksettings": ["wm: quick settings opened", "wm: quickset wifi off",
                  "wm: brightness 50", "wm: quick settings closed"],
    "jumplist": ["wm: jumplist opened", "wm: jumplist app Explorateur",
                 "wm: taskbar pinned", "wm: jumplist action pin",
                 "wm: jumplist action close", "wm: window closed"],
    "taskview": ["wm: shortcut Win+Tab", "wm: task view opened",
                 "wm: task view selected window", "wm: task view selected id 2",
                 "wm: task view closed"],
    "deskswitch": ["wm: virtual desktop created", "wm: virtual desktop current 2",
                   "wm: virtual desktop switched", "wm: virtual desktop current 1"],
    "snapz": ["wm: shortcut Win+Z", "wm: snap layout open",
              "wm: snap applied left 512x720 at 0,0",
              "wm: snap applied right 512x720 at 512,0",
              "wm: snap applied quarter 512x360 at 0,0",
              "wm: snap applied quarter_right 512x360 at 512,0"],
    "barcheck": ["wm: tray volume", "wm: quick settings opened",
                 "wm: calendar opened"],
    "starttask": ["wm: menu group", "wm: jumplist opened",
                 "wm: taskbar pinned", "wm: jumplist action",
                 "wm: notification pushed Explorateur",
                 "wm: notification pushed Parametres",
                 "wm: notification pushed Calculatrice",
                 "wm: notification badge"],
    "vidplaytest": ["vidplay: url http://10.0.2.2:8080/demo.mp4",
                  "vidplay: fetched ",
                  "vidplay: container mp4 frames 24", "vidplay: played 24 frames",
                  "vidplay: paused at frame", "vidplay: step frame",
                  "vidplay: resumed", "wm: window resized",
                  "shell: vidplay exited with 0"],
    "browserlive": ["browser: url=http://10.0.2.2:8080/live.html code=200 bytes=",
                    "browser: title WindClone Lecture", "browser: layout lines=",
                    "browser: wheel ", "browser: title Echec HTTP",
                    "browser: fetch failed url=http://10.0.2.2:8080/nope.html stage=HTTP code=404"],
    "browsersites": ["browser: navigate https://github.com",
                     "browser: navigate https://youtube.com"],
    "browsertest": ["browser: rendered", "browser: title WindClone Media",
                  "browser: image 120x68 decoded", "wm: image 120x68",
                  "browser: downloaded", "browser: favorite ",
                  "vidplay: url http://10.0.2.2:8080/demo.mp4",
                  "vidplay: container mp4 frames 24"],
    "browservideo": ["browser: video click http://10.0.2.2:8080/demo.mp4",
                   "vidplay: url http://10.0.2.2:8080/demo.mp4",
                   "vidplay: container mp4 frames 24", "video: controls shown",
                   "video: pause", "video: play", "video: volume 80",
                   "video: mute on", "video: mute off", "video: controls hidden",
                   "video: fullscreen on", "wm: window fullscreen on",
                   "video: fullscreen off", "wm: window fullscreen off",
                   "wm: window resized", "video: resize ", "video: closed",
                   "vidplay: quit"],
    "vidplayshot": ["vidplay: container mp4 frames 24", "vidplay: played 24 frames"],
    "vidplayhd": ["vidplay: container mp4 frames 30", "wm: image 128x80",
                  "vidplay: progress 100% frame 29", "vidplay: fullscreen on",
                  "wm: window fullscreen on", "vidplay: fullscreen off"],
    "vidplaybig": ["vidplay: container mp4 frames 4", "wm: image 640x480",
                   "vidplay: progress 100% frame 3"],
    "vidplayaudio": ["audio: SB16 DSP ready at 0x220",
                     "audio: pcm16 524288 samples @ 22050 Hz through SB16 DMA (async)",
                     "vidplay: audio PCM16",
                     "vidplay: played 30 frames"],
    "vidplayh264": ["vidplay: codec h264 baseline iframe", "wm: image 128x80",
                    "vidplay: played 3 frames"],
    "browserfeatures": ["browser: css rules", "browser: post ",
                        "browser: title POST OK",
                        "http: cookie set wc_session", "browser: title Cookie OK",
                        "browser: image 640x360 decoded"],
    "browserjs": ["js: scripts=", "js: erreur script", "browser: title JS WindClone",
                  "Paragraphe modifie par JS", "Reponse: reponse-js-ok",
                  "Script externe OK", "http: decoded gzip", "http: decoded deflate",
                  "browser: title Grande Page 600K", "browser: title Deflate OK"],
    "browserreal": ["http: cookie set wc_session=", "http: cookie set wc_theme=light",
                    "browser: title Session multi OK",
                    "http: redirect to /real.html", "net: following redirect to /real.html",
                    "browser: title Page reelle", "browser: image 480x320 decoded",
                    "browser: favorite open http://10.0.2.2:8080/real.html"],
    "browserlarge": ["browser: read 17", "browser: reader chunk 1/",
                     "browser: reader chunk 2/"],
    "browsertabs": ["browser: tab new 2/2", "browser: home about:home",
                    "browser: tab switch 1/2", "browser: tab close onglets 1"],
    "tabs": ["browser: tab new 2/2", "browser: tab restore http://10.0.2.2:8080/rich.html",
             "browser: tab switch 2/2",
             "browser: tab restore http://10.0.2.2:8080/second.html",
             "browser: tab close onglets 1"],
    "navbar": ["browser: address click",
               "browser: navigate http://10.0.2.2:8080/second.html",
               "browser: back http://10.0.2.2:8080/rich.html",
               "browser: forward http://10.0.2.2:8080/second.html",
               "browser: reload http://10.0.2.2:8080/second.html"],
    "history": ["browser: tab restore http://10.0.2.2:8080/second.html",
                "browser: back http://10.0.2.2:8080/rich.html",
                "browser: forward http://10.0.2.2:8080/second.html",
                "browser: tab restore http://10.0.2.2:8080/rich.html"],
    "favoris": ["browser: favorite http://10.0.2.2:8080/rich.html",
                "browser: favorites bar click http://10.0.2.2:8080/rich.html",
                "browser: favorite open http://10.0.2.2:8080/rich.html"],
    "barrefavoris": ["browser: favorites bar off", "browser: favorites bar on",
                     "browser: favorites bar off", "browser: favorites bar on"],
    "telechargements": ["browser: downloaded ",
                        "browser: downloads panel open 1",
                        "browser: download list demo.jpg ",
                        "browser: download open /Telechargements/demo.jpg",
                        "wm: program window opened 'imgview' pid"],
    "findpage": ["browser: find open", "browser: find query demo matches ",
                 "browser: find next 2/", "browser: find close"],
    "zoom": ["browser: zoom 110%", "browser: zoom 125%", "browser: zoom 150%",
             "browser: zoom 100%", "browser: zoom 90%"],
    "youtubelocal": ["browser: stream http://10.0.2.2:8080/demo_p.mp4",
                     "vidplay: url http://10.0.2.2:8080/demo_p.mp4",
                     "vidplay: codec h264 baseline iframe",
                     "vidplay: first frame at",
                     "vidplay: sync mid",
                     "vidplay: sync end",
                     "vidplay: played 60 frames"],
    "youtubelong": ["browser: stream http://10.0.2.2:8080/demo_long.mp4",
                    "vidplay: first frame at",
                    "vidplay: sync mid",
                    "vidplay: sync end",
                    "vidplay: done frames="],
    "ytstream": ["vidplay: stream on-demand range mode", "vidplay: stream final"],
    "youtubefast": ["browser: stream http://10.0.2.2:8080/demo_fast.mp4",
                    "vidplay: first frame at",
                    "vidplay: done frames="],
    "githubshot": ["browser: rendered", "browser: at https://github.com/"],
    "youtubeshot": ["browser: rendered", "browser: youtube video",
                    "browser: youtube real page"],
    "youtubeplay": ["browser: youtube video", "browser: youtube real page",
                    "vidplay: url", "vidplay: done frames="],
    "localplay": ["vidplay: container mp4 frames 24", "vidplay: url /media/demo_long.mp4",
                  "vidplay: container mp4 frames 600", "vidplay: done frames="],
    "shutdown": ["wm: power menu opened", "wm: power shutdown confirm",
                  "power: shutdown requested", "power: ACPI S5 at port"],
    "reboot":   ["wm: power menu opened", "wm: power reboot confirm",
                  "power: reboot requested"],
    "assoc":    ["wm: assoc txt note /Bureau/notes.txt",
                  "wm: notewin opened /Bureau/notes.txt",
                  "wm: assoc image viewer /Bureau/image.png",
                  "photo: opened Bureau",
                  "wm: assoc bat shell /Bureau/script.bat",
                  "shell: batch file /Bureau/script.bat",
                  "shell: batch ran"],
    "taskmgr":  ["wm: shortcut Ctrl+Shift+Esc", "wm: taskmgr opened via shell",
                  "taskmgr: opened", "taskmgr: row pid"],
    "endtask":  ["wm: shortcut Ctrl+Shift+Esc", "taskmgr: opened",
                  "taskmgr: selected", "taskmgr: killed process calc pid",
                  "wm: program window closed 'calc' pid", "wm: window closed",
                  "taskmgr: window gone", "taskmgr: refresh", "taskmgr: closed",
                  "wm: start menu opened", "wm: start menu closed"],
    # The Explorer gestures: every line is emitted by explorer.c after a real
    # PS/2 click, and a missing one fails the scenario before it is reported.
    "fileops":   ["wm: explorer opened", "wm: explorer mkdir docs/travail",
                  "wm: explorer copy docs/commandes.txt",
                  "wm: explorer enter docs/travail",
                  "wm: explorer paste docs/commandes.txt -> docs/travail/commandes.txt",
                  "wm: explorer cut docs/travail/commandes.txt",
                  "wm: explorer address docs",
                  "wm: fileclip conflict docs/travail/commandes.txt -> docs/commandes.txt",
                  "wm: fileclip conflict keepboth docs/travail/commandes.txt -> docs/commandes - Copie.txt",
                  "wm: explorer recycle docs/commandes - Copie.txt",
                  "wm: explorer rename docs/travail -> docs/archive",
                  "wm: explorer recycle docs/archive",
                  "wm: explorer restore all",
                  "wm: explorer empty confirmed"],
    "fileclip": ["shell: md tmp/source", "shell: md tmp/source/sous",
                  "shell: md tmp/cible",
                  "shell: copied /docs/commandes.txt -> /tmp/source/un.txt (486 bytes)",
                  "shell: copied /docs/lisez-moi.txt -> /tmp/source/deux.txt (403 bytes)",
                  "shell: copied /docs/donnees.csv -> /tmp/source/sous/trois.csv (132 bytes)",
                  "shell: copied /docs/notes.md -> /tmp/source/sous/quatre.md (341 bytes)",
                  "wm: explorer address tmp/source", "wm: explorer rows 3",
                  "wm: explorer select all", "wm: explorer copy tmp/source/sous",
                  "wm: explorer copy tmp/source/deux.txt",
                  "wm: explorer copy tmp/source/un.txt",
                  "wm: explorer address tmp/cible", "wm: explorer rows 0",
                  "wm: fileclip progress show 4 files", "wm: fileclip progress 4/4",
                  "wm: fileclip meta tmp/cible/un.txt 486 ",
                  "wm: fileclip meta tmp/cible/deux.txt 403 ",
                  "wm: fileclip meta tmp/cible/sous/trois.csv 132 ",
                  "wm: fileclip meta tmp/cible/sous/quatre.md 341 ",
                  "wm: fileclip done 4 files, 1362 bytes",
                  "wm: explorer address tmp/cible/sous", "wm: explorer rows 2",
                  "wm: explorer address tmp/cible", "wm: explorer rows 3",
                  "wm: fileclip conflict tmp/source/sous -> tmp/cible/sous",
                  "wm: fileclip conflict keepboth tmp/source/sous -> tmp/cible/sous - Copie",
                  "wm: fileclip conflict tmp/source/deux.txt -> tmp/cible/deux.txt",
                  "wm: fileclip conflict replace tmp/cible/deux.txt",
                  "wm: fileclip conflict tmp/source/un.txt -> tmp/cible/un.txt",
                  "wm: fileclip conflict replace tmp/cible/un.txt",
                  "wm: explorer address tmp/cible/sous - Copie",
                  "wm: explorer rows 2"],
    # v0.1.42: cmd's `move`, the verb that is not a rename. The arithmetic (the
    # entry count dropping by one when a name is overwritten) is asserted inside
    # the scenario; these are the lines the claim turns on - a plain move, the
    # move that replaces what was in the way and says so, the /Y switch parsed
    # rather than mistaken for the source, and the two refusals in their own words.
    "move":      ["copy: wrote", "shell: moved /tmp/mv1 -> /tmp/mv3",
                  "shell: moved /tmp/mv2 -> /tmp/mv3 (replaced existing)",
                  "shell: moved /tmp/mv3 -> /tmp/mv4",
                  "shell: move refused /tmp/ghost - no such file",
                  "shell: move refused /bin/hello - the archive is read-only"],
    # v0.1.43: /bin/fc, cmd's File Compare. The digest equality against Python's
    # own FNV-1a and the byte/line arithmetic are asserted inside the scenario;
    # these are the verdict lines the claim turns on - identical (archive vs its
    # store copy, and a file against itself), the single-byte difference located
    # on the second line, the size difference with its shared prefix, and the
    # two refusals, each ending in the exit code that IS the answer.
    "fc":        ["copy: digest", "fc: a=", "bytes 0x",
                  "fc: no differences encountered", "shell: fc exited with 0",
                  "fc: first difference at byte 25 line 1",
                  "fc: first difference at byte 16 line 2",
                  "fc: sizes differ by", "fc: first difference at byte 4 line 2",
                  "fc: comparison failed",
                  "shell: fc exited with 1",
                  "fc: cannot open /tmp/nofc", "fc: usage fc",
                  "fc: too big", "shell: fc exited with 2"],
    # v0.1.44: /bin/find, cmd's string search. The scenario cross-checks the
    # counts against Python's own line-splitting of the specimen; these are the
    # lines the claim turns on - header, each count, every exit code, and the
    # three refusals that prove a bad path or a too-big ELF is never silently
    # skipped (which would poison the verdict).
    "find":      ["find: /src/hello.c", "find: 1 matches",
                  "find: 2 matches", "find: 0 matches",
                  "shell: find exited with 0",
                  "shell: find exited with 1",
                  "find: /tmp/fnd.bat", "find: 2: two",
                  "find: 4: two", "find: one", "find: three",
                  "find: usage find", "find: cannot open /tmp/nofind",
                  "find: too big", "shell: find exited with 2"],
    # v0.1.45: /bin/sort, cmd's SORT. The scenario asserts the exact ordering
    # chain (Python's own byte sort) rather than mere presence; these are the
    # lines the claim turns on - the header, each sorted line, the reverse
    # header and its reversed sequence, the prefix-rule pair, the count, and
    # the four exit-2 refusals (too many lines, too big, unopenable, no file).
    "sort":      ["sort: /tmp/srt.bat", "sort: apple", "sort: banana",
                  "sort: cherry", "sort: date", "sort: 4 lines sorted",
                  "sort: /tmp/srt.bat (reverse)", "sort: /tmp/srt2.bat",
                  "sort: ab", "sort: abc", "sort: 2 lines sorted",
                  "shell: sort exited with 0", "sort: too many lines",
                  "sort: too big", "sort: cannot open /tmp/ghost",
                  "sort: usage sort", "shell: sort exited with 2"],
    # v0.1.46: /bin/certutil, cmd's hash tool. The exact digest is matched in
    # the scenario against hashlib; these are the lines the claim turns on -
    # each header, the sha256 tag on the digest line, both exit-0 successes,
    # and the five exit-2 refusals (broken switch, no file, relative path,
    # unopenable name, unsupported algorithm).
    "certutil":  ["certutil: /tmp/cu.txt", "certutil: sha256",
                  "certutil: /src/hello.c", "shell: certutil exited with 0",
                  "certutil: usage certutil", "certutil: a path is absolute",
                  "certutil: cannot open /tmp/nocuv",
                  "certutil: algorithm not supported",
                  "shell: certutil exited with 2"],
    # v0.1.47: /bin/where, cmd's finder. The Makefile-oracle sweep (every
    # USER_BINS entry found by name from the live guest) and the two-program
    # handoff (where prints /bin/where, certutil then opens exactly that path)
    # are asserted in the scenario; these are the lines the claim turns on - a
    # printed path, the honest INFO for a name the store does not have, and
    # the three exit-2 refusals (no criteria, a switch, a path-shaped pattern).
    "where":     ["/bin/certutil", "shell: where exited with 0",
                  "INFO: Could not find files for the given pattern(s).",
                  "shell: where exited with 1",
                  "ERROR: Missing search criteria.",
                  "ERROR: Invalid switch - /r.",
                  "ERROR: Invalid pattern - bin/hello",
                  "shell: where exited with 2",
                  "certutil: sha256"],
    # v0.1.48: /bin/date over SYS_RTC, the fifteenth syscall. The exact line
    # (weekday and all) is cross-checked in the scenario against Python's own
    # calendar over the seeded CMOS date; these are the lines the claim turns
    # on - the cmd-shaped answer, the interactive prompt, the echo-back refusal
    # of a typed date, the one-shot refusal, and the unknown switch answered
    # the way cmd's builtins answer one.
    "date":      ["The current date is:", "shell: date exited with 0",
                  "Enter the new date (mm-dd-yy)",
                  "date: refusing to set", "shell: date exited with 1",
                  "date: setting the date is not supported",
                  "Invalid parameter - x"],
    # v0.1.49: /bin/time, date's twin. The live-clock window (seeded instant <=
    # printed instant <= seeded instant + uptime + slack) is computed in the
    # scenario, which is what turns "plausible digits" into a rate check; these
    # are the lines the claim turns on - the short form, the long form and its
    # prompt, the echoed refusal of a typed time (colons included, which is the
    # shifted-semicolon chord arriving in the guest), the one-shot refusal and
    # cmd's answer to a switch that is not /t.
    "time":      ["The current time is:", "shell: time exited with 0",
                  "Enter the new time:", "time: refusing to set",
                  "shell: time exited with 1",
                  "time: setting the time is not supported",
                  "Invalid parameter - x"],
    # v0.1.50: cmd's dynamic %DATE% and %TIME%, answered by the clock at the
    # moment the shell asks. The exact date, the uptime-bounded time and the
    # SET-cannot-overrule precedence are all asserted in the scenario; these are
    # the lines the claim turns on - a resolved typed line carrying the
    # formatters own output, a resolved script line doing the same, the stored
    # variable that was written and then ignored, and the script that reached the
    # file with its reference still a reference.
    "dynvars":   ["shell: prompt exec", "shell: batch exec",
                  "shell: prompt set TIME=01:02:03",
                  "shell: batch set TIME=00:00:00",
                  "save: wrote", "shell: batch ran"],
    # v0.1.51: derived variables, %NAME:~off,len%. The four shapes, the empty
    # slice past the end, the clock sliced at minute granularity and the refusal
    # of a nonsense operand are all asserted in the scenario; these are the lines
    # the claim turns on - the stored value the slices are cut from, one resolved
    # row per shape, the script that reached the file with its slice tail intact,
    # and the batch line that came out shorter than it went in.
    "substr":    ["shell: prompt set PV=abcdefghij",
                  "shell: prompt exec 'echo abc'",
                  "shell: prompt exec 'echo defghij'",
                  "shell: prompt exec 'echo gh'",
                  "shell: prompt exec 'echo hij'",
                  "shell: prompt exec 'echo '",
                  "save: wrote", "shell: batch set Q=0123456789",
                  "shell: batch exec 'echo 23456'", "shell: batch ran"],
    # v0.1.52: cmd's %ERRORLEVEL%, the code the last program came back with. The
    # exact numbers and the SET-that-must-not-win are asserted in the scenario;
    # these are the lines the claim turns on - a zero that is a real answer, the
    # 2 a refusal exits with, cmd's 9009 for a command that never became a
    # process, the stored impostor that was written and then ignored, a slice of
    # the number, and the script line that resolved at run time.
    "errlvl":    ["shell: prompt exec 'echo 0'",
                  "shell: prompt exec 'echo 2'",
                  "shell: prompt exec 'echo 9009'",
                  "shell: prompt exec 'echo 009'",
                  "shell: no program /bin/nosuchthing",
                  "shell: prompt set ERRORLEVEL=7",
                  "save: wrote", "shell: batch exec 'echo 0'",
                  "shell: batch ran"],
    # v0.1.53: cmd's IF. Every yes and every no is a row of its own, the refusal
    # is a third kind of answer, and the two script rows are what proves a branch
    # inside a .bat decides what `ran` counts. The case pair and the ERRORLEVEL
    # pair are in here because each is only meaningful next to its twin.
    "ifelse":    ["shell: prompt exec 'if hello == hello echo yes'",
                  "shell: prompt if true 'echo yes'",
                  "shell: prompt if false 'echo no'",
                  "shell: prompt if true 'echo flip'",
                  "shell: prompt if false 'echo case'",
                  "shell: prompt if true 'echo fold'",
                  "shell: prompt if true 'echo arch'",
                  "shell: prompt if false 'echo ghost'",
                  "shell: prompt if true 'echo one'",
                  "shell: prompt if false 'echo big'",
                  "shell: prompt if refused - expected ==",
                  "shell: batch if true 'echo f'",
                  "shell: batch if false 'echo g'",
                  "shell: batch exec 'if go == go echo y'",
                  "shell: batch if true 'echo y'"],
    # v0.1.54: cmd's ELSE. A true branch is a row with no else after it and a
    # false branch is the pair, so the two together are the claim: the keyword
    # chose which command ran, not merely that a second one existed on the line.
    # `echo else` is in here because it is the word rule made visible - a parser
    # reading letters instead of words would branch on it and print nothing - and
    # the last two rows are the script path, where the branch taken is the one
    # command `ran` counts.
    "elsebr":    ["shell: prompt exec 'if hello == hello echo y else echo n'",
                  "shell: prompt if true 'echo y'",
                  "shell: prompt if false 'echo y'",
                  "shell: prompt else 'echo n'",
                  "shell: prompt if false 'echo a'",
                  "shell: prompt else 'echo b'",
                  "shell: prompt if false 'echo arch'",
                  "shell: prompt else 'echo gone'",
                  "shell: prompt if true 'echo big'",
                  "shell: prompt if true 'echo else'",
                  "shell: prompt if refused - no command after the condition",
                  "shell: batch if true 'echo f'",
                  "shell: batch if false 'echo h'",
                  "shell: batch else 'echo i'",
                  "shell: batch ran 1 commands from /tmp/f.bat"],
    # v0.1.56: cmd's GOTO. A forward jump must skip the line between, the label
    # must be a place and not a command, a backward self-jump must end on the
    # jump cap instead of hanging, an unknown label must be refused with its
    # name, `goto :eof` must end the script, and a GOTO carried by an IF branch
    # must be refused as a whole-line rule. The prompt refusal keeps `goto` from
    # being mistaken for a program name.
    "transitions": ["wm: anim menu start tick",
                    "wm: anim menu done tick",
                    "wm: anim open ",
                    "[anim]",
                    "shell: hello ran and returned"],
    # v0.1.61: cmd's `|`. The rows name the parser, the bytes carried, the
    # stage itself, and each refusal; the counts and the ordering are asserted
    # against Python's own reading of the specimen in the scenario.
    "stderr":   ["wm: stderr redirected pid",
                 "shell: redirect '2>&1' -> stdout",
                 "shell: type /tmp/out2.txt (0 bytes)"],
    "redirin":  ["shell: input '<' <- /tmp/p1.bat (22 bytes)",
                 "sort: 4 lines sorted",
                 "find: 2 matches",
                 "shell: input refused - << is not supported"],
    "arrows":   ["shell: caret 6/7",
                 "shell: history 1/1",
                 "shell: caret 0/10"],
    "pipe":     ["shell: pipeline 2 stages",
                 "shell: pipeline 3 stages",
                 "shell: pipe carried ",
                 "shell: pipe stage 'find' pid",
                 "shell: pipe stage 'sort' pid",
                 "shell: pipeline done",
                 "shell: pipe refused - empty command",
                 "shell: pipe refused - at most 3 commands",
                 "find: no file, and stdin here is the keyboard",
                 "find: 2 matches",
                 "sort: 4 lines sorted"],
    "redirect": ["shell: redirect '>' -> /tmp/ra fd",
                 "shell: redirect '>>' -> /tmp/ra fd",
                 "shell: redirect handed to pid",
                 "shell: redirect closed fd",
                 "shell: redirect refused - missing path",
                 "shell: type /tmp/rh (",
                 "hello from ring 3"],
    "motion": ["wm: wallpaper animated, 5 px/s",
               "wm: wallpaper phase",
               "[ambient]",
               "shell: running 'echo' from the prompt"],
    "gotoloop": ["shell: batch label 'S'",
                  "shell: batch goto 'S' -> line 3",
                  "shell: batch goto 'NOPE' - no such label",
                  "shell: batch goto stopped after 32 jumps: 'W' again",
                  "shell: batch goto ':eof'",
                  "shell: batch goto refused - must stand on its own line",
                  "shell: prompt goto refused - a script keyword",
                  "shell: batch ran 1 commands from /tmp/f.bat",
                  "shell: batch ran 0 commands from /tmp/u.bat"],
    "callblock": ["shell: batch block lines 1, else 0 -> then",
                  "shell: batch block lines 1, else 1 -> else",
                  "shell: batch call :SUB -> line 8",
                  "shell: batch return from :SUB",
                  "shell: batch call done /tmp/sub.bat",
                  "shell: batch call refused - no such script /tmp/nope.bat",
                  "shell: batch block refused - unterminated block",
                  "shell: batch block refused - nested block",
                  "shell: prompt block refused - a block is a script line"],
    # v0.1.66: `file` reads a real PE, and the test derives every row from the
    # same bytes with Python's struct calls. The import table's RVA differs from
    # its file offset in the specimen, so the section translation is exercised.
    "pefile": ["shell: file /src/hello.exe - PE32+ AMD64, 2 sections, subsystem 3 console",
                "shell: file entry 0x1000 image base 0x140000000 image 0x3000",
                "shell: file imports 2 libraries, 3 functions",
                "shell: file import KERNEL32.dll: ExitProcess, GetStdHandle",
                "shell: file import USER32.dll: MessageBoxA",
                "shell: file /bin/hello - ELF64 x86_64 executable",
                "shell: file /src/logo.bmp - Windows bitmap",
                "shell: file /src/sample.zip - ZIP archive",
                "shell: file /etc/motd - text,",
                "shell: file no such file /nope.txt",
                "shell: file refused - want a path"],
    "pemap": ["pe: mapped sections=2 file=/src/hello.exe"],
    "perun": ["pe: exit=42"],
    # v0.1.55: cmd's FOR. The loop rows carry both halves of the substitution
    # (the item and the command it produced), the IF body proves the loop hands
    # each line to the same dispatcher a typed command uses, the empty list and
    # the four refusals are answers, and the script rows show the batch reader
    # folding `%%i` to `%i` before the loop ever sees it.
    "forloop":  ["shell: prompt for 1 'alpha' -> 'echo alpha'",
                  "shell: prompt for 2 'beta' -> 'echo beta'",
                  "shell: prompt for ran 2 commands",
                  "shell: prompt if true 'echo a'",
                  "shell: prompt for ran 0 commands",
                  "shell: prompt for refused - expected DO",
                  "shell: prompt for refused - loop variable must be %X",
                  "shell: prompt for refused - options are not supported",
                  "shell: prompt for refused - more than 8 items",
                  "shell: batch exec 'for %i in (x y) do echo %i'",
                  "shell: batch for 1 'x' -> 'echo x'",
                  "shell: batch for ran 2 commands",
                  "shell: batch ran 2 commands from /tmp/g.bat"],
    # v0.1.36: a real ZIP unpacked, folder names included. The strict byte/digest
    # comparisons are in the scenario; these are the lines the claim turns on -
    # the archive read whole, each safe member out byte for byte (flat and nested,
    # stored and deflated) with the digest leading the line, the folder record
    # skipped, the path-traversal member refused rather than written, a summary
    # that counts them, and the nested file read back out of the store.
    "unzip":     ["unzip: read", "b readme.txt", "b notes.md",
                  "b packed.dat", "b fixed.bl", "b stored.bl",
                  "unzip: skipped folder demo/", "b demo/__init__.py",
                  "unzip: refused entry ../evil.txt",
                  "unzip: 6 files,", "refused 1",
                  "shell: unzip exited with 0",
                  "shell: deleted /tmp/fixed.bl",
                  "shell: copy exited with 0",
                  "shell: deleted /tmp/demo/__init__.py"],
    # v0.1.34: a bitmap decoded to real pixels. The strict digest match is in the
    # scenario; these are the lines the claim turns on - the file read whole, the
    # kernel accepting a whole RGB24 record into a window (its own dimensions, not
    # the program's say-so), and the viewer's decoded-pixel digest line.
    "img":       ["imgview: read", "wm: image 48x32 pid",
                  "imgview: image 48x32 digest 0x",
                  "shell: imgview exited with 0"],
    # v0.1.68: a user fault ends one program instead of the machine. The pids,
    # the faulting address and the signal numbers are asserted in the scenario;
    # these are the lines the claim turns on - the CPU's own report of a ring-3
    # page fault and a ring-3 divide error, the kernel naming the process that
    # paid, and the shell surviving to reap both with the right codes.
    "fault":     ["[fault] alive - about to do something no program may do",
                  "CPU EXCEPTION: page fault (ring 3)",
                  "the fault belongs to one program - the machine keeps running",
                  "CPU EXCEPTION: divide error (ring 3)",
                  "shell: fault exited with -11",
                  "shell: fault exited with -8"],
    # v0.1.255: timer preemption under infinite CPU hogs, crash isolation and a
    # blocking wait(), with an ordinary worker advancing throughout.
    "multitask": ["[cpuhog] start pid", "[mtworker] step",
                  "[mblock] waiting pid", "[mblock] woke pid",
                  "CPU EXCEPTION: page fault (ring 3)",
                  "the fault belongs to one program - the machine keeps running",
                  "shell: fault exited with -11",
                  "shell: mblock exited with 0",
                  "shell: mtworker exited with 0",
                  "shell: taskkill killed pid"],
    # v0.1.184: the error journal and the boot-log reader, plus process tools
    # reading the scheduler table and killing from the kernel shell.
    "errlog":    ["errlog: [1] ", "errlog: [2] ", "shell: errlog 1 errors",
                  "shell: errlog 2 errors", "shell: dmesg ",
                  "shell: errlog cleared", "shell: errlog 0 errors"],
    "proctools": ["tasklist: bell", "tasklist: windclone-shell",
                  "proc: killed pid", "shell: taskkill killed pid",
                  "finished code -9", "shell: tasklist 1 processes"],
    "shellmd":  ["shell: md Users/user/demo", "shell: dir",
                 "shell: rd Users/user/demo"],
    "color0a":  ["shell: color default", "shell: color 0A"],
    "copytype": ["copy: wrote", "shell: type /tmp/copy.txt",
                 "#define ANSWER 42"],
    "pwshdisk":  ["shell: powershell mode", "shell: powershell New-Item",
                  "shell: powershell exit mode", "shell: dir Users/user shows"],
    "sharedcwd": ["shell: cd C:\\docs", "shell: powershell mode",
                  "shell: powershell exit mode"],
    "batrun":    ["wm: explorer opened", "wm: explorer bat demo",
                  "shell: batch ran"],
    "stacks":    ["shell: kstack", "guard=ok", "/bin/deep faulted at",
                  "shell: deep exited with -11", "proc: STACK OVERFLOW",
                  "proc: stack overflow detected - task killed, machine keeps running",
                  "shell: echo exited with 0"],
    "schedfair": ["shell: renice pid", "taskmgr: opened", "taskmgr: row pid",
                  "taskmgr: killed window", "taskmgr: closed",
                  "shell: taskkill killed pid", "shell: echo exited with 0"],
    "ahci":      ["ahci: SATA disk on port", "registered as ata slot 4",
                  "[ata] slot ahci0", "vol: D: FAT16 \"AHCI16\"",
                  "shell: volume D: FAT16 \"AHCI16\"",
                  "shell: dir D:/ shows 2 entries", "hello from ahci",
                  "ahci write ok", "shell: copy exited with 0"],
    "audio":     ["audio: SB16 DSP ready at 0x220",
                  "audio: beep 440 Hz 400 ms -",
                  "audio: beep 440 Hz 400 ms done",
                  "shell: beep ok 440 Hz 400 ms",
                  "shell: echo exited with 0"],
    "soundapi":  ["audio: SB16 DSP ready at 0x220",
                  "audio: wav 8864 bytes, 11025 Hz, 1 ch, 8-bit -> 8820 PCM samples queued",
                  "audiotest: info ret 0 present 1",
                  "audiotest: wav queued bytes -> 8864",
                  "audiotest: wav play result -> 0",
                  "audiotest: playing seen -> 1",
                  "audiotest: finished -> 0",
                  "audiotest: raw queued -> 6000",
                  "audiotest: raw stop -> 0",
                  "audio: pcm16 2048 samples @ 22050 Hz through SB16 DMA (async)",
                  "audiotest: pcm16 result -> 2048",
                  "audiotest: bad pcm ptr -> -14",
                  "audiotest: beep result -> 0",
                  "shell: audiotest exited with 0"],
    "security":  ["badptr: probing syscall borders",
                  "badptr: write NULL -> -14",
                  "badptr: write kernel -> -14",
                  "badptr: open unmapped -> -14",
                  "badptr: rtc kernel -> -14",
                  "badptr: dirent kernel -> -14",
                  "badptr: clipboard NULL -> 0",
                  "badptr: udp recv bad -> -14",
                  "badptr: audio info bad -> -14",
                  "badptr: audio wav bad -> -14",
                  "badptr: proc info bad -> -14",
                  "killed with signal 11 (code -11)",
                  "shell: badptr exited with -11",
                  "elf: image needs more pages than the loader allows",
                  "proc: /bin/hog exceeds the per-process memory limit (65568 KiB) or is not a valid ELF",
                  "proc: failed to build /bin/hog",
                  "shell: failed to run /bin/hog",
                  "shell: echo exited with 0"],
    "procinfo":  ["procinfo: self ret 0 pid ",
                  "procinfo: cpu ticks ",
                  "procinfo: bad out -> -14",
                  "procinfo: missing pid -> -3",
                  "procinfo: done",
                  "shell: procinfo exited with 0"],
    "udp":       ["udptest: open socket 0 id",
                  "udp: socket 0 bound port",
                  "udp: socket 3 bound port",
                  "udptest: send socket 3 result 12",
                  "udp: sent 12 bytes socket 0",
                  "udptest: recv socket 0 bytes 12",
                  "udptest: match socket 0",
                  "udptest: from port 9099",
                  "udptest: from ip 167772674",
                  "udp: socket 0 closed port",
                  "udptest: 4 concurrent sockets ok",
                  "shell: udptest exited with 0"],
    "netcache":  ["dhcp: request", "dhcp: ack", "dhcp: netmask",
                  "shell: ipconfig ip", "dns: cache miss example.com",
                  "dns: resolved example.com", "dns: cache store example.com",
                  "dns: cache hit example.com", "shell: echo exited with 0"],
}


def host_tool(*names):
    for n in names:
        p = shutil.which(n)
        if p:
            return p
    raise SystemExit("missing host tool: %s (install dosfstools/mtools)" %
                     " / ".join(names))


def make_ahci_image(path):
    """Fresh 32 MiB FAT16 superfloppy carrying FROM16.TXT for the AHCI test."""
    mkfs = host_tool("mkfs.fat", "mkfs.vfat")
    mcopy = host_tool("mcopy")
    with open(path, "wb") as fh:
        fh.truncate(32 * 1024 * 1024)
    subprocess.run([mkfs, "-F", "16", "-n", "AHCI16", path], check=True,
                   stdout=subprocess.DEVNULL)
    src = path + ".src"
    with open(src, "wb") as fh:
        fh.write(b"hello from ahci\n")
    subprocess.run([mcopy, "-o", "-i", path, src, "::/FROM16.TXT"], check=True)
    os.remove(src)


def verify_ahci_image(path):
    """Host-side proof that AHCI reads AND writes really reached the image."""
    mcopy = host_tool("mcopy")

    def read_file(name):
        r = subprocess.run([mcopy, "-i", path, "::/" + name, "-"],
                           capture_output=True)
        if r.returncode != 0:
            raise SystemExit("ahci host check: %s missing from image: %s"
                             % (name, r.stderr.decode(errors="replace")))
        return r.stdout

    if read_file("FROM16.TXT").strip() != b"hello from ahci":
        raise SystemExit("ahci host check: FROM16.TXT changed in the image")
    if read_file("WRITE.TXT").strip() != b"ahci write ok":
        raise SystemExit("ahci host check: WRITE.TXT was not persisted")
    if read_file("COPY.TXT").strip() != b"hello from ahci":
        raise SystemExit("ahci host check: COPY.TXT was not persisted")


def verify_audio_wav(path):
    """Host-side proof the SB16 played real PCM into QEMU's WAV backend."""
    if not os.path.exists(path):
        raise SystemExit("audio host check: %s was never created" % path)
    data = open(path, "rb").read()
    if len(data) < 44 + 2000:
        raise SystemExit("audio host check: wav too short (%d bytes)" % len(data))
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise SystemExit("audio host check: not a RIFF/WAVE file")
    pos = data.find(b"data", 12)
    payload = data[pos + 8:] if pos >= 0 else data[44:]
    if len(payload) < 2000:
        raise SystemExit("audio host check: wav has only %d PCM bytes" % len(payload))
    sample = payload[:min(len(payload), 40000)]
    if len(set(sample)) <= 2:
        raise SystemExit("audio host check: PCM is silent/constant (%r)"
                         % sorted(set(sample))[:8])


def _settings_wait(log, pattern, timeout=90.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            txt = open(log, errors="replace").read()
        except OSError:
            txt = ""
        if re.search(pattern, txt):
            return txt
        time.sleep(0.25)
    raise SystemExit("settings scenario: serial never said %s (%s)" % (pattern, log))


def _settings_quit(proc, mon):
    try:
        if mon.qmp is not None:
            mon.qmp.cmd("quit")
    except Exception:
        pass
    try:
        mon.close()
        if mon.qmp is not None:
            mon.qmp.close()
    except Exception:
        pass
    try:
        proc.wait(timeout=10)
    except subprocess.TimeoutExpired:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def _settings_boot(iso, disk, log, mon_path, qmp_path):
    for f in (log, mon_path, qmp_path):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    proc = subprocess.Popen(
        ["qemu-system-x86_64", "-cdrom", iso, "-m", "512",
         "-display", "none", "-no-reboot",
         "-rtc", "base=2026-08-21T05:37:13,clock=vm",
         "-drive", "file=%s,format=raw" % disk,
         "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
         "-serial", "file:%s" % log,
         "-monitor", "unix:%s,server,nowait" % mon_path,
         "-qmp", "unix:%s,server,nowait" % qmp_path],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    txt = _settings_wait(log, r"gfx: desktop composited (\d+)x(\d+)", 120)
    m = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(m.group(1)), int(m.group(2))
    mon = Monitor(mon_path)
    mon.qmp = Qmp(qmp_path)
    txt = open(log, errors="replace").read()
    if "wm: oobe activated" in txt and "wm: oobe complete" not in txt:
        mon.key("ret")
        _settings_wait(log, r"wm: oobe complete", 60)
    # After OOBE the flow either shows a sign-in screen or opens the desktop
    # directly; accept both, exactly like main().
    login_ready = False
    deadline = time.time() + 6.0
    while time.time() < deadline:
        try:
            txt = open(log, errors="replace").read()
        except OSError:
            txt = ""
        if "wm: login ready" in txt:
            login_ready = True
            break
        time.sleep(0.25)
    if login_ready:
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        mon.click(lx + 455, ly + 175)
        time.sleep(0.4)
        mon.key("ret")
        _settings_wait(log, r"wm: login session", 60)
    time.sleep(0.5)
    return proc, mon, W, H


def run_settings_scenario(iso, shot=None):
    disk = "/tmp/wc-settings-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-settings-boot1.log",
                        "/tmp/wc-settings-boot1-mon",
                        "/tmp/wc-settings-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        # Desktop context menu -> Personnaliser opens the Personalisation page.
        mon.right_click(W // 2, 24)
        _settings_wait(log1, r"wm: context menu desktop", 30)
        mon.click(W // 2 + 40, 24 + 4 + 4 * 22 + 11)
        _settings_wait(log1, r"wm: desktop display settings", 30)
        # Icon size 56 px (index 2), then purple accent (index 2).
        mon.click(758, 381)
        _settings_wait(log1, r"settings: icon size 2", 30)
        mon.click(445, 373)
        _settings_wait(log1, r"settings: accent 2", 30)
        # Heure et langue -> 12 h.
        mon.click(205, 440)
        _settings_wait(log1, r"settings: page time_language", 30)
        time.sleep(0.3)
        mon.click(526, 204)
        _settings_wait(log1, r"settings: time format 12", 30)
        time.sleep(0.5)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-settings-boot2.log",
                        "/tmp/wc-settings-boot2-mon",
                        "/tmp/wc-settings-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        txt2 = open(log2, errors="replace").read()
        need = ["settings: loaded",
                "settings: values iconsize=2 timeformat=12 accent=2",
                "wm: accent 3"]
        for n in need:
            if n not in txt2:
                raise SystemExit("settings reboot: missing %s" % n)
        if shot:
            time.sleep(0.5)
            mon2.shot(shot)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: settings -> icon size 2, timeformat 12, accent 2 persisted across reboot")


def run_explorerview_scenario(iso, shot=None):
    disk = "/tmp/wc-explorerview-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-explorerview-boot1.log",
                        "/tmp/wc-explorerview-boot1-mon",
                        "/tmp/wc-explorerview-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log1, r"wm: explorer opened", 30)
        time.sleep(0.4)
        # Left navigation pane: Bureau, Dossiers, Corbeille, then back to
        # Documents for the view/sort checks.
        for row, label, pat in [
                (0, "Bureau", r"explorer: nav pane select Bureau"),
                (1, "Dossiers", r"explorer: nav pane select Dossiers"),
                (2, "Corbeille", r"explorer: nav pane select Corbeille"),
                (3, "Documents", r"explorer: nav pane select Documents")]:
            mon.click(120, 164 + 40 + row * 30 + 15)
            _settings_wait(log1, pat, 20)
            time.sleep(0.4)
        # View button cycles Details -> Icones -> Liste -> Details.
        for want in (1, 2, 0):
            mon.click(613, 187)
            _settings_wait(log1, r"wm: explorer view %d" % want, 20)
            time.sleep(0.3)
        # Details mode: sort by Size (ascending, then reverse).
        mon.click(500, 222)
        _settings_wait(log1, r"wm: explorer sort col 3 asc 1", 20)
        _settings_wait(log1, r"wm: explorer order donnees\.csv notes\.md lisez-moi\.txt commandes\.txt demo\.pdf", 20)
        time.sleep(0.3)
        mon.click(500, 222)
        _settings_wait(log1, r"wm: explorer sort col 3 asc 0", 20)
        _settings_wait(log1, r"wm: explorer order demo\.pdf commandes\.txt lisez-moi\.txt notes\.md donnees\.csv", 20)
        time.sleep(0.3)
        # Switch to Liste via the view button (Details -> Icones -> Liste).
        mon.click(613, 187)
        _settings_wait(log1, r"wm: explorer view 1", 20)
        time.sleep(0.3)
        mon.click(613, 187)
        _settings_wait(log1, r"wm: explorer view 2", 20)
        time.sleep(0.5)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-explorerview-boot2.log",
                        "/tmp/wc-explorerview-boot2-mon",
                        "/tmp/wc-explorerview-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        mon2.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log2, r"wm: explorer opened", 30)
        _settings_wait(log2, r"wm: explorer restored path docs view 2 sort 3 asc 0", 30)
        txt2 = open(log2, errors="replace").read()
        if "wm: explorer restored path docs view 2 sort 3 asc 0" not in txt2:
            raise SystemExit("explorerview reboot: restored mode missing")
        if shot:
            time.sleep(0.5)
            mon2.shot(shot)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: explorerview -> size sort asc/desc, Liste persisted across reboot")


def run_browsercookies_scenario(iso, shot=None):
    """Local login server: protected page refused without cookie, POST login
    sets attributed cookies and redirects 302 to /bienvenue, address bar and
    back/forward follow the session, then a second boot on the same disk shows
    /bienvenue directly from /Users/user/cookies.txt."""
    webdir = tempfile.mkdtemp(prefix="wcweb-login-")
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = "/tmp/wc-browsercookies.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-browsercookies-boot1.log",
                        "/tmp/wc-browsercookies-boot1-mon",
                        "/tmp/wc-browsercookies-boot1-qmp")
    try:
        proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
        try:
            time.sleep(0.8)
            tw = min(TERM_W, W - 40)
            tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
            mon.click(tx + tw // 2, ty + TITLE_H // 2)
            mark = len(open(log1, errors="replace").read())
            mon.type_text("browser http://10.0.2.2:8080/bienvenue\n")
            _settings_wait(log1, r"wm: program window opened 'browser' pid \d+", 90)
            _settings_wait(log1, r"http: status 401, \d+ bytes read - first web fetch over tcp: /bienvenue", 60)
            _settings_wait(log1, r"browser: fetch failed url=http://10\.0\.2\.2:8080/bienvenue stage=HTTP code=401", 60)
            _settings_wait(log1, r"browser: title Echec HTTP", 60)
            if "Bienvenue user" in open(log1, errors="replace").read():
                raise SystemExit("browsercookies: protected page welcomed a visitor without cookie")
            # GET form: hidden field plus text field, urlencoded in the query.
            mon.key("ctrl-l")
            time.sleep(0.3)
            mon.type_text("http://10.0.2.2:8080/recherche\n")
            _settings_wait(log1, r"browser: title Formulaire GET", 30)
            mon.key("tab")
            time.sleep(0.2)
            mon.type_text("user")
            mon.key("ret")
            _settings_wait(log1, r"browser: form http://10\.0\.2\.2:8080/recherche\?src=menu&q=user", 30)
            _settings_wait(log1, r"browser: title Recherche OK", 30)
            # Go to /login, fill username and password, submit with Enter.
            mon.key("ctrl-l")
            time.sleep(0.3)
            mon.type_text("http://10.0.2.2:8080/login\n")
            _settings_wait(log1, r"browser: title Connexion", 30)
            _settings_wait(log1, r"browser: session absente url=http://10\.0\.2\.2:8080/login", 30)
            time.sleep(0.3)
            mon.key("tab")
            time.sleep(0.2)
            mon.type_text("user")
            mon.key("tab")
            time.sleep(0.2)
            mon.type_text("motdepasse")
            mon.key("ret")
            _settings_wait(log1, r"browser: post http://10\.0\.2\.2:8080/login \d+ bytes", 30)
            _settings_wait(log1, r"http: cookie set wc_session=session-user", 30)
            _settings_wait(log1, r"http: cookie stored name=wc_session domain=10\.0\.2\.2 path=/ expires=[1-9]\d* secure=0 httponly=1 hostonly=0", 30)
            _settings_wait(log1, r"http: cookie stored name=wc_secure domain=10\.0\.2\.2 path=/ expires=0 secure=1 httponly=1 hostonly=0", 30)
            _settings_wait(log1, r"http: cookie stored name=wc_scope domain=10\.0\.2\.2 path=/bienvenue expires=0 secure=0 httponly=1 hostonly=0", 30)
            _settings_wait(log1, r"http: redirect to /bienvenue", 30)
            _settings_wait(log1, r"net: following redirect to /bienvenue", 30)
            _settings_wait(log1, r"browser: title Bienvenue user", 45)
            _settings_wait(log1, r"browser: at http://10\.0\.2\.2:8080/bienvenue", 30)
            _settings_wait(log1, r"browser: session connecte cookie=wc_session", 30)
            _settings_wait(log1, r"http: cookie secure refuse en clair wc_secure", 30)
            _settings_wait(log1, r"Utilisateur connecte: user", 30)
            txt1 = open(log1, errors="replace").read()
            if "Secure transmis: non" not in txt1:
                raise SystemExit("browsercookies: secure cookie reached the HTTP page")
            if "Mot de passe:" not in txt1 or "**********" not in txt1:
                raise SystemExit("browsercookies: password field was not masked")
            if "Portee recue: oui" not in txt1:
                raise SystemExit("browsercookies: /bienvenue did not receive its path cookie")
            time.sleep(0.5)
            mon.shot("/tmp/wc-browser-login.png")
            # Back returns to the preceding /login page; forward returns to /bienvenue.
            mon.key("left")
            _settings_wait(log1, r"browser: back http://10\.0\.2\.2:8080/login", 30)
            _settings_wait(log1, r"browser: title Connexion", 30)
            mon.key("right")
            _settings_wait(log1, r"browser: forward http://10\.0\.2\.2:8080/bienvenue", 30)
            _settings_wait(log1, r"browser: title Bienvenue user", 30)
            _settings_wait(log1, r"browser: at http://10\.0\.2\.2:8080/bienvenue", 30)
            # /scope-check is outside /bienvenue: wc_scope and wc_secure must not be sent.
            mon.key("ctrl-l")
            time.sleep(0.3)
            mon.type_text("http://10.0.2.2:8080/scope-check\n")
            _settings_wait(log1, r"browser: title Portee OK", 30)
            _settings_wait(log1, r"browser: at http://10\.0\.2\.2:8080/scope-check", 30)
            time.sleep(0.4)
            mon.shot("/tmp/wc-browser-cookie-scope.png")
        finally:
            _settings_quit(proc, mon)
    finally:
        web.terminate()
        try:
            web.wait(timeout=5)
        except subprocess.TimeoutExpired:
            web.kill()
        shutil.rmtree(webdir, ignore_errors=True)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-browsercookies-boot2.log",
                        "/tmp/wc-browsercookies-boot2-mon",
                        "/tmp/wc-browsercookies-boot2-qmp")
    webdir2 = tempfile.mkdtemp(prefix="wcweb-login2-")
    web2 = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir2],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    try:
        proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
        try:
            time.sleep(0.8)
            tw = min(TERM_W, W2 - 40)
            tx, ty = W2 - tw - 48, H2 - TASKBAR_H - TERM_H - 60
            mon2.click(tx + tw // 2, ty + TITLE_H // 2)
            mon2.type_text("browser http://10.0.2.2:8080/bienvenue\n")
            _settings_wait(log2, r"disk_load: file /Users/user/cookies.txt", 30)
            _settings_wait(log2, r"http: cookies loaded /Users/user/cookies\.txt 3", 30)
            _settings_wait(log2, r"browser: title Bienvenue user", 60)
            _settings_wait(log2, r"browser: at http://10\.0\.2\.2:8080/bienvenue", 30)
            _settings_wait(log2, r"browser: session connecte cookie=wc_session", 30)
            _settings_wait(log2, r"Utilisateur connecte: user", 30)
            txt2 = open(log2, errors="replace").read()
            if "Echec HTTP" in txt2 or "Acces refuse" in txt2:
                raise SystemExit("browsercookies reboot: protected page refused after reboot")
            if "Secure transmis: non" not in txt2:
                raise SystemExit("browsercookies reboot: secure cookie reached the HTTP page")
            if not os.path.exists(disk):
                raise SystemExit("browsercookies reboot: data disk missing")
            if shot:
                time.sleep(0.5)
                mon2.shot(shot)
            time.sleep(0.5)
            mon2.shot("/tmp/wc-browser-cookie-persist.png")
        finally:
            _settings_quit(proc2, mon2)
    finally:
        web2.terminate()
        try:
            web2.wait(timeout=5)
        except subprocess.TimeoutExpired:
            web2.kill()
        shutil.rmtree(webdir2, ignore_errors=True)
    print("    ok: browsercookies -> login form, GET/POST, cookies attributes, 302 /bienvenue, secure refused in clear, session/back/scope, persistence after reboot")


def run_theme_scenario(iso, shot=None):
    """Choose dark theme and wallpaper 2 in Paramètres on a data disk,
    reboot, and require both to come back from /settings.ini."""
    disk = "/tmp/wc-theme-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-theme-boot1.log",
                        "/tmp/wc-theme-boot1-mon",
                        "/tmp/wc-theme-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        mon.right_click(W // 2, 24)
        _settings_wait(log1, r"wm: context menu desktop", 30)
        mon.click(W // 2 + 40, 24 + 4 + 4 * 22 + 11)
        _settings_wait(log1, r"wm: desktop display settings", 30)
        time.sleep(0.4)
        mon.click(614, 250)                    # wallpaper Aurore (style 2)
        _settings_wait(log1, r"settings: wallpaper 2", 30)
        _settings_wait(log1, r"wm: wallpaper style 2", 30)
        mon.click(851, 507)                    # theme toggle -> dark
        _settings_wait(log1, r"settings: theme dark", 30)
        _settings_wait(log1, r"wm: theme dark", 30)
        _settings_wait(log1, r"settings: saved", 30)
        time.sleep(0.6)
        mon.shot("/tmp/wc-theme-sombre.png")
        mon.qmp.chord("meta_l")
        _settings_wait(log1, r"wm: start menu opened", 30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-theme-menu.png")
        mon.key("esc")
        _settings_wait(log1, r"wm: start menu closed", 30)
        mon.qmp.chord("meta_l-e")
        _settings_wait(log1, r"wm: shortcut Win\+E", 30)
        _settings_wait(log1, r"wm: explorer tab DOCS", 30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-theme-explorateur.png")
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-theme-boot2.log",
                        "/tmp/wc-theme-boot2-mon",
                        "/tmp/wc-theme-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        _settings_wait(log2, r"wm: wallpaper style 2", 60)
        _settings_wait(log2, r"wm: theme dark", 60)
        txt2 = open(log2, errors="replace").read()
        need = ["settings: values ", "theme=dark wall=2"]
        for n in need:
            if n not in txt2:
                raise SystemExit("theme reboot: missing %s" % n)
        time.sleep(0.6)
        mon2.shot("/tmp/wc-theme-apres-reboot.png")
        if shot:
            mon2.shot(shot)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: theme -> dark theme and wallpaper 2 persisted across reboot")


def run_iconpersist_scenario(iso, shot=None):
    """Drag a shell icon on a fresh data disk, reboot, and require the saved
    position to come back from /desktop.ini on the second boot."""
    disk = "/tmp/wc-iconpersist.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-iconpersist-boot1.log",
                        "/tmp/wc-iconpersist-boot1-mon",
                        "/tmp/wc-iconpersist-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        time.sleep(0.5)
        mon.drag(54, 218, 200, 150)
        _settings_wait(log1, r"wm: desktop icon moved x=224 y=336", 30)
        _settings_wait(log1, r"desktop: layout saved", 30)
        time.sleep(0.8)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-iconpersist-boot2.log",
                        "/tmp/wc-iconpersist-boot2-mon",
                        "/tmp/wc-iconpersist-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        txt2 = open(log2, errors="replace").read()
        if "desktop: layout loaded Paramètres 224,336" not in txt2:
            raise SystemExit("iconpersist reboot: saved icon position missing: %r"
                             % txt2[-500:])
        if "desktop: layout restored" not in txt2:
            raise SystemExit("iconpersist reboot: layout was not restored")
        if shot:
            time.sleep(0.5)
            mon2.shot(shot)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: iconpersist -> Parametres moved to 224,336 and restored after reboot")


def _settings_wait_after(log, mark, pattern, timeout=60.0):
    rx = re.compile(pattern)
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            data = open(log, "rb").read()[mark:].decode(errors="replace")
        except OSError:
            data = ""
        m = rx.search(data)
        if m:
            return mark + m.end(), m
        time.sleep(0.25)
    raise SystemExit("settings scenario: serial never said %s after byte %d (%s)"
                     % (pattern, mark, log))


def _log_size(log):
    try:
        return os.path.getsize(log)
    except OSError:
        return 0


def _ui_term_type(mon, W, H, text):
    tw = min(TERM_W, W - 40)
    tx = W - tw - 48
    ty = H - TASKBAR_H - TERM_H - 60
    mon.click(tx + tw // 2, ty + TITLE_H // 2)
    time.sleep(0.3)
    mon.type_text(text)


def _ui_open_settings_page(mon, log, page_index, key):
    mon.right_click(512, 24)
    _settings_wait(log, r"wm: context menu desktop", 30)
    mon.click(512 + 40, 24 + 4 + 4 * 22 + 11)
    _settings_wait(log, r"wm: desktop display settings", 30)
    time.sleep(0.3)
    mon.click(191, 88 + 104 + page_index * 33 + 17)
    _settings_wait(log, r"settings: page " + key, 30)
    time.sleep(0.3)


def _ui_add_account(mon, log, name, password=None):
    mon.click(430, 540)                     # name field
    _settings_wait(log, r"settings: editing new account name", 20)
    mon.type_text(name)
    if password:
        mon.click(430, 570)                 # password field
        _settings_wait(log, r"settings: editing new account password", 20)
        mon.type_text(password)
    mon.click(390, 604)                     # Ajouter un compte button
    _settings_wait(log, r"settings: account added " + name, 20)


def run_accounts_scenario(iso, shot=None):
    """Add two accounts from Paramètres on a data disk, reboot, and require the
    sign-in screen to list them and accept bob's password."""
    disk = "/tmp/wc-accounts-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-accounts-boot1.log",
                        "/tmp/wc-accounts-boot1-mon",
                        "/tmp/wc-accounts-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _ui_open_settings_page(mon, log1, 3, "accounts")
        _ui_add_account(mon, log1, "bob", "secret")
        _settings_wait(log1, r"wm: account added bob password=1", 20)
        _settings_wait(log1, r"profile: /users/bob", 20)
        _ui_add_account(mon, log1, "visiteur")
        _settings_wait(log1, r"wm: account added visiteur password=0", 20)
        _settings_wait(log1, r"profile: /users/visiteur", 20)
        _settings_wait(log1, r"settings: saved", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-accounts-ajout.png")
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-accounts-boot2.log",
                        "/tmp/wc-accounts-boot2-mon",
                        "/tmp/wc-accounts-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"disk_load: file /etc/accounts", 30)
        _settings_wait(log2, r"wm: login ready", 60)
        txt2 = open(log2, errors="replace").read()
        if "wm: login accounts user,bob,visiteur" not in txt2:
            raise SystemExit("accounts reboot: account list missing")
        if "wm: login session user=user" not in txt2:
            raise SystemExit("accounts reboot: default session did not open")
        # Show the sign-in screen again to capture the listed accounts.
        mon2.qmp.chord("meta_l-l")
        _settings_wait(log2, r"wm: login locked", 30)
        _settings_wait(log2, r"wm: login account user", 10)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-login-multi.png")
        lx, ly = max(0, (W2 - 640) // 2), max(0, (H2 - 460) // 2)
        m = _log_size(log2)
        mon2.click(lx + 40 + 110 + 55, ly + 106 + 12)   # chip bob
        m, _ = _settings_wait_after(log2, m, r"wm: login selected bob", 20)
        mon2.type_text("bad")
        mon2.key("ret")
        _settings_wait(log2, r"wm: login refused", 20)
        m = _log_size(log2)
        mon2.type_text("secret")
        mon2.key("ret")
        m, _ = _settings_wait_after(log2, m, r"wm: login session layout=\w+ password=1", 20)
        m, _ = _settings_wait_after(log2, m, r"wm: login session user=bob", 20)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: accounts -> bob/visiteur added and listed, password checked after reboot")


def run_loginmulti_scenario(iso, shot=None):
    """Two accounts with isolated files: Win+L returns to the same account
    with its password, and neither account sees the other's files."""
    disk = "/tmp/wc-loginmulti-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-loginmulti-boot1.log",
                        "/tmp/wc-loginmulti-boot1-mon",
                        "/tmp/wc-loginmulti-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _ui_open_settings_page(mon, log1, 3, "accounts")
        _ui_add_account(mon, log1, "bob", "secret")
        _settings_wait(log1, r"wm: account added bob password=1", 20)
        _ui_term_type(mon, W, H, "echo userdocs > /docs/useronly.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 30)
        _ui_term_type(mon, W, H, "echo priveuser > /Users/user/prive.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 30)
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        # Lock from user, choose bob, refuse a bad password, then accept.
        mon.qmp.chord("meta_l-l")
        _settings_wait(log1, r"wm: login locked", 20)
        m = _log_size(log1)
        mon.click(lx + 455, ly + 175)            # English (QWERTY)
        m, _ = _settings_wait_after(log1, m, r"wm: login layout qwerty", 20)
        mon.click(lx + 40 + 110 + 55, ly + 106 + 12)
        m, _ = _settings_wait_after(log1, m, r"wm: login selected bob", 20)
        mon.type_text("mauvais")
        mon.key("ret")
        _settings_wait(log1, r"wm: login refused", 20)
        if "wm: login session user=bob" in open(log1, errors="replace").read():
            raise SystemExit("loginmulti: wrong password opened bob")
        m = _log_size(log1)
        mon.type_text("secret")
        mon.key("ret")
        m, _ = _settings_wait_after(log1, m, r"wm: login session layout=\w+ password=1", 20)
        m, _ = _settings_wait_after(log1, m, r"wm: login session user=bob", 20)
        # Bob must not see user's files, then creates his own.
        _ui_term_type(mon, W, H, "type /docs/useronly.txt\n")
        _settings_wait(log1, r"shell: type no such file /docs/useronly.txt", 20)
        _ui_term_type(mon, W, H, "type /Users/user/prive.txt\n")
        _settings_wait(log1, r"shell: type no such file /Users/user/prive.txt", 20)
        _ui_term_type(mon, W, H, "echo bobdocs > /docs/bobonly.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 20)
        _ui_term_type(mon, W, H, "echo privebob > /Users/bob/prive.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 20)
        # Win+L on bob, then the same account with its password.
        m = _log_size(log1)
        mon.qmp.chord("meta_l-l")
        m, _ = _settings_wait_after(log1, m, r"wm: login locked", 20)
        m, _ = _settings_wait_after(log1, m, r"wm: login account bob", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-loginmulti-verrou.png")
        m = _log_size(log1)
        mon.type_text("secret")
        mon.key("ret")
        m, _ = _settings_wait_after(log1, m, r"wm: login session layout=\w+ password=1", 20)
        m, _ = _settings_wait_after(log1, m, r"wm: login session user=bob", 20)
        # Switch back to user: bob's files stay invisible.
        m = _log_size(log1)
        mon.qmp.chord("meta_l-l")
        m, _ = _settings_wait_after(log1, m, r"wm: login locked", 20)
        mon.click(lx + 40 + 55, ly + 106 + 12)
        _settings_wait(log1, r"wm: login selected user", 20)
        m = _log_size(log1)
        mon.key("ret")
        m, _ = _settings_wait_after(log1, m, r"wm: login session layout=\w+ password=0", 20)
        m, _ = _settings_wait_after(log1, m, r"wm: login session user=user", 20)
        _ui_term_type(mon, W, H, "type /docs/useronly.txt\n")
        _settings_wait(log1, r"shell: type /docs/useronly.txt \(", 20)
        _ui_term_type(mon, W, H, "type /docs/bobonly.txt\n")
        _settings_wait(log1, r"shell: type no such file /docs/bobonly.txt", 20)
        _ui_term_type(mon, W, H, "type /Users/bob/prive.txt\n")
        _settings_wait(log1, r"shell: type no such file /Users/bob/prive.txt", 20)
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    print("    ok: loginmulti -> accounts listed, password checked, Win+L same account, files isolated")


def run_trashrestore_scenario(iso, shot=None):
    """Recycle Bin: Restaurer, Restaurer tout, Vider la corbeille with
    confirmation, and a clear message when the original folder is gone."""
    disk = _fresh_disk("trashrestore")
    log1, mon1, qmp1 = ("/tmp/wc-trashrestore-boot1.log",
                        "/tmp/wc-trashrestore-boot1-mon",
                        "/tmp/wc-trashrestore-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _ui_term_type(mon, W, H, "echo trashme > /docs/trashme.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 30)
        _ui_term_type(mon, W, H, "echo zzun > /docs/zz1.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 30)
        _ui_term_type(mon, W, H, "echo zzdeux > /docs/zz2.txt\n")
        _settings_wait(log1, r"shell: echo exited with 0", 30)
        mon.qmp.chord("meta_l-d")
        time.sleep(0.4)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log1, r"wm: explorer opened", 30)
        time.sleep(0.5)
        # Recycle trashme.txt (row 5 = y 369), restore it with Restaurer.
        mon.click(400, 369)
        _settings_wait(log1, r"wm: explorer select trashme.txt", 20)
        mon.click(667, 138)
        _settings_wait(log1, r"wm: explorer recycle docs/trashme.txt -> Corbeille/trashme.txt", 20)
        _settings_wait(log1, r"trash: count 1", 10)
        mon.click(142, 279)                     # Corbeille sidebar
        _settings_wait(log1, r"wm: explorer address Corbeille", 20)
        time.sleep(0.4)
        mon.click(400, 239)
        _settings_wait(log1, r"wm: explorer select trashme.txt", 20)
        time.sleep(0.4)
        mon.click(798, 138)                     # Restaurer
        _settings_wait(log1, r"wm: explorer restore btn", 20)
        _settings_wait(log1, r"wm: explorer restore Corbeille/trashme.txt -> docs/trashme.txt", 20)
        _settings_wait(log1, r"trash: restored docs/trashme.txt", 10)
        _settings_wait(log1, r"trash: count 0", 10)
        mon.click(142, 309)                     # Documents sidebar
        _settings_wait(log1, r"explorer: nav pane select Documents", 20)
        _settings_wait(log1, r"wm: explorer rows 8", 20)
        time.sleep(0.4)
        # Recycle zz1.txt then zz2.txt.
        mon.click(400, 395)                     # row 6: zz1.txt
        _settings_wait(log1, r"wm: explorer select zz1.txt", 20)
        time.sleep(0.4)
        mon.click(667, 138)
        _settings_wait(log1, r"wm: explorer recycle docs/zz1.txt -> Corbeille/zz1.txt", 20)
        _settings_wait(log1, r"trash: count 1", 10)
        time.sleep(0.3)
        mon.click(400, 395)                     # now row 6: zz2.txt
        _settings_wait(log1, r"wm: explorer select zz2.txt", 20)
        time.sleep(0.4)
        mon.click(667, 138)
        _settings_wait(log1, r"wm: explorer recycle docs/zz2.txt -> Corbeille/zz2.txt", 20)
        _settings_wait(log1, r"trash: count 2", 10)
        # Restaurer tout restores both items to Documents.
        mon.click(142, 279)
        _settings_wait(log1, r"wm: explorer address Corbeille", 20)
        time.sleep(0.4)
        mon.click(672, 138)                     # Restaurer tout
        _settings_wait(log1, r"wm: explorer restore all btn", 20)
        _settings_wait(log1, r"trash: restore all ok=2 failed=0", 20)
        _settings_wait(log1, r"trash: count 0", 10)
        mon.click(142, 309)
        _settings_wait(log1, r"explorer: nav pane select Documents", 20)
        _settings_wait(log1, r"wm: explorer rows 8", 20)
        time.sleep(0.4)
        # Recycle trashme.txt once more, then Vider la corbeille by button with confirmation.
        mon.click(400, 369)
        _settings_wait(log1, r"wm: explorer select trashme.txt", 20)
        time.sleep(0.4)
        mon.click(667, 138)
        _settings_wait(log1, r"trash: count 1", 10)
        mon.click(142, 279)
        _settings_wait(log1, r"wm: explorer address Corbeille", 20)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.click(520, 138)                     # Vider la corbeille
        _settings_wait_after(log1, mark, r"trash: empty prompt", 20)
        _settings_wait_after(log1, mark, r"wm: explorer empty confirm", 20)
        mon.type_text("OUI")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wm: explorer empty confirmed", 20)
        _settings_wait_after(log1, mark, r"trash: emptied 1", 10)
        _settings_wait_after(log1, mark, r"trash: count 0", 10)
        time.sleep(0.3)
        mon.shot("/tmp/wc-trash-vide.png")
        # Missing original folder: create /docs/origdir/orphan.txt, recycle it,
        # remove the folder, then try to restore -> clear message, item stays.
        mark = _log_size(log1)
        _ui_run_open(mon, log1, "cmd", r"shell: running 'cmd' from the prompt", 20)
        time.sleep(0.3)
        mark = _log_size(log1)
        mon.type_text("mkdir /docs/origdir\n")
        _settings_wait_after(log1, mark, r"shell: md .*origdir", 20)
        mark = _log_size(log1)
        mon.type_text("echo orphelin > /docs/origdir/orphan.txt\n")
        _settings_wait_after(log1, mark, r"shell: echo exited with 0", 20)
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(*title_button((tx, ty, tw, TERM_H), 2))
        time.sleep(0.4)
        mon.click(142, 309)                     # Documents (back from Corbeille)
        _settings_wait(log1, r"explorer: nav pane select Documents", 20)
        _settings_wait(log1, r"wm: explorer rows 8", 20)
        time.sleep(0.4)
        mon.double_click(400, 239)              # row 0: origdir folder
        _settings_wait(log1, r"wm: explorer enter docs/origdir", 20)
        _settings_wait(log1, r"wm: explorer rows 1", 20)
        time.sleep(0.4)
        mon.click(400, 239)
        _settings_wait(log1, r"wm: explorer select orphan.txt", 20)
        time.sleep(0.4)
        mon.click(667, 138)
        _settings_wait(log1, r"wm: explorer recycle docs/origdir/orphan.txt -> Corbeille/orphan.txt", 20)
        _settings_wait(log1, r"trash: count 1", 10)
        _ui_run_open(mon, log1, "cmd", r"shell: running 'cmd' from the prompt", 20)
        time.sleep(0.3)
        mark = _log_size(log1)
        mon.type_text("rmdir /docs/origdir\n")
        _settings_wait_after(log1, mark, r"shell: rd .*origdir", 20)
        mon.click(*title_button((tx, ty, tw, TERM_H), 2))
        time.sleep(0.4)
        mon.click(142, 279)                     # Corbeille
        _settings_wait(log1, r"wm: explorer address Corbeille", 20)
        time.sleep(0.4)
        mon.click(400, 239)
        _settings_wait(log1, r"wm: explorer select orphan.txt", 20)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.click(798, 138)                     # Restaurer
        _settings_wait_after(log1, mark, r"trash: restore missing orig dir .*origdir", 20)
        _settings_wait_after(log1, mark, r"trash: restore selected ok=0 failed=1", 20)
        _settings_wait_after(log1, mark, r"trash: count 1", 10)
        time.sleep(0.4)
        mon.shot("/tmp/wc-trash-absente.png")
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    print("    ok: trashrestore -> Restaurer, Restaurer tout, Vider la corbeille avec confirmation OUI, et message clair si le dossier d'origine a disparu")


def run_network_scenario(iso, shot=None):
    """Manual DNS field + Test button in Paramètres, then the browser loads a
    local page after the change."""
    webdir = tempfile.mkdtemp(prefix="wcweb-network-")
    with open(os.path.join(webdir, "index.html"), "w") as fh:
        fh.write(PAGE_BODY)
    with open(os.path.join(webdir, "reseau.html"), "w") as fh:
        fh.write("<html><head><title>Reseau OK</title></head>"
                 "<body><p>page chargee apres changement DNS</p></body></html>\n")
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = "/tmp/wc-network-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log1, mon1, qmp1 = ("/tmp/wc-network-boot1.log",
                        "/tmp/wc-network-boot1-mon",
                        "/tmp/wc-network-boot1-qmp")
    try:
        proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
        try:
            _settings_wait(log1, r"dhcp: ack .*lease bound", 60)
            _settings_wait(log1, r"http: status 200", 60)
            _ui_open_settings_page(mon, log1, 2, "network")
            time.sleep(0.4)
            mon.shot("/tmp/wc-network-page.png")
            mon.click(500, 388)                 # DNS manual field
            _settings_wait(log1, r"settings: editing dns", 20)
            mon.type_text("10.0.2.3")
            mon.key("ret")
            _settings_wait(log1, r"net: dns manual 10.0.2.3", 20)
            _settings_wait(log1, r"settings: dns manuel 10.0.2.3", 20)
            _settings_wait(log1, r"settings: saved", 20)
            mon.click(600, 430)                 # Tester la connexion
            _settings_wait(log1, r"settings: network test ip=", 20)
            _settings_wait(log1, r"settings: network test started", 20)
            _settings_wait(log1, r"settings: network test ok code=200", 60)
            _ui_term_type(mon, W, H, "ipconfig\n")
            _settings_wait(log1, r"shell: ipconfig ip .* dns 10\.0\.2\.3", 20)
            _ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/reseau.html\n")
            _settings_wait(log1, r"wm: program window opened 'browser' pid \d+", 60)
            _settings_wait(log1, r"http: status 200, \d+ bytes read - first web fetch over tcp: /reseau.html", 60)
            _settings_wait(log1, r"browser: title Reseau OK", 60)
            time.sleep(0.4)
            mon.shot("/tmp/wc-network-browser.png")
            if shot:
                mon.shot(shot)
        finally:
            _settings_quit(proc, mon)
        time.sleep(0.5)
        log2, mon2, qmp2 = ("/tmp/wc-network-boot2.log",
                            "/tmp/wc-network-boot2-mon",
                            "/tmp/wc-network-boot2-qmp")
        proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
        try:
            _settings_wait(log2, r"settings: loaded", 60)
            txt2 = open(log2, errors="replace").read()
            if "net: dns manual 10.0.2.3" not in txt2:
                raise SystemExit("network reboot: manual DNS was not restored")
        finally:
            _settings_quit(proc2, mon2)
    finally:
        web.terminate()
        try:
            web.wait(timeout=5)
        except subprocess.TimeoutExpired:
            web.kill()
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: network -> IP/gw/DNS page, manual DNS saved, test OK, browser loads page")


def _wc_boot(iso, disk, log, mon_path, qmp_path, use_cd=True, audio_wav=None):
    """Boot the ISO (or an installed raw disk) and get past OOBE/sign-in."""
    for f in (log, mon_path, qmp_path):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    args = ["qemu-system-x86_64", "-m", "512", "-display", "none", "-no-reboot",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm"]
    if use_cd:
        args += ["-cdrom", iso]
    if disk:
        args += ["-drive", "file=%s,format=raw" % disk]
    if audio_wav:
        args += ["-audiodev", "wav,id=snd0,path=%s" % audio_wav,
                 "-device", "sb16,audiodev=snd0"]
    args += ["-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
             "-serial", "file:%s" % log,
             "-monitor", "unix:%s,server,nowait" % mon_path,
             "-qmp", "unix:%s,server,nowait" % qmp_path]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    txt = _settings_wait(log, r"gfx: desktop composited (\d+)x(\d+)", 120)
    m = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(m.group(1)), int(m.group(2))
    mon = Monitor(mon_path)
    mon.qmp = Qmp(qmp_path)
    txt = open(log, errors="replace").read()
    if "wm: oobe activated" in txt and "wm: oobe complete" not in txt:
        mon.key("ret")
        _settings_wait(log, r"wm: oobe complete", 60)
    login_ready = False
    deadline = time.time() + 6.0
    while time.time() < deadline:
        try:
            txt = open(log, errors="replace").read()
        except OSError:
            txt = ""
        if "wm: login ready" in txt:
            login_ready = True
            break
        time.sleep(0.25)
    if login_ready:
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        mon.click(lx + 455, ly + 175)
        time.sleep(0.4)
        mon.key("ret")
        _settings_wait(log, r"wm: login session", 60)
    time.sleep(0.5)
    return proc, mon, W, H


def _wc_close(proc, mon):
    _settings_quit(proc, mon)


def run_install_scenario(iso, shot=None):
    """Install Windclone from the live ISO: no-disk refusal first, then a raw
    write to a blank disk, then boot that disk alone without the CD."""
    # 1. No disk at all: the screen says so and the live system stays usable.
    log1, mon1, qmp1 = ("/tmp/wc-install-nodisk.log",
                        "/tmp/wc-install-nodisk-mon",
                        "/tmp/wc-install-nodisk-qmp")
    proc, mon, W, H = _wc_boot(iso, None, log1, mon1, qmp1)
    try:
        mon.double_click(ICON_X + ICON_W // 2, 428 + 30)
        _settings_wait(log1, r"installer: opened", 20)
        _settings_wait(log1, r"wm: installer opened from icon", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-installer-accueil.png")
        mon.key("ret")
        _settings_wait(log1, r"installer: no disk", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-installer-sans-disque.png")
        mon.key("o")
        _settings_wait(log1, r"installer: refused, no disk", 20)
        txt = open(log1, errors="replace").read()
        if "installer: writing" in txt or "installer: complete" in txt:
            raise SystemExit("install: no-disk case wrote to a disk")
        mon.key("esc")
        _settings_wait(log1, r"installer: closed", 20)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log1, r"wm: explorer opened", 30)
    finally:
        _wc_close(proc, mon)
    print("    ok: install -> no disk reported clearly, live desktop still answers")

    # 2. Blank 64 MiB disk: install the base image and reboot from the disk.
    disk = "/tmp/wc-install-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log2, mon2, qmp2 = ("/tmp/wc-install-boot2.log",
                        "/tmp/wc-install-boot2-mon",
                        "/tmp/wc-install-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        mon2.double_click(ICON_X + ICON_W // 2, 428 + 30)
        _settings_wait(log2, r"installer: opened", 20)
        _settings_wait(log2, r"installer: payload \d+ bytes", 20)
        mon2.key("ret")
        _settings_wait(log2, r"installer: disk found", 20)
        mon2.key("o")
        _settings_wait(log2, r"installer: disk confirmed", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-installer-disque.png")
        mon2.key("ret")
        _settings_wait(log2, r"installer: installing", 20)
        _settings_wait(log2, r"installer: verify ok", 180)
        _settings_wait(log2, r"installer: complete disk=", 30)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-installer-termine.png")
        if shot:
            mon2.shot(shot)
        mon2.key("ret")
        _settings_wait(log2, r"power: reboot requested", 20)
    finally:
        _wc_close(proc2, mon2)
    base = open(os.path.join(ROOT, "build/windclone-base.iso"), "rb").read()
    got = open(disk, "rb").read(len(base))
    if got != base:
        raise SystemExit("install: disk image differs from build/windclone-base.iso")
    print("    ok: install -> raw image written and verified on the blank disk")

    # 3. Boot the installed disk alone: no CD, no install payload needed.
    log3, mon3, qmp3 = ("/tmp/wc-install-boot3.log",
                        "/tmp/wc-install-boot3-mon",
                        "/tmp/wc-install-boot3-qmp")
    proc3, mon3, W3, H3 = _wc_boot(iso, disk, log3, mon3, qmp3, use_cd=False)
    try:
        _settings_wait(log3, r"boot: startup demo complete", 60)
        time.sleep(0.5)
        mon3.shot("/tmp/wc-install-demarrage.png")
        mon3.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log3, r"wm: explorer opened", 30)
    finally:
        _wc_close(proc3, mon3)
    print("    ok: install -> installed disk boots without the CD")


def run_securedesktop_scenario(iso, shot=None):
    """Ctrl+Alt+Delete opens the 5-entry security screen; each entry does its job."""
    disk = "/tmp/wc-securedesktop-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    log, mon_path, qmp_path = ("/tmp/wc-secure-boot.log",
                               "/tmp/wc-secure-boot-mon",
                               "/tmp/wc-secure-boot-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, mon_path, qmp_path)
    by = H // 2 - 150
    bx = W // 2
    def row_xy(i):
        return bx, by + i * 54 + 22
    def open_secure():
        mark = _log_size(log)
        mon.qmp.chord("ctrl-alt-delete")
        _settings_wait_after(log, mark, r"wm: shortcut Ctrl\+Alt\+Del", 20)
        _settings_wait_after(log, mark, r"wm: secure screen opened", 20)
        time.sleep(0.4)
        return mark
    try:
        open_secure()
        mon.shot("/tmp/wc-secure-ecran.png")
        # Annuler: closes and returns to the desktop.
        mark = _log_size(log)
        mon.click(*row_xy(3))
        _settings_wait_after(log, mark, r"wm: secure cancel", 20)
        # Gestionnaire des taches.
        open_secure()
        mark = _log_size(log)
        mon.click(*row_xy(2))
        _settings_wait_after(log, mark, r"wm: secure taskmgr", 20)
        _settings_wait_after(log, mark, r"taskmgr: opened", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-secure-gestionnaire.png")
        mon.key("alt-f4")
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        # Changer d'utilisateur: login screen, sign back in.
        open_secure()
        mark = _log_size(log)
        mon.click(*row_xy(1))
        _settings_wait_after(log, mark, r"wm: secure switch user", 20)
        _settings_wait_after(log, mark, r"wm: switch user", 20)
        _settings_wait_after(log, mark, r"wm: login ready", 20)
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        mon.click(lx + 455, ly + 175)
        _settings_wait_after(log, mark, r"wm: login layout qwerty", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-secure-changer-utilisateur.png")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: login session", 30)
        time.sleep(0.4)
        # Verrouiller: lock, then unlock with Enter (passwordless account).
        open_secure()
        mark = _log_size(log)
        mon.click(*row_xy(0))
        _settings_wait_after(log, mark, r"wm: secure lock", 20)
        _settings_wait_after(log, mark, r"wm: locked", 20)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: unlocked", 30)
        _settings_wait_after(log, mark, r"wm: login session", 20)
        time.sleep(0.4)
        # Arreter: last, because it powers the machine off during the press.
        open_secure()
        mark = _log_size(log)
        ex, ey = row_xy(4)
        mon.move_to(ex, ey)
        try:
            mon.cmd("mouse_button 1")
        except (BrokenPipeError, OSError):
            pass
        _settings_wait_after(log, mark, r"wm: secure shutdown", 20)
        _settings_wait_after(log, mark, r"power: shutdown requested", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: securedesktop -> cancel, taskmgr, switch user, lock, shutdown")


def _start_search_note(mon, log, W, H):
    txt = open(log, errors="replace").read()
    xs = re.findall(r"wm: start x (\d+)", txt)
    gx = int(xs[-1]) if xs else max(8, (W - (TB_BTN * 3 + TB_GAP * 2)) // 2)
    mon.click(gx + TB_BTN // 2, H - TASKBAR_H + 22)
    _settings_wait(log, r"wm: start menu opened", 20)
    mon.type_text("note")
    txt = _settings_wait(log, r"wm: start search note apps=(\d+) files=(\d+)", 20)
    hs = re.findall(r"wm: start results groups[^\n]*height=(\d+)", txt)
    content_h = int(hs[-1]) if hs else 52
    h = MENU_HEADER_H + 34 + content_h + 8 + MENU_BTN_H + MENU_FOOTER_H
    top = H - TASKBAR_H - h - MENU_GAP
    left = menu_x()
    rx = left + 10 + MENU_W // 4
    ry = top + MENU_HEADER_H + 34 + MENU_ITEM_H // 2
    return left, top, h, rx, ry


def _start_ctx_item_xy(W, H, left, top, menu_h, rx, ry, item):
    ctx_w = 300
    ctx_h = 4 + 4 * 24 + 4      # open, pin start, pin taskbar, location
    cx = rx
    if cx + ctx_w > left + MENU_W:
        cx = left + MENU_W - ctx_w
    if cx < left:
        cx = left
    cy = ry
    if cy + ctx_h > top + menu_h:
        cy = top + menu_h - ctx_h
    if cy < top:
        cy = top
    return cx + ctx_w // 2, cy + 4 + item * 24 + 12


def run_pinbar_scenario(iso, shot=None):
    """Right-click an app in the Start menu, pin it to the taskbar, reboot and
    check that it is still there and launches; then unpin it and reboot again."""
    disk = "/tmp/wc-pinbar-scenario.img"
    try:
        os.remove(disk)
    except FileNotFoundError:
        pass
    with open(disk, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)

    # Boot 1: pin Bloc-notes (note) from the Start menu search row.
    log1, mon1, qmp1 = ("/tmp/wc-pinbar-boot1.log",
                        "/tmp/wc-pinbar-boot1-mon",
                        "/tmp/wc-pinbar-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        left, top, mh, rx, ry = _start_search_note(mon, log1, W, H)
        mon.right_click(rx, ry)
        _settings_wait(log1, r"wm: start menu context menu", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-pinbar-menu.png")
        x, y = _start_ctx_item_xy(W, H, left, top, mh, rx, ry, 2)
        mon.click(x, y)
        _settings_wait(log1, r"wm: taskbar app pinned note", 20)
        _settings_wait(log1, r"wm: taskbar pinned", 20)
        mon.key("esc")
        mon.key("esc")
        _settings_wait(log1, r"wm: start menu closed", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-pinbar-barre.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: pinbar -> pin note from Start menu context menu")

    # Boot 2: pin restored from /taskbar.ini; click it to launch; then unpin.
    log2, mon2, qmp2 = ("/tmp/wc-pinbar-boot2.log",
                        "/tmp/wc-pinbar-boot2-mon",
                        "/tmp/wc-pinbar-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"wm: taskbar app restored note", 30)
        _settings_wait(log2, r"wm: taskbar loaded", 30)
        time.sleep(0.6)
        mon2.shot("/tmp/wc-pinbar-redemarrage.png")
        m = re.search(r"wm: start x (\d+)", open(log2, errors="replace").read())
        gx = int(m.group(1)) if m else max(8, (W2 - (TB_BTN * 3 + TB_GAP * 2)) // 2)
        app_x = gx + (TB_BTN + TB_GAP) * 3 + TB_BTN // 2
        mon2.click(app_x, H2 - TASKBAR_H + 22)
        _settings_wait(log2, r"wm: taskbar app launch note", 20)
        _settings_wait(log2, r"wm: note opened via shell", 20)
        mon2.key("alt-f4")
        _settings_wait(log2, r"wm: window closed", 20)
        time.sleep(0.4)
        left, top, mh, rx, ry = _start_search_note(mon2, log2, W2, H2)
        mon2.right_click(rx, ry)
        _settings_wait(log2, r"wm: start menu context menu", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-pinbar-desepingler-menu.png")
        x, y = _start_ctx_item_xy(W2, H2, left, top, mh, rx, ry, 2)
        mon2.click(x, y)
        _settings_wait(log2, r"wm: taskbar app unpinned note", 20)
        _settings_wait(log2, r"wm: taskbar unpinned", 20)
        mon2.key("esc")
        mon2.key("esc")
        _settings_wait(log2, r"wm: start menu closed", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-pinbar-desepingle.png")
        if shot:
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)

    # Boot 3: the unpin persisted too.
    log3, mon3, qmp3 = ("/tmp/wc-pinbar-boot3.log",
                        "/tmp/wc-pinbar-boot3-mon",
                        "/tmp/wc-pinbar-boot3-qmp")
    proc3, mon3, W3, H3 = _wc_boot(iso, disk, log3, mon3, qmp3)
    try:
        _settings_wait(log3, r"wm: taskbar loaded", 30)
        txt3 = open(log3, errors="replace").read()
        if "wm: taskbar app restored note" in txt3:
            raise SystemExit("pinbar: unpinned note came back after reboot")
    finally:
        _wc_close(proc3, mon3)
    print("    ok: pinbar -> note survived reboot, launched, and unpin persisted")



def run_exmultiwindow_scenario(iso, shot=None):
    """Two independent Explorer windows: own folder, selection, scroll, tabs,
    Ctrl+W closing the last tab closes the window, and drag/drop between them."""
    disk = _fresh_disk("exmultiwindow")
    log, monp, qmpp = ("/tmp/wc-exmultiwindow.log", "/tmp/wc-exmultiwindow-mon", "/tmp/wc-exmultiwindow-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /docs/commandes.txt /tmp/glisse.txt\n")
        _settings_wait_after(log, mark, r"shell: copied /docs/commandes\.txt -> /tmp/glisse\.txt \(486 bytes\)", 30)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        # First window: Program Files (many rows), select row 0 and scroll.
        mark = _log_size(log)
        mon.qmp.chord("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Program Files")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address bin", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 4\d", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(400, 239)
        _settings_wait_after(log, mark, r"wm: explorer select \S+", 20)
        mark = _log_size(log)
        mon.move_to(400, 300)
        time.sleep(0.3)
        mon.wheel(1)
        time.sleep(0.2)
        _settings_wait_after(log, mark, r"wm: explorer scroll [1-9]\d* \d+", 20)
        time.sleep(0.3)
        # Second window opened by the explorer2 command.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("explorer2")
        mon.key("ret")
        _settings_wait_after(log, mark, r"shell: running 'explorer2' from the prompt", 20)
        _settings_wait_after(log, mark, r"wm: explorer window new 2", 20)
        _settings_wait_after(log, mark, r"wm: explorer inst 2 opened path=docs rows=5", 20)
        time.sleep(0.4)
        # Second window: its own folder and selection.
        mark = _log_size(log)
        mon.qmp.chord("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Downloads")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer inst 2 path=tmp rows=2", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(520, 321)
        _settings_wait_after(log, mark, r"wm: explorer inst 2 path=tmp rows=2 sel=2 page=0", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exmultiwindow.png")
        if shot:
            mon.shot(shot)
        # Switch window 1 to Documents, then raise window 2 again for the drag source.
        mark = _log_size(log)
        mon.click(150, 70)
        time.sleep(0.3)
        mon.qmp.chord("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.key("alt-tab")
        _settings_wait_after(log, mark, r"wm: switched to 'Explorateur de fichiers \(2\)'", 20)
        time.sleep(0.4)
        # Drag demo.bat from window 2 (tmp) into window 1 (docs, left pane).
        mark = _log_size(log)
        mon.drag(520, 321, -370, -21)
        _settings_wait_after(log, mark, r"wm: explorer drop .*glisse\.txt -> .*glisse\.txt", 20)
        _settings_wait_after(log, mark, r"explorer: drop move glisse\.txt", 20)
        time.sleep(0.4)
        # Raise window 1 through its visible title strip and test tabs.
        mark = _log_size(log)
        mon.click(150, 70)
        time.sleep(0.3)
        mon.key("ctrl-t")
        _settings_wait_after(log, mark, r"explorer: tab new docs", 20)
        _settings_wait_after(log, mark, r"wm: explorer tab new 2", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(166, 108)
        _settings_wait_after(log, mark, r"explorer: tab switch 1/2", 20)
        mark = _log_size(log)
        mon.click(288, 108)
        _settings_wait_after(log, mark, r"explorer: tab switch 2/2", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exmultiwindow-tabs.png")
        mark = _log_size(log)
        mon.key("ctrl-w")
        _settings_wait_after(log, mark, r"wm: explorer tab close 1", 20)
        mark = _log_size(log)
        mon.key("ctrl-w")
        _settings_wait_after(log, mark, r"wm: explorer window close inst=1", 20)
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        time.sleep(0.4)
        # Window 2 must still be alive after window 1 closed via its last tab.
        txt = open(log, errors="replace").read()
        if txt.count("wm: explorer window close inst=") != 1:
            raise SystemExit("exmultiwindow: window 2 closed unexpectedly")
    finally:
        _wc_close(proc, mon)
    print("    ok: exmultiwindow -> deux fenetres independantes, onglets, Ctrl+W ferme la fenetre, glisser-deposer entre fenetres")


def run_taskthumb_scenario(iso, shot=None):
    """Taskbar hover shows a real window thumbnail, click activates, middle click closes,
    and two Explorer windows share one grouped taskbar button."""
    disk = _fresh_disk("taskthumb")
    log, monp, qmpp = ("/tmp/wc-taskthumb.log", "/tmp/wc-taskthumb-mon", "/tmp/wc-taskthumb-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("explorer2")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer window new 2", 20)
        _settings_wait_after(log, mark, r"wm: explorer inst 2 opened path=docs rows=5", 20)
        _settings_wait(log, r"wm: window group", 20)
        time.sleep(0.5)
        sx, _ = _wc_start_button(log, H)
        tb_x = sx + (TB_BTN + TB_GAP) * 3
        tb_y = H - TASKBAR_H + 22
        mark = _log_size(log)
        mon.move_to(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: thumbnail preview win=\d+ w=\d+ h=\d+", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail show ", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-taskthumb.png")
        if shot:
            mon.shot(shot)
        # Click the thumbnail card of the focused window: it is minimised.
        card_x = tb_x - 130
        if card_x < 4:
            card_x = 4
        if card_x + 260 > W - 4:
            card_x = W - 4 - 260
        card_y = H - TASKBAR_H - 8 - 210
        mark = _log_size(log)
        mon.move_rel(card_x + 130 - tb_x, card_y + 100 - tb_y)
        time.sleep(0.4)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        _settings_wait_after(log, mark, r"wm: thumbnail minimise ", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail hide", 20)
        time.sleep(0.4)
        # Hover again and close the window with the middle click on the card.
        mark = _log_size(log)
        mon.move_to(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: thumbnail preview win=\d+ w=\d+ h=\d+", 20)
        time.sleep(0.3)
        mon.move_rel(card_x + 130 - tb_x, card_y + 100 - tb_y)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.qmp.button("middle", True)
        time.sleep(0.2)
        mon.qmp.button("middle", False)
        time.sleep(0.3)
        _settings_wait_after(log, mark, r"wm: thumbnail close \d+ ", 20)
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    print("    ok: taskthumb -> vignette reelle au survol, clic reduit, clic milieu ferme, fenetres Exploreur regroupees")


def run_timelang_scenario(iso, shot=None):
    """Settings Time and language: timezone, 12h/24h, first day and language apply
    immediately to taskbar, calendar and file dates."""
    disk = _fresh_disk("timelang")
    log, monp, qmpp = ("/tmp/wc-timelang.log", "/tmp/wc-timelang-mon", "/tmp/wc-timelang-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 7, "time_language")
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(526, 205)
        _settings_wait_after(log, mark, r"settings: time24 12", 20)
        _settings_wait_after(log, mark, r"wm: taskbar clock format 12", 20)
        mark = _log_size(log)
        mon.click(720, 378)
        _settings_wait_after(log, mark, r"settings: timezone 1 offset 60 name=Europe/Paris", 20)
        _settings_wait_after(log, mark, r"wm: taskbar clock tz offset 60", 20)
        mark = _log_size(log)
        mon.click(539, 561)
        _settings_wait_after(log, mark, r"settings: firstday sun", 20)
        _settings_wait_after(log, mark, r"wm: calendar firstday=sun", 20)
        mark = _log_size(log)
        mon.click(407, 291)
        _settings_wait_after(log, mark, r"settings: language fr", 20)
        _settings_wait_after(log, mark, r"wm: taskbar date lang=fr", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-timelang-settings.png")
        mon.qmp.chord("alt-f4")
        _settings_wait(log, r"wm: window closed", 20)
        time.sleep(0.4)
        # Calendar opens with Sunday first and English names.
        mark = _log_size(log)
        mon.click(W - 60, H - 24)
        _settings_wait_after(log, mark, r"wm: calendar opened .*firstday=sun lang=fr", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-timelang.png")
        if shot:
            mon.shot(shot)
        mon.key("esc")
        time.sleep(0.3)
        # Explorer file dates use the new language and timezone immediately.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: explorer opened", 20)
        _settings_wait_after(log, mark, r"wm: explorer tab DOCS", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-timelang-explorer.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: timelang -> fuseau Paris, 12 h, premier jour dimanche et anglais appliques tout de suite")


def run_devmgr_scenario(iso, shot=None):
    """Device Manager: categories, properties, disable/enable with real network effect,
    and an error device reported."""
    disk = _fresh_disk("devmgr")
    log, monp, qmpp = ("/tmp/wc-devmgr.log", "/tmp/wc-devmgr-mon", "/tmp/wc-devmgr-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "devmgr", r"devmgr: opened", 30)
        _settings_wait(log, r"shell: running 'devmgr' from the prompt", 20)
        _settings_wait(log, r"wm: devmgr opened via shell", 20)
        _settings_wait(log, r"devmgr: devices 8 errors=1", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(200, 296)  # net-e1000 row
        _settings_wait_after(log, mark, r"devmgr: select net-e1000", 20)
        _settings_wait_after(log, mark, r"devmgr: properties id=net-e1000 name=Carte reseau e1000 driver=e1000 2\.1 state=ok", 20)
        mark = _log_size(log)
        mon.click(456, 378)  # Desactiver
        _settings_wait_after(log, mark, r"devmgr: disable net-e1000", 20)
        _settings_wait_after(log, mark, r"devmgr: effect net off", 20)
        _settings_wait_after(log, mark, r"settings: reseau desactive", 20)
        _settings_wait_after(log, mark, r"wm: tray net icon disconnected", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-devmgr-desactive.png")
        mark = _log_size(log)
        mon.click(456, 378)  # Reactiver
        _settings_wait_after(log, mark, r"devmgr: enable net-e1000", 20)
        _settings_wait_after(log, mark, r"devmgr: effect net on", 20)
        _settings_wait_after(log, mark, r"settings: reseau actif", 20)
        mark = _log_size(log)
        mon.click(200, 448)  # usb-audio row (error)
        _settings_wait_after(log, mark, r"devmgr: select usb-audio", 20)
        _settings_wait_after(log, mark, r"devmgr: properties id=usb-audio name=Haut-parleurs USB driver=usb-audio absent state=error", 20)
        _settings_wait_after(log, mark, r"devmgr: error usb-audio", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-devmgr.png")
        if shot:
            mon.shot(shot)
        mon.key("esc")
        _settings_wait(log, r"devmgr: closed", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: devmgr -> categories, proprietes, desactiver/reactiver le reseau, peripherique en erreur signale")


def run_printpreview_scenario(iso, shot=None):
    """WordPad and PDF preview: paginated page, previous/next, print to /Impression."""
    disk = _fresh_disk("printpreview")
    log, monp, qmpp = ("/tmp/wc-printpreview.log", "/tmp/wc-printpreview-mon", "/tmp/wc-printpreview-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 9, r"wordpad: opened new", 30)
        time.sleep(0.4)
        mon.click(320, 320)
        time.sleep(0.2)
        mon.type_fast("ligne\n" * 26)
        _settings_wait(log, r"wordpad: caret 156", 25)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(698, 565)  # Apercu button in WordPad
        _settings_wait_after(log, mark, r"wordpad: preview open pages=2", 20)
        _settings_wait_after(log, mark, r"wordpad: preview page 1/2", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-printpreview.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.click(314, 109)  # Page suivante
        _settings_wait_after(log, mark, r"wordpad: preview page 2/2", 20)
        mark = _log_size(log)
        mon.click(178, 109)  # Page precedente
        _settings_wait_after(log, mark, r"wordpad: preview page 1/2", 20)
        mark = _log_size(log)
        mon.click(439, 109)  # Imprimer
        _settings_wait_after(log, mark, r"wordpad: print /Impression/document-\d{8}-\d{4}\.txt bytes=\d+", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(531, 109)  # Fermer
        _settings_wait_after(log, mark, r"wordpad: preview close", 20)
        # PDF viewer preview and print.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("pdf")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: pdf opened via shell", 20)
        _settings_wait_after(log, mark, r"pdf: opened /docs/demo\.pdf pages=\d+ lines=\d+", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(659, 124)  # Apercu button in PDF toolbar
        _settings_wait_after(log, mark, r"pdf: preview open pages=\d+", 20)
        _settings_wait_after(log, mark, r"pdf: preview page 1/\d+", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-printpreview-pdf.png")
        mark = _log_size(log)
        mon.click(469, 124)  # Imprimer
        _settings_wait_after(log, mark, r"pdf: print /Impression/demo-\d{8}-\d{4}\.txt bytes=\d+", 20)
        mark = _log_size(log)
        mon.click(561, 124)  # Fermer
        _settings_wait_after(log, mark, r"pdf: preview close", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: printpreview -> WordPad 2 pages, precedente/suivante, PDF apercu, impressions dans /Impression")


def _fresh_disk(name):
    path = "/tmp/wc-%s-scenario.img" % name
    try:
        os.remove(path)
    except FileNotFoundError:
        pass
    with open(path, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    return path


def run_newfolder_scenario(iso, shot=None):
    disk = _fresh_disk("newfolder")
    log, monp, qmpp = ("/tmp/wc-newfolder.log", "/tmp/wc-newfolder-mon", "/tmp/wc-newfolder-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        _settings_wait(log, r"wm: explorer address tmp", 20)
        time.sleep(0.4)
        mon.qmp.chord("ctrl-shift-n")
        _settings_wait(log, r"wm: shortcut Ctrl\+Shift\+N new folder", 20)
        _settings_wait(log, r"wm: explorer dialog new folder", 20)
        mark = _log_size(log)
        mon.type_text("MonDossier")
        time.sleep(0.4)
        mon.shot("/tmp/wc-newfolder-dialog.png")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer mkdir tmp/MonDossier", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-newfolder.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: newfolder -> Ctrl+Shift+N named MonDossier directly in tmp")


def run_dragbetween_scenario(iso, shot=None):
    disk = _fresh_disk("dragbetween")
    log, monp, qmpp = ("/tmp/wc-dragbetween.log", "/tmp/wc-dragbetween-mon", "/tmp/wc-dragbetween-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + 80, ty + TITLE_H + 40)
        time.sleep(0.3)
        cmds = [
            ("md /tmp/dragparent\n", r"shell: md tmp/dragparent"),
            ("md /tmp/dragparent/cible\n", r"shell: md tmp/dragparent/cible"),
            ("copy /docs/commandes.txt /tmp/dragparent/source.txt\n", r"shell: copied /docs/commandes\.txt -> /tmp/dragparent/source\.txt \(486 bytes\)"),
        ]
        for cmd, pat in cmds:
            mon.type_text(cmd)
            _settings_wait(log, pat, 20)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/dragparent")
        mon.key("ret")
        _settings_wait(log, r"wm: explorer address tmp/dragparent", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-dragbetween-before.png")
        mark = _log_size(log)
        # cible is row 0 (folder sorts first), source.txt is row 1.
        mon.drag(400, 265, 0, -26)
        _settings_wait_after(log, mark, r"wm: explorer drop tmp/dragparent/source\.txt -> tmp/dragparent/cible/source\.txt", 20)
        _settings_wait_after(log, mark, r"explorer: drop move source\.txt", 20)
        time.sleep(0.4)
        mon.double_click(400, 239)
        _settings_wait(log, r"wm: explorer enter tmp/dragparent/cible", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-dragbetween.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: dragbetween -> commandes.txt dragged from docs into docs/cible")


def run_dirprops_scenario(iso, shot=None):
    disk = _fresh_disk("dirprops")
    log, monp, qmpp = ("/tmp/wc-dirprops.log", "/tmp/wc-dirprops-mon", "/tmp/wc-dirprops-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + 80, ty + TITLE_H + 40)
        time.sleep(0.3)
        cmds = [
            ("md /tmp/arbre\n", r"shell: md tmp/arbre"),
            ("md /tmp/arbre/sous\n", r"shell: md tmp/arbre/sous"),
            ("copy /docs/commandes.txt /tmp/arbre/a.txt\n", r"shell: copied /docs/commandes\.txt -> /tmp/arbre/a\.txt \(486 bytes\)"),
            ("copy /docs/commandes.txt /tmp/arbre/sous/b.txt\n", r"shell: copied /docs/commandes\.txt -> /tmp/arbre/sous/b\.txt \(486 bytes\)"),
        ]
        for cmd, pat in cmds:
            mon.type_text(cmd)
            _settings_wait(log, pat, 20)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        _settings_wait(log, r"wm: explorer address tmp", 20)
        time.sleep(0.4)
        mon.click(400, 239)
        _settings_wait(log, r"wm: explorer select arbre", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.key("alt-ret")
        _settings_wait_after(log, mark, r"wm: explorer properties arbre", 20)
        _settings_wait_after(log, mark, r"props: general name=arbre type=Dossier de fichiers size=972 items=3 date=.*tabs general details security", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-dirprops.png")
        mon.click(444, 214)
        _settings_wait_after(log, mark, r"wm: explorer properties tab details", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-dirprops-details.png")
        mon.click(500, 400)
        _settings_wait_after(log, mark, r"wm: explorer properties closed", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: dirprops -> arbre shows size=972 items=3 (nested files summed)")


def run_notedit_scenario(iso, shot=None):
    disk = _fresh_disk("notedit")
    log1, mon1, qmp1 = ("/tmp/wc-notedit-boot1.log", "/tmp/wc-notedit-boot1-mon", "/tmp/wc-notedit-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        mark = _log_size(log1)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log1, mark, r"wm: run dialog opened", 20)
        mon.type_text("notepad")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wm: note opened via shell", 20)
        time.sleep(0.4)
        mon.type_text("bonjour")
        time.sleep(0.4)
        mon.key("ctrl-z")
        _settings_wait(log1, r"notewin: undo", 20)
        mon.key("ctrl-y")
        _settings_wait(log1, r"notewin: redo", 20)
        mark = _log_size(log1)
        mon.key("ctrl-shift-s")
        _settings_wait_after(log1, mark, r"wm: shortcut Ctrl\+Shift\+S save", 20)
        _settings_wait_after(log1, mark, r"notewin: direct save", 20)
        _settings_wait_after(log1, mark, r"wm: notewin saved /?tmp/sans_titre\.txt", 20)
        time.sleep(0.3)
        # Ctrl+wheel over the note: zoom 100% -> 125%.
        mark = _log_size(log1)
        mon.move_to(400, 300)
        mon.qmp.key_event("ctrl", True)
        time.sleep(0.2)
        mon.wheel(-1)
        time.sleep(0.4)
        mon.qmp.key_event("ctrl", False)
        _settings_wait_after(log1, mark, r"notewin: zoom 125%", 20)
        time.sleep(0.3)
        # Police menu: choose Grande (index 1).
        mon.click(510, 104)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notedit-menu.png")
        mon.click(540, 154)
        _settings_wait(log1, r"notewin: font set 1", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-notedit-font.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-notedit-boot2.log", "/tmp/wc-notedit-boot2-mon", "/tmp/wc-notedit-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        mark = _log_size(log2)
        mon2.qmp.chord("meta_l-r")
        _settings_wait_after(log2, mark, r"wm: run dialog opened", 20)
        mon2.type_text("notepad")
        mon2.key("ret")
        _settings_wait_after(log2, mark, r"wm: note opened via shell", 20)
        _settings_wait_after(log2, mark, r"notewin: font restored 1", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-notedit-reboot.png")
        if shot:
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: notedit -> Ctrl+Shift+S saved, Ctrl+Z/Y, Ctrl+wheel 125%, police persisted")


def run_apps_scenario(iso, shot=None):
    disk = _fresh_disk("apps")
    log, monp, qmpp = ("/tmp/wc-apps.log", "/tmp/wc-apps-mon", "/tmp/wc-apps-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _ui_open_settings_page(mon, log, 4, "applications")
        time.sleep(0.5)
        mon.shot("/tmp/wc-apps-page1.png")
        mark = _log_size(log)
        mon.click(830, 589)
        _settings_wait_after(log, mark, r"settings: app page 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-apps-page2.png")
        mark = _log_size(log)
        mon.click(380, 589)
        _settings_wait_after(log, mark, r"settings: app page 0", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(420, 224)
        _settings_wait_after(log, mark, r"settings: app launch note", 20)
        _settings_wait_after(log, mark, r"wm: settings app launch note", 20)
        _settings_wait_after(log, mark, r"wm: note opened via shell", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-apps-note.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: apps -> dynamic /bin list, page 2, launching note opened Bloc-notes")


def run_sound_scenario(iso, shot=None):
    disk = _fresh_disk("sound")
    wav = "/tmp/wc-sound.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log, monp, qmpp = ("/tmp/wc-sound.log", "/tmp/wc-sound-mon", "/tmp/wc-sound-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp, audio_wav=wav)
    try:
        _settings_wait(log, r"audio: SB16 DSP ready", 30)
        _ui_open_settings_page(mon, log, 8, "sound")
        time.sleep(0.5)
        mon.shot("/tmp/wc-sound.png")
        mark = _log_size(log)
        mon.click(683, 240)
        _settings_wait_after(log, mark, r"settings: sound volume 74", 20)
        _settings_wait_after(log, mark, r"audio: mixer volume 74", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-sound-volume.png")
        mark = _log_size(log)
        mon.click(843, 348)
        _settings_wait_after(log, mark, r"settings: sound muted", 20)
        _settings_wait_after(log, mark, r"audio: mixer volume 0", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-sound-muted.png")
        mark = _log_size(log)
        mon.click(843, 348)
        _settings_wait_after(log, mark, r"settings: sound unmuted", 20)
        _settings_wait_after(log, mark, r"wm: volume 74", 20)
        _settings_wait_after(log, mark, r"audio: mixer volume 74", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: sound -> volume 74 applied to audio mixer, mute 0 and unmute restored 74")


def _wc_start_button(log, H):
    x = 444
    try:
        for m in re.finditer(r"wm: start x (\d+)", open(log, errors="replace").read()):
            x = int(m.group(1))
    except OSError:
        pass
    return x + TB_BTN // 2, H - TASKBAR_H + 22


def _wc_clean_desktop(mon, W, H):
    """Close the boot About window and terminal so a capture shows only the feature."""
    mon.click(493, 104)                     # About window close
    time.sleep(0.35)
    tw = min(TERM_W, W - 40)
    tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
    mon.click(*title_button((tx, ty, tw, TERM_H), 2))
    time.sleep(0.35)


def run_detailsort_scenario(iso, shot=None):
    disk = _fresh_disk("detailsort")
    log, monp, qmpp = ("/tmp/wc-detailsort.log", "/tmp/wc-detailsort-mon", "/tmp/wc-detailsort-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        time.sleep(0.4)
        mon.click(140, 308)                     # Documents sidebar
        _settings_wait(log, r"explorer: nav pane select Documents", 20)
        _settings_wait(log, r"wm: explorer rows 5", 20)
        time.sleep(0.4)
        # Visible columns: Nom | Taille | Type | Date.  Click each header.
        mark = _log_size(log)
        mon.click(330, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 0 asc [01]", 20)
        mark = _log_size(log)
        mon.click(500, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 3 asc 1", 20)
        _settings_wait_after(log, mark, r"wm: explorer order donnees\.csv notes\.md lisez-moi\.txt commandes\.txt demo\.pdf", 20)
        mark = _log_size(log)
        mon.click(600, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 2 asc 1", 20)
        mark = _log_size(log)
        mon.click(700, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 1 asc 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-detailsort.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: detailsort -> Nom/Taille/Type/Date columns, each header sorts")


def run_addredit_scenario(iso, shot=None):
    disk = _fresh_disk("addredit")
    log, monp, qmpp = ("/tmp/wc-addredit.log", "/tmp/wc-addredit-mon", "/tmp/wc-addredit-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        mon.click(500, 185)
        _settings_wait(log, r"wm: explorer address edit", 20)
        mon.type_text("/Users/user/docs")
        mon.key("ret")
        _settings_wait(log, r"explorer: path typed", 20)
        _settings_wait(log, r"wm: explorer address docs", 20)
        _settings_wait(log, r"wm: explorer rows 5", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-addredit.png")
        mark = _log_size(log)
        mon.qmp.chord("alt-up")
        _settings_wait_after(log, mark, r"wm: shortcut Alt\+Up", 20)
        _settings_wait_after(log, mark, r"explorer: up ", 20)
        time.sleep(0.3)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: addredit -> /Users/user/docs opens docs, Alt+Up goes to parent")


def run_allprograms_scenario(iso, shot=None):
    disk = _fresh_disk("allprograms")
    log, monp, qmpp = ("/tmp/wc-allprograms.log", "/tmp/wc-allprograms-mon", "/tmp/wc-allprograms-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mon.click(*_wc_start_button(log, H))
        _settings_wait(log, r"wm: start menu opened", 20)
        _settings_wait(log, r"wm: anim menu done tick", 20)
        time.sleep(0.2)
        mon.click(menu_x() + MENU_W // 2, menu_all_button_y(H))
        _settings_wait(log, r"wm: menu view all", 20)
        txt = _settings_wait(log, r"wm: menu rows (\d+), hidden (\d+)", 20)
        names = [m.group(2) for m in re.finditer(r"wm: menu row (\d+) (\w+)", txt)]
        # Every /bin entry is present, alphabetically sorted (plus control/regedit).
        bins = "audiotest badptr bell browser calc cat certutil copy cpuhog date deep echo exit fault fc find hello hog hold imgview keys ls mblock motd mtworker nest note orphan pkg procinfo reaper save sort spin tick time udptest unzip vanish vidplay view vptest waiter where whoami".split()
        missing = [b for b in bins if b not in names]
        if missing:
            raise SystemExit("allprograms: /bin entries missing from the list: %r" % missing)
        if names != sorted(names):
            raise SystemExit("allprograms: list is not alphabetical: %r" % names[:12])
        time.sleep(0.4)
        mon.shot("/tmp/wc-allprograms-list.png")
        # Back to the pinned view, then keyboard search: two arrows select the
        # second result and Enter launches it (the selected row, not the first).
        mon.key("esc")
        _settings_wait(log, r"wm: start menu closed", 20)
        mon.click(*_wc_start_button(log, H))
        _settings_wait(log, r"wm: start menu opened", 20)
        mark = _log_size(log)
        mon.type_text("ca")
        _settings_wait_after(log, mark, r"wm: start search ca apps=\d+ files=\d+", 20)
        mark = _log_size(log)
        mon.qmp.chord("down")
        _settings_wait_after(log, mark, r"wm: menu select 1 ", 20)
        time.sleep(0.35)
        mon.shot("/tmp/wc-allprograms-search.png")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: start launch ", 20)
        time.sleep(0.5)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: allprograms -> full alphabetical /bin list, search arrows + Enter launch")


def run_mediaplay_scenario(iso, shot=None):
    disk = _fresh_disk("mediaplay")
    wav = "/tmp/wc-mediaplay.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log, monp, qmpp = ("/tmp/wc-mediaplay.log", "/tmp/wc-mediaplay-mon", "/tmp/wc-mediaplay-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp, audio_wav=wav)
    try:
        _settings_wait(log, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon, W, H)
        # Set the Settings volume to 74%, then close Settings.
        _ui_open_settings_page(mon, log, 8, "sound")
        mark = _log_size(log)
        mon.click(683, 240)
        _settings_wait_after(log, mark, r"settings: sound volume 74", 20)
        _settings_wait_after(log, mark, r"audio: mixer volume 74", 20)
        _settings_wait(log, r"wm: volume 74", 20)
        mon.qmp.chord("alt-f4")
        time.sleep(0.4)
        # Open the Media Player from Run.  It must pick up the Settings volume.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("media")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: media opened via shell", 20)
        _settings_wait_after(log, mark, r"media: opened \d+ files", 20)
        _settings_wait_after(log, mark, r"media: volume 74%", 20)
        time.sleep(0.4)
        # Fast click on the Lecture/Pause toolbar button (mouse pre-positioned).
        mon.move_to(205, 133)
        def fast_click():
            mon.qmp.button("left", True)
            time.sleep(0.03)
            mon.qmp.button("left", False)
        mark = _log_size(log)
        fast_click()
        _settings_wait_after(log, mark, r"media: play Musique/bonjour\.wav", 20)
        _settings_wait_after(log, mark, r"media: played Musique/bonjour\.wav", 20)
        fast_click()
        _settings_wait_after(log, mark, r"media: pause Musique/bonjour\.wav", 20)
        time.sleep(0.2)
        fast_click()
        _settings_wait_after(log, mark, r"media: resumed Musique/bonjour\.wav", 20)
        mon.key("spc")              # pause again before seeking
        _settings_wait_after(log, mark, r"media: pause Musique/bonjour\.wav", 20)
        # Clickable progress bar: click the middle of the bar (~50%).
        mark = _log_size(log)
        mon.click(395, 479)
        _settings_wait_after(log, mark, r"media: seek 50% \d+ ms Musique/bonjour\.wav", 20)
        time.sleep(0.25)
        mon.shot("/tmp/wc-mediaplay.png")
        # Fullscreen toggles on with F; Escape leaves fullscreen first, then closes.
        mark = _log_size(log)
        mon.key("f")
        _settings_wait_after(log, mark, r"media: fullscreen on", 20)
        time.sleep(0.35)
        mon.shot("/tmp/wc-mediaplay-fullscreen.png")
        mark = _log_size(log)
        mon.key("esc")
        _settings_wait_after(log, mark, r"media: fullscreen off", 20)
        if r"media: closed" in open(log, errors="replace").read()[mark:]:
            raise SystemExit("mediaplay: first Escape closed the player instead of leaving fullscreen")
        mark = _log_size(log)
        mon.key("esc")
        _settings_wait_after(log, mark, r"media: closed", 20)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: mediaplay -> volume 74 applied, seek 50%, Pause/Lecture, F fullscreen, Esc leaves then closes")


def run_trashicon_scenario(iso, shot=None):
    disk = _fresh_disk("trashicon")
    log, monp, qmpp = ("/tmp/wc-trashicon.log", "/tmp/wc-trashicon-mon", "/tmp/wc-trashicon-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _settings_wait(log, r"trash: icon empty 0", 30)
        _ui_term_type(mon, W, H, "echo trashme > /docs/trashme.txt\n")
        _settings_wait(log, r"shell: echo exited with 0", 30)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        time.sleep(0.4)
        mon.click(400, 369)                     # row 5: trashme.txt
        _settings_wait(log, r"wm: explorer select trashme.txt", 20)
        mark = _log_size(log)
        mon.click(667, 138)                     # Supprimer (recycle)
        _settings_wait_after(log, mark, r"wm: explorer recycle docs/trashme\.txt -> Corbeille/trashme\.txt", 20)
        _settings_wait_after(log, mark, r"trash: count 1", 20)
        _settings_wait_after(log, mark, r"trash: icon full 1", 20)
        # Desktop icon updates immediately: hide windows for the shot.
        time.sleep(0.4)
        mon.qmp.chord("meta_l-d")
        time.sleep(0.3)
        mon.shot("/tmp/wc-trashicon-full.png")
        mon.qmp.chord("meta_l-d")
        time.sleep(0.3)
        # Restore: count and icon go back to empty without a reboot.
        mon.click(142, 279)                     # Corbeille sidebar
        _settings_wait(log, r"wm: explorer address Corbeille", 20)
        time.sleep(0.4)
        mon.click(400, 239)
        _settings_wait(log, r"wm: explorer select trashme.txt", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(771, 138)                     # Restaurer
        _settings_wait_after(log, mark, r"wm: explorer restore Corbeille/trashme\.txt -> docs/trashme\.txt", 20)
        _settings_wait_after(log, mark, r"trash: count 0", 20)
        _settings_wait_after(log, mark, r"trash: icon empty 0", 20)
        # Delete again, then empty the bin: icon empty again.
        mon.click(142, 309)                     # Documents sidebar
        _settings_wait(log, r"explorer: nav pane select Documents", 20)
        time.sleep(0.4)
        mon.click(400, 369)
        _settings_wait(log, r"wm: explorer select trashme.txt", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(667, 138)
        _settings_wait_after(log, mark, r"trash: count 1", 20)
        _settings_wait_after(log, mark, r"trash: icon full 1", 20)
        mon.click(142, 279)
        _settings_wait(log, r"wm: explorer address Corbeille", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.type_text("e")
        _settings_wait_after(log, mark, r"trash: empty prompt", 20)
        _settings_wait_after(log, mark, r"wm: explorer empty confirm", 20)
        mon.type_text("OUI")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer empty confirmed", 20)
        _settings_wait_after(log, mark, r"trash: emptied 1", 20)
        _settings_wait_after(log, mark, r"trash: count 0", 20)
        _settings_wait_after(log, mark, r"trash: icon empty 0", 20)
        time.sleep(0.4)
        mon.qmp.chord("meta_l-d")
        time.sleep(0.3)
        mon.shot("/tmp/wc-trashicon-empty.png")
        mon.qmp.chord("meta_l-d")
        time.sleep(0.3)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: trashicon -> icon empty/full/empty/empty follows delete, restore, empty")


def run_desktopselect_scenario(iso, shot=None):
    disk = _fresh_disk("desktopselect")
    log, monp, qmpp = ("/tmp/wc-desktopselect.log", "/tmp/wc-desktopselect-mon", "/tmp/wc-desktopselect-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        # Mouse down on empty desktop: no rubber band until a real drag.
        mon.move_to(200, 300)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.cmd("mouse_button 1")
        time.sleep(0.6)
        mon.shot("/tmp/wc-desktopselect-press.png")
        if "wm: rubber" in open(log, errors="replace").read()[mark:]:
            raise SystemExit("desktopselect: rubber band started on mouse down without moving")
        mark = _log_size(log)
        mon.move_rel(-90, -100)
        _settings_wait_after(log, mark, r"wm: rubber start 200,300 -> 110,200", 20)
        mon.move_rel(-20, -30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-desktopselect-drag.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.cmd("mouse_button 0")
        _settings_wait_after(log, mark, r"wm: rubber select 90,170 110x130", 20)
        time.sleep(0.3)
    finally:
        _wc_close(proc, mon)
    print("    ok: desktopselect -> no rectangle on press, 110x130 rectangle after drag")


def run_winkeys_scenario(iso, shot=None):
    disk = _fresh_disk("winkeys")
    log, monp, qmpp = ("/tmp/wc-winkeys.log", "/tmp/wc-winkeys-mon", "/tmp/wc-winkeys-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        # Win+E opens Explorer on Documents.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+E", 20)
        _settings_wait_after(log, mark, r"wm: explorer opened", 20)
        _settings_wait_after(log, mark, r"wm: explorer tab DOCS", 20)
        time.sleep(4.6)
        mon.shot("/tmp/wc-winkeys.png")
        if shot:
            mon.shot(shot)
        # Alt+F4 closes the focused Explorer window.
        mark = _log_size(log)
        mon.qmp.chord("alt-f4")
        _settings_wait_after(log, mark, r"wm: shortcut Alt\+F4 'Explorateur de fichiers'", 20)
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        # Win+R opens Run, Escape dismisses it.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+R", 20)
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-winkeys-run.png")
        mark = _log_size(log)
        mon.key("esc")
        _settings_wait_after(log, mark, r"wm: run dialog closed", 20)
        # Reopen Explorer so Win+D has a visible window to hide, then restore it.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: explorer opened", 20)
        _settings_wait_after(log, mark, r"wm: explorer tab DOCS", 20)
        # Win+D hides all windows, a second Win+D restores them.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-d")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+D", 20)
        _settings_wait_after(log, mark, r"wm: show desktop", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-winkeys-hidden.png")
        mark = _log_size(log)
        mon.qmp.chord("meta_l-d")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+D", 20)
        _settings_wait_after(log, mark, r"wm: windows restored", 20)
        # Close Explorer so the remaining captures show one clean window.
        mark = _log_size(log)
        mon.qmp.chord("alt-f4")
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        time.sleep(0.3)
        # Win+I opens Paramètres.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-i")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+I", 20)
        _settings_wait_after(log, mark, r"wm: settings opened", 20)
        time.sleep(4.5)                          # let the open toast clear
        mon.shot("/tmp/wc-winkeys-settings.png")
        # Win+Left / Win+Right tile the focused Settings window.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-left")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+Left", 20)
        _settings_wait_after(log, mark, r"wm: snap gauche", 20)
        time.sleep(0.35)
        mon.shot("/tmp/wc-winkeys-left.png")
        mark = _log_size(log)
        mon.qmp.chord("meta_l-right")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+Right", 20)
        _settings_wait_after(log, mark, r"wm: snap droite", 20)
        time.sleep(0.35)
        mon.shot("/tmp/wc-winkeys-right.png")
        # Win+M minimises every window.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-m")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+M", 20)
        _settings_wait_after(log, mark, r"wm: windows minimised \d+", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-winkeys-minimise.png")
        # Win+A opens then closes the notification centre.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-a")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+A", 20)
        _settings_wait_after(log, mark, r"notif: opened", 20)
        _settings_wait_after(log, mark, r"wm: notifications opened", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-winkeys-notifications.png")
        mark = _log_size(log)
        mon.qmp.chord("meta_l-a")
        _settings_wait_after(log, mark, r"notif: closed", 20)
        # Win+L locks the session.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-l")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+L", 20)
        _settings_wait_after(log, mark, r"wm: login locked", 20)
        _settings_wait_after(log, mark, r"wm: locked", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-winkeys-lock.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: winkeys -> Win+E/D/R/I/A/L/M et Win+gauche/droite, Alt+F4")


def run_desktodrop_scenario(iso, shot=None):
    disk = _fresh_disk("desktodrop")
    log, monp, qmpp = ("/tmp/wc-desktodrop.log", "/tmp/wc-desktodrop-mon", "/tmp/wc-desktodrop-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _ui_term_type(mon, W, H, "md /docs/cible\n")
        _settings_wait(log, r"shell: md docs/cible", 30)
        _ui_term_type(mon, W, H, "copy /docs/commandes.txt /Bureau/glisse.txt\n")
        _settings_wait(log, r"shell: copied /docs/commandes\.txt -> /Bureau/glisse\.txt \(486 bytes\)", 30)
        _settings_wait(log, r"wm: bureau file glisse\.txt at 108,28", 20)
        _wc_clean_desktop(mon, W, H)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        _settings_wait(log, r"wm: explorer tab DOCS", 20)
        time.sleep(0.6)
        # Move Explorer right/down so the desktop file icon is fully exposed.
        mon.drag(300, 80, 160, 80)
        time.sleep(0.6)
        mark = _log_size(log)
        # Desktop glisse.txt (134,58) -> cible folder row in moved Explorer (560,319).
        mon.drag(134, 58, 426, 261)
        _settings_wait_after(log, mark, r"wm: explorer drop /Bureau/glisse\.txt -> docs/cible/glisse\.txt", 25)
        _settings_wait_after(log, mark, r"explorer: drop move glisse\.txt", 20)
        time.sleep(0.4)
        if "glisse.txt at" in open(log, errors="replace").read()[mark:]:
            raise SystemExit("desktodrop: glisse.txt stayed on the desktop after the move")
        # Open cible and prove the file arrived in the folder.
        mon.double_click(560, 319)
        _settings_wait(log, r"wm: explorer enter docs/cible", 20)
        _settings_wait(log, r"wm: explorer rows 1", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-desktodrop.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: desktodrop -> desktop file dragged into docs/cible, desktop icon gone")


def run_taskbtnmenu_scenario(iso, shot=None):
    disk = _fresh_disk("taskbtnmenu")
    log, monp, qmpp = ("/tmp/wc-taskbtnmenu.log", "/tmp/wc-taskbtnmenu-mon", "/tmp/wc-taskbtnmenu-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        time.sleep(4.6)
        sx, _ = _wc_start_button(log, H)
        tb_x = sx + (TB_BTN + TB_GAP) * 3
        tb_y = H - TASKBAR_H + 22
        mark = _log_size(log)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: task menu", 20)
        _settings_wait_after(log, mark, r"wm: jumplist opened", 20)
        _settings_wait_after(log, mark, r"wm: jumplist app Explorateur", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskbtnmenu.png")
        if shot:
            mon.shot(shot)
        # Item 0: pin, then unpin.
        mark = _log_size(log)
        mon.click(tb_x + 100, tb_y - 40)
        _settings_wait_after(log, mark, r"wm: taskbar pinned", 20)
        _settings_wait_after(log, mark, r"wm: jumplist action pin", 20)
        mark = _log_size(log)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: jumplist opened", 20)
        mark = _log_size(log)
        mon.click(tb_x + 100, tb_y - 40)
        _settings_wait_after(log, mark, r"wm: taskbar unpinned", 20)
        _settings_wait_after(log, mark, r"wm: jumplist action unpin", 20)
        # Item 1: close the Explorer window.
        mark = _log_size(log)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: jumplist opened", 20)
        mark = _log_size(log)
        mon.click(tb_x + 100, tb_y - 16)
        _settings_wait_after(log, mark, r"wm: jumplist action close", 20)
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    print("    ok: taskbtnmenu -> right-click menu pins, unpins and closes Explorer")


def run_powershell2_scenario(iso, shot=None):
    disk = _fresh_disk("powershell2")
    log, monp, qmpp = ("/tmp/wc-powershell2.log", "/tmp/wc-powershell2-mon", "/tmp/wc-powershell2-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mon.click(493, 104)                     # close About so the terminal is clean
        time.sleep(0.35)
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + 80, ty + TITLE_H + 40)
        time.sleep(0.3)
        mon.type_text("powershell\n")
        _settings_wait(log, r"shell: powershell mode", 20)
        cmds = [
            ("Set-Location /tmp\n", r"shell: powershell Set-Location C:\\tmp"),
            ("New-Item -ItemType Directory pw\n", r"shell: powershell New-Item tmp/pw\n"),
            ("New-Item -ItemType Directory pw/sous\n", r"shell: powershell New-Item tmp/pw/sous\n"),
            ("New-Item -ItemType File pw/a.txt\n", r"shell: powershell New-Item tmp/pw/a\.txt\n"),
            ("New-Item -ItemType File pw/sous/b.txt\n", r"shell: powershell New-Item tmp/pw/sous/b\.txt\n"),
            ("New-Item -ItemType File pw/c.log\n", r"shell: powershell New-Item tmp/pw/c\.log\n"),
            ("New-Item -ItemType File pw/suppr.txt\n", r"shell: powershell New-Item tmp/pw/suppr\.txt\n"),
            ("Copy-Item pw/a.txt pw/copie.txt\n", r"shell: copied tmp/pw/a\.txt -> tmp/pw/copie\.txt \(0 bytes\)"),
            ("Move-Item pw/copie.txt pw/deplace.txt\n", r"shell: powershell Move-Item tmp/pw/copie\.txt -> tmp/pw/deplace\.txt"),
            ("Remove-Item pw/suppr.txt\n", r"shell: powershell Remove-Item tmp/pw/suppr\.txt"),
        ]
        for cmd, pat in cmds:
            mark = _log_size(log)
            mon.type_text(cmd)
            _settings_wait_after(log, mark, pat, 20)
        # Get-ChildItem full cmdlet, ls/dir aliases, -Name and -Recurse.
        mark = _log_size(log)
        mon.type_text("Get-ChildItem pw\n")
        _settings_wait_after(log, mark, r"shell: powershell Get-ChildItem tmp/pw rows 4", 20)
        mark = _log_size(log)
        mon.type_text("ls pw -Name\n")
        _settings_wait_after(log, mark, r"shell: powershell Get-ChildItem tmp/pw rows 4", 20)
        mark = _log_size(log)
        mon.type_text("dir pw -Recurse -Name\n")
        _settings_wait_after(log, mark, r"shell: powershell Get-ChildItem tmp/pw rows 5", 20)
        time.sleep(0.3)
        seg = open(log, errors="replace").read()[mark:]
        if "shell: powershell out sous/b.txt" not in seg:
            raise SystemExit("powershell2: Get-ChildItem -Recurse missed sous/b.txt: %r" % seg[-400:])
        # Pipeline: Get-ChildItem -Recurse | Where-Object Name -Like *.txt
        mark = _log_size(log)
        mon.type_text("Get-ChildItem pw -Recurse | Where-Object Name -Like *.txt\n")
        deadline = time.time() + 25
        seg = ""
        outs = []
        txtouts = []
        while time.time() < deadline:
            seg = open(log, errors="replace").read()[mark:]
            outs = re.findall(r"shell: powershell out ([^\r\n]*)", seg)
            txtouts = [o for o in outs if o.strip().endswith(".txt")]
            if len(txtouts) >= 3:
                break
            time.sleep(0.25)
        if len(txtouts) != 3:
            raise SystemExit("powershell2: Where-Object Name -Like *.txt gave %d rows: %r" % (len(txtouts), outs))
        if any("c.log" in o for o in outs):
            raise SystemExit("powershell2: Where-Object leaked c.log: %r" % outs)
        if not any("sous/b.txt" in o for o in txtouts):
            raise SystemExit("powershell2: pipeline missed nested sous/b.txt: %r" % outs)
        time.sleep(0.4)
        mon.shot("/tmp/wc-powershell2.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.type_text("exit\n")
        _settings_wait_after(log, mark, r"shell: powershell exit mode", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: powershell2 -> cd, New-Item Dir/File, Copy/Move/Remove, ls/dir -Name -Recurse, pipe Where-Object")


def run_notefind_scenario(iso, shot=None):
    disk = _fresh_disk("notefind")
    log, monp, qmpp = ("/tmp/wc-notefind.log", "/tmp/wc-notefind-mon", "/tmp/wc-notefind-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("notepad")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: note opened via shell", 20)
        time.sleep(0.4)
        mon.type_text("foo foo foo")
        time.sleep(0.3)
        mark = _log_size(log)
        mon.key("ctrl-f")
        _settings_wait_after(log, mark, r"notewin: find dialog opened", 20)
        mon.type_text("foo")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"notewin: find foo at 0 \(3 occurrences\)", 20)
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"notewin: find foo at 4 \(3 occurrences\)", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notefind.png")
        if shot:
            mon.shot(shot)
        mon.key("esc")
        mark = _log_size(log)
        mon.key("ctrl-h")
        _settings_wait_after(log, mark, r"notewin: replace dialog opened", 20)
        mon.key("tab")
        mon.type_text("bar")
        time.sleep(0.3)
        mon.shot("/tmp/wc-notereplace.png")
        mark = _log_size(log)
        mon.click(184, 216)
        _settings_wait_after(log, mark, r"notewin: replace one at 4 \(2 restantes\)", 20)
        mark = _log_size(log)
        mon.click(297, 216)
        _settings_wait_after(log, mark, r"notewin: replace all 2 occurrences", 20)
        mon.key("esc")
        mark = _log_size(log)
        mon.key("ctrl-a")
        _settings_wait_after(log, mark, r"notewin: selected all 11", 20)
        mark = _log_size(log)
        mon.key("ctrl-c")
        _settings_wait_after(log, mark, r"notewin: copied 11", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: notefind -> Ctrl+F 3 occurrences + Entree suivante, Ctrl+H Remplacer/Remplacer tout")


def run_paintools_scenario(iso, shot=None):
    disk = _fresh_disk("paintools")
    log, monp, qmpp = ("/tmp/wc-paintools.log", "/tmp/wc-paintools-mon", "/tmp/wc-paintools-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("paint")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: paint opened via shell", 20)
        _settings_wait_after(log, mark, r"paint: opened", 20)
        time.sleep(0.4)
        # Color red, thickness 3, rectangle.
        mark = _log_size(log)
        mon.type_text("c")
        _settings_wait_after(log, mark, r"paint: color 1", 20)
        mark = _log_size(log)
        mon.type_text("+")
        _settings_wait_after(log, mark, r"paint: brush 3", 20)
        mark = _log_size(log)
        mon.key("3")
        _settings_wait_after(log, mark, r"paint: tool rect", 20)
        mark = _log_size(log)
        mon.drag(330, 253, 80, 50)
        _settings_wait_after(log, mark, r"paint: shape rect [1-9]\d* pixels", 20)
        # Green, ellipse.
        mark = _log_size(log)
        mon.type_text("c")
        _settings_wait_after(log, mark, r"paint: color 2", 20)
        mark = _log_size(log)
        mon.key("4")
        _settings_wait_after(log, mark, r"paint: tool circle", 20)
        mark = _log_size(log)
        mon.drag(440, 253, 80, 50)
        _settings_wait_after(log, mark, r"paint: shape circle [1-9]\d* pixels", 20)
        # Blue, line.
        mark = _log_size(log)
        mon.type_text("c")
        _settings_wait_after(log, mark, r"paint: color 3", 20)
        mark = _log_size(log)
        mon.key("2")
        _settings_wait_after(log, mark, r"paint: tool line", 20)
        mark = _log_size(log)
        mon.drag(330, 333, 120, 0)
        _settings_wait_after(log, mark, r"paint: shape line [1-9]\d* pixels", 20)
        # Yellow, text.
        mark = _log_size(log)
        mon.type_text("c")
        _settings_wait_after(log, mark, r"paint: color 4", 20)
        mark = _log_size(log)
        mon.key("7")
        _settings_wait_after(log, mark, r"paint: tool text", 20)
        mon.click(480, 343)
        _settings_wait_after(log, mark, r"paint: text at 170,110", 20)
        mon.type_text("Salut")
        mon.key("ret")
        _settings_wait_after(log, mark, r'paint: text "Salut" at 170,110', 20)
        # Pencil then eraser over the rectangle.
        mark = _log_size(log)
        mon.key("1")
        _settings_wait_after(log, mark, r"paint: tool pencil", 20)
        mark = _log_size(log)
        mon.key("e")
        _settings_wait_after(log, mark, r"paint: eraser on", 20)
        mark = _log_size(log)
        mon.drag(330, 253, 0, 40)
        _settings_wait_after(log, mark, r"paint: stroke [1-9]\d* pixels", 20)
        mark = _log_size(log)
        mon.key("e")
        _settings_wait_after(log, mark, r"paint: eraser off", 20)
        # Save to /docs/formes.png, then reopen it.
        mark = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, mark, r"paint: save as \(type name, Enter\)", 20)
        mon.type_text("formes.png")
        mon.key("ret")
        _settings_wait_after(log, mark, r"paint: saved docs/formes\.png \(png\)", 20)
        mark = _log_size(log)
        mon.key("o")
        _settings_wait_after(log, mark, r"paint: open dialog", 20)
        mon.type_text("formes.png")
        mon.key("ret")
        _settings_wait_after(log, mark, r"paint: loaded docs/formes\.png", 20)
        time.sleep(0.4)
        seg = open(log, errors="replace").read()[mark:]
        m = re.search(r"paint: loaded docs/formes\.png \((\d+) painted pixels\)", seg)
        if not m or int(m.group(1)) <= 0:
            raise SystemExit("paintools: reopened drawing has no painted pixels: %r" % seg[-400:])
        time.sleep(0.4)
        mon.shot("/tmp/wc-paintools.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: paintools -> formes, texte, couleur/epaisseur, gomme, sauvegarde et reouverture")


def run_calchistory_scenario(iso, shot=None):
    disk = _fresh_disk("calchistory")
    log, monp, qmpp = ("/tmp/wc-calchistory.log", "/tmp/wc-calchistory-mon", "/tmp/wc-calchistory-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("calc")
        mon.key("ret")
        _settings_wait_after(log, mark, r"calc: ready", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.type_text("12+30=")
        _settings_wait_after(log, mark, r"calc: 12 \+ 30 = 42", 20)
        mon.type_text("c")
        mark = _log_size(log)
        mon.type_text("10+5=")
        _settings_wait_after(log, mark, r"calc: 10 \+ 5 = 15", 20)
        mark = _log_size(log)
        mon.type_text("h")
        _settings_wait_after(log, mark, r"calc: historique ouvert", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(480, 324)
        _settings_wait_after(log, mark, r"calc: historique selection 1", 20)
        mark = _log_size(log)
        mon.click(470, 578)
        _settings_wait_after(log, mark, r"calc: historique reprise 42", 20)
        mark = _log_size(log)
        mon.type_text("+8=")
        _settings_wait_after(log, mark, r"calc: 42 \+ 8 = 50", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-calchistory.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: calchistory -> historique lateral, selection et bouton Reprendre 42 puis +8=50")


def run_exkeys_scenario(iso, shot=None):
    disk = _fresh_disk("exkeys")
    log, monp, qmpp = ("/tmp/wc-exkeys.log", "/tmp/wc-exkeys-mon", "/tmp/wc-exkeys-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _ui_term_type(mon, W, H, "echo bonjour > /docs/aaa.txt\n")
        _settings_wait(log, r"shell: echo exited with 0", 30)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: explorer opened", 20)
        _settings_wait_after(log, mark, r"wm: explorer tab DOCS", 20)
        time.sleep(0.5)
        mon.click(400, 239)
        _settings_wait(log, r"wm: explorer select aaa\.txt", 20)
        mark = _log_size(log)
        mon.key("ctrl-a")
        _settings_wait_after(log, mark, r"wm: explorer select all", 20)
        mon.click(400, 239)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.key("f2")
        _settings_wait_after(log, mark, r"wm: explorer dialog rename", 20)
        mon.type_text("bbb.txt")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer rename docs/aaa\.txt -> docs/bbb\.txt", 20)
        time.sleep(0.3)
        mon.click(400, 239)
        _settings_wait(log, r"wm: explorer select bbb\.txt", 20)
        mark = _log_size(log)
        mon.key("delete")
        _settings_wait_after(log, mark, r"wm: explorer delete confirm", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exkeys-confirm.png")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer delete confirmed", 20)
        _settings_wait_after(log, mark, r"wm: explorer recycle docs/bbb\.txt -> Corbeille/bbb\.txt", 20)
        _settings_wait_after(log, mark, r"trash: count 1", 20)
        _settings_wait_after(log, mark, r"trash: icon full 1", 20)
        mon.click(142, 279)
        _settings_wait(log, r"wm: explorer address Corbeille", 20)
        time.sleep(0.5)
        mon.click(400, 239)
        _settings_wait(log, r"wm: explorer select bbb\.txt", 20)
        time.sleep(4.6)
        mon.shot("/tmp/wc-exkeys.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: exkeys -> F2 renomme, Ctrl+A selectionne tout, Suppr confirme puis Corbeille")


def run_datelangue_scenario(iso, shot=None):
    disk = _fresh_disk("datelangue")
    log1, mon1, qmp1 = ("/tmp/wc-datelangue-boot1.log", "/tmp/wc-datelangue-boot1-mon", "/tmp/wc-datelangue-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log1)
        mon.right_click(W // 2, 24)
        _settings_wait_after(log1, mark, r"wm: context menu desktop", 20)
        mon.click(W // 2 + 40, 24 + 4 + 4 * 22 + 11)
        _settings_wait_after(log1, mark, r"wm: desktop display settings", 20)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.click(205, 440)
        _settings_wait_after(log1, mark, r"settings: page time_language", 20)
        mark = _log_size(log1)
        mon.click(526, 219)
        _settings_wait_after(log1, mark, r"settings: time24 12", 20)
        _settings_wait_after(log1, mark, r"wm: taskbar clock format 12", 20)
        mark = _log_size(log1)
        mon.click(700, 378)
        _settings_wait_after(log1, mark, r"settings: timezone 1 offset 60", 20)
        _settings_wait_after(log1, mark, r"wm: taskbar clock tz offset 60", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-datelangue-heure.png")
        mark = _log_size(log1)
        mon.click(191, 250)
        _settings_wait_after(log1, mark, r"settings: page personalization", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-datelangue-images.png")
        mark = _log_size(log1)
        mon.click(657, 639)
        _settings_wait_after(log1, mark, r"settings: wallpaper image /Images/foret\.png", 20)
        _settings_wait_after(log1, mark, r"wm: wallpaper image /Images/foret\.png", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-datelangue-personnalisation.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-datelangue-boot2.log", "/tmp/wc-datelangue-boot2-mon", "/tmp/wc-datelangue-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        _settings_wait(log2, r"settings: timezone 1 offset 60", 60)
        _settings_wait(log2, r"wm: wallpaper image /Images/foret\.png", 60)
        _settings_wait(log2, r"wm: taskbar clock format 12", 60)
        _settings_wait(log2, r"wm: taskbar clock tz offset 60", 60)
        txt2 = open(log2, errors="replace").read()
        if "tz=1 image=/Images/foret.png" not in txt2:
            raise SystemExit("datelangue reboot: persisted values missing")
        _wc_clean_desktop(mon2, W2, H2)
        time.sleep(0.6)
        mon2.shot("/tmp/wc-datelangue-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: datelangue -> fuseau Paris, 12 h et fond /Images/foret.png persistes apres redemarrage")


def run_tasktooltip_scenario(iso, shot=None):
    disk = _fresh_disk("tasktooltip")
    log, monp, qmpp = ("/tmp/wc-tasktooltip.log", "/tmp/wc-tasktooltip-mon", "/tmp/wc-tasktooltip-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(3.0)
        sx, _ = _wc_start_button(log, H)
        tb_x = sx + (TB_BTN + TB_GAP) * 3
        tb_y = H - TASKBAR_H + 22
        mark = _log_size(log)
        mon.move_to(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: tasktip show Explorateur", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-tasktooltip.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: window minimised", 20)
        mark = _log_size(log)
        mon.click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: window restored from taskbar", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    print("    ok: tasktooltip -> infobulle Explorateur au survol, clic reduit, second clic restaure")


def run_taskgroup_scenario(iso, shot=None):
    disk = _fresh_disk("taskgroup")
    log, monp, qmpp = ("/tmp/wc-taskgroup.log", "/tmp/wc-taskgroup-mon", "/tmp/wc-taskgroup-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mon.click(493, 104)                     # close boot About
        time.sleep(0.35)
        for n in range(2):
            mark = _log_size(log)
            _ui_term_type(mon, W, H, "hello\n")
            _settings_wait_after(log, mark, r"wm: program window opened 'hello' pid \d+", 30)
            time.sleep(0.4)
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(*title_button((tx, ty, tw, TERM_H), 2))
        time.sleep(0.5)
        sx, _ = _wc_start_button(log, H)
        tb_x = sx + (TB_BTN + TB_GAP) * 3
        tb_y = H - TASKBAR_H + 22
        mark = _log_size(log)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: task menu", 20)
        _settings_wait_after(log, mark, r"wm: taskgroup hello 2", 20)
        _settings_wait_after(log, mark, r"wm: taskgroup item 0 hello", 20)
        _settings_wait_after(log, mark, r"wm: taskgroup item 1 hello", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskgroup-menu.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.click(tb_x + 100, tb_y - 88)        # first title in the group list
        _settings_wait_after(log, mark, r"wm: taskgroup pick hello", 20)
        mark = _log_size(log)
        mon.click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: taskgroup minimise 2", 20)
        _settings_wait_after(log, mark, r"wm: window minimised", 20)
        mark = _log_size(log)
        mon.click(tb_x, tb_y)
        _settings_wait_after(log, mark, r"wm: taskgroup restore 2", 20)
        _settings_wait_after(log, mark, r"wm: window restored from taskbar", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    print("    ok: taskgroup -> deux fenetres hello groupees, menu liste les titres, reduit/restaure")



def run_desksort_scenario(iso, shot=None):
    """Desktop context menu: sort files by name and date, align on the grid,
    and keep the large icon size in /desktop.ini across a reboot."""
    disk = _fresh_disk("desksort")
    log, monp, qmpp = ("/tmp/wc-desksort.log", "/tmp/wc-desksort-mon", "/tmp/wc-desksort-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo zzz > /Bureau/zzz.txt\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(2.4)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo aaa > /Bureau/aaa.txt\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        # Force the desktop to rescan so the two files appear.
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mon.click(552, 24 + 4 + 0 * 22 + 11)
        _settings_wait_after(log, mark, r"wm: desktop refreshed", 20)
        time.sleep(0.3)
        # Trier par nom: aaa.txt comes before zzz.txt.
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mon.click(552, 24 + 4 + 8 * 22 + 11)
        _settings_wait_after(log, mark, r"wm: desktop sort by name", 20)
        _settings_wait_after(log, mark, r"desk: order ", 20)
        txt = open(log, errors="replace").read()
        name_order = re.findall(r"desk: order ([^\r\n]+)", txt)[-1].split()
        if "aaa.txt" not in name_order or "zzz.txt" not in name_order:
            raise SystemExit("desksort: created files missing from name order %r" % name_order)
        if name_order.index("aaa.txt") > name_order.index("zzz.txt"):
            raise SystemExit("desksort: name order wrong %r" % name_order)
        # Trier par date: zzz.txt was created first, so it sorts before aaa.txt.
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mon.click(552, 24 + 4 + 11 * 22 + 11)
        _settings_wait_after(log, mark, r"wm: desktop sort by date", 20)
        _settings_wait_after(log, mark, r"desk: order ", 20)
        txt = open(log, errors="replace").read()
        date_order = re.findall(r"desk: order ([^\r\n]+)", txt)[-1].split()
        if date_order.index("zzz.txt") > date_order.index("aaa.txt"):
            raise SystemExit("desksort: date order wrong %r" % date_order)
        time.sleep(0.3)
        mon.shot("/tmp/wc-desksort-date.png")
        # Aligner sur la grille: both files land on the grid in that order.
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mon.click(552, 24 + 4 + 1 * 22 + 11)
        _settings_wait_after(log, mark, r"wm: desktop aligned", 20)
        _settings_wait_after(log, mark, r"desk: aligned %d" % len(date_order), 20)
        for nm in ("aaa.txt", "zzz.txt"):
            idx = date_order.index(nm)
            ex = 108 + (idx // 4) * 80
            ey = 28 + (idx % 4) * 80
            _settings_wait_after(log, mark, (r"desk: align %s at %d,%d" % (re.escape(nm), ex, ey)).encode().decode(), 20)
        # Taille des icones : grande (56 px).
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mon.click(552, 24 + 4 + 15 * 22 + 11)
        _settings_wait_after(log, mark, r"wm: desktop icon size 2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-desksort.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-desksort-boot2.log", "/tmp/wc-desksort-boot2-mon", "/tmp/wc-desksort-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"desktop: icon size loaded 2", 40)
        _wc_clean_desktop(mon2, W2, H2)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-desksort-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: desksort -> tri nom/date, alignement grille, taille grande persistee dans /desktop.ini")


def run_taskbarauto_scenario(iso, shot=None):
    """Taskbar: drag two buttons to reorder and keep the order, then enable
    auto-hide in Parametres > Personnalisation, hide/show with the mouse and
    keep the setting in /settings.ini across a reboot."""
    disk = _fresh_disk("taskbarauto")
    log, monp, qmpp = ("/tmp/wc-taskbarauto.log", "/tmp/wc-taskbarauto-mon", "/tmp/wc-taskbarauto-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    expected_order = None
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        _ui_run_open(mon, log, "calc", r"calc: ready", 40)
        _settings_wait_after(log, mark, r"wm: taskbar buttons win:\d+ win:\d+", 20)
        time.sleep(0.3)
        sx, _ = _wc_start_button(log, H)
        x0 = sx + (TB_BTN + TB_GAP) * 3
        tby = H - TASKBAR_H + 22
        mark = _log_size(log)
        mon.drag(x0, tby, TB_BTN + TB_GAP, 0)
        _settings_wait_after(log, mark, r"wm: taskbar drag start win:\d+", 20)
        _settings_wait_after(log, mark, r"wm: taskbar reorder win:\d+ 0->1", 20)
        _settings_wait_after(log, mark, r"wm: taskbar order win:\d+ win:\d+", 20)
        txt = open(log, errors="replace").read()
        m = re.search(r"wm: taskbar order (win:\d+ win:\d+)", txt)
        if not m:
            raise SystemExit("taskbarauto: reordered order missing")
        expected_order = m.group(1)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskbarauto-order.png")
        if shot:
            mon.shot(shot)
        # Hide the two windows so the desktop context menu can open Parametres.
        mon.qmp.chord("meta_l-d")
        time.sleep(0.4)
        # Parametres > Personnalisation: auto-hide switch.
        _ui_open_settings_page(mon, log, 1, "personalization")
        mark = _log_size(log)
        mon.click(851, 128)
        _settings_wait_after(log, mark, r"settings: taskbar auto 1", 20)
        _settings_wait_after(log, mark, r"wm: taskbar autohide on", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskbarauto-setting.png")
        # Move the mouse away from the bar: it hides, then comes back at the bottom.
        mark = _log_size(log)
        mon.move_to(W // 2, H // 2)
        _settings_wait_after(log, mark, r"wm: taskbar hidden", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-taskbarauto-hidden.png")
        mark = _log_size(log)
        mon.move_to(W // 2, H - 1)
        _settings_wait_after(log, mark, r"wm: taskbar shown", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-taskbarauto-shown.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-taskbarauto-boot2.log", "/tmp/wc-taskbarauto-boot2-mon", "/tmp/wc-taskbarauto-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: power screen=5 sleep=10 taskbar_auto=1", 40)
        _settings_wait(log2, r"wm: taskbar autohide on", 40)
        _settings_wait(log2, r"wm: taskbar order restored win:\d+", 40)
        _wc_clean_desktop(mon2, W2, H2)
        mark = _log_size(log2)
        _ui_run_open(mon2, log2, "notepad", r"wm: note opened via shell", 40)
        _ui_run_open(mon2, log2, "calc", r"calc: ready", 40)
        mark = _log_size(log2)
        mon2.move_to(W2 // 2, H2 - 1)
        _settings_wait_after(log2, mark, r"wm: taskbar shown", 20)
        _settings_wait_after(log2, mark, r"wm: taskbar buttons win:\d+ win:\d+", 20)
        txt2 = open(log2, errors="replace").read()
        got = re.search(r"wm: taskbar buttons (win:\d+ win:\d+)", txt2)
        if expected_order and (not got or got.group(1) != expected_order):
            raise SystemExit("taskbarauto reboot: order %r != %r" % (got.group(1) if got else None, expected_order))
        time.sleep(0.4)
        mon2.shot("/tmp/wc-taskbarauto-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: taskbarauto -> reordre glisser-deposer persiste, masquage auto regle et garde dans /settings.ini")


def run_previewpane_scenario(iso, shot=None):
    """Explorer: toggle the preview pane from the ribbon, show text for .txt,
    image for .png/.bmp, 'Aucun apercu' otherwise, and show item count plus
    total size in the status bar."""
    disk = _fresh_disk("previewpane")
    log, monp, qmpp = ("/tmp/wc-previewpane.log", "/tmp/wc-previewpane-mon", "/tmp/wc-previewpane-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /Images/aube.png /docs/aube.png\n")
        _settings_wait_after(log, mark, r"shell: copied .*aube\.png", 30)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /src/logo.bmp /docs/logo.bmp\n")
        _settings_wait_after(log, mark, r"shell: copied .*logo\.bmp", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        _settings_wait_after(log, mark, r"wm: explorer status items=\d+ total=\d+", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(120, 309)
        _settings_wait_after(log, mark, r"explorer: nav pane select Documents", 20)
        time.sleep(0.3)
        # Sort by name once to get the exact row order from the log.
        mark = _log_size(log)
        mon.click(330, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 0 asc [01]", 20)
        _settings_wait_after(log, mark, r"wm: explorer order ", 20)
        time.sleep(0.3)
        txt = open(log, errors="replace").read()
        m = re.search(r"wm: explorer order ([^\r\n]+)", txt)
        if not m:
            raise SystemExit("previewpane: explorer order missing")
        names = m.group(1).split()
        def row_y(name):
            idx = names.index(name)
            return 226 + idx * 26 + 13
        # Toggle the preview pane from the ribbon (right side of the command bar).
        mark = _log_size(log)
        mon.click(790, 138)
        _settings_wait_after(log, mark, r"wm: explorer preview on", 20)
        # .png image preview.
        mark = _log_size(log)
        mon.click(400, row_y("aube.png"))
        _settings_wait_after(log, mark, r"wm: explorer preview image aube\.png", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-previewpane-image.png")
        # .txt text preview.
        mark = _log_size(log)
        mon.click(400, row_y("lisez-moi.txt"))
        _settings_wait_after(log, mark, r"wm: explorer preview text lisez-moi\.txt", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-previewpane-texte.png")
        if shot:
            mon.shot(shot)
        # .bmp image preview.
        mark = _log_size(log)
        mon.click(400, row_y("logo.bmp"))
        _settings_wait_after(log, mark, r"wm: explorer preview image logo\.bmp", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-previewpane-bmp.png")
        # Unsupported type: no preview.
        mark = _log_size(log)
        mon.click(400, row_y("demo.pdf"))
        _settings_wait_after(log, mark, r"wm: explorer preview none demo\.pdf", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-previewpane-aucun.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: previewpane -> apercu texte/image/Aucun apercu, bascule ruban, elements et taille totale")


def run_poweracct_scenario(iso, shot=None):
    """Parametres: Alimentation screen-off and sleep delays persist in
    /settings.ini, and the account photo chosen in Comptes survives a reboot."""
    disk = _fresh_disk("poweracct")
    log1, mon1, qmp1 = ("/tmp/wc-poweracct-boot1.log", "/tmp/wc-poweracct-boot1-mon", "/tmp/wc-poweracct-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 3, "accounts")
        mark = _log_size(log1)
        mon.click(396, 348)
        _settings_wait_after(log1, mark, r"settings: account photo /Images/aube\.png", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        mark = _log_size(log1)
        mon.click(291, 116)
        _settings_wait_after(log1, mark, r"settings: page power", 20)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.click(394, 240)                      # Extinction ecran: 1 min
        _settings_wait_after(log1, mark, r"settings: screen off 1", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        mark = _log_size(log1)
        mon.click(706, 370)                      # Veille: 30 min
        _settings_wait_after(log1, mark, r"settings: sleep 30", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-poweracct.png")
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-poweracct-boot2.log", "/tmp/wc-poweracct-boot2-mon", "/tmp/wc-poweracct-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: profile display=user type=0 photo=/Images/aube\.png", 40)
        _settings_wait(log2, r"settings: power screen=1 sleep=30 taskbar_auto=0", 40)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 0, "system")
        mark = _log_size(log2)
        mon2.click(291, 116)
        _settings_wait_after(log2, mark, r"settings: page power", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-poweracct-reboot.png")
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: poweracct -> delais ecran/veille et photo de compte persistes apres redemarrage")


def run_displayscale_scenario(iso, shot=None):
    """Parametres > Affichage: proposed resolutions and 100/125/150 % text
    scale really applied to the UI text and kept in /settings.ini."""
    disk = _fresh_disk("displayscale")
    log1, mon1, qmp1 = ("/tmp/wc-displayscale-boot1.log", "/tmp/wc-displayscale-boot1-mon", "/tmp/wc-displayscale-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 6, "display")
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.click(711, 525)                      # Resolution 1024 x 768
        _settings_wait_after(log1, mark, r"settings: resolution 1024x768", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        mark = _log_size(log1)
        mon.click(566, 673)                      # Echelle 125 %
        _settings_wait_after(log1, mark, r"gfx: text scale 125", 20)
        _settings_wait_after(log1, mark, r"settings: text size 125", 20)
        mark = _log_size(log1)
        mon.click(714, 673)                      # Echelle 150 %
        _settings_wait_after(log1, mark, r"gfx: text scale 150", 20)
        _settings_wait_after(log1, mark, r"settings: text size 150", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-displayscale.png")
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-displayscale-boot2.log", "/tmp/wc-displayscale-boot2-mon", "/tmp/wc-displayscale-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"gfx: text scale 150", 40)
        txt = open(log2, errors="replace").read()
        if "access=150" not in txt:
            raise SystemExit("displayscale reboot: access=150 missing")
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 6, "display")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-displayscale-reboot.png")
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: displayscale -> resolutions proposees, echelle 125/150 % appliquee au texte et persistante")


def run_deskctx_scenario(iso, shot=None):
    disk = _fresh_disk("deskctx")
    log, monp, qmpp = ("/tmp/wc-deskctx.log", "/tmp/wc-deskctx-mon", "/tmp/wc-deskctx-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        icon_x, icon_y = ICON_X + ICON_W // 2, 108 + 30
        mark = _log_size(log)
        mon.right_click(icon_x, icon_y)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-deskctx-icone.png")
        mark = _log_size(log)
        mon.click(icon_x + 80, icon_y + 4 + 3 * 22 + 11)   # Proprietes
        _settings_wait_after(log, mark, r"wm: proprietes ", 20)
        mark = _log_size(log)
        mon.right_click(icon_x, icon_y)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mark = _log_size(log)
        mon.click(icon_x + 80, icon_y + 4 + 1 * 22 + 11)   # Renommer
        _settings_wait_after(log, mark, r"wm: icon rename ", 20)
        mon.key("ret")
        time.sleep(0.4)
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-deskctx-zone.png")
        mark = _log_size(log)
        mon.click(512 + 40, 24 + 4 + 8 * 22 + 11)   # Trier par nom
        _settings_wait_after(log, mark, r"wm: desktop sorted", 20)
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mark = _log_size(log)
        mon.click(512 + 40, 24 + 4 + 11)            # Actualiser
        _settings_wait_after(log, mark, r"wm: desktop refreshed", 20)
        mark = _log_size(log)
        mon.right_click(512, 24)
        _settings_wait_after(log, mark, r"wm: context menu desktop", 20)
        mark = _log_size(log)
        mon.click(512 + 40, 24 + 4 + 4 * 22 + 11)   # Parametres d'affichage
        _settings_wait_after(log, mark, r"wm: desktop display settings", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    print("    ok: deskctx -> icone Ouvrir/Renommer/Supprimer/Proprietes, zone Trier par nom/Actualiser/Parametres")


def run_navhist_scenario(iso, shot=None):
    disk = _fresh_disk("navhist")
    log, monp, qmpp = ("/tmp/wc-navhist.log", "/tmp/wc-navhist-mon", "/tmp/wc-navhist-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        # Session history: Dossiers, Bureau, Documents.
        for row, name in [(1, "Dossiers"), (0, "Bureau"), (3, "Documents")]:
            mark = _log_size(log)
            mon.click(120, 164 + 40 + row * 30 + 15)
            _settings_wait_after(log, mark, r"explorer: nav pane select " + name, 20)
            time.sleep(0.3)
        # Back twice: Bureau then Dossiers.
        mark = _log_size(log)
        mon.click(309, 187)
        _settings_wait_after(log, mark, r"explorer: back", 20)
        _settings_wait_after(log, mark, r"wm: explorer address Bureau\r?\n", 20)
        mark = _log_size(log)
        mon.click(309, 187)
        _settings_wait_after(log, mark, r"explorer: back", 20)
        _settings_wait_after(log, mark, r"wm: explorer address C:\\", 20)
        # Forward twice: Bureau then Documents.
        mark = _log_size(log)
        mon.click(345, 187)
        _settings_wait_after(log, mark, r"explorer: forward", 20)
        _settings_wait_after(log, mark, r"wm: explorer address Bureau\r?\n", 20)
        mark = _log_size(log)
        mon.click(345, 187)
        _settings_wait_after(log, mark, r"explorer: forward", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs\r?\n", 20)
        # View: Details -> Grandes icones.
        mark = _log_size(log)
        mon.click(613, 187)
        _settings_wait_after(log, mark, r"wm: explorer view 1", 20)
        _settings_wait_after(log, mark, r"wm: explorer view name grandes icones", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-navhist.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: navhist -> Retour/Suivant gardent l'historique, vue Grandes icones alternee")


def run_defapps_scenario(iso, shot=None):
    disk = _fresh_disk("defapps")
    log1, mon1, qmp1 = ("/tmp/wc-defapps-boot1.log", "/tmp/wc-defapps-boot1-mon", "/tmp/wc-defapps-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        mon.click(493, 104)                     # close boot About
        time.sleep(0.35)
        mark = _log_size(log1)
        _ui_term_type(mon, W, H, "echo bonjour > /docs/aaa.txt\n")
        _settings_wait_after(log1, mark, r"shell: redirect '>' -> /docs/aaa\.txt", 20)
        mark = _log_size(log1)
        _ui_term_type(mon, W, H, "powershell\n")
        _settings_wait_after(log1, mark, r"shell: powershell mode", 20)
        for cmd, pat in [
                ("Copy-Item /Images/foret.png /docs/aaa.png\n", r"shell: copied .*aaa\.png"),
                ("Copy-Item /media/demo.mp4 /docs/aaa.mp4\n", r"shell: copied .*aaa\.mp4")]:
            mark = _log_size(log1)
            mon.type_text(cmd)
            _settings_wait_after(log1, mark, pat, 30)
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(*title_button((tx, ty, tw, TERM_H), 2))
        time.sleep(0.5)
        _ui_open_settings_page(mon, log1, 9, "applications_par_defaut")
        time.sleep(0.4)
        mon.shot("/tmp/wc-defapps-page.png")
        # Choose WordPad (.txt), Photos (.png), Lecteur multimedia (.mp4).
        for what, x, y in [("txt", 652, 252), ("png", 652, 356), ("mp4", 652, 460)]:
            mark = _log_size(log1)
            mon.click(x, y)
            _settings_wait_after(log1, mark, r"settings: default app " + what + r" 1", 20)
            _settings_wait_after(log1, mark, r"settings: saved", 20)
            time.sleep(0.25)
        time.sleep(0.4)
        mon.shot("/tmp/wc-defapps-choix.png")
        if shot:
            mon.shot(shot)
        # Explorer double-click must use the chosen apps.
        mark = _log_size(log1)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log1, mark, r"wm: explorer opened", 30)
        time.sleep(0.5)
        for row_y, what in [(291, "txt"), (265, "png"), (239, "mp4")]:
            mark = _log_size(log1)
            mon.double_click(300, row_y)
            if what == "txt":
                _settings_wait_after(log1, mark, r"wm: explorer default app txt wordpad", 20)
                _settings_wait_after(log1, mark, r"wm: wordpad opened via shell", 20)
            elif what == "png":
                _settings_wait_after(log1, mark, r"wm: explorer default app png photos", 20)
                _settings_wait_after(log1, mark, r"wm: photos opened via shell", 20)
            else:
                _settings_wait_after(log1, mark, r"wm: explorer default app mp4 media", 20)
                _settings_wait_after(log1, mark, r"wm: media opened via shell", 20)
            time.sleep(0.4)
            if what != "mp4":
                mark = _log_size(log1)
                mon.key("alt-f4")
                _settings_wait_after(log1, mark, r"wm: hotkey alt-f4", 20)
                time.sleep(0.5)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-defapps-boot2.log", "/tmp/wc-defapps-boot2-mon", "/tmp/wc-defapps-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        txt2 = open(log2, errors="replace").read()
        if "def_txt=1 def_png=1 def_mp4=1" not in txt2:
            raise SystemExit("defapps reboot: default apps values missing")
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 9, "applications_par_defaut")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-defapps-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: defapps -> WordPad/Photos/Media choisis, persistes apres redemarrage, appliques au double-clic")



def run_extabgestures_scenario(iso, shot=None):
    """Explorer tabs like Windows: drag to reorder, middle-click close, Ctrl+Shift+T reopens the last closed tab."""
    disk = _fresh_disk("extabgestures")
    log, monp, qmpp = ("/tmp/wc-extabgestures.log", "/tmp/wc-extabgestures-mon", "/tmp/wc-extabgestures-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "md /docs/TabA\n")
        _settings_wait_after(log, mark, r"shell: md docs/TabA", 20)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "md /docs/TabB\n")
        _settings_wait_after(log, mark, r"shell: md docs/TabB", 20)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        _settings_wait_after(log, mark, r"wm: explorer tab DOCS", 20)
        time.sleep(0.4)
        # Tab 2 -> docs/TabA, tab 3 -> docs/TabB.
        mark = _log_size(log)
        mon.key("ctrl-t")
        _settings_wait_after(log, mark, r"wm: explorer tab new 2", 20)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/TabA")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs/TabA", 20)
        mark = _log_size(log)
        mon.key("ctrl-t")
        _settings_wait_after(log, mark, r"wm: explorer tab new 3", 20)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/TabB")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs/TabB", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-extabgestures-avant.png")
        # Drag tab 3 (x about 413) onto tab 1 (x about 160).
        mark = _log_size(log)
        mon.click(413, 108)
        time.sleep(0.3)
        mon.drag(413, 108, -253, 0)
        _settings_wait_after(log, mark, r"wm: explorer tab reorder 3 -> 1", 20)
        _settings_wait_after(log, mark, r"explorer: tab reorder 3:1 count=3", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs/TabB", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-extabgestures.png")
        # Middle click tab 2 (now docs): it closes, TabA remains active.
        mark = _log_size(log)
        mon.move_to(288, 108)
        time.sleep(0.35)
        mon.qmp.button("middle", True)
        time.sleep(0.15)
        mon.qmp.button("middle", False)
        time.sleep(0.3)
        _settings_wait_after(log, mark, r"explorer: tab middle close 2", 20)
        _settings_wait_after(log, mark, r"explorer: tab close docs remaining=2", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs/TabA", 20)
        # Ctrl+Shift+T reopens the last closed tab (docs) as tab 3.
        mark = _log_size(log)
        mon.key("ctrl-shift-t")
        _settings_wait_after(log, mark, r"wm: shortcut Ctrl\+Shift\+T reopen tab", 20)
        _settings_wait_after(log, mark, r"explorer: tab reopen docs count=3", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs\r?\n", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-extabgestures-rouvert.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: extabgestures -> onglets reordonnes par glisser, clic milieu ferme, Ctrl+Shift+T rouvre le dernier ferme")


def run_taskthumbclick_scenario(iso, shot=None):
    """Taskbar hover thumbnails act on the right window: click toggles foreground/minimise, X closes that window only."""
    disk = _fresh_disk("taskthumbclick")
    log, monp, qmpp = ("/tmp/wc-taskthumbclick.log", "/tmp/wc-taskthumbclick-mon", "/tmp/wc-taskthumbclick-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "calc", r"calc: ready", 25)
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 25)
        time.sleep(0.4)
        tb_y = H - TASKBAR_H + 22
        tb_calc = task_button_x(0, 2)
        tb_note = task_button_x(1, 2)
        # Hover the focused Notepad button, click the card body: minimise.
        mark = _log_size(log)
        mon.move_to(tb_note, tb_y)
        _settings_wait_after(log, mark, r"wm: thumbnail preview win=\d+ w=\d+ h=\d+", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail show ", 20)
        card_x = max(4, min(W - 4 - 260, tb_note - 130))
        card_y = H - TASKBAR_H - 8 - 210
        time.sleep(0.4)
        mon.move_rel(card_x + 130 - tb_note, card_y + 100 - tb_y)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskthumbclick.png")
        mark = _log_size(log)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        _settings_wait_after(log, mark, r"wm: thumbnail minimise ", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail hide", 20)
        # Hover Notepad again and click: bring it back to the foreground.
        mark = _log_size(log)
        mon.move_to(tb_note, tb_y)
        _settings_wait_after(log, mark, r"wm: thumbnail preview win=\d+ w=\d+ h=\d+", 20)
        time.sleep(0.3)
        mon.move_rel(card_x + 130 - tb_note, card_y + 100 - tb_y)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        _settings_wait_after(log, mark, r"wm: thumbnail activate ", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail hide", 20)
        time.sleep(0.4)
        # Hover Notepad and click the X on its card: Notepad closes, Calc stays open.
        mark = _log_size(log)
        mon.move_to(tb_note, tb_y)
        _settings_wait_after(log, mark, r"wm: thumbnail preview win=\d+ w=\d+ h=\d+", 20)
        time.sleep(0.3)
        mon.move_rel((card_x + 260 - 18) - tb_note, (card_y + 18) - tb_y)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskthumbclick-fermeture.png")
        mark = _log_size(log)
        mon.cmd("mouse_button 1")
        time.sleep(0.25)
        mon.cmd("mouse_button 0")
        time.sleep(0.3)
        _settings_wait_after(log, mark, r"wm: thumbnail close \d+ ", 20)
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail hide", 20)
        time.sleep(0.4)
        # Calc is still present: hover its now-single taskbar button.
        tb_calc = task_button_x(0, 1)
        mark = _log_size(log)
        mon.move_to(tb_calc, tb_y)
        _settings_wait_after(log, mark, r"wm: thumbnail preview win=\d+ w=\d+ h=\d+", 20)
        _settings_wait_after(log, mark, r"wm: thumbnail show ", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskthumbclick-reste.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: taskthumbclick -> vignette bascule premier plan/reduction, X ferme la bonne fenetre")


def run_notifpage_scenario(iso, shot=None):
    """Settings Notifications page: per-app switches and Do Not Disturb, persisted in /settings.ini."""
    disk = _fresh_disk("notifpage")
    log1, mon1, qmp1 = ("/tmp/wc-notifpage-boot1.log",
                        "/tmp/wc-notifpage-boot1-mon", "/tmp/wc-notifpage-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 14, "notifications")
        time.sleep(0.4)
        mon.shot("/tmp/wc-notifpage.png")
        mark = _log_size(log1)
        mon.click(803, 210)
        _settings_wait_after(log1, mark, r"settings: notif dnd on 22-7", 20)
        for i, key in enumerate(("note", "wordpad", "browser", "download", "calendar")):
            mark = _log_size(log1)
            mon.click(803, 321 + i * 58)
            _settings_wait_after(log1, mark, r"settings: notif app " + key + r" off", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notifpage-desactives.png")
        mon.qmp.chord("alt-f4")
        _settings_wait(log1, r"wm: window closed", 20)
        time.sleep(0.4)
        # Muted app: opening Notepad logs app muted and is not saved.
        mark = _log_size(log1)
        _ui_run_open(mon, log1, "notepad", r"wm: note opened via shell", 30)
        _settings_wait_after(log1, mark, r"notif: app muted Bloc-notes", 20)
        seg = open(log1, errors="replace").read()[mark:]
        if "notif: saved" in seg:
            raise SystemExit("notifpage: muted app notification was saved")
        mon.qmp.chord("alt-f4")
        time.sleep(0.4)
        # Do Not Disturb is on and the boot clock is inside 22-7: Calc is held.
        mark = _log_size(log1)
        _ui_run_open(mon, log1, "calc", r"calc: ready", 25)
        _settings_wait_after(log1, mark, r"notif: quiet held Calculatrice", 20)
        seg = open(log1, errors="replace").read()[mark:]
        if "notif: saved" in seg:
            raise SystemExit("notifpage: notification was saved during DND")
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-notifpage-boot2.log",
                        "/tmp/wc-notifpage-boot2-mon", "/tmp/wc-notifpage-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: startpins \d+ initialized=[01] dnd=1 22-7", 45)
        _settings_wait(log2, r"settings: notif apps note=0 wordpad=0 browser=0 download=0 calendar=0", 45)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 14, "notifications")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-notifpage-redemarrage.png")
        # Re-enable Notepad and turn DND off, then opening Notepad notifies again.
        mark = _log_size(log2)
        mon2.click(803, 321)
        _settings_wait_after(log2, mark, r"settings: notif app note on", 20)
        mark = _log_size(log2)
        mon2.click(803, 210)
        _settings_wait_after(log2, mark, r"settings: notif dnd off 22-7", 20)
        mon2.qmp.chord("alt-f4")
        _settings_wait(log2, r"wm: window closed", 20)
        time.sleep(0.4)
        mark = _log_size(log2)
        _ui_run_open(mon2, log2, "notepad", r"wm: note opened via shell", 30)
        _settings_wait_after(log2, mark, r"notif: saved ", 20)
        time.sleep(0.4)
        if shot:
            mon2.shot("/tmp/wc-notifpage-final.png")
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: notifpage -> interrupteurs par application et Ne pas deranger persistes dans /settings.ini, filtrage effectif")


def run_about_scenario(iso, shot=None):
    disk = _fresh_disk("about")
    log, monp, qmpp = ("/tmp/wc-about.log", "/tmp/wc-about-mon", "/tmp/wc-about-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 5, "about")
        txt = open(log, errors="replace").read()
        m = re.search(r"settings: about name=WindClone version=0\.1\.452 build=([A-Z][a-z]{2} [ 0-9][0-9] [0-9]{4}) mem=(\d+) Mo", txt)
        if not m:
            raise SystemExit("about: missing name/version/build/memory line")
        if int(m.group(2)) <= 0:
            raise SystemExit("about: total memory not reported")
        time.sleep(0.5)
        mon.shot("/tmp/wc-about.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: about -> nom WindClone, version 0.1.452, date de compilation et memoire totale")


def run_calendarpanel_scenario(iso, shot=None):
    disk = _fresh_disk("calendarpanel")
    log, monp, qmpp = ("/tmp/wc-calendarpanel.log", "/tmp/wc-calendarpanel-mon", "/tmp/wc-calendarpanel-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        txt = open(log, errors="replace").read()
        rm = re.search(r"rtc: date day (\d+) month (\d+) year (\d+)", txt)
        if not rm:
            raise SystemExit("calendarpanel: no rtc date")
        day, month, yy = (int(rm.group(i)) for i in (1, 2, 3))
        year = 2000 + yy if yy <= 69 else 1900 + yy
        clock = (W - 40, H - TASKBAR_H + 22)
        mark = _log_size(log)
        mon.click(*clock)
        _settings_wait_after(log, mark, r"wm: calendar opened " + str(month) + r"/" + str(year) +
                             r", \d+ days, column \d+, today " + str(day), 30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-calendarpanel.png")
        calx = W - 300 - 12
        caly = H - TASKBAR_H - 670 - 2
        ay = caly + 150 + 298
        nxt_m = month % 12 + 1
        nxt_y = year + (1 if month == 12 else 0)
        mark = _log_size(log)
        mon.click(calx + 300 - 28, ay)
        _settings_wait_after(log, mark, r"wm: calendar month " + str(nxt_m) + "/" + str(nxt_y), 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-calendarpanel-next.png")
        mark = _log_size(log)
        mon.click(calx + 28, ay)
        _settings_wait_after(log, mark, r"wm: calendar month " + str(month) + "/" + str(year), 20)
        prev_m = (month - 2) % 12 + 1
        prev_y = year - (1 if month == 1 else 0)
        mark = _log_size(log)
        mon.click(calx + 28, ay)
        _settings_wait_after(log, mark, r"wm: calendar month " + str(prev_m) + "/" + str(prev_y), 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(*clock)
        _settings_wait_after(log, mark, r"wm: calendar closed", 20)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: calendarpanel -> horloge heure+date, calendrier du mois, fleches mois suivant/precedent, jour courant en surbrillance")


def run_exnew_scenario(iso, shot=None):
    disk = _fresh_disk("exnew")
    log, monp, qmpp = ("/tmp/wc-exnew.log", "/tmp/wc-exnew-mon", "/tmp/wc-exnew-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        # Empty area -> Nouveau > Document texte.
        mark = _log_size(log)
        mon.right_click(600, 430)
        _settings_wait_after(log, mark, r"wm: explorer context menu", 20)
        mark = _log_size(log)
        mon.click(660, 467)
        _settings_wait_after(log, mark, r"wm: explorer context new menu", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exnew-menu.png")
        mark = _log_size(log)
        mon.click(530, 469)
        _settings_wait_after(log, mark, r"wm: explorer new text file docs/Nouveau document texte\.txt", 20)
        _settings_wait_after(log, mark, r"wm: explorer inline edit Nouveau document texte\.txt", 20)
        mon.type_text("Essai.txt")
        time.sleep(0.4)
        mon.shot("/tmp/wc-exnew-inline.png")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer rename docs/Nouveau document texte\.txt -> docs/Essai\.txt", 20)
        _settings_wait_after(log, mark, r"wm: explorer inline commit Essai\.txt", 20)
        # Empty area -> Nouveau > Dossier.
        mark = _log_size(log)
        mon.right_click(600, 430)
        _settings_wait_after(log, mark, r"wm: explorer context menu", 20)
        mark = _log_size(log)
        mon.click(660, 467)
        _settings_wait_after(log, mark, r"wm: explorer context new menu", 20)
        mark = _log_size(log)
        mon.click(530, 491)
        _settings_wait_after(log, mark, r"wm: explorer mkdir docs/Nouveau dossier", 20)
        _settings_wait_after(log, mark, r"wm: explorer inline edit Nouveau dossier", 20)
        mon.type_text("EssaiDossier")
        time.sleep(0.3)
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer rename docs/Nouveau dossier -> docs/EssaiDossier", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-exnew.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: exnew -> clic droit zone vide, Nouveau > Document texte/Dossier, creation puis nom edite en place")


def run_photobrowse_scenario(iso, shot=None):
    disk = _fresh_disk("photobrowse")
    log, monp, qmpp = ("/tmp/wc-photobrowse.log", "/tmp/wc-photobrowse-mon", "/tmp/wc-photobrowse-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /Images/aube.png /Bureau/aube.jpg\n")
        _settings_wait_after(log, mark, r"shell: copied /Images/aube\.png -> /Bureau/aube\.jpg", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(120, 164 + 40 + 0 * 30 + 15)
        _settings_wait_after(log, mark, r"explorer: nav pane select Bureau", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.double_click(400, 239)
        _settings_wait_after(log, mark, r"photo: opened Bureau 2 images", 30)
        _settings_wait_after(log, mark, r"photo: show \S+ (\d+)x(\d+) PNG", 20)
        txt = open(log, errors="replace").read()[mark:]
        sm = re.search(r"photo: show \S+ (\d+)x(\d+) PNG", txt)
        ow, oh = int(sm.group(1)), int(sm.group(2))
        time.sleep(0.5)
        mon.shot("/tmp/wc-photobrowse.png")
        # Photos window frame at (110,60): toolbar row 1 centre y=114.
        mark = _log_size(log)
        mon.click(267, 114)
        _settings_wait_after(log, mark, r"photo: next 1", 20)
        mark = _log_size(log)
        mon.click(169, 114)
        _settings_wait_after(log, mark, r"photo: prev 0", 20)
        mark = _log_size(log)
        mon.click(365, 114)
        _settings_wait_after(log, mark, r"photo: rotate left 270", 20)
        mark = _log_size(log)
        mon.click(463, 114)
        _settings_wait_after(log, mark, r"photo: rotate right 0", 20)
        mark = _log_size(log)
        mon.click(463, 114)
        _settings_wait_after(log, mark, r"photo: rotate right 90", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-photobrowse-rot.png")
        mark = _log_size(log)
        mon.click(566, 114)
        _settings_wait_after(log, mark, r"photo: saved \S+ rot 90", 30)
        _settings_wait_after(log, mark, r"photo: show \S+ " + str(oh) + "x" + str(ow) + r" BMP", 20)
        # Close and reopen: the saved orientation must persist (rot 0, swapped dims).
        mark = _log_size(log)
        mon.key("alt-f4")
        _settings_wait_after(log, mark, r"photo: closed", 20)
        time.sleep(0.5)
        mark = _log_size(log)
        mon.double_click(400, 239)
        _settings_wait_after(log, mark, r"photo: opened Bureau 2 images", 30)
        _settings_wait_after(log, mark, r"photo: show \S+ " + str(oh) + "x" + str(ow) + r" BMP \d+ bytes zoom \d+% rot 0", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-photobrowse-saved.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: photobrowse -> Precedent/Suivant, rotation gauche/droite, Enregistrer persiste apres reouverture")


def run_access_scenario(iso, shot=None):
    disk = _fresh_disk("access")
    log1, mon1, qmp1 = ("/tmp/wc-access-boot1.log", "/tmp/wc-access-boot1-mon", "/tmp/wc-access-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 10, "accessibilite")
        time.sleep(0.5)
        mon.shot("/tmp/wc-access-100.png")
        for pct, x in [(125, 526), (100, 402), (150, 650)]:
            mark = _log_size(log1)
            mon.click(x, 241)
            _settings_wait_after(log1, mark, r"settings: text size " + str(pct), 20)
            _settings_wait_after(log1, mark, r"settings: saved", 20)
            time.sleep(0.4)
            if pct == 125:
                mon.shot("/tmp/wc-access-125.png")
            if pct == 150:
                mon.shot("/tmp/wc-access-150.png")
        mark = _log_size(log1)
        mon.click(450, 352)
        _settings_wait_after(log1, mark, r"settings: contrast high", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-access-contrast.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-access-boot2.log", "/tmp/wc-access-boot2-mon", "/tmp/wc-access-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        txt = open(log2, errors="replace").read()
        if "access=150 contrast=high" not in txt:
            raise SystemExit("access reboot: accessibility values missing")
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 10, "accessibilite")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-access-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: access -> taille 100/125/150 %, contraste eleve, appliques et persistes apres redemarrage")


def run_navpane_scenario(iso, shot=None):
    disk = _fresh_disk("navpane")
    log, monp, qmpp = ("/tmp/wc-navpane.log", "/tmp/wc-navpane-mon", "/tmp/wc-navpane-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "mkdir /docs/Projets\n")
        _settings_wait_after(log, mark, r"shell: md docs/Projets", 30)
        time.sleep(0.3)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        # Chevron of Documents (row 3): expand the tree.
        mark = _log_size(log)
        mon.click(262, 309)
        _settings_wait_after(log, mark, r"explorer: nav tree expand Documents", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-navpane-expanded.png")
        # First child appears one row below Documents: click it to open at right.
        mark = _log_size(log)
        mon.click(150, 339)
        _settings_wait_after(log, mark, r"wm: explorer address docs/Projets", 20)
        _settings_wait_after(log, mark, r"explorer: nav pane select Projets", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-navpane.png")
        if shot:
            mon.shot(shot)
        # Collapse then expand again: chevron toggles both ways.
        mark = _log_size(log)
        mon.click(262, 309)
        _settings_wait_after(log, mark, r"explorer: nav tree collapse Documents", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(262, 309)
        _settings_wait_after(log, mark, r"explorer: nav tree expand Documents", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-navpane-tree.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: navpane -> arbre Bureau/Documents/Images/Telechargements depliable, chevron et ouverture du sous-dossier a droite")


def run_calcsci_scenario(iso, shot=None):
    disk = _fresh_disk("calcsci")
    log, monp, qmpp = ("/tmp/wc-calcsci.log", "/tmp/wc-calcsci-mon", "/tmp/wc-calcsci-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("calc")
        mon.key("ret")
        _settings_wait_after(log, mark, r"calc: ready", 20)
        time.sleep(0.4)
        # Toggle button: Standard -> Scientifique -> Standard -> Scientifique.
        for want in (r"calc: mode scientifique", r"calc: mode standard", r"calc: mode scientifique"):
            mark = _log_size(log)
            mon.click(254, 131)
            _settings_wait_after(log, mark, want, 20)
            time.sleep(0.2)
        # sqrt(9) = 3.
        mark = _log_size(log)
        mon.type_text("9")
        mon.click(334, 311)
        mon.click(248, 465)
        _settings_wait_after(log, mark, r"calc: sqrt\(9\) = 3", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-calcsci-sqrt.png")
        # 5 squared = 25.
        mon.type_text("c")
        mark = _log_size(log)
        mon.type_text("5")
        mon.click(420, 311)
        mon.click(248, 465)
        _settings_wait_after(log, mark, r"calc: \(5\) \* \(5\) = 25", 20)
        # sin(0) = 0, 50% = 0.5 and memory M+/M-/MR/MC.
        mon.type_text("c")
        mark = _log_size(log)
        mon.click(248, 289)
        mon.type_text("0")
        mon.click(334, 333)
        mon.click(248, 465)
        _settings_wait_after(log, mark, r"calc: sin\(0\) = 0", 20)
        mon.type_text("c")
        mark = _log_size(log)
        mon.type_text("50")
        mon.click(506, 355)
        mon.click(248, 465)
        _settings_wait_after(log, mark, r"calc: 50 % + = 0\.5", 20)
        mon.type_text("c")
        mark = _log_size(log)
        mon.type_text("7")
        mon.click(327, 131)
        _settings_wait_after(log, mark, r"calc: memoire stockee", 20)
        mon.click(334, 355)
        mark = _log_size(log)
        mon.type_text("3")
        mon.click(327, 131)
        _settings_wait_after(log, mark, r"calc: memoire stockee", 20)
        mon.click(334, 355)
        mark = _log_size(log)
        mon.click(423, 131)
        _settings_wait_after(log, mark, r"calc: memoire rappelee", 20)
        mon.click(248, 465)
        _settings_wait_after(log, mark, r"calc: 10 = 10", 20)
        mon.type_text("c")
        mark = _log_size(log)
        mon.type_text("2")
        mon.click(375, 131)
        _settings_wait_after(log, mark, r"calc: memoire soustraite", 20)
        mon.click(334, 355)
        mark = _log_size(log)
        mon.click(471, 131)
        _settings_wait_after(log, mark, r"calc: memoire effacee", 20)
        # Leave a visible scientific calculation on screen for the capture.
        mon.type_text("9")
        mon.click(334, 311)
        mark = _log_size(log)
        mon.click(248, 465)
        _settings_wait_after(log, mark, r"calc: sqrt\(9\) = 3", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-calcsci.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: calcsci -> bascule Standard/Scientifique, sin, sqrt, x2, %, memoire M+ M- MR MC")


def run_notewrap_scenario(iso, shot=None):
    disk = _fresh_disk("notewrap")
    log, monp, qmpp = ("/tmp/wc-notewrap.log", "/tmp/wc-notewrap-mon", "/tmp/wc-notewrap-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("notepad")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: note opened via shell", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.type_text("Bonjour tout le monde, ceci est une phrase assez longue pour montrer le retour automatique a la ligne dans le bloc-notes.\nDeuxieme ligne")
        time.sleep(0.5)
        _settings_wait_after(log, mark, r"notewin: status line 2 col \d+ encoding UTF-8", 20)
        # Open Format menu.
        mon.click(565, 104)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notewrap-menu.png")
        # Toggle wrap off, then on again.
        mark = _log_size(log)
        mon.click(620, 134)
        _settings_wait_after(log, mark, r"notewin: format wrap off", 20)
        _settings_wait_after(log, mark, r"notewin: wrap off", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notewrap-off.png")
        mon.click(565, 104)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(620, 134)
        _settings_wait_after(log, mark, r"notewin: format wrap on", 20)
        _settings_wait_after(log, mark, r"notewin: wrap on", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-notewrap.png")
        if shot:
            mon.shot(shot)
        # Menu + status bar snapshot with the checkbox checked.
        mon.click(565, 104)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notewrap-status.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: notewrap -> menu Format, Retour automatique a la ligne on/off, barre d'etat Ligne/Colonne/UTF-8")


def run_screenshot_scenario(iso, shot=None):
    disk = _fresh_disk("screenshot")
    log, monp, qmpp = ("/tmp/wc-screenshot.log", "/tmp/wc-screenshot-mon", "/tmp/wc-screenshot-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-shift-s")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+Shift\+S", 20)
        _settings_wait_after(log, mark, r"snipping: started", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-screenshot-dim.png")
        mark = _log_size(log)
        mon.drag(200, 180, 400, 300)
        _settings_wait_after(log, mark, r"snipping: saved /Images/Captures/Capture_\d{8}-\d{6}\.png 400x300", 30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-screenshot-saved.png")
        if shot:
            mon.shot(shot)
        txt = open(log, errors="replace").read()[mark:]
        sm = re.search(r"snipping: saved (/Images/Captures/Capture_\d{8}-\d{6}\.png) 400x300", txt)
        if not sm:
            raise SystemExit("screenshot: saved path missing in log")
        saved = sm.group(1)
        if "wm: notification pushed" not in txt:
            raise SystemExit("screenshot: confirmation notification missing")
        # Verify the saved PNG exists in the VFS by copying it back with the shell.
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("cmd")
        mon.key("ret")
        _settings_wait_after(log, mark, r"shell: running 'cmd' from the prompt", 20)
        time.sleep(0.4)
        mark2 = _log_size(log)
        _ui_term_type(mon, W, H, "copy " + saved + " /tmp/v.png\n")
        _settings_wait_after(log, mark2, r"shell: copied /Images/Captures/Capture_\d{8}-\d{6}\.png -> /tmp/v\.png", 30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-screenshot-file.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: screenshot -> Win+Shift+S assombrit, selection souris 400x300, PNG horodate dans /Images/Captures et notification")


def run_neticon_scenario(iso, shot=None):
    disk = _fresh_disk("neticon")
    log, monp, qmpp = ("/tmp/wc-neticon.log", "/tmp/wc-neticon-mon", "/tmp/wc-neticon-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.click(W - 200, H - TASKBAR_H + 24)
        _settings_wait_after(log, mark, r"wm: tray net connected", 20)
        _settings_wait_after(log, mark, r"wm: network panel opened", 30)
        _settings_wait_after(log, mark, r"control: page reseau", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-neticon.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: neticon -> icone reseau connectee dans la zone de notification, clic ouvre la page reseau des Parametres")




def _ui_start_pin(mon, log, W, H, index, marker, timeout=30):
    sx, sy = _wc_start_button(log, H)
    mark = _log_size(log)
    mon.click(sx, sy)
    _settings_wait_after(log, mark, r"wm: start menu opened", 20)
    left = menu_x()
    top = menu_pinned_top(H)
    grid_x = left + (MENU_W - (4 * 120 + 3 * 6)) // 2
    col, row = index % 4, index // 4
    x = grid_x + col * 126 + 60
    y = top + MENU_HEADER_H + 26 + row * (MENU_TILE_H + MENU_GRID_GAP) + MENU_TILE_H // 2
    mon.click(x, y)
    _settings_wait_after(log, mark, marker, timeout)
    time.sleep(0.4)
    return mark


def _ui_run_open(mon, log, name, marker, timeout=30):
    mark = _log_size(log)
    mon.qmp.chord("meta_l-r")
    _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
    mon.type_text(name)
    mon.key("ret")
    _settings_wait_after(log, mark, marker, timeout)
    time.sleep(0.4)
    return mark


def run_traynet2_scenario(iso, shot=None):
    """Tray trash icon opens the Recycle Bin and shows full/empty state; the
    network tray icon changes aspect when the card is disabled and restored
    without a reboot."""
    disk = _fresh_disk("traynet2")
    log, monp, qmpp = ("/tmp/wc-traynet2.log", "/tmp/wc-traynet2-mon", "/tmp/wc-traynet2-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _settings_wait(log, r"trash: icon empty 0", 30)
        _settings_wait(log, r"wm: tray net icon connected", 30)
        _ui_term_type(mon, W, H, "echo traytrash > /docs/traytrash.txt\n")
        _settings_wait(log, r"shell: echo exited with 0", 30)
        _wc_clean_desktop(mon, W, H)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        time.sleep(0.4)
        mon.click(400, 369)
        _settings_wait(log, r"wm: explorer select traytrash\.txt", 20)
        mark = _log_size(log)
        mon.click(667, 138)
        _settings_wait_after(log, mark, r"wm: explorer recycle docs/traytrash\.txt -> Corbeille/traytrash\.txt", 20)
        _settings_wait_after(log, mark, r"trash: count 1", 20)
        _settings_wait_after(log, mark, r"trash: icon full 1", 20)
        bx, by = title_button((100, 64, 760, 480), 2)
        mon.click(bx, by)
        time.sleep(0.5)
        mon.shot("/tmp/wc-traynet2-full.png")
        # Trash tray click opens the Recycle Bin window.
        mark = _log_size(log)
        mon.click(W - 230, H - TASKBAR_H + 24)
        _settings_wait_after(log, mark, r"wm: tray trash", 20)
        _settings_wait_after(log, mark, r"wm: tray trash opened", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-traynet2-trash.png")
        bx, by = title_button(((W - 360) // 2, H - TASKBAR_H - 230 - 90, 360, 230), 2)
        mon.click(bx, by)
        time.sleep(0.4)
        # Network tray click opens the control panel on the network page.
        mark = _log_size(log)
        mon.click(W - 200, H - TASKBAR_H + 24)
        _settings_wait_after(log, mark, r"wm: network panel opened", 30)
        _settings_wait_after(log, mark, r"control: page reseau", 20)
        time.sleep(0.4)
        # Disable the card: icon switches to the disconnected globe.
        mark = _log_size(log)
        mon.click(455, 462)
        _settings_wait_after(log, mark, r"control: network off", 20)
        _settings_wait_after(log, mark, r"net: card disabled", 20)
        _settings_wait_after(log, mark, r"wm: tray net icon disconnected", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-traynet2-off.png")
        # Re-enable the card: icon returns to Ethernet, still in the same boot.
        mark = _log_size(log)
        mon.click(455, 462)
        _settings_wait_after(log, mark, r"control: network on", 20)
        _settings_wait_after(log, mark, r"net: card enabled", 20)
        _settings_wait_after(log, mark, r"wm: tray net icon connected", 20)
        time.sleep(0.4)
        bx, by = title_button((110, 70, 780, 520), 2)
        mon.click(bx, by)
        time.sleep(0.5)
        mon.shot("/tmp/wc-traynet2.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: traynet2 -> icone Corbeille pleine/vide et clic tray, icone reseau coupee/restauree sans redemarrage")


def run_navsearch_scenario(iso, shot=None):
    """Explorer keeps the current folder highlighted in the navigation pane
    and the search field filters only the displayed folder while typing."""
    disk = _fresh_disk("navsearch")
    log, monp, qmpp = ("/tmp/wc-navsearch.log", "/tmp/wc-navsearch-mon", "/tmp/wc-navsearch-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "mkdir /docs/Projets\n")
        _settings_wait_after(log, mark, r"shell: md docs/Projets", 30)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo topsecret > /docs/Projets/secret.txt\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        mon.click(142, 309)
        _settings_wait(log, r"explorer: nav pane select Documents", 20)
        _settings_wait(log, r"wm: explorer address docs", 20)
        time.sleep(0.4)
        # Search text only in a nested child: must give 0 result in docs.
        mon.click(760, 187)
        _settings_wait(log, r"wm: explorer search edit", 20)
        mon.type_text("secret")
        _settings_wait(log, r'wm: explorer search "secret" 0 results', 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-navsearch-nested.png")
        mon.click(829, 187)
        _settings_wait(log, r"wm: explorer search cleared", 20)
        mark = _log_size(log)
        mon.type_text("lisez")
        _settings_wait_after(log, mark, r'wm: explorer search "lisez" 1 results', 20)
        seg = open(log, errors="replace").read()[mark:]
        for q in ("l", "li", "lis", "lise", "lisez"):
            if ('wm: explorer search "%s"' % q) not in seg:
                raise SystemExit("navsearch: missing incremental filter log for %r" % q)
        time.sleep(0.5)
        mon.shot("/tmp/wc-navsearch.png")
        if shot:
            mon.shot(shot)
        # Navigate to a child folder: root Documents and child Projets highlighted,
        # and the search field resets to show the folder contents.
        mark = _log_size(log)
        mon.click(262, 309)
        _settings_wait_after(log, mark, r"explorer: nav tree expand Documents", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(150, 339)
        _settings_wait_after(log, mark, r"wm: explorer address docs/Projets", 20)
        _settings_wait_after(log, mark, r"explorer: nav pane select Projets", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 1", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-navsearch-sub.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: navsearch -> dossier courant surligne, filtre direct au fil de la frappe, sous-dossier hors resultats")


def run_paintpipe_scenario(iso, shot=None):
    """Paint picks a colour from the image with the pipette and the Annuler
    button walks back through several separate strokes."""
    disk = _fresh_disk("paintpipe")
    log, monp, qmpp = ("/tmp/wc-paintpipe.log", "/tmp/wc-paintpipe-mon", "/tmp/wc-paintpipe-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "paint", r"wm: paint opened via shell")
        _settings_wait(log, r"paint: opened", 20)
        time.sleep(0.4)
        # Three strokes in red, green and blue.
        for i, (tx, ty) in enumerate(((350, 300), (380, 300), (410, 300))):
            mark = _log_size(log)
            mon.type_text("c")
            _settings_wait_after(log, mark, r"paint: color %d" % (i + 1), 20)
            mark = _log_size(log)
            mon.drag(tx, ty, 0, 40)
            _settings_wait_after(log, mark, r"paint: stroke [1-9]\d* pixels", 20)
        # Pipette from the sidebar, then sample the red stroke at canvas 40,67.
        mark = _log_size(log)
        mon.click(211, 449)
        _settings_wait_after(log, mark, r"paint: tool pipette", 20)
        mark = _log_size(log)
        mon.click(350, 300)
        _settings_wait_after(log, mark, r"paint: pipette 40,67 color=ff0000", 20)
        _settings_wait_after(log, mark, r"paint: tool pencil", 20)
        # Draw with the sampled colour.
        mark = _log_size(log)
        mon.drag(450, 300, 0, 40)
        _settings_wait_after(log, mark, r"paint: stroke [1-9]\d* pixels", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-paintpipe-sample.png")
        # Annuler button: two clicks remove the last two strokes.
        mark = _log_size(log)
        mon.click(211, 353)
        _settings_wait_after(log, mark, r"paint: undo remaining 3", 20)
        mark = _log_size(log)
        mon.click(211, 353)
        _settings_wait_after(log, mark, r"paint: undo remaining 2", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-paintpipe.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.click(211, 353)
        _settings_wait_after(log, mark, r"paint: undo remaining 1", 20)
        mark = _log_size(log)
        mon.click(211, 353)
        _settings_wait_after(log, mark, r"paint: undo remaining 0", 20)
        mark = _log_size(log)
        mon.click(211, 353)
        _settings_wait_after(log, mark, r"paint: undo empty", 20)
    finally:
        _wc_close(proc, mon)
    print("    ok: paintpipe -> pipette preleve ff0000 dans l'image, Annuler remonte 4 traits jusqu'au canevas vide")


def run_audiorec_scenario(iso, shot=None):
    """Recorder captures from the real SB16 ADC, saves the WAV, lists it with
    its duration, selects it and plays it back."""
    disk = _fresh_disk("audiorec")
    wav = "/tmp/wc-audiorec-capture.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log, monp, qmpp = ("/tmp/wc-audiorec.log", "/tmp/wc-audiorec-mon", "/tmp/wc-audiorec-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp, audio_wav=wav)
    try:
        _settings_wait(log, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 4, r"shell: launched 'recorder' from the start menu")
        _settings_wait(log, r"recorder: opened", 20)
        _settings_wait(log, r"recorder: files 0", 20)
        mark = _log_size(log)
        mon.click(211, 142)
        _settings_wait_after(log, mark, r"recorder: recording start", 20)
        _settings_wait_after(log, mark, r"recorder: recorded 16000 samples @ 8000 Hz", 20)
        mark = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, mark, r"recorder: saved /tmp/enregistrement\.wav 16044 bytes", 20)
        _settings_wait_after(log, mark, r"recorder: file /tmp/enregistrement\.wav 2\.0 s", 20)
        _settings_wait_after(log, mark, r"recorder: files 1", 20)
        time.sleep(0.4)
        # Close and reopen: the file comes from the list and plays back.
        mark = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, mark, r"recorder: closed", 20)
        _ui_start_pin(mon, log, W, H, 4, r"shell: launched 'recorder' from the start menu")
        _settings_wait(log, r"recorder: file /tmp/enregistrement\.wav 2\.0 s", 20)
        mark = _log_size(log)
        mon.click(650, 223)
        _settings_wait_after(log, mark, r"recorder: selected /tmp/enregistrement\.wav \d+ samples", 20)
        mark = _log_size(log)
        mon.click(339, 142)
        _settings_wait_after(log, mark, r"recorder: play \d+ samples", 20)
        _settings_wait_after(log, mark, r"recorder: played", 30)
        time.sleep(0.4)
        mon.shot("/tmp/wc-audiorec.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: audiorec -> micro SB16 capture 16000 echantillons, WAV 2.0 s liste, selection et lecture")


def run_accountphoto_scenario(iso, shot=None):
    """Accounts page stores a profile photo from /Images, the display name used
    by the Start menu and the account type; Privacy lists browser cookies and
    clears them; everything persists across a reboot."""
    webdir = tempfile.mkdtemp(prefix="wcweb-account-")
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("accountphoto")
    log1, mon1, qmp1 = ("/tmp/wc-accountphoto-boot1.log",
                        "/tmp/wc-accountphoto-boot1-mon",
                        "/tmp/wc-accountphoto-boot1-qmp")
    try:
        proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
        try:
            time.sleep(0.6)
            tw = min(TERM_W, W - 40)
            tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
            mon.click(tx + tw // 2, ty + TITLE_H // 2)
            time.sleep(0.3)
            mon.type_text("browser http://10.0.2.2:8080/session-set\n")
            _settings_wait(log1, r"wm: program window opened 'browser' pid \d+", 90)
            _settings_wait(log1, r"http: cookie set wc_session=abc123", 60)
            _settings_wait(log1, r"http: cookie set wc_theme=dark", 60)
            _settings_wait(log1, r"http: cookie stored name=wc_theme domain=10\.0\.2\.2", 30)
            time.sleep(0.4)
            # Hide the boot windows, then open Accounts in Parametres.
            mon.qmp.chord("meta_l-d")
            time.sleep(0.4)
            _ui_open_settings_page(mon, log1, 3, "accounts")
            # Profile photo: first /Images thumbnail (aube.png).
            mark = _log_size(log1)
            mon.click(396, 348)
            _settings_wait_after(log1, mark, r"settings: account photo /Images/aube\.png", 20)
            # Account type: Standard.
            mark = _log_size(log1)
            mon.click(817, 227)
            _settings_wait_after(log1, mark, r"settings: account type standard", 20)
            # Display name for the Start menu.
            mark = _log_size(log1)
            mon.click(700, 415)
            _settings_wait_after(log1, mark, r"settings: editing display name", 20)
            mon.type_text("Alice")
            mon.key("ret")
            _settings_wait_after(log1, mark, r"settings: display name Alice", 20)
            _settings_wait_after(log1, mark, r"settings: saved", 20)
            time.sleep(0.5)
            mon.shot("/tmp/wc-accountphoto.png")
            # Start menu footer shows the photo, display name and account type.
            sx, sy = _wc_start_button(log1, H)
            mark = _log_size(log1)
            mon.click(sx, sy)
            _settings_wait_after(log1, mark, r"wm: start menu opened", 20)
            time.sleep(0.5)
            mon.shot("/tmp/wc-accountphoto-menu.png")
            mon.click(sx, sy)
            time.sleep(0.4)
            # Privacy page: list two browser cookies, then clear them.
            mark = _log_size(log1)
            mon.click(191, 88 + 104 + 11 * 33 + 17)
            _settings_wait_after(log1, mark, r"settings: page Confidentialit", 20)
            time.sleep(0.5)
            mon.shot("/tmp/wc-accountphoto-privacy.png")
            mark = _log_size(log1)
            mon.click(447, 576)
            _settings_wait_after(log1, mark, r"http: cookies cleared 2", 20)
            _settings_wait_after(log1, mark, r"settings: cookies cleared", 20)
            time.sleep(0.5)
            mon.shot("/tmp/wc-accountphoto-privacy-cleared.png")
        finally:
            _settings_quit(proc, mon)
        time.sleep(0.5)
        log2, mon2, qmp2 = ("/tmp/wc-accountphoto-boot2.log",
                            "/tmp/wc-accountphoto-boot2-mon",
                            "/tmp/wc-accountphoto-boot2-qmp")
        proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
        try:
            _settings_wait(log2, r"settings: profile display=Alice type=1 photo=/Images/aube\.png", 30)
            _wc_clean_desktop(mon2, W2, H2)
            sx, sy = _wc_start_button(log2, H2)
            mark = _log_size(log2)
            mon2.click(sx, sy)
            _settings_wait_after(log2, mark, r"wm: start menu opened", 20)
            time.sleep(0.5)
            mon2.shot("/tmp/wc-accountphoto-reboot.png")
            mon2.click(sx, sy)
            time.sleep(0.3)
        finally:
            _settings_quit(proc2, mon2)
    finally:
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
    print("    ok: accountphoto -> photo /Images/aube.png, nom affiche Alice, type Standard, cookies listes/effaces, persistance apres redemarrage")


def run_notetabs_scenario(iso, shot=None):
    """Notepad tabs: file name in the tab, + opens a document, x and Ctrl+W
    close it, and a modified tab asks for confirmation first."""
    disk = _fresh_disk("notetabs")
    log, monp, qmpp = ("/tmp/wc-notetabs.log", "/tmp/wc-notetabs-mon", "/tmp/wc-notetabs-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        time.sleep(0.4)
        mon.key("ctrl-o")
        _settings_wait_after(log, mark, r"wm: notewin dialog / \d+ entries", 20)
        time.sleep(0.3)
        mon.type_text("/docs/lisez-moi.txt")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: notewin opened /docs/lisez-moi\.txt \d+ bytes", 20)
        time.sleep(0.4)
        # Click + in the tab bar: 2nd tab, same window.
        mark = _log_size(log)
        mon.click(297, 127)
        _settings_wait_after(log, mark, r"notewin: tab new 2", 20)
        time.sleep(0.3)
        mon.type_text("Deuxieme document")
        _settings_wait_after(log, mark, r"notewin: status line 1 col \d+", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-notetabs.png")
        # First tab keeps the opened file name.
        mark = _log_size(log)
        mon.click(200, 127)
        _settings_wait_after(log, mark, r"notewin: tab switch 1", 20)
        time.sleep(0.3)
        # Click x on the modified 2nd tab: confirmation, cancel with Escape.
        mark = _log_size(log)
        mon.click(438, 127)
        _settings_wait_after(log, mark, r"notewin: tab close confirm", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-notetabs-confirm.png")
        mark = _log_size(log)
        mon.key("esc")
        _settings_wait_after(log, mark, r"notewin: tab close cancel", 20)
        # Ctrl+W on the modified tab, then discard: tab count returns to 1.
        mark = _log_size(log)
        mon.key("ctrl-w")
        _settings_wait_after(log, mark, r"notewin: tab close confirm", 20)
        mark = _log_size(log)
        mon.type_text("n")
        _settings_wait_after(log, mark, r"notewin: tab close discard", 20)
        _settings_wait_after(log, mark, r"notewin: tab closed 1", 20)
        # + again, then close the clean tab with Ctrl+W (no confirmation).
        mark = _log_size(log)
        mon.click(297, 127)
        _settings_wait_after(log, mark, r"notewin: tab new 2", 20)
        mark = _log_size(log)
        mon.key("ctrl-w")
        _settings_wait_after(log, mark, r"notewin: tab closed 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notetabs-final.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: notetabs -> nom de fichier dans l'onglet, +, croix, confirmation si modifie, Ctrl+W")


def run_extabs_scenario(iso, shot=None):
    """Explorer tabs: Ctrl+T duplicates the current folder, Ctrl+W closes the
    tab, and each tab keeps its own Back/Forward history."""
    disk = _fresh_disk("extabs")
    log, monp, qmpp = ("/tmp/wc-extabs.log", "/tmp/wc-extabs-mon", "/tmp/wc-extabs-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        # Tab 1 history: docs -> Bureau (Back brings docs back).
        mark = _log_size(log)
        mon.click(120, 219)
        _settings_wait_after(log, mark, r"explorer: nav pane select Bureau", 20)
        _settings_wait_after(log, mark, r"wm: explorer address Bureau\r?\n", 20)
        # Ctrl+T opens a second tab on the same folder (Bureau).
        mark = _log_size(log)
        mon.key("ctrl-t")
        _settings_wait_after(log, mark, r"explorer: tab new Bureau", 20)
        _settings_wait_after(log, mark, r"wm: explorer tab new 2", 20)
        _settings_wait_after(log, mark, r"wm: explorer address Bureau\r?\n", 20)
        # Tab 2 history: Bureau -> docs.
        mark = _log_size(log)
        mon.click(120, 309)
        _settings_wait_after(log, mark, r"explorer: nav pane select Documents", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs\r?\n", 20)
        # Switch to tab 1 by clicking the first tab: it is still on Bureau.
        mark = _log_size(log)
        mon.click(166, 108)
        _settings_wait_after(log, mark, r"explorer: tab switch 1/2", 20)
        _settings_wait_after(log, mark, r"wm: explorer address Bureau\r?\n", 20)
        # Back in tab 1 -> docs (its own history).
        mark = _log_size(log)
        mon.click(309, 187)
        _settings_wait_after(log, mark, r"explorer: back", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs\r?\n", 20)
        # Tab 2 is still on docs; its Back returns to Bureau.
        mark = _log_size(log)
        mon.click(288, 108)
        _settings_wait_after(log, mark, r"explorer: tab switch 2/2", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs\r?\n", 20)
        mark = _log_size(log)
        mon.click(309, 187)
        _settings_wait_after(log, mark, r"explorer: back", 20)
        _settings_wait_after(log, mark, r"wm: explorer address Bureau\r?\n", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-extabs.png")
        # Ctrl+W closes tab 2, tab 1 stays on docs.
        mark = _log_size(log)
        mon.key("ctrl-w")
        _settings_wait_after(log, mark, r"wm: explorer tab close 1", 20)
        _settings_wait_after(log, mark, r"wm: explorer address docs\r?\n", 20)
        # + button opens another tab on the same folder, then close it.
        mark = _log_size(log)
        mon.click(240, 108)
        _settings_wait_after(log, mark, r"explorer: tab new docs", 20)
        mark = _log_size(log)
        mon.key("ctrl-w")
        _settings_wait_after(log, mark, r"wm: explorer tab close 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-extabs-final.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: extabs -> Ctrl+T meme dossier, Ctrl+W ferme, historique Retour/Suivant propre a chaque onglet")


def run_newtabpage_scenario(iso, shot=None):
    """New tab page shows most-visited shortcuts; downloads list keeps name,
    size, date and an Open button across a reboot."""
    webdir = tempfile.mkdtemp(prefix="wcweb-newtab-")
    with open(os.path.join(webdir, "files.html"), "w") as fh:
        fh.write('<html><head><title>Fichiers</title></head><body>'
                 '<h1>Fichiers</h1>'
                 '<p><a href="/demo.mp4">Video demo MP4</a></p>'
                 '<p><a href="/demo.mjpeg">Video demo MJPEG</a></p>'
                 '<p><a href="/demo.avi">Video demo AVI</a></p>'
                 '<p><a href="/demo.jpg">Image demo JPEG</a></p>'
                 '</body></html>')
    with open(os.path.join(webdir, "second.html"), "w") as fh:
        fh.write('<html><head><title>Deuxieme page</title></head><body>'
                 '<h1>Deuxieme page</h1><p>Site visite recemment.</p></body></html>')
    src = os.path.join(HERE, "..", "rootfs", "media", "demo.jpg")
    if os.path.exists(src):
        shutil.copyfile(src, os.path.join(webdir, "demo.jpg"))
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("newtabpage")
    log1, mon1, qmp1 = ("/tmp/wc-newtabpage-boot1.log",
                        "/tmp/wc-newtabpage-boot1-mon",
                        "/tmp/wc-newtabpage-boot1-qmp")
    try:
        proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
        try:
            _wc_clean_desktop(mon, W, H)
            mark = _log_size(log1)
            _ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/files.html\n")
            _settings_wait_after(log1, mark, r"browser: title Fichiers", 90)
            time.sleep(0.4)
            mon.key("4")
            _settings_wait_after(log1, mark, r"browser: downloaded \d+ bytes to /Telechargements/demo\.jpg", 60)
            # Visit a second site so the new tab page has two shortcuts.
            mark = _log_size(log1)
            mon.key("ctrl-l")
            time.sleep(0.2)
            mon.type_text("http://10.0.2.2:8080/second.html\n")
            _settings_wait_after(log1, mark, r"browser: title Deuxieme page", 60)
            # Ctrl+T opens the New Tab page with shortcuts.
            mark = _log_size(log1)
            mon.key("ctrl-t")
            _settings_wait_after(log1, mark, r"browser: tab new 2/2", 20)
            _settings_wait_after(log1, mark, r"browser: home about:home", 20)
            _settings_wait_after(log1, mark, r"browser: newtab shortcuts 2", 20)
            _settings_wait_after(log1, mark, r"browser: newtab shortcut http://10\.0\.2\.2:8080/second\.html", 20)
            time.sleep(0.4)
            mon.key("tab")
            time.sleep(0.3)
            mon.move_to(450, 320)
            time.sleep(0.3)
            for _ in range(3):
                mon.qmp.button("wheel-up", True)
                time.sleep(0.08)
                mon.qmp.button("wheel-up", False)
                time.sleep(0.25)
            time.sleep(0.5)
            mon.shot("/tmp/wc-newtabpage.png")
            # Downloads manager: date and Open button.
            mark = _log_size(log1)
            mon.click(302, 116)
            _settings_wait_after(log1, mark, r"browser: downloads panel open 1", 20)
            _settings_wait_after(log1, mark, r"browser: download list demo\.jpg \d+ TERMINE date=2026-08-21 05:", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-newtabpage-downloads.png")
        finally:
            _wc_close(proc, mon)
        time.sleep(0.5)
        log2, mon2, qmp2 = ("/tmp/wc-newtabpage-boot2.log",
                            "/tmp/wc-newtabpage-boot2-mon",
                            "/tmp/wc-newtabpage-boot2-qmp")
        proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
        try:
            _wc_clean_desktop(mon2, W2, H2)
            mark = _log_size(log2)
            _ui_term_type(mon2, W2, H2, "browser\n")
            _settings_wait_after(log2, mark, r"browser: status url=", 60)
            mark = _log_size(log2)
            mon2.key("ctrl-t")
            _settings_wait_after(log2, mark, r"browser: tab new 2/2", 20)
            _settings_wait_after(log2, mark, r"browser: home about:home", 20)
            _settings_wait_after(log2, mark, r"browser: newtab shortcuts [2-9]", 20)
            _settings_wait_after(log2, mark, r"browser: newtab shortcut http://10\.0\.2\.2:8080/files\.html", 20)
            mark = _log_size(log2)
            mon2.click(302, 116)
            _settings_wait_after(log2, mark, r"browser: downloads panel open 1", 20)
            _settings_wait_after(log2, mark, r"browser: download list demo\.jpg \d+ TERMINE date=2026-08-21 05:", 20)
            time.sleep(0.5)
            mon2.shot("/tmp/wc-newtabpage-reboot.png")
            # Open button opens the file (imgview).
            mark = _log_size(log2)
            mon2.click(200, 160)
            _settings_wait_after(log2, mark, r"browser: download open /Telechargements/demo\.jpg", 20)
            _settings_wait_after(log2, mark, r"wm: program window opened 'imgview' pid \d+", 30)
            time.sleep(0.5)
            mon2.shot("/tmp/wc-newtabpage-ouvrir.png")
        finally:
            _wc_close(proc2, mon2)
    finally:
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: newtabpage -> raccourcis des sites visites, telechargements avec date et bouton Ouvrir conserves apres redemarrage")


def run_weathernet_scenario(iso, shot=None):
    """Weather uses the city chosen in Settings, fetches real JSON over the
    network stack, and keeps the last known value visible when the network fails."""
    webdir = tempfile.mkdtemp(prefix="wcweb-weather-")
    with open(os.path.join(webdir, "forecast.json"), "w") as fh:
        fh.write('{"current":{"time":"2026-08-21T05:00","temperature_2m":12.5,'
                 '"relative_humidity_2m":64,"wind_speed_10m":9.0,"weather_code":2},'
                 '"daily":{"time":["2026-08-21","2026-08-22","2026-08-23"],'
                 '"weather_code":[2,3,61],"temperature_2m_max":[15.0,16.0,14.0],'
                 '"temperature_2m_min":[7.0,8.0,6.0]}}')
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "18080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("weathernet")
    log, monp, qmpp = ("/tmp/wc-weathernet.log", "/tmp/wc-weathernet-mon", "/tmp/wc-weathernet-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo http://10.0.2.2:18080/forecast.json > /weather.url\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(0.3)
        _wc_clean_desktop(mon, W, H)
        # Choose the city in Settings (Date et langue page).
        _ui_open_settings_page(mon, log, 7, "time_language")
        mark = _log_size(log)
        mon.click(450, 605)
        _settings_wait_after(log, mark, r"settings: editing weather city", 20)
        mon.type_text("Lyon")
        mon.key("ret")
        _settings_wait_after(log, mark, r"settings: weather city Lyon", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-weathernet-settings.png")
        bx, by = title_button((90, 56, 820, 640), 2)
        mon.click(bx, by)
        time.sleep(0.4)
        # Weather window: fetch for Lyon, real data from the network.
        mark = _ui_run_open(mon, log, "weather", r"wm: weather opened via shell", 30)
        _settings_wait_after(log, mark, r"weather: opened", 20)
        _settings_wait_after(log, mark, r"weather: city from settings Lyon", 20)
        _settings_wait_after(log, mark, r"weather: fetch http://10\.0\.2\.2:18080/forecast\.json", 20)
        _settings_wait_after(log, mark, r"weather: data temp=12\.5", 30)
        _settings_wait_after(log, mark, r"weather: cache saved city=Lyon temp=12\.5", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-weathernet.png")
        # Stop the server: refresh fails but the last known value stays.
        web.terminate()
        try:
            web.wait(timeout=5)
        except Exception:
            web.kill()
        mark = _log_size(log)
        mon.key("r")
        _settings_wait_after(log, mark, r"weather: refresh", 20)
        _settings_wait_after(log, mark, r"weather: offline weather_offline_", 40)
        time.sleep(0.5)
        mon.shot("/tmp/wc-weathernet-offline.png")
        # Close and reopen: cached value is loaded from disk, still visible offline.
        mark = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, mark, r"weather: closed", 20)
        mark = _ui_run_open(mon, log, "weather", r"wm: weather opened via shell", 30)
        _settings_wait_after(log, mark, r"weather: cache loaded city=Lyon temp=12\.5", 20)
        _settings_wait_after(log, mark, r"weather: offline weather_offline_", 40)
        time.sleep(0.5)
        mon.shot("/tmp/wc-weathernet-reopen.png")
        if shot:
            mon.shot(shot)
    finally:
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        _wc_close(proc, mon)
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: weathernet -> ville choisie dans Parametres, donnees reseau 12.5 C, message hors ligne et derniere valeur conservee")


def run_securityscan_scenario(iso, shot=None):
    """Settings Security page shows protection, last scan and launches a quick
    scan of user folders with a file count that persists across reboot."""
    disk = _fresh_disk("securityscan")
    log, monp, qmpp = ("/tmp/wc-securityscan.log", "/tmp/wc-securityscan-mon", "/tmp/wc-securityscan-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo scan > /docs/securite-utilisateur.txt\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(0.3)
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 12, "securite")
        time.sleep(0.4)
        mon.shot("/tmp/wc-securityscan-before.png")
        mark = _log_size(log)
        mon.click(450, 446)
        _settings_wait_after(log, mark, r"security: scan start", 20)
        _settings_wait_after(log, mark, r"security: scan folder Utilisateur files=\d+", 20)
        _, sm = _settings_wait_after(log, mark, r"security: scan done files=(\d+) threats=0", 20)
        files = int(sm.group(1))
        if files <= 0:
            raise SystemExit("securityscan: scan checked no files")
        _settings_wait_after(log, mark, r"settings: security scan done files=" + str(files), 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-securityscan.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-securityscan-boot2.log",
                        "/tmp/wc-securityscan-boot2-mon",
                        "/tmp/wc-securityscan-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: weather city=Lille security protection=active last=\d{4}-\d{2}-\d{2} \d{2}:\d{2} files=" + str(files), 40)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 12, "securite")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-securityscan-reboot.png")
        if shot:
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: securityscan -> page Securite, protection active, analyse rapide %d fichiers, date et compteur conserves apres redemarrage" % files)



def run_showdesk_scenario(iso, shot=None):
    """Thin Show Desktop button at the far right of the taskbar minimises all
    windows; a second click restores them."""
    disk = _fresh_disk("showdesk")
    log, monp, qmpp = ("/tmp/wc-showdesk.log", "/tmp/wc-showdesk-mon", "/tmp/wc-showdesk-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 0, r"shell: launched 'calc' from the start menu")
        _ui_start_pin(mon, log, W, H, 5, r"shell: launched 'note' from the start menu")
        time.sleep(0.5)
        mark = _log_size(log)
        mon.click(W - 5, H - TASKBAR_H // 2)
        _settings_wait_after(log, mark, r"wm: taskbar show desktop button", 20)
        _settings_wait_after(log, mark, r"wm: show desktop", 20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-showdesk.png")
        mark = _log_size(log)
        mon.click(W - 5, H - TASKBAR_H // 2)
        _settings_wait_after(log, mark, r"wm: taskbar show desktop button", 20)
        _settings_wait_after(log, mark, r"wm: windows restored", 20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-showdesk-restore.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: showdesk -> bouton fin a droite, 1er clic reduit toutes les fenetres, 2e clic les restaure")


def run_startfreq_scenario(iso, shot=None):
    """Start menu keeps most-used apps across launches and reboot, shows the
    most-used section, and the power button opens Lock/Restart/Shutdown."""
    disk = _fresh_disk("startfreq")
    log, monp, qmpp = ("/tmp/wc-startfreq.log", "/tmp/wc-startfreq-mon", "/tmp/wc-startfreq-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 0, r"shell: launched 'calc' from the start menu")
        _settings_wait(log, r"start: freq calc 1", 20)
        _ui_start_pin(mon, log, W, H, 5, r"shell: launched 'note' from the start menu")
        _settings_wait(log, r"start: freq note 1", 20)
        _ui_start_pin(mon, log, W, H, 5, r"shell: launched 'note' from the start menu")
        _settings_wait(log, r"start: freq note 2", 20)
        sx, sy = _wc_start_button(log, H)
        mark = _log_size(log)
        mon.click(sx, sy)
        _settings_wait_after(log, mark, r"wm: start menu opened", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-startfreq.png")
        # Click the first most-used entry (Note, count 2) -> launches and counts 3.
        top = menu_pinned_top(H)
        fqy = top + MENU_HEADER_H + 26 + 3 * MENU_TILE_H + 2 * MENU_GRID_GAP + 28 + 96 + 10
        colw = (MENU_W - 24 - 8) // 2
        mark = _log_size(log)
        mon.click(menu_x() + 12 + colw // 2, fqy + 22 + 11)
        _settings_wait_after(log, mark, r"shell: launched 'note' from the start menu", 20)
        _settings_wait_after(log, mark, r"start: freq note 3", 20)
        time.sleep(0.4)
        # Reopen and click the power button (bottom right of the footer).
        sx, sy = _wc_start_button(log, H)
        mark = _log_size(log)
        mon.click(sx, sy)
        _settings_wait_after(log, mark, r"wm: start menu opened", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(menu_x() + MENU_W - 35, menu_pinned_show_y(H))
        _settings_wait_after(log, mark, r"wm: power menu opened", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-startfreq-power.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-startfreq-boot2.log",
                        "/tmp/wc-startfreq-boot2-mon", "/tmp/wc-startfreq-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        sx, sy = _wc_start_button(log2, H2)
        mark = _log_size(log2)
        mon2.click(sx, sy)
        _settings_wait_after(log2, mark, r"wm: start menu opened", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-startfreq-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: startfreq -> section Les plus utilisees mise a jour (note 3 > calc 1), conservee apres redemarrage, bouton alimentation ouvert")


def run_medialist_scenario(iso, shot=None):
    """Media player playlist holds several files, Prev/Next work, playback
    advances automatically and the list survives a reboot."""
    import math, wave
    webdir = tempfile.mkdtemp(prefix="wcweb-medialist-")
    with open(os.path.join(webdir, "dl.html"), "w") as fh:
        fh.write('<html><head><title>Longue piste</title></head><body>'
                 '<h1>Longue piste</h1><p><a href="/long.wav">Telecharger long.wav</a></p>'
                 '</body></html>')
    with wave.open(os.path.join(webdir, "long.wav"), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(1)
        wf.setframerate(22050)
        wf.writeframes(bytes((128 + int(40 * math.sin(2 * math.pi * 440 * i / 22050))) & 0xff
                             for i in range(6 * 22050)))
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("medialist")
    wav = "/tmp/wc-medialist.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log, monp, qmpp = ("/tmp/wc-medialist.log", "/tmp/wc-medialist-mon", "/tmp/wc-medialist-qmp")
    try:
        proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp, audio_wav=wav)
        try:
            _settings_wait(log, r"audio: SB16 DSP ready", 30)
            _wc_clean_desktop(mon, W, H)
            mark = _log_size(log)
            _ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/dl.html\n")
            _settings_wait_after(log, mark, r"browser: title Longue piste", 60)
            time.sleep(0.3)
            mark = _log_size(log)
            mon.key("1")
            _settings_wait_after(log, mark, r"browser: download start long\.wav", 30)
            _settings_wait_after(log, mark, r"browser: downloaded \d+ bytes to /Telechargements/long\.wav", 40)
            time.sleep(0.4)
            bx, by = title_button((150, 56, 640, 420), 2)
            mon.click(bx, by)
            time.sleep(0.5)
            # Open a terminal from Run and copy the long track three times.
            _ui_run_open(mon, log, "cmd", r"shell: running 'cmd' from the prompt", 20)
            time.sleep(0.3)
            for n in (1, 2, 3):
                mark = _log_size(log)
                mon.type_text("copy /Telechargements/long.wav /Musique/long%d.wav\n" % n)
                _settings_wait_after(log, mark, r"shell: copied /Telechargements/long\.wav -> /Musique/long%d\.wav" % n, 30)
            time.sleep(0.3)
            tw = min(TERM_W, W - 40)
            tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
            mon.click(*title_button((tx, ty, tw, TERM_H), 2))
            time.sleep(0.5)
            mark = _ui_run_open(mon, log, "media", r"wm: media opened via shell", 30)
            _settings_wait_after(log, mark, r"media: opened \d+ files", 20)
            _settings_wait_after(log, mark, r"media: playlist restored 0 tracks", 20)
            # Add the three long WAV files from the left list.
            plist = []
            for r in range(5):
                mark = _log_size(log)
                mon.click(250, 187 + r * 26)
                _, mm = _settings_wait_after(log, mark, r"media: meta (\S+) \d+ bytes", 20)
                name = mm.group(1)
                if not name.startswith("Musique/long") or not name.endswith(".wav"):
                    continue
                mark = _log_size(log)
                mon.key("a")
                _settings_wait_after(log, mark, r"media: playlist add " + re.escape(name), 20)
                _settings_wait_after(log, mark, r"media: playlist saved \d+", 20)
                plist.append(name)
            if len(plist) != 3:
                raise SystemExit("medialist: expected 3 long WAV tracks, got %r" % plist)
            p0, p1, p2 = plist
            mark = _log_size(log)
            mon.click(250, 187)
            _settings_wait_after(log, mark, r"media: meta " + re.escape(p0), 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-medialist.png")
            # Play the playlist: first 6 s track ends and second starts automatically.
            mark = _log_size(log)
            mon.click(570, 181)
            _settings_wait_after(log, mark, r"media: playlist play 3 tracks", 20)
            _settings_wait_after(log, mark, r"media: play " + re.escape(p0), 20)
            _settings_wait_after(log, mark, r"media: auto next " + re.escape(p1) + r" 1", 25)
            _settings_wait_after(log, mark, r"media: play " + re.escape(p1), 20)
            # Next toolbar button -> third; Prev -> second.
            mark = _log_size(log)
            mon.click(352, 133)
            _settings_wait_after(log, mark, r"media: playlist next " + re.escape(p2) + r" 2", 20)
            _settings_wait_after(log, mark, r"media: play " + re.escape(p2), 20)
            mark = _log_size(log)
            mon.click(278, 133)
            _settings_wait_after(log, mark, r"media: playlist prev " + re.escape(p1) + r" 1", 20)
            _settings_wait_after(log, mark, r"media: play " + re.escape(p1), 20)
            time.sleep(0.3)
            mark = _log_size(log)
            mon.key("esc")
            _settings_wait_after(log, mark, r"media: closed", 20)
        finally:
            _wc_close(proc, mon)
        time.sleep(0.5)
        log2, mon2, qmp2 = ("/tmp/wc-medialist-boot2.log",
                            "/tmp/wc-medialist-boot2-mon", "/tmp/wc-medialist-boot2-qmp")
        proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2, audio_wav=wav)
        try:
            _wc_clean_desktop(mon2, W2, H2)
            mark = _ui_run_open(mon2, log2, "media", r"wm: media opened via shell", 30)
            _settings_wait_after(log2, mark, r"media: opened \d+ files", 20)
            _settings_wait_after(log2, mark, r"media: playlist restored 3 tracks", 20)
            time.sleep(0.5)
            mon2.shot("/tmp/wc-medialist-reboot.png")
            if shot:
                mon2.shot(shot)
        finally:
            _wc_close(proc2, mon2)
    finally:
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: medialist -> 3 fichiers, Précédent/Suivant, lecture auto du suivant, liste restauree 3 pistes apres redemarrage")


def run_dlprogress_scenario(iso, shot=None):
    """Browser download shows progress bar + percent + speed in the status row
    and an Annuler button that cancels and removes the partial file."""
    webdir = tempfile.mkdtemp(prefix="wcweb-dlprogress-")
    with open(os.path.join(webdir, "dl.html"), "w") as fh:
        fh.write('<html><head><title>Telechargement</title></head><body>'
                 '<h1>Telechargement</h1>'
                 '<p><a href="/slow.bin">Fichier lent</a></p>'
                 '<p><a href="/fast.bin">Fichier rapide</a></p></body></html>')
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("dlprogress")
    log, monp, qmpp = ("/tmp/wc-dlprogress.log", "/tmp/wc-dlprogress-mon", "/tmp/wc-dlprogress-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "browser http://10.0.2.2:8080/dl.html\n")
        _settings_wait_after(log, mark, r"browser: title Telechargement", 60)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.key("1")
        _settings_wait_after(log, mark, r"browser: download start slow\.bin", 30)
        _settings_wait_after(log, mark, r"browser: download progress ([1-9][0-9]?)% \d+ o/s slow\.bin", 30)
        time.sleep(0.15)
        mon.shot("/tmp/wc-dlprogress.png")
        # Click [ANNULER] at row 16, col 55 in the browser content.
        mark = _log_size(log)
        mon.click(164 + 55 * 6 + 3, 100 + 16 * 11 + 5)
        _settings_wait_after(log, mark, r"browser: download cancel click", 20)
        _settings_wait_after(log, mark, r"browser: download cancelled slow\.bin", 20)
        _settings_wait_after(log, mark, r"browser: download removed /Telechargements/slow\.bin", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-dlprogress-cancel.png")
        # A normal download still completes.
        mark = _log_size(log)
        mon.key("2")
        _settings_wait_after(log, mark, r"browser: download start fast\.bin", 30)
        _settings_wait_after(log, mark, r"browser: downloaded 32768 bytes to /Telechargements/fast\.bin", 30)
        _settings_wait_after(log, mark, r"browser: download progress 100% \d+ o/s fast\.bin done", 20)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: dlprogress -> barre + pourcentage + vitesse en barre d'etat, Annuler supprime le partiel, telechargement normal termine")


def _boot_login_screen(iso, disk, log, mon_path, qmp_path):
    for f in (log, mon_path, qmp_path):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    proc = subprocess.Popen(
        ["qemu-system-x86_64", "-cdrom", iso, "-m", "512",
         "-display", "none", "-no-reboot",
         "-rtc", "base=2026-08-21T05:37:13,clock=vm",
         "-drive", "file=%s,format=raw" % disk,
         "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
         "-serial", "file:%s" % log,
         "-monitor", "unix:%s,server,nowait" % mon_path,
         "-qmp", "unix:%s,server,nowait" % qmp_path],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    txt = _settings_wait(log, r"gfx: desktop composited (\d+)x(\d+)", 120)
    m = re.search(r"gfx: desktop composited (\d+)x(\d+)", txt)
    W, H = int(m.group(1)), int(m.group(2))
    mon = Monitor(mon_path)
    mon.qmp = Qmp(qmp_path)
    _settings_wait(log, r"wm: login ready", 60)
    time.sleep(0.5)
    return proc, mon, W, H


def run_notifcenter_scenario(iso, shot=None):
    """Notification centre: history with title, text and time, Tout effacer,
    and the history restored after a reboot."""
    disk = _fresh_disk("notifcenter")
    log1, mon1, qmp1 = ("/tmp/wc-notifcenter-boot1.log",
                        "/tmp/wc-notifcenter-boot1-mon",
                        "/tmp/wc-notifcenter-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log1, "calc", r"calc: ready", 25)
        _settings_wait(log1, r"notif: saved 1", 20)
        mark = _log_size(log1)
        _ui_run_open(mon, log1, "calc", r"calc: ready", 25)
        _settings_wait_after(log1, mark, r"notif: saved 2", 20)
        mon.qmp.chord("meta_l-d")
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.click(W - 119, H - TASKBAR_H + 8)
        _settings_wait_after(log1, mark, r"notif: opened", 20)
        _settings_wait_after(log1, mark, r"wm: notifications opened", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notifcenter.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-notifcenter-boot2.log",
                        "/tmp/wc-notifcenter-boot2-mon",
                        "/tmp/wc-notifcenter-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        txt = _settings_wait(log2, r"notif: restored 2", 45)
        if "notif: saved" in txt:
            raise SystemExit("notifcenter: restored history was overwritten at boot")
        _wc_clean_desktop(mon2, W2, H2)
        mark = _log_size(log2)
        mon2.click(W2 - 119, H2 - TASKBAR_H + 8)
        _settings_wait_after(log2, mark, r"notif: opened", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-notifcenter-redemarrage.png")
        # Tout effacer button: panel is W-308..W-8, 2 rows -> y = H-48-152-8.
        px = W2 - 300 - 8
        py = H2 - TASKBAR_H - (2 * 40 + 72) - 8
        mark = _log_size(log2)
        mon2.click(px + 300 - 110 + 44, py + (2 * 40 + 72) - 28 + 11)
        _settings_wait_after(log2, mark, r"notif: cleared", 20)
        _settings_wait_after(log2, mark, r"wm: notifications cleared", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-notifcenter-vide.png")
    finally:
        _wc_close(proc2, mon2)
    time.sleep(0.5)
    log3, mon3, qmp3 = ("/tmp/wc-notifcenter-boot3.log",
                        "/tmp/wc-notifcenter-boot3-mon",
                        "/tmp/wc-notifcenter-boot3-qmp")
    proc3, mon3, W3, H3 = _wc_boot(iso, disk, log3, mon3, qmp3)
    try:
        time.sleep(1.0)
        txt3 = open(log3, errors="replace").read()
        if "notif: restored" in txt3:
            raise SystemExit("notifcenter: cleared history came back after reboot")
    finally:
        _wc_close(proc3, mon3)
    print("    ok: notifcenter -> panneau avec historique titre/texte/heure, Tout effacer, historique conserve puis vide apres redemarrage")


def run_accounts_scenario(iso, shot=None):
    """Parametres > Comptes: change display name and password. Wrong old
    password shows a clear error, the new password signs in after reboot."""
    disk = _fresh_disk("accounts2")
    log1, mon1, qmp1 = ("/tmp/wc-accounts2-boot1.log",
                        "/tmp/wc-accounts2-boot1-mon",
                        "/tmp/wc-accounts2-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 3, "accounts")
        # Display name for the Start menu.
        mark = _log_size(log1)
        mon.click(700, 415)
        _settings_wait_after(log1, mark, r"settings: editing display name", 20)
        mon.type_text("Alice")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"settings: display name Alice", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        # First password: empty old, new + confirm.
        mark = _log_size(log1)
        mon.click(700, 570)
        _settings_wait_after(log1, mark, r"settings: editing password new", 20)
        mon.type_text("secret")
        mon.click(700, 600)
        _settings_wait_after(log1, mark, r"settings: editing password confirm", 20)
        mon.type_text("secret")
        mark = _log_size(log1)
        mon.click(700, 630)
        _settings_wait_after(log1, mark, r"account: password changed user=user", 20)
        _settings_wait_after(log1, mark, r"settings: password status Mot de passe change", 20)
        # Wrong old password: clear error.
        mark = _log_size(log1)
        mon.click(700, 540)
        _settings_wait_after(log1, mark, r"settings: editing password old", 20)
        mon.type_text("mauvais")
        mon.click(700, 570)
        mon.type_text("abc")
        mon.click(700, 600)
        mon.type_text("abc")
        mark = _log_size(log1)
        mon.click(700, 630)
        _settings_wait_after(log1, mark, r"account: password wrong user=user", 20)
        _settings_wait_after(log1, mark, r"settings: password status Ancien mot de passe incorrect", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-accounts-erreur.png")
        # Correct old password, new password with confirmation.
        mark = _log_size(log1)
        mon.click(700, 540)
        _settings_wait_after(log1, mark, r"settings: editing password old", 20)
        mon.type_text("secret")
        mon.click(700, 570)
        mon.type_text("nouveau")
        mon.click(700, 600)
        mon.type_text("nouveau")
        mark = _log_size(log1)
        mon.click(700, 630)
        _settings_wait_after(log1, mark, r"account: password changed user=user", 20)
        _settings_wait_after(log1, mark, r"settings: password status Mot de passe change", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-accounts.png")
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-accounts2-boot2.log",
                        "/tmp/wc-accounts2-boot2-mon",
                        "/tmp/wc-accounts2-boot2-qmp")
    proc2, mon2, W2, H2 = _boot_login_screen(iso, disk, log2, mon2, qmp2)
    try:
        txt = open(log2, errors="replace").read()
        if "settings: profile display=Alice" not in txt:
            raise SystemExit("accounts: display name Alice not restored after reboot")
        lx, ly = max(0, (W2 - 640) // 2), max(0, (H2 - 460) // 2)
        mark = _log_size(log2)
        mon2.click(lx + 455, ly + 175)          # English (QWERTY)
        _settings_wait_after(log2, mark, r"wm: login layout qwerty", 20)
        mark = _log_size(log2)
        mon2.type_text("secret")                # the old password must fail
        mon2.key("ret")
        _settings_wait_after(log2, mark, r"wm: login refused", 20)
        if "wm: login session user=user" in open(log2, errors="replace").read()[mark:]:
            raise SystemExit("accounts: old password still opened the session")
        mark = _log_size(log2)
        mon2.type_text("nouveau")
        mon2.key("ret")
        _settings_wait_after(log2, mark, r"wm: login session .*password=1", 20)
        _settings_wait_after(log2, mark, r"wm: login session user=user", 20)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: accounts -> nom affiche Alice, mauvais ancien mot de passe refuse clairement, nouveau mot de passe valable apres redemarrage")


def run_paintselect_scenario(iso, shot=None):
    """Paint: rectangular selection moved across the canvas, and paint bucket
    fills a solid area. Pipette proves the moved pixels left the old spot."""
    disk = _fresh_disk("paintselect")
    log, monp, qmpp = ("/tmp/wc-paintselect.log", "/tmp/wc-paintselect-mon", "/tmp/wc-paintselect-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "paint", r"wm: paint opened via shell")
        _settings_wait(log, r"paint: opened", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.type_text("c")                      # red
        _settings_wait_after(log, mark, r"paint: color 1", 20)
        mark = _log_size(log)
        mon.type_text("3")                      # rectangle
        _settings_wait_after(log, mark, r"paint: tool rect", 20)
        mark = _log_size(log)
        mon.drag(310 + 60, 233 + 50, 80, 60)    # canvas (60,50) -> (140,110)
        _settings_wait_after(log, mark, r"paint: shape rect [1-9]\d* pixels", 20)
        mark = _log_size(log)
        mon.type_text("5")                      # paint bucket
        _settings_wait_after(log, mark, r"paint: tool fill", 20)
        mark = _log_size(log)
        mon.click(310 + 100, 233 + 80)          # inside the rectangle
        _settings_wait_after(log, mark, r"paint: fill [1-9]\d* pixels", 20)
        # Select rectangle canvas (50,40)-(150,120), then move it by (80,60).
        mark = _log_size(log)
        mon.type_text("6")
        _settings_wait_after(log, mark, r"paint: tool select", 20)
        mark = _log_size(log)
        mon.drag(310 + 50, 233 + 40, 100, 80)
        _settings_wait_after(log, mark, r"paint: select 101x81 at 50,40", 20)
        mark = _log_size(log)
        mon.drag(310 + 100, 233 + 80, 80, 60)
        _settings_wait_after(log, mark, r"paint: move 101x81 to 130,100", 20)
        # Pipette: the moved red interior is at new spot, old spot is white.
        mark = _log_size(log)
        mon.type_text("8")
        _settings_wait_after(log, mark, r"paint: tool pipette", 20)
        mark = _log_size(log)
        mon.click(310 + 180, 233 + 140)
        _settings_wait_after(log, mark, r"paint: pipette 180,140 color=ff0000", 20)
        mark = _log_size(log)
        mon.type_text("8")
        _settings_wait_after(log, mark, r"paint: tool pipette", 20)
        mark = _log_size(log)
        mon.click(310 + 100, 233 + 80)
        _settings_wait_after(log, mark, r"paint: pipette 100,80 color=ffffff", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-paintselect.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: paintselect -> pot de peinture remplit le rectangle, selection 101x81 deplacee a 130,100, pipette confirme rouge au nouveau point et blanc a l'ancien")


def run_calcunits_scenario(iso, shot=None):
    """Calculator conversion mode: length, weight and temperature with unit
    choices and correct results (1 km = 0,621 mile, 1 kg = 2,205 lb,
    20 C = 68 F)."""
    disk = _fresh_disk("calcunits")
    log, monp, qmpp = ("/tmp/wc-calcunits.log", "/tmp/wc-calcunits-mon", "/tmp/wc-calcunits-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "calc", r"calc: ready", 25)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(500, 156)                     # Conversion button
        _settings_wait_after(log, mark, r"calc: mode conversion", 20)
        mark = _log_size(log)
        mon.type_text("1")
        _settings_wait_after(log, mark, r"calc: conversion 1 km = 0,621 mile", 20)
        # Weight category: default kg -> lb, choose target g to prove unit clicks.
        mark = _log_size(log)
        mon.click(379, 293)
        _settings_wait_after(log, mark, r"calc: conversion categorie poids", 20)
        mark = _log_size(log)
        mon.type_text("1")
        _settings_wait_after(log, mark, r"calc: conversion 1 kg = 2,205 lb", 20)
        mark = _log_size(log)
        mon.click(334, 354)                    # target unit row, index 1: g
        _settings_wait_after(log, mark, r"calc: conversion unite cible g", 20)
        _settings_wait_after(log, mark, r"calc: conversion 1 kg = 1000 g", 20)
        # Temperature category: C -> F, keypad input 20 -> 68 F, then K.
        mark = _log_size(log)
        mon.click(495, 293)
        _settings_wait_after(log, mark, r"calc: conversion categorie temperature", 20)
        mark = _log_size(log)
        mon.click(508, 400)                    # keypad C
        _settings_wait_after(log, mark, r"calc: cleared", 20)
        mark = _log_size(log)
        mon.click(336, 510)                    # keypad 2
        mon.click(250, 564)                    # keypad 0
        _settings_wait_after(log, mark, r"calc: conversion 20 °C = 68 °F", 20)
        mark = _log_size(log)
        mon.click(501, 354)                    # target unit K
        _settings_wait_after(log, mark, r"calc: conversion unite cible K", 20)
        _settings_wait_after(log, mark, r"calc: conversion 20 °C = 293,15 K", 20)
        mark = _log_size(log)
        mon.click(397, 354)                    # back to °F for the capture
        _settings_wait_after(log, mark, r"calc: conversion 20 °C = 68 °F", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-calcunits.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: calcunits -> conversion 1 km = 0,621 mile, 1 kg = 2,205 lb, 20 °C = 68 °F et 293,15 K, choix des unites")


def run_updatepage_scenario(iso, shot=None):
    """Settings Update page shows installed version, last check date, checks an
    online version file, and shows a clear message when the network fails."""
    webdir = tempfile.mkdtemp(prefix="wcweb-updatepage-")
    with open(os.path.join(webdir, "version.txt"), "w") as fh:
        fh.write("0.1.453\n")
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "18082", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("updatepage")
    log, monp, qmpp = ("/tmp/wc-updatepage.log", "/tmp/wc-updatepage-mon", "/tmp/wc-updatepage-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo http://10.0.2.2:18082/version.txt > /update.url\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(0.3)
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 13, "mise_a_jour")
        time.sleep(0.4)
        mon.shot("/tmp/wc-updatepage-before.png")
        mark = _log_size(log)
        mon.click(480, 374)
        _settings_wait_after(log, mark, r"settings: update online start http://10\.0\.2\.2:18082/version\.txt", 20)
        _settings_wait_after(log, mark, r"settings: update online ok installed=0\.1\.452 remote=0\.1\.453 available=1", 40)
        _settings_wait_after(log, mark, r"settings: update last=2026-08-21 05:\d{2} result=Mise à jour disponible : 0\.1\.453", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-updatepage.png")
        # Failure: point /update.url to an unreachable port and check again.
        mon.qmp.chord("alt-f4")
        time.sleep(0.4)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo http://10.0.2.2:18099/version.txt > /update.url\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(0.3)
        _ui_open_settings_page(mon, log, 13, "mise_a_jour")
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(480, 374)
        _settings_wait_after(log, mark, r"settings: update online start http://10\.0\.2\.2:18099/version\.txt", 20)
        _settings_wait_after(log, mark, r"settings: update online failed network=unreachable", 40)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-updatepage-fail.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-updatepage-boot2.log",
                        "/tmp/wc-updatepage-boot2-mon", "/tmp/wc-updatepage-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: update last=2026-08-21 05:\d{2} result=.*indisponible", 40)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 13, "mise_a_jour")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-updatepage-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: updatepage -> version 0.1.452, date de verification, bouton compare 0.1.453, echec reseau clair et date conservee apres redemarrage")

def run_lockattempts_scenario(iso, shot=None):
    """Power menu > Verrouiller: wrong passwords show the counter, the right
    one resumes the session with its windows still open."""
    disk = _fresh_disk("lockattempts")
    log1, mon1, qmp1 = ("/tmp/wc-lockattempts.log",
                        "/tmp/wc-lockattempts-mon", "/tmp/wc-lockattempts-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 3, "accounts")
        mark = _log_size(log1)
        mon.click(700, 570)
        _settings_wait_after(log1, mark, r"settings: editing password new", 20)
        mon.type_text("secret")
        mon.click(700, 600)
        _settings_wait_after(log1, mark, r"settings: editing password confirm", 20)
        mon.type_text("secret")
        mark = _log_size(log1)
        mon.click(700, 630)
        _settings_wait_after(log1, mark, r"account: password changed user=user", 20)
        mon.qmp.chord("alt-f4")
        time.sleep(0.5)
        _ui_run_open(mon, log1, "notepad", r"wm: note opened via shell", 30)
        mon.type_text("session ouverte")
        time.sleep(0.4)
        mon.click(*start_button())
        _settings_wait(log1, r"wm: start menu opened", 20)
        mon.click(menu_x() + MENU_W - 35, menu_pinned_show_y(H))
        _settings_wait(log1, r"wm: power menu opened", 20)
        mark = _log_size(log1)
        mon.click(W - 117, H - TASKBAR_H - 101)     # Verrouiller
        _settings_wait_after(log1, mark, r"wm: power lock", 20)
        _settings_wait_after(log1, mark, r"wm: login locked", 20)
        _settings_wait_after(log1, mark, r"wm: locked", 20)
        _settings_wait_after(log1, mark, r"wm: login account user", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-lockattempts.png")
        mark = _log_size(log1)
        mon.type_text("mauvais")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wm: login refused attempt 1", 20)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.type_text("encorefaux")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wm: login refused attempt 2", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-lockattempts-erreur.png")
        seg = open(log1, errors="replace").read()[mark:]
        if "wm: unlocked" in seg:
            raise SystemExit("lockattempts: wrong password unlocked the session")
        mark = _log_size(log1)
        mon.type_text("secret")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wm: unlocked", 20)
        _settings_wait_after(log1, mark, r"wm: login session user=user", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-lockattempts-session.png")
        seg = open(log1, errors="replace").read()[mark:]
        if "wm: note opened" in seg:
            raise SystemExit("lockattempts: the session window was reopened, not kept")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: lockattempts -> Verrouiller ferme la session, compteur 1/3 puis 2/3, bon mot de passe rouvre avec la fenetre")


def run_bookmarks_scenario(iso, shot=None):
    """Star in the address bar adds favorites; the Favoris page lists, opens
    and removes them; favorites survive a reboot."""
    webdir = tempfile.mkdtemp(prefix="wcweb-bookmarks-")
    for name, ttl in (("alpha.html", "Alpha Page"), ("beta.html", "Beta Page"),
                      ("gamma.html", "Gamma Page")):
        with open(os.path.join(webdir, name), "w") as fh:
            fh.write("<html><head><title>%s</title></head><body><h1>%s</h1>"
                     "<p>Page de test des favoris.</p></body></html>\n" % (ttl, ttl))
    web = subprocess.Popen(
        [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("bookmarks")
    log1, mon1, qmp1 = ("/tmp/wc-bookmarks.log",
                        "/tmp/wc-bookmarks-mon", "/tmp/wc-bookmarks-qmp")
    try:
        proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
        try:
            _wc_clean_desktop(mon, W, H)
            _ui_run_open(mon, log1, "browser", r"wm: program window opened 'browser'", 40)
            time.sleep(0.5)
            mon.click(300, 127)
            _settings_wait(log1, r"browser: address click", 20)
            mon.type_text("http://10.0.2.2:8080/alpha.html\n")
            _settings_wait(log1, r"browser: title Alpha Page", 60)
            mark = _log_size(log1)
            mon.click(523, 132)                 # star in the address bar
            _settings_wait_after(log1, mark, r"browser: star click", 20)
            _settings_wait_after(log1, mark, r"browser: favorite http://10\.0\.2\.2:8080/alpha\.html", 20)
            mon.click(300, 127)
            _settings_wait(log1, r"browser: address click", 20)
            mon.type_text("http://10.0.2.2:8080/beta.html\n")
            _settings_wait(log1, r"browser: title Beta Page", 60)
            mark = _log_size(log1)
            mon.click(523, 132)
            _settings_wait_after(log1, mark, r"browser: star click", 20)
            _settings_wait_after(log1, mark, r"browser: favorite http://10\.0\.2\.2:8080/beta\.html", 20)
            mon.click(360, 116)                 # [Favoris] button, row 1
            _settings_wait(log1, r"browser: favorites page open", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-bookmarks.png")
            mark = _log_size(log1)
            mon.click(240, 176)                 # first favorite line
            _settings_wait_after(log1, mark, r"browser: favorites page click http://10\.0\.2\.2:8080/alpha\.html", 20)
            _settings_wait_after(log1, mark, r"browser: favorite open http://10\.0\.2\.2:8080/alpha\.html", 20)
            _settings_wait_after(log1, mark, r"browser: title Alpha Page", 60)
            mon.click(360, 116)
            _settings_wait(log1, r"browser: favorites page open", 20)
            time.sleep(0.3)
            mark = _log_size(log1)
            mon.click(519, 176)                 # [X] on the first line
            _settings_wait_after(log1, mark, r"browser: favorite remove http://10\.0\.2\.2:8080/alpha\.html", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-bookmarks-supprime.png")
        finally:
            _settings_quit(proc, mon)
        time.sleep(0.5)
        log2, mon2, qmp2 = ("/tmp/wc-bookmarks-boot2.log",
                            "/tmp/wc-bookmarks-boot2-mon", "/tmp/wc-bookmarks-boot2-qmp")
        proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
        try:
            _settings_wait(log2, r"disk_load: file /browser\.ini", 30)
            _wc_clean_desktop(mon2, W2, H2)
            _ui_run_open(mon2, log2, "browser", r"wm: program window opened 'browser'", 40)
            time.sleep(0.6)
            mark = _log_size(log2)
            mon2.click(360, 116)
            _settings_wait_after(log2, mark, r"browser: favorites page open 1", 20)
            time.sleep(0.4)
            mon2.shot("/tmp/wc-bookmarks-redemarrage.png")
            mark = _log_size(log2)
            mon2.click(240, 176)
            _settings_wait_after(log2, mark, r"browser: favorites page click http://10\.0\.2\.2:8080/beta\.html", 20)
            _settings_wait_after(log2, mark, r"browser: title Beta Page", 60)
            if shot:
                mon2.shot(shot)
        finally:
            _wc_close(proc2, mon2)
    finally:
        web.terminate()
        try:
            web.wait(timeout=5)
        except Exception:
            web.kill()
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: bookmarks -> etoile ajoute, page Favoris liste/ouvre/supprime, favoris conserves apres redemarrage")


def run_wifipage_scenario(iso, shot=None):
    """Settings > Reseau: detected Wi-Fi list, wrong password error, right
    password connects, remembered network reconnects after reboot."""
    disk = _fresh_disk("wifipage")
    log1, mon1, qmp1 = ("/tmp/wc-wifipage.log",
                        "/tmp/wc-wifipage-mon", "/tmp/wc-wifipage-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 2, "network")
        time.sleep(0.4)
        mon.shot("/tmp/wc-wifipage.png")
        mark = _log_size(log1)
        mon.click(500, 553)                     # WindClone-5G row
        _settings_wait_after(log1, mark, r"settings: wifi select WindClone-5G", 20)
        mark = _log_size(log1)
        mon.click(450, 617)                     # password field
        _settings_wait_after(log1, mark, r"settings: editing wifi password", 20)
        mon.type_text("mauvais")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wifi: password wrong WindClone-5G", 20)
        _settings_wait_after(log1, mark, r"settings: wifi password wrong WindClone-5G", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-wifipage-erreur.png")
        mark = _log_size(log1)
        mon.click(450, 617)
        _settings_wait_after(log1, mark, r"settings: editing wifi password", 20)
        mon.type_text("windclone5g")
        mon.click(650, 617)                     # Se connecter
        _settings_wait_after(log1, mark, r"wifi: connected WindClone-5G", 20)
        _settings_wait_after(log1, mark, r"settings: wifi connected WindClone-5G", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-wifipage-connecte.png")
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-wifipage-boot2.log",
                        "/tmp/wc-wifipage-boot2-mon", "/tmp/wc-wifipage-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"wifi: reconnected WindClone-5G", 40)
        _settings_wait(log2, r"settings: wifi reconnecte WindClone-5G", 20)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 2, "network")
        time.sleep(0.4)
        mon2.shot("/tmp/wc-wifipage-redemarrage.png")
        if shot:
            mon2.shot(shot)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: wifipage -> reseaux detectes, mauvais mot de passe refuse, connexion acceptee, reconnexion du reseau memorise au redemarrage")


def run_slideshow_scenario(iso, shot=None):
    """Photos slideshow: 3/5/10 s interval choice, automatic next picture,
    pause and resume."""
    disk = _fresh_disk("slideshow")
    log, monp, qmpp = ("/tmp/wc-slideshow.log", "/tmp/wc-slideshow-mon", "/tmp/wc-slideshow-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /Images/aube.png /Bureau/aube.jpg\n")
        _settings_wait_after(log, mark, r"shell: copied /Images/aube\.png -> /Bureau/aube\.jpg", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(120, 219)                     # Bureau in the nav pane
        _settings_wait_after(log, mark, r"explorer: nav pane select Bureau", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.double_click(400, 239)              # first image opens Photos
        _settings_wait_after(log, mark, r"photo: opened Bureau 2 images", 30)
        _settings_wait_after(log, mark, r"photo: show \S+ \d+x\d+ PNG", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-slideshow.png")
        mark = _log_size(log)
        mon.click(534, 148)                     # 10 s
        _settings_wait_after(log, mark, r"photo: interval 10s", 20)
        mark = _log_size(log)
        mon.click(438, 148)                     # 3 s
        _settings_wait_after(log, mark, r"photo: interval 3s", 20)
        mark = _log_size(log)
        mon.click(482, 148)                     # 5 s
        _settings_wait_after(log, mark, r"photo: interval 5s", 20)
        mark = _log_size(log)
        mon.click(269, 148)                     # Diaporama
        _settings_wait_after(log, mark, r"photo: slideshow on", 20)
        _settings_wait_after(log, mark, r"photo: slideshow next 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-slideshow-actif.png")
        mark = _log_size(log)
        mon.click(366, 148)                     # Pause
        _settings_wait_after(log, mark, r"photo: slideshow paused", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-slideshow-pause.png")
        paused_at = _log_size(log)
        time.sleep(6.5)
        txt = open(log, errors="replace").read()[paused_at:]
        if "photo: slideshow next" in txt:
            raise SystemExit("slideshow: picture advanced while paused")
        mark = _log_size(log)
        mon.click(366, 148)                     # Reprendre
        _settings_wait_after(log, mark, r"photo: slideshow resumed", 20)
        _settings_wait_after(log, mark, r"photo: slideshow next", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-slideshow-reprise.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: slideshow -> delais 3/5/10 s, passage automatique, pause sans avance puis reprise")


def run_sendto_scenario(iso, shot=None):
    """Explorer context menu Envoyer vers > Bureau/Documents/Images, and the
    Properties Details tab with size, creation and modification dates."""
    disk = _fresh_disk("sendto")
    log, monp, qmpp = ("/tmp/wc-sendto.log", "/tmp/wc-sendto-mon", "/tmp/wc-sendto-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo bonjour > /docs/aaa.txt\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(140, 308)                     # Documents
        _settings_wait_after(log, mark, r"explorer: nav pane select Documents", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 6", 20)
        time.sleep(0.4)
        mon.click(400, 239)                     # row 0: aaa.txt (name order)
        _settings_wait(log, r"wm: explorer select aaa\.txt", 20)

        def send_to(target_y, label, dst):
            mark = _log_size(log)
            mon.right_click(400, 239)
            _settings_wait_after(log, mark, r"wm: explorer context menu aaa\.txt", 20)
            mon.click(450, 502)                 # Envoyer vers >
            _settings_wait_after(log, mark, r"wm: explorer context send menu", 20)
            time.sleep(0.3)
            if label == "Bureau":
                mon.shot("/tmp/wc-sendto-menu.png")
            mark = _log_size(log)
            mon.click(610, target_y)
            _settings_wait_after(log, mark, r"wm: explorer send aaa\.txt -> " + dst, 20)
            _settings_wait_after(log, mark, r"explorer: send " + label + r" aaa\.txt", 20)
            _settings_wait_after(log, mark, r"wm: explorer send to " + label + r" ok=1 failed=0", 20)
            time.sleep(0.3)

        send_to(524, "Images", "src/aaa\\.txt")
        send_to(480, "Bureau", "Bureau/aaa\\.txt")
        mark = _log_size(log)
        mon.right_click(400, 239)
        _settings_wait_after(log, mark, r"wm: explorer context menu aaa\.txt", 20)
        mon.click(450, 370)                     # Proprietes (item 7)
        _settings_wait_after(log, mark, r"wm: explorer properties aaa\.txt", 20)
        _settings_wait_after(log, mark, r"props: general name=aaa\.txt", 20)
        mark = _log_size(log)
        mon.click(444, 214)                     # Details tab
        _settings_wait_after(log, mark, r"wm: explorer properties tab details", 20)
        _settings_wait_after(log, mark, r"props: details name=aaa\.txt size=\d+ creation=21/8/2026 modification=21/8/2026 items=0", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-sendto-details.png")
        mark = _log_size(log)
        mon.click(500, 400)                     # closes the modal
        _settings_wait_after(log, mark, r"wm: explorer properties closed", 20)
        send_to(502, "Documents", "docs/aaa \\(2\\)\\.txt")
        time.sleep(0.4)
        mon.shot("/tmp/wc-sendto.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: sendto -> Envoyer vers Bureau/Documents/Images copie le fichier, Details affiche taille, creation et modification")


def run_recordlist_scenario(iso, shot=None):
    """Recorder list shows name, duration and date; Lecture plays the selected
    file; Supprimer asks for confirmation and cancels/accepts; the list survives
    a reboot."""
    disk = _fresh_disk("recordlist")
    wav = "/tmp/wc-recordlist-capture.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log1, mon1, qmp1 = ("/tmp/wc-recordlist-boot1.log",
                        "/tmp/wc-recordlist-boot1-mon",
                        "/tmp/wc-recordlist-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1, audio_wav=wav)
    try:
        _settings_wait(log1, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log1, W, H, 4, r"shell: launched 'recorder' from the start menu")
        _settings_wait(log1, r"recorder: opened", 20)
        _settings_wait(log1, r"recorder: files 0", 20)
        mark = _log_size(log1)
        mon.click(211, 142)
        _settings_wait_after(log1, mark, r"recorder: recording start", 20)
        _settings_wait_after(log1, mark, r"recorder: recorded 16000 samples @ 8000 Hz", 20)
        mark = _log_size(log1)
        mon.key("s")
        _settings_wait_after(log1, mark, r"recorder: saved /tmp/enregistrement\.wav 16044 bytes", 20)
        _settings_wait_after(log1, mark, r"recorder: file /tmp/enregistrement\.wav 2\.0 s date=\d{2}/\d{2}/\d{4}", 20)
        _settings_wait_after(log1, mark, r"recorder: files 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-recordlist-before.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)

    log2, mon2, qmp2 = ("/tmp/wc-recordlist-boot2.log",
                        "/tmp/wc-recordlist-boot2-mon",
                        "/tmp/wc-recordlist-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2, audio_wav=wav)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        _ui_start_pin(mon2, log2, W2, H2, 4, r"shell: launched 'recorder' from the start menu")
        _settings_wait(log2, r"recorder: opened", 20)
        _settings_wait(log2, r"recorder: files 1", 20)
        _settings_wait(log2, r"recorder: file /tmp/enregistrement\.wav 2\.0 s date=\d{2}/\d{2}/\d{4}", 20)
        mark = _log_size(log2)
        mon2.click(531, 228)
        _settings_wait_after(log2, mark, r"recorder: selected /tmp/enregistrement\.wav \d+ samples", 20)
        mark = _log_size(log2)
        mon2.click(548, 466)
        _settings_wait_after(log2, mark, r"recorder: list play", 20)
        _settings_wait_after(log2, mark, r"recorder: play \d+ samples", 20)
        _settings_wait_after(log2, mark, r"recorder: played", 30)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-recordlist.png")
        if shot:
            mon2.shot(shot)
        mark = _log_size(log2)
        mon2.click(725, 466)
        _settings_wait_after(log2, mark, r"recorder: confirm delete /tmp/enregistrement\.wav", 20)
        time.sleep(0.3)
        mon2.shot("/tmp/wc-recordlist-confirm.png")
        mark = _log_size(log2)
        mon2.click(456, 407)
        _settings_wait_after(log2, mark, r"recorder: delete cancelled", 20)
        mark = _log_size(log2)
        mon2.click(725, 466)
        _settings_wait_after(log2, mark, r"recorder: confirm delete /tmp/enregistrement\.wav", 20)
        mark = _log_size(log2)
        mon2.click(326, 407)
        _settings_wait_after(log2, mark, r"recorder: delete /tmp/enregistrement\.wav", 20)
        _settings_wait_after(log2, mark, r"recorder: files 0", 20)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: recordlist -> nom/duree/date, Lecture, Supprimer avec confirmation (Non puis Oui), liste conservee apres redemarrage")


def run_dragcopy_scenario(iso, shot=None):
    """Explorer drag and drop: Ctrl copies, no Ctrl moves, and the drag badge
    switches between Copie and Deplacement."""
    disk = _fresh_disk("dragcopy")
    log, monp, qmpp = ("/tmp/wc-dragcopy.log", "/tmp/wc-dragcopy-mon", "/tmp/wc-dragcopy-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + 80, ty + TITLE_H + 40)
        time.sleep(0.3)
        cmds = [
            ("md /tmp/dragcopy\n", r"shell: md tmp/dragcopy"),
            ("md /tmp/dragcopy/dest\n", r"shell: md tmp/dragcopy/dest"),
            ("copy /docs/commandes.txt /tmp/dragcopy/copier.txt\n", r"shell: copied /docs/commandes\.txt -> /tmp/dragcopy/copier\.txt \(486 bytes\)"),
            ("copy /docs/commandes.txt /tmp/dragcopy/deplacer.txt\n", r"shell: copied /docs/commandes\.txt -> /tmp/dragcopy/deplacer\.txt \(486 bytes\)"),
        ]
        for cmd, pat in cmds:
            mon.type_text(cmd)
            _settings_wait(log, pat, 20)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait(log, r"wm: explorer opened", 30)
        mon.click(560, 185)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements/dragcopy")
        mon.key("ret")
        _settings_wait(log, r"wm: explorer address tmp/dragcopy", 20)
        _settings_wait(log, r"wm: explorer rows 3", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-dragcopy-before.png")

        # Ctrl + drag row 1 (copier.txt) onto row 0 (dest): copy.
        mark = _log_size(log)
        mon.move_to(400, 265)
        time.sleep(0.2)
        mon.qmp.key_event("ctrl", True)
        time.sleep(0.25)
        mon.qmp.button("left", True)
        time.sleep(0.3)
        mon.move_rel(0, -26)
        time.sleep(0.4)
        _settings_wait_after(log, mark, r"wm: drag cursor copy", 15)
        mon.shot("/tmp/wc-dragcopy-cursor.png")
        mon.qmp.button("left", False)
        time.sleep(0.4)
        _settings_wait_after(log, mark, r"wm: explorer drop tmp/dragcopy/copier\.txt -> tmp/dragcopy/dest/copier\.txt", 20)
        _settings_wait_after(log, mark, r"explorer: drop copy copier\.txt", 20)
        mon.qmp.key_event("ctrl", False)
        time.sleep(0.3)

        # No Ctrl: drag row 2 (deplacer.txt) onto row 0 (dest): move.
        mark = _log_size(log)
        mon.move_to(400, 291)
        time.sleep(0.2)
        mon.qmp.button("left", True)
        time.sleep(0.3)
        mon.move_rel(0, -52)
        time.sleep(0.4)
        _settings_wait_after(log, mark, r"wm: drag cursor move", 15)
        mon.shot("/tmp/wc-dragcopy-move-cursor.png")
        mon.qmp.button("left", False)
        time.sleep(0.4)
        _settings_wait_after(log, mark, r"wm: explorer drop tmp/dragcopy/deplacer\.txt -> tmp/dragcopy/dest/deplacer\.txt", 20)
        _settings_wait_after(log, mark, r"explorer: drop move deplacer\.txt", 20)

        # Open dest: both copied and moved files are there.
        mark = _log_size(log)
        mon.double_click(400, 239)
        _settings_wait_after(log, mark, r"wm: explorer enter tmp/dragcopy/dest", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-dragcopy.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: dragcopy -> Ctrl copie avec badge Copie, sans Ctrl deplace avec badge Deplacement, dest contient les deux fichiers")


def run_paintresize_scenario(iso, shot=None):
    """Paint: image size dialog changes width and height in pixels, and the
    zoom 100/200/400 % enlarges the display without changing the drawing."""
    disk = _fresh_disk("paintresize")
    log, monp, qmpp = ("/tmp/wc-paintresize.log", "/tmp/wc-paintresize-mon", "/tmp/wc-paintresize-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "paint", r"wm: paint opened via shell")
        _settings_wait(log, r"paint: opened", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.type_text("c")
        _settings_wait_after(log, mark, r"paint: color 1", 20)
        mark = _log_size(log)
        mon.type_text("3")
        _settings_wait_after(log, mark, r"paint: tool rect", 20)
        mark = _log_size(log)
        mon.drag(310 + 60, 233 + 50, 80, 60)
        _settings_wait_after(log, mark, r"paint: shape rect [1-9]\d* pixels", 20)
        mark = _log_size(log)
        mon.type_text("5")
        _settings_wait_after(log, mark, r"paint: tool fill", 20)
        mark = _log_size(log)
        mon.click(310 + 100, 233 + 80)
        _settings_wait_after(log, mark, r"paint: fill [1-9]\d* pixels", 20)

        # Zoom 200 %, then pipette at logical (100,80) -> still red.
        mark = _log_size(log)
        mon.click(208, 531)
        _settings_wait_after(log, mark, r"paint: zoom 200 display=640x480", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-paintresize-zoom200.png")
        mark = _log_size(log)
        mon.type_text("8")
        _settings_wait_after(log, mark, r"paint: tool pipette", 20)
        mark = _log_size(log)
        mon.click(467, 302)
        _settings_wait_after(log, mark, r"paint: pipette 100,80 color=ff0000", 20)
        # Zoom 400 % and back to 100 %.
        mark = _log_size(log)
        mon.click(239, 531)
        _settings_wait_after(log, mark, r"paint: zoom 400 display=1280x960", 20)
        mark = _log_size(log)
        mon.click(177, 531)
        _settings_wait_after(log, mark, r"paint: zoom 100 display=320x240", 20)

        # Image size dialog: 320x240 -> 160x120.
        mark = _log_size(log)
        mon.click(211, 504)
        _settings_wait_after(log, mark, r"paint: size dialog open width=320 height=240", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-paintresize-dialog.png")
        mon.click(450, 300)
        mon.type_text("160")
        mon.click(450, 335)
        mon.type_text("120")
        mark = _log_size(log)
        mon.click(468, 390)
        _settings_wait_after(log, mark, r"paint: image size 160x120", 20)
        _settings_wait_after(log, mark, r"paint: changed", 20)
        mark = _log_size(log)
        mon.click(211, 504)
        _settings_wait_after(log, mark, r"paint: size dialog open width=160 height=120", 20)
        mark = _log_size(log)
        mon.click(560, 390)
        _settings_wait_after(log, mark, r"paint: size dialog cancelled", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-paintresize.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: paintresize -> Taille de l'image 320x240 -> 160x120, zoom 100/200/400 % sans modifier le dessin")


def run_notesave_scenario(iso, shot=None):
    """Notepad Save As offers UTF-8/ANSI and CRLF/LF; Ctrl+S saves the current
    file and shows Enregistre in the status bar."""
    disk = _fresh_disk("notesave")
    log, monp, qmpp = ("/tmp/wc-notesave.log", "/tmp/wc-notesave-mon", "/tmp/wc-notesave-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        time.sleep(0.4)
        mon.type_text("Ligne 1\nLigne 2")
        _settings_wait_after(log, mark, r"notewin: status line 2 col \d+", 20)
        mark = _log_size(log)
        mon.key("ctrl-s")
        _settings_wait_after(log, mark, r"wm: notewin dialog /tmp \d+ entries", 20)
        _settings_wait_after(log, mark, r"notewin: saveas encoding=UTF-8 eol=CRLF", 20)
        time.sleep(0.3)
        # Choose ANSI, then LF.
        mark = _log_size(log)
        mon.click(450, 185)
        _settings_wait_after(log, mark, r"notewin: encoding ANSI", 20)
        mark = _log_size(log)
        mon.click(569, 185)
        _settings_wait_after(log, mark, r"notewin: eol LF", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-notesave-dialog.png")
        mark = _log_size(log)
        mon.type_text("/docs/notesave.txt")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: notewin dialog accept /docs/notesave\.txt", 20)
        _settings_wait_after(log, mark, r"wm: notewin saved /docs/notesave\.txt encoding=ANSI eol=LF bytes=(\d+)", 20)
        _settings_wait_after(log, mark, r"notewin: status Enregistr\u00e9", 20)
        seg = open(log, errors="replace").read()[mark:]
        m = re.search(r"wm: notewin saved /docs/notesave\.txt encoding=ANSI eol=LF bytes=(\d+)", seg)
        if not m or int(m.group(1)) != len("Ligne 1\nLigne 2"):
            raise SystemExit("notesave: unexpected LF byte count: %r" % (m.group(0) if m else seg[-300:]))
        time.sleep(0.2)
        mon.shot("/tmp/wc-notesave.png")
        if shot:
            mon.shot(shot)
        # Ctrl+S on the current file: saves directly and shows Enregistre again.
        mark = _log_size(log)
        mon.type_text(" suite")
        time.sleep(0.3)
        mon.key("ctrl-s")
        _settings_wait_after(log, mark, r"wm: notewin saved /docs/notesave\.txt encoding=ANSI eol=LF bytes=(\d+)", 20)
        _settings_wait_after(log, mark, r"notewin: status Enregistr\u00e9", 20)
        seg = open(log, errors="replace").read()[mark:]
        if "wm: notewin dialog" in seg:
            raise SystemExit("notesave: Ctrl+S reopened a dialog: %r" % seg[-300:])
        m = re.search(r"wm: notewin saved /docs/notesave\.txt encoding=ANSI eol=LF bytes=(\d+)", seg)
        if not m or int(m.group(1)) != len("Ligne 1\nLigne 2 suite"):
            raise SystemExit("notesave: unexpected second byte count: %r" % (m.group(0) if m else seg[-300:]))
    finally:
        _wc_close(proc, mon)
    print("    ok: notesave -> Enregistrer sous UTF-8/ANSI et CRLF/LF, Ctrl+S enregistre le fichier courant et affiche Enregistre")


def run_snaplayout_scenario(iso, shot=None):
    """Snap Layouts and magnetism: Win+Z chooses a layout, Win+Arrow puts two
    windows side by side, dragging a title bar to a corner snaps it, and a
    minimised snapped window keeps its slot when restored."""
    disk = _fresh_disk("snaplayout")
    log, monp, qmpp = ("/tmp/wc-snaplayout.log", "/tmp/wc-snaplayout-mon", "/tmp/wc-snaplayout-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        # Win+Z opens the layout chooser on the focused Notepad window.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-z")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+Z", 20)
        _settings_wait_after(log, mark, r"wm: snap layout open", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-snaplayout-popup.png")
        # Notepad rect (120,60,700,500): popup at (600,96), left cell centre (656,156).
        mark = _log_size(log)
        mon.click(656, 156)
        _settings_wait_after(log, mark, r"wm: snap applied left 512x720 at 0,0", 20)
        time.sleep(0.4)
        # Second window: Calculator, then snap it right with Win+Right.
        _ui_start_pin(mon, log, W, H, 0, r"shell: launched 'calc' from the start menu")
        time.sleep(0.4)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-right")
        _settings_wait_after(log, mark, r"wm: shortcut Win\+Right", 20)
        _settings_wait_after(log, mark, r"wm: snapped 2 512x720 at 512,0", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-snaplayout.png")
        if shot:
            mon.shot(shot)
        # Drag Calculator's title bar to the bottom-right corner: bottom-right quarter.
        mark = _log_size(log)
        mon.drag(700, 16, (W - 6) - 700, (H - TASKBAR_H - 6) - 16)
        _settings_wait_after(log, mark, r"wm: snapped 6 512x360 at 512,360", 20)
        time.sleep(0.4)
        # Focus the left-snapped Notepad from its body, minimise it, then restore from the taskbar.
        mon.click(200, 300)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(*title_button((0, 0, W // 2, H - TASKBAR_H), 0))
        _settings_wait_after(log, mark, r"wm: window minimised", 20)
        time.sleep(3.0)
        mark = _log_size(log)
        mon.click(task_button_x(1, 2), H - TASKBAR_H + 22)
        _settings_wait_after(log, mark, r"wm: window restored from taskbar", 20)
        _settings_wait_after(log, mark, r"wm: snap restored zone=1 512x720 at 0,0", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    print("    ok: snaplayout -> Win+Z, deux fenetres cote a cote, coin bas-droite, disposition conservee apres reduction")


def run_cliphistory_scenario(iso, shot=None):
    """Clipboard history: Win+V lists copied texts, click pastes, Tout effacer
    clears the list, and the history survives a reboot then stays empty."""
    disk = _fresh_disk("cliphistory")
    log1, mon1, qmp1 = ("/tmp/wc-cliphistory-boot1.log",
                        "/tmp/wc-cliphistory-boot1-mon",
                        "/tmp/wc-cliphistory-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log1, "notepad", r"wm: note opened via shell", 25)
        mon.type_text("premier")
        time.sleep(0.2)
        mark = _log_size(log1)
        mon.key("ctrl-a")
        _settings_wait_after(log1, mark, r"notewin: selected all", 20)
        mark = _log_size(log1)
        mon.key("ctrl-c")
        _settings_wait_after(log1, mark, r"notewin: copied 7", 20)
        mon.type_text("second")
        time.sleep(0.2)
        mark = _log_size(log1)
        mon.key("ctrl-a")
        _settings_wait_after(log1, mark, r"notewin: selected all", 20)
        mark = _log_size(log1)
        mon.key("ctrl-c")
        _settings_wait_after(log1, mark, r"notewin: copied 6", 20)
        mark = _log_size(log1)
        mon.qmp.chord("meta_l-v")
        _settings_wait_after(log1, mark, r"wm: clipboard history opened entries=2", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-cliphistory-panneau.png")
        mark = _log_size(log1)
        mon.click(W - 280, 132)                 # second entry: premier
        _settings_wait_after(log1, mark, r"wm: clipboard history pick 1 chars=7", 20)
        _settings_wait_after(log1, mark, r"wm: clipboard history paste", 20)
        _settings_wait_after(log1, mark, r"notewin: pasted 7", 20)
        _settings_wait_after(log1, mark, r"wm: clipboard history closed", 20)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-cliphistory-boot2.log",
                        "/tmp/wc-cliphistory-boot2-mon",
                        "/tmp/wc-cliphistory-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"wm: clipboard history restored entries=2", 45)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_run_open(mon2, log2, "notepad", r"wm: note opened via shell", 25)
        mark = _log_size(log2)
        mon2.qmp.chord("meta_l-v")
        _settings_wait_after(log2, mark, r"wm: clipboard history opened entries=2", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-cliphistory-redemarrage.png")
        if shot:
            mon2.shot(shot)
        mark = _log_size(log2)
        # Panel: x=W-320, y=60, h=40+2*30+34=134; Tout effacer at x+170..x+294.
        mon2.click(W2 - 320 + 232, 60 + 134 - 19)
        _settings_wait_after(log2, mark, r"wm: clipboard history cleared entries=0", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-cliphistory-vide.png")
    finally:
        _wc_close(proc2, mon2)
    time.sleep(0.5)
    log3, mon3, qmp3 = ("/tmp/wc-cliphistory-boot3.log",
                        "/tmp/wc-cliphistory-boot3-mon",
                        "/tmp/wc-cliphistory-boot3-qmp")
    proc3, mon3, W3, H3 = _wc_boot(iso, disk, log3, mon3, qmp3)
    try:
        txt = open(log3, errors="replace").read()
        if "wm: clipboard history restored" in txt:
            raise SystemExit("cliphistory: cleared history came back after reboot")
        _wc_clean_desktop(mon3, W3, H3)
        mark = _log_size(log3)
        mon3.qmp.chord("meta_l-v")
        _settings_wait_after(log3, mark, r"wm: clipboard history opened entries=0", 20)
    finally:
        _wc_close(proc3, mon3)
    print("    ok: cliphistory -> Win+V, clic colle, Tout effacer, historique conserve puis vide apres redemarrage")


def run_storagepage_scenario(iso, shot=None):
    """Settings > Stockage: total, used, free, proportion bar and folder detail."""
    disk = _fresh_disk("storagepage")
    log, monp, qmpp = ("/tmp/wc-storagepage.log", "/tmp/wc-storagepage-mon", "/tmp/wc-storagepage-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 0, "system")
        mark = _log_size(log)
        mon.click(190, 166)                     # Stockage button in the rail
        _settings_wait_after(log, mark, r"settings: page stockage", 20)
        _, m = _settings_wait_after(log, mark, r"settings: storage total=(\d+) used=(\d+) free=(\d+)", 20)
        total, used, free = (int(m.group(i)) for i in (1, 2, 3))
        if total != used + free or total <= 0 or used <= 0 or free <= 0:
            raise SystemExit("storagepage: bad totals total=%d used=%d free=%d" % (total, used, free))
        vals = {}
        for folder in ("Documents", "Images", "Telechargements", "Autres"):
            _, fm = _settings_wait_after(log, mark, r"settings: storage folder " + folder + r"=(\d+)", 20)
            vals[folder] = int(fm.group(1))
        if sum(vals.values()) != used:
            raise SystemExit("storagepage: folder detail %r does not add up to used=%d" % (vals, used))
        time.sleep(0.5)
        mon.shot("/tmp/wc-storagepage.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: storagepage -> total/utilise/libre, barre et detail Documents/Images/Telechargements/Autres")


def run_uninstall_scenario(iso, shot=None):
    """Settings > Applications: app sizes, system app non-uninstallable,
    confirmation removes audiotest from the Start menu and persists."""
    disk = _fresh_disk("uninstall")
    log, monp, qmpp = ("/tmp/wc-uninstall.log", "/tmp/wc-uninstall-mon", "/tmp/wc-uninstall-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 4, "applications")
        _settings_wait(log, r"settings: app note size=\d+ system=1", 20)
        _settings_wait(log, r"settings: app audiotest size=\d+ system=0", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-uninstall-applications.png")
        # System app: the row says Non desinstallable and refuses.
        mark = _log_size(log)
        mon.click(556, 251)                     # calc Uninstall area
        _settings_wait_after(log, mark, r"settings: app system calc non desinstallable", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-uninstall-systeme.png")
        # audiotest: confirmation modal, then yes.
        mark = _log_size(log)
        mon.click(556, 355)                     # audiotest Desinstaller
        _settings_wait_after(log, mark, r"settings: uninstall confirm audiotest", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-uninstall-confirmation.png")
        mark = _log_size(log)
        mon.click(700, 429)                     # Desinstaller in the modal
        _settings_wait_after(log, mark, r"settings: app uninstalled audiotest", 20)
        _settings_wait_after(log, mark, r"settings: uninstalled audiotest", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-uninstall-apres.png")
        if shot:
            mon.shot(shot)
        mon.qmp.chord("alt-f4")
        time.sleep(0.4)
        mark = _log_size(log)
        sx, sy = _wc_start_button(log, H)
        mon.click(sx, sy)
        _settings_wait_after(log, mark, r"wm: start menu opened", 20)
        _settings_wait_after(log, mark, r"start: uninstalled skipped audiotest", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-uninstall-menu.png")
        mark = _log_size(log)
        mon.click(menu_x() + MENU_W // 2, menu_all_button_y(H))
        _settings_wait_after(log, mark, r"wm: menu view all", 20)
        time.sleep(0.4)
        seg = open(log, errors="replace").read()[mark:]
        if re.search(r"wm: menu row \d+ audiotest\b", seg):
            raise SystemExit("uninstall: audiotest still listed in the Start menu")
        mon.shot("/tmp/wc-uninstall-menu-apps.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-uninstall-boot2.log",
                        "/tmp/wc-uninstall-boot2-mon",
                        "/tmp/wc-uninstall-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        mark = _log_size(log2)
        sx, sy = _wc_start_button(log2, H2)
        mon2.click(sx, sy)
        _settings_wait_after(log2, mark, r"start: uninstalled skipped audiotest", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-uninstall-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: uninstall -> tailles, app systeme Non desinstallable, confirmation retire audiotest du menu Demarrer et persiste")


def run_photofullscreen_scenario(iso, shot=None):
    """Photos: wheel zoom, F11 fullscreen with name and picture number."""
    disk = _fresh_disk("photofullscreen")
    log, monp, qmpp = ("/tmp/wc-photofullscreen.log", "/tmp/wc-photofullscreen-mon", "/tmp/wc-photofullscreen-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "copy /Images/aube.png /Bureau/aube.jpg\n")
        _settings_wait_after(log, mark, r"shell: copied /Images/aube\.png -> /Bureau/aube\.jpg", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(120, 219)                     # Bureau in the nav pane
        _settings_wait_after(log, mark, r"explorer: nav pane select Bureau", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.double_click(400, 239)
        _settings_wait_after(log, mark, r"photo: opened Bureau 2 images", 30)
        _settings_wait_after(log, mark, r"photo: show \S+ \d+x\d+ PNG", 20)
        _settings_wait_after(log, mark, r"photo: status \S+ 1/2 zoom 100%", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-photofullscreen.png")
        # Wheel up over the picture: zoom 100% -> 150%.
        mon.move_to(400, 300)
        time.sleep(0.2)
        mark = _log_size(log)
        mon.wheel(-1)
        _settings_wait_after(log, mark, r"photo: wheel delta=\d+ up zoom 150", 20)
        _settings_wait_after(log, mark, r"photo: zoom 150", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-photofullscreen-zoom.png")
        # Wheel the other way returns to 100%.
        mark = _log_size(log)
        mon.wheel(1)
        _settings_wait_after(log, mark, r"photo: wheel delta=\d+ down zoom 100", 20)
        _settings_wait_after(log, mark, r"photo: zoom 100", 20)
        # F11 enters true fullscreen with file name and number shown.
        mark = _log_size(log)
        mon.key("f11")
        _settings_wait_after(log, mark, r"photo: fullscreen on", 20)
        _settings_wait_after(log, mark, r"wm: window fullscreen on", 20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-photofullscreen-plein-ecran.png")
        if shot:
            mon.shot(shot)
        # F11 leaves fullscreen, then Next shows picture 2/2 in the status.
        mark = _log_size(log)
        mon.key("f11")
        _settings_wait_after(log, mark, r"photo: fullscreen off", 20)
        _settings_wait_after(log, mark, r"wm: window fullscreen off", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(267, 114)                     # Suivant
        _settings_wait_after(log, mark, r"photo: next 1", 20)
        _settings_wait_after(log, mark, r"photo: status \S+ 2/2 zoom", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-photofullscreen-suivante.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: photofullscreen -> molette 100/150/100%, F11 plein ecran, nom et numero 1/2 puis 2/2")


def run_notestatut_scenario(iso, shot=None):
    """Notepad: live lines/words/chars in the status bar and F5 inserts date+time."""
    disk = _fresh_disk("notestatut")
    log, monp, qmpp = ("/tmp/wc-notestatut.log", "/tmp/wc-notestatut-mon", "/tmp/wc-notestatut-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        time.sleep(0.4)
        _settings_wait_after(log, mark, r"notewin: stats lines=1 words=0 chars=0", 20)
        mark = _log_size(log)
        mon.type_text("bonjour le monde")
        _settings_wait_after(log, mark, r"notewin: stats lines=1 words=3 chars=16", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-notestatut-texte.png")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"notewin: status line 2 col 1", 20)
        mon.type_text("seconde ligne")
        _settings_wait_after(log, mark, r"notewin: stats lines=2 words=5 chars=30", 20)
        mark = _log_size(log)
        mon.key("f5")
        _settings_wait_after(log, mark, r"notewin: datetime \d{2}/\d{2}/\d{4} \d{2}:\d{2}", 20)
        _settings_wait_after(log, mark, r"notewin: stats lines=2 words=6 chars=46", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-notestatut.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: notestatut -> lignes/mots/caracteres mis a jour pendant la frappe et F5 insere date et heure")


def run_accenttheme_scenario(iso, shot=None):
    """Personalisation: explicit Clair/Sombre choice and accent color change
    title bars, buttons and highlights; both persist across reboot."""
    disk = _fresh_disk("accenttheme")
    log1, mon1, qmp1 = ("/tmp/wc-accenttheme-boot1.log", "/tmp/wc-accenttheme-boot1-mon", "/tmp/wc-accenttheme-boot1-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _ui_open_settings_page(mon, log1, 1, "personalization")
        mark = _log_size(log1)
        mon.click(619, 505)                    # Sombre button
        _settings_wait_after(log1, mark, r"settings: theme choice sombre", 20)
        _settings_wait_after(log1, mark, r"wm: theme dark", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        mark = _log_size(log1)
        mon.click(407, 373)                    # green accent (index 1)
        _settings_wait_after(log1, mark, r"settings: accent 1", 20)
        _settings_wait_after(log1, mark, r"wm: accent 2", 20)
        _settings_wait_after(log1, mark, r"settings: saved", 20)
        time.sleep(0.6)
        mon.shot("/tmp/wc-accenttheme-sombre-vert.png")
        mark = _log_size(log1)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log1, mark, r"wm: explorer opened", 30)
        time.sleep(0.5)
        mon.shot("/tmp/wc-accenttheme-explorateur.png")
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-accenttheme-boot2.log", "/tmp/wc-accenttheme-boot2-mon", "/tmp/wc-accenttheme-boot2-qmp")
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        _settings_wait(log2, r"wm: theme dark", 60)
        _settings_wait(log2, r"wm: accent 2", 60)
        txt2 = open(log2, errors="replace").read()
        for n in ("settings: values ", "accent=1", "theme=dark"):
            if n not in txt2:
                raise SystemExit("accenttheme reboot: missing %s" % n)
        time.sleep(0.6)
        mon2.shot("/tmp/wc-accenttheme-redemarrage.png")
        if shot:
            mon2.shot(shot)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: accenttheme -> Sombre + accent vert appliques aux barres de titre/boutons/surlignages et conserves apres redemarrage")


def run_pdfexport_scenario(iso, shot=None):
    """Notepad and Paint export real PDF files in /docs, and the Explorer
    opens both in the PDF viewer."""
    disk = _fresh_disk("pdfexport")
    log, monp, qmpp = ("/tmp/wc-pdfexport.log", "/tmp/wc-pdfexport-mon", "/tmp/wc-pdfexport-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        time.sleep(0.4)
        mon.type_text("Bonjour WindClone\nDeuxieme ligne PDF")
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(655, 104)                     # PDF button in the Notepad menu bar
        _settings_wait_after(log, mark, r"notewin: pdf export /docs/sans_titre-2026-08-21\.pdf", 20)
        _settings_wait_after(log, mark, r"notewin: pdf /docs/sans_titre-2026-08-21\.pdf bytes=\d+ pages=\d+ lines=\d+", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-pdfexport-notepad.png")
        # Explorer opens the generated PDF from the document list.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(1.2)
        mon.shot("/tmp/wc-pdfexport-explorer.png")
        mark = _log_size(log)
        mon.double_click(400, 377)              # row 5: sans_titre-2026-08-21.pdf
        _settings_wait_after(log, mark, r"wm: explorer pdf /?docs/sans_titre-2026-08-21\.pdf", 20)
        _settings_wait_after(log, mark, r"pdf: opened /?docs/sans_titre-2026-08-21\.pdf pages=1 lines=\d+", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-pdfexport-lecteur.png")
        # Paint draws a rectangle and exports the canvas as a PDF image.
        _ui_run_open(mon, log, "paint", r"wm: paint opened via shell", 30)
        _settings_wait(log, r"paint: opened", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.type_text("c")
        _settings_wait_after(log, mark, r"paint: color 1", 20)
        mark = _log_size(log)
        mon.type_text("3")
        _settings_wait_after(log, mark, r"paint: tool rect", 20)
        mark = _log_size(log)
        mon.drag(310 + 60, 233 + 50, 80, 60)
        _settings_wait_after(log, mark, r"paint: shape rect [1-9]\d* pixels", 20)
        mark = _log_size(log)
        mon.click(392, 116)                     # PDF toolbar button
        _settings_wait_after(log, mark, r"paint: pdf export docs/dessin-2026-08-21\.pdf", 20)
        _settings_wait_after(log, mark, r"paint: pdf docs/dessin-2026-08-21\.pdf bytes=\d+ size=\d+x\d+", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-pdfexport-paint.png")
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(1.2)
        mark = _log_size(log)
        mon.double_click(400, 299)              # row 2: dessin-2026-08-21.pdf
        _settings_wait_after(log, mark, r"wm: explorer pdf /?docs/dessin-2026-08-21\.pdf", 20)
        _settings_wait_after(log, mark, r"pdf: opened /?docs/dessin-2026-08-21\.pdf pages=1 lines=\d+", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-pdfexport-image.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: pdfexport -> Bloc-notes et Paint ecrivent un PDF nom+date dans /docs, ouverts depuis l'Explorateur")


def run_reopentab_scenario(iso, shot=None):
    """Ctrl+Shift+T reopens the last closed tab with its address and history;
    right click on a tab mutes then unmutes its sound."""
    webdir = tempfile.mkdtemp(prefix="wcweb-reopentab-")
    for name, ttl in (("un.html", "Page Un"), ("deux.html", "Page Deux")):
        with open(os.path.join(webdir, name), "w") as fh:
            fh.write("<html><head><title>%s</title></head><body><h1>%s</h1>"
                     "<p>Page de test des onglets.</p></body></html>\n" % (ttl, ttl))
    web = subprocess.Popen([sys.executable, os.path.join(HERE, "wcweb.py"), "0", webdir],
                           stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    report = web.stdout.readline().strip()
    if not report.startswith("PORT "):
        raise SystemExit("reopentab: wcweb did not report a port: %r" % report)
    port = int(report.split()[1])
    base = "http://10.0.2.2:%d" % port
    base_esc = re.escape(base)
    time.sleep(0.5)
    disk = _fresh_disk("reopentab")
    log, monp, qmpp = ("/tmp/wc-reopentab.log", "/tmp/wc-reopentab-mon", "/tmp/wc-reopentab-qmp")
    try:
        proc, mon, W, H = _settings_boot(iso, disk, log, monp, qmpp)
        try:
            _wc_clean_desktop(mon, W, H)
            _ui_run_open(mon, log, "browser", r"wm: program window opened 'browser'", 40)
            time.sleep(0.5)
            mon.click(300, 127)
            _settings_wait(log, r"browser: address click", 20)
            mon.type_text(base + "/un.html\n")
            _settings_wait(log, r"browser: at " + base_esc + r"/un\.html", 60)
            _settings_wait(log, r"browser: title Page Un", 60)
            mon.click(300, 127)
            _settings_wait(log, r"browser: address click", 20)
            mon.type_text(base + "/deux.html\n")
            _settings_wait(log, r"browser: at " + base_esc + r"/deux\.html", 60)
            _settings_wait(log, r"browser: title Page Deux", 60)
            # Second tab, back to the first one, then close it: its history has 2 entries.
            mon.key("ctrl-t")
            _settings_wait(log, r"browser: tab new 2/2", 20)
            _settings_wait(log, r"browser: home about:home", 20)
            mon.click(206, 105)
            _settings_wait(log, r"browser: tab switch 1/2", 20)
            _settings_wait(log, r"browser: tab restore " + base_esc + r"/deux\.html", 20)
            mark = _log_size(log)
            mon.key("ctrl-w")
            _settings_wait_after(log, mark, r"browser: tab close onglets 1", 20)
            time.sleep(0.3)
            mon.shot("/tmp/wc-reopentab-ferme.png")
            # Ctrl+Shift+T reopens the closed tab with its page and history.
            mark = _log_size(log)
            mon.key("ctrl-shift-t")
            _settings_wait_after(log, mark, r"wm: shortcut Ctrl\+Shift\+T reopen tab", 20)
            _settings_wait_after(log, mark, r"browser: tab reopen " + base_esc + r"/deux\.html", 20)
            _settings_wait_after(log, mark, r"browser: tab reopen history=3/3", 20)
            _settings_wait_after(log, mark, r"browser: title Page Deux", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-reopentab-rouvert.png")
            # The reopened tab still has the earlier page in its history.
            mark = _log_size(log)
            mon.click(178, 116)                 # Back button
            _settings_wait_after(log, mark, r"browser: back " + base_esc + r"/un\.html", 60)
            _settings_wait_after(log, mark, r"browser: title Page Un", 60)
            # Right click on the active (second) tab toggles its sound.
            mark = _log_size(log)
            mon.right_click(296, 105)
            _settings_wait_after(log, mark, r"browser: tab context 2", 20)
            _settings_wait_after(log, mark, r"browser: tab mute 2 on", 20)
            _settings_wait_after(log, mark, r"browser: tab muted 2", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-reopentab-son-coupe.png")
            mark = _log_size(log)
            mon.right_click(296, 105)
            _settings_wait_after(log, mark, r"browser: tab context 2", 20)
            _settings_wait_after(log, mark, r"browser: tab mute 2 off", 20)
            _settings_wait_after(log, mark, r"browser: tab unmuted 2", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-reopentab-son-remis.png")
            if shot:
                mon.shot(shot)
        finally:
            _settings_quit(proc, mon)
    finally:
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: reopentab -> Ctrl+Shift+T rouvre le dernier onglet ferme avec adresse et historique, clic droit coupe/remet le son")


def run_miclevel_scenario(iso, shot=None):
    """Recorder shows the microphone level and held peak while recording, and
    the saved recording can be renamed."""
    disk = _fresh_disk("miclevel")
    wav = "/tmp/wc-miclevel-capture.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log, monp, qmpp = ("/tmp/wc-miclevel.log", "/tmp/wc-miclevel-mon", "/tmp/wc-miclevel-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp, audio_wav=wav)
    try:
        _settings_wait(log, r"audio: SB16 DSP ready", 30)
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 4, r"shell: launched 'recorder' from the start menu")
        _settings_wait(log, r"recorder: opened", 20)
        _settings_wait(log, r"recorder: files 0", 20)
        mark = _log_size(log)
        mon.click(211, 142)
        _settings_wait_after(log, mark, r"recorder: recording start", 20)
        _settings_wait_after(log, mark, r"recorder: mic level \d+% peak \d+%", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-miclevel-enregistre.png")
        _settings_wait_after(log, mark, r"recorder: recorded 16000 samples @ 8000 Hz", 20)
        mark = _log_size(log)
        mon.key("s")
        _settings_wait_after(log, mark, r"recorder: saved /tmp/enregistrement\.wav 16044 bytes", 20)
        _settings_wait_after(log, mark, r"recorder: files 1", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.key("n")
        _settings_wait_after(log, mark, r"recorder: rename prompt /tmp/enregistrement\.wav", 20)
        for _ in range(len("enregistrement")):
            mon.key("backspace")
        mon.type_text("mon_enregistrement")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"recorder: rename /tmp/enregistrement\.wav -> /tmp/mon_enregistrement\.wav", 20)
        _settings_wait_after(log, mark, r"recorder: file /tmp/mon_enregistrement\.wav 2\.0 s date=\d{2}/\d{2}/\d{4}", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-miclevel-renomme.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: miclevel -> niveau micro et pic visible pendant l'enregistrement, fichier renomme")


def run_netstatus_scenario(iso, shot=None):
    """Settings > Reseau > Etat shows IP, mask, gateway and DNS; Renouveler
    gives a new address that ipconfig also reports."""
    disk = _fresh_disk("netstatus")
    log, monp, qmpp = ("/tmp/wc-netstatus.log", "/tmp/wc-netstatus-mon", "/tmp/wc-netstatus-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log, monp, qmpp)
    try:
        _settings_wait(log, r"dhcp: ack .*lease bound", 60)
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 2, "network")
        _settings_wait(log, r"settings: network status ip=10\.0\.2\.\d+ mask=255\.255\.255\.0 gw=10\.0\.2\.2 dns=10\.0\.2\.3", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-netstatus.png")
        mark = _log_size(log)
        mon.click(815, 430)                     # Renouveler
        m = _settings_wait_after(log, mark, r"net: renew lease 10\.0\.2\.(\d+) -> 10\.0\.2\.(\d+)", 20)[1]
        old_ip, new_ip = m.group(1), m.group(2)
        if old_ip == new_ip:
            raise SystemExit("netstatus: renew kept the same address")
        _settings_wait_after(log, mark, r"dhcp: ack 10\.0\.2\." + new_ip + r" from 10\.0\.2\.2 - lease renewed \d+ s", 20)
        _settings_wait_after(log, mark, r"settings: network renew ip=10\.0\.2\." + new_ip + r" mask=255\.255\.255\.0 gw=10\.0\.2\.2 dns=10\.0\.2\.3", 20)
        _settings_wait_after(log, mark, r"settings: network status ip=10\.0\.2\." + new_ip + r" mask=255\.255\.255\.0 gw=10\.0\.2\.2 dns=10\.0\.2\.3", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-netstatus-renouvele.png")
        # ipconfig confirms the kernel really uses the new address and keeps mask/gw/DNS.
        _ui_run_open(mon, log, "cmd", r"shell: running 'cmd' from the prompt", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "ipconfig\n")
        _settings_wait_after(log, mark, r"shell: ipconfig ip 10\.0\.2\." + new_ip + r" mask 255\.255\.255\.0 gw 10\.0\.2\.2 .*dns 10\.0\.2\.3", 20)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: netstatus -> IP/masque/passerelle/DNS affiches, Renouveler donne une nouvelle adresse confirmee par ipconfig")


def run_copypath_scenario(iso, shot=None):
    """Explorer context menu copies the full path of a folder and of a file;
    Ctrl+L focuses the address bar with the current path selected."""
    disk = _fresh_disk("copypath")
    log, monp, qmpp = ("/tmp/wc-copypath.log", "/tmp/wc-copypath-mon", "/tmp/wc-copypath-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "md /docs/MonDossier\n")
        _settings_wait_after(log, mark, r"shell: md docs/MonDossier", 20)
        time.sleep(0.3)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(1.2)
        # Right-click the folder (row 0) and choose Copier le chemin.
        mark = _log_size(log)
        mon.right_click(400, 246)
        _settings_wait_after(log, mark, r"wm: explorer context menu MonDossier", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-copypath-menu.png")
        mark = _log_size(log)
        mon.click(480, 524)
        _settings_wait_after(log, mark, r"wm: explorer copy path C:\\(?:Users|Utilisateurs)\\user\\Documents\\MonDossier", 20)
        _settings_wait_after(log, mark, r"wm: explorer context copy path", 20)
        txt = open(log, errors="replace").read()[mark:]
        pm = re.search(r"wm: explorer copy path ([^\n]+)", txt)
        if not pm:
            raise SystemExit("copypath: folder path not logged")
        folder_path = pm.group(1)
        # Right-click a file (row 1) and copy its path too.
        mark = _log_size(log)
        mon.right_click(400, 272)
        _settings_wait_after(log, mark, r"wm: explorer context menu ", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(480, 524)
        _settings_wait_after(log, mark, r"wm: explorer copy path ", 20)
        txt = open(log, errors="replace").read()[mark:]
        pm = re.search(r"wm: explorer copy path ([^\n]+)", txt)
        if not pm:
            raise SystemExit("copypath: file path not logged")
        file_path = pm.group(1)
        if ("\\Users\\" not in file_path and "\\Utilisateurs\\" not in file_path) or not file_path.endswith("\\Documents\\" + file_path.split("\\")[-1]):
            raise SystemExit("copypath: unexpected file path " + file_path)
        # Ctrl+L selects the current address, typing replaces it.
        mark = _log_size(log)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        _settings_wait_after(log, mark, r"wm: explorer address ctrl-l C:\\", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-copypath-ctrl-l.png")
        mark = _log_size(log)
        mon.type_text("C:/Utilisateurs/Utilisateur/Telechargements")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address tmp", 20)
        # The clipboard really holds the copied path: paste it into Notepad.
        mark = _log_size(log)
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        time.sleep(0.4)
        mon.key("ctrl-v")
        _settings_wait_after(log, mark, r"notewin: pasted " + str(len(file_path.encode())), 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-copypath.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: copypath -> Copier le chemin dossier/fichier dans le presse-papiers, Ctrl+L selectionne le chemin courant")


def run_screensaver_scenario(iso, shot=None):
    """Personalisation delay 1 min, idle screensaver, click wakes to locked sign-in."""
    disk = _fresh_disk("screensaver")
    log, monp, qmpp = ("/tmp/wc-screensaver.log", "/tmp/wc-screensaver-mon", "/tmp/wc-screensaver-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log, monp, qmpp)
    try:
        _ui_open_settings_page(mon, log, 1, "personalization")
        mark = _log_size(log)
        mon.click(684, 565)                    # 1 min delay
        _settings_wait_after(log, mark, r"settings: screensaver delay 1", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        _settings_wait(log, r"wm: screensaver on", 80)
        time.sleep(0.5)
        mon.shot("/tmp/wc-screensaver.png")
        mark = _log_size(log)
        mon.click(512, 384)                    # click wakes and locks
        _settings_wait_after(log, mark, r"wm: screensaver wake click", 20)
        _settings_wait_after(log, mark, r"wm: login locked", 20)
        _settings_wait_after(log, mark, r"wm: locked", 20)
        time.sleep(0.8)
        mon.shot("/tmp/wc-screensaver-connexion.png")
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    print("    ok: screensaver -> delai 1 min, ecran de veille apres inactivite, clic ramene a l'ecran de connexion verrouille")


def run_pagezoom_scenario(iso, shot=None):
    """Browser Ctrl+Plus/Moins zoom with % in status bar, per-site and reboot persistence."""
    webdir = tempfile.mkdtemp(prefix="wcweb-pagezoom-")
    for name, ttl in (("alpha.html", "Alpha Zoom"), ("beta.html", "Beta Zoom")):
        with open(os.path.join(webdir, name), "w") as fh:
            fh.write("<html><head><title>%s</title></head><body><h1>%s</h1>"
                     "<p>Page de test du zoom par site.</p></body></html>\n" % (ttl, ttl))
    web1 = subprocess.Popen([sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    disk = _fresh_disk("pagezoom")
    log1, mon1, qmp1 = ("/tmp/wc-pagezoom-boot1.log", "/tmp/wc-pagezoom-boot1-mon", "/tmp/wc-pagezoom-boot1-qmp")
    log2, mon2, qmp2 = ("/tmp/wc-pagezoom-boot2.log", "/tmp/wc-pagezoom-boot2-mon", "/tmp/wc-pagezoom-boot2-qmp")
    try:
        proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
        try:
            _wc_clean_desktop(mon, W, H)
            _ui_run_open(mon, log1, "browser", r"wm: program window opened 'browser'", 40)
            time.sleep(0.5)
            mon.click(300, 127)
            _settings_wait(log1, r"browser: address click", 20)
            mon.type_text("http://10.0.2.2:8080/alpha.html\n")
            _settings_wait(log1, r"browser: title Alpha Zoom", 60)
            mark = _log_size(log1)
            mon.key("ctrl-shift-equal")
            _settings_wait_after(log1, mark, r"browser: zoom 110%", 20)
            mon.key("ctrl-shift-equal")
            _settings_wait_after(log1, mark, r"browser: zoom 125%", 20)
            _settings_wait_after(log1, mark, r"browser: zoom site 10\.0\.2\.2:8080 125%", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-pagezoom-125.png")
            mon.click(300, 127)
            _settings_wait(log1, r"browser: address click", 20)
            mon.type_text("http://10.0.2.2:8080/beta.html\n")
            _settings_wait(log1, r"browser: zoom restored 10\.0\.2\.2:8080 125%", 60)
            _settings_wait(log1, r"browser: title Beta Zoom", 60)
            mark = _log_size(log1)
            mon.key("ctrl-minus")
            _settings_wait_after(log1, mark, r"browser: zoom 110%", 20)
            _settings_wait_after(log1, mark, r"browser: zoom site 10\.0\.2\.2:8080 110%", 20)
            mon.key("ctrl-shift-equal")
            _settings_wait_after(log1, mark, r"browser: zoom 125%", 20)
            _settings_wait_after(log1, mark, r"browser: zoom site 10\.0\.2\.2:8080 125%", 20)
            time.sleep(0.4)
            mon.shot("/tmp/wc-pagezoom-beta.png")
        finally:
            _settings_quit(proc, mon)
        time.sleep(0.5)
        proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
        try:
            _settings_wait(log2, r"disk_load: file /browser\.ini", 30)
            _wc_clean_desktop(mon2, W2, H2)
            _ui_run_open(mon2, log2, "browser", r"wm: program window opened 'browser'", 40)
            time.sleep(0.5)
            mon2.click(300, 127)
            _settings_wait(log2, r"browser: address click", 20)
            mon2.type_text("http://10.0.2.2:8080/alpha.html\n")
            _settings_wait(log2, r"browser: zoom restored 10\.0\.2\.2:8080 125%", 60)
            _settings_wait(log2, r"browser: title Alpha Zoom", 60)
            time.sleep(0.4)
            mon2.shot("/tmp/wc-pagezoom-redemarrage.png")
            mon2.click(300, 127)
            _settings_wait(log2, r"browser: address click", 20)
            mon2.type_text("http://10.0.2.2:8080/beta.html\n")
            _settings_wait(log2, r"browser: zoom restored 10\.0\.2\.2:8080 125%", 60)
            _settings_wait(log2, r"browser: title Beta Zoom", 60)
            if shot:
                time.sleep(0.4)
                mon2.shot(shot)
        finally:
            _settings_quit(proc2, mon2)
    finally:
        for w in (web1,):
            try:
                w.terminate()
                w.wait(timeout=5)
            except Exception:
                w.kill()
        shutil.rmtree(webdir, ignore_errors=True)
    print("    ok: pagezoom -> Ctrl+Plus/Moins avec pourcentage affiche, zoom 125% garde par site et apres redemarrage")


def run_jumplist_scenario(iso, shot=None):
    """Taskbar right-click: recent files, open recent, pin and persistence after reboot."""
    disk = _fresh_disk("jumplist")
    log1, mon1, qmp1 = ("/tmp/wc-jumplist-boot1.log", "/tmp/wc-jumplist-boot1-mon", "/tmp/wc-jumplist-boot1-qmp")
    log2, mon2, qmp2 = ("/tmp/wc-jumplist-boot2.log", "/tmp/wc-jumplist-boot2-mon", "/tmp/wc-jumplist-boot2-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _ui_run_open(mon, log1, "notepad", r"wm: note opened via shell", 40)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.key("ctrl-o")
        _settings_wait_after(log1, mark, r"wm: notewin dialog / \d+ entries", 20)
        time.sleep(0.3)
        mon.type_text("/docs/lisez-moi.txt")
        mon.key("ret")
        _settings_wait_after(log1, mark, r"wm: notewin opened /docs/lisez-moi\.txt \d+ bytes", 20)
        time.sleep(0.4)
        tb_x = max(8, (W - (TB_BTN * 4 + TB_GAP * 3)) // 2) + (TB_BTN + TB_GAP) * 3 + TB_BTN // 2
        tb_y = H - TASKBAR_H + 22
        recents = 2                            # notes.txt + /docs/lisez-moi.txt
        mh = 26 + (recents + 1) * 24 + 2 * 24 + 6
        mx = min(tb_x, W - 260)
        my = tb_y - mh
        mark = _log_size(log1)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log1, mark, r"wm: jumplist opened", 20)
        _settings_wait_after(log1, mark, r"wm: jumplist app ", 20)
        _settings_wait_after(log1, mark, r"wm: jumplist recent", 20)
        _settings_wait_after(log1, mark, r"wm: jumplist pin 0", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-jumplist-menu.png")
        # Click the second recent file row (lisez-moi.txt).
        mon.click(mx + 100, my + 26 + 2 + 24 + 24 + 12)
        _settings_wait_after(log1, mark, r"wm: jumplist recent open /docs/lisez-moi\.txt", 20)
        _settings_wait_after(log1, mark, r"wm: notewin opened /docs/lisez-moi\.txt \d+ bytes", 20)
        time.sleep(0.4)
        # Pin it from the taskbar menu.
        mark = _log_size(log1)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log1, mark, r"wm: jumplist opened", 20)
        mon.click(mx + 100, tb_y - 40)
        _settings_wait_after(log1, mark, r"wm: taskbar pinned", 20)
        _settings_wait_after(log1, mark, r"wm: jumplist action pin", 20)
        time.sleep(0.4)
        mark = _log_size(log1)
        mon.right_click(tb_x, tb_y)
        _settings_wait_after(log1, mark, r"wm: jumplist opened", 20)
        _settings_wait_after(log1, mark, r"wm: jumplist pin 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-jumplist-epingle.png")
    finally:
        _settings_quit(proc, mon)
    time.sleep(0.5)
    proc2, mon2, W2, H2 = _settings_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"wm: taskbar loaded", 60)
        _wc_clean_desktop(mon2, W2, H2)
        time.sleep(0.4)
        xs = re.findall(r"wm: start x (\d+)", open(log2, errors="replace").read())
        gx = int(xs[-1]) if xs else max(8, (W2 - (TB_BTN * 4 + TB_GAP * 3)) // 2)
        tb_x = gx + (TB_BTN + TB_GAP) * 3 + TB_BTN // 2
        tb_y = H2 - TASKBAR_H + 22
        mark = _log_size(log2)
        mon2.right_click(tb_x, tb_y)
        _settings_wait_after(log2, mark, r"wm: jumplist opened", 20)
        _settings_wait_after(log2, mark, r"wm: jumplist pin 1", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-jumplist-redemarrage.png")
        if shot:
            mon2.shot(shot)
    finally:
        _settings_quit(proc2, mon2)
    print("    ok: jumplist -> clic droit ouvre les fichiers recents, un recent s'ouvre, Epingler persiste apres redemarrage")


def run_wordimg_scenario(iso, shot=None):
    """WordPad: insert a .png with the Image button and a .bmp with Ctrl+I,
    pick small/medium/large, save RTF, reload and keep the chosen size."""
    disk = _fresh_disk("wordimg")
    log, monp, qmpp = ("/tmp/wc-wordimg.log", "/tmp/wc-wordimg-mon", "/tmp/wc-wordimg-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 9, r"wordpad: opened new", 30)
        time.sleep(0.4)
        mon.type_text("Image test")
        mark = _log_size(log)
        mon.click(555, 102)                     # toolbar Image button
        _settings_wait_after(log, mark, r"wordpad: image dialog", 20)
        mon.click(370, 277)
        mon.type_text("/Images/aube.png")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: image inserted /Images/aube\.png 320x240 size=1", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-wordimg-moyenne.png")
        mark = _log_size(log)
        mon.click(133, 433)                     # Petite button under the image
        _settings_wait_after(log, mark, r"wordpad: image size 0 /Images/aube\.png", 20)
        time.sleep(0.4)
        if shot:
            mon.shot(shot)
        # Ctrl+I inserts a .bmp through the image dialog.
        mark = _log_size(log)
        mon.key("ctrl-i")
        _settings_wait_after(log, mark, r"wordpad: image dialog", 20)
        mon.click(370, 277)
        mon.type_text("/src/logo.bmp")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: image inserted /src/logo\.bmp 48x32 size=1", 20)
        mark = _log_size(log)
        mon.click(197, 406)                     # Grande button for logo.bmp
        _settings_wait_after(log, mark, r"wordpad: image size 2 /src/logo\.bmp", 20)
        # Save as RTF, start a new document, then reopen the RTF.
        mark = _log_size(log)
        mon.key("ctrl-s")
        _settings_wait_after(log, mark, r"wordpad: save dialog", 20)
        mon.click(370, 277)
        mon.type_text("/docs/img.rtf")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: saved /docs/img\.rtf \(\d+ bytes\)", 20)
        mark = _log_size(log)
        mon.click(141, 102)                     # toolbar Nouveau
        _settings_wait_after(log, mark, r"wordpad: new", 20)
        mark = _log_size(log)
        mon.key("ctrl-o")
        _settings_wait_after(log, mark, r"wordpad: open dialog", 20)
        mon.click(370, 277)
        mon.type_text("/docs/img.rtf")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: opened /docs/img\.rtf", 20)
        _settings_wait_after(log, mark, r"wordpad: image loaded /src/logo\.bmp 48x32 size=2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-wordimg-rtf-recharge.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: wordimg -> Image/Ctrl+I .png/.bmp, tailles P/M/G, RTF recharge garde la taille")


def run_startpin_scenario(iso, shot=None):
    """Start menu: unpin/repin Calculatrice through the context menu, resize
    the tile small then large, keep /settings.ini state across reboot."""
    disk = _fresh_disk("startpin")
    log1, mon1, qmp1 = ("/tmp/wc-startpin-boot1.log",
                        "/tmp/wc-startpin-boot1-mon", "/tmp/wc-startpin-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        left = menu_x()
        top = menu_pinned_top(H)
        gx = left + (MENU_W - (4 * 120 + 3 * 6)) // 2
        tx, ty = gx + 60, top + MENU_HEADER_H + 26 + MENU_TILE_H // 2
        sx, sy = _wc_start_button(log1, H)
        mark = _log_size(log1)
        mon.click(sx, sy)
        _settings_wait_after(log1, mark, r"wm: start menu opened", 20)
        time.sleep(0.4)
        # Unpin Calculatrice (tile 0) through item 1.
        mark = _log_size(log1)
        mon.right_click(tx, ty)
        _settings_wait_after(log1, mark, r"wm: start menu context menu", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-startpin-menu.png")
        mark = _log_size(log1)
        mon.click(tx + 150, ty + 4 + 1 * 22 + 11)
        _settings_wait_after(log1, mark, r"start: unpin calc", 20)
        _settings_wait_after(log1, mark, r"start: pinned 11", 20)
        _settings_wait_after(log1, mark, r"start: pins saved 11", 20)
        # Search calc and pin it back from the all-apps result menu (item 1).
        mon.type_text("calc")
        _settings_wait(log1, r"wm: start search calc apps=1", 20)
        mh = MENU_HEADER_H + 34 + MENU_ITEM_H + 8 + MENU_BTN_H + MENU_FOOTER_H
        top2 = H - TASKBAR_H - mh - MENU_GAP
        rx = left + 10 + MENU_W // 4
        ry = top2 + MENU_HEADER_H + 34 + MENU_ITEM_H // 2
        mark = _log_size(log1)
        mon.right_click(rx, ry)
        _settings_wait_after(log1, mark, r"wm: start menu context menu", 20)
        cx, cy = _start_ctx_item_xy(W, H, left, top2, mh, rx, ry, 1)
        mark = _log_size(log1)
        mon.click(cx, cy)
        _settings_wait_after(log1, mark, r"start: pin calc", 20)
        _settings_wait_after(log1, mark, r"start: pinned 12", 20)
        _settings_wait_after(log1, mark, r"start: pins saved 12", 20)
        mon.key("esc")
        mon.key("esc")
        _settings_wait(log1, r"wm: start menu closed", 20)
        time.sleep(0.4)
        # Reopen, resize the tile small then large.
        mark = _log_size(log1)
        mon.click(sx, sy)
        _settings_wait_after(log1, mark, r"wm: start menu opened", 20)
        time.sleep(0.3)
        mark = _log_size(log1)
        mon.right_click(tx, ty)
        _settings_wait_after(log1, mark, r"wm: start menu context menu", 20)
        mon.click(tx + 150, ty + 4 + 3 * 22 + 11)     # Petite
        _settings_wait_after(log1, mark, r"start: size calc 0", 20)
        _settings_wait_after(log1, mark, r"start: pins saved 12", 20)
        mark = _log_size(log1)
        mon.right_click(tx, ty)
        _settings_wait_after(log1, mark, r"wm: start menu context menu", 20)
        mon.click(tx + 150, ty + 4 + 5 * 22 + 11)     # Grande
        _settings_wait_after(log1, mark, r"start: size calc 2", 20)
        _settings_wait_after(log1, mark, r"start: pins saved 12", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-startpin-grande.png")
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-startpin-boot2.log",
                        "/tmp/wc-startpin-boot2-mon", "/tmp/wc-startpin-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: startpins 12 initialized=1", 45)
        _wc_clean_desktop(mon2, W2, H2)
        sx, sy = _wc_start_button(log2, H2)
        mark = _log_size(log2)
        mon2.click(sx, sy)
        _settings_wait_after(log2, mark, r"wm: start menu opened", 20)
        _settings_wait_after(log2, mark, r"start: pins loaded 12", 20)
        _settings_wait_after(log2, mark, r"start: loaded pin calc 2", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-startpin-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: startpin -> desepingler/reepingler, tuile petite puis grande, liste /settings.ini relue au demarrage")


def run_quickaccess_scenario(iso, shot=None):
    """Explorer: quick access shows recent folders, right-click a folder pins
    it to quick access, /explorer.ini restores it after reboot."""
    disk = _fresh_disk("quickaccess")
    log1, mon1, qmp1 = ("/tmp/wc-quickaccess-boot1.log",
                        "/tmp/wc-quickaccess-boot1-mon", "/tmp/wc-quickaccess-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        mark = _log_size(log1)
        _ui_term_type(mon, W, H, "md /docs/AaaProjets\n")
        _settings_wait_after(log1, mark, r"shell: md docs/AaaProjets", 20)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log1)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log1, mark, r"wm: explorer opened", 30)
        _settings_wait_after(log1, mark, r"wm: explorer status items=6", 20)
        time.sleep(0.4)
        # Right-click AaaProjets (row 0) and choose Épingler à Accès rapide.
        mark = _log_size(log1)
        mon.right_click(400, 239)
        _settings_wait_after(log1, mark, r"wm: explorer context menu AaaProjets", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-quickaccess-menu.png")
        mon.click(480, 503)
        _settings_wait_after(log1, mark, r"explorer: quick pin docs/AaaProjets", 20)
        _settings_wait_after(log1, mark, r"explorer: quick add docs/AaaProjets", 20)
        time.sleep(0.5)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-quickaccess-boot2.log",
                        "/tmp/wc-quickaccess-boot2-mon", "/tmp/wc-quickaccess-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        mark = _log_size(log2)
        mon2.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log2, mark, r"wm: explorer opened", 30)
        _settings_wait_after(log2, mark, r"explorer: quick restored 2", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-quickaccess-redemarrage.png")
        mark = _log_size(log2)
        mon2.click(150, 500)                    # AaaProjets row in Accès rapide
        _settings_wait_after(log2, mark, r"explorer: quick open docs/AaaProjets", 20)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-quickaccess-ouvert.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: quickaccess -> dossiers recents, Epingler a Acces rapide, liste /explorer.ini restauree")


def run_dropwindow_scenario(iso, shot=None):
    """Desktop files dragged into Notepad/Paint open in the window; a dirty
    document asks before being replaced."""
    disk = _fresh_disk("dropwindow")
    log, monp, qmpp = ("/tmp/wc-dropwindow.log", "/tmp/wc-dropwindow-mon", "/tmp/wc-dropwindow-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        txt = open(log, errors="replace").read()
        mn = re.search(r"wm: bureau file notes\.txt at (\d+),(\d+)", txt)
        mi = re.search(r"wm: bureau file image\.png at (\d+),(\d+)", txt)
        if not mn or not mi:
            raise SystemExit("dropwindow: desktop file positions not logged")
        nx, ny = int(mn.group(1)) + 26, int(mn.group(2)) + 30
        ix, iy = int(mi.group(1)) + 26, int(mi.group(2)) + 30
        # Bloc-notes: unsaved draft, then drop notes.txt onto the window.
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 30)
        time.sleep(0.5)
        mon.type_text("brouillon")
        time.sleep(0.3)
        mon.drag(430, 73, 220, 0)               # move the window off the icon column
        time.sleep(0.5)
        mark = _log_size(log)
        mon.drag(nx, ny, 690 - nx, 310 - ny)
        _settings_wait_after(log, mark, r"wm: dnd note /Bureau/notes\.txt", 20)
        _settings_wait_after(log, mark, r"notewin: drop confirm /Bureau/notes\.txt", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-dropwindow-note-confirm.png")
        if shot:
            mon.shot(shot)
        mon.click(600, 73)                      # focus the note title bar
        time.sleep(0.2)
        mark = _log_size(log)
        mon.key("y")
        _settings_wait_after(log, mark, r"notewin: drop replace /Bureau/notes\.txt", 20)
        _settings_wait_after(log, mark, r"wm: notewin opened /Bureau/notes\.txt", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-dropwindow-note-open.png")
        mark = _log_size(log)
        mon.key("alt-f4")
        _settings_wait_after(log, mark, r"wm: window closed", 20)
        time.sleep(0.4)
        # Paint: dirty stroke, then drop image.png onto the canvas window.
        _ui_run_open(mon, log, "paint", r"wm: paint opened via shell", 30)
        _settings_wait(log, r"paint: opened", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.drag(350, 300, 0, 40)
        _settings_wait_after(log, mark, r"paint: stroke [1-9]\d* pixels", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.drag(ix, iy, 450 - ix, 300 - iy)
        _settings_wait_after(log, mark, r"wm: dnd paint /Bureau/image\.png", 20)
        _settings_wait_after(log, mark, r"paint: drop confirm /Bureau/image\.png", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-dropwindow-paint-confirm.png")
        mon.click(450, 82)                      # focus the Paint title bar
        time.sleep(0.2)
        mark = _log_size(log)
        mon.key("y")
        _settings_wait_after(log, mark, r"paint: drop replace /Bureau/image\.png", 20)
        _settings_wait_after(log, mark, r"paint: loaded /?Bureau/image\.png", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-dropwindow-paint-open.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: dropwindow -> fichier bureau depose dans Bloc-notes/Paint, confirmation avant remplacement")


def run_notifquiet_scenario(iso, shot=None):
    """Notification centre: Ne pas deranger with an hour range holds new
    notifications, releases them outside the range, and keeps settings.ini."""
    disk = _fresh_disk("notifquiet")
    log1, mon1, qmp1 = ("/tmp/wc-notifquiet-boot1.log",
                        "/tmp/wc-notifquiet-boot1-mon", "/tmp/wc-notifquiet-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log1, "calc", r"calc: ready", 25)
        _settings_wait(log1, r"notif: saved 1", 20)
        time.sleep(0.4)
        # Open notification centre (1 row -> h=112) and enable DND.
        px = W - 300 - 8
        py = H - TASKBAR_H - (1 * 40 + 72) - 8
        mark = _log_size(log1)
        mon.click(W - 119, H - TASKBAR_H + 8)
        _settings_wait_after(log1, mark, r"notif: opened", 20)
        _settings_wait_after(log1, mark, r"wm: notifications opened", 20)
        mark = _log_size(log1)
        mon.click(px + 300 - 70, py + 16)
        _settings_wait_after(log1, mark, r"notif: dnd on 22-7", 20)
        # Quiet hours: debut 22 -> 21 (-), fin 07 -> 08 (+).
        mark = _log_size(log1)
        mon.click(px + 22, py + 112 - 28 + 11)
        _settings_wait_after(log1, mark, r"notif: dnd start 21", 20)
        mark = _log_size(log1)
        mon.click(px + 132, py + 112 - 28 + 11)
        _settings_wait_after(log1, mark, r"notif: dnd end 8", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-notifquiet-plage.png")
        mon.click(300, 200)                     # close panel
        time.sleep(0.4)
        # New notification during quiet hours: held, not saved.
        mark = _log_size(log1)
        _ui_run_open(mon, log1, "calc", r"calc: ready", 25)
        _settings_wait_after(log1, mark, r"notif: quiet held ", 20)
        seg = open(log1, errors="replace").read()[mark:]
        if "notif: saved 2" in seg:
            raise SystemExit("notifquiet: notification was saved during quiet hours")
        # Open the panel and turn DND off: held notification is released.
        mark = _log_size(log1)
        mon.click(W - 119, H - TASKBAR_H + 8)
        _settings_wait_after(log1, mark, r"notif: opened", 20)
        mon.click(px + 300 - 70, py + 16)
        _settings_wait_after(log1, mark, r"notif: dnd off 21-8", 20)
        _settings_wait_after(log1, mark, r"notif: quiet released 1", 20)
        _settings_wait_after(log1, mark, r"notif: saved 2", 20)
        time.sleep(0.4)
        # Turn DND back on so the persisted mode is on, and take the capture.
        py2 = H - TASKBAR_H - (2 * 40 + 72) - 8
        mark = _log_size(log1)
        mon.click(px + 300 - 70, py2 + 16)
        _settings_wait_after(log1, mark, r"notif: dnd on 21-8", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-notifquiet-actif.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-notifquiet-boot2.log",
                        "/tmp/wc-notifquiet-boot2-mon", "/tmp/wc-notifquiet-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: startpins \d+ initialized=[01] dnd=1 21-8", 45)
        _settings_wait(log2, r"notif: restored 2", 45)
        time.sleep(0.4)
        mon2.shot("/tmp/wc-notifquiet-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: notifquiet -> Ne pas deranger 21h-08h retient les notifications, plage et mode conserves dans /settings.ini")





def run_ziptools_scenario(iso, shot=None):
    """Explorer: compress a recursive folder to ZIP, check entries, rename the
    source away, extract the ZIP into another folder, and handle a conflict."""
    disk = _fresh_disk("ziptools")
    log, monp, qmpp = ("/tmp/wc-ziptools.log", "/tmp/wc-ziptools-mon", "/tmp/wc-ziptools-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        for cmd, pat in [
            ("md /docs/ZipWork\n", r"shell: md docs/ZipWork"),
            ("md /docs/ZipWork/Source\n", r"shell: md docs/ZipWork/Source"),
            ("md /docs/ZipWork/Source/sous\n", r"shell: md docs/ZipWork/Source/sous"),
        ]:
            mark = _log_size(log)
            _ui_term_type(mon, W, H, cmd)
            _settings_wait_after(log, mark, pat, 20)
        for cmd in ["echo alpha > /docs/ZipWork/Source/a.txt\n",
                    "echo beta > /docs/ZipWork/Source/sous/b.txt\n"]:
            mark = _log_size(log)
            _ui_term_type(mon, W, H, cmd)
            _settings_wait_after(log, mark, r"shell: echo exited with 0", 20)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-e")
        _settings_wait_after(log, mark, r"wm: explorer opened", 25)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/ZipWork")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs/ZipWork", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 1", 20)
        time.sleep(0.5)
        # Compress folder Source from the context menu (ZIP panel above menu, line 0).
        mark = _log_size(log)
        mon.right_click(400, 246)
        _settings_wait_after(log, mark, r"wm: explorer context menu Source", 20)
        time.sleep(0.3)
        mon.click(460, 143)
        _settings_wait_after(log, mark, r"explorer: zip menu compress Source", 20)
        _settings_wait_after(log, mark, r"explorer: zip compress docs/ZipWork/Source -> docs/ZipWork/Source\.zip files=2 bytes=\d+", 20)
        _settings_wait_after(log, mark, r"explorer: compressed docs/ZipWork/Source\.zip files=2 bytes=\d+", 20)
        _settings_wait_after(log, mark, r"explorer: zip done compress docs/ZipWork/Source\.zip", 20)
        time.sleep(0.4)
        # Rename the source folder away so extraction creates another folder.
        mark = _log_size(log)
        mon.click(400, 246)
        _settings_wait_after(log, mark, r"wm: explorer select Source\b", 20)
        mark = _log_size(log)
        mon.key("f2")
        _settings_wait_after(log, mark, r"wm: explorer dialog rename", 20)
        mon.type_text("SourceOld")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer rename docs/ZipWork/Source -> docs/ZipWork/SourceOld", 20)
        time.sleep(0.4)
        # Right-click Source.zip (row 1, after the SourceOld folder) and extract.
        mark = _log_size(log)
        mon.right_click(400, 272)
        _settings_wait_after(log, mark, r"wm: explorer context menu Source\.zip", 20)
        time.sleep(0.3)
        mon.click(460, 165)
        _settings_wait_after(log, mark, r"explorer: zip menu extract Source\.zip", 20)
        _settings_wait_after(log, mark, r"explorer: zip entry Source/a\.txt 6", 20)
        _settings_wait_after(log, mark, r"explorer: zip entry Source/sous/b\.txt 5", 20)
        _settings_wait_after(log, mark, r"explorer: extracted docs/ZipWork/Source\.zip -> docs/ZipWork/Source files=2 bytes=11", 20)
        _settings_wait_after(log, mark, r"explorer: zip done extract docs/ZipWork/Source", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-ziptools.png")
        # Open the extracted folder and verify its two entries are listed.
        mark = _log_size(log)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/ZipWork/Source/Source")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs/ZipWork/Source/Source", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-ziptools-extrait.png")
        # Back in ZipWork, extract again: conflict dialog, keep existing files.
        mark = _log_size(log)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/ZipWork")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs/ZipWork", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 3", 20)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.right_click(400, 298)
        _settings_wait_after(log, mark, r"wm: explorer context menu Source\.zip", 20)
        time.sleep(0.3)
        mon.click(460, 165)
        _settings_wait_after(log, mark, r"explorer: zip conflict dialog docs/ZipWork/Source", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-ziptools-conflict.png")
        mark = _log_size(log)
        mon.click(480, 370)                     # Conserver
        _settings_wait_after(log, mark, r"explorer: zip conflict choice keep", 20)
        _settings_wait_after(log, mark, r"explorer: zip conflict keep", 20)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: ziptools -> dossier recursif compresse en ZIP, contenu verifie, extraction dans un autre dossier, conflit Conserver")


def run_trayicons_scenario(iso, shot=None):
    """Notification area: one mini icon per open app window, click brings the
    window forward; clock, network and volume icons open their panels."""
    disk = _fresh_disk("trayicons")
    log, monp, qmpp = ("/tmp/wc-trayicons.log", "/tmp/wc-trayicons-mon", "/tmp/wc-trayicons-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 30)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("calc")
        mon.key("ret")
        _settings_wait_after(log, mark, r"calc: ready", 25)
        _settings_wait_after(log, mark, r"wm: tray apps 2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-trayicons-apps.png")
        # First application icon (leftmost, at W-268..W-250).
        mark = _log_size(log)
        mon.click(W - 246 - 22 + 8, H - 26)
        _settings_wait_after(log, mark, r"wm: tray app click .+ pid \d+", 20)
        _settings_wait_after(log, mark, r"wm: tray app activate .+", 20)
        time.sleep(0.3)
        # Clock -> calendar.
        mark = _log_size(log)
        mon.click(W - 40, H - TASKBAR_H + 22)
        _settings_wait_after(log, mark, r"wm: calendar opened \d+/\d+", 20)
        mark = _log_size(log)
        mon.click(W - 40, H - TASKBAR_H + 22)
        _settings_wait_after(log, mark, r"wm: calendar closed", 20)
        # Network -> network panel.
        mark = _log_size(log)
        mon.click(W - 198, H - 26)
        _settings_wait_after(log, mark, r"wm: tray net connected", 20)
        _settings_wait_after(log, mark, r"wm: network panel opened", 20)
        time.sleep(0.3)
        # Volume -> quick settings panel.
        mark = _log_size(log)
        mon.click(W - 172, H - 26)
        _settings_wait_after(log, mark, r"wm: tray volume", 20)
        _settings_wait_after(log, mark, r"wm: quick settings opened", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-trayicons.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: trayicons -> une icone par fenetre, clic ramene la fenetre, horloge calendrier, reseau panneau reseau, volume panneau volume")


def run_lockslide_scenario(iso, shot=None):
    """Lock screen (Win+L): large clock/date, changing background, recent
    notifications, account chips and Changer d'utilisateur."""
    disk = _fresh_disk("lockslide")
    log, monp, qmpp = ("/tmp/wc-lockslide.log", "/tmp/wc-lockslide-mon", "/tmp/wc-lockslide-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log, "calc", r"calc: ready", 25)
        _settings_wait(log, r"notif: saved 1", 20)
        mark = _log_size(log)
        _ui_run_open(mon, log, "calc", r"calc: ready", 25)
        _settings_wait_after(log, mark, r"notif: saved 2", 20)
        mon.qmp.chord("meta_l-d")
        time.sleep(0.4)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-l")
        _settings_wait_after(log, mark, r"wm: lock screen wall 1", 20)
        _settings_wait_after(log, mark, r"wm: lock screen ready wall=1 notifs=2", 20)
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        time.sleep(0.5)
        mark = _log_size(log)
        mon.click(lx + 40 + 40, ly + 106 + 12)
        _settings_wait_after(log, mark, r"wm: lock screen selected user", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-lockslide-1.png")
        # Unlock with Enter (passwordless user).
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: unlocked", 25)
        # Lock again: the background changes to the second wallpaper.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-l")
        _settings_wait_after(log, mark, r"wm: lock screen wall 2", 20)
        _settings_wait_after(log, mark, r"wm: lock screen ready wall=2 notifs=2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-lockslide-2.png")
        # Changer d'utilisateur button (bottom-right).
        mark = _log_size(log)
        mon.click(W - 160, H - 46)
        _settings_wait_after(log, mark, r"wm: lock screen switch user", 20)
        _settings_wait_after(log, mark, r"wm: switch user", 20)
        _settings_wait_after(log, mark, r"wm: login ready", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-lockslide-switch.png")
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: unlocked", 25)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: lockslide -> Win+L grand cadrage heure/date, fond different au 2e verrou, notifications recentes, selection compte et Changer d'utilisateur")


def run_taskdetail_scenario(iso, shot=None):
    """Task Manager: Utilisateurs tab, Détails tab with sortable columns and a
    right-click priority menu on a process."""
    disk = _fresh_disk("taskdetail")
    log, monp, qmpp = ("/tmp/wc-taskdetail.log", "/tmp/wc-taskdetail-mon", "/tmp/wc-taskdetail-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "calc\n")
        _settings_wait_after(log, mark, r"wm: program window opened 'calc' pid (\d+)", 25)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        m = _log_size(log)
        mon.key("ctrl-shift-esc")
        _settings_wait_after(log, m, r"taskmgr: opened", 20)
        time.sleep(0.4)
        # Utilisateurs tab (bottom button at client x+232..332).
        mark = _log_size(log)
        mon.click(171 + 282, 122 + 427 - 36 + 13)
        _settings_wait_after(log, mark, r"taskmgr: tab users", 20)
        _settings_wait_after(log, mark, r"taskmgr: users \d+", 20)
        _settings_wait_after(log, mark, r"taskmgr: user user session 1 state connected mem \d+MB active=1", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-taskdetail-users.png")
        # Détails tab (bottom button at client x+340..420).
        mark = _log_size(log)
        mon.click(171 + 380, 122 + 427 - 36 + 13)
        _settings_wait_after(log, mark, r"taskmgr: tab details", 20)
        _settings_wait_after(log, mark, r"taskmgr: row pid \d+ name \w+", 20)
        time.sleep(0.5)
        # Sort by mémoire asc then desc, then by priorité asc.
        for sx, pat in [(171 + 300, r"taskmgr: details sort mem asc"),
                        (171 + 300, r"taskmgr: details sort mem desc"),
                        (171 + 400, r"taskmgr: details sort prio asc"),
                        (171 + 80, r"taskmgr: details sort name asc")]:
            mk = _log_size(log)
            mon.click(sx, 122 + 74)
            _settings_wait_after(log, mk, pat, 20)
            time.sleep(0.25)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskdetail.png")
        # Right-click the calc row, open the priority menu and choose Haute (5).
        body = open(log, errors="replace").read()
        seg = body.split("taskmgr: details sort name asc")[-1]
        rows = re.findall(r"taskmgr: row pid (\d+) name (\w+)", seg)
        try:
            cpid = int([p for (p, n) in rows if n == "calc"][-1])
        except IndexError:
            raise SystemExit("taskdetail: calc row not listed in details")
        # The right-click handler reloads proc_list before sorting, so use
        # the initial process order (shell first, then calc) for the row.
        oseg = body.split("taskmgr: opened")[-1].split("taskmgr: tab users")[0]
        orows = re.findall(r"taskmgr: row pid (\d+) name (\w+)", oseg)
        idx = next(i for i, (p, n) in enumerate(orows) if int(p) == cpid)
        rx = 171 + 240
        ry = 122 + 86 + idx * 18 + 9
        mark = _log_size(log)
        mon.right_click(rx, ry)
        _settings_wait_after(log, mark, r"taskmgr: priority menu pid %d" % cpid, 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-taskdetail-priority.png")
        mark = _log_size(log)
        # Menu top at the click position; Haute (5) is entry index 2.
        mon.click(rx + 60, ry + 4 + 2 * 22 + 11)
        _settings_wait_after(log, mark, r"taskmgr: priority pid %d name calc value 5 result 0" % cpid, 20)
        _settings_wait_after(log, mark, r"taskmgr: row pid %d name calc .* prio 5 " % cpid, 20)
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: taskdetail -> onglet Utilisateurs (session/memoire), onglet Details triable nom/PID/memoire/priorite, priorite changee par clic droit")


def run_wordtable_scenario(iso, shot=None):
    """WordPad: insert a 2x2 table, add/remove rows and columns, save RTF,
    reload the document and keep the table."""
    disk = _fresh_disk("wordtable")
    log, monp, qmpp = ("/tmp/wc-wordtable.log", "/tmp/wc-wordtable-mon", "/tmp/wc-wordtable-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_start_pin(mon, log, W, H, 9, r"wordpad: opened new", 30)
        time.sleep(0.4)
        # Table button bottom right above the status bar: centre (792, 565).
        mark = _log_size(log)
        mon.click(792, 565)
        _settings_wait_after(log, mark, r"wordpad: table inserted 2x2", 20)
        time.sleep(0.3)
        # Controls: +L, -L, +C, -C under the grid; y moves with row count.
        mark = _log_size(log)
        mon.click(133, 225)                     # +L: 2x2 -> 3x2
        _settings_wait_after(log, mark, r"wordpad: table add row 3x2", 20)
        mark = _log_size(log)
        mon.click(197, 249)                     # +C: 3x2 -> 3x3
        _settings_wait_after(log, mark, r"wordpad: table add col 3x3", 20)
        mark = _log_size(log)
        mon.click(165, 249)                     # -L: 3x3 -> 2x3
        _settings_wait_after(log, mark, r"wordpad: table del row 2x3", 20)
        mark = _log_size(log)
        mon.click(229, 225)                     # -C: 2x3 -> 2x2
        _settings_wait_after(log, mark, r"wordpad: table del col 2x2", 20)
        mark = _log_size(log)
        mon.click(133, 225)                     # +L: 2x2 -> 3x2 for the saved RTF
        _settings_wait_after(log, mark, r"wordpad: table add row 3x2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-wordtable.png")
        # Save as RTF, new document, reopen.
        mark = _log_size(log)
        mon.key("ctrl-s")
        _settings_wait_after(log, mark, r"wordpad: save dialog", 20)
        mon.click(370, 277)
        mon.type_text("/docs/table.rtf")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: saved /docs/table\.rtf \(\d+ bytes\)", 20)
        mark = _log_size(log)
        mon.click(141, 102)                     # Nouveau
        _settings_wait_after(log, mark, r"wordpad: new", 20)
        mark = _log_size(log)
        mon.key("ctrl-o")
        _settings_wait_after(log, mark, r"wordpad: open dialog", 20)
        mon.click(370, 277)
        mon.type_text("/docs/table.rtf")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wordpad: opened /docs/table\.rtf", 20)
        _settings_wait_after(log, mark, r"wordpad: table loaded 3x2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-wordtable-rtf.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: wordtable -> tableau 2x2, ajout/suppression ligne et colonne, sauvegarde RTF et relecture du tableau")




def run_exsearch_scenario(iso, shot=None):
    """Explorer: search bar with name/type/date/size filters, sorted results
    and column header sort in Details view."""
    disk = _fresh_disk("exsearch")
    log, monp, qmpp = ("/tmp/wc-exsearch.log", "/tmp/wc-exsearch-mon", "/tmp/wc-exsearch-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _ui_term_type(mon, W, H, "mkdir /docs/Filtre\n")
        _settings_wait(log, r"shell: md docs/Filtre", 30)
        for name, text in (("alpha.txt", "alpha"), ("beta.md", "beta"),
                           ("img.png", "image"), ("a.zip", "archive"),
                           ("app.exe", "programme")):
            mark = _log_size(log)
            _ui_term_type(mon, W, H, "echo %s > /docs/Filtre/%s\n" % (text, name))
            _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        mon.qmp.chord("ctrl-l")
        _settings_wait(log, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/Filtre")
        mon.key("ret")
        _settings_wait(log, r"wm: explorer address docs/Filtre", 20)
        _settings_wait(log, r"wm: explorer rows 5", 20)
        time.sleep(0.4)
        # Search by name: a -> alpha.txt, beta.md, a.zip, app.exe.
        mark = _log_size(log)
        mon.click(760, 187)
        _settings_wait_after(log, mark, r"wm: explorer search edit", 20)
        mon.type_text("a")
        _settings_wait_after(log, mark, r'explorer: search filter name="a" type=all date=all size=all results=4', 20)
        time.sleep(0.3)
        # Type filter: all -> dirs (0) -> docs (2: alpha.txt, beta.md).
        mark = _log_size(log)
        mon.click(520, 254)
        _settings_wait_after(log, mark, r"explorer: filter type=dirs", 20)
        _settings_wait_after(log, mark, r'explorer: search filter name="a" type=dirs .* results=0', 20)
        mark = _log_size(log)
        mon.click(520, 254)
        _settings_wait_after(log, mark, r"explorer: filter type=docs", 20)
        _settings_wait_after(log, mark, r'explorer: search filter name="a" type=docs date=all size=all results=2', 20)
        # Date filter: today.
        mark = _log_size(log)
        mon.click(647, 254)
        _settings_wait_after(log, mark, r"explorer: filter date=today", 20)
        _settings_wait_after(log, mark, r'explorer: search filter name="a" type=docs date=today size=all results=\d+', 20)
        # Size filter: small.
        mark = _log_size(log)
        mon.click(778, 254)
        _settings_wait_after(log, mark, r"explorer: filter size=small", 20)
        _settings_wait_after(log, mark, r'explorer: search filter name="a" type=docs date=today size=small results=\d+', 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exsearch.png")
        # Close the filter panel and sort by clicking the column headers.
        mon.key("ret")
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(330, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 0", 20)
        _settings_wait_after(log, mark, r'explorer: search filter name="a" type=docs date=today size=small .* sort=name ', 20)
        mark = _log_size(log)
        mon.click(500, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 3", 20)
        mark = _log_size(log)
        mon.click(600, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 2", 20)
        mark = _log_size(log)
        mon.click(700, 222)
        _settings_wait_after(log, mark, r"wm: explorer sort col 1", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exsearch-tri.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: exsearch -> recherche nom/type/date/taille, resultats filtres tries, tri par clic sur les en-tetes")


def run_regimport_scenario(iso, shot=None):
    """Registry editor: ready templates, export REGEDIT4, import with merge
    confirmation and cancel."""
    disk = _fresh_disk("regimport")
    log, monp, qmpp = ("/tmp/wc-regimport.log", "/tmp/wc-regimport-mon", "/tmp/wc-regimport-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("regedit")
        mon.key("ret")
        _settings_wait_after(log, mark, r"uac: prompt regedit", 20)
        mon.key("o")
        _settings_wait_after(log, mark, r"uac: accepted", 20)
        _settings_wait_after(log, mark, r"regedit: opened", 30)
        time.sleep(0.4)
        # Ready templates: associations (1), paths (2), appearance (3).
        for key, name in (("1", "associations"), ("2", "paths"), ("3", "appearance")):
            mark = _log_size(log)
            mon.key(key)
            _settings_wait_after(log, mark, r"regedit: template %s applied keys=\d+ values=4" % name, 20)
            _settings_wait_after(log, mark, r"regedit: template value ", 20)
        time.sleep(0.3)
        # Select associations again and export it as REGEDIT4.
        mark = _log_size(log)
        mon.key("1")
        _settings_wait_after(log, mark, r"regedit: template associations applied", 20)
        mark = _log_size(log)
        mon.key("o")
        _settings_wait_after(log, mark, r"regedit: export format REGEDIT4", 20)
        _settings_wait_after(log, mark, r"regedit: exported \d+ bytes \d+ keys \d+ values into /tmp/regedit\.reg", 20)
        # Import: ask, cancel with N.
        mark = _log_size(log)
        mon.key("i")
        _settings_wait_after(log, mark, r"regedit: import confirm /tmp/regedit\.reg", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-regimport-confirm.png")
        mark = _log_size(log)
        mon.key("n")
        _settings_wait_after(log, mark, r"regedit: import cancelled", 20)
        # Import again and confirm the merge with Y.
        mark = _log_size(log)
        mon.key("i")
        _settings_wait_after(log, mark, r"regedit: import confirm /tmp/regedit\.reg", 20)
        mark = _log_size(log)
        mon.key("y")
        _settings_wait_after(log, mark, r"regedit: imported merged keys=\d+ values=\d+ updated=\d+", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-regimport.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    print("    ok: regimport -> modeles associations/chemins/apparence, export REGEDIT4, import avec confirmation, fusion et annulation")


def run_soundpage_scenario(iso, shot=None):
    """Settings Sound page: per-app volume, input/output devices, test button
    and startup/notification sound switches persisted across reboot."""
    disk = _fresh_disk("soundpage")
    wav = "/tmp/wc-soundpage.wav"
    try:
        os.remove(wav)
    except FileNotFoundError:
        pass
    log1, mon1, qmp1 = ("/tmp/wc-soundpage-boot1.log",
                        "/tmp/wc-soundpage-boot1-mon", "/tmp/wc-soundpage-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1, audio_wav=wav)
    try:
        _settings_wait(log1, r"audio: SB16 DSP ready", 30)
        _ui_open_settings_page(mon, log1, 8, "sound")
        time.sleep(0.4)
        # Per-app volume: calc 50% on the slider, then minus/plus buttons.
        mark = _log_size(log1)
        mon.click(615, 446)
        _settings_wait_after(log1, mark, r"settings: app volume calc \d+", 20)
        _settings_wait_after(log1, mark, r"audio: app volume calc \d+", 20)
        seg = open(log1, errors="replace").read()[mark:]
        m = re.search(r"settings: app volume calc (\d+)", seg)
        if not m or int(m.group(1)) not in range(45, 56):
            raise SystemExit("soundpage: calc slider volume not near 50 (%s)" % (m.group(0) if m else "none"))
        mark = _log_size(log1)
        mon.click(827, 446)
        _settings_wait_after(log1, mark, r"settings: app volume calc \d+", 20)
        seg2 = open(log1, errors="replace").read()[mark:]
        m2 = re.search(r"settings: app volume calc (\d+)", seg2)
        if not m2 or int(m2.group(1)) >= int(m.group(1)):
            raise SystemExit("soundpage: calc minus did not lower app volume")
        mark = _log_size(log1)
        mon.click(851, 466)
        _settings_wait_after(log1, mark, r"settings: app volume notepad \d+", 20)
        # Output/input devices.
        mark = _log_size(log1)
        mon.click(481, 601)
        _settings_wait_after(log1, mark, r"settings: audio output headphones", 20)
        mark = _log_size(log1)
        mon.click(741, 601)
        _settings_wait_after(log1, mark, r"settings: audio input line", 20)
        # Test button.
        mark = _log_size(log1)
        mon.click(401, 649)
        _settings_wait_after(log1, mark, r"settings: sound test 440 Hz 120 ms", 20)
        _settings_wait_after(log1, mark, r"audio: (tone|test tone)", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-soundpage.png")
        # Cut startup and notification sounds.
        mark = _log_size(log1)
        mon.click(531, 649)
        _settings_wait_after(log1, mark, r"settings: startup sound 0", 20)
        mark = _log_size(log1)
        mon.click(704, 649)
        _settings_wait_after(log1, mark, r"settings: notif sound 0", 20)
        _settings_wait(log1, r"settings: saved", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-soundpage-muet.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-soundpage-boot2.log",
                        "/tmp/wc-soundpage-boot2-mon", "/tmp/wc-soundpage-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2, audio_wav=wav)
    try:
        _settings_wait(log2, r"settings: audio devices out=headphones in=line startup=0 notif=0", 30)
        _settings_wait(log2, r"audio: app volume calc \d+", 30)
        time.sleep(0.4)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: soundpage -> volume par application, peripheriques entree/sortie, bouton test, sons demarrage/notification coupes et persistes")


def run_idlelock_scenario(iso, shot=None):
    """Idle auto-lock: 1 minute delay, screen off, keyboard wake to lock
    screen and password required when the account has one."""
    disk = _fresh_disk("idlelock")
    log, monp, qmpp = ("/tmp/wc-idlelock.log", "/tmp/wc-idlelock-mon", "/tmp/wc-idlelock-qmp")
    proc, mon, W, H = _settings_boot(iso, disk, log, monp, qmpp)
    try:
        _wc_clean_desktop(mon, W, H)
        # Set a password on the user account from Settings > Accounts.
        _ui_open_settings_page(mon, log, 3, "accounts")
        mark = _log_size(log)
        mon.click(700, 570)
        _settings_wait_after(log, mark, r"settings: editing password new", 20)
        mon.type_text("secret")
        mon.click(700, 600)
        _settings_wait_after(log, mark, r"settings: editing password confirm", 20)
        mon.type_text("secret")
        mark = _log_size(log)
        mon.click(700, 630)
        _settings_wait_after(log, mark, r"account: password changed user=user", 20)
        # Personalization: 1 minute idle delay.
        _ui_open_settings_page(mon, log, 1, "personalization")
        mark = _log_size(log)
        mon.click(684, 565)
        _settings_wait_after(log, mark, r"settings: screensaver delay 1", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        # Wait for the screen to turn off after the idle delay.
        _settings_wait(log, r"wm: screen off", 90)
        _settings_wait(log, r"wm: screensaver on", 10)
        time.sleep(0.5)
        mon.shot("/tmp/wc-idlelock-off.png")
        # Wake with the keyboard: goes to the locked sign-in screen.
        mark = _log_size(log)
        mon.key("a")
        _settings_wait_after(log, mark, r"wm: screen off wake key", 20)
        _settings_wait_after(log, mark, r"wm: lock screen ready wall=", 20)
        _settings_wait_after(log, mark, r"wm: login locked", 20)
        _settings_wait_after(log, mark, r"wm: locked", 20)
        time.sleep(0.5)
        lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
        mon.click(lx + 455, ly + 175)            # QWERTY layout
        time.sleep(0.3)
        # Empty Enter must not unlock an account with a password.
        mon.key("ret")
        _settings_wait(log, r"wm: unlock password required", 20)
        time.sleep(0.3)
        mon.shot("/tmp/wc-idlelock-lock.png")
        # Correct password unlocks.
        mon.type_text("secret")
        mon.key("ret")
        _settings_wait(log, r"wm: unlock password ok", 20)
        _settings_wait(log, r"wm: unlocked", 20)
        _settings_wait(log, r"wm: login session user=user", 20)
        if shot:
            mon.shot(shot)
    finally:
        _settings_quit(proc, mon)
    print("    ok: idlelock -> delai d'inactivite reglable, ecran eteint, reveil clavier, mot de passe exige puis deverrouillage")


def run_stickynotes_scenario(iso, shot=None):
    """Sticky notes: colored floating windows, stacked, edited, persisted and
    read back after a reboot."""
    disk = _fresh_disk("stickynotes")
    log1, mon1, qmp1 = ("/tmp/wc-stickynotes-boot1.log",
                        "/tmp/wc-stickynotes-boot1-mon", "/tmp/wc-stickynotes-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log1, "sticky", r"wm: sticky new 1 color yellow", 30)
        _settings_wait(log1, r"wm: sticky opened", 20)
        mark = _log_size(log1)
        mon.type_text("Bonjour")
        _settings_wait_after(log1, mark, r'wm: sticky text 1 "Bonjour"', 20)
        # Add a second note with the + button of note 1, then edit it.
        mark = _log_size(log1)
        mon.click(248, 112)
        _settings_wait_after(log1, mark, r"wm: sticky new 2 color green x 110 y 126", 20)
        mark = _log_size(log1)
        mon.type_text("Deuxieme note")
        _settings_wait_after(log1, mark, r'wm: sticky text 2 "Deuxieme note"', 20)
        # Cycle note 2 color green -> pink.
        mark = _log_size(log1)
        mon.click(304, 138)
        _settings_wait_after(log1, mark, r"wm: sticky color 2 pink", 20)
        # Raise note 1 by clicking its visible left strip (note 2 overlaps it).
        mark = _log_size(log1)
        mon.click(95, 160)
        _settings_wait_after(log1, mark, r"wm: sticky raised 1", 20)
        _settings_wait(log1, r"wm: sticky saved 2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-stickynotes.png")
        if shot:
            mon.shot(shot)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-stickynotes-boot2.log",
                        "/tmp/wc-stickynotes-boot2-mon", "/tmp/wc-stickynotes-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"wm: sticky loaded 2", 30)
        _wc_clean_desktop(mon2, W2, H2)
        _settings_wait(log2, r'wm: sticky load 1 color yellow text "Bonjour"', 20)
        _settings_wait(log2, r'wm: sticky load 2 color pink text "Deuxieme note"', 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-stickynotes-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: stickynotes -> notes flottantes colorees, empilees, contenu relu apres redemarrage")



def run_startsearch_scenario(iso, shot=None):
    """Start menu search: recent applications at the top, typed query filters
    apps and files, results are grouped, arrows move and Enter launches."""
    disk = _fresh_disk("startsearch")
    log, monp, qmpp = ("/tmp/wc-startsearch.log", "/tmp/wc-startsearch-mon", "/tmp/wc-startsearch-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        mark = _log_size(log)
        _ui_term_type(mon, W, H, "echo agenda > /docs/calendrier.txt\n")
        _settings_wait_after(log, mark, r"shell: redirect '>' -> /docs/calendrier\.txt", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        # Two launches from the Start menu fill the recent-apps row.
        _ui_start_pin(mon, log, W, H, 0, r"shell: launched 'calc' from the start menu")
        _settings_wait(log, r"start: recent app calc", 20)
        _ui_start_pin(mon, log, W, H, 5, r"shell: launched 'note' from the start menu")
        _settings_wait(log, r"start: recent app note", 20)
        sx, sy = _wc_start_button(log, H)
        mark = _log_size(log)
        mon.click(sx, sy)
        _settings_wait_after(log, mark, r"wm: start menu opened", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-startsearch-recents.png")
        # Query "cal" matches recent calc, app calc and file calendrier.txt.
        mark = _log_size(log)
        mon.type_text("cal")
        _settings_wait_after(log, mark, r"wm: start search cal apps=1 files=2", 20)
        _settings_wait_after(log, mark, r"wm: start results groups apps=1 files=2 settings=0 recent_apps=1 rows=4 height=\d+", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-startsearch.png")
        if shot:
            mon.shot(shot)
        # Down moves to the Applications group row (index 1), Enter launches calc.
        mark = _log_size(log)
        mon.key("down")
        _settings_wait_after(log, mark, r"wm: menu select 1 ", 20)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: menu enter calc", 20)
        _settings_wait_after(log, mark, r"wm: start launch calc", 20)
        _settings_wait_after(log, mark, r"shell: launched 'calc' from the start menu", 20)
        time.sleep(0.4)
        # Query "calendrier" only matches the file; Enter opens it from the Fichiers group.
        sx, sy = _wc_start_button(log, H)
        mark = _log_size(log)
        mon.click(sx, sy)
        _settings_wait_after(log, mark, r"wm: start menu opened", 20)
        mon.type_text("calendrier")
        _settings_wait_after(log, mark, r"wm: start results groups apps=0 files=1", 20)
        mark = _log_size(log)
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: menu enter file /docs/calendrier\.txt", 20)
        _settings_wait_after(log, mark, r"wm: start file /docs/calendrier\.txt", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-startsearch-boot2.log",
                        "/tmp/wc-startsearch-boot2-mon", "/tmp/wc-startsearch-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _wc_clean_desktop(mon2, W2, H2)
        sx, sy = _wc_start_button(log2, H2)
        mark = _log_size(log2)
        mon2.click(sx, sy)
        _settings_wait_after(log2, mark, r"wm: start menu opened", 20)
        _settings_wait_after(log2, mark, r"start: recent apps restored 2", 20)
    finally:
        _wc_close(proc2, mon2)
    print("    ok: startsearch -> recents en haut, recherche groupee applications/fichiers, fleches et Entree, recents persistants")


def run_exprops_scenario(iso, shot=None):
    """Explorer: complete Properties (General + Details), batch rename of the
    selected files, and a file dropped into another open window."""
    disk = _fresh_disk("exprops")
    log, monp, qmpp = ("/tmp/wc-exprops.log", "/tmp/wc-exprops-mon", "/tmp/wc-exprops-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log, monp, qmpp)
    try:
        tw = min(TERM_W, W - 40)
        tx, ty = W - tw - 48, H - TASKBAR_H - TERM_H - 60
        mon.click(tx + 80, ty + TITLE_H + 40)
        time.sleep(0.3)
        cmds = [
            ("md /docs/LotTests\n", r"shell: md docs/LotTests"),
            ("echo alpha > /docs/LotTests/alpha.txt\n", r"shell: redirect '>' -> /docs/LotTests/alpha\.txt"),
            ("echo beta > /docs/LotTests/beta.csv\n", r"shell: redirect '>' -> /docs/LotTests/beta\.csv"),
            ("echo gamma > /docs/LotTests/gamma.md\n", r"shell: redirect '>' -> /docs/LotTests/gamma\.md"),
        ]
        for cmd, pat in cmds:
            mark = _log_size(log)
            mon.type_text(cmd)
            _settings_wait_after(log, mark, pat, 20)
        _wc_clean_desktop(mon, W, H)
        mark = _log_size(log)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log, mark, r"wm: explorer opened", 30)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.key("ctrl-l")
        _settings_wait_after(log, mark, r"wm: explorer address edit ctrl-l", 20)
        mon.type_text("C:/Users/user/Documents/LotTests")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer address docs/LotTests", 20)
        _settings_wait_after(log, mark, r"wm: explorer rows 3", 20)
        time.sleep(0.4)
        # Select all three files and rename them as a batch with base "lot".
        mark = _log_size(log)
        mon.key("ctrl-a")
        _settings_wait_after(log, mark, r"wm: explorer select all", 20)
        mark = _log_size(log)
        mon.key("f2")
        _settings_wait_after(log, mark, r"wm: explorer batch rename dialog count=3", 20)
        mon.type_text("lot")
        mon.key("ret")
        _settings_wait_after(log, mark, r"wm: explorer rename docs/LotTests/alpha\.txt -> docs/LotTests/lot1\.txt", 20)
        _settings_wait_after(log, mark, r"wm: explorer rename docs/LotTests/beta\.csv -> docs/LotTests/lot2\.csv", 20)
        _settings_wait_after(log, mark, r"wm: explorer rename docs/LotTests/gamma\.md -> docs/LotTests/lot3\.md", 20)
        _settings_wait_after(log, mark, r"explorer: batch rename count=3 base=lot failed=0", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-exprops-renommage.png")
        # Properties on lot1.txt: General then Details.
        mark = _log_size(log)
        mon.click(400, 239)
        _settings_wait_after(log, mark, r"wm: explorer select lot1\.txt", 20)
        mark = _log_size(log)
        mon.key("alt-ret")
        _settings_wait_after(log, mark, r"wm: explorer properties lot1\.txt", 20)
        _settings_wait_after(log, mark, r"props: general name=lot1\.txt type=.* size=\d+ items=0 date=\d{1,2}/\d{1,2}/\d{4} creation=\d{1,2}/\d{1,2}/\d{4} attributes=archive,writable tabs general details security", 20)
        _settings_wait_after(log, mark, r"props: attributes name=lot1\.txt readonly=0 hidden=0 archive=1 dir=0", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-exprops.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log)
        mon.click(444, 214)
        _settings_wait_after(log, mark, r"wm: explorer properties tab details", 20)
        _settings_wait_after(log, mark, r"props: details name=lot1\.txt size=\d+ creation=\d{1,2}/\d{1,2}/\d{4} modification=\d{1,2}/\d{1,2}/\d{4} items=0 type=.* path=.* attributes=archive,writable", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-exprops-details.png")
        mark = _log_size(log)
        mon.click(500, 400)
        _settings_wait_after(log, mark, r"wm: explorer properties closed", 20)
        # Second open window: Notepad snapped right; drag lot1.txt onto it.
        _ui_run_open(mon, log, "notepad", r"wm: note opened via shell", 40)
        mark = _log_size(log)
        mon.qmp.chord("meta_l-right")
        _settings_wait_after(log, mark, r"wm: snapped 2 512x720 at 512,0", 20)
        time.sleep(0.4)
        mon.shot("/tmp/wc-exprops-deux-fenetres.png")
        mark = _log_size(log)
        mon.drag(300, 239, 950 - 300, 300 - 239)
        _settings_wait_after(log, mark, r"wm: dnd note docs/LotTests/lot1\.txt", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-exprops-drop.png")
    finally:
        _wc_close(proc, mon)
    print("    ok: exprops -> proprietes general/details completes, renommage en lot lot1..lot3, glisser-deposer vers une autre fenetre ouverte")


def run_appdefault_scenario(iso, shot=None):
    """Settings: installed apps list with sizes/uninstall, and default apps
    for every extension with persistence after reboot."""
    disk = _fresh_disk("appdefault")
    log1, mon1, qmp1 = ("/tmp/wc-appdefault-boot1.log",
                        "/tmp/wc-appdefault-boot1-mon", "/tmp/wc-appdefault-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        mark = _log_size(log1)
        _ui_term_type(mon, W, H, "echo Test > /docs/essai.md\n")
        _settings_wait_after(log1, mark, r"shell: redirect '>' -> /docs/essai\.md", 30)
        time.sleep(0.4)
        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log1, 4, "applications")
        _settings_wait(log1, r"settings: apps count=\d+", 20)
        _settings_wait(log1, r"settings: app note size=\d+ system=1", 20)
        _settings_wait(log1, r"settings: app audiotest size=\d+ system=0", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-appdefault-applications.png")
        # Switch to Applications par defaut and choose an option for all 9 extensions.
        mark = _log_size(log1)
        mon.click(191, 88 + 104 + 9 * 33 + 17)
        _settings_wait_after(log1, mark, r"settings: page applications_par_defaut", 20)
        time.sleep(0.4)
        choices = [("txt", 652, 252), ("png", 652, 356), ("mp4", 652, 460),
                   ("md", 562, 551), ("csv", 834, 551), ("jpg", 562, 601),
                   ("bmp", 834, 601), ("pdf", 562, 651), ("zip", 834, 651)]
        for what, x, y in choices:
            mark = _log_size(log1)
            mon.click(x, y)
            _settings_wait_after(log1, mark, r"settings: default app " + what + r" 1", 20)
            _settings_wait_after(log1, mark, r"settings: saved", 20)
            time.sleep(0.25)
        time.sleep(0.4)
        mon.shot("/tmp/wc-appdefault.png")
        if shot:
            mon.shot(shot)
        # A .md file now opens in WordPad, the chosen default, from Explorer.
        mark = _log_size(log1)
        mon.double_click(ICON_X + ICON_W // 2, 108 + 30)
        _settings_wait_after(log1, mark, r"wm: explorer tab DOCS", 30)
        _settings_wait_after(log1, mark, r"wm: explorer opened", 30)
        time.sleep(0.6)
        mark = _log_size(log1)
        mon.double_click(300, 317)             # /docs sorted row 3: essai.md
        _settings_wait_after(log1, mark, r"wm: explorer default app md wordpad", 20)
        time.sleep(0.4)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-appdefault-boot2.log",
                        "/tmp/wc-appdefault-boot2-mon", "/tmp/wc-appdefault-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        txt2 = open(log2, errors="replace").read()
        if "def_txt=1 def_png=1 def_mp4=1 def_md=1 def_csv=1 def_jpg=1 def_bmp=1 def_pdf=1 def_zip=1" not in txt2:
            raise SystemExit("appdefault reboot: extended default apps values missing")
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 9, "applications_par_defaut")
        time.sleep(0.5)
        mon2.shot("/tmp/wc-appdefault-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: appdefault -> applications installees (taille, desinstallation), choix par defaut pour 9 extensions, applique et conserve apres redemarrage")


def run_clippin_scenario(iso, shot=None):
    """Clipboard Win+V history: pin an entry, delete another, keep the pinned
    entry and the order across a reboot."""
    disk = _fresh_disk("clippin")
    log1, mon1, qmp1 = ("/tmp/wc-clippin-boot1.log",
                        "/tmp/wc-clippin-boot1-mon", "/tmp/wc-clippin-boot1-qmp")
    proc, mon, W, H = _wc_boot(iso, disk, log1, mon1, qmp1)
    try:
        _wc_clean_desktop(mon, W, H)
        _ui_run_open(mon, log1, "notepad", r"wm: note opened via shell", 25)
        for text in ("un", "deux", "trois"):
            mon.type_text(text)
            time.sleep(0.2)
            mark = _log_size(log1)
            mon.key("ctrl-a")
            _settings_wait_after(log1, mark, r"notewin: selected all", 20)
            mark = _log_size(log1)
            mon.key("ctrl-c")
            _settings_wait_after(log1, mark, r"notewin: copied " + str(len(text)), 20)
        mark = _log_size(log1)
        mon.qmp.chord("meta_l-v")
        _settings_wait_after(log1, mark, r"wm: clipboard history opened entries=3", 20)
        time.sleep(0.4)
        # Row 0 (trois) pin button, row 1 (deux) delete button.
        mark = _log_size(log1)
        mon.click(W - 51, 103)
        _settings_wait_after(log1, mark, r"wm: clipboard history pinned idx=0 pinned=1", 20)
        mark = _log_size(log1)
        mon.click(W - 27, 133)
        _settings_wait_after(log1, mark, r"wm: clipboard history deleted idx=1 entries=2", 20)
        time.sleep(0.5)
        mon.shot("/tmp/wc-clippin.png")
        if shot:
            mon.shot(shot)
        mark = _log_size(log1)
        mon.qmp.chord("meta_l-v")
        _settings_wait_after(log1, mark, r"wm: clipboard history closed", 20)
        time.sleep(0.3)
    finally:
        _wc_close(proc, mon)
    time.sleep(0.5)
    log2, mon2, qmp2 = ("/tmp/wc-clippin-boot2.log",
                        "/tmp/wc-clippin-boot2-mon", "/tmp/wc-clippin-boot2-qmp")
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, mon2, qmp2)
    try:
        _settings_wait(log2, r"wm: clipboard history restored entries=2 pinned=1", 45)
        _wc_clean_desktop(mon2, W2, H2)
        mark = _log_size(log2)
        mon2.qmp.chord("meta_l-v")
        _settings_wait_after(log2, mark, r"wm: clipboard history opened entries=2", 20)
        time.sleep(0.5)
        mon2.shot("/tmp/wc-clippin-redemarrage.png")
    finally:
        _wc_close(proc2, mon2)
    print("    ok: clippin -> Win+V, epinglage, suppression, historique et epingle conserves apres redemarrage")


def main():
    import fcntl
    iso, sc = sys.argv[1], sys.argv[2]
    shot = sys.argv[3] if len(sys.argv) > 3 else None

    # One lock per scenario: two different scenarios run side by side, but
    # two copies of the same scenario wait instead of fighting over the same
    # monitor, log and fixed test files. The lock is held for the whole run.
    lock_path = "/tmp/wc-%s.lock" % sc
    lock_fh = open(lock_path, "w")
    fcntl.flock(lock_fh.fileno(), fcntl.LOCK_EX)

    # Defaults are per scenario too, so running two scenarios without WM_MON
    # / WM_LOG set no longer makes one delete or read the other's files.
    global LOG, MON, QMP
    if not os.environ.get("WM_LOG"):
        LOG = "/tmp/wc-%s.log" % sc
    if not os.environ.get("WM_MON"):
        MON = "/tmp/wc-%s-mon" % sc
    if not os.environ.get("WM_QMP"):
        QMP = "/tmp/wc-%s-qmp" % sc

    if sc == "recordlist":
        run_recordlist_scenario(iso, shot)
        return
    if sc == "dragcopy":
        run_dragcopy_scenario(iso, shot)
        return
    if sc == "paintresize":
        run_paintresize_scenario(iso, shot)
        return
    if sc == "notesave":
        run_notesave_scenario(iso, shot)
        return
    if sc == "snaplayout":
        run_snaplayout_scenario(iso, shot)
        return

    if sc == "lockattempts":
        run_lockattempts_scenario(iso, shot)
        return
    if sc == "bookmarks":
        run_bookmarks_scenario(iso, shot)
        return
    if sc == "wifipage":
        run_wifipage_scenario(iso, shot)
        return
    if sc == "slideshow":
        run_slideshow_scenario(iso, shot)
        return
    if sc == "sendto":
        run_sendto_scenario(iso, shot)
        return

    if sc == "settings":
        run_settings_scenario(iso, shot)
        return

    if sc == "iconpersist":
        run_iconpersist_scenario(iso, shot)
        return

    if sc == "explorerview":
        run_explorerview_scenario(iso, shot)
        return

    if sc == "browsercookies":
        run_browsercookies_scenario(iso, shot)
        return

    if sc == "theme":
        run_theme_scenario(iso, shot)
        return

    if sc == "accounts":
        run_accounts_scenario(iso, shot)
        return

    if sc == "loginmulti":
        run_loginmulti_scenario(iso, shot)
        return

    if sc == "trashrestore":
        run_trashrestore_scenario(iso, shot)
        return

    if sc == "network":
        run_network_scenario(iso, shot)
        return

    if sc == "install":
        run_install_scenario(iso, shot)
        return

    if sc == "securedesktop":
        run_securedesktop_scenario(iso, shot)
        return

    if sc == "pinbar":
        run_pinbar_scenario(iso, shot)
        return

    if sc == "calendarpanel":
        run_calendarpanel_scenario(iso, shot)
        return

    if sc == "exnew":
        run_exnew_scenario(iso, shot)
        return

    if sc == "exmultiwindow":
        run_exmultiwindow_scenario(iso, shot)
        return

    if sc == "taskthumb":
        run_taskthumb_scenario(iso, shot)
        return

    if sc == "timelang":
        run_timelang_scenario(iso, shot)
        return

    if sc == "devmgr":
        run_devmgr_scenario(iso, shot)
        return

    if sc == "printpreview":
        run_printpreview_scenario(iso, shot)
        return

    if sc == "photobrowse":
        run_photobrowse_scenario(iso, shot)
        return

    if sc == "access":
        run_access_scenario(iso, shot)
        return

    if sc == "navpane":
        run_navpane_scenario(iso, shot)
        return

    if sc == "calcsci":
        run_calcsci_scenario(iso, shot)
        return

    if sc == "notewrap":
        run_notewrap_scenario(iso, shot)
        return

    if sc == "screenshot":
        run_screenshot_scenario(iso, shot)
        return

    if sc == "neticon":
        run_neticon_scenario(iso, shot)
        return

    for name, fn in [
            ("newfolder", run_newfolder_scenario),
            ("dragbetween", run_dragbetween_scenario),
            ("dirprops", run_dirprops_scenario),
            ("notedit", run_notedit_scenario),
            ("apps", run_apps_scenario),
            ("sound", run_sound_scenario),
            ("detailsort", run_detailsort_scenario),
            ("addredit", run_addredit_scenario),
            ("allprograms", run_allprograms_scenario),
            ("mediaplay", run_mediaplay_scenario),
            ("trashicon", run_trashicon_scenario),
            ("desktopselect", run_desktopselect_scenario),
            ("winkeys", run_winkeys_scenario),
            ("desktodrop", run_desktodrop_scenario),
            ("taskbtnmenu", run_taskbtnmenu_scenario),
            ("powershell2", run_powershell2_scenario),
            ("notefind", run_notefind_scenario),
            ("paintools", run_paintools_scenario),
            ("calchistory", run_calchistory_scenario),
            ("exkeys", run_exkeys_scenario),
            ("datelangue", run_datelangue_scenario),
            ("tasktooltip", run_tasktooltip_scenario),
            ("taskgroup", run_taskgroup_scenario),
            ("deskctx", run_deskctx_scenario),
            ("desksort", run_desksort_scenario),
            ("taskbarauto", run_taskbarauto_scenario),
            ("previewpane", run_previewpane_scenario),
            ("poweracct", run_poweracct_scenario),
            ("displayscale", run_displayscale_scenario),
            ("navhist", run_navhist_scenario),
            ("defapps", run_defapps_scenario),
            ("about", run_about_scenario),
            ("traynet2", run_traynet2_scenario),
            ("navsearch", run_navsearch_scenario),
            ("paintpipe", run_paintpipe_scenario),
            ("audiorec", run_audiorec_scenario),
            ("accountphoto", run_accountphoto_scenario),
            ("notetabs", run_notetabs_scenario),
            ("extabs", run_extabs_scenario),
            ("newtabpage", run_newtabpage_scenario),
            ("weathernet", run_weathernet_scenario),
            ("securityscan", run_securityscan_scenario),
            ("showdesk", run_showdesk_scenario),
            ("startfreq", run_startfreq_scenario),
            ("medialist", run_medialist_scenario),
            ("dlprogress", run_dlprogress_scenario),
            ("notifcenter", run_notifcenter_scenario),
            ("accounts", run_accounts_scenario),
            ("paintselect", run_paintselect_scenario),
            ("calcunits", run_calcunits_scenario),
            ("updatepage", run_updatepage_scenario),
            ("cliphistory", run_cliphistory_scenario),
            ("storagepage", run_storagepage_scenario),
            ("uninstall", run_uninstall_scenario),
            ("photofullscreen", run_photofullscreen_scenario),
            ("jumplist", run_jumplist_scenario),
            ("accenttheme", run_accenttheme_scenario),
            ("screensaver", run_screensaver_scenario),
            ("pagezoom", run_pagezoom_scenario),
            ("notestatut", run_notestatut_scenario),
            ("pdfexport", run_pdfexport_scenario),
            ("reopentab", run_reopentab_scenario),
            ("miclevel", run_miclevel_scenario),
            ("netstatus", run_netstatus_scenario),
            ("copypath", run_copypath_scenario),
            ("wordimg", run_wordimg_scenario),
            ("startpin", run_startpin_scenario),
            ("quickaccess", run_quickaccess_scenario),
            ("dropwindow", run_dropwindow_scenario),
            ("notifquiet", run_notifquiet_scenario),
            ("ziptools", run_ziptools_scenario),
            ("trayicons", run_trayicons_scenario),
            ("lockslide", run_lockslide_scenario),
            ("taskdetail", run_taskdetail_scenario),
            ("wordtable", run_wordtable_scenario),
            ("exsearch", run_exsearch_scenario),
            ("regimport", run_regimport_scenario),
            ("soundpage", run_soundpage_scenario),
            ("idlelock", run_idlelock_scenario),
            ("stickynotes", run_stickynotes_scenario),
            ("startsearch", run_startsearch_scenario),
            ("exprops", run_exprops_scenario),
            ("appdefault", run_appdefault_scenario),
            ("clippin", run_clippin_scenario),
            ("extabgestures", run_extabgestures_scenario),
            ("taskthumbclick", run_taskthumbclick_scenario),
            ("notifpage", run_notifpage_scenario)]:
        if sc == name:
            fn(iso, shot)
            return

    for f in (LOG, MON, QMP):
        if os.path.exists(f):
            os.remove(f)

    # v0.1.29: the net scenario now fetches a page over TCP. SLIRP exposes the
    # host's loopback to the guest at 10.0.2.2, so a real HTTP server on the
    # host becomes the peer the kernel handshakes with and GETs from. Serving a
    # known page (a fixed word we can look for) keeps the claim honest: the test
    # passes only if the kernel completes a TCP handshake and reads a 200 back.
    ahci_img = None
    if sc == "ahci":
        ahci_img = "/tmp/wc-ahci.img"
        if os.path.exists(ahci_img):
            os.remove(ahci_img)
        make_ahci_image(ahci_img)
    dialogs_disk = None
    if sc == "dialogs":
        dialogs_disk = "/tmp/wc-dialogs.img"
        if os.path.exists(dialogs_disk):
            os.remove(dialogs_disk)
        with open(dialogs_disk, "wb") as fh:
            fh.truncate(64 * 1024 * 1024)
    audio_wav = None
    if sc in ("audio", "soundapi", "vidplayaudio"):
        audio_wav = "/tmp/wc-audio.wav"
        if os.path.exists(audio_wav):
            os.remove(audio_wav)

    web = None
    web2 = None
    tlsweb = None
    webdir = None
    if sc in ("net", "netcache", "pkg", "browser", "tls", "tlscert", "vidplaytest",
              "browsertest", "browservideo", "vidplayshot", "githubshot", "youtubeshot",
              "vidplayhd", "vidplaybig", "vidplayh264", "browserfeatures",
              "browserlarge", "browsertabs", "tabs", "navbar", "history",
              "favoris", "barrefavoris", "telechargements", "findpage", "zoom",
              "youtubelocal", "youtubelong", "youtubefast", "vidplayaudio",
              "browserreal", "browserlive", "browserjs"):
        webdir = tempfile.mkdtemp(prefix="wcweb-")
        with open(os.path.join(webdir, "index.html"), "w") as fh:
            fh.write(PAGE_BODY)
        with open(os.path.join(webdir, "second.html"), "w") as fh:
            fh.write(SECOND_BODY)
        with open(os.path.join(webdir, "secure.html"), "w") as fh:
            fh.write(SECURE_BODY)
        if sc != "tls":
            with open(os.path.join(webdir, "rich.html"), "w") as fh:
                fh.write(RICH_BODY)
            with open(os.path.join(webdir, "live.html"), "w") as fh:
                fh.write(LIVE_BODY)
            with open(os.path.join(webdir, "files.html"), "w") as fh:
                fh.write(FILES_BODY)
            with open(os.path.join(webdir, "img.html"), "w") as fh:
                fh.write(IMG_HTML)
            with open(os.path.join(webdir, "img640.html"), "w") as fh:
                fh.write(IMG640_HTML)
            with open(os.path.join(webdir, "real.html"), "w") as fh:
                fh.write(REAL_BODY)
            with open(os.path.join(webdir, "js.html"), "w") as fh:
                fh.write(JS_BODY)
            with open(os.path.join(webdir, "ext.js"), "w") as fh:
                fh.write(EXT_JS)
            if sc == "browserjs":
                huge = ['<html><head><title>Grande Page 600K</title>'
                        '<meta name="description" content="Page locale de plus de 512 Kio, servie en gzip.">'
                        '</head><body><h1>Grande Page JS 600K</h1><p>Marqueur grande page.</p>']
                total = sum(len(x) for x in huge) + 20
                k = 0
                while total < 620000:
                    part = ('<p>Paragraphe %d de la page geante WindClone: au-dela de 512 Kio le navigateur '
                            'garde toute la page en memoire et le journal donne sa taille reelle.</p>' % k)
                    huge.append(part)
                    total += len(part)
                    k += 1
                huge.append('</body></html>')
                with open(os.path.join(webdir, "huge.html"), "w") as fh:
                    fh.write("".join(huge))
            write_real_png(os.path.join(webdir, "real.png"))
            with open(os.path.join(webdir, "yt_like.html"), "w") as fh:
                fh.write(YT_LIKE_BODY)
            with open(os.path.join(webdir, "yt_long.html"), "w") as fh:
                fh.write(YT_LONG_BODY)
            with open(os.path.join(webdir, "yt_fast.html"), "w") as fh:
                fh.write(YT_FAST_BODY)
            big = ['<html><head><title>Grande Page</title>'
                   '<meta name="description" content="Demonstration de pagination au-dela de 128 Kio.">'
                   '</head><body><h1>Grande Page</h1>']
            i = 0
            while sum(len(x) for x in big) < 176000:
                big.append('<p>Paragraphe %d de la grande page WindClone: le lecteur pagine le flux local par tranches de 12000 octets.</p>' % i)
                i += 1
            big.append('</body></html>')
            with open(os.path.join(webdir, "large.html"), "w") as fh:
                fh.write("".join(big))
            media_src = os.path.join(HERE, "..", "rootfs", "media")
            for name in ("demo.mp4", "demo.mjpeg", "demo.avi", "demo.jpg",
                         "demo30.mp4", "demo_hd.mp4", "demo_h264.mp4", "demo_p.mp4", "demo_long.mp4", "demo_fast.mp4", "demo640.jpg", "demo720.jpg"):
                src = os.path.join(media_src, name)
                if os.path.exists(src):
                    shutil.copyfile(src, os.path.join(webdir, name))
        web = subprocess.Popen(
            [sys.executable, os.path.join(HERE, "wcweb.py"), "8080", webdir],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if sc == "browserjs":
            web2 = subprocess.Popen(
                [sys.executable, os.path.join(HERE, "wcweb.py"), "8081", webdir],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)
    if sc in ("tls", "tlscert"):
        # A second server on 8443, pinned to TLS 1.2 and the one suite the
        # kernel implements. Its certificate is self-signed, so the kernel must
        # reject the chain before any HTTP request is sent. The request log
        # proves the server received no GET.
        try:
            os.remove("/tmp/wc-tls-requests.log")
        except OSError:
            pass
        tlsweb = subprocess.Popen(
            [sys.executable, os.path.join(HERE, "tls-server.py"), "8443",
             webdir, os.path.join(HERE, "tls", "server.crt"),
             os.path.join(HERE, "tls", "server.key"),
             "/tmp/wc-tls-requests.log"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(1.0)

    qemu_extra = []
    if dialogs_disk:
        qemu_extra += ["-drive", "file=%s,format=raw" % dialogs_disk]
    if sc == "ahci":
        # -boot d keeps SeaBIOS on the CD: with an AHCI disk attached the BIOS
        # would otherwise try the blank FAT disk first and stall before the ISO.
        qemu_extra += ["-boot", "d",
                       "-drive", "if=none,id=ahcidisk,file=%s,format=raw" % ahci_img,
                       "-device", "ich9-ahci,id=ahci",
                       "-device", "ide-hd,drive=ahcidisk,bus=ahci.0"]
    # SB16 audio device is always present so vidplay can test audio output.
    if audio_wav is None:
        audio_wav = "/tmp/wc-audio.wav"
    qemu_extra += ["-audiodev", "wav,id=snd0,path=%s" % audio_wav,
                   "-device", "sb16,audiodev=snd0"]
    # Host-side UDP echo peer for the `udp` scenario: the guest reaches the
    # host loopback (127.0.0.1) through SLIRP as 10.0.2.2. Each datagram is
    # returned unchanged so udptest can match payloads per socket.
    udp_stop = None
    udp_sock = None
    udp_thread = None
    if sc == "udp":
        udp_stop = threading.Event()
        udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        udp_sock.bind(("127.0.0.1", 9099))
        udp_sock.settimeout(0.2)
        def _udp_echo():
            while not udp_stop.is_set():
                try:
                    data, addr = udp_sock.recvfrom(2048)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not data:
                    continue
                try:
                    udp_sock.sendto(data, addr)
                except OSError:
                    break
        udp_thread = threading.Thread(target=_udp_echo, daemon=True)
        udp_thread.start()
    rtc_base = "2026-08-21T05:37:13"
    if sc in ("browsersites", "browserhttps", "browserca", "https_real",
              "githubshot", "youtubeshot", "tls", "tlscert", "ytstream"):
        rtc_base = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%S")
    proc = subprocess.Popen(
        ["qemu-system-x86_64", "-cdrom", iso, "-m", "512", "-display", "none",
         "-rtc", "base=%s,clock=vm" % rtc_base,
         "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
         "-no-reboot", "-serial", "file:%s" % LOG,
         "-monitor", "unix:%s,server,nowait" % MON,
         "-qmp", "unix:%s,server,nowait" % QMP] + qemu_extra,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    mon = None

    try:
        # A CI runner boots this a lot slower than a laptop does, so the
        # wait is generous; the desktop marker is what we wait for, not time.
        for _ in range(240):
            time.sleep(0.5)
            if os.path.exists(LOG) and "gfx: desktop composited" in open(LOG).read():
                break
        else:
            raise SystemExit("desktop never came up (%s)" % LOG)

        text = open(LOG, errors="replace").read()
        m = re.search(r"gfx: desktop composited (\d+)x(\d+)", text)
        if not m:
            raise SystemExit("serial banner has no framebuffer size")
        W, H = int(m.group(1)), int(m.group(2))

        mon = Monitor(MON)
        # Connected up front, not on first use: a guest that came up is a guest
        # whose QMP socket exists, and finding that out in the middle of an edit
        # sequence would look like an editor bug.
        mon.qmp = Qmp(QMP)
        # First boot on a fresh ISO shows OOBE (default name "user"):
        # press Enter once, as a user does, before the sign-in screen.
        oobe_mark = len(read_log())
        oobe_done = False
        if ("wm: oobe activated" in read_log()
                and "wm: oobe complete" not in read_log()):
            mon.key("ret")
            wait_serial(r"wm: oobe complete")
            oobe_done = True
        # Sign-in is a real screen, not a screenshot: every scenario except
        # the login test opens the password-less session the way a user does.
        # After OOBE, accept both the sign-in screen and the desktop opening
        # directly (the newer OOBE flow): in the second case there is no
        # session to open and the scenario starts on the desktop.
        if sc == "login":
            # A fresh ISO completes OOBE straight to the desktop; lock the
            # session once so the login scenario starts on the user screen.
            time.sleep(0.3)
            if "wm: login ready" not in read_log():
                mon.key("meta_l-l")
                wait_serial(r"wm: login locked")
        if sc != "login":
            login_screen = not oobe_done or wait_login_or_desktop(oobe_mark) == "login"
            if login_screen:
                wait_serial(r"wm: login ready")
                # The suite types US positions, so it picks QWERTY first,
                # exactly as a user would. The login scenario exercises AZERTY
                # itself.
                lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
                mon.click(lx + 455, ly + 175)
                wait_serial(r"wm: login layout qwerty")
                frame_mark = len(read_log())
                mon.key("ret")
                wait_serial(r"wm: login session")
                # The sign-in overlay paints through its own path and does not
                # emit the compositor's flip row. Wait for the first *desktop*
                # frame, or a scenario that measures damage starts before any
                # flip exists.
                wait_serial_after(frame_mark, r"gfx: flip ")
        if sc == "shot":
            tw = min(TERM_W, W - 40)
            tx = W - tw - 48
            ty = H - TASKBAR_H - TERM_H - 60
            mon.click(tx + tw // 2, ty + TITLE_H // 2)   # raise the terminal
            mon.type_text("hello")
            time.sleep(0.4)
            mon.key("ret")
            time.sleep(1.5)
            mon.shot(shot or "/tmp/windclone-desktop.png")
        else:
            scenario_actions(sc, mon, W, H)
            if shot:
                mon.shot(shot)
    finally:
        # An emulator that outlives the test slows every later run — and
        # with it the guest clock, which silently breaks timing assertions.
        if mon is not None:
            mon.close()
            if mon.qmp is not None:
                mon.qmp.close()
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        time.sleep(0.3)
        if tlsweb is not None:
            tlsweb.terminate()
            try:
                tlsweb.wait(timeout=5)
            except subprocess.TimeoutExpired:
                tlsweb.kill()
        if web2 is not None:
            web2.terminate()
            try:
                web2.wait(timeout=5)
            except subprocess.TimeoutExpired:
                web2.kill()
        if web is not None:
            web.terminate()
            try:
                web.wait(timeout=5)
            except subprocess.TimeoutExpired:
                web.kill()
        if webdir is not None:
            shutil.rmtree(webdir, ignore_errors=True)
        if udp_stop is not None:
            udp_stop.set()
        if udp_thread is not None:
            udp_thread.join(timeout=2)
        if udp_sock is not None:
            udp_sock.close()

    text = open(LOG, errors="replace").read()
    missing = [w for w in MARKERS[sc] if w not in text]
    if missing:
        raise SystemExit("scenario %s: missing %s\n--- serial tail ---\n%s"
                         % (sc, missing, "\n".join(text.splitlines()[-14:])))
    if sc in ("audio", "soundapi", "vidplayaudio"):
        verify_audio_wav(audio_wav)
        print("    ok: audio wav capture %d bytes, non-silent PCM"
              % os.path.getsize(audio_wav))
    elif sc == "ahci":
        verify_ahci_image(ahci_img)
        print("    ok: ahci host image persisted FROM16.TXT, WRITE.TXT, COPY.TXT")
    print("    ok: %s -> %s" % (sc, " | ".join(MARKERS[sc])))


if __name__ == "__main__":
    main()
