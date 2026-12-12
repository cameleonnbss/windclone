# WindClone

> An operating system built from scratch — Linux-style architecture,
> Windows-inspired look & feel, bootable ISO for any x86_64 machine.

![build status](https://github.com/cameleonnbss/windclone/actions/workflows/build.yml/badge.svg)

![WindClone desktop: two overlapping windows, a taskbar with window
buttons and desktop icons](docs/screenshots/desktop.png)

*The desktop as it boots: the photo wallpaper, Windows-style icons, the
centred taskbar with its tray, an info window and a terminal running `/bin/hello`
from the initrd in ring 3. Screenshot taken by the test suite itself
(`tools/qemu-desktop.py capture`).*

![WindClone start menu: every program row read out of /bin in the initrd,
above the centred taskbar](docs/screenshots/start-menu.png)

*The Start menu (v0.1.76): a 600 px acrylic panel with a live search field,
twelve pinned apps drawn with the Windows ICO pack, recommended folders, the
full `/bin` list and the power footer. Typing narrows the list; Enter launches
the first match (`tools/qemu-desktop.py menusearch`), and the all-apps list is
still the `/bin` enumeration the kernel writes to its serial log.*

![WindClone Explorateur: a white window with BIN/ETC/SRC/DOCS/TMP tabs and a
file list](docs/screenshots/explorer.png)

*Explorateur (v0.1.76): a sidebar, an address bar and a command bar over the
same VFS. New folder, copy, cut, paste, rename and delete are real gestures;
folders sort first and open on a double click. The `fileops` scenario drives
every one of them with PS/2 events and checks the kernel's own log rows.*

![WindClone Parametres: wallpaper tiles, accent dots and an animations
switch](docs/screenshots/settings.png)

*Parametres (v0.1.76): a six-page rail (Système, Personnalisation,
Applications, Comptes, Réseau, Mises à jour). The wallpaper tiles, four accent
dots and the animation switch change live compositor state.*

**WindClone** is a hobby operating system project. Nothing is copied from
Linux or Windows: the kernel is written by us in C (with assembly for the
earliest stages), and Rust / C++ are planned for drivers and userland as the
project matures.

**The goal:** one ISO, downloadable from Releases, that boots into a system
that behaves like Windows from the user's side — a graphical shell with
windows, a taskbar and a start menu, a command line where the familiar
commands and utilities work, and enough compatibility to run real programs —
while the kernel underneath stays a Linux-style design we wrote ourselves.

⚠️ This is a learning project. Today it boots, manages its own memory
(frame allocator, page tables, `kmalloc`), handles hardware interrupts,
and ticks a timer — which is exactly where every real OS started.

## What boots today

`make` produces `windclone.iso`, a **hybrid BIOS + UEFI image** that boots on:

| Target            | Status |
|-------------------|--------|
| QEMU (BIOS)       | ✅ tested in CI |
| QEMU (UEFI/OVMF)  | ✅ tested in CI |
| Real PC, legacy BIOS CD/USB | ✅ (Limine El Torito + `bios-install` MBR) |
| Real PC, UEFI CD/USB        | ✅ |

On boot the kernel:
1. is loaded into 64-bit long mode by the [Limine](https://github.com/limine-bootloader/limine) bootloader,
2. verifies the boot memory map and higher-half direct mapping,
3. builds its own physical frame allocator (bitmap over the Limine memmap)
   and its own 4-level page tables — then maps the VGA text window (0xB8000,
   MMIO: Limine's HHDM only covers RAM) and brings up the screen console
   next to the COM1 serial one,
4. starts the `kmalloc` heap (lazily-paged arena at `0x4000000000`) and
   runs a heap self-test before anything is allowed to allocate,
5. prints firmware type + usable RAM,
6. audits the GDT, loads a 256-entry IDT with NASM exception/IRQ stubs,
   remaps the 8259 PIC and unmasks IRQ0,
7. takes the PIT timer at 100 Hz and prints a 1-second `uptime:` heartbeat
   from the interrupt-driven idle loop,
8. enumerates the PCI bus (vendor/device/class + BAR decode), arms the PS/2
   keyboard on IRQ1, and keeps a ring buffer of the last 48 boot messages —
   replayed on the serial console every 5 seconds,
9. parses the **initrd** the bootloader loaded as a module: `rootfs/` is
   packed into a plain ustar tar by `tools/mkinitrd.sh`, and the kernel walks
   it in place, lists its files and dumps `/etc/motd` — the first data in the
   system that is not part of the kernel image,
10. installs its own GDT (ring-3 selectors) and a TSS, puts a small descriptor
   table over the initrd (`open`/`read`/`write`/`close`, fd 0-2 being the
   console and fd 3+ the files), then loads `/bin/hello` and `/bin/motd` as
   real **ELF64** images — `PT_LOAD` segments honoured, `.bss` zeroed, code
   pages write-protected — and runs them **in ring 3**. They reach the
   console and the archive only through the `int 0x80` gate
   (`write`, `exit`, `open`, `read`, `close`, `getdirent`, and later
   `getpid`, `sched_yield`, `spawn`, `wait`, `kill`), every user pointer
   being checked against the page tables before the kernel touches it, and
   `exit` unwinds back to the kernel — the first privilege boundary in the
   system,
11. maps the linear framebuffer the bootloader set up (device memory, so
   uncached and outside the HHDM) and composites the **desktop**: a cached
   wallpaper (item 27; a gradient only if the surface cannot be allocated), desktop
   icons, a taskbar with a start button, and three
   overlapping windows — all drawn by the kernel with a 5x7 font it carries
   itself (no font files, no libc),
12. drives a **PS/2 mouse** on the 8042's aux channel (IRQ12, three-byte
   packets, sign bits decoded) and draws a cursor. The **window manager**
   answers it the way people expect: click a window to focus it, drag it by
   the title bar, minimise / maximise / close from the title-bar buttons,
   restore or raise it from a taskbar button, reopen a closed window from
   its desktop icon. Hit testing runs front to back and stops at the first
   window that owns the press. CI drives real PS/2 clicks through the QEMU
   monitor and greps the kernel's `wm:` markers — a headless run therefore
   proves the window manager, not just the mouse,
13. runs a **command prompt in a window**: a terminal with a line editor and
   a scrollback grid, focused by clicking it. Only `help`, `about` and `clear`
   are built in; anything else is looked for in `/bin` and started as a real
   program with the rest of the line as its `argv` — `ls` lists the archive
   through `getdirent`, `cat /etc/issue` prints a file, `echo zzz` answers
   `zzz`, and whatever a program writes lands in the terminal. CI types the
   commands through the emulated keyboard and greps what they printed.
14. runs **two programs at once**, and now **interrupts them mid-compute**.
   Each process gets its own 4-level page tables
   (`paging_clone_address_space()` shares the kernel's view, keeps the user
   window private), so two images can sit at the same `0x400000` and never
   see each other. The **round-robin scheduler** (`proc.c`) switches between
   them by saving a process's `syscall_frame`, loading the next one's `CR3`,
   and letting the return frame's `iretq` resume it — no new assembly, twice:
   a voluntary switch rides the `int 0x80` frame, and a timer tick landing on
   ring 3 rides the IRQ frame, which the CPU builds with the *same* layout.
   The boot spawns two copies of `/bin/tick` (print-and-yield) and two of
   `/bin/spin` (a 30-million-iteration hot loop that never yields); CI
   asserts the two processes' output line ranges *cross*, which a
   run-to-completion loop cannot fake — for the spins it is the only way they
   can interleave at all, so the tick really does preempt.
15. lets a program **not come back from a syscall**. `wait()` is the first
   call in this kernel that does not return into its caller: `/bin/waiter`
   spawns `/bin/exit 7` and `/bin/exit 9` — spawn now carries a real `argv`
   through kernel bounce buffers into the child's private address space —
   then sleeps as `PROC_BLOCKED` while the children burn their turns, and
   each child's exit wakes it with that child's pid, its exit code written
   through the pointer under the *parent's* page tables. The zombie's table
   slot survives until the parent reaps it, so `spawn → exit → wait → reap`
   closes the process trilogy the way Unix does it; CI cross-checks the
   pid/code pairs the parent saw against the ones the children printed.
16. lets a program **end another one**. `kill(pid, SIGKILL)` is the fourth
   verb: `/bin/reaper` spawns `/bin/bell` — a child that works for seconds and
   never quits by itself — yields until the bell demonstrably prints, kills it,
   and reaps it. The victim is off-CPU by definition (READY or BLOCKED), so the
   kernel retires it where it stands: address space back, slot marked `EXITED`
   with code `-SIGKILL`, the waiting parent woken. `/bin/vanish` covers the one
   case that cannot be a table edit — killing yourself holds the CPU and the
   trap frame, so it rides the exit arm and does not return. CI proves both by
   absence as well as presence: `[bell] done` and `[vanish] STILL HERE` must
   **not** be in the log, while the reaped pid and its `-9` must.
17. opens a **start menu** that is a launcher, not a picture of one: the rows
   are the `/bin` entries of the initrd, enumerated through the VFS each time
   the panel opens, so a program added to the archive is clickable without the
   desktop knowing its name. Clicking a row runs that program through the same
   path the command prompt uses — same lookup, same terminal for its output,
   same exit code — and the test proves it by reading the row index out of the
   kernel's own log line and clicking *that*, then checking `/bin/hello`
   answered. Nothing in `desktop.c` contains a program name.
18. gives the **command prompt a pid**. The shell used to drive the process
   table from outside it, and three refusals were the consequence: a program
   typed at the prompt could not `spawn`, `wait` or `kill`, because it had no
   entry in the table to be anybody's parent or child. `shell_init()` now claims
   one — pid 1, state `PROC_KERNEL`, no address space and no trap frame because
   its code runs on the kernel stack — and every program the prompt starts or
   the menu clicks is created as its child and run by the real scheduler.
   `/bin/whoami` is the proof from the other side of the boundary: the pid it
   reads back with `getpid()` must be the number the kernel printed when it
   spawned it, and its `kill(1)` must come back `-EPERM` rather than `-ESRCH`,
   because the shell genuinely is there. Typing `vanish` proves the other half:
   a program the shell starts can now be *killed*, so the `-9` arrives at the
   prompt and has to be reported as `-9` instead of a tidy, invented `0`.
19. **adopts an orphan.** A parent that dies while its child still runs used to
   leave that child pointing at a dead pid no `wait()` could ever name, so its
   exit code went unread. When a slot reaches `EXITED` — by exit or by kill — the
   scheduler now re-parents every one of its children onto an adopter (the shell
   slot today, the seam left for a future `/bin/init`) before waking anyone, so
   the adopter collects the code. `/bin/orphan` is the proof: it spawns
   `/bin/nest`, exits without waiting, and `/bin/nest` re-reads the new
   `getppid()` (`SYS_GETPPID`) each round to show, from inside the adopted
   process, that its parent changed underneath it — then its exit code 7 comes
   back through the shell's reap line.
20. **launches without freezing the screen.** A menu click or a typed word used
   to enter ring 3 and not come back until the program — and everything it
   spawned — had exited, so a program that kept running kept the whole desktop
   on its last frame: no repaint, no cursor, nothing. An interactive launch is
   now *asynchronous*: `proc_spawn_async()` places the process in the table as
   the shell's child and returns while it is still about to work, and the idle
   loop drives the CPU in bounded slices (`proc_sched_visit()`), resuming each
   live process from its *saved* frame (`usermode_resume()`) rather than
   restarting it, then hands the CPU back so the compositor paints before the
   next slice. `/bin/hold` is the witness: twenty rounds of `[hold] round R pid P`,
   each a yield and a short busy stretch, so its output streams into the terminal
   across several visits, and the serial log shows a `[hold]` round, then a
   `wm: frame painted`, then a later round of the same pid — the screen turned
   over *while* the process ran. The exit code arrives later than the launch, on
   the visit that finally runs it to its end, through the reap line. The boot
   demos keep the old synchronous `proc_run_all()` path untouched — they finish
   before the idle loop ever visits — and the output still goes to the one
   existing terminal window: a window that owns *its own* process is the next
   step, not this one.
21. gives a launched program **a window of its own.** The whole kernel used to
   have one console sink, so every program's `write(1)` landed in the single
   terminal grid. That sink is now a **router**: it reads `proc_current_pid()`,
   and the bytes a running program writes go to *that program's* text surface
   instead of the terminal, while the shell's own lines, the boot demos and any
   un-launched child still fall through to the terminal exactly as before (the
   serial port has already received every byte, so no `wm:` assertion changes).
   Each surface is a full desktop window — the same draggable title bar,
   minimise / maximise / close, and taskbar button the fixed windows use,
   because the program windows live in the very same `wins[]` / `order[]` arrays.
   And the window **outlives its process**: when the program stops owning a CPU,
   `shell_program_pump()` looks up its exit code by the never-reused pid, paints
   `EXIT n` under its final output, and logs `wm: program window pid P finished
   code C, N bytes`. The window stays on screen until the user clicks its close
   button, which frees the text slot — so dismissing a window is a choice, never
   a signal, and it does not touch the process. `/bin/hold` again is the witness:
   its twenty rounds and its exit code 5 stream into its own window, which is
   still open after the process is gone. Six such windows fit; the seventh launch
   still runs, its output just falls back to the terminal rather than vanishing.
22. composes **into a back buffer and repaints only what changed.** Every
   `gfx` primitive used to write straight into the mapped framebuffer, so a
   frame could be seen half-drawn, and one change — even a single-pixel cursor
   move — recomposed all 786 432 pixels of wallpaper, windows, taskbar and
   pointer. The primitives now draw into a **back buffer in RAM** (a few MB the
   kernel `kmalloc`s once the heap is up), so a visible frame is pushed to the
   display whole, in one `gfx_flip`; the compositor's work is invisible. That
   buffer persists between frames, so a repaint only recomputes the region that
   actually moved: `desktop_frame` builds a small set of **damage rectangles**,
   clips the full layered recompose to their bounding box, and blits just those
   boxes. A pure mouse move now touches a cursor-sized band, not the screen —
   while a click, a drag, the menu, or a program's output are structural and
   still flip the whole desktop, exactly as before. Recomposing the *whole*
   layer stack clipped to the damage box (rather than diffing pixels) is what
   keeps overlapping windows and the cursor's vacated trail correct by
   construction. If a machine cannot give us the buffer, the primitives fall
   back to drawing the framebuffer directly and every frame repaints whole —
   degraded, never blank. Each painted frame logs `gfx: flip N rects, AREA px`,
   and the tests read that number to prove a mouse move really costs a fraction
   of a full screen instead of trusting the claim.
23. lets a **running program repaint only its own window.** The back buffer made
   a mouse move cheap, but a program streaming output still forced a whole-screen
   flip: `desktop_frame` counted *any* program's new bytes as a structural change.
   Now each program surface carries its own dirty flag, and the compositor turns
   a dirty window into a single damage rectangle — the same trick the terminal
   body already used. The full layer stack is recomposed clipped to that box, so
   a window partly hidden behind another is still composited correctly, and only
   the window's rect is pushed to the screen. A running `/bin/hold` now turns
   over its 500x240 body instead of all 786 432 pixels. Because per-window damage
   means more rectangles per frame, the damage set grew and gained an overflow
   path: a frame that wants more rects than fit blits the whole union box at once
   — always correct (the pixels outside it are last frame's, unchanged), just a
   larger blit. The `progdamage` scenario proves it the honest way: it requires a
   sub-screen flip to land *strictly between two of hold's own rounds*, which is
   exactly the frame its output caused and which used to be full-screen.
24. runs **a text editor** — `/bin/note`. Type `note demo` at the prompt (or put
   it in a batch file) and a program window opens titled `NOTEPAD - /tmp/demo.txt`:
   it reads the file if the store has it, edits it in memory if it does not, and
   writes it back with Ctrl+S. That sentence needed three things the OS did not
   have. A program had to be able to *move* the caret, so `keyboard.c` now tracks
   Ctrl as a real modifier and turns Ctrl+letter into the control byte the ASCII
   table already reserves for it (Ctrl+S → 0x13, Ctrl+A/E for line start/end,
   Ctrl+B/F for left/right, Ctrl+D to delete, Ctrl+K to save-and-quit); the other
   Ctrl combinations are swallowed instead of being delivered as their letters. A
   program's window had to be able to show *its own* screen rather than a running
   log, so a `\f` in a program's output clears that window's surface — one screen
   per draw, 17 rows in a single write, so an editor repaints instead of scrolling
   away from itself. And the whole thing had to be one program using only syscalls
   that already exist: `open`/`read`/`write`/`close`/`getpid`, no new ABI, no
   runtime. Getting a 13 KB image to load also dug up a real kernel bug: the ELF
   loader treated a *segment*-relative offset as an *in-page* offset, so the
   second page of any segment longer than 4 KiB was copied 4 KiB past the end of
   its own frame — into the next frame the allocator had just handed out, which
   was the process's own page table. Every image before this editor kept each
   segment inside one page, so it had never fired. What the editor did *not* have
   at this release: arrow keys (Ctrl+B/F/P/N/A/E stand in), a selection, an
   open/save-as *dialog*, and any document longer than 512 bytes. The `editing`
   scenario drives the real PS/2 path — type the command, type text, press Ctrl+S,
   quit — and then reads `/tmp/demo.txt` back through the save tool, so the proof
   is that the bytes are still there, not that a window looked right.

25. paints **a syntax-highlighting code viewer** — `/bin/view`. Type
   `view /src/hello.c` and a program window opens on a real C file that ships in
   the initrd, with the keywords in cyan, the types in violet, the numbers in
   magenta, the strings in yellow and the comments dimmed. Colour needed one byte
   and no syscall: a program writes FS (`0x1C`, the control byte ASCII reserved
   for "file separator" and that no document text has ever wanted) followed by a
   digit `0`–`7`, and every glyph after it lands in that ink. It is in-band for
   the same reason `\f` is — the request travels on the same wire as the text it
   decorates, so it cannot be reordered against the row it belongs to, and the
   eight inks are a table in `shell.c` rather than RGB in every program. Index 0
   *is* the green this OS has drawn text with since the first window, which is why
   the nineteen programs that never mention a colour paint exactly the screen they
   painted before. The kernel keeps one attribute byte per cell, scrolls the
   attributes with the rows, and draws a row in runs of equal ink at
   `x + column*6` — the font is a fixed 5+1 grid, so a cell is an addressable
   column and not a pixel count. `wm: colour pid N` is logged by the parser when
   it *consumes* a complete pair, not by a byte counter that would fire on a lone
   FS. Like `/bin/note` this is one program on syscalls that already exist, and it
   was read-only on purpose: editing a highlighted file was the next step, and
   item 26 is that step. The `highlight` scenario types the path, then pages down
   with Ctrl+F three times, and asserts on the wire that the escape sits in front
   of `include`, `42`, `int` and a string quote — tokens that live on the second,
   third and fourth screens, so the page-downs are what prove the whole file was
   classified and not merely the twelve rows that happened to be visible.

26. edits **the file it highlights** — `/bin/note` put on the viewer's colours and
   a real file's name, and the two programs started sharing one classifier. The
   viewer and the editor are still two programs; what merged is the code that
   decides what a token is. None of it needed a syscall. The classifier moved
   into `src/user/highlight.h`, a header of `static inline` functions with the
   buffer passed in as an argument,
   so the viewer's read-only table and the editor's mutable document decide what a
   token is by the same code — colours that came from two tables would be two
   claims about the same bytes. `/bin/note` grew a 2048-byte document (the viewer
   already held that much; an editor smaller than its own viewer cannot open what
   it claims to edit), accepts one dot in a name so `note work.c` opens
   `/tmp/work.c` instead of inventing `/tmp/work.c.txt`, and paints with the
   FS+digit escape only when the name ends `.c` or `.h` — which is why every frame
   the `editing` test has checked since v0.1.21 is still byte for byte what it
   was. And `/bin/copy` is a *program* that moves a file from the initrd into the
   writable store, because the kernel already has `open` and `write` and needs no
   third way to say the same thing. It reads the whole source before writing a
   byte, so a mistyped name cannot destroy the destination.
   What came with a bigger buffer is a hazard a 512-byte note never met: a file
   can be longer than the document, and half a file written back over a whole one
   is a deletion that reports success — the store would be telling the truth about
   the bytes it was handed. So a document that is not the whole file says
   `(TRONQUE)` on the title row, refuses Ctrl+S out loud, and quits with exit code
   7 and its edits unsaved. Proving any of that needed a number a terminal cannot
   give: a program window is 62 columns wide and clips a source line silently, so
   the tests compare an FNV-1a digest over the bytes instead — printed by the
   copier, by the editor, and by a second copier that never met the first two.
   `/src/big.c` is a specimen written to be too long. The `editcode` scenario
   copies `/src/hello.c` into the store, opens it as source, checks the digest
   agrees three ways, presses Ctrl+E and reads the caret's column out of the
   editor's own ruler to work out where a typed `x` has to land, saves, and has a
   second process digest the result. The `edittrunc` scenario opens the specimen,
   makes the document dirty with one Ctrl+D, requires the save to be refused, and
   then proves the file still digests to exactly what it was before the editor saw
   it.

27. wears a **Windows-style skin** that is honest about what is paint and what is
   proof. The desktop is no longer a flat vertical gradient: the wallpaper is
   painted *once* into an off-screen RAM surface of exactly the composited size and
   blitted per frame inside the damage clip (`wm: wallpaper cached WxH` — the
   scenario checks that WxH against the boot banner, so the kernel is measured
   against itself), window corners are rounded and the taskbar is a translucent
   acrylic bar. Those are pixels, and pixels are not asserted. What *is* asserted
   is the tray clock, which stopped being the hard-coded `12:00` it had been for
   six releases and now decodes the real MC146818 CMOS chip on ports 0x70/0x71
   (`rtc: hardware clock HH:MM:SS`, `rtc: date day D month M year Y`). The driver
   earns its keep on two facts a naive one gets wrong: the clock fields are not
   registers 0,1,2 — the chip interleaves the alarm bytes, so seconds, minutes,
   hours sit at 0,2,4 and the date at 7,8,9 — and the datasheet's binary/BCD flag
   is *inverted* by the emulator every one of these tests runs under, so the driver
   trusts the bytes over the label (it re-decodes the other way when the flagged
   mode cannot be a real date) while still refusing a dead chip that answers 0xFF
   to everything. The scenario seeds the CMOS with a known instant and requires the
   hour and the date the kernel prints to *be* that instant, not merely to look
   plausible.
28. drives a real **Intel 82540EM network card**. The kernel finds the card on the
   PCI bus (`8086:100e`), turns on its memory space and bus mastering, maps BAR0
   uncached the same way the framebuffer is mapped, resets the link, and reads the
   burned-in MAC straight out of the receive-address registers (`e1000: link up,
   mac 52:54:00:12:34:56` — the scenario pins that exact address, so it fails if the
   registers only answer zero). It then stands up transmit and receive descriptor
   rings, giving every buffer exactly one physical frame so each is contiguous by
   construction and its DMA address is its own base (`e1000: rx ring 8 desc @0x…`).
   And it does not stop at registers answering: at the end of init it hands the card
   one real Ethernet frame, rings the doorbell, and refuses to claim success until
   the card has read that frame out of memory and written the descriptor's done bit
   back (`e1000: tx probe 60 bytes, descriptor done`). Because a done bit lands in
   RAM and not in our cache, the driver flushes before every look — the blunt,
   correct version of the per-descriptor flush a real driver uses. That release
   proved the card could *send*; the next one had to prove it could *hear*.
29. **hears the network come back**. Sending was half the story; a frame the other
   way only exists once QEMU's user-mode network (SLIRP) gets CPU time, and that
   happens only while the guest sleeps in `hlt` — so nothing here busy-spins. The
   idle loop is the pump: `net_visit` runs every wake-up, takes whatever landed in
   the receive ring, and re-asks on a half-second cadence. It speaks ARP, the
   smallest protocol that closes the loop (no checksums, and SLIRP always answers a
   `who-has` for its gateway). The client broadcasts `who-has 10.0.2.2`, the reply
   arrives through DMA, and the driver parses it and names the gateway's MAC
   (`arp: 10.0.2.2 is at 52:55:0a:00:02:02 - gateway resolved`). The scenario is
   ruthless about the two ways a lazy receive test lies: it rejects an all-zero MAC
   (parsed from an empty buffer) and rejects our *own* NIC's MAC (that would be the
   request echoed back, not an answer from another host). It does not hard-code the
   emulator's address — the witness is simply that a real, distinct reply came back
   through the card and was understood.
30. **pings its gateway in IPv4**. With the gateway's MAC known, the client builds a
   whole packet by hand: an IPv4 header and an ICMP echo request, each carrying the
   Internet checksum (one's-complement of the 16-bit one's-complement sum) computed
   over the bytes it will actually send. It ships that frame to 10.0.2.2, and when
   SLIRP's echo reply arrives it parses the header length, checks the packet is
   really addressed back to us, and reads the time-to-live off the live hop
   (`icmp: reply from 10.0.2.2: seq 0 ttl 255 - host reachable`). This is the first
   full IP round-trip in the kernel — not a link-layer frame but a packet the
   emulator's own network stack accepted and answered — and it is the rung under
   DHCP and TCP. The test guards the same two lies as ARP did and adds a third: a
   reply whose ttl is out of range means the packet was mis-parsed, not received, so
   the scenario rejects it rather than trusting a green line.
31. **negotiates a lease over UDP (DHCP)**. Above ICMP sits the transport layer, and
   the client sends its first datagram: an IPv4 packet (protocol 17) whose UDP header
   carries the client port 68 to the server port 67, a length, and a checksum computed
   over a pseudo-header — the two addresses, the protocol and the length — as well as
   the payload. Inside is a BOOTP DISCOVER with the DHCP magic cookie, our MAC, and the
   options that ask for an address, broadcast to 255.255.255.255. The emulator's own
   BOOTP server answers, the client matches the echoed transaction id and reads the
   offered address back out of the reply (`dhcp: offer 10.0.2.15 from 10.0.2.2 - lease
   understood`). For the first time the address is *negotiated*, not assumed — and the
   scenario refuses a zero yiaddr, which would mean a mis-read rather than a real lease.
   The one thing this deliberately does not fake is a full four-step REQUEST/ACK: the
   honest claim here is that a UDP datagram we built was accepted and answered.
32. **fetches a web page over TCP (HTTP)**. The transport layer with real state: the
   client runs a three-way handshake — SYN, SYN/ACK, ACK — against an actual HTTP
   server, then sends `GET / HTTP/1.0`, reads the response, and parses its status line
   (`http: status 200, 221 bytes read - first web fetch over tcp`). Every TCP segment
   carries a checksum over the same pseudo-header the UDP datagram used, with protocol
   6 this time, and the client tracks send and receive sequence numbers so the peer's
   stack accepts it. The harness serves the page itself: it starts a throwaway HTTP
   server on the host loopback, which the emulator's SLIRP exposes to the guest at
   10.0.2.2, so the connection is genuinely negotiated with a real TCP peer and not a
   mock. This is the primitive a package manager is built on — pull a file over HTTP —
   and the claim is scoped to what is proven: a stop-and-wait client that fetches one
   page and reads 200 back, not a full concurrent stack.
33. **turns the fetched page into a package a program opens (v0.1.30)**. Reading a
   status line is a proof the transport works; keeping the body is what a package
   manager is for. The client now accumulates the whole response — status line,
   headers, the blank line that ends them, and the bytes after it — and hands that
   body to the writable store as `/net/fetched`, so a file that arrived off the
   network becomes an ordinary file (`http: stored 43 body bytes into /net/fetched -
   a page installed from http`). A new `/bin/pkg` then opens it through the same VFS
   the editor and copier already use, paints it into its own window, and prints an
   FNV-1a digest of what it read. The headless test serves a page whose bytes it
   knows, recomputes that digest itself, and requires the rendered one to match: the
   count is the kernel's, but the *identity* of the bytes — TCP to the store to the
   VFS to a pixel on screen — is what makes this a package and not a picture of one.
34. **navigates on request, in a browser window with a real address bar (v0.1.31)**.
   One boot-time page is a download; a browser answers *this* address, *now*. `fetch
   /second.html` at the prompt queues the path to net.c, the same TCP client re-arms
   on the boot's lease with a fresh ephemeral port and ISS, builds `GET /second.html
   HTTP/1.0`, and the body replaces the first page in the store. A new `/bin/browser`
   then paints the markup — tags, names, quoted values and text in four inks — under
   a bar whose text is not an echo of the keyboard: a ring-3 program cannot call the
   kernel, so syscall 14 (`net_addr`) copies tcp.c's own record of the address it put
   on the wire into the program's buffer. The headless test serves a second page whose
   bytes differ from the boot page, and requires the rendered digest to match *it*, the
   tag lexer to have counted six tags, and the bar to read
   `http://10.0.2.2:8080/second.html`:
   request line, stored body and painted page are then one navigation, not three hopes.
   The honest scope: pages over one stop-and-wait connection, not a DOM or a
   renderer — an address bar and the bytes behind it. *(v0.1.67 adds a TLS 1.2
   client for the `https://` side; see item 70.)*
35. **answers its own file verbs — DIR, DEL, REN (v0.1.32)**.
   cmd.exe keeps these as *internal* commands rather than shipping three .exe's, and
   so does this shell: `dir` lists the writable store and then the archive with a byte
   total, `del` frees a store file's slot, `ren` moves a name in place while the bytes
   — and the slot's generation, so an open descriptor still reads its own file — stay
   where they are. The archive's rule reaches all three: `del /bin/hello` is refused
   as *read-only* rather than silently deleting a program from a store that never held
   it, and `del /tmp/ghost` says *no such file*; a rename onto a taken name says *the
   new name is already taken* instead of overwriting, because this shell has no prompt
   to ask with. Beneath them, `vfs_remove`/`vfs_rename` in the VFS and `tmpfs_rename`
   in the store — a file another descriptor still holds is `-EBUSY`, checked *before*
   anything moves, so a refused rename changes nothing. The headless test copies a
   real archive file into `/tmp`, watches `dir` count it, renames it and counts the
   same entry, deletes it and counts one fewer, then fires both read-only refusals.
   The honest scope: a flat RAM store, so no directories, no move across stores (that
   is copy-then-del, and `copy` already ships), and nothing survives a reboot.

36. **unpacks a real ZIP archive (v0.1.33)**.
   `unzip /src/sample.zip /tmp` reads the whole archive into memory, walks its
   sequential local file headers, and for every **stored** (uncompressed) member
   writes the bytes into the writable store under `<dest>/<name>` — each one
   printed with an FNV-1a digest the test recomputes from the archive's own bytes,
   so "unzipped" means byte-for-byte and not merely "a count appeared". A
   **deflated** member is *refused* rather than corrupted: this userland carries no
   inflate engine, and an extractor that quietly wrote garbage under the original
   name would be worse than one that says what it cannot do. Names are kept flat —
   an entry carrying `/` or `..` is refused, so no archive can make it escape the
   directory it was pointed at — and everything it unpacks lands in the store, which
   is why the v0.1.32 verbs finish the proof: `copy` reads a member back out through
   a *second* process at the same digest, and `del` removes it (a name the read-only
   archive also holds is refused, so a successful delete proves it was the store's).
   `tools/make-sample-zip.py` regenerates the committed specimen; the test opens that
   same file with Python's own `zipfile` and derives every expectation from it. The
   honest scope: stored entries only (no inflate yet), flat members (no subdirectory
   trees), one archive per run — the primitive, wired end to end and proven by a
   digest rather than a length. *(The first of those limits is gone in v0.1.35;
   see item 38.)*

37. **paints a real bitmap into a window (v0.1.34)**.
   Every window so far was made of glyphs, which is a terminal and the right thing
   for `ls` — but a picture is not a sequence of glyphs. The surface gained a second,
   in-band channel: a program writes RS (`0x1E`, the byte ASCII reserved for exactly
   this), then `R`, then four hex digits for width and height, then `W*H` RGB24
   pixels. No new syscall and no new ABI number to freeze, and the pixel buffer is
   the *kernel's* (a `kmalloc`'d array per window, freed when the window clears or
   closes) rather than a fifth of the program's own 256 KiB image. Once a record is
   open its bytes are colours and nothing else — a `0x0A` inside a pixel is a green
   value, not a newline — so that branch runs before every other rule in the byte
   parser. `/bin/imgview /src/logo.bmp` is the first producer: it decodes a 24-bit
   uncompressed BMP for real, including the four-byte row padding, the bottom-up row
   order (the first row in the file is the *bottom* of the picture) and the BGR that
   must become the framebuffer's RGB — the three bugs a bitmap decoder actually has.
   The test decodes the same committed file in Python itself and requires the
   guest's FNV-1a digest over the bytes it handed the kernel to match, so a wrong
   stride, a flipped order or a forgotten channel swap fails instead of displaying
   something plausible. Any other layout is *refused with its real numbers* rather
   than painted as garbage. The honest scope: 24-bit BI_RGB only, capped at
   128x80 pixels per picture, one image per run — pixels on screen, requested and
   verified byte for byte, not a scaled/alpha/blt-capable compositor.

38. **opens a compressed archive, the way Windows does (v0.1.35)**.
   The half of ZIP that every real file actually uses. A `.zip` from the internet,
   a `.jar`, a `.whl`: their entries are DEFLATE (method 8), and until now
   `/bin/unzip` had to refuse them — it could walk the container but had no
   decoder, so it extracted only the stored members and named the rest. This
   release writes the engine: `src/user/inflate.h`, a self-contained RFC 1951
   inflate in the same freestanding C as every other program, no zlib and no new
   syscall, decoding all three block types the format allows — stored
   (`BTYPE=00`, with the byte-boundary align that trips people up), the canned
   tables (`BTYPE=01`) and dynamic Huffman (`BTYPE=10`) with its code-length code
   and three repeat opcodes — plus the LZ77 pass, including the overlapping
   matches a `memcpy`-style copy gets wrong. Deflate packs numbers from the low
   bit of each byte and Huffman codes from the high end, and that one sentence is
   the difference between a decoder and a garbage generator, so both orders are
   explicit in the code rather than implied. A deflated entry is only written once
   its whole stream decoded *and* came out the length its own header promised:
   a short or long run is reported with both numbers and refused, because half a
   file that carries the original's name is worse than no file.
   `tools/make-sample-zip.py` now hand-builds the specimen's deflate streams bit
   by bit instead of asking `zipfile` for them, because zlib only ever emits
   dynamic blocks and stored runs — the canned-table block, the branch no
   machine-generated archive would test, is produced here and validated before it
   ships: every stream must satisfy `zlib.decompress(stream) == the intended
   bytes`, and the finished archive must read back through `zipfile` with intact
   CRCs. So the reference decoder certifies the test data, and a guest digest
   that disagrees can only mean the guest is wrong. The scenario unpacks all five
   flat members and compares each one against what the format says the file is,
   then reads `fixed.bl` back out of the store through `copy` — a byte stream
   that exists nowhere except inside a working inflate — and deletes it. The
   honest scope: methods 0 and 8, flat names only (an entry carrying `/` was still
   refused at this release — see item 39), 4 KiB per member and 8 KiB per archive,
   one archive per run. `bzip2`/`LZMA` entries and directory trees were not in
   this, and no line above claims they are.

39. **unpacks an archive into folders, the way a wheel needs (v0.1.36)**.
   v0.1.35 could decode any member but still refused one whose name carried a
   `/`, so a `.whl` — every module of which lives under `demo/` and a metadata
   directory — unpacked only entry by entry once you renamed it flat. This
   release lifts the refusal that was actually about *danger*, and keeps the one
   that was. An entry name is now a relative path: `/bin/unzip` writes
   `<dest>/demo/__init__.py`, because the store keys a file by its whole path and
   a nested name is one more key, not a filesystem. A folder record (a name ending
   in `/`) is skipped, since the store has no directories and an empty file named
   after one would lie. And the shape that is a real attack — a name with a `..`
   component or a leading `/`, the zip-slip that drops a file outside the folder
   you extracted into — is still refused by name and never written.
   The per-entry line now leads with the digest (`unzip: extracted 0x… 148 b
   demo/__init__.py`) because a long path pushed the eight hex digits — the whole
   proof — off the 56-byte log line when it came last; a truncated label never
   means a truncated file, since the path is proven separately by reading that
   member back out of the store. Landing it exposed a genuine input bug: the
   keyboard decoder swallowed scancode `0xAA` as a power-on BAT echo, but in the
   set-1 stream it reads that byte is the LeftShift *release*, so the first typed
   underscore left Shift stuck down and every later key came out uppercase. It is
   fixed in `keyboard.c`, which is what lets a program type a real `__init__.py`.
   The honest scope: STORED and DEFLATE members under relative paths, 4 KiB per
   member and 8 KiB per archive; a `..` name is refused, not sanitised; bzip2/LZMA
   and a true directory tree (this store has no folders) are still out of scope.

40. **runs a `.bat` the way cmd does, not just the way this shell did (v0.1.37)**.
   Nearly every Windows script opens with `@echo off` and carries its values in
   `SET NAME=value` referenced as `%NAME%`; until now a copied script echoed its
   own commands and ran a literal `"%X%"` where it meant `hi`. The batch reader
   now has that half of cmd: `@` suppresses one line's screen echo, `ECHO OFF`
   and `ECHO ON` flip the script's echo state and a bare `ECHO` reports it,
   `SET X=hi` defines a session variable (names case-insensitive and folded, the
   way cmd folds them), a bare `SET` lists the environment, an undefined `%NAME%`
   expands to nothing — cmd's rule, and the one that keeps "never set" visible as
   different from "set empty" — and `rem` is a comment alongside `;`. Expansion
   happens before the line is echoed *or* run, so `echo %X%` dispatches as
   `echo hi` and the terminal shows the resolved line, exactly what cmd's transcript
   looks like. Every script line also writes `shell: batch exec '<resolved line>'`
   to the serial port whatever the echo setting does, so an `ECHO OFF` script still
   leaves a transcript the tests — and you — can read. None of this touches the
   prompt: a typed `echo` is still `/bin/echo`; the semantics live in the batch
   reader only, and lowercase `ECHO <text>` in a script still runs the program so
   every script written since v0.1.19 behaves unchanged. Building a four-line
   script also exposed a real limit: the shell tokenised a command line into at
   most 8 arguments and, past the eighth, folded the whole remaining line into one
   argument — so a long `save script` wrote a mangled file. That cap is now 16 and
   overflow is cut cleanly rather than folded, and the kernel build grew automatic
   header dependencies (`-MMD -MP`) so a header edit like this one can no longer
   leave a stale object compiled against the old value. The honest scope: 8
   variables per session, values up to 48 bytes, expansion on script lines only
   (`IF`, `FOR`, `GOTO`, `CALL`, `ERRORLEVEL`, redirection and pipes are each
   their own rung), and the line editor still caps a *typed* command at 61
   keystrokes — widening that is deliberately a release of its own.

41. **`SET` and `%VAR%` now work at the keyboard, not just inside a script
   (v0.1.38)**. v0.1.37 gave the batch reader its environment; this brings the
   two cmd verbs a person actually types to the prompt. `set name=value` defines
   a session variable whose name folds to upper case exactly as `cmd` folds it
   (so `set pz=bonjour` reports `shell: prompt set PZ=bonjour` — the two
   spellings in one line are the proof the matcher ran *and* the folder ran), and
   a bare `set` lists the whole environment back. A `set` with no `=` is refused
   with its own line rather than guessed at. `type <path>` is now a built-in too:
   it opens the file through the same `vfs_open` that `cat` and `dir` use —
   read-only archive first, writable store second — and writes the bytes straight
   to the serial transcript, so `type /tmp/hi.bat` on a note `/bin/save` wrote
   dumps its exact 17 bytes back out; a name that is not there says so on the log
   instead of painting an empty window and calling that success. Both live on the
   prompt path in `execute()` and are checked on the *raw* line before the
   tokeniser would cut `set a=b c` in half. The honest scope: `%VAR%` still
   expands only on batch lines, not in a command you type at the prompt (that
   needs a caret escape first so a `save script` writing a literal `%` is not
   mangled, which is the next rung), the environment caps at 8 names and 48-byte
   values shared with the batch reader, and `type` shows the store's first 512
   bytes of a file rather than paging the whole thing *(v0.1.66 streams the
   whole file — see item 69)*.

42. **`%VAR%` now expands in a command you type at the prompt, too (v0.1.39)**.
   The last rung of the environment arc: after `set pz=bonjour`, typing
   `echo %pz%` runs `echo bonjour`, the way `cmd` expands a line before it ever
   reaches the command. The kernel writes its own proof row —
   `shell: prompt exec 'echo bonjour'` — only when a *defined* name actually
   substituted, then launches the program with `shell: running 'echo' from the
   prompt`. The deliberate difference from the batch reader is the safety that
   made this turn-on possible: a batch line drops an *undefined* `%NAME%` to
   nothing, but the prompt leaves it **literal**, so a typed line that merely
   carries a percent — the `save script a ... echo %x%` that writes a script —
   still writes `%x%` to the file instead of an empty hole. `promptvar` proves
   both halves: the defined substitution and, with a count check, that an
   undefined `echo %nope%` produces no exec row at all.

43. **cmd's caret escape now works on typed and scripted lines (v0.1.40)**.
   The tool that makes `%VAR%` complete: `^` consumes itself and emits the next
   character literally, and a `^%` cannot start a variable reference. So after
   `set pz=bonjour`, a typed `echo ^%pz%` dispatches `echo %pz%` — the kernel's
   `shell: prompt exec 'echo %pz%'` row shows the caret gone and the percent
   kept, proving the escape blocked an expansion that would otherwise fire — and
   the simpler `echo a^b` resolves to `echo ab`. The same rule landed in the
   batch reader's `bat_expand`, so a script writes a real percent with `^%` too.
   Typing `^` rides the QMP `shift-6` chord (the kernel maps scancode `0x07` +
   shift to `^`), the identical proven path that delivers `%` via `shift-5`.
   The honest scope: this is the single-caret rule only — cmd's doubled caret
   inside batch files, and its interaction with the quoting rules, are not
   reproduced; `IF`/`FOR`/`GOTO`/`CALL`/`ERRORLEVEL`, redirection/pipes and
   `CD`/`MKDIR`/`MOVE` remain future rungs (`MOVE` landed in v0.1.42).

44. **the boot test now waits for the guest instead of guessing a clock (v0.1.41)**.
   Not a feature but a fix, and it had earned its place: twice the CI had failed
   on a marker that a rerun instantly found — `UEFI log missing: [exit] code 9
   pid` on the v0.1.23 tag build, the same line gone on the v0.1.40 push. The
   cause was never in WindClone. The boot checks ran QEMU under a fixed wall
   (`timeout 90s`), let it SIGTERM the guest, then grepped the serial file — so
   correctness depended on one machine's speed: a contended runner, OVMF burning
   many seconds in POST, and an image a few KiB bigger could leave the guest
   mid-demo when the wall expired, truncating the later lines (a hard kill can
   also drop QEMU's buffered serial tail). Now the kernel says, in its own voice,
   when the synchronous startup demo is finished — `boot: startup demo complete` —
   and the harness waits for that positive line (and the last interactive marker)
   before closing the session through the QEMU monitor so the file is flushed. The
   wall-clock `timeout` survives only as a generous hang guard, never the
   completion signal: a slow runner just waits longer, it cannot lose the tail —
   and on a healthy boot the check finishes in seconds instead of the full 90.

45. **`MOVE` is now a shell verb, and it is not `REN` (v0.1.42)**. cmd's other
   file verb, and the one that needed its own reasoning: `ren` refuses when the
   destination name is already taken (`WC_EEXIST`), while Windows `move` writes
   over it. So `cmd_move` attempts the rename whole first — that is what lets a
   *refused* move promise the source never moved — and only when the attempt
   proves the destination is occupied does it delete that file and retry onto the
   freed name, saying `shell: moved A -> B (replaced existing)`. The store's own
   arithmetic is the proof, not the log line: the `move` scenario copies two real
   files in, moves one onto a free name (the entry count holds), then moves the
   other onto the taken one and requires the count to drop by exactly one — the
   file in the way is really gone, not shadowed. cmd scripts lean on `/Y` to
   suppress the confirmation prompt, and a switch read as the source name would
   break every script that passes it, so `/Y` (in any case) is parsed and skipped;
   there is no prompt here, so the overwrite is simply always the behaviour. The
   refusals stay in their own words — `no such file`, and `the archive is
   read-only` for a `/bin/...` source, because the initrd is read-only by
   contract. The honest scope: this is single-file move over the writable store
   only — no wildcards, no directory trees (this store has flat names), no `/-`
   or `/|` prompt variants, and `CD`/`MKDIR` remain future rungs.
46. **`FC <A> <B>` — cmd's File Compare as a real program (v0.1.43)**. `fc`
   completes the family of file-layer verbs: like `copy` it reaches both halves
   (the read-only initrd archive and the writable store), but its output is a
   *verdict* — the exit code itself answers whether the files are identical (0),
   different (1), or unreadable / too big (2). The test's Python harness computes
   FNV-1a over the known bytes and asserts the program's digest matches, then
   checks the precise byte offset and line number where two equal-length files
   first disagree. The single-letter test ("gam" vs "gan" at byte 25 line 1) and
   the two-line script test ("two" vs "rwo" at byte 16 line 2) pin the location
   logic against the shell's 61-character input buffer and the kernel's
   `USER_ARG_MAX = 16` cap, both of which silently truncate a longer command and
   make files identical when the differing word falls past the cut. The size
   mismatch test wraps a proper-prefix pair: a one-line "save write" file against
   a two-line "save script" file whose first line is identical, so the first
   difference is reported at the byte where the shorter file simply stopped.
   Refusal branches: a path nobody wrote, a file past `FC_MAX` (4096 bytes), and
   a one-argument command line. Each prints its reason in one line and exits 2 —
   `fc` is the first userland program whose exit code *is* the answer.
47. **`FIND [/I] [/N] [/V] <CH> <F>` — cmd's string search (v0.1.44)**. `find`
   is the quieter half of the file-layer family: `fc` asks whether two files
   agree, `find` asks whether a line is in there at all. It reads each named
   file through the same VFS open() — archive (`find int /src/hello.c`) and
   store (`find two /tmp/fnd.bat`) alike — prints every line that carries the
   text, and its exit code says whether any line did (0 found, 1 none, 2
   refused). The cmd switches are honoured: `/I` folds ASCII case (the
   specimen's lowercase `answer` on one line becomes two once `#define ANSWER`
   joins the set), `/N` prefixes each hit with its line number, and `/V` prints
   the lines that *lack* the text. The count is never trusted from the program:
   the harness splits the specimen's own bytes in Python and asserts the guest's
   `find: N matches` answers to that number, and the `/N` line number is
   computed the same way. A refusal — a file nobody wrote, one past `FIND_MAX`
   (the 8.4 KiB `/bin/hello` ELF), a command line without a file — stops the
   whole run with exit 2 rather than skipping a file, because "not found" over a
   file that was never read would be a lie. Like `fc`, a flag is exactly `/` plus
   one letter, so a path is never mistaken for a switch and dropped.
48. **`SORT [/R] <F>` — cmd's File Sort as a real program (v0.1.45)**. `sort`
   completes the read-only file verbs: `fc` compares, `find` searches, `sort`
   arranges. It reads a file through the same VFS open() the copier, comparator
   and searcher use, splits it into lines, and prints them in byte order — with
   `/R` reading the same result backwards. The claim is an *order*, so the test
   never trusts the program: the harness sorts the exact lines in Python and
   chains the assertions so the guest must print them in that sequence (apple,
   banana, cherry, date — and the reverse). Two comparator branches are pinned:
   differing early, and the prefix rule (when one line is a prefix of another the
   shorter comes first, so `ab` precedes `abc`). A second ceiling, `SORT_LINES`
   (32), bounds the reorder independently of the byte cap, because the O(n²) sort
   needs one index slot per line — the 55-line specimen source is refused with its
   line count, never half-sorted. Refusals all exit 2: too many lines, a
   `SORT_MAX`-exceeding ELF, an unopenable name, and a command line with no file.
   The ordering is a plain byte compare rather than cmd's locale collation, which
   a libc-less kernel cannot honour honestly for every byte; the harness applies
   the same rule, so the agreement is arithmetic and not a sentence.

49. **`CERTUTIL -HASHFILE <F>` — cmd's hash tool, the digest cross-checked
   (v0.1.46)**. `fc`, `find` and `sort` all read a file and answer a question
   about its *contents*; the third question a person asks of a downloaded file
   is one no line-comparison can answer honestly — *is this the exact file the
   author published?* Windows answers it with `certutil -hashfile`, the same
   64-hex-digit SHA-256 the release page prints, computed over the bytes on
   disk. This is that verb, streaming: it folds a 64-byte block at a time into
   a 32-byte chaining value, so it never holds the file and digests any size the
   store can open. A wrong SHA-256 still prints 64 plausible digits, so the test
   brings its own oracle — the harness runs Python's `hashlib` over the exact
   bytes `save` wrote *and* over the archive specimen (`/src/hello.c`, 1874
   bytes, 29 whole blocks plus a tail, which exercises the block-chaining across
   many `read()` calls), and the guest's digest line has to match digit for
   digit. Only `sha256` exists here; any other algorithm word is refused rather
   than silently hashed. Refusals all exit 2: a broken switch, no file, a
   relative path, an unopenable name, and an unsupported algorithm. It is the
   same `certutil` you reach for to verify this project's own ISO, turned back
   into a program the ISO ships.

50. **`WHERE <NOM>` — cmd's finder, the path proven actionable (v0.1.47)**.
   The shell resolves a typed word to `/bin/<name>` silently, so "what file
   answers this name?" had never had an answer. cmd gives it with `where`: the
   full path of every match, printed raw — those lines are meant to be fed to
   the next command, not admired. This store has one scope, /bin, so the search
   is honest rather than simplified: it walks the archive through the same
   `getdirent` syscall the start menu enumerates on every click, matches the
   name exactly and case-insensitively (as cmd's file matching has always done),
   and prints the path in the form `open()` takes. The claim is structural, so
   the test's oracle is the build system itself: the harness reads `USER_BINS`
   out of the Makefile and requires the live guest to find *every* program by
   name. Then two programs close the loop: `where` finds itself, and `certutil`
   is handed that self-same printed path and digests it — a decorative path
   would be refused by the hasher. An unknown name is reported, not guessed
   (`INFO: Could not find files for the given pattern(s).`, exit 1, exactly
   where.exe's answer), a hit among misses still wins (exit 0), and the refusals
   exit 2: no criteria, a switch this one-scope store refuses to fake, and a
   path handed to a tool that searches names.
51. **`DATE` — cmd's clock, answered by the CMOS chip through the 15th syscall
   (v0.1.48)**. The taskbar tray has shown the time since the RTC driver landed,
   but the tray shows and a program asks. `date /t` prints cmd's own en-US
   answer — `The current date is: Fri 08/21/2026` — straight from the hardware
   chip through `SYS_RTC`, the fifteenth numbered syscall, the first new border
   crossing since getdirent. The chip stores two digits and the kernel driver
   refuses to guess the century, so this program declares the POSIX rule
   (00..69 is 20xx) and the test pins it by arithmetic: the harness re-computes
   the weekday with Python's own calendar over the seeded CMOS date and demands
   digit-for-digit agreement — a wrong century is a wrong weekday and cannot
   hide. The interactive form is cmd's shape too: bare `date` prompts
   `Enter the new date (mm-dd-yy):`, an empty Enter changes nothing and exits 0.
   Typing a date is where the copy stops honest — writing CMOS is ring-0 work
   ring-3 has no ports for — so the input is echoed back and refused with exit 1
   rather than silently dropped, and an unknown switch earns cmd's builtin
   answer: `Invalid parameter - x`.
52. **`TIME` — cmd's clock question, and the answer proved LIVE (v0.1.49)**.
   `date`'s twin on the same syscall, with cmd's two shapes: `time /t` answers
   the short form and stops, bare `time` answers the long form and then prompts
   `Enter the new time:`. The interesting claim is not the format, it is that
   the digits are moving. The boot log already holds the chip's own decoded
   instant (`rtc: hardware clock 05:37:16`) and the guest's uptime, so the test
   requires the program's answer to sit inside that window — never earlier than
   the seed, never later than the seed plus the seconds this machine has been up.
   A program replaying the boot line fails the upper bound; a clock running fast
   fails it too. What is deliberately *missing* is cmd's fractional hundredths:
   a real cmd prints `23:17:18.57` because Windows keeps time far finer than the
   CMOS chip, and this clock is the chip — so the field is absent rather than
   padded with a fabricated `.00`. Setting the time stays ring-0 business: the
   typed input is echoed back and refused with exit 1 (which also proves a
   shifted `:` reaches the guest, since the colons in the log came from the
   scancode the kernel decoded), and a switch that is not `/t` is
   `Invalid parameter - x`.
53. **`%DATE%` and `%TIME%` — the two variables cmd's clock writes itself
   (v0.1.50)**. Every other variable is stored and then read; these two are
   produced at the moment the shell asks, which is why a script that prints
   `%TIME%` twice gets two different answers. The kernel's RTC driver grew two
   formatters (`rtc_fmt_date`, `rtc_fmt_time`) and the shell's two `%NAME%`
   expanders — the batch reader's and the prompt's — now consult the clock before
   the environment, so `%date%`, `%Date%` and `%DATE%` fold to one dynamic name
   and `SET DATE=nonsense` cannot overrule the chip, exactly as on a real cmd.
   Nothing new runs and no row is added to the Start menu: this is the shell
   answering, on both paths a line can arrive on. The test is where the two halves
   of the claim get pinned. The date is demanded digit-for-digit (seeded CMOS,
   weekday recomputed with Python's calendar) and then compared to what `/bin/date`
   prints for the same instant — a second copy of the century rule and the weekday
   arithmetic exists in the kernel now, and requiring the two strings to agree is
   what makes that duplication safe rather than latent. The time is only bounded
   (seed ≤ answer ≤ seed + uptime), because a "dynamic" variable that never
   changed would be a stored copy wearing the name of a clock. And because a typed
   reference now always expands, cmd's caret is load-bearing: writing a script
   that contains `%time%` means typing `^%time%`, and the byte count the writer
   reports is the proof the escape landed.
54. **`%VAR:~offset,length` — cmd's derived variables, and the clock cut with
   them (v0.1.51)**. A stored value is not the end of the story: a real `.bat`
   trims it, and the two trims people write most are `%DATE:~0,3%` for the
   weekday and `%TIME:~0,5%` to drop the seconds. So the reference grammar grew
   the substring tail, and it sits in front of everything a name resolves to —
   dynamic names included, which is what makes the feature useful rather than
   decorative. All four shapes cmd documents work: offset only, offset and
   length, a negative offset counting back from the end (`%V:~-3%` is the last
   three characters) and a negative length counting back from where the offset
   started. An offset past the end is an empty answer, not an error, because that
   is what cmd prints. An operand that is *not* a number is a different matter:
   the reference is left alone, which at the prompt means the person sees
   `%pv:~xy%` back rather than a silently emptied line, and inside a script it
   means the same drop an undefined name gets. A colon with no tilde after it
   stays part of the name, since cmd reads `%A:B%` as a variable called `A:B`.
   One implementation detail is worth naming: both halves of the grammar needed a
   keystroke no test had ever typed, `,` and `~`, and the kernel already decoded
   both — the gap was in the harness, not in the OS.
55. **`%ERRORLEVEL%` — the code the last program came back with (v0.1.52)**. The
   third variable cmd writes on the user's behalf, and the one a script actually
   branches on. It is not stored: the shell remembers the exit code of the last
   program it waited for, so `sort /tmp/ghost` leaves 2, and a command that never
   became a process leaves 9009 — the number cmd prints for "is not recognized as
   an internal or external command". The reaper in the scheduler hands the code up
   the moment it logs it, so a program that exits on its own without being waited
   for still counts. It is dynamic in exactly the way the clock is, which means
   `SET ERRORLEVEL=7` is accepted and then ignored, and it slices like anything
   else, so `%ERRORLEVEL:~1,3%` is `009`. Two honest limits. Built-ins would leave
   the level alone, and this shell has no built-in `echo`: the reader is a real
   program that comes back with 0, which is precisely what cmd does after an
   external command — so `echo %ERRORLEVEL%` prints the level and then takes it to
   0, and a test has to wait for that reader before establishing the next number.
   And the level is a number, not a name: `dir` and the other shell verbs have no
   exit code to report, so they do not move it.
56. **`IF <cond> <cmd>` — the branch, in a typed line and in a script (v0.1.53)**.
   Until now a `.bat` could only run its lines in order. This is the first line
   that decides, and it carries cmd's three conditions in the order cmd reads
   them: `IF a == b`, `IF EXIST path`, and `IF ERRORLEVEL n` — where the third
   means *at least* n and not equal to n, because that is how a script asks "did
   something just fail". `/I` folds the case of a text compare, `NOT` turns the
   answer around, and they compose in cmd's order. The condition is evaluated
   after `@` and after `%expansion%`, so `if %x% == hello` compares values and not
   names — the row the shell writes for the line says `if hello == hello`, and that
   is the whole reason `IF` landed after the two variable releases and not before
   them. On a yes the line is rewritten to its own tail, so what the branch chose
   goes back through the same dispatcher a typed line would have used: `set`,
   `type`, every program, and the script's own command count all see one ordinary
   command. A condition that is not a condition (`if hello echo x`, no operator) is
   refused in the transcript and on the screen rather than guessed at, because a
   shell that infers what a broken line meant cannot be trusted with a correct one.
   `ELSE` was left out of that release on purpose: it only means something after a
   statement that has already branched, and it landed one rung later, in v0.1.54.
   The test's hard half is proving a *no*. Nothing happening leaves no row on a
   serial port, so every step closes on a barrier command and asserts a count of
   program starts across it — one extra for a branch that ran, none for one that
   did not — which is the only thing that separates a false condition from a
   refusal that quietly executed. `== HELLO` false against `/I == HELLO` true on
   operands that differ in exactly one token pins the case rule, `ERRORLEVEL 1`
   true against `ERRORLEVEL 9999` false on the same 9009 pins the "at least" rule,
   and the script path reports one command run for a file that holds two branch
   lines.
57. **`IF <cond> <then> ELSE <else>` — the other half of the branch (v0.1.54)**.
   A branch that can only say *yes* is half a branch: every real script asks what to
   do when the condition fails. So `ELSE` came to `do_if`, on the typed line and on
   the script line alike, and it works the way cmd's does rather than the way a
   first guess would make it. Three rules carry that. The keyword is read as a
   **word**, a whole token with non-space text after it, which is why
   `if %x% == hello echo else` prints the word `else` instead of branching to an
   empty command — a parser matching letters rather than words cuts that line in
   half. The line is **split whether or not this condition takes the second
   command**, because one line has to mean the same thing on a true day and on a
   false one; a parser that only looked for `ELSE` when it was about to run
   something would read a script differently depending on the answer, and that is
   the bug that shows up solely in the case nobody was testing. And the keyword is
   **case-folded**, so `ELSE`, `else` and `Else` are one keyword, as `is_word` has
   always made cmd's keywords. On a false branch the chosen command is copied into
   the line and the branch reports `IF_YES`, so both call sites dispatch it through
   the same path a typed command would have used and a script still counts exactly
   **one** command run for an `IF…ELSE` line — the branch that was taken is the
   command, the one that was not is a row in the log rather than a start in the
   count. The transcript grew one row, `shell: <who> else '<cmd>'`, written only
   when the second command is the one that actually runs: it is the single thing
   that says *which* of the two commands a line executed, because `echo y` and
   `echo n` both come back 0 and both print a launch row that looks identical. The
   test proves the negative half by count the way v0.1.53 did — a true branch with
   an `ELSE` sitting on its line must start exactly one program and write no else
   row anywhere — and proves `NOT`, `EXIST` and `ERRORLEVEL` each take an `ELSE` in
   their own turn. What is still not here: cmd's block form, `( … ) ELSE ( … )` over
   several lines, which needs a parser that can hold a line break, and the rest of
   the grammar — `DEFINED`, redirection, pipes, labels. (`FOR` landed one rung
   later, in v0.1.55; labels and `GOTO` the rung after that, in v0.1.56.)
58. **`FOR %I IN (…) DO <cmd>` — the loop, at the prompt and in a script
   (v0.1.55)**. The last control structure a batch file needs before it can do
   real work is the one that repeats. `FOR %I IN (a b c) DO echo %I` runs the
   command once per item with the loop variable replaced. A typed line spells it
   `%I`; a script spells it `%%I`, as cmd requires. Two spellings and one parser,
   because the batch reader folds `%%` to `%` while it expands — cmd's own escape
   rule, and also the fix for a real bug: with two `%%I` on one line, the
   reference scanner read the first percent of one and the first percent of the
   next as a single empty reference and mangled both, so the loop would have been
   handed a line nobody wrote. The substitution accepts both spellings and
   refuses to match when the letter is followed by a name character, which keeps
   `%item%` a variable reference instead of turning it into a loop variable in the
   middle of a word.

   The body is not interpreted by the loop. Each iteration's line goes back
   through the same dispatcher a typed or scripted command uses (`prompt_run()` /
   `batch_run()`), so `FOR %i IN (a) DO IF EXIST /bin/ls echo %i` branches through
   the IF path that already existed, `ECHO OFF`/`SET` behave as built-ins inside a
   scripted loop, and a `/bin` program is a real process with the shell as its
   parent and the loop's item in its arguments. Nesting is refused for the same
   reason `bat` inside `bat` is: one line has one loop, and the refusal is a
   transcript row instead of a parser that recurses until the kernel stack ends.

   The transcript is the proof. Every iteration writes `shell: <who> for <n>
   '<item>' -> '<command>'`, so the item and the command *after* substitution are
   both in the log — `echo beta` cannot have come from a loop that re-ran the same
   line — and the summary `shell: <who> for ran N commands` says how many turns
   the list produced. An empty list is an answer (zero turns, zero programs), and
   every malformed line is refused by name: a variable that is not one letter, a
   missing `IN`/`DO`/item list, `/L`, `/R`, `/F` and `/D` (each is a different
   command, not a switch to guess at), more than eight items, an item longer than
   15 characters, or a body that does not fit once the item is pasted in. The two
   counts stay honest and separate: the per-loop summary counts turns, while
   `batch ran N commands` still counts programs started, so a loop over `set`
   reports turns without inflating the number the release before it defined.

   The test types both paths. On the prompt it requires the two rows, the two
   launches, the `IF`-inside-`FOR` branch and the four refusals; in a script it
   writes `%%i` through `/bin/save`, requires the file on disk to keep that
   spelling, the exec row to show the folded `%i`, one program per item, and
   `batch ran 2 commands`. Honest scope: no `>`/`|`, no multi-line blocks, and
   none of `FOR`'s `/L`, `/R`, `/F` or `/D` forms yet. (Labels and `GOTO` landed
   one rung later, in v0.1.56.)
59. **`GOTO` and labels — making a script go back (v0.1.56)**. A loop over a
   literal list is repetition a person had to enumerate; `GOTO` is repetition
   the script decides. A line whose first non-blank character is `:` defines a
   label (`:retry`, and cmd's `::retry` spelling too); `GOTO retry` moves the
   reader to the first line with that label, case-insensitively, and everything
   between is skipped rather than executed. `GOTO :EOF` ends the script, which
   is cmd's way of saying "return". The label name is compared before `%VAR%`
   expansion — a label is text a person wrote, not a value — while the `GOTO`
   line itself is expanded like any other command, so `GOTO %TARGET%` picks the
   label the variable holds.

   The reader owns the jump, so the mechanics are honest: a label is a line the
   dispatcher never sees, it is not echoed, and it does not spend the
   sixteen-command budget; a `GOTO` is steering, so it does not spend that
   budget either. What bounds it is a second counter: `BAT_MAX_JUMPS` (32). That
   split is what makes `:spin` / `goto spin` end with `shell: batch goto stopped
   after 32 jumps` instead of either hanging the CPU or reporting a misleading
   "script too long". Every jump writes `shell: batch goto '<LABEL>' -> line N`,
   and every label reached writes `shell: batch label '<LABEL>'`, so the
   transcript shows the jump and its destination rather than leaving the reader
   to infer them from which output appeared. The two existing counts stay
   honest: `batch ran N commands` still counts programs, and a jump script that
   starts none reports zero.

   Refusals are named, because half-working control flow is worse than a
   refusal: a missing or unknown label stops the script and sets errorlevel 1
   with the label in the message; the jump cap is its own message; `GOTO` must
   stand alone on its line, so one carried by an `IF` branch or a `FOR` body is
   refused (`GOTO DOIT ETRE SEUL SUR SA LIGNE.`) instead of half-running; and a
   typed `goto` at the prompt is refused by name, since there is no script to
   jump in.

   The test writes four scripts through `/bin/save`: a forward jump past a line
   that must not run, an unknown label that must stop before the next line, a
   self-jump that must hit the 32-jump guard, and `goto :eof`; a fifth carries
   `GOTO` in an `IF` branch and must be refused. It checks the prompt refusal and
   then runs a real program to prove the reader returned. Honest scope: no
   `>`/`|`, no `CALL`, and no jump into the middle of a `FOR` body.
60. **A boot that does not burn KVM's exits (v0.1.57)**. The same ISO that
   finishes in ~7 s under TCG took 61 s under KVM, and the cause was two init
   waits written as "read the register until it changes". `e1000_init()`'s
   link-reset wait allowed 5,000,000 MMIO reads; `keyboard_init()`'s drain
   called `kb_read()` until the full 1,000,000-poll budget was spent — the
   first burned 58 s, the second 33 s once the first was fixed. Each MMIO read
   and each `io_wait()` (`outb 0x80`) is a VM exit, so the cost was the poll
   count, not the hardware.

   Both are bounded now, and the bounds are stated where they live: 1,000
   link-reset polls separated by a CPU-only `pause` (a card that never clears
   the bit is not an error — QEMU's model leaves it set, and the TX probe below
   is the proof the card is alive — so initialisation continues), and a
   10,000-poll cap
   for the 8042, where draining uses a one-look `kb_try_read()` so the reader
   never waits for a byte that is not there. The fix is a wait, not a
   capability: the keyboard still passes the injected `sendkey` proof and the
   NIC its TX-probe writeback. Measured twice under nested KVM with QEMU
   10.1.5 (`-cpu host`, 512 MiB, BIOS): 61.0 s → 5.6 s and 5.8 s; TCG stayed
   at ~7 s. The CI pin to `ubuntu-24.04` is untouched, and Ubuntu 26.04 is not
   claimed fixed.
61. **A wallpaper that moves (v0.1.58)**. The cached bloom used to be a still
   picture: every frame copied the same pixels, which is cheap but also the
   reason the desktop only came alive when the pointer did. It now drifts
   sideways at 5 px/s, on the PIT's own 100 Hz clock (`timer_ticks() / 20`),
   integer-only because ring 0 has no FPU state saved. The cached surface is
   drawn shifted in two clipped pieces — the tail from the drift offset to the
   end, then the pixels that fell off the left edge on the right — through a new
   `gfx_blit_surface_rect()` that copies a source rectangle instead of a whole
   surface. A phase that differs from the last painted one is a structural
   frame, because the whole picture moved; there is no smaller damage box that
   would be correct. The idle loop asks `desktop_wants_frame()` so `hlt` wakes
   at the next tick and the background moves with no input at all.

   The moving frames are labelled `[ambient]` on the serial line, and that
   label is load-bearing: the damage tests exist to say "this click repainted
   this box", and a background frame arriving at the wrong moment would be
   credited to the click. The helpers that measure interaction damage exclude
   ambient flips; the motion test is the one that reads them. The proof is not a
   log line claiming animation: the scenario takes two emulator screendumps a
   moment apart and fails if their bytes are identical, requires two distinct
   phase numbers, and then types a command to show the idle loop still serves
   input while the picture keeps drifting. Honest scope: wallpaper drift only —
   window and menu transitions followed one rung later, in v0.1.59 — and with
   no cached surface (the heap said no) the gradient fallback stays still,
   because a wash has nothing to move.
62. **Window and menu transitions (v0.1.59)**. The clock the wallpaper gave the
   desktop has a second customer: a program window slides up into place over
   180 ms and the start menu slides in from the left over 120 ms, both started
   from `timer_ticks()` and advanced by the idle loop through
   `desktop_wants_frame()`, so neither needs a timer callback or a mouse packet
   of its own. Progress is 32 integer steps eased out — the first ticks cover
   most of the 26 px of travel and the last few settle — which is what makes a
   fifth of a second read as arrival instead of a jump cut into frames.

   Only the painting moves. The window's stored rect, hit-testing, dragging,
   snapping and the taskbar keep using the final geometry, so a click during a
   transition lands where the window is going to be rather than where it
   happens to be drawn; the paint loop copies the window, offsets the copy's
   `y`, and leaves `wins[]` untouched. The menu is the same idea on `x`: its
   rows are hit-tested at the settled position while    the panel itself slides
   from `MENU_X - 26` to `MENU_X`, clipped by the screen. A transition is a
   structural frame (the damaged box is the whole visible motion), and its
   frames are labelled `[anim]` exactly like the wallpaper's `[ambient]` ones,
   so the damage tests keep measuring only what their click caused. Motion is
   never merged into an event frame: when a click or a program's output needs
   the frame, the drift or slide is frozen and painted on the next idle tick,
   so a whole-screen motion frame can never be mistaken for a program
   repainting the desktop — the `progdamage` failure the CI caught.

   Motion frames exposed an input bug the old event-driven loop had hidden: a
   short click whose press and release both arrive between two frames used to
   vanish, because the compositor inferred a press from the live button state.
   The mouse IRQ now latches the press edge and the next frame consumes it, so
   a click cannot be lost however long a frame takes — the `start` scenario that
   failed once under the full suite is the regression this closes.

   The proof is split by what each instrument can see. Serial rows carry
   `wm: anim menu start tick N` / `done tick M` and the same pair for a program
   window, with `M > N`, plus an `[anim]` flip between them — that is the
   claim that the motion ran and was painted. A screendump takes ~1.5 s while
   the transitions last 120-180 ms, so it cannot be timed inside one; the three
   dumps (desktop, settled menu, opened window) must differ, which is the
   visual record. Honest scope: the menu closes instantly and windows still
   appear from the launch path rather than growing from an icon; minimise,
   maximise and close have no transition yet.

63. **`>` and `>>` — a command's output into a file (v0.1.60)**. cmd's
   redirection, scoped to one operator at the end of a line: `CMD > PATH`
   creates or truncates a file in the writable store, `CMD >> PATH` appends.
   It runs at the prompt and inside a batch line, and it covers both kinds of
   command. A built-in (`dir`, `set`, `type`…) has its `put_line()` text written
   into the file instead of the terminal; a `/bin` program has the descriptor
   handed to its slot, and `console_router()` writes every `write(1)` byte there
   instead of into a window — while the serial port still receives the bytes,
   so CI can see the program really ran. No window is opened for a redirected
   program, and its slot closes the descriptor when the process is reaped.

   The descriptor number is in both rows (`redirect … fd N`, `redirect closed fd
   N`), which is what lets the test prove the eight-slot VFS table is not
   leaking: nine open-close cycles all land on fd 3 and every one is returned.
   `>>` is implemented by reading the file to its end, because this VFS has no
   `O_APPEND` — one small read moves the descriptor's own offset there.

   Refusals are named rather than guessed at: a missing path, an empty command,
   a path with a space, two redirects on one line, and an archive target
   (`/bin/hello` is read-only and answers `EPERM`). The test then reads the file
   back with `type`, which prints its bytes to the transcript: 6 bytes for
   `echo hello`, 12 after an append, 5 and no old word after a second `>`,
   `dir`'s listing naming `SRC/HELLO.C`, and a real ring-3 `hello` whose
   `hello from ring 3` line comes out of the file.

   Honest scope: suffix-only, one redirect per line, no `2>` (the pipe arrived
   in v0.1.61 and `<` in v0.1.63, below), and no mid-line operator. Refusals share stdout, so with a redirect active an error
   message lands in the file too until stderr is a separate stream. The batch
   path is implemented and shares the parser, but a script cannot yet carry a
   literal `>`: `save` would be redirected by the same prompt parser, and there
   is no caret escape that survives to the file — the suite proves the prompt
   path.

64. **`|` — a pipeline, and an stdin a program can read (v0.1.61)**. `dir |
   find HELLO.C` runs `dir`, keeps every byte it would have printed, and hands
   those bytes to `find` as its standard input. The parser has the redirect's
   shape: at most three stages, each one a plain command, and every refusal
   named — an empty stage on either side of the operator, or a fourth command.

   Two 4 KiB buffers in the kernel take turns, so stage 2 reads what stage 1
   captured while writing its own result into the other; a stage that produces
   more than 4 KiB is truncated *and says so*, because a silently shortened
   tail is a pipeline lying about what the next command was given. A built-in
   producer (`type`, `dir`, `help`) reaches the capture through `put_line()`;
   a `/bin` program's `write(1)` bytes reach it through `console_router()`.
   Both are exercised, because they are different code.

   The consumer really reads fd 0. `read(0)` used to have exactly one source —
   the keyboard, blocking until a key arrived — so the sixteenth syscall,
   `stdin_kind(16)`, answers the question a program actually has: is fd 0 a
   pipe? `find`, `sort` and `cat` read the stream when they are given no file
   (or `-`), which is cmd's spelling, and each refuses with a usage line when
   the answer is "the keyboard" — a keyboard with no end-of-file would
   otherwise leave the program asleep forever. The evidence is a specimen this
   very test writes (`save script p1 alpha nl beta nl gamma nl beta`, 22
   bytes): the pipe must carry exactly 22, `find beta` must print the two lines
   and `2 matches`, `find /n` must number them 2 and 4, `sort` must print all
   four in Python's byte order, and `cat -` must reproduce the file's bytes
   unchanged after the stage line.

   Three stages work, and a redirect on the tail still means what it says:
   `type /tmp/p1.bat | find beta | sort > /tmp/p3` filters, orders and writes,
   and the test reads the file back with `type` and compares the order it finds
   with the one it computed. The prompt is unchanged for everything that is
   not a pipeline, which the same scenario checks at the end.

   Honest scope: the stages are **sequenced**, not concurrent — one CPU under a
   cooperative scheduler means stage N+1 starts only after stage N has
   returned, so the desktop holds still for the duration and a producer that
   never ends cannot be paired with a consumer. That is a data dependency, not
   a shortcut: the consumer sees the producer's complete output and no byte is
   ever half-written. There is no `2>`, no `||`/`&&`, no pipe inside a quoted
   string, and no streaming of more than 4 KiB per stage (`<` is v0.1.63,
   below).

65. **Arrow keys on the wire — a caret that moves (v0.1.62)**. An arrow key has
   no byte of its own in the PS/2 set-1 stream: it arrives as `E0` followed by a
   second make code, and until this release the decoder swallowed both, which is
   why the roadmap kept saying "the arrow keys are not on the wire". They are
   now, spelled the way a terminal has spelled them since the VT100 — `ESC [ A`
   Up, `ESC [ B` Down, `ESC [ C` Right, `ESC [ D` Left, `ESC [ H`/`F` for Home
   and End, and `ESC [ 3 ~`/`5 ~`/`6 ~` for Delete, Page Up and Page Down. A
   release byte (`E0` plus the make code with `0x80` set) is dropped, because
   letting go of a key is not a second press and one arrow must move one cell.

   The spelling is not decoration: those are ordinary bytes on the same ring a
   letter travels, so the prompt and a ring-3 program read them through the
   `read()` they already had and no second input channel was invented. The price
   is that whoever consumes them must notice the `ESC` — both the shell and
   `/bin/note` keep a small state machine, and both survive a sequence split
   across two IRQs.

   At the prompt `input_len` stopped being the caret. Typing inserts *at* a
   moving `input_pos` and pushes the tail right, Backspace deletes before it,
   Delete deletes under it, Home and End jump to the ends, and the block cursor
   is painted between the two halves of the line instead of always at the end.
   Up and Down walk an eight-line history, and Down past the newest brings back
   the half-typed line that the first Up stashed. Every motion writes
   `shell: caret <pos>/<len>` (or `shell: history <n>/<total>`), which is what
   tells a moved caret apart from a sequence that was silently eaten.

   In `/bin/note` the sequences map to the motion codes the Ctrl letters already
   carried, so the editor gained a second spelling of the behaviour it had rather
   than a second behaviour: arrows move the caret, Home/End are the line's ends,
   Delete removes under it. The evidence is the effect, not the keystroke: type
   `echo AB`, press Left once and type `X`, and the program prints `AXB`; press
   Up and Enter and that same output appears once more; `echo deletX`, Left,
   Delete prints `delet` (Backspace would have printed `deletX`); `echo delta`,
   Home, `echo `, End, `!` prints `echo delta!`. The editor half is a digest:
   `abc`, Left, `X`, Ctrl+S must produce the FNV-1a of exactly `abXc`, computed
   in Python, and a second program reading `/tmp/nav.txt` back must find those
   four bytes after the editor that wrote them has exited.

   Honest scope: only the keys listed above — no Insert, no Shift+arrows
   selection, no Ctrl+arrows word motion, no Alt+F4/Ctrl+C as commands; the
   prompt still holds 61 keystrokes and eight history lines, and Page Up/Down are
   consumed and ignored rather than paging the terminal.

66. **`<` — a file where the keyboard would be (v0.1.63)**. `sort < /tmp/a` runs
   sort with the file's bytes as fd 0, exactly as `type /tmp/a | sort` would
   have handed them over, and `sort < in > out` points both ends at once: `<` is
   taken out first, its word removed, and the `>` left for the redirect parser
   that follows. The implementation is the pipe's, deliberately: the file is
   read whole at parse time into one 4 KiB kernel buffer, and the program's
   `read(0)` is served out of it until it is empty. Nothing new crosses the
   ABI — a program that can read a pipe can read a redirected file, because to
   the program the two are the same thing: bytes on fd 0 that end.

   Two details are the whole difficulty. **The end of the file must still be a
   binding**: at EOF `read(0)` has to answer 0, and a check written as "are
   there bytes left" would fall through to the keyboard and put the program to
   sleep waiting for a key it cannot end — which is exactly what the first
   version did, and why `std_in_open` exists separately from the byte count, so
   that an empty file reads EOF immediately. **And the program runs
   asynchronously**: since v0.1.14 a prompt launch returns while the process is
   still about to work, so a buffer cleared at the end of the line hands sort an
   empty stdin. The buffer is therefore owned by the pid it was opened for —
   only that process reads it, a second `<` while it is alive is refused by
   name, and `shell_program_pump()` releases it when the owner dies.

   The evidence is Python's reading of a specimen the test writes: `sort`
   prints the four lines in byte order, `find /n beta` numbers the hits 2 and 4,
   `cat` reproduces the 22 bytes exactly once, and `sort < in > out` leaves a
   file that `type` reads back in the same order. Refused by name: a missing
   file, a missing path, two inputs, `<<`, and a `<` after a pipe (where the
   stage already has an input).

   Honest scope: one input per line, the path is one word (no quoting, so no
   spaces), 4 KiB per file with an announced truncation, and a second `<` while
   a program still owns the first is refused rather than queued.

67. **`2>` and `2>&1` — two streams at last (v0.1.64)**. Until this release the
   kernel had one sink: `vfs_write()` sent fd 1 and fd 2 to the same place, and
   the shell could only refuse `2>` by name. Now the descriptor travels with
   the bytes (`vfs_sink_fn` takes the `fd`), the router sends fd 2 to its own
   file when one was opened, and `cmd > out 2> err` points the two ends at
   different files while `cmd > out 2>&1` merges them into one. Both operators
   may appear on one line in either order, parsed by the same word-based
   stripper that handles `<`: each step removes one operator and its word and
   leaves the rest for the next step, so `sort < in > out 2> err` is three
   redirections and one command.

   Three details decide whether the two streams are real or decoration.
   **Without the merge, stderr must stay out of stdout's file**: `cat nope >
   out` leaves the error on screen and `out` at zero bytes, and that — not the
   presence of a `2>` row in the log — is the property a one-sink shell cannot
   have. **`2>&1` is a flag, not a second descriptor**: the slot records
   `err_to_out` and the router lets fd 2 fall through the stdout path, so one
   close at reap covers both and a merged error lands wherever stdout went
   (a file, a pipe capture, or a window). **A stderr file belongs to the slot
   and closes on its own**: a program with only `2>` keeps its window, so the
   pump gives the error descriptor back separately and logs the pid, the code
   and the bytes that actually reached the file — a separate counter from the
   painted bytes, because with stderr in a file the two numbers differ.

   `cat` is the first program to write its whole error line to fd 2 (name and
   text on the same stream, so a redirect cannot save half a message). The
   evidence is Python's length of that message compared against the kernel's
   own byte rows and against `type /tmp/err.txt`: 32 bytes for `[cat] cannot
   open /tmp/nope.txt`, the same 32 through `2>&1` into stdout's file, and zero
   in the file when the merge is absent. `2>>` is refused by name (this VFS has
   no append), as are two stderr operators on one line and a missing path.

68. **CALL, DEFINED and `(...)` blocks — the shape of a real .bat (v0.1.65)**.
   The reader could run one file, one branch and one loop; a copied Windows
   script still broke on the three things scripts are actually built from. Now
   `CALL :label words...` runs a subroutine in the same file and `goto :eof`
   returns to the line after the call, with `%1`..`%9` filled from the call;
   `CALL other words...` runs another script one level down and comes back, so
   a helper file works; `IF DEFINED NAME` asks the environment whether a name
   exists (and `NOT DEFINED` asks the other way); and
   `if ... ( ... ) else ( ... )` runs exactly the branch the condition chose.

   Three details make the block a block and not a decoration. **The body is
   collected before anything runs**, because `if false (` that leaves its lines
   to the dispatcher is a shell that runs what the condition refused. **A
   refusal ends the script**: an unterminated or nested block stops the reader
   instead of walking into the lines it could not collect. **The two IF paths
   share one evaluator**: the head loses its `(` and gains a placeholder
   command, then goes to the same `do_if()` a one-line IF uses, so a condition
   cannot mean one thing before `(` and another after it.

   CALL is bounded and honest: four levels of files (and four label calls per
   file), a bad name, a missing file and `CALL` with a redirect or a pipe are
   each a named refusal. `%1` that the caller did not supply is the empty
   string, as cmd makes it. The transcript names the label, the line it landed
   on, the level and the argument count, then the return — a call that merely
   fell through to the next line cannot pass. The evidence is two specimens
   that ship in the initrd (`/src/call.bat`, `/src/blk.bat`, `/src/sub.bat`),
   copied into `/tmp` by `/bin/copy`; the test reads the same files from the
   tree, so the guest's byte counts are compared with the files and not with a
   guess. Not done, deliberately: `CALL`'s doubled-percent rules, delayed
   expansion, numeric IFs and naked `(` blocks. `bat` (typed) still refuses to
   nest; `CALL` is the spelling that carries a return, and the limit is stated.

69. **`file <path>` — what a `.exe` is, before anything claims to run it
   (v0.1.66)**. The OS now opens a Windows program and reads its headers: the
   machine (AMD64, i386, ARM64), the subsystem (console or GUI), the section
   count, the entry RVA, the preferred image base, the image size, and the
   imports — each DLL's name and the functions the program will ask Windows
   for. The serial rows are English and exact; the terminal shows the French
   summary, upper case, like the rest of this shell.

   The import table is the part that makes this an inspector and not a header
   dump. It is data inside a section, not a field in a header, so every RVA it
   names is translated through the section table before a byte is read: the
   shipped specimen puts `.rdata` at RVA `0x2000` and file offset `0x600`, and
   a parser that confuses the two reads the wrong bytes. Thunks are walked to
   the NUL terminator; an ordinal is counted but not named, because the file
   carries no name for it. Every read is bounds-checked — a truncated file, a
   bad `e_lfanew` or an unknown optional-header magic is a refusal, never a
   walk off the buffer.

   The evidence is arithmetic, not a screenshot. `tools/make-sample-pe.py`
   builds the 2048-byte specimen (`/src/hello.exe`) with a DOS stub, a PE32+
   header, two sections and two import descriptors naming three functions; the
   `pefile` scenario parses the same file with Python's `struct` calls — DOS
   header, COFF header, optional header, section table, descriptors, thunks and
   `IMAGE_IMPORT_BY_NAME` names — and requires every number, DLL and function
   the guest prints to equal what the bytes say. Four controls check the other
   paths: the initrd's own `/bin/hello` (ELF64, entry compared with
   `build/hello`), `sample.zip`, `logo.bmp` (width, height, depth compared with
   the BMP header), and `/etc/motd` as text. A missing file and a missing
   argument are the two refusals.

   One real bug the suite caught on the way: adding `/src/hello.exe` to the
   initrd made `dir`'s listing one row longer than the 511-byte buffer `type`
   still read into, so a redirected listing read back through `type` lost its
   last names. `type` now prints the file's size and streams the bytes in
   256-byte reads; the truncation is gone, and the `redirect` scenario passes
   with the larger listing. The failure was found by running the old scenario
   against the new archive, not by inspection.

   The cost, stated: this reads, it does not load. There is no relocation, no
   import binding, no section mapping and no execution — a PE loader needs a
   Windows-shaped kernel underneath it, which is the Wine problem and is not
   this release. Signatures are not checked, the whole file must fit the
   6144-byte inspection buffer, and the report names at most three DLLs with
   three functions each while the totals count all of them. `file` is a shell
   built-in rather than a `/bin` program because the start menu is at its
   32-row ceiling; adding a 33rd program would hide one.

70. **`https <path>` — the page arrives inside TLS 1.2 (v0.1.67)**. Plain HTTP
   showed that bytes can cross the emulator's network and land in the store;
   it did not show that they could cross *unread*. `https /secure.html` at the
   prompt hands a second kind of request to the same pump, and tls.c runs a
   real handshake before a byte of the page moves: ClientHello, ServerHello,
   Certificate, ServerKeyExchange, our ClientKeyExchange, ChangeCipherSpec, and
   both Finished messages. Only then does the GET travel, encrypted, in
   AES-128-GCM records.

   The suite is one, not a menu: `TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256`, with
   ECDHE over P-256 and an RSA PKCS#1 v1.5 / SHA-256 signature over the key
   exchange. The server's signature is checked with the public key in the
   certificate it presented, so the peer has to own that key, and the Finished
   messages prove both sides derived the same master secret from the two
   ephemeral points — a client that guessed would fail the first GCM tag.
   A server that will not negotiate this suite is refused in words; there is no
   older cipher to fall back to.

   The new pieces are small and each is tested on its own against published
   vectors before the handshake uses it: SHA-256 and HMAC (`sha256.c`, FIPS
   180-4 and RFC 4231), AES-128-GCM (`aes.c`, FIPS 197 and NIST SP 800-38D),
   P-256 ECDH (`ecp256.c`, a known base point, an OpenSSL cross-check and a
   corrupted point that must be refused), and RSA modular exponentiation
   (`bignum.c`, cross-checked against Python integers). `rand.c` reports where
   its bytes come from: RDRAND when the CPU has it, otherwise a SHA-256
   generator over the TSC, tick count and CMOS, which the boot log names as
   weaker rather than hiding.

   **What this is not.** The certificate chain is parsed and displayed — CN,
   issuer, expiry, key size — but it is *not* validated against a trust store,
   and the host name is not checked. There is no CA bundle in this kernel, and
   checking a chain against an empty store would be theatre. So the connection
   is encrypted and the peer owns its key, but a machine in the middle could
   present its own certificate and pass every check this release makes. The
   kernel logs `certificate chain is not checked against a CA store`, and the
   browser window prints `CERT NON VERIFIEE` in French; a browser that showed a
   padlock without that would be decorating a claim. Also absent, by name:
   TLS 1.3, session resumption, renegotiation, client certificates and OCSP.

   The evidence is a real server, not a mock. `tools/tls-server.py` serves one
   directory over TLS 1.2 pinned to the same single suite, with a self-signed
   certificate for `windclone.test` from `tools/tls/`. The `tls` scenario types
   the command, requires every handshake line, requires the stored body to
   digest to the page *only that server* has (it differs from both plaintext
   pages), then launches `/bin/browser` and requires it to paint the same bytes
   under `https://10.0.2.2:8443/secure.html`. The window's security line is not
   the program's opinion: syscall 17 (`net_tls`) copies the kernel's own
   negotiation summary into the program's buffer, and the test reads it back.

71. **A fault in a program kills the program, not the machine (v0.1.68)**.
   Until now every CPU exception halted the kernel with a register dump. That
   was right for a kernel bug and wrong for a program: one wrong pointer in a
   command stopped the desktop, the shell and every other process, and the only
   way out was the power button. A ring-3 exception now ends the *process* that
   caused it, through the same exit arm an `exit()` uses: its frames go back to
   the allocator, its parent's `wait()` is answered with a negative code (-11
   page or protection fault, -4 invalid opcode, -8 divide error), the shell
   prints `exited with -11` and the scheduler gives the CPU to whoever is next
   — or back to the idle loop when the fault ended the last runnable process.

   No new assembly was needed, and that is the design, not luck: the CPU pushes
   user `rsp`/`ss` on a ring-3 exception exactly as it does on `int 0x80`, so
   the frame is byte-for-byte a `struct syscall_frame`. The handler hands it to
   the scheduler's existing switch, which rewrites it for the next process and
   lets the same stub `iretq` out. One exit path, so a faulting program and one
   that called `exit(-11)` leave the table in the same shape: reap, adoption and
   window finalisation need no second code path.

   The kernel still halts on a fault from ring 0, and on #DF, NMI and machine
   check from any ring. Those say the kernel or the hardware broke, and if the
   machine limped on it would hide the one class of bug that must stay loud.
   The log says which case happened.

   The evidence is a program whose only job is to fail: `/bin/fault` writes to
   an unmapped address (`fault`), divides by zero (`fault div`) or executes
   `ud2` (`fault ud`). The `fault` scenario requires the fault line to name the
   pid, the faulting address and the signal; the shell to reap that pid with
   the matching code (`-11` then `-8`); the next command to run under a
   *different* pid; and the uptime heartbeat to continue after the last fault.
   The line after each fault must never appear. A machine that logged the kill
   but stopped scheduling would fail on the heartbeat, which is why it is
   checked rather than assumed.

72. **The desktop learns the shortcuts every user already knows (v0.1.69)**.
   Four habits, one release, because they share one missing piece: the keyboard
   decoded characters, and a shortcut is not a character.

   Alt+Tab opens a switcher. The list is the z-order at the moment Alt went
   down, front to back, visible windows only; each Tab moves the highlight and
   releasing Alt raises the chosen window, exactly as the desktop people use
   does. The overlay stays up while Alt is held and names every candidate, so
   with five windows open the choice is something you read, not guess. The Tab
   byte is *consumed*: it never reaches the prompt or a program's `read()`.

   The Windows key opens and closes the start menu, through the same function
   the taskbar button calls - one scan of /bin, one log line, no second panel
   to keep in sync. Ctrl+Alt+W cycles the wallpaper: style 2 is a teal/violet
   aurora painted by the same glows and ribbons as the blue bloom, into the
   same cached surface, so a switch is one repaint, not a second renderer and
   not a second allocation.

   These live in the keyboard driver as a *system-key ring*: eight entries,
   filled by IRQ1, drained by the idle loop, handed to the window manager as
   WC_SYS_* events. The character rings are untouched - a chord that becomes an
   event cannot leak a letter into a document, and a plain Tab is still a Tab
   because the event is only pushed while Alt is held.

   The frame work is the other half of "feels like a desktop": a minimised
   window now slides down behind the taskbar (180 ms, the same ease-out curve
   as the open transition) and restores by sliding back in; while a window is
   dragged near an edge, a translucent ghost shows the exact rectangle a release
   will tile to, using the snap function's own geometry so the preview cannot
   disagree with the drop; and a taskbar button lifts a shade under the pointer.
   The compositor damages the bar while the pointer is in it, so the hover
   repaints without a full-screen flip.

   Window titles, taskbar labels, the DEMARRER button and the switcher now use
   an 8x8 cut at 100% instead of the 5x7 doubled: the public-domain `font8x8`
   table (Daniel Hepper, after Marcel Sondaar's 8x8 VGA font), with six accented
   capitals added by hand for the French labels. The body text keeps 5x7 - a
   window's content has more rows to fit than a title bar ever will - and the
   5x7 accents still render in it.

   The evidence: three scenarios. `switch` sends the real `alt-tab` chord twice
   and requires the switcher to name 'WINDCLONE', then the terminal, with a
   frame painted after each; `win` presses the Windows key, requires the menu
   serial lines *and* a screendump that changed, then presses it again and
   requires the close line; `wall` requires both style lines in order and a
   whole-screen flip (`N == W*H`) after each switch. `snap` now requires
   `wm: snap preview 1` while the button is still down, `0` when the drag leaves
   the edge, and `1` again before the release that tiles the window.

73. **Two more habits: the double-click and Win+D (v0.1.70)**. Both are gestures
   a user already has in their hands, and both reuse the code the desktop
already had instead of adding a second path to the same state.

   Double-clicking a title bar maximises a floating window and restores a
   maximised one. The press has to land on the same window, within four pixels
   and inside 600 ticks (600 ms), which is close to the 500 ms Windows ships
   and leaves room for a slow hand. The first press still arms a drag, and a
   click that does not move changes no geometry, so recognising the second
   press costs no state to undo. The branch returns before the drag arms again,
   which is what stops the restoring click from grabbing the window it just put
   back.

   Win+D hides every open window, and a second Win+D brings them back. It calls
   the same `toggle_show_desktop()` the start menu's action row calls, so the
   two entry points cannot disagree about which windows come back. The letter is
   consumed while Win is held - it never reaches a command line or a program's
   `read()` - and a `win_chord` flag tells the Win release that follows to stay
   silent, so one gesture never opens the start menu as a side effect.

   The evidence is two scenarios. `dblclick` double-clicks the terminal title
   bar, requires `wm: title double-click maximised` and the rect `0,0,W,work`,
   then double-clicks the maximised title at the top of the screen and requires
   the exact original rect back; a single click on another title bar afterwards
   must leave the double-click count at two. `windesk` sends the real
   `meta_l-d` chord twice, requires `wm: show desktop` then
   `wm: windows restored`, requires the start-menu-opened line to appear zero
   times across both releases, and then types `echo ok` at the prompt - a leaked
   `d` would make the shell run `decho`, so the launch line is the proof the
   chord consumed its letter.

74. **Aero Snap from the keyboard (v0.1.71)**. The drag-to-an-edge gesture had
   no keyboard spelling, so a user who never touched the mouse could not tile a
   window. Win+Left and Win+Right now put the focused window in the left or
   right half; Win+Up maximises it; Win+Down restores a maximised or tiled
   window and, when there is nothing to restore, minimises it.

   The geometry is not a second copy of the snap arithmetic. The drag, the
   ghost preview and the shortcuts all ask one `snap_rect()` for the rectangle
   of a zone, so a preview cannot promise a half the key would not land in. The
   floating rect is saved only on the first tile: tiling left and then right
   keeps the spot the window actually had, which is what Win+Down restores.
   Maximising and minimising go through the same `set_maximised()` and the same
   slide the title-bar buttons use, so every entry point ends in one state, not
   four similar ones.

   An arrow is `E0` plus a make code, which is why the chord is claimed in the
   decoder's extended-key handler before `kb_extended()` can turn it into a
   cursor sequence. The `win_chord` flag that Win+D introduced suppresses the
   Win release, so the shortcut never also opens the start menu. A start menu
   that was already open is dismissed by the shortcut, exactly as Win+D now
   dismisses it - a panel left in front of the window it just moved would be a
   lie about what the key did.

   The evidence is the `snapkeys` scenario. It requires the half rectangles
   `W/2 x work` at `0,0` and `W/2,0`, then maximise, restore and minimise in
   that order, comparing each to geometry computed from the banner. Afterwards
   it types `echo ok`: an arrow that leaked would leave `ESC [ D` in the prompt
   and the shell would not report `running 'echo'`. The last step opens the
   start menu, presses Win+Left, and requires the panel to close and stay
   closed while the window tiles.

75. **The tray clock opens a calendar (v0.1.72)**. The time in the corner was
   readable but not useful: a user could see 05:37 and still not know which day
   of the week the 21st was. A click on the clock now opens a month panel — the
   month the chip reports, its day numbers laid out Monday-first, today filled
   in — with the live time and the full date above the grid.

   Nothing in the panel is stored. The month, the day count and the column of
   the first day come from the RTC at paint time: `rtc_today()` applies the same
   00..69 / 70..99 century rule `%DATE%` uses, `rtc_month_days()` owns the
   leap-year rule, and `rtc_weekday()` answers a weekday only for a date that
   exists. February is drawn with 28 or 29 days because the clock says so,
   never because a table in the desktop says 28. The panel is damaged when the
   minute turns over, so the clock inside it moves while it is open.

   It follows the start menu's rules: while it is open it owns the press, a
   click outside dismisses it and stops there, and it never coexists with
   another panel. Two differences are deliberate. A click on the clock closes
   it — the second click means "never mind" — and any system shortcut dismisses
   it, because a shortcut acts somewhere else on the desktop. A click on the
   clock while the start menu is open still means the clock: the menu closes
   and the calendar opens.

   The `calendar` scenario is the evidence. It reads the boot log's own
   `rtc: date` row and computes the month's day count and the Monday-first
   column of its first day with Python's `calendar` and `datetime`, then
   requires the kernel's `wm: calendar opened` line — written from the same
   calls the grid is drawn from — to agree on all four numbers and on today's
   day. It dismisses the flyout three ways (an outside click, a second clock
   click, the Windows key) and requires a line for each. The cost, written
   down: one month, no arrows to another, no week numbers, no events and no
   appointment data — a calendar you can read, not one you can write in. The
   time is the same CMOS chip the tray reads, so it is as right as the
   machine's RTC and no more.

76. **Win+R, Alt+F4, a second-button menu and a calculator (v0.1.73)**. Four
   gestures every user of the desktop this one follows reaches for without being
   told, and the first three are the desktop finally owning input it did not:
   the keyboard driver claims two more chords, the mouse driver reports its
   second button, and the shell exposes one door for a line that did not come
   from its own line editor.

   **The Run dialog.** Win+R opens a box the desktop owns: the idle loop asks
   `desktop_typing()` before it offers a byte to a program or the prompt, so the
   field is a third destination for the keyboard rather than a picture of one.
   Enter hands the line to `shell_exec_line()`, which saves the prompt's own
   half-typed line, runs `execute()` — `%VAR%` expansion, IF/FOR, the built-ins,
   the `/bin` lookup — and puts the prompt back, so `calc`, `set x=1` and
   `hello` mean at the box exactly what they mean at the prompt. Escape closes
   it, Backspace edits, and the panel is damaged per keystroke instead of
   flipping the screen. The line is capped at the prompt's 61 columns and is
   not added to history: it is a dialog, not the prompt.

   **Alt+F4** rides the same close path as the title bar's red button:
   `close_window()` is now one function, so the button, the shortcut and the
   window menu cannot disagree about what closing means. On a program window it
   still gives the text slot back and leaves the process alone; on the Run
   dialog or a context menu it dismisses the panel, which is what the key means
   when the focused thing is not a window.

   **The right button** is latched by the mouse driver the way the left one is,
   so a quick click cannot fall between two frames. On empty desktop it opens
   RAFRAICHIR, CHANGER LE FOND, AFFICHER LE BUREAU and A PROPOS; on a title bar
   it opens the window menu (AGRANDIR/RESTAURER, REDUIRE, FERMER). Both are one
   panel with one hit test, clamped inside the work area so the last row is
   never under the taskbar, and a click outside dismisses it and stops there.

   **`/bin/calc`** is the new program the box exists to launch: a keypad, its
   own window, and integer arithmetic done in ring 3 with no new syscall. It
   reads fd 0 — the keyboard claim — repaints with `\f`, prints
   `calc: 2 + 3 = 5` on the serial transcript, and refuses division by zero by
   name instead of inventing a number. The `runbox` scenario proves the chain
   from the other side: QMP sends Win+R, the test types `calc` and `2+3=`, and
   the kernel's transcript must carry the program launch, the calculator's own
   answer, the Alt+F4 close line and the desktop menu's refresh — four layers,
   one run. The honest scope: the Run box has no history, browse button or
   completion; the context menus are those rows and no per-program menus; and
   the calculator is integers only, because this kernel has no FPU state for
   ring 3 — a decimal point would be a promise the CPU cannot keep here.

77. **A light Windows 11 shell: Explorer, Parametres, centred bar (v0.1.74)**.
   The release the screenshots were asking for. Chrome, menu, flyouts and
   dialogs move from the charcoal palette to the light one; the taskbar group is
   centred with drawn icons and a running indicator; the caption buttons are
   invisible until hovered, the way v11 does it; console windows keep a dark
   caption and body. Icons are still drawn, never copied: a monitor, a folder,
   three sliders, a bin and a terminal, each a handful of rectangles scaled to
   the tile that asks for them.

   **Explorateur** is a real window over the VFS: BIN / ETC / SRC / DOCS / TMP
   tabs are prefixes, the rows are `vfs_dirent()` entries sorted by name and
   paged twelve at a time, and clicking a row runs the shell command a person
   would type (`view /docs/lisez-moi.txt`, `imgview /src/logo.bmp`,
   `unzip /src/sample.zip /tmp`). New test files live in `rootfs/docs/` and
   `rootfs/etc/reglages.ini`, so the window lists real names and real sizes.

   **Parametres** changes live state: three wallpaper tiles call the same
   `wall_set()` Ctrl+Alt+W calls (bloom, aurore, nuit), four accent dots rewrite
   the runtime palette every window reads, and the animations switch is the idle
   loop's own redraw condition — off means the slide functions answer zero. The
   `shellui` scenario opens both from the desktop icons, opens a DOCS row and
   requires those three log lines; `uishot` produces the four captures.

   **Fixed with it:** a background window's title strip could steal a click
   that visibly landed on the body of the window in front (the title pass ran
   before the body pass), and a resized program's text could draw outside its
   window. Title hit-testing now skips any point covered by a higher window, and
   every window body is clipped to its own rectangle.

   The honest scope: Explorer has no rename/delete/new-folder, no address bar
   editing and no drag and drop; Parametres is appearance only (no accounts,
   network, updates or device pages); the wallpaper is an original bloom-style
   drawing, not the Microsoft image; the accent has four choices and no custom
   colour picker.

78. **Selawik chrome and Windows caption order (v0.1.75)**. The 5x7 grid was
   the last thing that made the desktop read as a demo: legible, but every label
   looked like a terminal. The chrome now draws Selawik 13 px — Microsoft's
   open source (SIL OFL 1.1) metric-compatible replacement for Segoe UI —
   rasterised at build time into a 195-glyph, 8-bit coverage atlas by
   `tools/mkfont.py` and blended over the back buffer by `gfx_text_ui()`.
   Selawik is OFL, not Segoe UI; the atlas is generated from the TTF in
   `tools/fonts/`, license included. The 5x7 font stays where a fixed grid is
   the point: the console body and the two oversized headings.

   **Caption buttons** were packed close, max, min from the right edge, so
   close sat leftmost — the opposite of Windows and of the harness's own
   notion. They now draw and hit-test min, max, close, with close against the
   corner. **Labels** move from shouting caps to Windows names and French
   accents: "Explorateur de fichiers", "Paramètres", "Personnalisation",
   "Fond d'écran", "Couleur d'accent", "Invite de commandes". The tray shows
   the time and the short date (day/month/year) instead of the build number;
   the date formatter in `rtc.c` speaks French now. Desktop labels shortened
   where they overflowed, the Settings spacing follows the larger face, and the
   bloom base is a little lighter.

   **The Start menu** opens on a pinned grid now: Calculatrice, Explorateur,
   Paramètres, Corbeille and Terminal, each a live action (the first starts
   `/bin/calc` in the terminal, the rest raise a window the desktop already
   owns). "Toutes les applications" opens the full `/bin` list in two columns,
   so no program is hidden, and "Afficher le bureau" stays one click away.
   The panel is 460 px wide, the way Windows 11 opens it, instead of a 236 px
   strip. The `menu`, `start`, `transitions`, `menuproc`, `live`, `progwin`
   and `progdamage` scenarios were updated to open the list before clicking a
   program row.

   79. **Usable every day, and much closer to Windows 11 (v0.1.76)**. This is the
   release the daily-use request asked for. The Explorer is its own module
   (`explorer.c`): a Windows 11 command bar, a sidebar over DOCS / TMP / SRC /
   BIN / ETC, an address bar with a working back button, sorted rows with real
   sizes, paging, double-click to open, and six file verbs. New folder opens a
   name dialog whose prefilled name is selected, so typing replaces it. Copy,
   cut, paste, rename and delete all report success or the exact refusal in the
   status bar. A folder can be renamed and moved as one checked subtree; a
   non-empty folder is refused rather than silently emptied. The `fileops`
   scenario performs the whole loop with real mouse and keyboard events:
   mkdir, copy a file in, cut it back out, paste it beside the original,
   delete the copy, rename the folder, delete the empty folder.

   **Paramètres** is also a module (`settings.c`), with six real pages instead
   of one appearance card. **Start menu** is `startmenu.c`: 600 px wide, live
   search that launches the first match on Enter, twelve pinned apps, two
   recommended folders, the complete `/bin` list and a power footer. The
   **photo wallpaper** is generated from `docs/wallpaper.png` into a 1024×768
   RGB surface at build time, and the 28 Windows ICO files (16/24/32/48 px)
   are converted to ARGB tables by `tools/mkicons.py`; provenance and licences
   are in `tools/icons/NOTICE.md`. Selawik now has a 20 px atlas for headings
   and synthetic bold by a second +1 px pass.

   **Leaving works.** Éteindre walks the ACPI RSDP → RSDT/XSDT → FACP tables,
   maps the BIOS windows it needs and writes SLP_TYP(5)|SLP_EN to PM1a_CNT;
   QEMU powers off at that write. Redémarrer pulses the 8042 reset line and
   falls back to a triple fault. The quick settings flyout (tray icons) has
   six live toggles plus brightness and volume sliders; the clock opens a
   notification centre with a real card, the date, the time and the month grid.

   Verified with the QEMU harness in this build: `fileops`, `start`, `menu`,
   `menusearch`, `focus`, `minimize`, `maxmax`, `close`, `switch`, `runbox`,
   `calendar`, `quicksettings`, `shutdown`, `reboot`, `shellui`, `transitions`,
   `wall`, `menushot`, `uishot` and `capture`. The nine captures in
   `docs/screenshots/` come from the `capture` run on this ISO.

   The honest scope: copying a folder is refused (moving one works), there is
   no drag and drop, the address bar is a breadcrumb rather than an editable
   field, the store is flat and volatile, and the first-boot QWERTY/AZERTY +
   password setup is still not implemented. Explorer does not show thumbnails,
   and the photo wallpaper is an original bloom-style equivalent, not a
   Microsoft asset.
Verified with the QEMU harness: close, minimize, menu, start, transitions,
   calendar, shellui, wall, resize, motion, menuproc, live, progwin,
   progdamage, menushot and uishot. Still open: this build has no first-boot
   setup with QWERTY/AZERTY and a password yet, and the Start menu is not
   searchable.

A ring-3 exception prints the CPU's full register dump (rip/cs/rflags + all
GPRs, and CR2 for a page fault) and then ends *that program* with a negative
exit code; a ring-0 exception prints the same dump and halts, because a broken
kernel is not something a process can be blamed for. Neither case silently
triple-faults. Item 71 above says what "ends that program" means to its parent
and to the shell.

## Quick start

You need a Linux build host (native, WSL2, VM, or Docker — see
[`REQUIREMENTS.md`](REQUIREMENTS.md)).

```sh
# 1. one-time: fetch the bootloader pieces
./tools/fetch-limine.sh

# 2. build kernel + ISO
make

# 3. boot it in QEMU (serial console included)
make run

# bonus: watch the two-stage NASM bootloader: MBR loads stage-2 from disk
make mbr && make run-mbr
```

Write the ISO to a USB stick to boot it on real hardware:

```sh
cp windclone.iso /dev/sdX     # careful: this overwrites the whole device
```

## Releases

Every `v*` tag runs the same smoke suite as CI and publishes the bootable ISO
to [Releases](../../releases) — the image attached is the one that just booted
on BIOS and UEFI, with a `SHA256SUMS` beside it:

```sh
git tag v0.1.0 && git push origin v0.1.0
```

## Repository layout

```
src/kernel/        C kernel: entry (kmain), console + memory managers,
                   IDT/PIC/PIT, PCI + PS/2 drivers, initrd/VFS, ELF64 loader,
                   per-process page tables + preemptive round-robin scheduler
                   (proc), interrupt stubs (NASM), string + port-I/O helpers
src/user/          the programs that run in ring 3 — hello, motd, ls, cat,
                   echo, tick, spin, exit, waiter, bell, reaper, vanish,
                   whoami, orphan, nest, hold, save, keys, note, view, copy — with no libc of their own: a header of inline
                   `int 0x80` wrappers and ten static inline string and digest
                   helpers
src/boot/          hand-written NASM boot code (two-stage educational MBR)
rootfs/            what goes into the initrd: packed to a ustar tar, loaded
                   by the bootloader as a module, read in place by the kernel,
                   and — since `/bin/copy` — a place a file can be edited *from*
linkers/           ELF64 linker scripts — kernel.ld (higher-half kernel),
                   user.ld (programs linked at 0x400000, small model)
vendor/limine.h    vendored bootloader API header (BSD-0, upstream Limine)
tools/             fetch-limine.{sh,ps1}, build-iso.sh, mkinitrd.sh,
                   local-test.sh (smoke suite, same one CI runs),
                   qemu-desktop.py (drives the desktop with real PS/2 clicks)
limine.conf          boot entries shipped inside the ISO
docs/              ROADMAP.md, CONTRIBUTING.md, screenshots/
.github/workflows/ CI: build ISO + boot smoke tests in QEMU
Makefile           kernel, ISO, MBR, run targets
```

## Roadmap (short version)

The full plan with checkboxes lives in [`docs/ROADMAP.md`](docs/ROADMAP.md).

1. ✅ Boot to long mode, serial + VGA console
2. ✅ GDT audit, IDT + exceptions, PIC remap, PIT timer uptime
3. ✅ Physical + virtual memory managers (`pmm`, own page tables, `kmalloc`)
4. ✅ PS/2 keyboard, PCI enumeration
5. ✅ Initrd, VFS, ELF64 processes, nine syscalls, `cat`/`ls`/`echo` as real
   programs, and a preemptive round-robin scheduler running two processes at
   once with the timer switching them
6. ⏳ Shell in C, drivers starting to move to Rust
7. ⏳ POSIX/Linux compatibility layer (ELF loader + Linux syscall subset)
8. ⏳ Graphical "windows" shell — earning the *Wind* in *WindClone*
9. ⏳ "Run real Windows programs" — examined and honestly scoped in
   [`docs/WINDOWS-VM-PLAN.md`](docs/WINDOWS-VM-PLAN.md): what works today, why a
   PE loader is not addable to this kernel, and the ladder that is (batch
   semantics → the remaining `cmd` verbs → a small Python interpreter →
   pure-Python packages; inflate landed in v0.1.35). VirtualBox settings ship in
   [`tools/virtualbox/`](tools/virtualbox/).

## Why these choices?

* **Limine instead of writing our own boot chain (for now):** getting from
  16-bit real mode to paging is 90 % of most hobby-OS projects' boot bugs.
  Limine is a proven, spec-clean loader; we keep a hand-written MBR
  (`src/boot/mbr.asm`) so the low-level story is still learned in the open.
* **C kernel first:** the most documented territory in OS development
  (OSDev wiki, Philipp Oppermann's blog). Rust enters the picture for
  drivers once we have processes to isolate them into.
* **Hybrid ISO:** "bootable on anything" was the founding requirement.

## License

MIT (this project). `vendor/limine.h` is BSD-0 licensed, © Mintsuki and
contributors. No code from Linux or Windows is used or intended to be
reverse-engineered.
