# Running real Windows software on WindClone — the honest plan

**Requested:** run `.exe`, Python, `.bat` and PowerShell programs the way
Windows does, with `pip install rich` working, on a desktop that behaves like a
daily driver.

**Where WindClone is today (v0.1.65):** a from-scratch x86-64 kernel on Limine,
its own ELF64 loader, its own int `0x80` ABI of sixteen numbered syscalls, a
libc-less userland of 32 freestanding C programs, a tmpfs store, an e1000 driver
with an ICMP/UDP/DHCP/TCP/HTTP stack on top of it, a compositor with per-cell
colour and a pixel channel, an animated bloom wallpaper, an inflate decoder, and
headless QEMU tests that compare bytes rather than impressions.

That stack is good. It is not Windows. The honest consequence, stated up front
because it is the biggest single fact in this file:

> **A PE / `.exe` loader is not something this kernel can be given.** A Windows
> binary does not ask the kernel for anything WindClone could answer: it imports
> `kernel32.dll!CreateFileW`, expects the NT native API, section objects, APCs
> and the Windows thread model, a registry, GDI and DirectX, and `ntdll`
> semantics that thousands of callers depend on. Reimplementing that to the
> point where arbitrary third-party programs run is the Wine problem — roughly
> two decades of full-time work, and Wine still does not run everything. A
> weekend patch that "runs .exe files" would produce a broken promise, a
> misleading README and a release that lies about itself. So nothing below
> claims more than a headless test can check.

## What already works, exactly

**New in v0.1.65:** a script can now be shaped like a Windows script — `CALL
:label` runs a subroutine and `goto :eof` returns, `CALL other.bat words` runs a
helper file one level down with `%1`..`%9`, `IF DEFINED NAME` asks the
environment, and `if ... ( ... ) else ( ... )` runs only the branch its
condition chose. Three specimens ship in the initrd, and the headless test
compares every byte count with the tree.

| Requested | Reality in v0.1.65 |
|---|---|
| `.bat` files run | Yes, and since v0.1.37 with the cmd semantics a copied script actually leans on: `bat <NAME>` executes `/tmp/<NAME>.BAT` with `@` suppressing a line's echo, `ECHO OFF`/`ECHO ON`/bare `ECHO` as the script's echo state, `SET NAME=value` + `%NAME%` expansion (session environment, case-insensitive names), `rem` alongside `;` as a comment, and a nested `bat` refused. Every script line also logs its resolved form to the serial transcript, so an `ECHO OFF` run is still fully provable, and since v0.1.52 a script can read `%ERRORLEVEL%` — the code the last program came back with — and since v0.1.53 branch on it with `IF [/I] [NOT] <cond> <cmd>` over the three conditions cmd reads (`a == b`, `EXIST path`, `ERRORLEVEL n`), the condition evaluated after `@` and after `%expansion%` and the chosen command handed back to the ordinary dispatcher, and since v0.1.54 that branch has its second command: `IF <cond> <then> ELSE <else>`, the keyword read as a word so `echo else` still prints the word; and since v0.1.55 it repeats: `FOR %I IN (a b) DO <cmd>` at the prompt and `%%I` in a script, the body handed back to the ordinary dispatcher (so `IF` works inside a loop), an empty list running zero commands, and `/L`/`/R`/`/F`/`/D`, nesting and malformed lines refused by name; and since v0.1.56 a script can jump: a `:label` line is a place the dispatcher never runs, `GOTO name` (case-insensitive, `:name`/`::name` accepted) moves the reader to the first matching label, `GOTO :EOF` ends the script, and labels plus jumps spend no command budget — `BAT_MAX_JUMPS` (32) bounds the steering, so `:spin`/`goto spin` ends with a named refusal instead of hanging. Since v0.1.60 it redirects: `CMD > PATH` creates or truncates a writable-store file, `CMD >> PATH` appends, for a built-in or a /bin program, at the prompt and in a batch line (a redirected program gets no window; its descriptor is closed when it is reaped). Since v0.1.61 it pipes: `A | B` keeps A's output and hands it to B as standard input, up to three stages, with `find`, `sort` and `cat` reading the stream when they are given no file — sequenced rather than concurrent, and the same operator works at the prompt and in a script. **No** `call`, no `<`/`2>`/mid-line redirect, and no arguments passed to a script. |
| Windows-like shell verbs | `DIR`, `DEL`, `REN` are built-ins with `cmd`'s error classes (`EPERM` read-only, `ENOENT`, `EEXIST`, `EBUSY`) — v0.1.32. `SET` and `%VAR%` live inside scripts (v0.1.37), and since v0.1.38 `SET NAME=value` / bare `SET` and `TYPE <path>` are prompt built-ins too (`set` folds the name to upper case like cmd, lists the environment back, and `type` prints a store/archive file's bytes to the transcript). Since v0.1.39 `%VAR%` expands on a *typed* line too — a defined name substitutes before the command runs, an undefined one stays literal so a `save script` writing a `%` survives. Since v0.1.40 cmd's caret escape works on both typed and scripted lines: `^` consumes itself and emits the next character literally, and `^%` cannot start a reference, so a real percent survives a line that also expands variables. `MOVE` is a built-in too since v0.1.42, and it is deliberately not `REN`: where `ren` refuses an occupied destination (`EEXIST`), `move` drops the file in the way, lands the source on the freed name and says `(replaced existing)`; `/Y` is parsed (any case) so a script that passes it still resolves to the right source and target. Since v0.1.50 `%DATE%` and `%TIME%` are answered by the clock at the moment of expansion (a stored `SET DATE=x` cannot overrule the chip), and since v0.1.51 any reference may carry cmd's substring tail — `%VAR:~off,len%` slices whatever the bare name would have produced, `%DATE:~0,3%` and `%TIME:~0,5%` included. Since v0.1.52 the third name cmd writes is answered the same way: `%ERRORLEVEL%` is the code the last program came back with — dynamic, so a stored `SET ERRORLEVEL=7` loses to it, and sliceable like anything else. Since v0.1.53 `IF` is a verb a person can type as well as a line a script carries: `if exist /bin/ls dir`, `if %x% == go echo yes`, `if errorlevel 1 echo it failed`, with `/I` folding the compare and `NOT` turning the answer around, and a malformed condition refused out loud rather than guessed at; since v0.1.54 the same line carries its `ELSE`, so "do this, otherwise that" reads the way a person writes it — one line, one command run either way (cmd's multi-line `( … ) ELSE ( … )` block form is not here). Still missing: cmd's doubled-caret-inside-a-batch-file and its quoting interaction, `CD`, `COPY` as a verb (it is a `/bin` program), `MKDIR`, and `MOVE` over wildcards or directory trees (this store has flat names, so there is no tree to recurse). |
| ZIP extraction "like Windows" | `/bin/unzip` extracts **STORED** (v0.1.33) *and* **DEFLATE** (v0.1.35, `src/user/inflate.h`) members, and since v0.1.36 under **relative directory names** (`demo/__init__.py`) into the store, with a per-entry digest the test recomputes from what the format says the file is — so a real `.whl` unpacks in place. Still refused, by rule and not by accident: a name carrying a `..` component or a leading `/` (the zip-slip that would write outside the destination), and bzip2/LZMA entries, which are not this decoder's format. A folder record (a name ending in `/`) is skipped because this store has no directories. What a `.whl` still needs is an interpreter, not an extractor. |
| Internet access to download things | Yes over the e1000: DHCP lease, ARP, ICMP, UDP, a TCP handshake and an HTTP `GET` whose body lands in the store (`fetch <path>`, `/bin/pkg`, `/bin/browser`) — v0.1.25→31. |
| Images on screen | `/bin/imgview` decodes a 24-bit BI_RGB BMP and the kernel blits it — v0.1.34. |
| Python programs | **No.** There is no interpreter of any kind in this OS. |
| PowerShell (`.ps1`) | **No.** |
| `pip install rich` | **No**, and it is not one release away — see below. |
| `.exe` | **Not runnable**, and see the opening statement. Since v0.1.66 `file <path>` *inspects* one honestly: machine, subsystem, entry point, sections, image base and imported DLLs/functions, each compared against the file's own bytes by the test. Reading a PE is not loading it — no relocation, import binding or execution. |
| Bluetooth / WiFi / GPU acceleration | **No.** One NIC driver exists (e1000, QEMU-proven); there is no USB stack, no WiFi, no 2D/3D acceleration beyond the CPU blit the compositor does. |
| VirtualBox VM | Script provided, see below. Not booted here: this host's VirtualBox install has its `VBoxSDS` service disabled and re-enabling it needs an administrator, which no tool can supply on its own. |

## Why `pip install rich` is a sequence and not a feature

The chain it needs, and what is missing at each link:

1. **HTTPS, and a trust store.** PyPI is HTTPS-only. Since v0.1.67 the kernel
   speaks TLS 1.2 (`TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256`, P-256 ECDHE,
   AES-128-GCM) and decrypts a real page from a pinned server in the tests. It
   does not validate a certificate chain against a CA store and does not check
   the host name, and there is no DNS — so the network is encrypted against a
   passive listener, not authenticated against an active one. A CA bundle and
   a name resolver are the next two links, not an afterthought.
2. **A wheel is a ZIP.** We can fetch bytes, and since v0.1.35 we can unpack
   deflated entries. What a `.whl` specifically adds is that every member lives
   under a directory (`demo/__init__.py`, `demo-1.0.dist-info/METADATA`) — and
   since v0.1.36 `/bin/unzip` writes those relative names into the store rather
   than refusing them, so a real wheel unpacks in place. The archive rung is
   done; what a `.whl` still cannot run on is links 1 and 3 — no TLS to reach
   PyPI, and no interpreter to execute the modules once they are unpacked.
3. **An interpreter.** `rich` is ~40 modules of modern Python — classes,
   decorators, f-strings, generators, dataclasses, `typing`. It sits on a deep
   stdlib (`io`, `os`, `re`, `unicodedata`, `threading`). A partial interpreter
   runs a hand-written program; it does not run `rich`, and saying otherwise
   would be the same broken promise as a fake `.exe` loader.

So the honest ladder, in the order each rung becomes testable:

- [x] **inflate** (DEFLATE) in `/bin/unzip` → real archives open. Landed in
      v0.1.35: `src/user/inflate.h`, proven by unpacking deflated members —
      including a canned-table block no machine-generated archive would exercise —
      and matching digests the test recomputes from the archive's own bytes.
- [x] **subdirectory entries in `/bin/unzip`**, so a wheel's
      `demo/__init__.py` is not refused. Landed in v0.1.36: the store already
      keys files by their whole path, so this was a name-validation rule and a
      test, not a filesystem — folder records are skipped and a `..` component
      or leading `/` is still refused by name. Getting there fixed a real input
      bug (`keyboard.c` swallowed the LeftShift release, so a typed underscore
      stuck Shift on and uppercased everything after it).
- [x] **the `@`/echo/environment half of batch semantics**: `@echo off`,
      `%VAR%` and `SET`, `rem`. Landed in v0.1.37 inside the batch reader (the
      prompt keeps its v0.1.19 behaviour), proven by typing three scripts at
      the prompt and reading the resolved lines back off the serial transcript —
      including `/bin/echo` printing the *expanded* value of `%X%`.
- [x] **the branch half of batch control flow**: `IF` (v0.1.53) with `==`,
      `EXIST` and `ERRORLEVEL n` plus `/I` and `NOT`, on the typed and the
      scripted path alike; its `ELSE` (v0.1.54), read as a word so `echo else`
      still prints the word, split whether or not the condition takes it, and
      counted as exactly one command run per line; and `FOR %I IN (…) DO`
      (v0.1.55), the loop on both paths, `%%I` folded to `%I` by the batch
      reader, each body handed back to the ordinary dispatcher, and malformed
      lines refused by name. Each is its own rung, each proven the same
      typed-script-against-transcript way.
- [x] **the rest of the control-flow grammar**: `CALL` and arguments (v0.1.65),
      `CALL :label` with `goto :eof` as its return, `CALL file` one level down,
      `IF DEFINED name` (with `NOT`), and the multi-line `( … ) ELSE ( … )`
      block form — the body is collected before it runs, so a false condition
      skips it, and an unterminated or nested block ends the script with a
      named refusal instead of falling into the lines it could not parse.
      `<`, `2>` and `2>&1` landed in v0.1.63 and v0.1.64. Honest scope: no
      doubled-percent `CALL` rules, no delayed expansion, no numeric IFs, no
      naked `(` block, and four levels of files or labels.
- [x] **`>` and `>>` — output into a file** (v0.1.60). One suffix operator:
      creates/truncates or appends in the writable store, for built-ins through
      `put_line()` and for programs through the slot's descriptor and
      `console_router()` (serial still receives every byte). No window for a
      redirected program; the fd is closed at reap. `>>` reads to EOF because
      the VFS has no `O_APPEND`. Refusals are named (missing path, empty
      command, two redirects, read-only archive), and nine cycles on fd 3 prove
      no descriptor leak. Not here: `<`, `2>`, stderr separation, and a way to
      write a literal `>` into a script (batch path implemented, prompt path
      proven). Pipes landed one release later, in v0.1.61.
- [x] **`|` — a pipeline** (v0.1.61). At most three stages, each a plain
      command; two kernel buffers take turns so a stage reads what the previous
      one captured while writing its own result to the other. Built-ins capture
      through `put_line()`, programs through `console_router()`. The consumer
      reads fd 0 for real: `stdin_kind(16)` tells a program whether stdin is a
      pipe, so `find`/`sort`/`cat` read the stream when given no file and refuse
      with a usage line at a prompt, where the keyboard has no end-of-file. Two
      stages are proven with a specimen the test writes (byte count carried,
      two matches, `/n` numbering, Python's sort order, `cat -` unchanged), a
      third stage ends in a redirect whose file is read back, and the refusals
      (empty stage, four commands) are named lines. Honest scope: the stages are
      sequenced, not concurrent — one CPU, and a producer that never ends cannot
      be paired with a consumer.
- [x] **stderr as a second stream** (v0.1.64). The kernel used to hand fd 1
      and fd 2 to the same sink, so `2>` was refused by name rather than faked.
      The sink now receives the descriptor, `2> err` gives errors their own file
      while stdout keeps the window, and `2>&1` merges them into stdout's target
      without a second descriptor. A cmd script that separates a program's
      errors from its output - the thing every batch file assumes - is now
      something this shell can actually do, and `cat nope > out` leaving `out`
      empty is the proof. Honest scope: one stdout and one stderr operator per
      line, no `2>>` (no append), no other descriptor numbers.
- [x] **`<` — a file as a program's stdin** (v0.1.63). `sort < /tmp/a` feeds
      the file to fd 0 through the same buffer-and-EOF contract a pipe uses, and
      `sort < in > out` points both ends at once. Two things made it honest:
      the binding is a *state* (`std_in_open`), so EOF reads 0 instead of
      falling through to the keyboard, and the buffer is owned by the pid the
      asynchronous launch created, so the line returning does not close the book
      the program is still reading. Proven against a specimen the test writes:
      sort's Python-computed order, find's numbered hits, cat's exact bytes, and
      a `sort < in > out` whose file is read back with `type`. Five refusals by
      name, including a `<` after a pipe.
- [x] **the arrow keys, on the wire** (v0.1.62). The PS/2 decoder turns the
      `E0`-prefixed scancodes into the VT100 sequences every terminal has used
      (`ESC [ A/B/C/D`, plus Home, End and Delete), so the arrows are ordinary
      bytes on the same ring a letter travels and a ring-3 program reads them
      through the `read()` it already had. The prompt gained a real caret —
      insert at the cursor, Backspace before it, Delete under it, Home/End — and
      an eight-line Up/Down history; `/bin/note` gained arrow, Home, End and
      Delete motion as a second spelling of the Ctrl-letter motions it already
      had. Proven by effect, not by keystroke: `echo AB` + Left + `X` prints
      `AXB`, `echo deletX` + Left + Delete prints `delet`, and a four-byte
      document built with the arrows is checked against a digest computed here
      and then read back by a second program. Honest scope: no Insert, no
      Shift-selection, no word motion, no paging keys.
- [x] **a boot that does not burn KVM's exits** (v0.1.57). Two init waits were
      poll loops sized for a CPU where a register read is free: the e1000 link
      reset (5,000,000 MMIO reads) and the 8042 drain (1,000,000 `io_wait()`
      polls). Under KVM every one is a VM exit, and boot took 61 s instead of
      ~7 s. Both are bounded now (1,000 paused polls; 10,000 with a one-look
      `kb_try_read()`), measured at 5.6/5.8 s on two nested-KVM runs with QEMU
      10.1.5. No capability changed: the `sendkey` and TX-probe proofs still
      pass.
- [x] **a wallpaper that moves** (v0.1.58). The cached bloom drifts at 5 px/s on
      the PIT clock, copied shifted in two clipped pieces so the wrap costs two
      blits rather than a redraw; the idle loop asks `desktop_wants_frame()`.
      Those frames are logged `[ambient]`, and the damage tests exclude them so
      a background frame can never be credited to the click being measured. The
      motion scenario takes two screendumps a second apart and fails on equal
      bytes, requires two distinct phases, then types a command to prove input
      still flows.
- [x] **window and menu transitions** (v0.1.59). A program window slides up
      over 180 ms and the start menu slides in from the left over 120 ms, on
      the same PIT clock through `desktop_wants_frame()`. Only the paint is
      displaced — stored geometry and hit-testing stay final, so a click during
      the motion lands where the window will be. Frames are labelled `[anim]`
      and excluded from damage measurements like `[ambient]`. The kernel logs
      start/done ticks (`done > start`) and the test requires an `[anim]` flip
      between them plus differing desktop/menu/window screendumps. The menu
      closes instantly; minimise/maximise/close motion and vsync are not here.
- [x] **prompt-time `SET` and `TYPE`**, the two cmd verbs a person types at the
      keyboard. Landed in v0.1.38 on the `execute()` path: `do_set(work, who)`
      is shared with the batch reader (`"batch"`/`"prompt"` tag the transcript),
      so `set name=value` folds the name to upper case and a bare `set` lists the
      environment; `do_type` opens through `vfs_open` and dumps the file's exact
      bytes to the serial log. Proven by the `promptset` scenario (definition,
      listing, malformed refusal, the byte-for-byte dump, missing-file refusal).
      Still not done: `%VAR%` expansion on a *typed* line (a caret escape must
      land first), and `CD`/`MKDIR` (`MOVE` landed in v0.1.42).
- [x] **prompt-time `%VAR%` expansion** on a *typed* line. Landed in v0.1.39:
      `prompt_expand()` runs at the top of `execute()` before the built-ins and
      `run_line`, so `echo %pz%` after `set pz=bonjour` dispatches `echo bonjour`
      the way cmd expands before running. Unlike the batch reader, an *undefined*
      name stays literal, which is exactly what keeps a typed
      `save script a … echo %x%` writing `%x%` into the file (batch2 stays green).
      The kernel logs `shell: prompt exec '<resolved>'` only when a defined name
      substituted; the `promptvar` scenario proves the substitution and, by a
      count check, that `echo %nope%` writes no exec row. Still not done: the
      caret (`^`) escape that lets a literal percent survive a *defined*
      expansion — and `CD`/`MKDIR` (`MOVE` landed in v0.1.42).
- [x] **cmd's caret escape** on typed and scripted lines. Landed in v0.1.40:
      `^` consumes itself and emits the next character literally, and because it
      is handled before the `%` scanner a `^%` can never start a reference — so
      `echo ^%pz%` prints `%pz%` even with `pz` set, and `echo a^b` becomes
      `echo ab`. Added to both `prompt_expand()` and the batch reader's
      `bat_expand()`. The kernel already mapped scancode `0x07` + shift to `^`;
      the harness `KEYMAP` gained `"^": "shift-6"`, the same QMP chord path that
      delivers `%`. Proven by the `caret` scenario. Still not done: cmd's
      doubled caret inside a batch file and its quoting interaction — and
      `CD`/`MKDIR` (`MOVE` landed in v0.1.42).
- [x] **the boot test keys on the guest, not a clock** (v0.1.41). The two CI
      flakes — `UEFI log missing: [exit] code 9 pid` at v0.1.23, the same line on
      the v0.1.40 push — were never WindClone's: the boot checks SIGTERM-killed
      QEMU at a fixed wall and grepped whatever had flushed by then, so a slow
      runner truncated the tail of the demo. The kernel now prints
      `boot: startup demo complete` when its synchronous demo is fully written,
      and `tools/tests/local-test.sh` waits for that (plus the last interactive marker)
      before quitting QEMU through the monitor, which flushes the serial file.
      This is what makes a green tag build mean the same thing on every machine —
      the reliability the whole release train rests on.
- [x] **`MOVE` as a built-in** (v0.1.42). The verb cmd users reach for next, and
      the one that is *not* a rename: `vfs_rename` answers `WC_EEXIST` when the
      destination name is taken and `REN` reports that refusal, while Windows
      `move` overwrites. `cmd_move` tries the rename whole first — the only way a
      refused move can promise the source never moved — and only after that
      attempt proves the name occupied does it `vfs_remove` the destination and
      retry, logging `(replaced existing)`. Built from the two VFS primitives
      v0.1.32 already shipped: no new syscall, no ABI change. `/Y` is skipped
      case-insensitively so a script's switch is never read as the source name.
      The `move` scenario proves the arithmetic rather than the sentence: after
      two real copies, a move onto a free name holds the entry count and a move
      onto the taken name drops it by exactly one — the overwritten file is gone,
      not shadowed — plus both refusals (`no such file`, `the archive is
      read-only`).
- [x] **`/bin/fc` — File Compare with the exit code as the verdict** (v0.1.43).
      `fc` reads two files through the VFS, compares them byte-for-byte, reports
      sizes and FNV-1a digests, and exits 0 (identical), 1 (different, with the
      first-difference byte and line), or 2 (refused: unreadable, past FC_MAX,
      or wrong argument count). The `fc` scenario tests archive-vs-store copy
      equality, a single-letter equal-length difference (byte 25 line 1), a
      two-line script difference (byte 16 line 2), a proper-prefix size mismatch
      (byte 4 line 2), and all three refusal paths. Two harness limits shaped the
      test: the shell's 61-char input buffer and `USER_ARG_MAX = 16` both truncate
      a long command silently, making "differing" files identical when the
      discriminating word falls past the cut. The `count_lines` helper in fc.c
      included a trailing partial line, which double-counted the +1 used for
      1-based line numbering — replaced by a direct newline count.
- [x] **`/bin/find` — cmd's string search, count cross-checked** (v0.1.44).
      `find` prints every line of a file that carries a piece of text and lets
      the exit code say whether any line did (0 found, 1 none, 2 refused). It
      reuses the same slurp path fc proved, so a search reaches both archive and
      store. cmd's switches are honoured where they are cheap: /i folds ASCII
      case (the specimen has 1 lowercase `answer` line but 2 once `#define ANSWER`
      joins), /n prefixes the 1-based line number, /v inverts to the non-matching
      lines. The harness computes the expected counts in Python from the raw bytes
      rather than trusting the program's own arithmetic. A store file of hand-built
      content ("one\ntwo\nthree\ntwo\n") proves /n two (hits lines 2 and 4) and
      /v two (lines 1 and 3 lack it). The three refusals — no file, unopenable
      name, too-big ELF — exit 2 and stop the run; they never silently skip a
      file. The flag grammar is `/` + one letter exactly, same rule as fc.
- [x] **`/bin/sort` — cmd's File Sort, the order cross-checked** (v0.1.45).
      `sort` reads a file through the same VFS open(), splits it into lines, and
      prints them in byte order; `/r` reads the same result backwards. The claim
      is an order, so the harness sorts the exact lines in Python and chains the
      assertions to prove the sequence, pinning two comparator branches (lines
      differing early, and the prefix rule where `ab` precedes `abc`). A second
      ceiling `SORT_LINES` (32) bounds the O(n²) reorder independently of the byte
      cap — the 55-line specimen source is refused with its count, never
      half-sorted. Refusals all exit 2: too many lines, a too-big ELF, an
      unopenable name, a command line with no file. A plain byte compare, not
      cmd's locale collation (a libc-less kernel cannot honour that honestly);
      the harness applies the same rule so the agreement is arithmetic.
- [x] **`/bin/certutil` — cmd's hash tool, the digest cross-checked** (v0.1.46).
      `certutil -hashfile <f>` folds a 64-byte block at a time into a 32-byte
      SHA-256 chaining value, so it streams any file the store opens and prints
      the same 64 hex digits Windows prints — the exact tool used to verify this
      project's own ISO. Because a wrong SHA-256 still looks plausible, the
      harness recomputes the digest with Python's `hashlib` over the bytes `save`
      wrote *and* over the 1874-byte archive specimen (29 whole blocks plus a
      tail, proving the block-chaining across many reads) and requires a digit-for-
      digit match. Only `sha256` is offered; another algorithm word is refused, and
      a broken switch, a missing file, a relative path, or an unreadable name each
      exit 2.
- [x] **`/bin/where` — cmd's finder, the path proven actionable** (v0.1.47).
      `where <name>` walks the archive through the same `getdirent` enumeration
      the start menu performs and prints each match's full path raw, the form
      `open()` takes — because a path is meant to be consumed by the next
      command. The oracle is the build system: the harness reads `USER_BINS`
      from the Makefile and requires the live guest to find every program by
      name, then hands `where`'s own printed path to `certutil`, which digests
      it. Unknown names get Windows' own `INFO: Could not find files for the
      given pattern(s).` and exit 1; a hit among misses exits 0; no criteria, a
      switch, and a path-shaped pattern each exit 2. Matching is exact and
      case-insensitive, as cmd's file matching has always been.
- [x] **`/bin/date` — cmd's clock through SYS_RTC, the 15th syscall** (v0.1.48).
      `date /t` prints cmd's exact en-US line — `The current date is:
      Fri 08/21/2026` — read from the CMOS chip through the fifteenth numbered
      syscall. The chip stores two year digits and the driver refuses to guess
      the century, so the program declares the POSIX 00..69 → 20xx window and
      the test pins the rule by arithmetic: the harness re-computes the weekday
      with Python's calendar over the seeded clock and demands the exact string
      — a wrong century is a wrong weekday. Bare `date` prompts cmd's line; an
      empty Enter changes nothing and exits 0; a typed date is echoed back and
      refused with exit 1, because writing CMOS is ring-0 work this border
      denies on purpose. Anything but `/t` after a slash is answered
      `Invalid parameter - x`, the way cmd's builtins answer one.
- [x] **`/bin/time` — cmd's clock, proved to be advancing** (v0.1.49).
      `time /t` answers the short form and stops; bare `time` answers the long
      form and prompts `Enter the new time:`, exactly cmd's two shapes. The
      claim is that the answer is *live*, and the window is built from the log
      instead of from the test's opinion: the boot line holds the chip's own
      decoded instant and the uptime lines hold how long the guest has run, so
      the program must land between the seed and the seed plus that elapsed
      time — a program replaying the boot line fails the top bound, and so does
      a clock running fast. The short form is checked at minute granularity
      because HH:MM truncates seconds away. cmd's fractional hundredths are
      missing on purpose: the chip answers once a second and `.00` would be an
      invented precision. A typed time comes back echoed and refused with exit 1
      (writing the chip is ring-0 work), which also proves a shifted `:` reaches
      the guest; a switch that is not `/t` is `Invalid parameter - x`.
- [x] **`%DATE%` and `%TIME%` — the clock's two dynamic variables** (v0.1.50).
      A copied `.bat` reaches for these two before it reaches for anything else,
      and they are not stored variables: cmd formats them at the moment the shell
      expands the reference. The RTC driver now does the formatting
      (`rtc_fmt_date` → `Fri 08/21/2026`, `rtc_fmt_time` → `05:37:16`) and both
      expanders — the batch reader's and the prompt's — consult the clock *before*
      the environment, which is the exact behaviour that matters: `SET DATE=x`
      succeeds, appears in the `set` listing, and still does not change what
      `%DATE%` prints. No new syscall and no new program, so the start menu's
      32-row ceiling is untouched. The date is asserted digit-for-digit against
      the seeded CMOS and against what `/bin/date` prints for the same instant
      (two copies of the century rule now exist, and the required agreement is
      what keeps the second honest); the time is asserted inside the
      seed-plus-uptime window, on the typed path and from inside a script that
      tried to pin it. The caret earns a new role: an unescaped `%time%` typed
      into a `save` line now expands on the way to the file, so scripts are
      written with `^%time%` and the writer's byte count proves the reference
      arrived as a reference.
- [x] **`%VAR:~offset,length%` — derived variables, clock included** (v0.1.51).
      The grammar a real `.bat` uses to trim a value, and the trimming people
      actually write is aimed at the clock: `%DATE:~0,3%` for the weekday alone,
      `%TIME:~0,5%` to drop the hundredths. So the slice is applied to whatever
      the bare name would have produced — dynamic names included — rather than
      only to the stored environment. Offset only, offset and length, a negative
      offset counting back from the end and a negative length counting back from
      where the offset started all behave as cmd documents them; an offset past
      the end is an empty answer, and an operand that is not a number is refused,
      which leaves the reference literal at the prompt (a hole in a typed line is
      worse than the line coming back unchanged) and dropped inside a script. A
      colon with no tilde after it stays part of the name, since cmd reads
      `%A:B%` as a variable called `A:B`. No new syscall, program or start-menu
      row: this is grammar in the two expanders. It did need two keystrokes the
      test harness had never sent, `,` and `~` — the kernel already decoded both,
      so the gap was in the scenario and not in the OS.
- [x] **`%ERRORLEVEL%` — the code the last program came back with** (v0.1.52).
      cmd's third written name, and the only one of the three that is not a
      format: the scheduler's reaper hands the code it has just logged up to the
      shell, and the shell answers it as a dynamic name — so a stored
      `SET ERRORLEVEL=7` is accepted, listed, and then ignored, and the release
      before's slice grammar works on it (`%ERRORLEVEL:~1,3%` is `009`). Two
      numbers are chosen rather than measured: 9009 for a command that never
      became a process, cmd's "is not recognized" code, and 8 for a spawn the
      table refused. One difference from a real machine is stated rather than
      hidden: cmd's `echo` is internal and leaves the level alone, while the
      reader here is `/bin/echo`, a program that returns 0 — which is exactly what
      cmd does after an external command, so the level is "what the last *program*
      returned" and a test must wait for that program's own exit row before
      establishing the next number. `IF ERRORLEVEL n`, the branch the number
      exists for, landed one release later, in v0.1.53.
- [x] **`IF <cond> <cmd>` — the branch** (v0.1.53). cmd's three conditions, read
      in the order cmd reads them: `a == b` on text, `EXIST path` answered through
      the same `vfs_exists` the loader uses, and `ERRORLEVEL n` meaning *at least*
      n — the form a script uses to ask "did something just fail", and the reason
      the release before exists. `/I` folds a compare and `NOT` turns the answer
      around, and they stack in cmd's order (`IF /I NOT ...`). It sits on both
      paths a line can arrive on, and the line reaches it after `@` and after
      `%expansion%`, so a condition compares values rather than names; on a yes
      the line is rewritten to its own tail and handed to the dispatcher a typed
      command would have used, which means the built-ins, the programs, and a
      script's own command count all see one ordinary line. A condition that is
      not one (`if hello echo x`) is refused in the transcript and on the screen
      instead of guessed at. What was *not* here is the second command, and the
      rest of cmd's grammar after it:
      `DEFINED`, `FOR`, redirection, pipes and labels. (`FOR` landed in v0.1.55,
      labels and `GOTO` in v0.1.56.)
      And a limit worth naming: this store has flat names, so `EXIST` answers
      about a file, never about a directory.
- [x] **`IF <cond> <then> ELSE <else>` — the branch's second command** (v0.1.54).
      The no-branch, on the typed and the scripted path alike. `ELSE` is matched as
      a word — a whole token with non-space text after it — so `if %x% == hello
      echo else` prints the word rather than branching to nothing, and it is
      case-folded like every cmd keyword. The line is split into its two commands
      whether or not this condition takes the second one, so a script always means
      the same thing regardless of the answer. A false branch copies its command
      into the line and reports the same verdict a true one does, so the existing
      dispatch is untouched and a script still counts one command run for the whole
      line. The transcript gained `shell: <who> else '<cmd>'`, emitted only when
      that command is the one that runs, because a launch row cannot distinguish
      `echo y` from `echo n` — both arrive, both exit 0. `NOT`, `EXIST` and
      `ERRORLEVEL` all take the second command, proven by counting program starts
      across a barrier. Not here: the multi-line block form, which needs a parser
      that can hold a line break.
- [x] **`FOR %I IN (…) DO <cmd>` — the loop** (v0.1.55). `%%I` in a script and
      `%I` at the prompt are one parser because the batch reader folds `%%` to
      `%` as cmd's escape (which also fixed two `%%I` on one line being read as
      one empty reference). The body is not interpreted by the loop: it goes back
      through the dispatcher a typed command uses, so `IF`, the batch built-ins
      and `/bin` programs all work inside it, and nesting is refused with a row.
      Every turn writes `shell: <who> for N '<item>' -> '<cmd>'`, so the
      substitution is in the transcript rather than inferred; the summary counts
      turns while `batch ran N commands` still counts programs. Empty lists run
      zero; `/L`, `/R`, `/F`, `/D`, a missing `IN`/`DO`/list, more than eight
      items and an over-long body are refusals. Not here: redirection, pipes,
      labels, and the `/L`/`/R`/`/F`/`/D` forms. (Labels and `GOTO` landed in
      v0.1.56.)
- [x] **`GOTO` and `:labels` — the jump** (v0.1.56). A `:name` line is a place,
      not a command: it is never echoed, never expanded, never handed to the
      dispatcher, and spends none of the sixteen-command budget. `GOTO name`
      moves the reader to the first matching label (case-insensitive, `goto
      :name` and `::name` accepted); `GOTO :EOF` ends the script. Jumps are
      steering too, so a second counter, `BAT_MAX_JUMPS` (32), bounds them — a
      `:spin`/`goto spin` script ends with `batch: goto stopped after 32 jumps`
      and a screen refusal rather than a wedged CPU. Every jump logs its label
      and destination line, every label reached logs its name, and `batch ran N`
      still counts programs. Whole-line only: a `GOTO` carried by an `IF` branch
      or a `FOR` body is refused by name, and a typed `goto` is refused at the
      prompt because there is no script to jump in. Not here: `CALL`, jumps into
      a `FOR` body, and the block form.
- [ ] **`CD`, `MKDIR`** as built-ins, so the prompt behaves like
      `cmd` for the remaining verbs a person actually types.
- [ ] **a small Python-language interpreter** (`/bin/python`) for pure-Python
      programs — ints, strings, lists, dicts, f-strings, functions, `import` of
      modules from the store. Proven by running a program the test also writes.
      This is the rung that answers "Python scripts run here", and it is worth
      reaching.
- [ ] **`pip`-shaped install of a *pure-Python* package**: fetch over the HTTP
      client that exists, unpack with the inflate (v0.1.35) and directory-aware
      extraction (v0.1.36) that both landed, put the
      modules on the import path, run against them. The set of packages this
      can serve is exactly the set that needs no C extension and no deep
      stdlib — and the release note will list which ones, with test output.
- [ ] **`file <path>` reports a PE**: machine, subsystem, DLL characteristics
      and imported names. Honest, useful, testable, and *not* execution.

PowerShell gets attempted only after the batch interpreter proves the
parse/execute loop, and only as a named subset of the syntax.

## Visual fidelity, themes and icons

Microsoft's Windows 11 wallpaper, icon set and fonts are copyrighted and not
redistributable; downloading them into this repository would make every ISO a
pirated one, and shipping them in a release under an MIT label would be worse
than inaccurate. The rule here: **original Windows-*style* art this project
draws itself**, matching layout, metrics and behaviour — the Fluent-shaped
rounded corners, the acrylic title bars, the centred taskbar and start layout
that are already in `desktop.c`. A user who owns the assets can put them in the
store at runtime; `fetch` and `/bin/imgview` (v0.1.34) are the two halves a
wallpaper setter needs, and that is the next visual increment.

## Hardware

Bluetooth, WiFi and GPU acceleration are driver stacks against real silicon,
and QEMU can only prove so much of each. They stay on
[`ROADMAP.md`](ROADMAP.md) and move at the speed of testable evidence — the
same order the NIC went: TX (v0.1.25), RX (v0.1.26), then ICMP/UDP/DHCP/TCP/
HTTP, then a package over it. A game like Minecraft is not a scope item here;
a 3D-accelerated guest needs a GPU driver and a command buffer before any
version of that sentence is true.

## VirtualBox

[`tools/vm/virtualbox/create-windclone-vm.cmd`](../../tools/vm/virtualbox/create-windclone-vm.cmd)
builds the VM with the settings WindClone actually needs, and every choice in it
is a fact about this OS rather than a default:

* **no virtual hard disk** — there is no block-device driver, so the only
  writable store is tmpfs and a disk would be an object the guest cannot touch;
* **DVD = the hybrid ISO**, booted first, which is how Limine's MBR entry works;
* **NIC model 82540EM** — that *is* the e1000 the kernel drives, so the guest's
  ARP/DHCP/TCP path is speaking to a chip it knows instead of one it will never
  find;
* **UART0 = COM1 at 0x3F8, logged to a host file**, so a VirtualBox boot
  produces the same serial transcript the QEMU suite greps;
* PS/2 mouse and keyboard, `--memory 512`, no audio, no USB.

Boot it with `VBoxManage startvm WindClone`, or `--type headless` and read the
serial file. UEFI is a documented one-line switch (`--firmware efi`), because CI
already boots this same image through OVMF.

What will **not** work in VirtualBox, said before anyone discovers it: nothing
can be installed or saved across a reboot (no disk driver), the guest's network
reaches VirtualBox's NAT but has no TLS and no DNS, and the emulated display is
a framebuffer the kernel has not met before — the QEMU suite, not this script,
is the authoritative test of what boots.

## What "done" means here

A release ships only when the headless suite passes: the ISO builds, the guest
boots, the scenario types the commands, and the serial log contains the bytes we
said it would. That is what separates an OS that is daily-drivable from a demo
that looks like one, and it is the standard this project will not trade its
honesty against.
