# WindClone Unix base

WindClone keeps its Windows-compatible desktop, commands and `.exe` support
and adds a Unix/Linux base underneath it: a POSIX-style kernel layer, a
standard root tree, `/proc` and `/sys`, a POSIX shell `/bin/sh`, base tools in
`/bin`, an ELF64 userland and one freestanding Rust component.

## Shells in the same terminal

The desktop terminal starts in the WindClone command interpreter (cmd family).
Three command families work in that same terminal:

| Family | How to use it | Notes |
|---|---|---|
| cmd | Default prompt | `dir`, `set`, `type`, `bat`, `if`, `for`, `copy`, `move`, `del`, `ren`, `md`, `rd`, `tasklist`, `taskkill`, redirects `>` `<` and pipes `\|` |
| PowerShell | Type `powershell` | `Get-ChildItem`, `Get-Process`, `Where-Object`, `Sort-Object`, `Select-Object`, `Measure-Object`, `Stop-Process`, ...; `exit` returns to cmd |
| Linux / POSIX | `sh -c "..."`, `sh /tmp/script.sh`, or Unix-only tool names typed directly | `/bin/sh` parses the line; Unix-only tool names run synchronously in the current terminal |

The default shell is **cmd**. PowerShell is a mode of the terminal. Linux
commands are programs in `/bin` plus the POSIX shell `/bin/sh`.

Some names exist in both families. At the cmd prompt the cmd built-in wins:
`cp`, `copy`, `mkdir`/`md`, `rmdir`/`rd`, `ps`, `kill` keep their Windows
behaviour and the existing tests. Use `sh -c "..."` or `/bin/<name>` for the
Unix version of those names. Unix-only names (`mv`, `rm`, `touch`, `grep`,
`head`, `tail`, `wc`, `uname`, `env`, `which`, `tee`, `sed`, `rusthello`) typed
at the cmd prompt run `/bin/<name>` in the current terminal.

Limits worth knowing:

- a typed cmd-prompt line is at most 62 columns (`SHELL_COLS`); put longer
  scripts in a file and run `sh /tmp/script.sh`;
- `sh -c "..."` removes one optional outer quote pair, then passes the rest of
  the line to `/bin/sh` without cmd redirection or pipe scanning;
- the shell environment line is clipped at 131 characters and names at 23
  characters by the kernel `exec` buffer;
- interactive `sh` with no arguments opens in its own program window; it
  reads `/etc/profile` at start.

## Filesystem tree

The root is a union of the boot initrd (read-only archive), the writable RAM
store (tmpfs) and synthetic kernel directories. Standard directories provided
by the kernel VFS and visible to `sh`, `ls`, `stat` and tools:

```
/bin /sbin /etc /usr /usr/bin /usr/sbin /usr/lib /usr/share
/lib /var /var/log /var/tmp /tmp /proc /sys /dev /home /home/user
/root /mnt /opt /run
```

Base files in `/etc`: `passwd`, `group`, `hosts`, `fstab`, `os-release`,
`profile`. Home profiles live in `/home/user/.profile` and `/root/.profile`.
`/etc/os-release` names the system `WindClone Unix` with `ID=windclone` and
`ID_LIKE=linux`.

Writable files live in tmpfs (up to 64 files, 512 KiB per file, modes
enforced). Archive files are read-only; `cp` copies them into writable storage.

## `/proc` and `/sys`

Minimal virtual files, generated on read:

| Path | Content |
|---|---|
| `/proc/cpuinfo` | CPU model, vendor and feature list from `cpuid` |
| `/proc/meminfo` | Total, free and used physical frames |
| `/proc/uptime` | Seconds since boot with two decimals |
| `/proc/self` | Current process pid, ppid, name and state |
| `/proc/version` | Kernel name and WindClone version |
| `/proc/filesystems` | Filesystem names understood by the VFS |
| `/sys/kernel/version` | WindClone version |
| `/sys/kernel/osrelease` | Release string (same version) |
| `/sys/kernel/ostype` | `Linux` |
| `/sys/kernel/hostname` | `windclone` |

Directories `/sys/class` and `/sys/devices` exist as empty placeholders.
Read-only modes are reported (`0444` for files, `0555` for directories).

## ELF loader

`src/kernel/elf.c` loads ELF64 `ET_EXEC` images, validates the header and
program headers, maps each `PT_LOAD` segment page by page with its protection
bits, zeroes `p_memsz - p_filesz` (`.bss`), builds an initial user stack with
`argc`, `argv` and `envp`, and enters ring 3 at `e_entry`. It rejects images
below `USER_BASE` (`0x400000`), outside the user window, misaligned with their
file offset, or with an entry point outside a mapped segment. `ET_DYN` (PIE),
relocations and NX are not implemented yet.

All userland programs (C, asm and Rust) are ELF64 files linked at `0x400000`
by `linkers/user.ld`. `proc_exec` uses the same loader for `execve`; `/bin/sh`
runs `/bin/hello` and `/bin/rusthello` through `fork` + `exec` + `wait`.

## POSIX kernel syscalls

Existing calls `1..51` are unchanged. Unix calls appended in `wcabi.h`:

| Number | Call | Purpose |
|---|---|---|
| 52 | `fork` | Duplicate the calling process, copy fds, env and cwd |
| 53 | `exec` | Replace the image from an ELF path with `argv` and `envp` |
| 54 | `pipe` | Create a pipe, returns read and write fd |
| 55 | `dup` | Duplicate a descriptor |
| 56 | `dup2` | Duplicate onto a chosen descriptor |
| 57 | `stat` | `struct wc_stat`: size, times, mode, type |
| 58 | `mkdir` | Create a directory with mode |
| 59 | `readdir` | Read entry `index` (`struct wc_dirent`) |
| 60 | `chmod` | Change permission bits on tmpfs entries |
| 61 | `getenv` | Read an environment variable |
| 62 | `setenv` | Set or unset (`value = 0`) an environment variable |
| 63 | `getenv_at` | Read environment line by index (`NAME=VALUE`) |
| 64 | `sleep` | Sleep for milliseconds using timer ticks |
| 65 | `chdir` | Change working directory, updates `PWD` |
| 66 | `getcwd` | Read current working directory |
| 67 | `lseek` | Seek `SET`, `CUR` or `END` |
| 68 | `rmdir` | Remove an empty directory |
| 69 | `uname` | `struct wc_utsname` (sysname, nodename, release, version, machine, domain) |
| 70 | `proc_list` | Snapshot of live process table entries |
| 71 | `rename` | Rename or move a tmpfs file or directory subtree |
| 72 | `access` | Test existence and read/write/execute bits (`F_OK`, `R_OK`, `W_OK`, `X_OK`) |
| 73 | `truncate` | Truncate a tmpfs file to length 0 (other lengths return `-EINVAL`) |
| 74 | `fsync` | Validate a descriptor; VFS writes are already in RAM, returns 0 |

Existing `kill` accepts `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGKILL`, `SIGUSR1`
and `SIGTERM`; delivery terminates the target. `wait` reaps children and
returns the exit status.

## `/bin/sh`

`src/user/sh.c` is a freestanding POSIX-style shell compiled like every other
C program in userland. It supports:

- words and quoting (`'...'`, `"..."`, backslash);
- variables, `$NAME`, `${NAME}`, `$?`, `$$`, `$0`, and `export NAME=VALUE`;
- `PATH` lookup with `fork`/`exec`/`wait`; environment passed to children;
- redirections `>`, `>>`, `<`, `2>`, `2>>`, `2>&1`;
- pipelines up to 8 stages (`a | b | c`);
- lists `;`, newline, `&&` and `||`;
- `*` and `?` globbing through `readdir`;
- built-ins `cd`, `pwd`, `export`, `echo`, `exit`, `unset`, `true`, `false`;
- modes: `-c "script"`, script file, piped/stdin script, interactive loop
  loading `/etc/profile`.

## Python: `/bin/mpy` (MicroPython 1.24.1)

A real compiled Python interpreter is built into the ISO: the vendored
MicroPython core (`vendor/micropython/py`, MIT) compiled freestanding with the
port under `vendor/micropython/ports/windclone/` and linked as `/bin/mpy` at
`0x400000` like the other programs. It has no libc, no SSE and a 512 KiB GC
heap in BSS; floats are disabled (integer/string core features).

Usage from cmd, `/bin/sh` or the Unix terminal:

```
sh -c "/bin/mpy /tests/python/hello.py"
sh -c "/bin/mpy -c \"print(2 + 3 * 4)\""
echo "print('hi')" | /bin/mpy -
/bin/mpy /tests/python/fib.py
```

Supported: files, `-c code`, `-` (stdin), `print`, variables, integers,
booleans, strings/lists/tuples/dicts/sets, slicing (step 1), functions,
classes, comprehensions, exceptions/tracebacks and `range`, `len`, `sorted`,
`sum`, `str`, `int`, etc. Modules/imports and floating point are disabled.

`make test-python` boots the ISO headless and checks the script markers
produced by the boot self-test: `/tests/python/hello.py`, `fib.py`, `sort.py`,
`dict.py`, `strings.py`, an inline `-c` expression, a failing script
(`fail.py`, nonzero exit with traceback) and one run through
`/bin/sh -c "/bin/mpy ..."` as a scheduled process. The same marker
`step: python ok (MicroPython interpreter /bin/mpy, scripts via /bin/sh)` is
required by the BIOS/UEFI boot checks.

## Base tools in `/bin`

New Unix tools added by the Unix base:

`cp mv rm mkdir rmdir touch grep head tail wc uname env which tee sed ps kill`

- `cp [-r]`, `mv`, `rm [-rf]`, `mkdir [-p]`, `rmdir`, `touch`
- `grep [-i] [-n] [-v] [-c] PATTERN [FILE...]` (basic `^ $ . *` patterns)
- `head [-n N]`, `tail [-n N]`, `wc [-lwc]` (files or stdin)
- `uname [-a|-s|-n|-r|-v|-m]` (reports `Linux`, host `windclone`)
- `env [NAME=VALUE...] [COMMAND...]`, `which NAME...`
- `tee [-a] [FILE...]`, `sed [-n] [-e] 's/PATTERN/REPLACEMENT/[gp]' [FILE...]`
  (literal pattern substitution)
- `ps` (PID, PPID, state, name), `kill [-SIGNAL] PID...`

Existing tools keep their WindClone/cmd-compatible behaviour and tests:
`ls`, `cat`, `echo`, `find`, `sort`, `date`, `whoami`, `where`, `copy`,
`time`, `fc`. They also work from `sh`; for example `cat`, `ls` and `sort`
read files or pipes.

## Rust component and recipe

`src/rust/rusthello.rs` is a freestanding Rust (`#![no_std]`, `#![no_main]`)
user program. `tools/build-rust.sh` builds it with `rustc` for
`x86_64-unknown-none` and links it with `linkers/user.ld` at `0x400000`:

```
rustup target add x86_64-unknown-none
tools/build-rust.sh src/rust/rusthello.rs build/rusthello
```

When `rustc` is installed, `make` builds `build/rusthello` and the initrd
contains `/bin/rusthello`; when it is absent, the script prints a note, skips
the component and the C/asm build still succeeds. Run it with
`rusthello arg1` or `sh -c "/bin/rusthello arg1"`.

To add another Rust component:

1. create `src/rust/<name>.rs` with `#![no_std]`, `#![no_main]`, a
   `#[panic_handler]` and `#[no_mangle] pub extern "C" fn _start(argc, argv)`;
2. add a `build/<name>` rule in `Makefile` that calls
   `tools/build-rust.sh src/rust/<name>.rs $@`;
3. copy `build/<name>` in `tools/mkinitrd.sh` (guarded by `[ -f ... ]`), and
   add the name to `unix_only_bin()` in `src/kernel/startmenu.c` if it is a
   Unix-only command so the Windows application menu does not change.

## Build and test

```
export PATH=/tmp/wctools/bin:$PATH
make -j$(nproc)
python3 tools/qemu-desktop.py windclone.iso sort
python3 tools/qemu-desktop.py windclone.iso shellcore
python3 tools/qemu-desktop.py windclone.iso powershell2
python3 tools/qemu-desktop.py windclone.iso allprograms
```

QEMU captures are in `docs/screenshots/` (see the Unix section in
`docs/screenshots/README.md`).

## What remains

- Writable archive overlay: initrd files are read-only; only tmpfs entries can
  be created, renamed or removed.
- No symlinks, hard links, ownership (`chown`), `umask`, `fcntl`, `poll`/
  `select`, `mmap`, or job control (`&`, `Ctrl+C` to a foreground group).
- Signals have default terminate action only; no handlers, masks or process
  groups.
- ELF loader does not support `ET_DYN`/PIE, dynamic linking, relocations or NX
  pages.
- `truncate` only shortens a file to zero; `sed` patterns are literal, not
  full POSIX regular expressions; `grep` supports a small basic subset.
- `/proc` and `/sys` expose a fixed minimal set of files, no per-pid
  directories or writable knobs.
- Command lines at the cmd prompt are 62 columns; interactive readline
  features (history recall, completion) are basic.
- The Rust component is optional and requires a Rust toolchain with the
  `x86_64-unknown-none` target; only one Rust program is included.
