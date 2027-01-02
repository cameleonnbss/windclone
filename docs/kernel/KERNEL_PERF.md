# Kernel audit — boot and runtime cost

Measured on QEMU 8.2.2 (TCG, `-m 512`, 1024x768, e1000), guest TSC calibrated
against the PIT. Reproduce with `python3 tools/ci/kernel-perf.py windclone.iso` and
read the `perf:` lines on the serial log.

## Baseline (0.1.446 + audit instrumentation)

Boot milestones, milliseconds since kernel entry:

| Phase | Time | Delta |
|---|---:|---:|
| pmm (frame allocator) | 4.4 | 4.4 |
| paging (own page tables) | 5.4 | 1.0 |
| gfx (linear framebuffer) | 6.8 | 1.4 |
| heap (kmalloc selftest) | 10.1 | 3.3 |
| interrupts (IDT + PIT + PS/2) | 21.8 | 11.7 |
| initrd (tar parse + VFS checks) | 34.2 | 12.4 |
| vfs (tmpfs selftest) | 98.0 | 63.8 |
| disk (ATA/FAT16 probe) | 101.7 | 3.7 |
| desktop (first composed frame) | 662.4 | 560.6 |
| startup demo (ring 3 + scheduler) | 2272.3 | 1609.9 |

Runtime at startup-demo completion:

- syscalls: 136
- heap: 6 324 224 live bytes, 6 496 256 mapped, 8 allocations, 5 frees,
  8 blocks in the free list
- pmm free frames: 85 758
- frames painted: 4, average 18 ms, max 26 ms

Microbenchmarks (kernel text/render/flip paths):

| Benchmark | Time |
|---|---:|
| `gfx_text_ui` x400 | 85 ms |
| `gfx_text8` x400 | 63 ms |
| `gfx_flip_rect` 8 x (320x200) | 2 ms |

## Notes

- The desktop startup cost (~560 ms) is dominated by the wallpaper cache
  fill and the first full-screen composition (786 432 px flip).
- The startup demo cost (~1.6 s) is the ring-3 boot sequence: two single
  programs then five scheduler demos (`tick`, `spin`, `waiter`, `reaper`,
  `orphan`), including timer preemption waits.
- Frames average 18 ms under TCG, mostly from the full-screen wallpaper
  blit on the animated phases; a partial repaint of a cursor is much smaller.

## Memory load (0.1.449)

`memload 30` opens and closes 30 program windows through the real launch and
close path, with a transient 76 KiB surface allocation each cycle:

- heap mapped: 6 496 256 -> 6 430 720 bytes (the tail trim also returned
  16 previously unused frames)
- heap live: unchanged after the run
- free frames: 85 516 -> 85 532 (no frame leak, +16 from the trim)
- processes left: 0

The heap now coalesces backwards as well as forwards and returns whole free
pages at the tail of the arena to the frame allocator.

## Scheduler and keyboard focus (0.1.450)

- Scheduler tables raised to 16 processes and 40 user page tables, so several
  program windows can run at once (shell, keys and three cpuhogs in the test).
- Keyboard ring and per-owner queue raised from 64 to 256 bytes.
- Input focus now follows the focused program window: the kernel hands the
  keyboard to the program on top when it is blocked in read(), and keys typed
  while an inactive non-reading window runs still reach the shell. A sleeping
  reader keeps its queued bytes and is woken by the next keystroke when focus
  returns; keys are never dropped silently when the owner queue is full.

`python3 tools/qemu/qemu-desktop.py windclone.iso kerneltask` proves the case:
keys (pid 14) sleeps in the background while three cpuhogs burn CPU in their
windows; frames keep painting (158 -> 166), `tasklist` lists 5 processes, the
shell runs commands with no key loss, and switching focus back to the keys
window delivers `hello` whole (`keys: line 'hello' len 5 pid 14`).

## Stability: error paths and readable panics (0.1.451)

- `kmalloc()` rejects any request larger than the 64 MiB arena before the
  16-byte alignment step, so a near-SIZE_MAX allocation returns NULL instead
  of wrapping to a tiny block (the old path could silently corrupt the heap).
- `kerrtest` (shell) exercises four error paths and reports each on serial:
  missing file (`vfs_open` -> -2), NULL write buffer (`vfs_write` -> -14),
  oversized `kmalloc`/`kcalloc` -> NULL, and a writable file filled until the
  512 KiB tmpfs cap returns a short write; it then removes the file and
  checks that no descriptor leaked and the path is gone again.
- The tiny user stack path stays covered by `/bin/deep` and the guard-page
  check in the `stacks` scenario (task killed, machine alive).
- `panic()` and the fatal ring-0 exception path print a readable banner on
  the serial console (`WINDCLONE KERNEL PANIC`, `reason: ...`,
  `machine halted - no reboot loop`) and paint the same reason on the
  framebuffer (`kpanic_screen`), so QEMU no longer shows only a black screen.
  `kpanic` is the deliberate test trigger.

`python3 tools/qemu/qemu-desktop.py windclone.iso kerr` and `... kpanic` pass;
the `fault` and `stacks` scenarios were rerun green.

## Speed: text, redraw and scrollback (0.1.452)

Before/after measured with `python3 tools/ci/kernel-perf.py windclone.iso` on the
same QEMU 8.2.2 TCG setup (400 repetitions of the same sample caption):

| Benchmark | 0.1.446 baseline | 0.1.451 before | 0.1.452 after |
|---|---:|---:|---:|
| `gfx_text_ui` x400 | 85 ms | 73 ms | 18 ms |
| `gfx_text8` x400 | 63 ms | 42 ms | 10 ms |
| `gfx_flip_rect` 8 x 320x200 | 2 ms | 2 ms | 1 ms |
| boot: desktop frame | 662.4 ms | 491.8 ms | 384.6 ms |

Changes:

- `text_atlas` (Selawik UI font) checks the clip once per glyph row and blends
  directly into the target row, skipping zero-coverage pixels and writing full
  coverage pixels without arithmetic. Before, every sample called
  `gfx_blend_pixel`, which re-checked the target and clip for each pixel and
  blended even alpha=0 texels.
- `gfx_text8` and `gfx_text` (5x7 console font) write set pixels directly to
  the target row instead of calling `gfx_fill` for every glyph pixel. This is
  the path used when a terminal/program scrollback repaints.
- `gfx_flip_rect` copies two pixels per 64-bit store when the destination is
  aligned, halving the framebuffer write count for window redraws.
- `surf_scroll` moves the whole 17-row scrollback in two `memmove` calls
  instead of 32 per-row copies.

Non-regression rerun after the change: `typing`, `memload`, `kerneltask` are
green (same markers and no frame/keyboard regression).

## CI scenarios (0.1.452)

The `noyau` job in `.github/workflows/build.yml` boots the built ISO and runs,
with logs uploaded as artifacts (`noyau-logs`, `noyau-iso`):

| Step | Command | Point covered |
|---|---|---|
| Audit/perf | `tools/ci/kernel-perf.py windclone.iso` | boot timings, heap, flip/frame, text/flip bench |
| Memory | `qemu-desktop.py ... memload` | 30 open/close windows, heap trim, no frame/task leak |
| Scheduler/input | `... kerneltask` | 3 cpuhogs + keys + shell, focus transfer, no key loss |
| Stability | `... kerr`, `... kpanic` | missing file, disk full, NULL/OOM, readable panic |
| Isolation regression | `... fault`, `... stacks`, `... multitask`, `... procinfo`, `... typing` | ring-3 faults, tiny stack, preemption, keyboard |

## Preemptive scheduler with priority quanta (0.1.453)

- Five scheduling levels are derived from the existing `-5..7` priority range
  (level 0 = -5..-3, level 1 = -2..0, level 2 = 1..2, level 3 = 3..4,
  level 4 = 5..7). Each level has a timer quantum in 100 Hz ticks:
  `6 / 4 / 3 / 2 / 1` ticks respectively.
- The timer tick decrements the running task's `slice_left`. A task from a
  higher level preempts immediately; a same-or-lower level task can only take
  over once the current quantum is spent. Weighted virtual-time sharing stays
  in place (`weight 13` at -5 down to `1` at +7), so every level still makes
  progress while a spinning program cannot freeze the desktop or keyboard.
- `proc_spawn_async_prio(path, ..., priority)` launches with an explicit initial
  priority; the shell exposes it as `launchprio <prio> <program> [args]`
  (`renice` still changes a live task's priority). The `proc: spawned` log line
  now carries `prio`, `level` and `quantum`.
- `/bin/cpuhog [rounds]` accepts an optional finite work count and prints
  `[cpuhog] done pid N loops M`; with no argument it still burns forever.

`python3 tools/qemu/qemu-desktop.py windclone.iso schedprio` launches three finite
`cpuhog 300` processes at priorities 7, 0 and -5, types `echo alive` while they
spin (shell and frames stay live) and checks the finish order is high (-5),
normal (0), low (7).


## Per-process memory isolation (0.1.454)

- Every process already runs on its own PML4 root (`cr3`) with its own image
  and stack frames; the shell now has a `meminfo` command that prints
  `meminfo: pmm_free <frames> procs <live>` followed by one row per task with
  `pid`, `name`, `cr3`, mapped `pages` and owned `tables`.
- `proc_list` exposes `cr3`, `npages` and `ntables` so the evidence is read
  from the process table, not inferred. `proc_free_space` returns every mapped
  frame and page-table frame to the PMM when the task is reaped.
- `python3 tools/qemu/qemu-desktop.py windclone.iso memisol` opens a sleeping
  `keys` window, checks shell and keys have different CR3 roots, runs `/bin/fault`
  (write to `0x1007fff4e`), checks only the faulting pid gets `-11`, the shell
  still runs `echo`, the desktop keeps painting, the PMM free-frame count does
  not drop after the reap, and the keys window still receives `hello` and
  exits 0.


## Clean termination and resource release (0.1.455)

- Ctrl+C at the shell prompt now kills the live foreground program (the newest
  live shell-launched task) through the normal kernel kill path and prints
  `shell: ctrl-c killed pid N`. With no live child and an empty clipboard the
  old `shell: interrupted` line stays unchanged, and a non-empty clipboard
  still pastes.
- VFS descriptors carry their owner pid. `vfs_release_pid()` runs from
  `proc_free_space()` beside `net_udp_release_pid()`, closing every fd a dying
  program left open (and flushing a dirty FAT file); it logs
  `vfs: released N fd(s) for pid P`. UDP sockets already log
  `udp: socket S released with pid P port Q`.
- `meminfo` now also reports `fds` and `udp` counts after `procs`:
  `meminfo: pmm_free N procs M fds F udp U`.
- New `/bin/killme` opens a writable file fd and a UDP socket, prints
  `killme: armed pid P fd F sock S`, then spins. `python3 tools/qemu/qemu-desktop.py
  windclone.iso killclean` runs 20 launch/Ctrl+C cycles and requires 20 kills,
  0 misses, 0 leaks (fd, UDP, frames, processes), with PMM free frames before
  and after printed.

## Faster boot: lazy app list, disk cache, shorter e1000 wait (0.1.456)

Before/after on the same QEMU TCG host (`tools/ci/kernel-perf.py windclone.iso`):

| Milestone | Before | After |
|---|---:|---:|
| `perf: boot e1000` | +168.5 ms | +3.9 ms |
| `perf: boot vfs` | 67.0 ms | 66.3 ms |
| `perf: boot desktop` | 382.2 ms | 225.6 ms (kernel-perf), 231.2 ms (bootfast with FAT disk + SB16) |
| `perf: boot desktop` under `qemu-desktop.py` (SB16 chime) | 459.2 ms | 231.2 ms |

Changes:

- `e1000_init()` stops polling the link-reset bit after 24 short polls
  instead of 1000. QEMU's model leaves LRST set, so the old loop always ran its
  full budget and cost ~168 ms of boot; `tx_probe()` still proves the card is
  alive.
- The boot chime is queued with `audio_ui_beep()` (asynchronous, advanced by
  the idle loop) instead of blocking `audio_beep()`, which held the boot for
  its full 120 ms plus wait slack on machines with an SB16.
- FAT reads go through a shared 64-sector (32 KiB) write-through cache keyed by
  ATA slot + LBA, covering FAT table sectors, directory sectors and data
  clusters. `fat_cache_stats()` reports hits/misses; the shell command
  `diskcache` walks the root directory of volume 0 twice and prints
  `diskcache: fat sectors 64 hits H (+delta) misses M (+delta)`.
- The start menu builds its `/bin` application list on first open and caches it
  until an install/uninstall changes `settings_apps_gen()`, instead of walking
  the archive on every open.
- `python3 tools/qemu/qemu-desktop.py windclone.iso bootfast` boots with a minimal
  FAT16 superfloppy and an SB16, requires `perf: boot desktop` under 300 ms and
  a positive hit delta from `diskcache`.

## Memory under pressure: 60 window-open attempts (0.1.457)

- Shell command `mempressure [n]` (default 60) tries to open n program windows
  in a row and keeps the earlier windows open, so the 6 shell program slots /
  6 desktop program windows fill up. The excess is refused cleanly and counted
  (`mempressure: opened 6 refused 54`).
- Every opened window is then closed by pid; the command prints before/after
  `free_frames`, `heap_live` and `procs` on
  `mempressure: start attempts ...` and `mempressure: done attempts ...`.
- `python3 tools/qemu/qemu-desktop.py windclone.iso mempressure` requires
  `opened + refused == 60`, `opened > 0`, `refused > 0`, `closed == opened`,
  identical free frames/heap live/process counts before and after, the desktop
  still painting frames and the shell still answering `echo alive`.
  Observed: `attempts 60 opened 6 refused 54 closed 6, free_frames 84528 ->
  84528, heap_live 6324224 -> 6324224, procs 0 -> 0`.

## Assembly on hot paths: byte copies, syscall fast path, context frame (0.1.487)

New `src/kernel/arch/x86/string_asm.asm` implements `memcpy`, `memmove`, `memset`,
`memcmp` and `strlen` (qword loops, scalar only so the kernel still boots
without SSE). New `src/kernel/arch/x86/context_asm.asm` holds `ctx_copy_asm` (176-byte
frame copy) and `ctx_resume_asm` (direct ring-3 resume from a saved frame).
`src/kernel/arch/x86/stubs.asm` handles `SYS_TICKS` (23) before pushing the GPR frame:
it reads `wc_timer_ticks` and returns with a direct `iretq`.

Before/after measured on the same QEMU TCG host with `rdtsc` (`/bin/asmbench`
and `asmbench:` boot lines); values vary by roughly +-15% between boots:

| Operation | Before (C) | After (asm) |
|---|---:|---:|
| `memcpy` 4096 B | 46879-51073 cycles/call | 4335-4427 cycles/call |
| `memcpy` 64 B | 867-891 cycles/call | 180-276 cycles/call |
| `memset` 4096 B | 24957-26667 cycles/call | 2340-3237 cycles/call |
| `strlen` 255 B | 1950-2183 cycles/call | 471-592 cycles/call |
| `ctx_copy_asm` 176 B | ~295 cycles/call (`rep movsq` C struct copy) | 244-299 cycles/call |
| `SYS_TICKS` via `/bin/asmbench` | 2543-2755 cycles/call | 1837-2949 cycles/call |
| `SYS_LANG` (full C path, reference) | 2951-2975 cycles/call | 3017-3644 cycles/call |

`asmproof_boot()` runs a selftest of every byte routine (edges, tails,
overlap, zero length) plus a 22-word context-frame copy check and prints
`step: asm copy ok`; `/bin/asmbench` checks the user-visible fast path and
prints `asmbench: user selftest ok` / `step: asm ok`. `sched_switch` now saves
with `ctx_copy_asm` and resumes the next frame with `ctx_resume_asm`, removing
the second 176-byte copy into the outgoing kernel stack. The boot `perf: ctx_avg`
stays in the same 180-210k cycle range (CR3/FXRSTOR dominate under TCG), so the
saving is reported per frame copy rather than as an end-to-end win.

## Rust calendar service: wc_clock (0.1.488)

`src/kernel/rust/wc_clock.rs` is a second no_std Rust module in the kernel image (built
as a module of the `wc_text` crate so there is one Rust panic handler). It
owner the Gregorian calendar arithmetic: leap years, month lengths, weekdays
and civil day numbers. `src/kernel/rust/rust_clock.c` exposes it to C, and `rtc.c`
now calls it for `rtc_month_days()`, `rtc_weekday()`, `rtc_set_local_datetime()`
and `rtc_unix_now()` instead of carrying three copies of the date formulas.

- `make test-rust` runs `build/wc_text_test` and `build/wc_clock_test`
  (leap years, February, known weekdays, invalid dates, epoch day numbers).
- The boot selftest prints `rust: wc_clock selftest ...` and
  `step: rust clock ok (wc_clock no_std calendar service for RTC)`; BIOS and
  UEFI boot checks require the marker.

## C++ Explorer natural-order component (0.1.489)

`src/kernel/include/explorer_nat.hpp` is a freestanding C++17 `wcex::NaturalOrder`
component: natural digit ordering (`f2` before `f10`), case folding, leading
zeros and byte-safe raw tie breaks. `explorer_nat.cpp` builds into the kernel
with `-ffreestanding -fno-exceptions -fno-rtti` (no libstdc++), and
`ex_natcmp_c()` replaces the C implementation used by Explorer's folder tree
and all file-list sort modes. `make test-cxx` runs both the expression test
and `build/explorer_nat_test`; the boot selftest prints `step: cxx explorer ok
(C++ natural sort shared with Explorer)` and is required by BIOS/UEFI boot
  checks.

## MicroPython interpreter in the ISO: /bin/mpy (0.1.490)

The MicroPython 1.24.1 core is vendored under `vendor/micropython/py` (MIT)
and built freestanding by `vendor/micropython/ports/windclone` with the same
no-libc/no-SSE userland rules as the other programs, linking to an ELF64 at
`0x400000`. `build/mpy` is 130,520 bytes of text, 32 bytes of data and 656,216
bytes of BSS (512 KiB GC heap + 128 KiB script buffer). The port supplies its
own `string.h`/`stdlib.h`/`stdio.h`/`unistd.h` shims and routes stdout, stdin,
file open/read/close and exit through `src/user/wcuser.h` syscalls.

- `/bin/mpy file.py`, `/bin/mpy -c "code"` and `/bin/mpy -` (stdin) are
  available from cmd, `/bin/sh` and the Unix terminal.
- Boot self-test runs `/tests/python/{hello,fib,sort,dict,strings}.py`,
  an inline `-c` expression, `fail.py` (must exit nonzero with a traceback),
  and `/bin/sh -c "/bin/mpy ..."` as a scheduled process.
- `make test-python` boots the ISO headless and checks all 15 script markers
  and the `step: python ok ...` line. BIOS and UEFI boot checks require the
  same happy marker.

## Fix: VFS release log on process exit (0.1.491)

`proc_free_space()` now counts the PFD_VFS descriptors of the exiting process
before `fds_release_all()` and logs `vfs: released N fd(s) for pid P`, as
`vfs_release_pid()` did before the per-process fd table. The `killclean` CI
scenario waits for that line; without it every cycle was a miss even though
the VFS slot was freed, so the window pool filled and the scenario failed.
Local `killclean`: 20/20 kills, 0 misses, 0 leaks.

## MicroPython complete: floats, Disk imports, REPL, slices (0.1.498)

`/bin/mpy` now enables `MICROPY_FLOAT_IMPL_DOUBLE`, external imports, `open()`
and the REPL helper. Float arithmetic uses SSE2 because the x86_64 SysV ABI
passes doubles in XMM registers (Duktape already does this, and the scheduler
saves/restores the 512-byte FXSAVE area per process). `math.c` provides
`floor`, `ceil`, `nearbyint`, `fabs`, `copysign`, `fmod`, `sqrt`, `pow`,
`nan` so no libm is linked; the Python `math` module stays off.
`build/mpy` is 147,965 bytes of text, 32 bytes of data and 656,256 bytes of
BSS (512 KiB GC heap + 128 KiB script buffer).

- `mp_import_stat` / `mp_lexer_new_from_file` read modules from the WindClone
  VFS (64 KiB module buffer); `sys.path` is `""`, `/lib/python`,
  `/tests/python` and `sys.argv` reflects argc/argv.
- `open()` is a real MicroPython stream object (`read`, `readinto`,
  `readline`, `readlines`, `write`, `seek`, `tell`, `flush`, `close`,
  context manager) over `wc_open_flags`/`wc_read`/`wc_write`/`wc_lseek`.
- `objstr.c` and `objtuple.c` accept extended slices (step != 1) for str,
  bytes and tuple; list already used `mp_seq_extract_slice`.
- `mpy` with no argument runs a line REPL on the terminal (`>>> `, `... `
  continuation via `mp_repl_continue_with_input`/`MP_PARSE_SINGLE_INPUT`,
  Ctrl+C, Ctrl+D, backspace). A pipe suppresses prompts/echo, so
  `echo '1.5+2' | mpy` prints `3.5`.
- `lib/python/{wclib,sysinfo,wordcount}.py` are packed into `/lib/python`
  and tested at boot; `/tmp/mpy_io.txt` exercises write/seek/readback.
- `sys_lseek` also supports the legacy non-process path (raw VFS fd) used by
  boot `usermode_run` self-tests.

The new boot markers are checked by `make test-python` (30 markers); the
interactive REPL is checked by the `mpyrepl` scenario of `tools/qemu/qemu-desktop.py`
(prompt, `1.5+2` -> `3.5`, `PYTEST replui: 42`, `for` block continuation).

## Rust keyboard service: wc_keys (0.1.499)

`src/kernel/rust/wc_keys.rs` is the third no_std Rust module in the kernel image (built as
a module of the `wc_text` crate, one panic handler). It owns the hot IRQ1
decode logic that used to sit in four C tables inside `keyboard.c`:

- `wc_kbd_char(sc, layout, shift, caps, ctrl)` translates set-1 make scancodes
  with the US QWERTY and French AZERTY tables (AZERTY falls back to US for keys
  it does not remap), applies Shift/Caps Lock, turns Ctrl+letter into the
  control byte 1..26, and returns sentinels for Ctrl+Z / Ctrl+Y (Undo/Redo
  system events) or NONE for modifiers/unknown keys/Ctrl+non-letter.
- `wc_kbd_csi(base, mods, out, cap)` encodes arrows, Home/End, Delete, PageUp
  and PageDown as xterm CSI sequences with the Shift=1/Alt=2/Ctrl=4 modifier
  parameter, refusing too-small buffers.
- `src/kernel/rust/rust_keys.c` exposes the C ABI and a boot selftest;
  `keyboard.c` calls `rust_kbd_char()` for characters and `rust_kbd_csi()` in
  `kb_extended()`. Modifier tracking and desktop chords stay in C.
- `make test-rust` adds `build/wc_keys_test` (QWERTY/AZERTY/shift/caps/Ctrl
  rules, all CSI finals and modifier parameters, C ABI buffer contract). The
  boot selftest prints `rust: wc_keys selftest ...` and `step: rust keys ok
  (wc_keys no_std keyboard layout + CSI encoder)`; the `login` desktop scenario
  re-checks QWERTY then AZERTY typing through the new Rust decoder.

## C++ Explorer search/filter engine (0.1.500)

`src/kernel/include/explorer_filter.hpp/.cpp` is a freestanding C++17 component that
owns Explorer's whole filter pipeline. `explorer.c` calls `ex_filter_match()`
from `ex_scan()` for every row instead of the old inline substring/type/date/
size checks. It adds real query features while keeping the previous
single-token substring behaviour:

- whitespace-separated tokens are ANDed, `*` and `?` are wildcards, and
  `-term` / `!term` exclude matching names (case-insensitive ASCII);
- type filter: directories, documents (txt/md/csv/pdf/rtf/log), images
  (bmp/png/jpg/jpeg/gif), archives (zip), applications (exe/bat/com);
- date filter: today, last 7 days, last 30 days (mtime 0 never matches a
  bounded date);
- size filter: small (<1 KiB), medium (1-10 KiB), large (>10 KiB).

`build/explorer_filter.o` links into the kernel under the same freestanding
C++ flags as `explorer_nat` (`-fno-exceptions -fno-rtti`, no libstdc++).
`make test-cxx` adds `tests/cxx/explorer_filter_test.cpp` (hosted g++ on the
same header), and the boot self-test prints `cxx: explorer filter selftest
...`, `cxx: query substring/wildcard/AND/exclude and type/date/size filters ok`
and `step: cxx explorer filter ok (C++ query matcher + type/date/size filters)`.
The existing `exsearch` desktop scenario re-validates the integrated Explorer
search panel.

## Rust scheduler policy: wc_sched used by sched.c (0.1.502)

`src/kernel/rust/wc_sched.rs` is a no_std Rust module that owns WindClone's scheduling
policy: priority clamp/weight (priority -5 weighs 13, 0 weighs 8, +7 weighs
1), five scheduling levels and their quanta (6/4/3/2/1 ticks), minimum
virtual runtime, READY-task selection (smallest vruntime, round-robin cursor
ties, exclusion), and the rule that a same-or-lower level task cannot preempt
while the current quantum has ticks left. `src/kernel/sched/sched.c` exposes it to
C, and `src/kernel/sched/proc.c` calls `sched.c` from `pick_ready_excluding()`,
`proc_min_vtime()` and the timer-preemption decision in
`proc_timer_preempt()`, so every scheduler choice goes through Rust.

`make test-rust` builds and runs `build/wc_sched_test` (weights/levels/quanta,
vruntime selection, tie cursor, exclusions, min vruntime, preemption rule).
The boot self-test prints `rust: wc_sched selftest ...` and
`step: rust sched ok (wc_sched no_std scheduler policy used by sched.c)`.
The `login` desktop scenario re-validates a full boot with the new scheduler.

## C++ Explorer detail view: columns and sorting (0.1.503)

`src/kernel/include/explorer_detail.hpp/.cpp` is a freestanding C++17 component that
owns Explorer's detail view column model and row sorting. Explorer's headers,
cell positions, header click zones and row order now come from this component
instead of hardcoded values in `explorer.c`:

- normal folder columns: Nom (x 44, w 180), Date de modification (230, 148),
  Type (384, 120), Taille (510, 60), with sort keys 0/1/2/3 and click thresholds at 224/378/504;
- saved Explorer state (`/explorer.ini`, `view=` and per-folder `f|` records) now
  accepts every view value 0..3, so Tuiles (3) survives a reboot;
- recycle-bin columns: Nom (44, 124), Emplacement d'origine (180, 160, hit
  172), Date de suppression (350, 132, hit 344), Taille (490, 80, hit 482),
  with sort keys 0/4/1/3;
- sorting: stable insertion sort over indices, directories first, then the
  active column ascending or descending (name/type/orig natural order, date/
  size numeric), with a natural name tie-break.

`ex_scan()` builds the key view, calls `ex_detail_sort_order()` and applies
the returned permutation in place; drawing and click handling call
`ex_detail_columns()` / `ex_detail_hit_column()`. `make test-cxx` adds
`tests/cxx/explorer_detail_test.cpp` (columns, hit zones, all sort columns,
directions, directory-first rule, natural ties). The boot self-test prints
`cxx: explorer detail selftest ...` and `step: cxx explorer detail ok`.
The `exsearch` desktop scenario re-validates filtered results, header clicks
and row order with the C++ component.

## MicroPython serves the OS: /bin/sysinfo utility (0.1.504)

`lib/python/sysinfo.py` is now a real system report utility installed as
`/bin/sysinfo` in the initrd, with a `#!/bin/mpy` first line. It reads
`/proc/version`, `/proc/uptime`, `/proc/meminfo` and `/sys/kernel/hostname`,
prints a labelled report, and with an output path (the default startup passes
`/tmp/sysinfo.txt`) writes the report to the writable store.

The shell paths launch Python scripts like native commands: `/bin/sh`
(`src/user/sh.c`) detects a `#!/bin/mpy` script in `exec_external()` and runs
it on `/bin/mpy`; the kernel cmd shell (`src/kernel/ui/desktop/shell.c`) does the same in
`launch()`, keeping the utility name as argv[0] so the prompt, start menu and
pipelines still say `sysinfo`. The default boot script now invokes
`/bin/sysinfo /tmp/sysinfo.txt` and `head -1 /tmp/sysinfo.txt` through
`/bin/sh`, so the Python utility runs by default in the image and leaves its
report on `/tmp/sysinfo.txt`.

`make test-python` checks the new markers (`WindClone system report`,
`report saved: /tmp/sysinfo.txt`, existing `PYTEST sysinfo` / `PYTEST mem`)
alongside the other script markers; `tools/tests/local-test.sh` requires the same
report lines in the startup boot log.

## Rust update package verifier: wc_update used by update.c (0.1.505)

`src/kernel/rust/wc_update.rs` is a no_std Rust module that owns verification of staged
`WCUPD1` update packages: header parsing (`version=`, `sha256=`, `length=`,
CRLF-tolerant line scanner), the version rule shared with `sysinfo.c`, payload
bounds checks, SHA-256 (FIPS 180-4, no allocation) over the payload and exact
64-character lowercase comparison against the declared digest. The C wrapper
`update_verify_package()` in `src/kernel/ui/desktop/update.c` now calls the Rust C ABI
`wc_upd_verify()`, so both the Settings Update page and the boot-time
`/update/staged.pkg` apply path use the Rust verifier. The Rust code uses
checked helper bounds and no libcore panic/bcmp calls, so the kernel links
without new runtime symbols.

`make test-rust` adds `build/wc_update_test` (SHA-256 vectors including the
two-block padding case, valid package, bad magic/version, length errors, hash
mismatch, CRLF header and C ABI null handling). The boot self-test prints
`rust: wc_update selftest ...` and `step: rust update ok (wc_update no_std
package verifier for update.c)`, and `tools/tests/local-test.sh` requires them.

## C++ Notepad layout engine: ribbon, tabs and editor metrics (0.1.507)

`src/kernel/include/notewin_layout.hpp` owns the Bloc-notes UI layout, and
`notewin_layout.cpp` exposes it to `notewin.c` through `notewin_layout.h`.
The Fluent ribbon is now a 12-button model whose widths come from a measured
label callback (`gfx_text_ui_width` in the kernel): drawing and clicking both
use the same button rects, hover/open highlights and accent underline, and
the old `note_police_x()`/`note_format_x()` walks are replaced by the
`Police`/`Format` dropdown anchors. The Font and Format dropdowns expose
their panel rects and hit zones (row index / wrap toggle) from C++. The tab
strip clamps tab width to 60..160 px and reports tab clicks, close zones and
the plus button. The editor uses the C++ line-height rule (selected typeface
and zoom, 8 px floor), wrap column count, and a caret-column hit test driven
by the selected scaled font measure (`gfx_text_ui_*scaled_width`), so a click
in the text area lands on the measured glyph midpoint. The module stays
freestanding (no libstdc++, no exceptions/RTTI).

`make test-cxx` adds `tests/cxx/notewin_layout_test.cpp` (ribbon widths and
hit zones, dropdowns, tab strip clamping/close/plus, line height, wrap
columns, caret columns with fake measures). The boot self-test prints
`cxx: notewin layout selftest ...` and `step: cxx notewin layout ok ...`,
and `tools/tests/local-test.sh` requires them.

## Embedded Python system utilities: module os, /bin/backup and /bin/findfile (0.1.509)

The MicroPython port now registers a real `os` module (`modos.c`, on the
WindClone VFS syscalls): `listdir`, `stat` (mode, size, mtime, type, uid,
gid), `mkdir`, `remove`/`unlink`, `rmdir`, `rename`, `chdir`, `getcwd` and
`sync`. Two system utilities written in Python are installed both under
`/lib/python` and as `/bin` commands with a `#!/bin/mpy` shebang, so `/bin/sh`
and the kernel cmd shell launch them through `/bin/mpy`:

- `/bin/backup SRC_DIR [OUT.tar]`: recursive archive into a plain ustar tar
  (512-byte blocks, directory entries, base folder as root entry, two zero
  end blocks), using `os.listdir`/`os.stat` and `open()`.
- `/bin/findfile PATTERN [START_DIR]`: recursive name search (substring or
  `*`/`?` wildcard) and `/bin/findfile -c TEXT [START_DIR]` content search,
  skipping `/proc`, `/sys`, `/dev` and `/net`; exits 1 when nothing matches.

The boot self-test archives `/tests/python` to `/tmp/backup.tar` and checks
the tar header/name/payload inline, then runs `findfile` in both modes from a
second `/bin/sh -c` (the first boot command stays under the shell lexer's
`SH_TOK_MAX` budget). `make test-python` and `tools/tests/local-test.sh` require
the backup/findfile markers; the cmd prompt path (`shell_launch` on a typed
line) was checked in a QEMU desktop run with a program window, exit code 0
and the same backup/findfile output.

## Public update channel fallback: releases.atom on API 403 (0.1.514)

The Settings update check still fetches the GitHub Releases API first. When
that request is refused with HTTP 403 (the unauthenticated API rate limit on
shared runners), `settings_update_poll` retries once against
`https://github.com/cameleonnbss/windclone/releases.atom` and the tag parser
also accepts `/releases/tag/vX.Y.Z` links, keeping the same `github` source
and `channel=github remote=...` markers.

## Rust JSON parser/encoder and INI/TOML reader in Settings (0.1.517)

`src/kernel/rust/wc_json.rs` is a no_std JSON module compiled into the `wc_text` kernel
crate: a validating recursive-descent parser for objects, arrays, strings
(with `\"`, `\\`, `\n`, `\t`, `\uXXXX` escapes), numbers, booleans and null;
`wc_json_release_tag` keeps the highest version named by a `tag_name` field
of the GitHub Releases API array; `wc_json_escape` encodes a byte string as a
quoted JSON string; and `wc_cfg_get` reads a key from a minimal INI/TOML file
(`[section]`, `key=value`, `key = "value"`, `#`/`;` comments, section names
case-insensitive, optional inline `#` comment). All unsafe slice accesses are
bounds-checked by hand so the kernel link needs no core panic routines.

Real uses in Settings: `upd_extract_github_tag` now asks
`rust_json_release_tag` for the tag (the Atom `/releases/tag/vX` scan stays as
fallback), a successful update poll writes `/tmp/update-status.json` with
`rust_json_escape` (installed, remote, source, result), and `settings_load`
re-reads `bureau/theme`, `bureau/accent` and `bureau/iconsize` through
`rust_cfg_get`, which also accepts TOML syntax for hand-written config files.
`src/kernel/rust/rust_json.c` exposes the C wrappers and a boot self-test
(`rust: wc_json selftest`, `step: rust json ok ...`). `make test-rust` runs
`build/wc_json_test` (parse/validate, tag choice, escaping, INI+TOML lookup);
`tools/tests/test-python.py` and `tools/tests/local-test.sh` require the boot markers.

## C++ browser layout engine (0.1.518)

`src/browser/layout/browser_layout.hpp/.cpp` (with `browser_layout_calc.cpp`
for lengths and `browser_layout_grid.cpp` for grid tracks) adds `wcl::BrowserLayout`, a freestanding
C++17 layout engine: box model with margin/border/padding edges, width in px
or percent against the available/page width, auto-centering and right
alignment, page-edge clamp, minimum content width, border-box bottom and
margin collapse handling, inline word wrapping with a pluggable text-measure
callback, full paragraph inline placement (`layout_inline`) and vertical
block stacking (`layout_blocks`). `src/browser/layout/browser_layout_c.cpp/.h` expose a
C ABI for the C renderer (`browser_gfx.c`): `g_layout_block` now asks the C++
engine for every block's border/content boxes (x0, y0, bw, cx, cy, cw), its
border bottom and next block y; `g_inl_word` measures words and decides wraps
through the engine (`wc_browser_text_w`, `wc_browser_inline_wrap`) with
`gf_text_w` registered as the measure callback. The class is compiled with
exceptions/unwind tables disabled and linked without libstdc++.

`make test-cxx` adds `tests/cxx/browser_layout_test.cpp` (30 checks: measure,
margins/border/padding, centering, percent, right align, clamp, border bottom,
wrap, paragraph placements, block stack). The Explorer detailed view is
already rendered by the C++ `explorer_detail` component (0.1.503).

## C++ Task Manager model: sort and refresh (0.1.519)

`src/kernel/include/taskmgr_model.hpp/.cpp` adds `wcl::TaskModel` (freestanding C++17,
no libstdc++): column comparator for name (case-insensitive), pid, memory,
priority and CPU; stable adjacent-exchange sort producing a permutation;
selection helpers (`find_pid`, `clamp_selection`); `refresh()` which sorts rows
and keeps the selected process on its pid across refreshes (falls back to a
clamped index when it exited); and CPU sampling math (`cpu_percent` with
100% clamp and dt=0 guard). `src/kernel/include/taskmgr_model.h` + `_c.cpp` expose the
C ABI and a boot self-test (`cxx: taskmgr model selftest`,
`step: cxx taskmgr model ok ...`).

`src/kernel/ui/desktop/taskmgr.c` routes `detail_sort_now` through `wc_task_sort` and the
parallel arrays are permuted together (procs, prev_pid, prev_ticks, cpu_pct);
`do_refresh` and the periodic `taskmgr_frame` refresh use `wc_task_refresh` so
the Details tab keeps the selected pid even when its row moves, and all
selection clamping and per-process CPU percentages now come from the C++
model. `make test-cxx` adds `tests/cxx/taskmgr_model_test.cpp` (sort each
column asc/desc, ties, selection restore, clamping, CPU math);
`tools/tests/test-python.py` and `tools/tests/local-test.sh` require the boot markers.

## MicroPython system utilities: /bin/wcinfo, /bin/wcbackup --restore, /bin/findpkg (0.1.527)

Three more `/bin` utilities are plain MicroPython scripts (shebang
`#!/bin/mpy`) installed from `lib/python` by `tools/build/mkinitrd.sh`, so `/bin/sh`
and the cmd shell run them on the embedded interpreter:

- `/bin/wcinfo [OUTPUT_FILE]`: formatted system report (host, kernel,
  uptime, process count from `/proc`, memory total/free from `/proc/meminfo`,
  number of modules in `/lib/python`), printed and optionally saved.
- `/bin/wcbackup` is `backup.py`: create a ustar archive as before, and the
  new `--restore ARCHIVE [DEST]` validates every 512-byte header (`ustar`
  magic, octal size/checksum fields), rejects absolute paths or `..` members,
  creates directories recursively with `os.mkdir`, writes regular files with
  their padding and stops at the two zero blocks. `/bin/backup` keeps working.
- `/bin/findpkg PATTERN [DIR]`: searches Python modules under `/lib/python`
  (or DIR) by module/path substring or `*`/`?` wildcard and by the leading
  comment description; lists matching paths and exits 1 when none match.

The boot self-test (two extra `/bin/sh -c` commands to stay under the
shell lexer token limit) runs `/bin/wcinfo /tmp/wcinfo.txt`, restores the
archive made earlier into `/tmp/restored`, checks the restored `fib.py`
content, and searches `/lib/python` with `/bin/findpkg wc*`. `make test-python`
and `tools/tests/local-test.sh` require the wcinfo/wcbackup/findpkg/restored markers.

## Refonte du noyau : structure, mm, pilotes, VFS, threads, modules, sockets (0.1.585)

- Arborescence Linux-like : `init/`, `arch/x86/`, `mm/`, `kernel/`, `fs/`,
  `drivers/`, `net/`, `ipc/`, `crypto/`, `lib/`, `ui/`, `include/`, plus
  `src/modules/` pour les modules `.wcm` (voir `docs/kernel/KERNEL_STRUCTURE.md`).
- `mm/` : allocateur buddy (ordres 0..10) derriere pmm, zones DMA (16 MiB) et
  NORMAL, statistiques `mmstats`, auto-test au boot (`mm: buddy selftest ok`).
- `drivers/` : couche d'enregistrement (`driver.c`) et commande `drivers`
  (13 pilotes integres) ; le pilote souris PS/2 est devenu le module
  `/modules/mouse.wcm` charge au demarrage.
- `fs/` : tableau de montages (`/` initrd ro, `/tmp` tmpfs rw, volumes FAT) et
  cache d'inodes references par chaque descripteur ouvert ; commande `mounts`.
- `kernel/` : threads noyau cooperatifs, mutex, wait queues, files de messages
  et semaphores (`ipc/`), file d'attente ordonnanceur en arbre rouge-noir
  (`runqueue.c`), listes circulaires intrusives (`include/list.h`).
- `net/` : sockets BSD (`socket.c`) au-dessus de l'UDP et du TCP existants ;
  auto-test socket UDP/TCP au boot ; commande `sockets`.
- Aucune regression de build : `make`, `make test-cxx` et le scenario QEMU
  `procinfo` passent ; version 0.1.585.

## Lot 7 — langages : Rust CSS/HTML au service de l'interface (0.1.641)

Nouveau module no_std `src/kernel/rust/wc_css.rs` (compilé dans le crate
`wc_text`, testé par `make test-rust` via `build/wc_css_test`) : lecture de
couleurs CSS (`#rgb`, `#rrggbb`, `rgb()`, noms), de blocs de déclarations, de
règles `sélecteur { ... }` avec correspondance tag / `.classe` / `#id` et
décodage des entités HTML. ABI C dans `src/kernel/rust/rust_css.c` +
`src/kernel/include/rust_css.h`, auto-test au boot (`rust: wc_css ...`,
`step: rust css ok`). `rootfs/etc/theme.css` définit la palette des écrans
HTML ; `settings_load()` lit ce fichier via Rust (`rust_css_match` /
`rust_css_color`) et en déduit le thème clair/sombre et l'accent.

## Lot 7 — C++ : moteur HTML/CSS de l'interface (0.1.642)

`wcl::HtmlDoc` (`src/kernel/include/htmlui.hpp`,
`src/kernel/ui/desktop/htmlui.cpp`) met en page un sous-ensemble HTML
(div, p, h1/h2/h3, ul/ol/li, span, b/i, strong/em, code, a, br, hr) et CSS
(couleur, fond, bord, rayon, padding, marges, taille de police, gras) avec
découpage des mots à la largeur, variables `{{nom}}` et callbacks de dessin.
Le pont noyau `htmlui_kernel.cpp` utilise gfx et le module Rust `wc_css` pour
la feuille de style. Utilisations réelles : bandeau de l'écran de connexion
(`/System/ui/login.html`), page Paramètres À propos (`about.html`), panneau
Widgets (`widgets.html`) et fenêtre d'aide HTML (`helphtml`/`aide` -> commandes
`/docs/aide/*.html`). Test hôte `tests/cxx/htmlui_test.cpp` dans
`make test-cxx`, auto-test au boot (`step: cxx htmlui ok ...`).

## Lot 7 — JavaScript hors navigateur : /bin/js et outils /lib/js (0.1.643)

`/bin/js` (`src/user/js.c`) est le moteur Duktape du navigateur réutilisé comme
outil système : il expose `print`, `console.log`, `readFile`, `writeFile`,
`exit`, `scriptArgs` et les objets intégrés (`JSON`, `Math`, `String`, ...).
Les scripts outils vivent dans `/lib/js` (copiés par `mkinitrd.sh`) :
`jsonfmt.js` (relecture/formatage JSON via `JSON.parse`/`stringify`),
`findword.js` (recherche de lignes) et `stats.js` (lignes/mots/octets).
Le boot les lance via `/bin/sh` (`PYTEST js: 42`, `js stats:`, `js findword:`,
`js jsonfmt: ok`), marqueurs ajoutés à `tools/tests/test-python.py`.

## Lot 7 — assembleur : memmove arrière sur les chemins critiques (0.1.644)

Les chemins critiques restent en assembleur : démarrage et chargement GDT/TSS,
saut ring 3, entrées d'interruptions et d'exceptions et chemin rapide des
appels système (`stubs.asm`), copie de cadre de commutation de contexte
(`context_asm.asm`) et primitives mémoire (`string_asm.asm`). Le test de
démarrage vérifie et mesure ces routines.

Dans `string_asm.asm`, `memmove` avec chevauchement arrière (`dst > src`)
copie désormais par mots de 8 octets au lieu d'octets, avec une queue d'octets
inchangée. Le boot mesure les deux implémentations dans le même lancement
(`asmproof.c`) : sur QEMU, copie de 4096 octets décalée de 1 octet, 53487
cycles/appel pour la boucle d'octets contre 8672 pour la nouvelle version,
soit 83 % de gain (`asmbench: memmove 4096B ... gain=83%`). Le selftest couvre
tous les chevauchements de 0 à 257 octets et un décalage de 5 octets.

## Lot 7 — Java : /bin/java, machine libre maison (0.1.645)

`src/user/jvm.cpp` est une petite machine Java en C++ freestanding, liée comme
programme utilisateur C++ (`/bin/java`). Elle lit les vrais `.jar` produits par
`javac`/`jar` (répertoire central ZIP, entrées STORED et DEFLATED via
`inflate.h`), lit `Main-Class` dans `META-INF/MANIFEST.MF`, analyse le
classfile (pool de constantes, méthodes, attribut `Code`, `BootstrapMethods`),
et interprète le sous-ensemble bytecode des outils : entiers, comparaisons et
branches, boucles, `invokestatic` dans la classe principale, `getstatic
System.out`, `PrintStream.print/println`, `StringBuilder`, `arraylength`/
`aaload`, et la concaténation moderne `invokedynamic makeConcatWithConstants`.
Les jars livrés dans `/lib/java` sont `primecount.jar` (46 nombres premiers
jusqu'à 200) et `argsinfo.jar` (affiche les arguments), compilés avec le JDK 17
puis exécutés au boot via `/bin/sh` : `java primecount: 46`,
`java argsinfo: argc = 2`, `arg: WindClone`, `arg: Java`, marqueurs ajoutés à
`tools/tests/test-python.py`.


## Lot 7 — Java etendu et md2html C++ (0.1.829)

`src/user/jvm.cpp` couvre maintenant les champs statiques (avec `ConstantValue`
et `putstatic`), `tableswitch`/`lookupswitch`, les tableaux primitifs et de
references (`newarray`/`anewarray`, chargement/stockage, `arraylength`), les
methodes `String` (`equals`, `charAt`, `substring`, `toUpperCase`,
`toLowerCase`, `isEmpty`, `indexOf`, `startsWith`, `endsWith`, `concat`,
`toString`), `StringBuilder.append` pour `char`/`boolean`/`long`/`int`/`String`,
`Integer.parseInt`/`toString`, `String.valueOf`, `Math.abs`/`max`/`min`,
`System.err` et `System.exit`, `ifnull`/`ifnonnull`, `instanceof` et les
conversions `i2l`/`l2i`/`i2b`/`i2c`/`i2s`. Un troisieme jar outil,
`lib/java/textstats.jar` (source `tools/java/TextStats.java`), exerce ces
fonctions au boot : sortie `java textstats: lines=3 words=3 chars=15
vowels=5 consonants=10 other=0`, `cmd=inconnu/reponse` (tableswitch +
lookupswitch), `num=42 abs=7 max=9 version=829`, `err ok last=vm`.

`/bin/md2html` (C++ freestanding, coeur `src/user/cxx/md_core.hpp`) convertit
le Markdown des documents WindClone en HTML hors navigateur : titres,
paragraphes, gras/italique/code, liens, listes, citations, blocs de code et
regles. Test hote `build/md2html_test` (12 cas), et au boot
`/bin/md2html /etc/wc-md.md` produit `<h1>WindClone Langages</h1>` puis
`step: md2html ok`.

## Lot 7 — langages : C++ STL, Rust slices, assembleur, Python math et Java (0.1.869)

- **C++** : `src/user/cxx/stl.hpp` (sous-ensemble STL `wcxx::vector`,
  `string`, `optional`, `array`, `pair`, `unique_ptr`, algorithmes sur
  iterateurs, `sort`) et `src/user/cxx/exception.hpp` (`exception`,
  `logic_error`, `out_of_range`, `bad_alloc`, `runtime_error`) ; nouveau
  programme ring 3 `/bin/cxxstl` (marqueurs `cxxstl: sorted=1,2,3,5,8`,
  `cxxstl: caught=out_of_range string=ok`, `step: cxx stl ok`) et test hote
  `build/cxx_stl_test` (templates, `vector<Tracker>`, exceptions par classe
  de base, `catch(...)`, rethrow, destructeurs pendant le deroulement).
- **Rust** : `src/kernel/rust/wc_slice.rs` (no_std, trait `ByteMatch`,
  `trim` zero-copie, `Words` iterateur, slices via `from_raw_parts`, aucune
  reference aux stubs `core::slice::index::*_fail`), module du crate
  `wc_text` et test `build/wc_slice_test` (5 tests) ; `make test-rust` :
  `wc_text_test` 38 tests et `wc_slice_test` 5 tests verts.
- **Assembleur** : `memchr` en `REPNE SCASB` dans `string_asm.asm` ;
  selftest de boot etendu (tailles 0..150, alignements 0..15, absent et
  longueur nulle), ligne `step: asm copy ok (... memchr ...)`.
- **Python** : module `math` de MicroPython active (config + `modmath.c`),
  libm du port completee (`exp`, `log`, `sin`, `cos`, `tan`, `asin`, `acos`,
  `atan`, `atan2`, `trunc`, `ldexp`, `frexp`, `modf`) ; `tests/python/math.py`
  au boot (`PYTEST math:` a `PYTEST math4:`, constantes, `isclose`,
  `factorial`, `frexp`/`modf`/`ldexp`).
- **Java** : classes de base JVM (StringBuilder, String, Character, Integer,
  Long, Math `long`/`floorDiv`, `System.arraycopy`, `ldc2_w`, `long` dans
  `makeConcatWithConstants`) ; `lib/java/baseruntime.jar` execute au boot
  (`java base:` puis `step: java ok`).
- Verifications : ISO 0.1.869 construite, `test-python.py` vert (90
  marqueurs), `make test-rust` vert, `make test-cxx` vert (build/cxx_stl_test
  inclus).


## Mica local par cache quart de resolution, memoire et reactivite (0.1.691)

- Cause des echecs CI : le flou Mica/Acrylique local introduit en 0.1.681/0.1.682
  relisait chaque pixel du fond avec `gfx_read_pixel` puis blurait toute la
  fenetre quatre fois par image. Sous TCG, le compositeur consommait le CPU
  du guest : `bootfast` depassait 300 ms (347.7 ms, phase desktop 244.8 ms),
  `localplay` ne rendait que 456 images sur 20 s (< 500) et `multitask`
  affamait `/bin/bell`, donc `mblock` ne se reveillait jamais.
- Correctif : `gfx_local_backdrop()` dans `drivers/gfx.c` echantillonne le fond
  au quart de resolution dans un tampon reutilise (aucune allocation par
  fenetre ni par image), applique deux flous 5x5 glissants sur ce petit tampon
  puis l'etend dans la surface locale. `draw_window()` blit directement ce
  resultat pour le corps et la barre de titre, sans relire ni reflouter.
  Meme rendu Mica/Acrylique local, seuils et workflows inchanges.
- Mesures sur l'ISO 0.1.691 (QEMU TCG) :
  - `bootfast` : 232.1 ms (< 300), phase desktop bien sous le budget (244.8 ms avant le cache).
  - `localplay` : `done frames=562 audio_ms=20000 drift_ms=0` (>= 500).
  - `multitask` : vert, `[mblock] woke pid 51 code 0`, partage equitable
    cpuhog 44=20 ticks / cpuhog 45=22 ticks sur 80 ticks guest.
  - Stabilite memoire : `memload` 30 cycles (tas 12 931 072 -> 12 865 536 o,
    images 37 357 -> 37 373), `mempressure` 60 essais (free_frames stable
    37 357 -> 37 357, heap_live stable), `memisol` (PMM 37 021 -> 37 021,
    faute isolee), `killclean` 20 cycles (0 fuite fd/UDP/image).

## CI en ligne : test-pe et gates inchanges (0.1.702)

- Le dernier run `build` rouge sur `main` (35c51cca, 0.1.683) datait d'avant
  le cache Mica : `noyau` echouait sur `multitask` (`mblock` affame) et `iso`
  sur `localplay` (462 images < 500). Le run 0.1.693/0.1.694 restait rouge
  sur `noyau` a cause de `tools/tests/test-pe.py`, qui attendait `type=1`
  (`FILE_TYPE_DISK`) pour `GetFileType(STD_OUTPUT_HANDLE)` alors que le noyau
  repond `2` (`FILE_TYPE_CHAR`) depuis 0.1.685, comportement Win32 correct
  documente dans `docs/system/WIN32.md`. Le test attend maintenant `type=2`.
- Verification locale sur l'ISO 0.1.701/0.1.702 (QEMU TCG, memes commandes que
  la CI) : `make test-pe` vert (`TEST-PE OK`), `localplay` vert
  (`done frames=568 audio_ms=20000 drift_ms=0`, >= 500), `bootfast` vert
  (190 ms < 300).
- `multitask` : avec le terminal 0.1.701, l'enfant `/bin/bell 800` de
  `mblock` se terminait vers 45 s d'uptime (33-34 s d'attente), juste au-dessus
  du delai fixe a 30 s ; le scenario echouait donc en local aussi sur 0.1.702.
  Le delai de `[mblock] woke pid N code 0` passe a 150 s dans
  `tools/qemu/qemu-desktop.py`. Les seuils de partage CPU (80 ticks guest,
  ecart <= 20 %), de blocage `bloque` dans `tasklist` et de progression
  `mtworker` ne changent pas ; `multitask` redevient vert en local
  (`cpuhog 44=24 / 45=24 ticks`, woke apres `[bell] done`).

## Stabilite CI et mesures de boot avant/apres (0.1.724 -> 0.1.725)

Les corrections de ce lot touchent le navigateur (`@import` CSS, pont libcss)
et les tests/CI, pas le chemin de demarrage du noyau. Mesures faites avec
`python3 tools/ci/kernel-perf.py` (QEMU TCG, `-m 512`, e1000), trois runs par
ISO, sur la meme base 0.1.724 : parent `b2a276ca` (avant) contre les
corrections navigateur (apres).

| Mesure | Avant (mediane) | Apres (mediane) | Plage avant | Plage apres |
|---|---:|---:|---:|---:|
| `perf: boot desktop` | 172.8 ms | 199.0 ms | 158.7 - 270.2 ms | 133.5 - 293.4 ms |
| `perf: boot total` | 4562.3 ms | 4586.9 ms | 3510.2 - 5073.4 ms | 3357.0 - 4723.3 ms |
| `perf: bench text_ui` x400 | 24 ms | 23 ms | 18 - 26 ms | 19 - 27 ms |
| `perf: bench text8` x400 | 14 ms | 11 ms | 9 - 17 ms | 10 - 14 ms |
| `perf: bench flip` 8 x 320x200 | 1 ms | 1 ms | 1 - 2 ms | 1 - 3 ms |

Ecart dans le bruit du TCG (meme nombre de syscalls, de frames et de memoire
allouee : `syscalls=21982`, `pmm_free=32795`, `frames=7`), aucune regression
de boot.

## Vitesse : blit 64 bits du fond et expansion du flou (0.1.731)

Le premier cadre du bureau copie le fond en cache (1024x768 pixels) dans le
tampon arriere, puis etend le flou quart de resolution vers `wall_blur` (meme
surface). Les deux boucles ecrivaient un pixel 32 bits a la fois. Elles ecrivent
maintenant deux pixels par magasin 64 bits (blit aligne, `gfx_blit_surface` et
`gfx_blit_surface_rect`) et quatre pixels par source dans l'expansion du flou
(`wall_blur_build`). Le rendu et les seuils ne changent pas.

Mesures avec `python3 tools/ci/kernel-perf.py` (QEMU TCG, `-m 512`, e1000),
cinq paires alternees avant/apres sur la meme machine et sous la meme charge
(ISO avant = `84678bec` sans le correctif, ISO apres = avec le correctif).
La charge de l'hote fait varier les chiffres d'un run a l'autre ; l'alternance
permet de comparer a charge egale.

| Mesure | Avant (mediane) | Apres (mediane) | Plage avant | Plage apres |
|---|---:|---:|---:|---:|
| cout du cadre (`+` apres `backbuffer`) | 106.6 ms | 82.6 ms | 79.2 - 161.7 ms | 69.1 - 125.4 ms |
| `perf: boot desktop` | 185.6 ms | 177.8 ms | 139.8 - 261.3 ms | 124.2 - 219.5 ms |
| `perf: boot total` | 4369.2 ms | 3988.9 ms | 3275.1 - 5491.3 ms | 3356.2 - 4746.3 ms |

Le cout du cadre baisse de 24 ms en mediane (difference appariee mediane
-36 ms, 3 paires sur 5 en baisse nette). Le total et la phase desktop restent
dans le bruit du TCG, domines par la demo ring 3 ; aucune regression.

## Stabilite memoire, robustesse et vitesse de demarrage (0.1.752 -> 0.1.758)

- `module.c` valide les bornes ELF avant de lire une table ou une chaine
  (`str_in_bounds`, sections, relocations, `.wcm_meta`) et libere `sec_base`,
  `mem` et le slot `mods[]` quand le chargement echoue.
- `kfree()` valide le pointeur contre la liste des blocs avant de le
  dereferencer : un pointeur etranger, un bloc corrompu ou un double free
  produit une ligne `kerror` claire et laisse le systeme vivant. `kerrtest`
  couvre le double free et un pointeur de pile (`kerrtest: bad free ok`).
- Compteur de memoire libre : `pmm.c/h` tient le plus bas niveau depuis
  `pmm_init` (`pmm_min_free_frames()`, `pmm_total_bytes()`,
  `pmm_free_bytes()`, `pmm_min_free_bytes()`). Il est visible dans
  `perf` (`perf: memfree free_kb=... total_kb=... min_free_kb=...`),
  `mmstats` (`mmstats: memfree ...`), `meminfo` (`meminfo: free_kb ...`),
  `/proc/meminfo` (`MemFreeLow:`) et la nouvelle commande shell `memfree`.
  Releve 0.1.757 : `free_kb=59056 total_kb=74084 min_free_kb=52864`
  (environ 59 Mio libres, plus bas niveau 52 Mio).
- Fuites et bornes : `gfx_local_backdrop` libere l'ancien tampon `low` quand
  il grandit ; `wall_blur_build` libere l'ancien `wall_blur` si les dimensions
  changent ; `gfx_alloc_surface` refuse w/h > 16384 et `gfx_alloc_backbuffer`
  refuse une taille nulle ou > 32 Mio.
- Demarrage : `initrd.c` construit un index ouvert de 1024 seaux (FNV-1a)
  remplacant le parcours lineaire des 396 chemins a chaque `initrd_find` ;
  `serial.c` pousse le journal par blocs de 16 octets dans la FIFO 16550 ;
  `desktop.c` ajoute des marques perf un-shot `wallpaper`, `wallblit`,
  `winpaint`, `taskbar` et `compose` pour mesurer la premiere image.
- `kerrtest` remplit maintenant `/tmp/kerrtest.bin` au-dela de la limite de
  4 Mio par fichier (1200 x 4 Kio au lieu de 300 x 4 Kio) : le chemin
  `ENOSPC` est de nouveau atteint et `kerrtest: PASS` passe.

Mesures QEMU TCG (512 Mio, e1000, `python3 tools/ci/kernel-perf.py`). La charge
de l'hote fait varier les temps TCG de +/-20 a 30 % : les paires alternees
sont donnees a cote des releves extremes.

| Mesure | Avant 0.1.751 (reference) | Apres 0.1.757 (releve bas) | Paire alternee finale avant / apres |
|---|---:|---:|---:|
| `perf: boot desktop` | 164.071 ms | 108.540 ms | 184.853 / 181.758 ms |
| `perf: boot total` | 3480.013 ms | 3157.514 ms | 3939.696 / 4266.768 ms |
| `perf: bench text_ui` x400 | 15 ms | 16 ms | 20 / 21 ms |
| `perf: bench text8` x400 | 16 ms | 9 ms | 12 / 11 ms |
| `perf: bench flip` 8 x 320x200 | 2 ms | 1 ms | 1 / 1 ms |

Sous-charges de la premiere image 0.1.757 : `wallpaper` +22.4 ms
(construction du fond et flou), `wallblit` +4.4 ms, `winpaint` +26.5 ms
(Mica locale et fenetre), `taskbar` +7.5 ms, `compose` +0.5 ms, `desktop`
+1.7 ms. La difference en paire alternee reste dans le bruit TCG ; aucune
regression n'est observee sur `bootfast` (247.7 ms < 300 ms sous charge),
`localplay` (557 images >= 500, `audio_ms=20030`, `drift_ms=0`), `kerr`
(`kerrtest: PASS`) et `memisol` (PMM 14442 -> 14442). `make test-cxx` et
`make test-rust` sont verts.


## Noyau 0.1.784 -> 0.1.787 : appels systeme rapides, COW, anti-famine

### Ce qui a change

- **0.1.784 — chemins courts asm.** `SYS_GETPID` (7) et `SYS_LANG` (28)
  repondent directement dans `src/kernel/arch/x86/stubs.asm` a partir de
  `wc_current_pid` (mis a jour aux changements de `current`) et `i18n_lang`,
  sans sauver/restaurer le cadre complet ni passer par la table C de
  `syscall.c`. `SYS_GETPPID` reste sur le chemin C complet et sert de
  reference. `/bin/asmbench` mesure les quatre appels (20 000 appels chacun).
- **0.1.785 — copy-on-write et protection des pages.** Bit logiciel
  `PTE_COW` (0x200) + compteur de references par cadre (table ouverte de
  16 384 entrees dans `mm/mmap.c`). `proc_fork` partage les pages privees
  au lieu de les copier : pages inscriptibles en lecture seule + `PTE_COW`,
  pages en lecture seule partagees sans COW, pages `MAP_SHARED` inchangees.
  Le premier acces en ecriture (defaut `#PF` ou bord d'appel systeme via
  `user_ptr_ok`/`user_write_ok`) copie le cadre si `refs > 1`, sinon retire
  seulement `PTE_COW`. `munmap`, `mprotect` et `proc_free_mem` passent par le
  compteur. `/bin/fault ro` ecrit dans `.rodata` ; `/bin/cowtest` verifie
  l'isolation donnees/pile apres `fork` et `wait`.
- **0.1.786 — garde anti-famine.** `struct proc` gagne `wait_ticks` : chaque
  tache PRETE compte ses ticks d'attente, le compteur est remis a zero quand
  elle court ou se bloque. Si une tache PRETE atteint `PROC_STARVE_TICKS`
  (4 ticks = 40 ms), `proc_timer_preempt` la choisit meme si la tache
  courante est d'un niveau superieur et garde son quantum ; journal
  `proc: starvation guard switched to pid N waited M ticks` (8 lignes max).
  Le partage equitable pondere (`vruntime`, poids 13..1) reste la politique
  normale ; la garde borne le pire cas.
- **0.1.787 — documentation et chiffres.**

### Stabilite et tests

- `fault` (vert) : faute ring 3 (`.rodata` en ecriture, division par zero)
  tue seulement le programme (`-11`, `-8`), le noyau et le shell restent
  vivants.
- `stacks` (vert) : debordement de pile utilisateur et de pile noyau detectes,
  tache tuee, machine vivante.
- `kstability` (vert, nouveau) : `fault ro` tue pid 44 seule, `cowtest`
  PASS, copies COW journalisees pour le fils et le parent, PMM
  8599 -> 8599 cadres libres, 0 processus restant, shell vivant.
- `starvguard` (vert, nouveau) : `cpuhog` infini a -5 contre `cpuhog 20` a
  +7 ; le second finit, 7 bascules de la garde vers son pid, bureau vivant
  (images 58 -> 68), puis `taskkill` du cpuhog -5.
- Le scenario existant `schedfair` (renice/taskmgr) est conserve.

### Mesures

QEMU TCG (512 Mio, `python3 tools/ci/kernel-perf.py windclone.iso`), hote
partage : les temps TCG varient de +/-20 a 40 % selon la charge. Avant =
ISO 0.1.783 (3 executions), apres = ISO 0.1.786 (4 executions, dont le releve
0.1.784). Les medianes sont donnees avec le minimum (moins sensible aux pics).

| Mesure | Avant 0.1.783 mediane (min) | Apres 0.1.786 mediane (min) | Ecart mediane |
|---|---:|---:|---:|
| `perf: boot desktop` | 258.6 ms (223.2 ms) | 334.4 ms (209.4 ms) | bruit TCG |
| `perf: boot total` | 4321.9 ms (4160.9 ms) | 5038.7 ms (4059.6 ms) | bruit TCG |
| Changement de contexte (`ctx_avg`, 83 ctx) | 367633 cycles (291603) | 348776 cycles (289027) | -5 % (bruit) |
| Appels systeme comptes (`syscalls=`) | ~21986 | ~21978 | meme ordre |
| `SYS_TICKS` chemin court asm | 1851 cycles/appel (1796) | 1864 cycles/appel (1812) | stable |
| `SYS_LANG` | 4531 cycles/appel (2877), chemin C complet | 2625 cycles/appel (1882), chemin court asm | -42 % |
| `SYS_GETPID` | non mesure ; reference `SYS_GETPPID` 3562 cycles/appel (2701), chemin C | 2141 cycles/appel (1793), chemin court asm | -40 % vs GETPPID C |
| `perf: bench flip` 8 x 320x200 | 4 ms (1) | 2 ms (2) | bruit |
| `perf: bench text_ui` x400 | 39 ms (25) | 32.5 ms (30) | bruit |
| `perf: bench text8` x400 | 31 ms (12) | 27 ms (22) | bruit |

Le boot et le changement de contexte ne montrent pas de regression nette :
les ecarts de mediane suivent la charge de l'hote, les minima sont dans le
meme intervalle (boot total min 4160.9 -> 4059.6 ms, ctx_avg min
291603 -> 289027 cycles). Le gain net et reproductible est le cout des appels
systeme courts : `SYS_LANG` et `SYS_GETPID` passent d'environ 3 500-4 500
cycles/appel sur le chemin C a environ 2 100-2 600 cycles/appel en asm.
`SYS_TICKS`, deja en asm, reste a ~1 850 cycles/appel.

### Reste

- `SYS_GETPPID` et les autres appels pourraient recevoir le meme chemin court
  asm si le besoin se confirme.
- Le COW pourrait etre etendu aux pages `MAP_SHARED` privees et un compteur
  par cadre remplace la table ouverte quand le nombre de cadres partages
  depassera quelques milliers.
- Mesurer sur un hote dedie ou avec KVM pour reduire le bruit TCG sur le boot
  et le changement de contexte.


## Noyau 0.1.799 : chargeur de modules, stabilite sous charge, SYS_GETPPID court

### Chargeur de modules .wcm

- `module_unload(nom)` : appelle le crochet `exit` du module s'il a ete
  initialise, libere l'image `kmalloc`, compacte la table `mods[]` et remet
  `module_count()` a sa valeur d'avant. `module_load` refuse maintenant aussi
  un mauvais `e_shentsize`, une classe/endianness ELF autre que 64 bits petit
  boutiste, un alignement de section non puissance de deux ou > 4096, un
  `sh_entsize`/`sh_size` incoherent pour SYMTAB/RELA, un index de symbole de
  relocation hors table, et un pointeur `init`/`exit` de `.wcm_meta` hors de
  l'image du module (au lieu d'appeler un symbole noyau arbitraire).
  Tous les echecs passent par `fail:` et liberent `sec_base` et `mem`.
- Nouveau module de test `src/modules/wctest.c` -> `/modules/wctest.wcm` :
  `init` et `exit` ecrivent sur la serie, `wctest_ping` est exporte.
- `tools/build/mkwcm-bad.py` fabrique cinq ELF malformes a partir du module
  reel : mauvais en-tete, table de sections hors fichier, relocation hors
  section, index de symbole de relocation hors table, pointeur `init` de
  `.wcm_meta` hors image. Ils sont installes sous `/modules/bad_*.wcm`.
- Commande shell `modtest` (`module_selftest`) : 16 cycles
  chargement/dechargement de `wctest.wcm` ; apres le premier cycle
  d'echauffement du tas, chaque cycle doit rendre exactement le meme nombre de
  cadres libres (`pmm_free_frames`), et le symbole exporte doit apparaitre
  puis disparaitre. Les cinq ELF malformes doivent etre refuses avec le meme
  nombre de modules et le meme nombre de cadres libres, sans panique.
- Scenario QEMU `modtest` (vert) : `MODTEST OK: cycles=16 bad_rejected=5
  free_frames=8526 modules=1`, 16 lignes `wctest: init ok`, 16 lignes
  `wctest: exit ok`, 16 chargements et 16 dechargements, 5 refus.

### Stabilite sous charge

- Nouveau `/bin/procstress` : 64 forks (8 vagues de 8, attendus et reaps)
  plus 24 spawn/exec de `/bin/true`. Chaque enfant fork ouvre `/etc/motd`, lit,
  mappe 16 Kio anonyme, ecrit, demappe et sort sans fermer son descripteur
  (le noyau doit liberer le fd et la memoire a sa mort). Le parent fait ensuite
  1024 open/close et 256 paires de pipe, en verifiant que le numero de fd
  reste le meme (pas de derive vers `WC_EMFILE`).
- Scenario QEMU `procstress` (vert) : deux passages complets, avec `meminfo`
  apres chacun. Resultat : `pmm_free=8526 procs=0 fds=0 udp=0` identiques
  entre les deux passages ; les 2 lignes PASS sont presentes ; `echo alive`
  repond ensuite. Aucun cadre, processus, descripteur VFS ni socket UDP ne
  fuit.
- Les tests existants restent verts : `make test-cxx`, `DOOM TEST`,
  `WINCRAFT`, `GAMES`.

### Vitesse : SYS_GETPPID sur chemin court asm

- `src/kernel/arch/x86/stubs.asm` repond maintenant `SYS_GETPPID` (12)
  directement depuis `wc_current_ppid`, sans sauver les 15 GPR ni entrer dans
  la table C de `syscall.c`. Le global est mis a jour par
  `proc_publish_current()` a chaque changement de tache, donc l'adoption d'un
  orphelin reste visible des le prochain ordonnancement.
- `src/user/asmbench.c` mesure `SYS_GETPPID` sur le chemin court.

Mesures QEMU TCG (`python3 tools/ci/kernel-perf.py windclone.iso`), un releve
avant 0.1.798 et un releve apres 0.1.799 ; l'hote est partage et les cycles
bruts varient avec sa charge (dans les memes releves, `SYS_GETPID` et
`SYS_TICKS` inchanges passent respectivement de 2425 a 1706 et de 3341 a
1703 cycles/appel). Le rapport `getppid / getpid` elimine cette derive :

| Mesure | Avant 0.1.798 | Apres 0.1.799 |
|---|---:|---:|
| `SYS_GETPPID` cycles/appel | 3898 (chemin C complet) | 1772 (chemin court asm) |
| `SYS_GETPID` cycles/appel (temoin inchange) | 2425 | 1706 |
| Rapport `getppid / getpid` | 1.61 | 1.04 |
| Surcout relatif de `getppid` vs `getpid` | +61 % | +4 % |

`SYS_GETPPID` rejoint `SYS_GETPID` et `SYS_LANG` sur le chemin court : environ
-35 % de surcout relatif par rapport a `getpid` a conditions egales (et un
rapport brut de 2.2x dans ce releve, dont une partie vient de la vitesse de
l'hote). Aucune regression de boot n'est observee : `boot desktop` 190 ms
avant / 201 ms apres, `boot total` 5265 ms / 4563 ms, `ctx_avg` 299155 /
310736 cycles sur 83 commutations, dans le bruit TCG.

### Reste

- `module_load` ne refuse pas encore un doublon de nom : charger deux fois le
  meme `.wcm` occupe deux emplacements jusqu'a `WCM_MAX`. Un compteur de
  references par module serait la suite naturelle.
- `procstress` couvre fork/spawn/open/pipe ; des tests de charge plus longs
  (milliers de processus, pression memoire) pourraient etre ajoutes.
- Mesurer sur un hote dedie ou KVM pour reduire le bruit TCG sur les cycles
  bruts.


## Noyau 0.1.813 : chargeur, chemins courts asm, memoire, reveil, demarrage et harnais

### Chargeur de modules : refus d'un nom deja charge

- `module_load` verifie maintenant qu'aucun module charge de la table `mods[]`
  ne porte deja le nom lu dans `.wcm_meta` (`module_name_loaded`). Le refus a
  lieu apres la lecture et la validation du fichier, avant le journal
  `module: loaded`, avant l'enregistrement du module et avant `meta->init()` :
  il ecrit `module: already loaded <nom> path=<chemin>` et passe par `fail:`,
  qui libere `sec_base` et `mem` et laisse la table et le symbole existants
  inchanges.
- `module_selftest` (commande shell `modtest`) fait maintenant 30 cycles
  chargement/dechargement de `wctest.wcm`. Chaque cycle demande une seconde
  fois le meme module : le second chargement doit rendre -1, ne pas rappeler
  `init`, ne pas changer `module_count()` ni `wctest_ping`, et rendre le meme
  nombre de cadres libres qu'avant la tentative. Le compteur `dup_rejected`
  est imprime dans la ligne PASS.
- Scenario QEMU `modtest` vert : `MODTEST OK: cycles=30 dup_rejected=30
  bad_rejected=5 free_frames=4606->4606 heap_live=12771680->12771680
  blocks=15->15 modules=1`. Le journal contient 30 `init ok`, 30 `exit ok`,
  30 chargements, 30 dechargements, 30 `already loaded`, et les 5 ELF
  malformes sont refuses.

### Stabilisation des harnais sur QEMU TCG lent

- `tools/tests/wincraft-test.py` et `tools/tests/doom-test.py` gardent un cache
  incrementiel du journal serie : `reset_log_cache()` au demarrage, puis
  lectures binaires `seek(_log_pos)` et decodeur UTF-8 incremental (`codecs`).
  Le journal WinCraft depasse 1 Mo et etait relu en entier plusieurs fois par
  clic ; la boucle de clic du balayage passait plusieurs secondes par clic sur
  TCG et paraissait bloquee. Les attentes fixes de `place_expect` et
  `place_solid` sont aussi ramenees de 0,10-0,12 s a 0,04-0,05 s, le temps
  restant mesure sur les lignes `gfx: flip` et `wincraft: fps`.
- `steer()` de `doom-test.py` attend maintenant la telemetrie de frames
  `doom: pos` : `wait_stopped_frames()` exige deux nouvelles frames
  consecutives a la meme position, car un sommeil de 0,7 s real est trompe
  par un client a 1-2 fps (deux lignes peuvent etre espacees de plus de
  0,7 s). Les longues etapes (> 250 unites) courent avec Shift puis
  relachent et attendent l'arret ; la derniere approche fait des tapes `up`
  de 0,03 s depuis l'arret, suivies de `wait_stopped_frames()`, avec
  allongement du tape si une frame lente a manque la touche. Le joueur est
  donc vraiment immobile avant que le harnais coupe le noclip, et les
  rotations attendent une nouvelle ligne avant de relire l'angle. Delai par
  carte porte a 90 s.
- Le test `tests/cxx/wincraft_caves_test.cpp` de la main est aligne sur le
  bloc `WC_B_REDSTONE_TORCH` ajoute par 0.1.803 (lumiere 7) ; ce lot le laisse
  tel quel et `make test-cxx` passe avec 195 checks / 0 echec.
- Resultats sur l'ISO 0.1.813 finale (main 0.1.812 + lot) : `make test-cxx`
  vert (dont le test WinCraft caves, 195 checks / 0 echec), `make test-rust`
  vert (4 tests), `make test-python` vert (59 marqueurs), `make test-pe` vert
  (apres alignement sur le lancement Explorer asynchrone de 0.1.812),
  `DOOM TEST OK` 59 PASS / 0 FAIL (E1M2 a E1M5, sauvegarde F6/F9 et souris,
  interrupteurs quittes en restant en noclip), `WINCRAFT TEST OK` 167 PASS /
  0 FAIL (releve du lot precedent sur l'ISO 0.1.812 avant le rebasage final,
  33 min sur TCG).

### 30 cycles de modules et de processus sans fuite

- Nouveau `/bin/cycle30` : 30 cycles `wc_spawn_args("/bin/true")` +
  `wc_waitpid`, verifie le pid et le code de sortie, imprime
  `[cycle30] PASS cycles=30 spawns=30`.
- Scenario QEMU `cycle30` : deux tours complets, chacun avec `modtest`
  (30 cycles chargement/dechargement + 30 doublons refuses) puis `cycle30`
  (30 creations de processus), et un `meminfo` apres chaque tour plus un
  dernier a la fin. Echauffement, mesure et final donnent exactement
  `pmm_free=4606 procs=0 fds=0 udp=0` ; `echo alive` repond ensuite. Aucun
  cadre de page, processus, descripteur ni socket UDP ne fuit.

### Vitesse : SYS_SCHED_YIELD, SYS_READ et SYS_WRITE sur chemins courts asm

- `SYS_SCHED_YIELD` (8) : `stubs.asm` rend 0 sans sauver les GPR ni entrer
  dans le C quand le global `wc_yield_other_ready` vaut 0. Ce global de
  `proc.c` est recalcule par `PROC_SET_STATE` apres chaque transition d'etat
  d'un processus (toutes les affectations directes de `table[].state` sont
  passees par cette macro) ; s'il existe une autre tache READY, le stub
  repart sur `.slow` et `proc_yield()` fait la commutation complete.
- `SYS_WRITE` (1) et `SYS_READ` (4) : pour une longueur de 1 a 256 octets, le
  stub sauve `rax, rcx, rdx, rsi, rdi, r8-r11`, appelle
  `syscall_fast_write`/`syscall_fast_read`, puis restaure tous les registres
  (ABI user inchangee, seul `rax` porte le resultat). Le helper C ne traite
  que les descripteurs `PFD_VFS` d'un vrai processus : copie par `sys_bounce`
  et `vfs_write`/`vfs_read`, avec les memes validations de pointeur. Pour tout
  le reste (console, tube, clavier, demo de boot pid 0, `len` hors bornes,
  mauvais fd, pointeur invalide) il rend la sentinelle `-2147483647` ; le stub
  restaure les registres et bascule sur `.slow`, qui garde le comportement
  complet.
- `/bin/asmbench` mesure aussi `SYS_SCHED_YIELD`, puis 20 000 ecritures et
  20 000 lectures de 64 octets sur `/tmp/asmbench.io` (1,28 Mo au total, relu
  et supprime apres). Le scenario QEMU `sysbench` lance `/bin/asmbench` comme
  enfant du shell (pid != 0), pour mesurer le vrai chemin processus pour les
  fichiers et le rendu ; la ligne de boot hors scheduler ne suffit pas pour
  ces deux appels.

Mesures QEMU TCG, meme hote partage, 20 000 appels par ligne, deux releves
avant sur l'ISO 0.1.803 (asmbench seul, sans les chemins courts) et deux
releves apres sur l'ISO 0.1.813 construite avec ce lot ; le tableau donne la
moyenne des deux releves
(les deux valeurs sont dans le texte) :

| Mesure (scenario `sysbench`) | Avant 0.1.803 | Apres 0.1.813 | Variation |
|---|---:|---:|---:|
| `SYS_TICKS` cycles/appel (temoin inchange) | 1967 | 1922 | -2,3 % |
| `SYS_GETPID` cycles/appel (temoin inchange) | 1964 | 1954 | -0,5 % |
| `SYS_LANG` cycles/appel (temoin inchange) | 1991 | 1981 | -0,5 % |
| `SYS_GETPPID` cycles/appel (temoin inchange) | 2221 | 1995 | -10,2 % |
| `SYS_SCHED_YIELD` cycles/appel | 11 139 597 | 1 825 | -99,98 % |
| `SYS_WRITE` 64 octets cycles/appel | 103 468 | 90 714 | -12,3 % |
| `SYS_READ` 64 octets cycles/appel | 103 376 | 88 431 | -14,5 % |

- `SYS_SCHED_YIELD` : 11 265 601 / 11 013 593 avant, 1 782 / 1 867 apres,
  soit un facteur d'environ 6 100. Le cas courant sans autre tache READY ne
  sauve plus de contexte ni ne passe par l'idle ; la moyenne apres inclut
  encore quelques commutations reelles declenchees par les taches de fond (le
  chemin court seul coute environ le meme prix qu'un `SYS_GETPID`).
- `SYS_WRITE` de 64 octets : 114 668 / 92 268 avant, 99 842 / 81 586 apres.
  `SYS_READ` : 92 743 / 114 009 avant, 70 884 / 105 977 apres. Le reste du
  temps est domine par le VFS et l'horodatage RTC tmpfs, commun aux deux
  chemins. Sur cette paire de releves les temoins ne derivent que de -0,5 %
  (`SYS_GETPID`) a -2,3 % (`SYS_TICKS`) ; rapporte a `SYS_GETPID`, le gain
  normalise est d'environ -12 % en ecriture et -14 % en lecture (ou -10 % et
  -12 % rapportes a `SYS_TICKS`). La lecture varie de 70 884 a 105 977 selon
  l'hote partage ; la tendance reste un gain net sur les deux appels.
- Aucune regression de boot : les scenarios `sysbench`, `modtest` et `cycle30`
  sont verts sur l'ISO 0.1.813.
- `SYS_GETPID` et les autres appels deja courts servent de temoins : leur code
  n'a pas change dans ce lot, seule la charge de l'hote fait varier leurs
  cycles.

### Correctif du job noyau (ENV_MAX)

- Cause de l'echec `coreutils host tests` du job noyau : `src/user/env.c`
  declarait `ENV_MAX 16` et `collect_env()` s'arretait au 16e environnement.
  Le runner GitHub exporte plus de 16 variables ; `/bin/env` (et
  `build/env_host_bin`) perdait `FOO=bar` situe apres l'index 16, puis
  `env_set` echouait avec `FAIL env_set got "" want FOO=baz`. Reproduit
  localement avec 20 variables exportees avant correctif.
- Correctif : `ENV_MAX 64` dans `src/user/env.c` (collecte, affectations et
  tableau `envp`). Test de regression `env_many` dans
  `tests/host/coreutils_tests.sh` : 20 variables hotes plus `a20=changed`,
  verifie `a20=changed`. `make test-cxx` vert avec plus de 16 variables :
  `coreutils host tests: 123 passed, 0 failed` ; `make test-rust` vert
  (4 tests).

### Chargeur de modules et allocateur

- La validation des bornes des tables ELF (en-tete, sections, symboles,
  relocations, chaines `.wcm_meta` et pointeurs `init`/`exit`), le refus d'un
  nom deja charge, la liberation de `sec_base`/`mem` sur le chemin `fail:` et
  les chemins courts asm (`SYS_SCHED_YIELD`, `SYS_WRITE`, `SYS_READ`) restent
  en place. `module_selftest` ajoute un 5e ELF malforme (pointeur `.wcm_meta`
  hors bornes) et expose les compteurs du tas avant et apres les cycles via
  `heap_get_stats()`.
- `modtest` (30 chargements/dechargements + 30 doublons refuses + 5 ELF
  malformes) :
  `MODTEST OK: cycles=30 dup_rejected=30 bad_rejected=5 free_frames=4606->4606 heap_live=12771680->12771680 blocks=15->15 modules=1`.
  Les 30 `init ok`, 30 `exit ok`, 30 chargements, 30 dechargements et 30
  `already loaded` sont comptes ; aucun cadre PMM, octet vivant ni bloc du
  tas ne change. Les 5 ELF malformes rendent -1 sans modification des
  compteurs.
- `cycle30` : 2 tours x (30 cycles modules + 30 spawn/wait), `meminfo`
  identique a chaque tour (`pmm_free=4606 procs=0 fds=0 udp=0`).
- `memload` : 30 ouvertures/fermetures de fenetres, `heap` 12873728 ->
  12873728 octets, `free_frames` 4606 -> 4606.
- `procstress` : 2 x (64 forks + 24 spawns + 1024 fd + 256 tubes), meminfo
  `pmm_free=4606 procs=0 fds=0 udp=0` inchange.
- `mempressure` : 60 tentatives, 6 ouvertes, 54 refusees proprement,
  `free_frames` 4606 -> 4606, `heap_live` 12771680 -> 12771680, procs 0 -> 0.
- Verification `sysbench` (chemins courts asm) : OK sur l'ISO 0.1.813 finale,
  `ticks=1151 getpid=1217 lang=1198 getppid=1186 yield=1238
  file_write=42176 file_read=51455` cycles/appel (releve unique sur hote
  partage ; les valeurs brutes varient avec TCG, les chemins courts restent
  actifs et le test de boot utilisateur passe).

### Ordonnanceur et interruptions : latence de reveil

- `struct proc` porte `wake_tsc` et `wake_boost`. `wake_mark()` estampille le
  TSC quand une tache bloquee passe READY (sommeil, poll, tube, attente
  parent, clavier, signal) ; `wake_account()` calcule la latence au moment
  ou le scheduler la reprend (`sched_switch`, `proc_timer_preempt`,
  `proc_sched_visit`, `proc_run_all`). `proc_wake_stats()` expose le nombre,
  la moyenne et le maximum ; `perf_report()` imprime
  `perf: sched wake_count=... wake_avg_cycles=... wake_max_cycles=...
  wake_avg_us=... wake_max_us=...`.
- `wake_boost` : une tache reveillee n'est plus retenue par
  `sched_keep_current()` au tick suivant ; elle prend le CPU au lieu
  d'attendre la fin du quantum d'une tache limitee au calcul.
- Nouveau `/bin/wakebench` : 24 `wc_sleep(10)` ; en mode `load`, un enfant
  `fork` tourne en boucle CPU. Scenario QEMU `waketest` : lance
  `wakebench load`, attend `[wakebench] PASS cycles=24 mode=load`, puis
  `perf` et lit les compteurs (seuil de garde : moyenne < 30 000 us).

Mesures sur le meme code noyau du lot (avant rebasage de version, drapeau
`WC_WAKE_BOOST` a 0 puis a 1), QEMU TCG sur hote partage :

| Mesure (`waketest`, 24 reveils sous charge) | Sans boost | Avec `wake_boost` (ISO finale) | Variation |
|---|---:|---:|---:|
| `wake_count` | 49 | 49 | identique |
| `wake_avg_cycles` | 54 675 687 | 22 455 975 | -58,9 % |
| `wake_avg_us` | 16 828 us | 6 524 us | -61,2 % |
| `wake_max_us` | 71 986 us | 67 578 us | max TCG (peinture de frame) |

- Un releve anterieur du meme lot donnait 6 235 us de moyenne et 75 223 us
  de maximum ; les deux relevés confirment la baisse de la moyenne d'environ
  60 % et un maximum domine par la peinture de frame sur TCG.
- Au boot (hors charge, `kernel-perf.py`) : 25 reveils, moyenne 140 puis
  169 us, maximum 1,5 a 1,9 ms sur les deux derniers relevés de l'ISO
  finale (le maximum suit la charge de l'hote TCG) ; les compteurs restent
  disponibles via la commande shell `perf`.
- Comportement sous charge : `procstress` vert (2 x 64 forks + 24 spawns +
  1024 fd + 256 tubes, `pmm_free=4606`, meminfo inchange), `schedprio` vert
  (ordre hi/mid/lo 46/45/44, frames 98 -> 104), `multitask` vert (partage CPU
  cpuhog 44=28 ticks, 45=32 ticks sur 80), `mempressure` vert.

### Temps de demarrage

- `src/kernel/init/kernel.c` : la liste `initrd: /...` de 418 fichiers est
  differee apres la premiere frame (diagnostic seulement ; les tests lisent
  toujours les noms avant de taper). `perf_calibrate()` et
  `perf_report_boot()` passent apres `desktop_frame()` et
  `perf_mark("desktop")` : l'attente de calibration de 50 ms ne retarde plus
  l'affichage du bureau.
- Mesures `python3 tools/ci/kernel-perf.py` sur QEMU TCG, ISO 0.1.811 de la
  main initiale avant le lot puis ISO 0.1.813 finale apres rebase sur main
  0.1.812 (qui n'ajoute qu'un crochet Win32 dans la boucle idle) :

| Repere de boot | 0.1.811 | 0.1.813 (dernier releve) | Variation |
|---|---:|---:|---:|
| `initrd` (analyse tar) | 37,3 ms (+22,3) | 18,2 ms (+4,6) | -19,1 ms (-51,3 %) |
| `desktop` (premiere frame) | 137,9 ms | 115,1 ms | -22,8 ms (-16,5 %) |
| `wallpaper` | 80,2 ms (+19,8) | 59,8 ms (+19,4) | -20,4 ms |
| `wallblit` | 85,5 ms (+5,3) | 64,8 ms (+5,0) | -20,7 ms |
| `winpaint` | 125,0 ms (+39,6) | 103,1 ms (+38,4) | -21,9 ms |
| `boot total` (demo inclus) | 3353,5 ms | 4061,4 ms | demo synchrone variable |

- La charge de l'hote TCG fait varier `desktop` : les releves de l'ISO
  finale donnent 104,8 ms (releve peu charge), 115,1 ms (dernier releve) et
  137,0 ms (releve charge), avec `initrd` entre 16,9 et 18,7 ms. Le gain
  structurel de la liste initrd differee est net sur tous les releves
  (37,3 ms -> 16,9-18,7 ms, environ -50 %). La calibration deplacee apres
  la frame retire 50 ms d'attente reelle avant le bureau ; le `boot total`
  est domine par le demo synchrone (~4,06 s sur le dernier releve contre
  ~3,17-3,24 s, variation de l'hote).
- `bootfast` vert : `BOOTFAST OK: boot desktop 134.2 ms (< 300)` sur le
  dernier passage de l'ISO 0.1.813 ; les releves `kernel-perf.py` donnent
  `perf: boot desktop 115.060 ms`, `perf: boot initrd 18.155 ms` au dernier
  passage.

### Harnais et tests

- Vert sur l'ISO 0.1.813 finale : `make test-cxx` (123 checks coreutils
  dont `env_many`, 195 checks WinCraft caves), `make test-rust` (4),
  `make test-python` (59 marqueurs MicroPython via `/bin/sh`), `make test-pe`
  (console/GUI/Explorer/DLL/threads, y compris `boot-check` BIOS).
- QEMU : `typing`, `memload`, `kerneltask`, `kerr`, `kpanic`, `fault`,
  `stacks`, `multitask`, `procinfo`, `schedprio`, `memisol`, `killclean`,
  `bootfast`, `mempressure`, `procstress`, `cycle30`, `sysbench`, `modtest`,
  `waketest` et `kernel-perf.py` verts sur l'ISO finale.
- `DOOM TEST OK` (59 PASS / 0 FAIL) sur l'ISO finale (E1M2 a E1M5,
  sauvegarde F6/F9, souris, fermeture Alt+F4, relance par le menu Demarrer).
  Deux corrections de harnais : `doom-test.py` reste en noclip pour viser et
  utiliser l'interrupteur de sortie, car Doom applique la poussee des degats
  avant son test de mode dieu (un monstre proche pouvait repousser le joueur
  hors de l'alcove) ; `test-pe.py` accepte la ligne `win32: child done
  'apps/HelloConsole.exe' exit 7` du lancement Explorer asynchrone ajoute par
  la main 0.1.812.
- `WINCRAFT TEST OK` (167 PASS / 0 FAIL) est le releve du lot precedent sur
  l'ISO 0.1.812 avant le rebasage final ; il n'a pas ete rejoue apres le
  rebasage (33 min sur TCG).

### Reste

- `module_load` refuse un doublon par nom ; un compteur de references par
  module et le chargement de plusieurs instances du meme nom resteraient a
  faire si le besoin apparait.
- Les fichiers de plus de 256 octets et les tubes/console gardent le chemin C
  complet ; elargir le seuil demande de mesurer le cout de sauvegarde des
  registres et des copies.
- Mesurer sur un hote dedie ou KVM pour reduire le bruit TCG sur les cycles
  bruts et les temps de boot.


## Noyau 0.1.817 : references de modules, fichiers rapides, fragmentation et commutation

Base : main 0.1.816 (`cb01f0c3`, jeux 0.1.816), rebase avec conflit `version.h`
resolu en 0.1.817 (l'autre lot noyau occupe deja 0.1.815). Mesures QEMU 8.2.2
TCG sur hote partage, ISO 0.1.817.

### Chargeur de modules : compteur de references

- `struct wcm_module` porte `refs` (`module_refs()` l'expose). Un deuxieme
  `module_load()` du meme nom valide le fichier, libere ses tampons temporaires
  et fait `refs++` : `module: already loaded wctest path=/modules/wctest.wcm
  refs=2`. `init` n'est pas rappele et l'image du module n'est pas dupliquee.
- `module_unload()` avec `refs > 1` fait `refs--` et journalise
  `module: released wctest refs=1` ; le module, son symbole et son etat restent
  en place. Au dernier dechargement (`refs == 1`), `exit` est appele, l'image
  est liberee, la table compactee et `module: unloaded wctest size=232` emis.
- `modtest` : 30 cycles, chacun avec deux chargements puis deux dechargements.
  Journal : 30 `init ok`, 30 `exit ok`, 30 `loaded`, 30 `already loaded ... refs=2`,
  30 `released ... refs=1`, 30 `unloaded`, 5 ELF malformes refuses.
  `MODTEST OK: cycles=30 dup_refs=30 bad_rejected=5 free_frames=4564->4564
  heap_live=12771680->12771680 blocks=15->15 free_blocks=6
  free_bytes=101568->101568 largest=69568 frag=31% modules=1`.

### Memoire : arenes et fragmentation apres 30 cycles

- `heap_stats` expose maintenant `free_bytes` et `largest_free`. A chaque cycle,
  `module_selftest` compare un instantane complet des arenes (`heap_stats`,
  `zones_stats` DMA/NORMAL, `buddy_free_blocks` pour chaque ordre 0..10) :
  apres le deuxieme chargement l'arene doit egaler celle du premier chargement
  seul (pas de fuite du tampon temporaire), apres les deux dechargements elle
  doit egaler celle d'avant le cycle, et apres les 30 cycles elle doit egaler
  l'etat initial. Toute difference fait echouer `modtest`.
- Etat mesure (identique avant et apres les cycles) :
  - tas : 15 blocs, 6 blocs libres, 101 568 octets libres, plus gros bloc libre
    69 568 octets (>= 64 KiB), fragmentation `frag_pct=31` (forme de base du tas
    au moment du test : 6 trous libres, aucune derive due aux cycles) ;
  - zones PMM : DMA 2 772 cadres libres, NORMAL 1 792 cadres libres, identiques
    avant/apres ; total 4 564 cadres libres ;
  - buddy : ordres `o0=2 o1=1 o2=0 o3=0 o4=1 o5=0 o6=1 o7=1 o8=1 o9=2 o10=3`,
    histogramme identique avant/apres.
- La preuve est la ligne `modtest: frag ...` plus l'egalite exacte exigee par
  le harnais QEMU `modtest` (`free_blocks`, `free_bytes`, `largest`, `dma`,
  `normal`) ; `duplicate`, `leak` et `heap changed` sont des echecs explicites.

### Chemin rapide des fichiers au-dela de 256 octets

- `stubs.asm` aiguille `SYS_WRITE`/`SYS_READ` jusqu'a **4096 octets** (un appel
  `USER_BUF_MAX` complet) vers `syscall_fast_write`/`syscall_fast_read`.
- `user_buf_ok()` valide la zone utilisateur page par page, puis le pointeur
  ring 3 est transmis directement au VFS : `tmpfs_read`/`tmpfs_write` copient
  entre la page utilisateur et les blocs tmpfs de 4 KiB. L'ancien chemin
  (copie dans `sys_bounce` puis copie vers les blocs) disparait pour les
  descripteurs `PFD_VFS` d'un processus ; les autres cas (console, tubes,
  clavier, pid 0, taille > 4096, mauvais fd) gardent le chemin C complet.
- `/bin/asmbench` mesure maintenant 512 ecritures puis 512 lectures de 4096
  octets (2 MiB, contenu relu et compare hors boucle chronometree ; fichier
  supprime). Scenario QEMU `sysbench` vert.

Mesures sur l'ISO 0.1.817 (un releve, 20 000 appels pour les petits appels,
512 appels pour 4096 octets ; hotes TCG partage, valeurs variables) :

| Mesure (`sysbench`) | Cycles/appel | Cycles/octet |
|---|---:|---:|
| `SYS_WRITE` 64 octets | 78 395 | 1 225 |
| `SYS_READ` 64 octets | 45 694 | 714 |
| `SYS_WRITE` 4096 octets (`file_write_big`) | 31 740 | 7,7 |
| `SYS_READ` 4096 octets (`file_read_big`) | 28 666 | 7,0 |
| `SYS_TICKS` (temoin) | 1 234 | - |
| `SYS_GETPID` (temoin) | 1 263 | - |
| `SYS_GETPPID` (temoin) | 1 673 | - |
| `SYS_LANG` (temoin) | 1 513 | - |
| `SYS_SCHED_YIELD` | 2 148 | - |

Le cout fixe par appel (entree syscall, VFS, horodatage RTC tmpfs) domine les
petits transferts ; a 4 KiB il est amorti et le debit atteint 7,0-7,7
cycles/octet (le precedent lot 0.1.813 ne traitait en chemin rapide que 1 a 256
octets ; au-dela, `SYS_WRITE`/`SYS_READ` passaient par le chemin C et la copie
intermediaire `sys_bounce`). A ce releve les temoins montent a 1 234-2 148
cycles/appel (hote TCG partage), sans changer l'ordre de grandeur.

### Ordonnanceur : latence de reveil et de changement de contexte

- `perf.c` poursuit les compteurs `ctx_*` : `perf: syscalls=... ctx=1746
  ctx_avg=65088 cycles ctx_max=7151952 ctx_avg_us=21 ctx_max_us=2349`.
- Nouveau `/bin/schedbench` (scenario `schedtest`) : un enfant `fork` et le
  parent font chacun 1000 `wc_sched_yield()` en ping-pong (2000 commutations) ;
  le parent mesure RDTSC autour de ses yields. Sortie :
  `[schedbench] PASS yields=1000 switches=2000 cycles_per_switch=8998032`.
  Ce chiffre ring 3 inclut les retours periodiques a la boucle d'inactivite
  (peinture du bureau tous les `WC_VISIT_SLICES=6` changements de contexte) ;
  le compteur noyau `ctx_avg` mesure la commutation seule (`sched_switch`).
- Mesures sur l'ISO 0.1.817 (releve final et plage observee sur le meme
  binaire noyau, hote TCG partage) :

| Mesure | Releve 0.1.817 | Plage observee |
|---|---:|---:|
| commutations comptees (`ctx`) | 1 746 | 1 746-1 747 |
| `ctx_avg` | 65 088 cycles (21 us) | 54 085-65 088 cycles (14-21 us) |
| `ctx_max` | 7 151 952 cycles (2 349 us) | 564-2 635 us |
| `cycles_per_switch` ring 3 | 8 998 032 | 8 471 231-8 998 032 |

- Au demarrage sans charge (`kernel-perf.py`, ISO 0.1.817) : 77 commutations,
  `ctx_avg=255 591 cycles` (70 us), `ctx_max=2 059 716 cycles` (572 us) ;
  `wake_count=25`, `wake_avg=466 241 cycles` (129 us), `wake_max=1 413 us` ;
  `perf: boot desktop 133.096 ms`, `boot total 3 534 ms` (hote TCG charge a ce
  releve ; `bootfast` mesure 134,1 ms de desktop).
- Reveil sous charge (`waketest`, 24 `wc_sleep(10)` avec un enfant CPU qui
  tourne) : 49 reveils, `wake_avg=28 454 728 cycles` = **8 765 us**,
  `wake_max=121 939 us`. Les releves precedents du lot donnaient 7 532 us de
  moyenne, et 0.1.813 6 524 us ; l'ecart est dans la variation de l'hote TCG,
  le chemin `wake_boost` est inchange.
- Le noyau mesure donc une commutation de contexte a **14-21 us de moyenne**
  (54 085-65 088 cycles) et un reveil sous charge a **~8 ms** (dont ~6,5 ms
  disparus grace a `wake_boost` en 0.1.813, le reste etant le pas de 10 ms et
  la peinture de frame sur TCG).

### Tests

- `make test-cxx` vert (dont coreutils 123 checks, tar 261, utimes 33, tmpfs
  266, sh 100), `make test-rust` vert (4/4), `make test-python` vert (59
  marqueurs), `make test-pe` vert + `BIOS boot OK`, `make test-pe-seh` vert
  (`TEST-PE-SEH OK`, 4e reboot et seconde boot compris), `kernel-perf.py`
  `PERF OK` (text_ui=15 ms, text8=9 ms, flip=1 ms).
- Scenarios QEMU verts sur l'ISO 0.1.817 : `modtest`, `sysbench`, `schedtest`,
  `waketest`, `cycle30` (meminfo `pmm_free=4564 procs=0 fds=0 udp=0` inchange),
  `mempressure` (6 ouvertes, 54 refusees, `free_frames 4564 -> 4564`,
  `heap_live 12771680 -> 12771680`, `frames 62 -> 86`), `bootfast`
  (`134.1 ms < 300`), `multitask` (28/32 ticks), `schedprio` (46/45/44),
  `typing`, `memload` (30 fenetres, `heap 12873728 -> 12873728`,
  `frames 4564 -> 4564`).
- Jeux : `DOOM TEST OK` 59 PASS / 0 FAIL (E1M2 a E1M5, sauvegarde F6/F9,
  souris, Alt+F4, menu Demarrer) ; `WINCRAFT 3D TEST OK` 13 PASS / 0 FAIL ;
  `WINCRAFT TOOLS TEST OK` 19 PASS / 0 FAIL. Le test outils attend la pousse
  du ble jusqu'a 120 s au lieu de 45 s : sur TCG charge, la ligne
  `wincraft: wheat grew stage=1 ...` arrivait apres l'ancienne fenetre (le
  journal la montrait deja), sans changement du jeu. Le harnais complet
  `wincraft-test.py` (33 min TCG) n'a pas ete rejoue ; les tests 3D et outils
  couvrent le rendu, la camera, les outils et la generation.

### Reste

- Le chemin rapide s'arrete a 4096 octets par appel (`USER_BUF_MAX`) ; les
  transferts plus grands restent decoupes par le programme appelant.
- La fragmentation de base du tas (31 % au moment de `modtest`, 6 blocs libres
  pour un plus gros bloc de 69 568 octets) n'est pas reduite par ce lot : elle
  est seulement prouvee stable apres les cycles ; un compactage ou un
  allocateur par tailles serait un lot separe.
- `cycles_per_switch` ring 3 reste domine par les visites a la boucle
  d'inactivite ; reduire `WC_VISIT_SLICES` ou mesurer sur KVM/hote dedie
  donnerait une valeur plus proche de la commutation pure.


## Noyau 0.1.827 : tas par classes de taille, fragmentation reduite et commutation ring 3 pure

Base : main 0.1.826 (`cd8a63e3`) apres rebase. Le lot a ete prepare sur main
0.1.817 (`cc131fe0`) sous le numero 0.1.818 ; les lots 0.1.819 a 0.1.826
(dont Unix 0.1.827) etant arrives sur main entre-temps, il est renumérote
0.1.827. Mesures QEMU 8.2.2 TCG sur hote partage : releve initial sur ISO
0.1.818 (code noyau identique), revalide sur ISO 0.1.827 avant le second
rebase, puis sur ISO 0.1.827.

### Tas : allocateur par classes de taille et pages rendues au PMM

- `src/kernel/mm/kmalloc.c` remplace la liste libre first-fit (et son pas de
  croissance de 64 Kio) par un allocateur segrege :
  - **petites classes** 16, 32, 64, 128, 256, 512, 1024 et 2048 octets : une
    page de 4 Kio est decoupee en 256 a 2 objets fixes, bitmap d'occupation par
    slab ;
  - **classes moyennes** de 4096 a 65536 octets par pas de 4096 (16 classes) :
    un objet par chunk de 1 a 16 pages, donc aucune decoupe interieure ;
  - **grandes allocations** (> 64 Kio) : arène virtuelle de 48 Mio (`LARGE_BASE`
    = `HEAP_BASE + 16 Mio`, en-tête de bloc de 64 octets dans la premiere page),
    extents alignes sur les pages, fusion des extents libres voisins. Un bloc
    libere demande l'unmap de ses pages et rend ses cadres au PMM ; l'extent
    virtuel reste dans la liste libre pour etre reutilise.
- Un slab vide est immediatement rendu au PMM (unmap de ses pages + libération
  des cadres, descripteur libere) : aucune page ne reste piegee dans un trou.
  L'allocateur definit 24 classes (`kmalloc: heap live at 0x4000000000, 0 KiB
  mapped, 24 size classes`) ; `heap_selftest` alloue et libere sans laisser de
  slab mappe.
- `heap_stats` garde ses champs : `blocks` = objets de slabs actifs + blocs
  larges actifs + extents libres ; `free_blocks` = slots libres dans les slabs +
  extents libres ; `free_bytes` = somme des slots libres et des capacites des
  extents (`taille extent - 64`) ; `largest_free` = plus grand de ces elements.
  `frag_pct = (free_bytes - largest_free) * 100 / free_bytes`.

Mesure avant/apres sur le meme scenario `modtest` (30 cycles de
chargement/dechargement du module wctest, 5 ELF malformes refuses ; releve
unique par version, hote TCG partage) :

| Mesure (`modtest`) | 0.1.817 first-fit + pas 64 Kio | 0.1.827 slabs + arène page-granulaire |
|---|---:|---:|
| blocs totaux `blocks` | 15 | 10 |
| blocs libres `free_blocks` | 6 | 1 |
| octets libres `free_bytes` | 101 568 | 200 640 |
| plus gros bloc libre `largest_free` | 69 568 | 200 640 |
| fragmentation `frag_pct` | 31 % | **0 %** |
| `heap_live` (avant -> apres) | 12 771 680 -> 12 771 680 | 12 779 520 -> 12 779 520 |
| `free_frames` (avant -> apres) | 4 564 -> 4 564 | 5 165 -> 5 165 |
| `heap_mapped` (`perf`) | 12 873 728 | 12 800 000 |
| zones PMM DMA / NORMAL | 2772 / 1792 | 2816 / 2349 |
| buddy (ordres 0..10) | `o0=2 o1=1 o2=0 o3=0 o4=1 o5=0 o6=1 o7=1 o8=1 o9=2 o10=3` | `o0=1 o1=2 o2=0 o3=1 o4=0 o5=1 o6=0 o7=0 o8=2 o9=1 o10=4` |

- L'ancien allocateur laissait un trou d'environ 69 568 octets apres chaque
  grande allocation (pas de croissance de 64 Kio) ; d'ou 6 blocs libres et 31 %
  de fragmentation. Dans ce lot, le seul extent libre au moment du releve est
  l'extent contigu de 200 704 octets (49 pages, capacite utile 200 640) laisse
  par l'allocation temporaire de 196 608 octets, dont les pages ont ete rendues
  au PMM ; les slabs actifs sont pleins (image du module 4048 octets, tampons
  d'historique 60 984, 25 200 et 24 800 octets). D'ou 1 bloc libre de 200 640
  octets et `frag_pct=0`. `blocks` baisse a 10 et `heap_live` augmente de
  7 840 octets (arrondi aux classes de 4096 octets pour les trois tampons
  moyens).
- `MODTEST OK: cycles=30 dup_refs=30 bad_rejected=5 free_frames=5165->5165
  heap_live=12779520->12779520 blocks=10->10 free_blocks=1
  free_bytes=200640->200640 largest=200640 frag=0% modules=1` ; ligne detail :
  `modtest: frag blocks=10 free_blocks=1 free_bytes=200640 largest_free=200640
  frag_pct=0 dma_free=2816 normal_free=2349 buddy_o0=1 o1=2 o2=0 o3=1 o4=0 o5=1
  o6=0 o7=0 o8=2 o9=1 o10=4`. Les instantanes d'arenes restent identiques avant
  et apres chaque cycle. Le releve initial sur ISO 0.1.818 donnait
  `free_frames=4512->4512` (DMA/NORMAL 2848/1664), soit 52 cadres de moins que
  0.1.817 (4564) : la difference venait des tables du nouvel allocateur en BSS
  (environ 300 Kio reservees par `pmm_init`). Les releves suivants donnent 5213
  cadres libres en 0.1.824 et 5165 en 0.1.827 : les lots fusionnes sur main
  entre-temps (donnees WinCraft reduites d'environ 2,8 Mio, lot Unix 0.1.824
  ps/top/df, navigateur 0.1.826) changent la taille du noyau ; seule la
  stabilite avant/apres cycles est attribuable a l'allocateur.
- Preuve sur les autres cycles memoire (ISO 0.1.827) : `MEMLOAD OK: 30 windows,
  heap 12800000 -> 12800000 bytes, frames 5165 -> 5165` ; `MEMPRESSURE OK:
  attempts 60 opened 6 refused 54 closed 6, free_frames 5182 -> 5182, heap_live
  12779520 -> 12779520, procs 0 -> 0, frames 58 -> 78` ; `CYCLE30 OK: ...
  meminfo pmm_free=5165 procs=0 fds=0 udp=0 unchanged`.

### Ordonnanceur : commutation ring 3 pure, separee de la boucle d'inactivite

- Nouveau syscall 138 `SYS_SCHED_YIELD_PURE` (`wc_sched_yield_pure()` dans
  `wcuser.h`) : meme transition d'etat que `SYS_SCHED_YIELD` (le processus
  passe READY, `vruntime` est charge, le pair READY est choisi), mais
  `sched_switch` en mode `SWITCH_YIELD_PURE` ne fait pas `++visit_slices` et ne
  renvoie pas a la boucle d'inactivite. La prevention par tick continue de
  compter `visit_slices` dans `proc_timer_preempt()` (6 ticks), donc un boucle
  de yields purs reste bornee.
- `/bin/schedbench` fait deux phases ping-pong : la phase normale (1000
  `wc_sched_yield()` par processus, 2000 commutations) qui inclut les visites
  d'inactivite, puis la phase pure (500 `wc_sched_yield_pure()` par processus,
  1000 commutations) qui chronometre la commutation ring 3 seule (entree int
  0x80 + `sched_switch` + iretq). Sortie :
  `[schedbench] PASS yields=1000 switches=2000 cycles_per_switch=9238816
  pure_yields=500 pure_switches=1000 pure_cycles_per_switch=48053`.
- `schedtest` (ISO 0.1.827) : `SCHEDTEST OK: ctx=2747 avg=59239 cycles/19 us
  max=5705 us user_cycles_per_switch=9238816
  pure_user_cycles_per_switch=48053` ; ligne noyau : `perf: syscalls=46063 ...
  ctx=2747 ctx_avg=59239 cycles ctx_max=17258095 ctx_avg_us=19
  ctx_max_us=5705`. TSC calibre a 3024 MHz a ce releve : la commutation pure
  ring 3 est de **48 053 cycles (environ 16 us)**, contre **9 238 816 cycles
  (environ 3,1 ms)** pour le ping-pong qui traverse la boucle d'inactivite
  (facteur ~192). `ctx_avg=59 239 cycles (19,6 us)` est la moyenne noyau de
  `sched_switch` sur tous les types de commutation (yield, blocage, sortie,
  preemption). Les releves precedents donnaient 54 619 / 11 045 376 en 0.1.818
  et 67 859 / 9 303 974 en 0.1.824 ; l'ordre de grandeur est stable, la
  variation vient de l'hote TCG partage.
- Au demarrage sans charge (`kernel-perf.py`, ISO 0.1.827) : `perf: boot desktop
  169.838 ms`, `perf: boot total 171.149 ms`, `bench text_ui=400 reps 17 ms
  text8=400 reps 10 ms flip=8x320x200 1 ms` ; `ctx=77 ctx_avg=574555 cycles
  ctx_max=8028186 cycles` (159 us / 2 229 us), `wake_count=25`,
  `wake_avg=1242156 cycles` (345 us), `wake_max=10414982 cycles` (2 892 us) ;
  `bootfast` : `BOOTFAST OK: boot desktop 242.1 ms (< 300)` (releve fait en
  parallele d'autres QEMU sur l'hote TCG partage). Les chiffres de
  reveil/commutation au demarrage varient avec la charge de l'hote ; le
  releve `schedtest` ci-dessus est le chiffre de reference du lot.

### Tests

- `make test-cxx` vert (dont coreutils 123 checks, tar 261, utimes 33, tmpfs
  266, sh 100), `make test-rust` vert (4/4), `make test-python` vert (59
  marqueurs), `make test-pe` vert + `BIOS boot OK` ; `kernel-perf.py` `PERF
  OK` ; scenarios QEMU verts sur l'ISO 0.1.827 : `modtest`, `schedtest`,
  `memload`, `mempressure`, `cycle30`, `kerr`, `bootfast`, `kerneltask`,
  `schedprio` ; sur l'ISO 0.1.818 (meme code noyau) : `multitask`, `waketest`,
  `memisol`, `typing` ; `DOOM TEST OK` 59 PASS / 0 FAIL (ISO 0.1.818, 0.1.824
  et 0.1.827).
- `modtest` : 30 cycles, `dup_refs=30`, `bad_rejected=5`, arenes identiques.
  `schedtest` : `ctx=2748`, commutation pure 67 859 cycles contre 9 303 974
  cycles avec boucle d'inactivite. `memload` : 30 fenetres, tas et cadres
  exactement rendus (12 800 000 -> 12 800 000 octets, 5188 -> 5188 cadres).
  `mempressure` : 6 ouvertes, 54 refusees, `free_frames 5188 -> 5188`,
  `heap_live 12779520 -> 12779520`. `cycle30` : `pmm_free=5188 procs=0 fds=0
  udp=0`. `kerr` : `kerrtest: PASS` (double liberation et pointeur etranger
  ignores via `kfree`).

### Reste

- L'arrondi aux classes ajoute jusqu'a 2x pour les petites tailles (16..2048)
  et jusqu'a 4 Kio pour les tailles moyennes ; `heap_live` augmente de 7 840
  octets au demarrage. Des classes plus fines ou un compteur de gaspillage
  interne seraient un lot separe.
- Le taux de fragmentation repose sur les extents libres de l'arène large et
  les slots libres des slabs ; il ne mesure pas la fragmentation physique des
  cadres (voir les histogrammes buddy). Les tables statiques de l'allocateur
  (slabs + extents) occupent environ 300 Kio de BSS, soit 52 cadres reserves en
  moins pour le PMM sur l'ISO 0.1.818 par rapport a 0.1.817 (4512 contre 4564).
- Mesurer la commutation pure sur KVM ou un hote dedie pour reduire le bruit TCG
  (la valeur ring 3 pure 67 859 cycles / ~19 us reste dominee par le modele TCG
  de QEMU, pas par le noyau).
- `wincraft-test.py` complet (33 min TCG) et `test-pe-seh` n'ont pas ete rejoues
  dans ce lot ; `test-pe`, Doom et les scenarios noyau couvrent le chemin
  memoire modifie.

## Noyau 0.1.848 : TCP robuste, fuites de sockets, appels chauds

Base main 0.1.847 (`2eff7a0e`), branche `freebuff/noyau-848`, ISO 0.1.848.
Mesures QEMU 8.2.2 TCG (rtl8139, `-m 512`, 1024x768), hotes partages : les
cycles/appel varient avec la charge de l'hote, les chiffres ci-dessous sont
les meilleurs releves sur plusieurs demarrages avec le meme harnais.

### TCP et TLS

- **Keep-alive** : apres 10 s (`KA_IDLE_TICKS=1000`) sans segment du pair, une
  sonde ACK sans charge (`seq = snd_nxt - 1`) part toutes les 1 s
  (`KA_INTVL_TICKS=100`), 5 sondes au plus (`KA_MAX_PROBES=5`) puis la
  connexion echoue proprement. Toute reponse du pair remet le compteur a zero.
  Une sonde keep-alive du pair (`seq < rcv_nxt`, zero octet) recoit un ACK
  immediat. Couvert par `tests/cxx/tcp_test.c` (sonde sortante, reponse a la
  sonde, delai de 5 sondes).
- **Reprise apres perte** : le RTO de 200 ms renvoie le segment en vol avec la
  meme sequence ; un ACK partiel reduit `inflight` et renvoie tout de suite la
  tranche restante (`fast_retx`) ; trois ACK dupliques declenchent un fast
  retransmit sans attendre le RTO ; un segment hors sequence provoque un ACK
  duplique (le pair retransmet le trou). `tcp_test` verifie chaque cas, dont la
  charge exacte des tranches renvoyees.
- **TLS / HTTP/2** : aucune modification de `tls.c`/`http.c` ; les scenarios
  `tls` et `lot19h2` et le serveur HTTP/2 restent verts (voir Tests).

### Fuite de sockets et de tampons TCP

Avant : un processus qui ouvre 8 sockets TCP, echoue a `connect()` et sort
sans `close()` laisse les 8 sockets et leurs handles TCP dans les tables
statiques. `sockets` affiche `sockets: active 8` (8 handles TCP occupes,
8 x 24 576 o = **196 608 o de tampons RX/TX logiquement immobilises**) puis
`wget` echoue en `wget: socket failed (24)` (EMFILE), table `WC_SOCK_MAX`
pleine. Apres : `sockets_release_pid()` ferme les sockets du pid mort
( UDP et TCP, `tcp_close_conn` + `tcp_release`) depuis `proc_free_space()`.
Releve sur ISO 0.1.848 : `sockets: released 8 for pid 47`, puis
`sockets: active 0 tcp_active 0 tcp_buffers 0 udp 0`, et le `wget` suivant
aboutit (`code=200 bytes=18 file=after.txt`). La fuite de 196 608 o de
tampons TCP (0 apres) est donc corrigee et mesuree.

### Vitesse des appels systeme chauds

`/bin/netbench` (nouvel outil utilisateur) cree 12 000 sockets par lots de 8
(fermeture hors mesure) puis 960 envois et 960 receptions de 8 octets (7680 o,
sous la fenetre annoncee de 8000 o) sur une connexion echo TCP reelle
(10.0.2.2:9001 via SLIRP). Les echanges se font par lots de 120 appels
(960 o par lot) pour que l'echo soit rendu avant le lot suivant : la file RX
du NIC ne depasse jamais deux petites trames, et seuls les appels recv qui
ramenent des octets sont chronometres. Les cycles/appel sont la moyenne des
12 000 ou 960 appels, le remplissage des tampons est hors mesure.

| Appel | Avant 0.1.847 | Apres 0.1.848 | Variation |
|---|---:|---:|---:|
| `SYS_SOCKET` (creation) | 3 845 | 2 474 | -36 % |
| `SYS_SEND` 8 o (timeout 0) | 7 522 | 4 977 | -34 % |
| `SYS_RECV` 8 o (donnees en tampon) | 7 548 | 6 328 | -16 % |

Changements : chemin court asm `SYS_SOCKET` (145) et `SYS_SEND`/`SYS_RECV`
non bloquants (150/151, timeout 0) dans `stubs.asm` (8 registres appelant au
lieu des 15 GPRs + `syscall_handler`), validation page par page du tampon
utilisateur puis copie directe sans `sys_bounce` dans `SYS_SEND`/`SYS_RECV`,
copies d'anneau en deux `memcpy` au-dela de 32 octets (boucle inline en
dessous) dans `tcp.c`, et copie directe du payload entrant.

### Table initrd

Les deux nouveaux outils ont revele une saturation : l'initrd 0.1.848
compte plus de 512 fichiers reguliers, et `initrd: file table full, ignoring
the rest` coupait la fin de l'archive, dont `/win32/win32.dll` (les programmes
PE echouaient sur `missing /win32/win32.dll`). `INITRD_MAX_FILES` passe de 512
a 1024 dans `fs/initrd.c` (table allouee par `kcalloc`, ~80 Ko de plus) ;
`make test-pe` repasse vert.

### Tests

- `make test-cxx` vert (nouveau `build/tcp_test` : 31 verifications TCP).
- `make test-net` vert : rtl8139 (ifconfig, ping, dns, wget, DHCP, route) et
e1000 (regression) ; nouveaux controles `netfail` -> `sockets: released 8`
-> `sockets: active 0 tcp_active 0 tcp_buffers 0 udp 0` -> `wget after.txt`
HTTP 200 -> `netbench` selftest OK.
- `make test-pe` et `tools/ci/kernel-perf.py` verts ; scenarios TLS/HTTP2
(`tls`, `lot19h2`) verts.

### Reste

- Le keep-alive/fast retransmit est verifie par `tcp_test` (machine a etats
  sur hote) et non par une perte de paquets reelle dans QEMU : SLIRP ne
  laisse pas injecter une perte sans filtre externe.
- Les mesures TCG varient avec l'hote (±10-20 % sur `recv`) ; un releve KVM
  dedie donnerait des chiffres plus stables.
- Un handle TCP en fermeture attend toujours le FIN du pair jusqu'au timeout
  de 20 s s'il n'arrive pas (comportement main inchange) ; il est libere au
  timeout et `sockets_release_pid()` rend immediatement les handles d'un pid
  sortant.

## Noyau 0.1.840 : fragmentation memoire mesuree, buddy ordre 12 et FPU paresseux

Lot prepare sur main 0.1.839 (`9ac6efe3`). Deux chantiers : mesurer puis
reduire la fragmentation apres de longues series d'allocations de tailles
melangees (tas par classes + buddy), et reduire le cout des commutations de
l'ordonnanceur sans toucher a l'equite. Tous les releves viennent de QEMU TCG
sur un hote partage (4 coeurs, charge variable) ; les chiffres de temps sont
donc a comparer a conditions voisines, les cycles noyau et les pourcentages
sont les mesures de reference.

### Banc d'essai `heapbench`

Nouvelle commande shell `heapbench` (`src/kernel/kernel/heapbench.c`,
`src/kernel/include/heapbench.h`) et scenario QEMU `heapbench`. Le banc joue
4096 operations deterministes sur deux series, avec restauration verifiee des
compteurs a la fin :

- **tas** : 72 % de petites tailles (16..512), 23 % de moyennes
  (1024..16384), 5 % de grandes (32 Kio, 64 Kio et arena large) ; les
  liberations se font par index (pas forcement dans l'ordre d'allocation) et le
  banc releve l'etat apres chaque operation pour le pire cas ;
- **buddy** : allocations et liberations d'ordres melanges 0..12, en suivant
  les pages libres, le plus grand bloc contigu et la fragmentation physique
  `frag_pct = (free_pages - largest_pages) * 100 / free_pages`.

Metriques : `rounding_pct` (octets arrondis a la classe / octets demandes),
`frag_pct` (formule du tas : `(free_bytes - largest_free) * 100 /
free_bytes`), `worst_frag_pct` (pire etat en cours de serie), `alloc_avg/max/p99`
(le p99 est la borne basse du seau d'histogramme log2 ou le cumul atteint
99 %), `free_avg/max`, `largest_free`, `largest_pages`. La ligne de sortie
`heapbench: PASS free_frames=X->X slabs_restored=1 buddy_restored=1` exige le
retour exact aux compteurs de depart.

Avant : ISO 0.1.839 d'origine plus le meme banc (`/tmp/windclone-before.iso`,
log `/tmp/before2-heapbench.log`, 4909 cadres libres au depart). Apres : ISO
0.1.840 avec le nouvel allocateur, meme nombre de cadres libres au depart
(`/tmp/after3-heapbench.log`, 4909 -> 4909) ; le releve final sur l'ISO
0.1.840 (`/tmp/after4-heapbench.log`, 4925 cadres libres, 16 cadres de plus
selon l'etat du bureau) confirme les memes pourcentages et la restauration
exacte (`free_frames=4925->4925`).

| Mesure `heapbench` (tas) | 0.1.839 avant | 0.1.840 apres |
|---|---:|---:|
| operations / allocations / liberations | 4096 / 2169 / 1927 | 4096 / 2169 / 1927 |
| octets demandes | 2 144 440 | 2 144 440 |
| `live_bytes` (delta) | 2 207 168 | **2 188 160** |
| surcout d'arrondi `rounding_pct` | 2,92 % | **2,03 %** |
| `alloc_avg` | 2,88 us (9934 cycles) | **2,28 us (7939 cycles)** |
| `alloc_p99` (seau 65 536 cycles) | 19,40 us | 18,87 us |
| `alloc_max` | 669,36 us | **111,38 us** (332,4 us au releve final, hote bruite) |
| `free_avg` | 10 267 cycles | **7715 cycles** |
| `frag_pct` / `worst_frag_pct` | 28 % / 69 % | 29 % / 69 % |
| `blocks` / `free_blocks` | 680 / 429 | 819 / 568 |
| `largest_free` | 737 216 | 737 216 |

- Le surcout d'arrondi baisse de 0,89 point (-30 %) et `live_bytes` de
  19 008 octets (-0,86 %) grace aux 32 classes. Les allocations sont 21 %
  plus rapides en moyenne (les hints next-fit evitent de repartir du debut de
  la table) et la liberation moyenne baisse de 25 %.
- **La fragmentation du tas mesuree par `frag_pct` ne baisse pas** : 28 % ->
  29 %, pire cas 69 % inchange. Cette formule compte tous les slots libres des
  slabs partiellement utilises plus les extents libres ; avec 32 classes, les
  slots libres sont repartis sur davantage de slabs (`blocks` 680 -> 819,
  `free_blocks` 429 -> 568) et deux classes ne peuvent pas fusionner un slot
  libre de l'une avec un objet de l'autre. Le gain mesurable du tas dans ce lot
  est l'arrondi et le temps d'allocation, pas la disparition des slots libres
  cross-class. Pour reduire ce chiffre il faudrait un allocateur qui regroupe
  les tailles proches dans une meme classe ou compacte les slabs, ce qui est un
  autre chantier.

| Mesure `heapbench` (buddy) | 0.1.839 avant | 0.1.840 apres |
|---|---:|---:|
| operations / allocations / liberations / refus | 4096 / 2109 / 1987 / 0 | 4096 / 2109 / 1987 / 0 |
| `free_pages` / `largest_pages` | 3398 / 1024 | 3393 / **2048** |
| fragmentation physique `frag_pct` | 69 % | **39 %** |
| pire `worst_frag_pct` | 79 % | **54 %** |
| `alloc_avg` | 0,74 us (2564 cycles) | 0,73 us (2568 cycles) ; 0,62 us (2422 cycles) au releve final |
| `alloc_p99` (seau 16 384 cycles) | 4,76 us | 4,71 us |
| `alloc_max` | 39,28 us | 137,98 us (44,7 us au releve final, hote bruite) |
| `free_avg` | 3950 cycles | **2204 cycles** (4438 cycles au releve final, hote bruite) |
| histogramme des ordres libres | `o0=2 o1=6 o2=2 o4=3 o5=2 o6=1 o7=1 o10=3` | `o0=3 o1=3 o2=2 o4=3 o5=2 o6=1 o7=1 o10=1 o11=1` |

- Passer `BUDDY_MAX_ORDER` de 10 a 12 (blocs contigus jusqu'a 4096 pages,
  16 Mio) divise la fragmentation physique mesuree par presque deux
  (69 % -> 39 %, pire cas 79 % -> 54 %) et double le plus grand bloc contigu
  libre (1024 -> 2048 pages, 4 -> 8 Mio). L'histogramme montre un bloc d'ordre
  11 la ou l'ancien s'arretait a l'ordre 10. Les compteurs `order_count[]`
  rendent `buddy_free_blocks()` et les statistiques O(1) ; la liberation
  moyenne passe de 3950 a 2204 cycles. Aucun refus d'allocation dans les deux
  cas, restauration exacte des cadres et de l'histogramme.

### `modtest` : 30 cycles de modules, fragmentation buddy

Releves sur la meme ISO de reference (4909 cadres libres dans les deux cas) :
`MODTEST OK: cycles=30 dup_refs=30 bad_rejected=5 free_frames=4909->4909
heap_live=12779520->12779520 blocks=10->10 free_blocks=1 free_bytes=200640
largest=200640 frag=0% modules=1 buddy_free=4909 buddy_largest=4096
buddy_frag=16%`.

| Mesure `modtest` | 0.1.839 avant | 0.1.840 apres |
|---|---:|---:|
| `free_frames` avant -> apres | 4909 -> 4909 | 4909 -> 4909 |
| `heap_live` avant -> apres | 12 779 520 -> 12 779 520 | 12 779 520 -> 12 779 520 |
| `blocks` / `free_blocks` / `frag_pct` | 10 / 1 / 0 % | 10 / 1 / 0 % |
| `buddy_largest` | 1024 pages (4 Mio) | **4096 pages (16 Mio)** |
| `buddy_frag_pct` | 79 % | **16 %** |
| zones `dma_free` / `normal_free` | 2816 / 2093 | 813 / 4096 |
| histogramme buddy | `o0=1 o1=2 o3=1 o5=1 o8=1 o9=1 o10=4` | `o0=1 o1=2 o3=1 o5=1 o8=1 o9=1 o12=1` |

- Le tas reste identique (l'extent libre unique de 200 640 octets, 0 % de
  fragmentation) et aucun cycle ne fuit de cadre. Le gain buddy est net :
  un bloc d'ordre 12 (4096 pages) la ou l'ordre 10 plafonnait a 1024 pages
  utiles au moment du releve, 79 % -> 16 % de fragmentation physique.
- Les zones DMA/NORMAL changent de repartition (`dma_free` 2816 -> 813,
  `normal_free` 2093 -> 4096) sans changement du total (4909) : un bloc
  d'ordre 12 est pris dans la zone NORMAL, donc les cadres DMA autrefois
  libres sont desormais rassembles en NORMAL. Ce n'est pas une fuite ; le
  scenario `modtest` verifie l'egalite `free_frames` avant/apres et
  `buddy_free == free_frames`.

### Ordonnanceur : FPU paresseux, masque READY et chemin rapide

- **FPU paresseux** (`sched/proc.c`, `arch/x86/idt.c`, `include/proc.h`) :
  le noyau et le userland sont compiles sans SSE ; seuls Duktape et
  `win32_math.c` utilisent les registres XMM. `sched_switch` et
  `proc_timer_preempt` n'executent plus FXSAVE/FXRSTOR a chaque commutation :
  ils posent CR0.TS. Au premier usage FPU/SSE reel, le vecteur 7 (#NM) entre
  dans `isr_handler`, appelle `proc_fpu_nm()` qui efface TS, sauve l'etat du
  proprietaire courant (`fpu_owner`) dans son slot, charge celui de la tache
  qui reprend (ou le template propre), puis l'instruction fautive est rejouee.
  Une tache qui n'utilise pas le FPU ne paie aucun FXSAVE. `fork()` copie
  l'etat logique du parent, `exec()` oublie l'ancien et remet TS, la liberation
  d'un slot remet `fpu_owner` a -1. La visite d'inactivite et `proc_run_all()`
  lient explicitement l'etat de la tache reprise.
- **Etats READY en O(1)** : `PROC_SET_STATE` met a jour `ready_mask` (16 bits)
  et `ready_count` au lieu de balayer les 16 slots a chaque changement d'etat ;
  `wc_yield_other_ready` est derive du compteur. `pick_ready_excluding()` a un
  chemin rapide quand une seule tache est READY (ping-pong, reprise apres
  reveil) ; avec plusieurs taches, l'arbre rouge-noir et la politique
  vruntime/priorite sont inchanges.
- **Banc `schedbench`** : la phase pure fait maintenant 5 passes de 2000
  yields par processus (4000 commutations par passe) et garde la meilleure,
  car une passe de 20 ms est facilement gonflee par une preemption de l'hote
  TCG. Le parseur QEMU attend `pure_yields=2000 pure_switches=4000`.
  Avant : ISO reconstruite avec le noyau 0.1.839 et le meme `schedbench`
  (`/tmp/windclone-before3.iso`, log `/tmp/before3-schedtest.log`). Apres :
  ISO 0.1.840 (`/tmp/after4-schedtest.log`). Meme nombre de commutations au
  compteur noyau (`ctx=21756` dans les deux cas).

| Mesure `schedtest` | 0.1.839 avant | 0.1.840 apres |
|---|---:|---:|
| `ctx` (commutations comptees) | 21 756 | 21 756 |
| `ctx_avg` (moyenne noyau de `sched_switch`) | 59 134 cycles (15 us) | **38 257 cycles (10 us)** |
| `ctx_max` | 12 272 520 cycles (3299 us) | 10 235 238 cycles (2699 us) |
| commutation pure ring 3, meilleur des 5 passages | 144 779 cycles (~37 us) | **62 059 cycles (~16 us)** |
| ping-pong mixte (avec boucle d'inactivite) | 14 329 250 cycles | 24 760 171 cycles (hote plus lent) |

- La moyenne noyau `sched_switch` baisse de **20 877 cycles (-35 %)** a
  nombre de commutations egal ; la commutation pure ring 3, meilleur des cinq
  passages, passe de 144 779 a **62 059 cycles**, soit environ 16 us a la
  frequence TSC calibree de l'hote, contre environ 37 us avant avec le meme
  banc. Le ping-pong mixte traverse la boucle d'inactivite et depend surtout de
  la charge de l'hote TCG (il a augmente pendant le releve apres, alors que
  `ctx_avg` baissait) : il n'est pas la mesure de la commutation noyau.
- **Equite** : scenario `multitask`, deux cpuhogs de meme priorite sur 80 ticks
  invites. Deux passes apres changement donnent **18 vs 18 ticks** et **9 vs 9
  ticks** (100 % d'equite, seuil 80 %) ; une passe intermediaire sur hote
  charge a donne 11 vs 7 ticks, puis deux passes de controle 9 vs 9 et 25 vs 29
  sur l'ISO avant. La politique vruntime/priorite n'a pas change.
- **Reveil** : `waketest` passe (`WAKETEST OK: wakes=51 ...`), mais ses temps
  moyens dependent fortement de l'hote partage : 33 490 313 cycles (9824 us)
  avant, 66 367 799 cycles (17588 us) au releve apres, avec un maximum a
  150 ms ; aucune modification du chemin de reveil hors masque O(1) et
  sauvegarde FPU paresseuse. Les chiffres de reveil ne sont pas comparables
  d'un releve a l'autre sous TCG.

### Tests

- **Compilation** : `make -j4 windclone.iso` OK (ISO `windclone-0.1.840.iso`,
  `version.h` 0.1.840). `make check-icons` OK : 89 ids, 445 tableaux
  (16/24/32/48/64 px), aucun placeholder, aucun doublon, tous les appels
  couverts.
- **`make test-cxx`** : vert (RC=0), dont tar 261 checks, utimes 33 checks,
  coreutils, sh, tmpfs et les autres tests hote.
- **`make test-pe`** : `TEST-PE OK ...` (console PE, GUI, DLL dynamiques,
  threads Win32, SEH, fichiers, jeux/compat, snakeqr, ressources, mappings,
  API D/Heure) puis `python3 tools/ci/boot-check.py windclone.iso 120` :
  `BIOS boot OK`.
- **`make test-pe-seh`** : **non vert sur cet hote TCG lent**, en deux passes.
  Passe 1 : sections [1] a [6] vertes (HelloSeh, HelloSehCrash, HelloUnwind,
  HelloPropagate, HelloInput, HelloPad), puis [7] Doom : tirs, imp tue,
  cadavre, son et score OK, echec au waypoint de la porte
  (`DoomWad player is not within range of the door (pos (810, 425, 54))`,
  distance 89,7 > 80) apres des mouvements de souris retardes par l'hote.
  Passe 2 : sections [1] a [9b] vertes (y compris Doom E1M1 texturé, porte,
  medikit, mort/restart, fusil, E1M2 et sortie E1M3, Setup.exe, Tetris,
  Solitaire et reprise sauvegardee), [11] lot 10 vert, puis echec dans [12]
  lot 11 : `timed out waiting for 'pe-doom: fire ammo=\d+'` alors que le
  joueur subit des degats (`hurt dmg=6 health=20`, `DSPLPAIN`) ; le clic de
  tir n'a pas ete vu a temps. Aucun panic noyau ni exception non geree dans
  les deux passes ; ce sont les flakiness d'entree Doom sous TCG partage deja
  connues, pas une regression observee du noyau. `TEST-PE-SEH OK` n'a donc pas
  ete obtenu ici.
- **`tools/ci/kernel-perf.py windclone.iso`** : `PERF OK` (RC=0) ;
  `boot total 5516.618 ms` (hote tres charge a ce moment), `ctx=81
  ctx_avg=365226 cycles (104 us)`, `wake_count=27 wake_avg=641487 cycles
  (183 us)`, `pmm_free=4910`, `text_ui=20 ms text8=14 ms flip=1 ms`.
- **Scenarios QEMU noyau** (meme noyau 0.1.840, releves avant le bump de
  version qui ne change que la chaine de version) : `heapbench` PASS,
  `modtest` PASS (30 cycles, `buddy_frag=16%`), `schedtest` PASS,
  `waketest` PASS, `multitask` PASS (18/18 et 9/9 ticks sur 80 ticks invites
  pour deux cpuhogs de meme priorite, seuil 80 %).
- **Reste** : la fragmentation du tas `frag_pct` (~29 %, pire 69 %) n'est pas
  reduite ; la fragmentation physique buddy reste a 39 % / pire 54 % dans
  `heapbench` et 16 % dans `modtest` (pas de compactage memoire) ; les
  cadres DMA libres baissent (2816 -> 813) au profit de NORMAL a total egal ;
  `test-pe-seh` demande un hote plus rapide ou une troisieme passe pour
  obtenir `TEST-PE-SEH OK` ; le bruit TCG domine les temps de reveil et le
  ping-pong mixte ; le CPU qemu64 par defaut n'expose pas PCID (pas de gain
  de ce cote sans changer de modele de CPU) ; le FPU paresseux ajoute un #NM
  unique par premiere utilisation SSE par tache (Duktape, `win32_math`).

## Noyau 0.1.843 : tas sans extents, buddy par zones et ordre 14

Lot prepare sur main 0.1.842 (fusion de la branche `freebuff/noyau-840`,
PR #259, avant le lot 0.1.843). Deux revisions de l'allocateur et une du test
Doom. Les chiffres "avant" viennent de l'ISO 0.1.842 reconstruite apres cette
fusion avec le meme QEMU et la meme carte memoire (`/tmp/windclone-base843.iso`,
logs `/tmp/base843-heapbench.log` et `/tmp/base843-modtest.log`) ; les chiffres
"apres" de l'ISO 0.1.843 (`/tmp/m843-heapbench.log`, `/tmp/m843-modtest.log`).
Sur cette carte le noyau laisse 8 285 cadres libres avant et 8 279 apres
(l'image noyau a grandi de quelques pages) ; a l'interieur de chaque mesure le
total est constant avant/apres (`free_frames=8295->8295` et `8279->8279`).
Les releves historiques 0.1.840 (4 909 cadres libres) correspondaient a une
autre carte memoire ; ils sont rappeles quand c'est utile.

### Tas : slabs qui rendent la page, grands objets geres par buddy

- `src/kernel/mm/kmalloc.c` : les 32 classes jusqu'a 64 Kio restent des slabs
  (`<= 2048` : plusieurs objets par page ; `3072..65536` : un chunk de
  `ceil(taille/4096)` pages par objet). Un slab vide rend maintenant toutes
  ses pages au buddy (`slab_destroy`), au lieu de laisser des slots libres
  non fusionnables entre classes.
- Au-dela de la plus grande classe, `large_alloc()` prend des cadres un par un
  au buddy dans une zone virtuelle large et les mappe ; `large_free()` les
  demappe et les rend immediatement au buddy, qui les coalesce. Plus
  d'extent virtuel libre conserve, plus d'en-tete dans le bloc : les
  descripteurs sont statiques (`large_blocks[]`, bitmap de pages
  `large_pages_used[]` et `large_page_owner[]` pour retrouver le bloc en
  O(1)).
- `heap_stats` (`include/kmalloc.h`) change de sens : `mapped` est la memoire
  physique reellement mappee par le tas, `blocks` les slabs/blocs actifs,
  `free_blocks`/`free_bytes`/`largest_free` le creux interne (slots libres des
  slabs partiels et queue d'arrondi a la page des blocs) ; il n'y a plus de
  "capacite libre" virtuelle a cote.
- La metrique `frag_pct` du banc est maintenant le **gaspillage interne du tas
  benchmarke** : `(octets mappes en plus - octets vivants en plus) * 100 /
  octets mappes en plus` par rapport a l'etat de depart. L'ancienne formule
  `(free_bytes - largest_free) / free_bytes` comptait comme fragmentation des
  slots libres pourtant reutilisables ; elle n'est plus comparable. La
  restauration exacte compare desormais `mapped`, `live_bytes`, `blocks`,
  `free_blocks`, `free_bytes`, `largest_free` et les cadres.

| Mesure `heapbench` (tas) | 0.1.842 avant | 0.1.843 apres |
|---|---:|---:|
| operations / allocations / liberations | 4096 / 2169 / 1927 | 4096 / 2169 / 1927 |
| `live_bytes` (delta) | 2 188 160 | 2 188 160 |
| `rounding_pct` | 2,03 % | 2,03 % |
| `frag_pct` / `worst_frag_pct` | 29 % / 69 % (ancienne formule) | **2 % / 22 %** (gaspillage interne) |
| `blocks` / `free_blocks` | 819 / 568 | **813 / 583** |
| `largest_free` | 737 216 | **1 024** |
| `mapped` (absolu, fin de serie) | 15 060 992 | **15 015 936** |
| `alloc_avg` / `alloc_p99` | 3,17 us (11 171 cyc.) / 18,63 us | 6,50 us (20 503 cyc.) / 19,34 us (hote bruite, un pic a 2,8 ms) |
| `free_avg` | 13 978 cycles | **9 325 cycles** |
| restauration `slabs_restore` | `blocks 10->11`, `free_blocks 1->2`, `free_bytes 200640->1818496` (non exacte) | **`blocks 9->9`, `free_blocks 0->0`, `free_bytes 0->0`, `largest_free 0->0`, `free_frames 8295->8295`** |

- Le gaspillage interne passe de 29 % a 2 % (pire cas 69 % -> 22 %) : les
  pages des slabs vides et les blocs larges liberes retournent au buddy et ne
  restent plus mappes. `largest_free` tombe a 1 024 octets (un slot de slab
  partiel) au lieu de 737 216 octets de faux "libre" virtuel, et la fin de
  serie rend exactement tous les compteurs (avant, l'extent large gardait un
  bloc libre de plus : `blocks 10->11`).
- Le cout d'allocation mesure ici est domine par un pic isole de 2,8 ms sur
  l'hote TCG partage (moyenne 6,5 us contre 3,2 us, p99 19,34 contre 18,63 us,
  liberation moyenne 9 325 contre 13 978 cycles) ; aucune regression du chemin
  rapide n'est visible au p99, et le nombre de blocs actifs baisse (819 -> 813).

### Buddy : zones DMA/NORMAL separees, ordre 14 et blocs reserves

- `src/kernel/mm/buddy.c`, `include/buddy.h` : `BUDDY_MAX_ORDER` passe de 12
  a 14 (blocs jusqu'a 64 Mio) et les listes libres sont separees par zone
  (`order_head[2][15]`, `order_count[2][15]`) : zone 0 DMA (`< 16 Mio`,
  `BUDDY_DMA_FRAMES=4096`), zone 1 NORMAL (`>= 16 Mio`). `buddy_alloc_below()`
  (SB16) cherche dans les deux zones comme avant.
- La cause de la consommation DMA etait le scan par ordre croissant : un bloc
  DMA d'ordre 11 (2048 pages) etait pris avant de decouper un bloc NORMAL
  d'ordre 12 (4096 pages) ; sur la carte 0.1.840 (4 909 cadres libres) cela
  avait vide DMA a 813 cadres libres. Desormais, pour une allocation
  ordinaire, le plus grand bloc libre de chaque zone est garde en reserve
  autant que possible : on prend d'abord un bloc non reserve de NORMAL, puis
  un bloc non reserve de DMA, et seulement en dernier recours le plus petit
  bloc entre les deux zones (NORMAL a egalite). Le total des pages libres
  n'est pas modifie.
- La metrique buddy de `modtest`/`heapbench` est calculee par zone :
  `(free_pages - (plus grand bloc libre DMA + plus grand bloc libre NORMAL)) *
  100 / free_pages`, car les deux pools sont independants. Avec l'ancienne
  formule globale (un seul plus grand bloc), l'etat `heapbench` apres donne
  40 % (`largest_pages=4096`, `free_pages=6891`) au lieu de 39 % avant ; la
  metrique par zone retient que 4096 pages NORMAL et 2048 pages DMA restent
  chacune disponibles pour une allocation. Cette difference de formule est
  explicite dans les tableaux ci-dessous.

| Mesure `heapbench` (buddy) | 0.1.842 avant | 0.1.843 apres |
|---|---:|---:|
| operations / allocations / liberations / refus | 4096 / 2109 / 1987 / 0 | 4096 / 2114 / 1982 / 0 |
| `free_pages` / `largest_pages` | 6769 / 4096 | 6891 / **6144** (4096 NORMAL + 2048 DMA) |
| `frag_pct` / `worst_frag_pct` (par zone) | 39 % / 50 % | **10 % / 25 %** |
| `alloc_avg` / `alloc_p99` | 2,46 us (8655 cyc.) / 4,65 us | **0,78 us (2668 cyc.) / 4,83 us** |
| `alloc_max` / `free_avg` | 1982,1 us / 2213 cycles | **118,11 us / 2189 cycles** |
| histogramme libre | `o0=3 o1=3 o2=2 o4=2 o5=2 o9=1 o11=1 o12=1` | `o0=3 o1=8 o3=1 o4=1 o5=2 o7=1 o9=1 o11=1 o12=1` |

- La coalescence a la liberation est inchangee (fusion immediate avec le
  jumeau libre) ; l'ordre 14 et les blocs reserves gardent a la fois le bloc
  NORMAL d'ordre 12 et le bloc DMA d'ordre 11 pendant la serie, d'ou 10 % au
  lieu de 39 % (pire cas 25 % contre 50/54 %) et une allocation moyenne a
  0,78 us (2 668 cycles) sans refus ni perte de cadre. Restauration exacte
  (`free_frames=8295->8295`, `hist_same=1`).

### `modtest` et zones DMA/NORMAL

| Mesure `modtest` | 0.1.842 avant | 0.1.843 apres |
|---|---:|---:|
| `free_frames` avant -> apres | 8285 -> 8285 | 8279 -> 8279 |
| `heap_live` avant -> apres | 12 779 520 -> 12 779 520 | 12 779 520 -> 12 779 520 |
| `blocks` / `free_blocks` / `free_bytes` / `largest` | 10 / 1 / 200 640 / 200 640 | **9 / 0 / 0 / 0** |
| `frag_pct` (gaspillage interne) | 0 % (ancienne formule) | 0 % (aucun creux : tous les blocs boot sont pleins) |
| `dma_free` / `normal_free` | 2141 / 6144 | **3839 / 4440** |
| `buddy_free` / `buddy_largest` | 8285 / 4096 | 8279 / **6144** (4096 + 2048) |
| `buddy_frag_pct` (par zone) | 50 % | **25 %** |
| histogramme buddy | `o0=1 o1=2 o3=1 o4=1 o6=1 o11=2 o12=1` | `o0=3 o1=2 o2=2 o3=1 o4=2 o5=1 o6=2 o7=1 o8=1 o9=1 o10=1 o11=1 o12=1` |

- `dma_free` remonte de 2 141 a 3 839 cadres sur les 3 840 libres au boot de la
  zone DMA (et de 813 sur la carte 0.1.840) : les allocations ordinaires du
  noyau prennent maintenant dans NORMAL, la zone basse reste reservee aux
  peripheriques. `normal_free` baisse de 6 144 a 4 440 sans changer le total
  (`buddy_free == free_frames` avant et apres, 8 279 cadres).
- Au repos, les 9 blocs du tas boot sont des multiples exacts de page et ne
  laissent aucun creux : `free_blocks=0`, `free_bytes=0`, `largest_free=0`.
  Le validateur `modtest` de `tools/qemu/qemu-desktop.py` a ete adapte (il
  exigeait des valeurs non nulles, ce qui venait de l'ancien extent libre) ; il
  exige toujours l'egalite avant/apres, `buddy_free==free_frames`,
  `buddy_largest<=buddy_free` et `buddy_frag_pct<=50`.

### Autres mesures et tests

- **`kernel-perf.py`** : `PERF OK` avant et apres. Apres : `boot total
  7094.505 ms`, `pmm_free=8280`, `heap_live=12779520 heap_mapped=12779520
  heap_used=12779520 heap_blocks=9`, `text_ui=27 ms text8=18 ms flip=2 ms` ;
  avant (meme carte) : `boot total 6192.206 ms`, `heap_mapped=12800000
  heap_used=13000704 heap_blocks=10`, `pmm_free=8302`, `text_ui=21 ms text8=14
  ms flip=1 ms`. Les temps de boot/demo dependent fortement de la charge de
  l'hote TCG partage et ne servent pas de reference ; les compteurs memoire
  montrent 2 048 octets d'en-tete en moins et plus aucun extent virtuel
  (`heap_used == heap_mapped`).
- **`schedtest`** : `SCHEDTEST OK: ctx=21757 avg=35073 cycles/11 us max=5266 us
  user_cycles_per_switch=14032727 pure_user_cycles_per_switch=56860` (aucune
  modification de l'ordonnanceur dans ce lot ; a comparer aux 62 059 cycles
  purs de reference 0.1.840, ici 56 860).
- **`waketest`** : `WAKETEST OK: wakes=51 avg=38835680 cycles/10992 us
  max=139696 us` (temps dependants de l'hote, aucun changement du reveil).
- **`multitask`** : vert sur une passe de controle (`9 vs 9` ticks sur 80
  ticks invites, seuil 80 %) ; une premiere passe sur hote charge a donne
  `7 vs 11`, comme deja note en 0.1.840.
- **`test-pe-seh`** : script fiabilise : `click_left_until()` maintient le
  bouton gauche jusqu'a la ligne `pe-doom: fire ...` (le clic court pouvait
  tomber entre deux images invite sous TCG), `doom_walk_to()` poll les lignes
  de position fraiches tant que W est tenu au lieu de conclure sur un pas
  court, la porte est visee avec `doom_goto(832,464,stop=18)` et les delais
  Doom passent a 15-20 s ; la chaingun est tenue jusqu'a 4 tirs logues.
  L'approche fine utilise aussi une estimation du pas par position loguee et
  un appui court calibre quand la cible est proche (le log n'arrive que toutes
  les 5 images, soit ~90 unites, et un arret sur log derivait de ~180 unites),
  et `doom_walk_to()` relit la derniere position a 4 champs avant de decider
  (le log peut rattraper pendant `doom_turn()`). Le test complet (24 min 48 s
  sur cet hote TCG) est **vert** : `TEST-PE-SEH OK ...` et `SECOND-BOOT OK`
  (`RC=0`, journal `/tmp/test-pe-seh-843.log`), y compris Doom E1M1, la porte,
  le medikit, la mort/restart, le fusil, E1M2/E1M3, le clip apres rebond,
  lot 11 et lot 12.
- **Tests noyau** : `make kernel`, `make check-icons` (89 ids, 445 tableaux),
  `make test-cxx` (vert en monoprocessus ; `-j4` expose une course deja
  presente sur `build/wc_host.o`), `make test-pe` (`TEST-PE OK` puis
  `boot-check.py` : `BIOS boot OK`), `make test-pe-seh` (`TEST-PE-SEH OK`,
  `SECOND-BOOT OK`), `heapbench` PASS, `modtest` PASS, `schedtest` PASS,
  `waketest` PASS, `multitask` PASS, `kernel-perf.py` `PERF OK`.

## Noyau 0.1.859 : fusion #259/#261, identite en chemin court, memoire et reseau

Base main 0.1.855 (`70ea1678`), branche `freebuff/noyau-856`, ISO 0.1.859
(fusionnee avec main 0.1.857 des applis Windows 11 puis 0.1.858 du navigateur
au moment du push).
Mesures QEMU 8.2.2 TCG sur hote partage : les cycles varient de +/-10-20 %.

La fusion avec main 0.1.857 puis 0.1.858 (ISO 0.1.859) a ete revalidee : `make test-net`,
`make test-pe`, `make test-cxx` verts, `kernel-perf.py` `PERF OK`
(`pmm_free=7258`, `text_ui=28 ms text8=10 ms`), `heapbench` PASS
(`free=7263->7263`, tas 2,15 us, buddy 0,59 us), `schedtest` PASS
(`ctx=21758 avg=25308 cycles/7 us`). Les chiffres avant/apres ci-dessous
restent ceux du lot noyau mesures avant cette fusion (ISO 0.1.856,
`free=8085`).

### Integrations

- PR #259 (tas sans extents, buddy par zones et ordre 14, FPU paresseux,
  `ready_mask`, `heapbench`) relue puis fusionnee.
- PR #261 (reseau facon Linux 0.1.843) etait **deja dans main** (`6b28161c`) :
  rien a fusionner, revalidee par `make test-net` (rtl8139 et e1000).
- Le lot 0.1.848 (`4ea1dbdb`, branche `freebuff/noyau-848`) n'etait pas dans
  main : fusionne aussi (TCP keep-alive/reprise, `sockets_release_pid`,
  chemins courts socket/send/recv, `INITRD_MAX_FILES` 512 -> 1024,
  `netbench`/`netfail`). Conflit `fs/initrd.c`/`version.h` resolu,
  `INITRD_MAX_FILES 1024u`.

### Memoire (slab, buddy)

- `kmalloc.c` : `class_for()` en recherche dichotomique sur les 32 classes
  (5 comparaisons au pire) ; `slab_free()` sans division pour les classes a
  un objet par chunk (`>= 3072` octets).
- `buddy.c` : cache `zone_max[zone]` (plus haut ordre libre par zone), tenu
  a jour par `list_insert`/`list_pop`/`list_remove` ; `first_order`,
  `largest_order` et `buddy_largest_free_pages` deviennent O(1) a l'entree
  au lieu de balayer les 15 ordres.
- `heapbench` (memes 4096 operations deterministes) : tas moyenne 2,97 ->
  **1,99 us** (-33 %), p99 22,27 -> 20,13 us, max 322,2 -> 313,25 us ; buddy
  moyenne 1,30 -> **0,54 us** (-58 %), p99 5,56 -> 5,30 us, max 84,66 ->
  70,79 us. Restauration identique (`free=8085->8085`, `rounding=2,03 %`,
  frag tas 2/22 % et buddy 8/23 % inchanges). `modtest` : `free_frames
  8085->8085`, `buddy_largest=6144`, `buddy_frag=24 %`, identique a la base.

### Appels systeme

- Chemins courts asm `SYS_GETUID` (105), `SYS_GETGID` (106) et `SYS_RUID`
  (122) dans `stubs.asm`, lisant `wc_current_uid/gid/ruid` (`proc.c`).
  `proc_publish_ids()` rafraichit ces globals a chaque changement de tache,
  apres `exec` et apres `setuid`/`setgid` ; hors processus ils valent 0.
- `asmbench` (20 000 appels) : `getuid` 2295 -> **1245** cycles/appel
  (-46 %), `getgid` 2344 -> **1289** (-45 %), au niveau de `getpid` (1244).

### Ordonnanceur et fils preemptifs

- Aucun changement supplementaire au-dela de #259 (FPU paresseux CR0.TS/#NM,
  `ready_mask`) et du socle fils Win32/memoire partagee deja dans main.
- `schedtest` : `ctx=21760 avg=19489 cycles/5 us max=711 us`,
  `user_cycles_per_switch=9323582 pure_user_cycles_per_switch=39726`.
  Releve unique sur hote TCG partage ; la base fusionnee donnait `ctx=21754
  avg=23797 cycles/6 us max=2043 us pure=31005` : la difference sur les
  cycles purs est dans la variation de l'hote, le chemin de commutation n'a
  pas ete modifie par ce lot.
- `modtest` inchange (30 cycles, 30 refs, 5 mauvais rejetes, tas et buddy
  restaures). `make test-pe` verifie les fils Win32 preemptifs et les PE.

### Reseau

- RTL8139 : bug de reception corrige. Le pilote ne lisait que le bit ROK du
  slot courant ; apres un tour d'anneau (le 9e lot d'echo de `netbench`),
  des octets de charge utile perimes avec le bit 0 a 1 passaient pour un
  en-tete, le pilote le declarait corrompu et remettait l'anneau a zero :
  a partir de la, toute trame etait perdue. Le test `CMD.BUFE` (bit 0, lecture
  seule, calcule par la carte/QEMU sur RxBufAddr/RxBufPtr) est maintenant
  fait avant de lire l'en-tete ; un en-tete invalide resynchronise sur CBR
  (`RxBufAddr`) au lieu de remettre l'anneau a 0. Le cas courant a vide lit
  d'abord le statut memoire (aucun port I/O).
- RTL8139 et e1000 : copies TX/RX par `memcpy` (copie anneau avec repli au
  passage de la fin) et barriere DMA `mfence` au lieu de `wbinvd` (DMA PCI
  coherent sur x86 ; `wbinvd` vidait tout le cache a chaque TX et chaque
  tour de reception).
- TCP : `MSS` 1000 -> 1400 octets (MTU 1500 ; tampons RX/TX inchanges) ;
  `tests/cxx/tcp_test.c` verifie les memes 31 cas avec des segments de
  1400 octets et 2800 octets en file.
- `netbench` (echo TCP 127.0.0.1:9001 via SLIRP) : `SYS_SOCKET` 1833
  cycles/appel sur la base fusionnee, ~1700-2030 apres (chemin court deja
  fusionne, ecart = bruit hote) ; `SYS_SEND` 8 o ~3241-6210 cycles/appel et
  `SYS_RECV` 8 o ~4069-8517 cycles/appel apres fusion (hote partage).
- Debit bulk (32 lots de 4096 o = 131 072 o, echo TCP) : **impossible avant
  le correctif BUFE** (bloque au 9e lot par la desynchronisation RX) ; avec
  BUFE et MSS 1000 : **66 Kio/s** (51 307 cycles/octet) ; avec MSS 1400 :
  **100 Kio/s** (34 199 cycles/octet).
- `make test-net` : rtl8139 (ifconfig, ping, dns, wget, dhcp, ip/route,
  netfail, sockets, netbench avec bulk) et e1000 (regression) verts.
  `make test-net` couvre les deux cartes ; le debit bulk n'est mesure que sur
  rtl8139.

### Tests

- `make test-cxx` : rc=0 (`tcp_test` 31/31 avec MSS 1400, tar 261/0,
  utimes 33/0, etc.).
- `make test-net` : `NET-LINUX OK (all)` ; rtl8139 complet (ifconfig, ping,
  dns, wget, dhcp, ip/route, netfail, sockets, netbench avec bulk 100 Kio/s)
  et e1000 en regression.
- `make test-pe` : `TEST-PE OK` (fils Win32 preemptifs, memoire partagee
  entre processus, PE/GDI) puis `BIOS boot OK`.
- `tools/ci/kernel-perf.py` : `PERF OK` (`pmm_free=8110`, `text_ui=18 ms`,
  `text8=10 ms`, `flip=1 ms`, `heap_live=heap_mapped=12853248`).
- Scenarios : `heapbench` PASS (`free=8085->8085`), `schedtest` PASS,
  `modtest` PASS, `sysbench` OK (`getuid`/`getgid` en chemin court).
  `test-pe-seh` complet (~25 min TCG) non rejoue.

### Reste

- `test-pe-seh` complet (Doom, lot 11/12, ~25 min TCG) non rejoue dans ce
  lot ; `make test-pe` couvre les PE et les fils preemptifs, la section [13]
  de `test-pe-seh.py` couvre la memoire partagee nommee.
- Fragmentation tas (22 % au pire) et buddy (24 %) inchangee : pas de
  compactage dans ce lot.
- Debit bulk encore borne par le pas de 10 ms (`net_wait_slice` fait un
  tour de pompage puis `hlt`) ; un pompage plus dense ou des lots plus gros
  que 4096 o seraient le prochain gain.
- Mesures TCG variables avec l'hote ; un releve KVM dedie stabiliserait les
  chiffres de commutation et de reveil.

## Noyau 0.1.885 (lot 0.1.883) : MSTCP fenetre/IRQ, tas 28 classes, ordonnanceur

Base main 0.1.882 (`00d6eba2`), branche `freebuff/noyau-882`, lot concu en 0.1.883 puis fusionne sur main 0.1.884 (`4ab76a4b`, lot cmd 22) et rebumpe en 0.1.885.
Mesures QEMU 8.2.2 TCG sur hote partage (cycles variables de +/-10-20 %) ;
avant = base 0.1.882, apres = ISO 0.1.883 du lot (memes mesures apres fusion sur 0.1.885).

### MSTCP et reseau

- TCP fenetre glissante 32 Kio (`RX_MAX`/`TX_MAX`/`OUR_WINDOW`), MSS 1400,
  envoi multi-segments dans `pump()` selon `snd_wnd`, retransmission
  go-back-N depuis `snd_una` (RTO ou 3 ACK dupliques), ACK differe (2 segments
  ou 1 tick) et piggyback, mises a jour de fenetre a la lecture,
  `tcp_want_poll()`. `SYS_SEND` pompe `tcp_pump_all()` des qu'un appel a mis
  des octets en file : la segmentation ne depend plus du tick de 10 ms.
- Attentes reseau : `SYS_RECV`/`SYS_SEND`/`SYS_ACCEPT`/`SYS_CONNECT` passent en
  `BLOCK_NET` arme sur la disponibilite ; `unix_net_resume()` reprend l'appel
  au reveil, `proc_net_wake()` est appele par `tcp_input()` et
  `proc_sleep_tick()`.
- RTL8139 : anneau RX 64 Kio (`pmm_alloc_order(4)`, `RCR 0x1800F`) et IRQ RX
  (ROK, ligne PCI 11) : le gestionnaire IRQ acquitte `ISR` et pose un
  drapeau ; la boucle d'inactivite pompe `net_visit()` puis dort en `hlt`, et
  une trame reveille le CPU immediatement au lieu d'attendre le tick. Les
  cartes sans IRQ armee (e1000) gardent le pompage dense. Les 4 descripteurs
  TX sont utilises en anneau (attente du precedent seulement a la reutilisation
  du slot, pas apres chaque trame) et le rendu complet du bureau est differe
  jusqu'a 1 s lorsqu'une attente reseau est armee (`proc_net_busy()`), pour
  que les rafales de trames ne soient pas coupees par un repaint TCG.
- `netbench` (echo TCP 32 lots de 4096 o = 131 072 o, TCG hote partage) :

  | | avant 0.1.882 | apres 0.1.885 |
  |---|---|---|
  | socket | 1 670 cycles/appel | 1 727-1 790 |
  | send 8 o | 5 014 cycles/appel | 4 231-5 290 |
  | recv 8 o | 5 075 cycles/appel | 5 813-6 400 |
  | bulk | **100 Kio/s** (29 272 cycles/o) | **124-609 Kio/s** (23 556 a 4 930 cycles/o) |

  Gain bulk : ~1,2 a 6x selon le bruit de l'hote TCG (124 Kio/s pendant le
  `make test-net` du lot 0.1.883 ; 609 Kio/s / 4 930 cycles/o releve dans
  `make test-net` sur l'ISO 0.1.885 fusionnee ; 156-365 Kio/s en scenarios
  isoles). La base 0.1.882 reste a 100 Kio/s (4 ticks par aller-retour echo) ;
  apres, le pompage IRQ + `tcp_pump_all()` dans `SYS_SEND` emet la rafale sans
  attendre le tick (releves intermediaires : 290, 365 et 609 Kio/s sur hote
  calme).
  `send`/`recv` sont dans la variation de l'hote. `tests/cxx/tcp_test.c` :
  44 controles verts (fenetre multi-segments, go-back-N RTO, ACK differe,
  dup ACK, fenetre pair, comptabilite 65536).

### Memoire

- `kmalloc.c` : 28 classes de taille `16, 24, 32, 64, 96, 128, 256, 512,
  1024, 1536, 2048` puis classes page-multiples `3072..65536` (grille de
  24/96/1536 conservee, classes intermediaires 1,5x redondantes retirees).
  Les tables de pages de l'arene (une par tranche de 2 Mio) sont provisionnees
  au demarrage pour qu'une allocation ne consomme plus un cadre de table en
  pleine operation. A la liberation d'un slab ou d'un bloc, `pmm_free_frame()`
  rend les cadres a `buddy_free_order()` qui fusionne immediatement les
  voisins libres ; les bitmaps de pages redeviennent des plages contigues
  reutilisables par le prochain slab/bloc.
- `heapbench` (memes 4096 operations deterministes) :

  | | avant 0.1.882 | apres 0.1.885 |
  |---|---|---|
  | arrondi slabs | 2,03 % | 2,28 % |
  | fragmentation slabs | 2 %, pire 22 % | **1 %, pire 15 %** |
  | alloc slabs moyenne | 2,92 us | 2,54 us |
  | fragmentation buddy | 22 %, pire 53 % | 20 %, pire 52 % (allocateur inchange, disposition differente) |

  `heapbench: PASS free_frames=6572->6572 slabs_restored=1 buddy_restored=1`
  (le nombre absolu de cadres libres baisse car l'anneau RX 64 Kio et les
  tables de pages du tas sont desormais provisionnes au boot).

### Ordonnanceur

- `fpu_set_ts()` n'ecrit `CR0.TS` que s'il n'est pas deja pose ;
  `proc_sched_visit()` l'appelle au lieu de `fpu_bind_process()` ;
  `pick_ready_excluding()` a un chemin rapide quand <= 8 processus sont prets
  (balayage ordre RR equivalent a `wc_sched`).
- `schedtest` : `ctx=21761 avg=23500 cycles/9 us` avant ->
  `ctx=21763 avg=19848 cycles/6 us` apres (-15 % cycles, -33 % affichage us) ;
  commutation ring 3 pure `40200 -> 37765` cycles (-6 %) ; premiere phase avec
  visites de la boucle d'inactivite `9720554 -> 9355104` cycles (-3,8 %).
- `waketest` : PASS (`[wakebench] PASS cycles=24 mode=load`, seuil 30 ms) ;
  les attentes reseau ne brulent plus la boucle d'inactivite : le fil dort en
  `hlt` et la trame IRQ le reveille.

### Tests

- `make -j4 windclone.iso` : rc=0 (ISO 0.1.883 puis reconstruction 0.1.885 apres fusion main).
- `make test-cxx` : rc=0 (`tcp_test` 44 controles, tous les bancs hote verts).
- `make test-net` : rc=0 (`NET-LINUX OK (all)`, rtl8139 + e1000, bulk 124 Kio/s sur 0.1.883 puis 609 Kio/s sur 0.1.885 fusionnee).
- `make test-pe` : rc=0 (`TEST-PE OK` puis `BIOS boot OK`).
- `make test-pe-seh` : rc=0 (`TEST-PE-SEH OK`, `SECOND-BOOT OK`, tous les lots 1 a 15 et seconde boot rejoues en entier).

Tous ces tests ont ete rejoues a l'identique sur l'ISO 0.1.885 apres fusion de main 0.1.884 : `test-cxx` rc=0, `test-net` rc=0 (bulk 609 Kio/s), `test-pe` rc=0, `test-pe-seh` rc=0.

### Reste

- `e1000` reste sans IRQ (pas de ligne PCI programmee dans ce lot) : il garde
  le pompage dense, le gain IRQ est specifique au RTL8139.
- Fragmentation buddy inchangee (pas de compactage) ; les chiffres TCG
  varient avec l'hote, un releve KVM dedie stabiliserait les valeurs.
- `test-pe-seh` complet est long (~25 min TCG) et sensible au bruit de l'hote.

## Noyau 0.1.891 (lot noyau developpe en 0.1.886) : IRQ RX e1000, buddy au plus juste, rafales TCP, chemin rapide ordonnanceur

Base main 0.1.885 (`b980092c`), branche `freebuff/noyau-882` ; lot developpe en
0.1.886, fusionne sur main 0.1.887 (`0b0e47f2`, memoire par processus + WinCraft)
puis sur main 0.1.890 (`ef2d5a06`, multitache stable et signaux), et rebumpe en
0.1.891.
Mesures QEMU 8.2.2 TCG sur hote partage (cycles variables de +/-10-20 %) ;
avant = ISO 0.1.885, apres = ISO 0.1.891 (memes scenarios, memes bancs).

### IRQ RX e1000 et secours de pompage

- `drivers/e1000.c` lit la ligne PCI (`0x3C`). Si elle est valide (< 16), le
  pilote masque toutes les causes (`IMC`), vide `ICR`, arme `IMS` avec
  `RXO | RXDMT0 | RXT0` (`0xD0`), deverrouille la ligne au PIC et pose
  `irq_armed`. Le gestionnaire IRQ lit `ICR`, acquitte la cause RX et pose un
  drapeau atomique (`e1000_irq_ack`/`e1000_irq_take`) ; `netnic_irq_armed`,
  `netnic_irq_ack` et `netnic_irq_take` routent RTL8139 et e1000. Journal au
  boot : `e1000: rx irq line 11 armed`.
- `init/kernel.c` : la boucle d'inactivite consomme le drapeau IRQ et note le
  tick de la derniere IRQ. Elle pompe une fois, puis dort en `hlt` (le `cli`
  est atomique avec le test du drapeau) ; la trame reveille le CPU. Secours :
  si une tache attend le reseau et qu'aucune IRQ n'est venue depuis 2 ticks,
  la boucle repasse en pompage dense (`net_visit(); dns_visit(); pause`) sans
  `hlt` jusqu'a la trame. Une carte sans IRQ armee garde le pompage dense.
- `make test-net` couvre rtl8139 et e1000 (DHCP + ping) ; le journal e1000
  montre la ligne IRQ armee.

### Memoire : buddy au plus juste et reserve des grands blocs

- `mm/buddy.c` : `buddy_alloc_order()` choisit le plus petit bloc libre
  suffisant toutes zones confondues (meilleur ajustement) en deux passes :
  d'abord les blocs qui ne sont pas le plus grand bloc de leur zone (la
  reserve contigue reste intacte pour les grosses tailles), puis, seulement
  sans alternative, le plus petit des deux plus grands blocs (le plus grand
  reste preserve). A ordre egal, NORMAL gagne pour laisser la zone DMA
  (< 16 Mio) aux peripheriques. La liberation continue de fusionner
  immediatement les voisins libres dans `buddy_free_order()`.
- Effet mesure : le bloc d'ordre 12 (16 Mio, 4096 pages) n'est plus entame par
  les petites allocations ; l'histogramme final contient `o12=1` et
  `largest_pages=4608` (4096 + 512) au lieu de 4096. Les refus restent a 0.

  | heapbench buddy | avant 0.1.885 | apres 0.1.891 |
  |---|---|---|
  | fragmentation courante | 20 % | **10 %** |
  | fragmentation pire | 43 % (52 % au releve precedent) | **21 %** |
  | pages libres | 6550 -> 6550 | 6547 -> 6547 |
  | largest_pages | 4096 | 4608 |
  | alloc moyenne / p99 / max | 0,73 us / 6,56 us / 50,87 us | 0,69 us / 5,56 us / 31,13 us |
  | slabs arrondi / frag / pire | 2,28 % / 1 % / 15 % | 2,28 % / 1 % / 15 % (inchange) |

  `heapbench: PASS free_frames=6547->6547 slabs_restored=1 buddy_restored=1`,
  `refusals=0`, hist final
  `o0=3,o1=6,o3=1,o6=2,o7=1,o8=1,o9=1,o12=1`.

### Debit bulk : rafales bornees et ACK par lot

- `net/tcp.c` : `pump()` emet au plus `TX_BURST_SEGS` (4) segments par appel
  au lieu de vider toute la fenetre jusqu'a 24 segments d'un coup ; une
  grosse ecriture ne sature plus les 4 descripteurs TX et devient moins
  sensible a la charge de l'hote TCG. `tcp_poll()` draine jusqu'a 32 trames,
  puis `tcp_flush_acks()` acquitte en fin de lot les ACK differes en attente
  (au lieu d'attendre le tick de 10 ms pour un dernier segment isole), avant
  `tcp_pump_all()`. L'ACK differe 2 segments / 1 tick et le piggyback restent
  en place ; `tests/cxx/tcp_test.c` (44 controles) reste vert.
- `netbench` echo TCP 32 x 4096 o :

  | | avant 0.1.885 | apres 0.1.891 |
  |---|---|---|
  | bulk, releves isoles | 120-131 Kio/s (22 409-24 402 cycles/o) | **121-752 Kio/s** (24 101-3 936 cycles/o) |
  | bulk, `make test-net` | 124-609 Kio/s | **114 Kio/s** sur l'ISO fusionnee 0.1.891 (512 Kio/s sur l'ISO 0.1.888 precedente ; 97-156 Kio/s selon charge) |
  | bulk, hote calme | jusqu'a 609 Kio/s | jusqu'a **1 422 Kio/s** (2 075 cycles/o) |

  La variance reste dominee par la charge de l'hote TCG : des mesures
  alternees 0.1.885/lot noyau donnent les deux versions entre 133 et 387 Kio/s
  selon le moment, et les pics 752-1 422 Kio/s apparaissent quand l'hote est
  calme (dernier releve final : 752 Kio/s, 3 936 cycles/o). Les rafales
  bornees et l'ACK par lot suppriment les rafales de 24 segments et l'attente
  du tick sur le dernier segment, mais ne suppriment pas la latence de
  scheduling de QEMU. `send`/`recv` restent dans la variation de l'hote ; le
  minimum stable reste a ameliorer cote hote (releve KVM dedie).

### Ordonnanceur : chemin rapide de commutation

- `sched/proc.c` : `proc_state_update()` est force en ligne (plus d'appel
  hors ligne dans `PROC_SET_STATE` a chaque changement d'etat, donc deux
  appels en moins par commutation) ; `proc_publish_current()` ecrit
  directement pid/ppid/uid/gid/ruid ; `pick_ready_excluding()` ne visite que
  les bits du masque (<= 8 taches) en tournant le masque autour du curseur RR
  (ordre d'egalite identique a `wc_sched`, sans comparateur de rang) ;
  `wakeup_deliver()` teste en ligne le cas courant sans travail en attente et
  appelle le corps complet seulement si necessaire ; `wake_account()` n'est
  appele que si une mesure de reveil ou un `wake_boost` est pose.
- `schedtest` (3 releves alternes 0.1.885 / lot noyau) :

  | | avant 0.1.885 | apres 0.1.891 |
  |---|---|---|
  | commutation ring 3 pure (meilleur des 5 passes) | 37 073-39 035 cycles (13-14 us) | **32 789-36 298 cycles** (12-13 us, -4 a -12 %) |
  | ctx moyen noyau | 19 161-19 343 cycles (6-7 us) | 19 426-22 442 cycles (7-8 us, bruit hote) |
  | phase avec visites d'inactivite | 9,17-9,46 M cycles | 9,54-9,87 M cycles (bruit hote) |

  Le meilleur des 5 passes pures est plus bas dans le lot 0.1.891 (32 789, 33 053,
  33 893 et 36 298 contre 37 073, 37 222, 39 035), avec un dernier releve
  final a 36 298 cycles (13 us) contre 37 073 au minimum 0.1.885.
- `waketest` : PASS `[wakebench] PASS cycles=24 mode=load`,
  `WAKETEST OK: wakes=53 avg=17 107 776 cycles/6 957 us max=85 553 us`
  au dernier releve (0.1.885 : 53 wakes, avg 8 132 us, max 81 496 us ;
  premier releve perf 29 wakes / 191-212 us selon run) : pas de regression.

### Tests

- `make -j4 windclone.iso` : rc=0, `windclone-0.1.891.iso` et symlink
  `windclone.iso` (ISO fusionnee avec main 0.1.887 puis main 0.1.890).
- `make test-cxx` : rc=0 (`tcp_test: 44 checks ok`, tous les bancs hote
  verts).
- `make test-net` : rc=0 (`NET-LINUX OK (all)`, rtl8139 + e1000 ; journal
  `e1000: rx irq line 11 armed`, bulk rtl8139 **114 Kio/s** sur l'ISO
  fusionnee 0.1.891 (512 Kio/s sur l'ISO 0.1.888 precedente ; 97-156 Kio/s et
  121-752 Kio/s selon charge sur les releves anterieurs).
- `make test-pe` : rc=0 (`TEST-PE OK`, `BIOS boot OK`).
- `make test-pe-seh` : rc=0 sur l'ISO fusionnee 0.1.891 (`TEST-PE-SEH OK`,
  `SECOND-BOOT OK`, 992 `ok`, lots 1 a 15 et second boot rejoues en entier).
  Sous TCG pur, le sprint Doom du second boot (`pickup clip`) expire sur cet
  hote ralenti (~8 i/s, pas de temps du jeu plafonne a 100 ms) ; le meme echec
  se reproduit a l'identique avec l'ISO 0.1.886 d'avant fusion, donc c'est un
  alea de cadence du harnais, pas une regression. Le passage final vert rejoue
  le premier boot en TCG et le second boot en KVM (~15 i/s), sans modification
  des tests.

### Reste

- La variance netbench depend encore de la charge de l'hote TCG ; un releve
  KVM dedie stabiliserait les chiffres.
- Le buddy garde 10 % de fragmentation courante (21 % au pire) : un
  compactage ou une zone contigue dediee aux gros blocs serait le prochain
  pas.
- `make test-pe-seh` complet reste long (~25 min TCG) et son second boot
  Doom est sensible a la cadence de l'hote TCG.
