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
Each entry carries `uid` and `gid` (default `0:0`); `chown` and `chmod` change
them, `stat` shows them, and each process has a `umask` (default `0022`) applied
when it creates files (`0666 & ~umask`) and directories. Symbolic links
(`ln -s`, `readlink`, up to 10 hops with `ELOOP`) and hard links (`ln`) are
resolved by the VFS for open, stat, directory listing, mkdir/rmdir, remove,
rename and permission tools; removing one name of a hard-linked tmpfs file keeps
the data until the last name is gone.

## `/proc` and `/sys`

Virtual files and directories generated on every read from live kernel state
(process table, PMM frame counters, timer ticks, CPUID, `WC_VERSION`):

| Path | Content |
|---|---|
| `/proc/cpuinfo` | CPU model, vendor and feature list from `cpuid` |
| `/proc/meminfo` | Total, free, available and used physical memory |
| `/proc/uptime` | Seconds since boot with two decimals |
| `/proc/self` | Current process pid, ppid, name, state and cwd |
| `/proc/version` | Kernel name and WindClone version |
| `/proc/filesystems` | Filesystem names understood by the VFS |
| `/proc/processes` | Snapshot table: PID, PPID, state and name |
| `/proc/<pid>/` | One directory per live process, listed with `/proc/*` |
| `/proc/<pid>/status` | Name, state, pid, ppid, group, uid/gid, VmSize/VmRSS |
| `/proc/<pid>/stat` | One-line pid, comm, state, ppid, pgrp, priority, RSS |
| `/proc/<pid>/comm` | Process name |
| `/proc/<pid>/cmdline` | Process command name |
| `/sys/kernel/version` | WindClone version |
| `/sys/kernel/osrelease` | Release string (same version) |
| `/sys/kernel/ostype` | `Linux` |
| `/sys/kernel/hostname` | `windclone` |
| `/sys/kernel/uptime` | Seconds since boot with two decimals |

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
| 75 | `lstat` | Like `stat` but does not follow a final symbolic link |
| 76 | `symlink` | Create a symbolic link (`target` stored in the VFS link table) |
| 77 | `readlink` | Read a symbolic link target |
| 78 | `link` | Create a hard link (tmpfs files keep data until last name) |
| 79 | `chown` | Change uid/gid of a tmpfs entry (`-1` keeps a field) |
| 80 | `umask` | Set or query the calling process creation mask |
| 81 | `mmap` | Map anonymous or file-backed pages (`PROT_*`, `MAP_*`) |
| 82 | `munmap` | Unmap a mapped range |
| 83 | `mprotect` | Change protection of a mapped range |
| 84 | `poll` | Poll descriptors with millisecond timeout (`struct wc_pollfd`) |
| 85 | `select` | Wait on read/write/exception fd sets (`struct wc_timeval`) |
| 86 | `setpgid` | Put a process or group in a process group |
| 87 | `getpgid` | Query a process group |
| 88 | `tcsetpgrp` | Set the terminal foreground process group |
| 89 | `tcgetpgrp` | Read the terminal foreground process group |
| 90 | `waitpid` | Wait for a pid, a group (`< 0`), or any child (`-1`), with `WNOHANG` |

Existing `kill` accepts `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGKILL`, `SIGUSR1`
and `SIGTERM`; delivery terminates the target. Negative pid targets a process
group and zero the caller's group. `wait` and `waitpid` reap children and
return the exit status (`-signal` when killed).

## `/bin/sh`

`src/user/sh.c` is a freestanding POSIX-style shell compiled like every other
C program in userland. It supports:

- words and quoting (`'...'`, `"..."`, backslash);
- variables, `$NAME`, `${NAME}`, `$?`, `$$`, `$0`, `$!`, and `export NAME=VALUE`;
- `PATH` lookup with `fork`/`exec`/`wait`; environment passed to children;
- redirections `>`, `>>`, `<`, `2>`, `2>>`, `2>&1`;
- pipelines up to 8 stages (`a | b | c`);
- lists `;`, newline, `&&` and `||`;
- `*` and `?` globbing through `readdir`;
- job control in pipelines and interactive mode: `cmd &`, `jobs`, `fg [n]`,
  `bg [n]`; each job runs in its own process group and `Ctrl+C` in an
  interactive shell window sends `SIGINT` to the foreground group;
- built-ins `cd`, `pwd`, `export`, `echo`, `exit`, `unset`, `true`, `false`,
  `umask`, `jobs`, `fg`, `bg`;
- modes: `-c "script"`, script file, piped/stdin script, interactive loop
  loading `/etc/profile`.

## Python: `/bin/mpy` (MicroPython 1.24.1)

A real compiled Python interpreter is built into the ISO: the vendored
MicroPython core (`vendor/micropython/py`, MIT) compiled freestanding with the
port under `vendor/micropython/ports/windclone/` and linked as `/bin/mpy` at
`0x400000` like the other programs. It has no libc and uses a 512 KiB GC
heap in BSS. Floating point is double precision (SSE2, like Duktape; the
kernel saves/restores each process's XMM state with FXSAVE/FXRSTOR), with
the few libm entry points (`floor`, `nearbyint`, `pow`, `fmod`, `sqrt`)
implemented in the port; the Python `math` module is off.

Usage from cmd, `/bin/sh` or the Unix terminal:

```
sh -c "/bin/mpy /tests/python/hello.py"
sh -c "/bin/mpy -c \"print(2 + 3 * 4)\""
echo "print('hi')" | /bin/mpy -
/bin/mpy /tests/python/fib.py
/bin/mpy               # REPL interactif (prompt >>> / ...)
/bin/mpy /lib/python/sysinfo.py
/bin/mpy /lib/python/wordcount.py /etc/motd
```

Supported: files, `-c code`, `-` (stdin), `print`, variables, integers and
floats, booleans, strings/bytes/lists/tuples/dicts/sets, extended slices
with step (`s[::-1]`, `t[::2]`, `l[8:2:-2]`), functions, classes,
comprehensions, exceptions/tracebacks, `open()` on the VFS with
read/write/seek/readline/readlines, `import` from disk (`sys.path` contains
`""`, `/lib/python` and `/tests/python`), `sys.argv`, and `range`, `len`,
`sorted`, `sum`, `str`, `int`, `round`, etc.

Two OS utilities are written in embedded Python and shipped in
`/lib/python`: `sysinfo.py` (reads `/proc/version`, `/proc/uptime`,
`/proc/meminfo`, `/sys/kernel/hostname`) and `wordcount.py FILE` (wc-style
lines/words/bytes); `wclib.py` is an importable helper module. The REPL
echoes input and prompts on a terminal, and stays quiet when stdin is a pipe.

`make test-python` boots the ISO headless and checks the script markers
produced by the boot self-test: the original scripts plus `float.py`,
`slices.py`, `imports.py`, `iofile.py`, an inline `-c` expression, a failing
script (`fail.py`, nonzero exit with traceback), one run through
`/bin/sh -c "/bin/mpy ..."` (including a piped REPL line and both Python
utilities) as a scheduled process. `python3 tools/qemu-desktop.py
windclone.iso mpyrepl` drives the interactive REPL in the terminal (prompt,
expression, multiline block). The same marker `step: python ok (MicroPython
interpreter /bin/mpy, scripts via /bin/sh)` is required by the BIOS/UEFI
boot checks.

## Base tools in `/bin`

New Unix tools added by the Unix base:

`cp mv rm mkdir rmdir touch grep head tail wc uname env which tee sed ps kill`
`ln readlink stat chmod chown umask posixdemo sleep`

- `cp [-r]`, `mv`, `rm [-rf]`, `mkdir [-p]`, `rmdir`, `touch`
- `ln [-s] TARGET LINK`, `readlink LINK`, `stat [-L] PATH` (mode, uid/gid,
  type, size, link target), `chmod MODE PATH`, `chown UID[:GID] PATH`,
  `umask [MODE]`
- `posixdemo` exercises real `mmap`, `poll` and `select`; `sleep SECONDS`
  accepts integers or decimals (e.g. `sleep 1.5`)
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
- `fcntl` is not implemented; `poll`/`select` wait with a timeout and do not
  wake early on an event.
- Signals have default terminate action only; no handlers, masks or `sigaction`.
- `mmap` covers anonymous and VFS file mappings up to 2 MiB; no shared
  writable file mappings and no demand paging.
- ELF loader does not support `ET_DYN`/PIE, dynamic linking, relocations or NX
  pages.
- `truncate` only shortens a file to zero; `sed` patterns are literal, not
  full POSIX regular expressions; `grep` supports a small basic subset.
- `/proc` and `/sys` are read-only virtual views: per-pid `status`, `stat`,
  `comm` and `cmdline` exist, but no `fd`, `maps` or sysctl/sysfs writable
  knobs; `/sys/class` and `/sys/devices` remain empty.
- Command lines at the cmd prompt are 62 columns; interactive readline
  features (history recall, completion) are basic.
- The Rust component is optional and requires a Rust toolchain with the
  `x86_64-unknown-none` target; only one Rust program is included.
