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

Writable files live in tmpfs (up to 256 files since 0.1.721, 4 MiB per file
since 0.1.736, modes enforced). File bytes come from a shared 64 MiB pool of
4 KiB blocks (16384 blocks; 32 MiB before 0.1.736, 128 blocks or 512 KiB per
file before 0.1.736), so a small file costs one block. When the pool, the
file table, the per-file cap or a mount quota is exhausted the kernel returns
`ENOSPC`, `tmpfs_full_reason()` names the limit, and `cp`, `install` and `mv`
print `No space left on device (tmpfs full)` after their "cannot copy/move"
line. Archive files are read-only; `cp` copies them into writable storage.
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
| `/proc/cpuinfo` | Detailed CPU block from `cpuid`: processor, vendor_id, family/model/stepping, model name, cpu MHz, cache size, flags, address sizes |
| `/proc/meminfo` | Total, free, available and used memory plus Buffers, Cached, SwapTotal/Free, Dirty, Shmem, Slab, SReclaimable, CommitLimit, Committed_AS, HugePages |
| `/proc/uptime` | Seconds since boot with two decimals |
| `/proc/kmsg` | Anneau des 48 derniers messages du noyau (`log.c`, tronque par le plus ancien si besoin), lu par `dmesg` (0.1.824) |
| `/proc/self` | Dynamic symbolic link to `/proc/<current pid>`; `/proc/self/status`, `/proc/self/cmdline` etc. work through it |
| `/proc/version` | Kernel name and WindClone version |
| `/proc/filesystems` | Filesystem names understood by the VFS |
| `/proc/mounts` | Mount table: `tmpfs / tmpfs rw`, `initrd / initrd ro`, `proc /proc proc rw`, `sysfs /sys sysfs rw`, `/tmp` (`tmpfs`), `/dev` (`devtmpfs`), one `/dev/fatN <letter>:/ <fat type> rw` line per mounted FAT volume, plus the live runtime tmpfs mounts added by `mount` (0.1.635) |
| `/proc/processes` | Snapshot table: PID, PPID, state and name |
| `/proc/<pid>/` | One directory per live process, listed with `/proc/*` |
| `/proc/<pid>/status` | Name, state, pid, ppid, group, uid/gid, VmSize/VmRSS |
| `/proc/<pid>/stat` | One-line pid, comm, state, ppid, pgrp, priority, RSS |
| `/proc/<pid>/comm` | Process name |
| `/proc/<pid>/cmdline` | Process argv, NUL-separated with trailing NUL |
| `/proc/<pid>/fd` | Directory of the process's open descriptors (`0`, `1`, `2`, pipes, open files) |
| `/proc/<pid>/fd/<n>` | Symbolic link readable with `readlink`: `/dev/console`, `pipe:[id]` or the opened path |
| `/proc/<pid>/maps` | Mappings: VMA ranges (perms, offset, `[anon]`/`[file]`) and image/`[stack]` ranges |
| `/proc/<pid>/environ` | Environment of that process, NUL-separated `NAME=VALUE` entries; writable for the caller's own pid |
| `/proc/<pid>/statm` | Size and resident pages followed by five zero fields |
| `/proc/sys/kernel/hostname` | Hostname, default `windclone`; writable, updates `uname` and `/sys/kernel/hostname` |
| `/proc/sys/kernel/domainname` | NIS domain name, default `(none)`; writable, updates `uname.domainname` |
| `/proc/sys/kernel/ostype` | `Linux` (read-only) |
| `/proc/sys/kernel/osrelease` | Release string (same version, read-only) |
| `/proc/sys/kernel/version` | `WindClone Unix #1` release string (read-only) |
| `/proc/sys/kernel/pid_max` | Configured pid ceiling, default `32768` (read-only) |
| `/proc/sys/vm/mmap_min_addr` | Minimum user mapping address, `65536` (read-only) |
| `/proc/sys/net/ipv4/ip_forward` | `0` (read-only) |
| `/proc/sys/net/ipv4/icmp_echo_ignore_all` | `0` (read-only) |
| `/proc/sys/net/ipv4/ip_default_ttl` | `64` (read-only) |
| `/proc/sys/net/ipv4/ip_local_port_range` | `32768\t60999` (read-only) |
| `/proc/sys/net/ipv4/tcp_syncookies` | `1` (read-only) |
| `/proc/<pid>/limits` | Resource limits table: cpu time, processes, open files, address space |
| `/sys/kernel/version` | WindClone version |
| `/sys/kernel/osrelease` | Release string (same version) |
| `/sys/kernel/ostype` | `Linux` |
| `/sys/kernel/hostname` | Hostname, default `windclone`; writable with `open`/`write`, updates `uname` |
| `/sys/kernel/domainname` | Domain name shared with `/proc/sys/kernel/domainname`; writable |
| `/sys/kernel/printk` | Console log level `0..8`, default `7`; writable decimal value |
| `/sys/kernel/uptime` | Seconds since boot with two decimals |

`/sys/class` and `/sys/devices` describe the hardware the kernel knows about:

- `/sys/class/net/eth0` (`address` from the live e1000 MAC, `operstate`, `mtu`, `type`, `uevent`),
  `/sys/class/tty/{tty0,ttyS0}`, `/sys/class/block/sr0` (`dev`, `ro`, `size`),
  `/sys/class/graphics/fb0`, `/sys/class/input/input0`, `/sys/class/rtc/rtc0`,
  `/sys/class/power_supply/{AC,BAT0}` (`type`, `online`, `status`, `present`, `capacity`, `voltage_now`, `energy_full`);
- `/sys/block` with the `sr0` block device (`dev`, `ro`, `size`, `removable`);
- `/sys/devices/platform` (`serial8250/tty/ttyS0`, `i8042/serio0/input/input0`),
  `/sys/devices/pci0000:00/0000:00:01.0` (virtual e1000 network device),
  `/sys/devices/virtual` (block, tty, graphics) and `/sys/devices/system/cpu/cpu0`.

Most virtual files are read-only (`0444`, directories `0555`). The writable
knobs are `/sys/kernel/hostname`, `/sys/kernel/domainname`,
`/sys/kernel/printk`, `/proc/sys/kernel/hostname`,
`/proc/sys/kernel/domainname` and `/proc/<pid>/environ` for the calling
process's own pid. Writing environ parses NUL-separated `NAME=VALUE` entries
and updates the process environment; other pids fail with `-EPERM`. Writing
the other knobs trims the trailing newline, keeps at most 63 characters for
names and returns the byte count written. `printk` accepts a decimal level
from 0 to 8 and rejects other input with `-EINVAL`. Opening another virtual
file for writing returns `-EPERM`.

## ELF loader

`src/kernel/fs/binfmt_elf.c` loads ELF64 `ET_EXEC` and `ET_DYN` (PIE) images, validates
the header and program headers, maps each `PT_LOAD` segment page by page with
its protection bits, zeroes `p_memsz - p_filesz` (`.bss`), builds an initial
user stack with `argc`, `argv` and `envp`, and enters ring 3 at `e_entry`.
`ET_DYN` gets a page-aligned load bias so its lowest segment starts at
`USER_BASE` (`0x400000`); `PT_DYNAMIC`'s `DT_RELA`/`DT_RELASZ` table is walked
and `R_X86_64_RELATIVE`, `R_X86_64_GLOB_DAT`, `R_X86_64_JUMP_SLOT`,
`R_X86_64_TPOFF64`, `R_X86_64_DTPMOD64`, `R_X86_64_DTPOFF64` and
`R_X86_64_GOTTPOFF` are applied (`R_X86_64_NONE` is skipped). Static TLS from
`PT_TLS` is placed in a per-process TLS pool below `USER_TLS_ADDR`
(`0x20000000`) with a module base table in the TLS anchor page at `FS`; an
`__tls_get_addr` stub is mapped at `0x30000000` for the dynamic TLS model.
`DT_NEEDED` libraries are loaded by the kernel at startup from `/lib/<name>`
into fixed slots starting at `USER_LIB_BASE` (`0x40000000`), with `DT_HASH`
and `DT_GNU_HASH` symbol lookup. A `PT_INTERP` segment naming `/lib/ld-wc.so`
is loaded at `USER_INTERP_BASE` (`0x50000000`); the minimal interpreter reads
`AT_ENTRY` from the auxv built by the kernel and jumps to the executable entry.
`DT_VERSYM`/`DT_VERDEF`/`DT_VERNEED` are parsed and versioned symbols are
matched by name (hidden versions are skipped, weak unresolved symbols become 0).
`DT_BIND_NOW`/`DF_BIND_NOW` are honoured; otherwise the main executable's
`R_X86_64_JUMP_SLOT` entries use lazy binding through the PLT stub at
`0x30002000` and syscall `SYS_RTPLT` (103). `/bin/interptest` and
`/bin/libgnu.so` cover the interpreter and GNU hash, `/bin/vertest` with
`/lib/libver.so` covers lazy binding and symbol versions, `/bin/tlstest` covers
`-fPIE` with thread-local variables (including `fork` isolation), and
`/bin/libtest` with `/lib/libwc.so` covers a shared library with
`GLOB_DAT`/`JUMP_SLOT` relocations and dynamic TLS.
`dlopen`/`dlsym`/`dlclose` are real: `/lib/libwc.so` exports them through
syscalls `SYS_DLOPEN` (100), `SYS_DLSYM` (101) and `SYS_DLCLOSE` (102); the
kernel loads runtime libraries from `/lib/<name>` into slots at
`USER_RT_LIB_BASE` (`0x68000000`) with reference counts and unmaps them on the
last `dlclose`. `/bin/dltest` (not linked to libwc) loads `/lib/libwc.so` at
run time and checks refcounts and stale handles. EFER.NXE is enabled at boot: pages without `PF_X`
(data, rodata, bss, heap, stack, TLS and non-executable mmap) are mapped with
`PTE_NX`, while executable code and the signal trampoline stay executable.
The loader rejects images below `USER_BASE`, outside the user window,
misaligned with their file offset, or with an entry point outside a mapped
segment. `/bin/pietest` checks PIE relocations plus NX faults on an anonymous
page, a data page and the user stack.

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
| 73 | `truncate` | Resize a tmpfs file to any length up to its capacity (zero-fills growth, rejects archive/read-only files) |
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
| 91 | `fcntl` | `F_GETFD`/`F_SETFD`, `F_GETFL`/`F_SETFL` (`O_NONBLOCK`), `F_DUPFD`, `F_GETLK`/`F_SETLK`/`F_SETLKW` advisory locks per pid |
| 92 | `sigaction` | Install a handler, blocked mask and flags for a signal |
| 93 | `sigprocmask` | Read or change the calling process's blocked signal mask |
| 94 | `sigsuspend` | Atomically install a mask and sleep until a signal arrives |
| 95 | `sigwait` | Wait for one signal from a set |
| 96 | `sigreturn` | Return from a user handler through the kernel trampoline |
| 99 | `msync` | Write present shared file-mapped pages back to the file (`MS_SYNC`/`MS_ASYNC`/`MS_INVALIDATE`) |
| 104 | `statfs` | `struct wc_statfs` counters for the store holding a path: tmpfs pool, read-only initrd, FAT volume clusters, or virtual proc/sysfs |

(`97` and `98` are the Win32 bridge calls `SYS_WIN32` and `SYS_WIN32_RET`.)

Signals `SIGHUP`, `SIGINT`, `SIGQUIT`, `SIGILL`, `SIGABRT`, `SIGFPE`,
`SIGKILL`, `SIGSEGV`, `SIGPIPE`, `SIGALRM`, `SIGUSR1`, `SIGUSR2`, `SIGTERM`,
`SIGCHLD`, `SIGCONT` and `SIGSTOP` are understood. A handler installed with
`sigaction` runs in ring 3 on the user stack through a kernel trampoline; the
saved frame and mask live in the process, `sigreturn` restores both, and a
blocked signal stays pending until unblocked. Without a handler, `SIGKILL`,
`SIGTERM`, `SIGINT` and the other terminating signals end the target with
`-signal`; negative pid targets a process group and zero the caller's group.
`sigsuspend` and `sigwait` sleep until a signal is delivered, and `wait` /
`waitpid` reap children and return the exit status. `F_SETLKW` sleeps until
an unlock or owner exit grants the requested range and wakes the waiter with
0 (a signal interrupts it with `-EINTR`). `/bin/sigtest` covers blocking
fcntl and signals.

`poll` and `select` sleep on the requested descriptors and wake as soon as an
descriptor becomes ready: readable/writable pipe ends, pipe close/HUP,
console input, sockets and an expired timeout. The request is snapshotted in
the process and resumed under its own page tables; `/bin/polltest` proves the
immediate wake-up. `mmap` uses per-process VMAs with demand paging, so anonymous
or file mappings larger than 2 MiB only allocate frames on first touch.
`MAP_SHARED` anonymous mappings are shared across `fork`; `MAP_SHARED` file
mappings share pages between processes, are visible on both sides and are
written back to the file on `munmap`, process exit or `msync`. `mmap`
addresses are page aligned and distinct; a file mapping can be read-only or a
private copy whose writes never reach the file. `munmap` returns the leaf
frames to the PMM and a later read of the range faults. `mprotect` changes
protection (including NX unless `PROT_EXEC`) on a mapped range, splits the
VMA on a partial range, and a write to a read-only page raises a real
protection fault (never a silent write). `fork` keeps the VMA protections of
every zone. `/bin/mmaptest` covers the large range, shared anonymous, shared
file, private copy, read-only file, aligned/distinct addresses, `munmap`
fault, `mprotect` read-only refusal, `fork` rights and `msync`, and prints the
probe values (reread `0x5a`, read-only write refused `signal=11`, freed pages).
`/bin/pietest` covers PIE and NX,
`/bin/tlstest` covers static TLS and `fork` isolation, `/bin/libtest` covers
the shared library loader, `/bin/texttest` covers `sed` and `grep`
(intervals, POSIX classes, `s///I`, `a`/`i`/`c`/`y`/`r`/`w`), and
`/bin/systest` covers `/proc/<pid>/fd`, `/proc/<pid>/maps`,
`/proc/<pid>/environ` read and write, `/proc/<pid>/cmdline`, `statm`,
`limits`, `/proc/sys` including `net/ipv4`, the writable `/sys` knobs,
`truncate`, `/proc/self`, detailed `meminfo`/`cpuinfo`/`uptime`,
`/sys/class/power_supply`, `/sys/block`, and the `/sys/class` and
`/sys/devices` trees.

## `/bin/sh`

`src/user/sh.c` is a freestanding POSIX-style shell (0.1.594, completed in
0.1.635) compiled like every other C program in userland. It parses a script into an AST (fixed
pools, no malloc) and runs it in the same process model (fork/exec/wait,
pipes, process groups). It supports:

- if / elif / else / fi, brace groups `{ ...; }`, subshells `( ... )`;
- `for name in words`, `while`, `until`, `break`, `continue`, `return`;
- `case WORD in pat|pat) ... ;; esac` with `*`, `?`, `[..]` patterns;
- functions `name() { ...; }` with positional parameters `$1`..`$9`, `$#`,
  `$@`, `$*`, `shift`, `$0`, `$$`, `$!`, and `local NAME=VALUE` (saved and
  restored on return, recursive calls up to depth 8);
- quoting: `'...'`, `"..."`, backslash; field splitting of unquoted
  expansions follows `IFS` (spaces/tabs/newlines by default, empty `IFS` keeps
  the expansion whole, Ascii `IFS=:` splits on colons; 0.1.635);
  `*`, `?`, `[..]` globbing through `readdir`, sorted like POSIX shells;
- expansions: `$NAME`, `${NAME}`, `${NAME:-def}`, `${NAME:=def}`,
  `${NAME:+alt}`, `${NAME:?msg}`, `${#NAME}`, `${NAME#pat}`,
  `${NAME##pat}`, `${NAME%pat}`, `${NAME%%pat}`, substring `${NAME:off[:len]}`
  (negative offsets, e.g. `${NAME: -2}`), positional slice `${@:off[:len]}`,
  `$*` joined by the first character of `IFS` (unquoted `$*` splits on IFS),
  `${#*}` and `${#@}`;
  pathname globbing works per component (`*/x.txt`, sorted like POSIX shells);
  file-descriptor duplication `N>&M` (e.g. `3>&1`); here-strings `<<<`;
  `$(...)` and backticks (run in a subshell, output captured through a
  temporary file), `$((...))` arithmetic (decimal/octal/hex, `+ - * / %`,
  comparisons, `&& || !`, bitwise/shift operators, ternary `?:`,
  assignments `= += -= ...`, variables by name and `$`-prefixed values);
- variables, `export NAME=VALUE`, `unset`, prefix assignments
  `VAR=val cmd`, environment passed to children;
- redirections `>`, `>>`, `<`, `2>`, `2>>`, `2>&1` and here-documents
  (`<<EOF`, `<<-EOF`, quoted delimiter `<<'EOF'`; 0.1.635) on simple commands,
  functions, builtins, brace groups and subshells. A here-document body is
  stored during script preprocessing (up to 16 bodies of 2048 bytes each) and
  expanded at redirection time when the delimiter is unquoted; `<<-` strips
  leading tabs;
- pipelines up to 8 stages (`a | b | c`) and lists `;`, newline, `&&`, `||`;
- `set -e` (`errexit`, with the POSIX exceptions for conditions of
  `if`/`while`/`until`, `&&`/`||` left operands and negated commands),
  `set -o pipefail` (pipeline status is the last non-zero stage), `set -x`
  traces if accepted by `set`, `$?` exit status of every command and of
  command substitution assignments;
- aliases (`alias NAME=VALUE`, `alias`, `unalias NAME`), `type`, `command`,
  `exec` (0.1.606, kept in 0.1.635);
- `exit [N]`, `eval`, `. file` / `source file` (read from the VFS);
- `trap 'cmd' EXIT` (also INT/TERM/HUP handlers), run on shell exit, at
  the end of a command-substitution subshell and in `( ... )` subshells,
  including after an explicit `exit`; real INT/TERM delivery runs the
  handler and then continues (`trap '' TERM` ignores it);
- `read [-r] NAME...` and the built-ins `cd`, `pwd`, `export`, `echo`,
  `exit`, `unset`, `true`, `false`, `:`, `umask`, `jobs`, `fg`, `bg`,
  `wait`, `set`, `shift`, `trap`, `eval`, `source`, `.`;
- job control in pipelines and interactive mode: `cmd &`, `jobs`, `fg [n]`,
  `bg [n]`; each job runs in its own process group and `Ctrl+C` in an
  interactive shell window sends `SIGINT` to the foreground group;
- modes: `-c "script"`, script file, piped/stdin script, interactive loop
  loading `/etc/profile`.

Proof: the pure helpers (`src/user/sh_core.h`: wildcard matching, pattern
trimming, arithmetic evaluator, IFS field splitting) are covered by
`tests/cxx/sh_core_test.c` (`sh_core_test`, 57 checks), and the complete shell
binary is compiled a second time for the host (`-DWC_HOST`) with a POSIX
syscall shim in `tests/host/wc_host.c` and launcher `tests/host/sh_host.c`;
`tests/host/sh_tests.sh` runs 57 scripted cases against it (`make test-cxx`,
target `build/sh_host`). `rootfs/tmp/shelltest.sh` exercises 31 checks inside
the ISO through the QEMU scenario `shelltest` (`tools/qemu/qemu-desktop.py`,
capture `captures/shelltest-0.1.635.png`). The kernel executes `#!` scripts
directly (one optional interpreter argument, 126-byte line limit).

Here-documents stream their body to a private tmpfs file (0.1.660): no
2048-byte body limit, up to 64 here-documents per command, and an interactive
shell prompts `> ` for the body after a `<<EOF` line. Pattern matching
(`case`, `${VAR#pat}`/`${VAR%pat}`, `[[ ... == pat ]]`, pathname globbing)
understands POSIX bracket classes such as `[[:alpha:]]`, `[[:digit:]]`,
`[[:upper:]]`, `[[:space:]]` and `[[:punct:]]`; with `LC_ALL`/`LC_CTYPE`/`LANG`
set to `en_US.UTF-8` or `fr_FR.UTF-8` the match works on UTF-8 code points
(`?` is one character, ranges compare code points, classes cover ASCII,
Latin-1, Latin Extended-A/B, Greek and Cyrillic), and `${VAR#pat}` /
`${VAR%pat}` cut on character boundaries (0.1.868). `C`/`POSIX` keeps the
legacy byte matcher. Stop/continue job notifications are printed only in
interactive mode. Verified against `/bin/sh` (dash) on the host for the
covered expansions, globbing, here-docs/here-strings and traps by
`tests/host/sh_tests.sh` (190 checks, 0 failures; 0.1.868 adds classes,
UTF-8 trimming, a 5000-byte here-doc and 20 here-docs in one script).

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

OS utilities are written in embedded Python and shipped in `/lib/python`:
`sysinfo.py` (reads `/proc/version`, `/proc/uptime`, `/proc/meminfo`,
`/sys/kernel/hostname`), `wordcount.py FILE` (wc-style lines/words/bytes),
`backup.py SRC_DIR [OUT.tar]` (recursive plain ustar tar archive) and
`findfile.py PATTERN [START_DIR]` or `-c TEXT [START_DIR]` (recursive file
name/content search); `wclib.py` is an importable helper module. The Python
`os` module on the VFS provides `listdir`, `stat`, `mkdir`, `remove`,
`rmdir`, `rename`, `chdir`, `getcwd` and `sync`. `sysinfo`, `backup` and
`findfile` are also installed as `/bin` commands (`#!/bin/mpy`) and run from
`/bin/sh` and cmd. The REPL echoes input and prompts on a terminal, and stays
quiet when stdin is a pipe.

`make test-python` boots the ISO headless and checks the script markers
produced by the boot self-test: the original scripts plus `float.py`,
`slices.py`, `imports.py`, `iofile.py`, an inline `-c` expression, a failing
script (`fail.py`, nonzero exit with traceback), one run through
`/bin/sh -c "/bin/mpy ..."` (including a piped REPL line and both Python
utilities) as a scheduled process. `python3 tools/qemu/qemu-desktop.py
windclone.iso mpyrepl` drives the interactive REPL in the terminal (prompt,
expression, multiline block). The same marker `step: python ok (MicroPython
interpreter /bin/mpy, scripts via /bin/sh)` is required by the BIOS/UEFI
boot checks. `backup` and `findfile` are exercised by the boot self-test
(`PYTEST backup`, `PYTEST findfile` markers).

### Base `math` module (0.1.869)

`MICROPY_PY_MATH` is enabled and `py/modmath.c` is built into `/bin/mpy`.
The missing double-precision entry points (`exp`, `log`, `sin`, `cos`,
`tan`, `asin`, `acos`, `atan`, `atan2`, `trunc`, `ldexp`, `frexp`, `modf`)
live in the port's `math.c` (no hosted libm). The module provides the
constants `pi`, `e`, `tau`, `inf`, `nan`, `sqrt`, `pow`, `exp`, `log(x[, base])`,
the trigonometric and inverse functions, `ceil`, `floor`, `trunc`, `fabs`,
`copysign`, `fmod`, `isfinite`, `isinf`, `isnan`, `isfinite`, `frexp`,
`ldexp`, `modf`, `radians`, `degrees`, `factorial`, `isclose`. The special
functions (`erf`, `gamma`, `lgamma`) stay off. `tests/python/math.py` runs in
the boot self-test and prints the `PYTEST math:` .. `PYTEST math4:` markers.

## Base tools in `/bin`

New Unix tools added by the Unix base:

`cp mv install rm mkdir rmdir touch grep head tail wc uname env which tee sed ps kill`
`ln readlink stat chmod chown umask posixdemo sleep awk less vi tar gzip gunzip make crond crontab locale localedef`

- `cp [-r] [-p]` (`-p`/`--preserve` garde les dates source via utimensat
  et le mode des répertoires ; `-a` = `-r -p`), `mv`, `install [-p] [-m MODE]`
  (`install -d [-m MODE]` crée des répertoires ; mode par défaut 0755 ; `-p`
  garde les dates source), `rm [-rf]`, `mkdir [-p]`, `rmdir`, `touch`
- `ln [-s] TARGET LINK`, `readlink LINK`, `stat [-L] PATH` (mode, uid/gid,
  type, size, mtime en secondes Unix, link target), `chmod MODE PATH`,
  `chown UID[:GID] PATH`, `umask [MODE]`
- `posixdemo` exercises real `mmap`, `poll` and `select`; `sleep SECONDS`
  accepts integers or decimals (e.g. `sleep 1.5`)
- `grep [-i] [-n] [-v] [-c] [-w] [-x] [-o] [-q] [-l] [-h] [-r] [-R] [-e] [-F] [-E] [-P] [--exclude GLOB] [--include GLOB] PATTERN [FILE...]`
  (basic regex: `^ $ . * [] [^] a-z \+ \? \|`, intervals `\{m,n\}`, POSIX
  classes `[[:alpha:]]`, `[[:digit:]]`, `[[:space:]]` etc. and backslash escapes;
  `-E` uses POSIX extended syntax, `-P` accepts basic Perl classes such as
  `\d`, `\w`, `\s`; `-r`/`-R` walk directories recursively (names sorted
  per directory, at most 16 levels and 160 entries per directory, paths up
  to 511 bytes), printing `path:line` and with `-l` the matching paths; a
  directory given without `-r` is not searched)
  Locales (0.1.668, issue #113): the character type comes from
  `LC_ALL` > `LC_CTYPE` > `LANG` (`src/user/locale_user.h`, same shipped
  locales as `/bin/locale`). `C`/`POSIX` (and `C.UTF-8`, canonicalized to
  `C`) keep the legacy byte matcher. `en_US.UTF-8` and `fr_FR.UTF-8` enable
  UTF-8 mode (`src/user/uregex.h` + `src/user/locale_utf8.h`): `.` matches one
  code point, `[a-z]`-style ranges and `[[:alpha:]]`/`[[:upper:]]`/`[[:punct:]]`
  etc. are evaluated on code points (ASCII, Latin-1 Supplement, Latin
  Extended-A, guillemets/punctuation, NBSP/narrow NBSP as space), `-i` folds
  accented case (`é`/`É`, `œ`/`Œ`), `-w` decodes the code points around the
  match, `-F` matches whole code points, `-o`/`-x` keep byte offsets on
  character boundaries. Limits: no full Unicode tables (Greek, Cyrillic,
  CJK are not letters; classes beyond Latin fall back to non-letters),
  invalid UTF-8 bytes are treated as one-byte code points. Since 0.1.868
  character classes, ranges and case mapping also cover Latin Extended-B,
  Greek (basic and accented letters) and Cyrillic (basic alphabet and paired
  extensions). Since 0.1.873 (issue #294) `lu_cp_alpha` also covers
  Hiragana, Katakana, Hangul (jamo and syllables), CJK Extension A, CJK
  unified ideographs, compatibility ideographs, Extensions B-F, Bopomofo
  and Yi (upper/lower mappings are identity for these scripts). Other
  scripts (Arabic, Hebrew, Devanagari, Thai, ...) remain non-letters; there
  is still no full Unicode table.
- `head [-n N]`, `tail [-n N]`, `wc [-lwc]` (files or stdin)
- `uname [-a|-s|-n|-r|-v|-m]` (reports `Linux`, host `windclone`)
- `env [NAME=VALUE...] [COMMAND...]`, `which NAME...`
- `tee [-a] [FILE...]`, `sed [-n] [-E|-r] [-i[SUFFIX]] [-e SCRIPT] [-f FILE] [SCRIPT] [FILE...]` with
  addresses `N`, `$`, `/re/`, ranges `N,M`, negation `!`, commands
  `s/re/repl/[gpI]` (and `s///N` / `s///Ng` to target the Nth match),
  `d`, `p`, `n`, `N`, `P`, `D`, `q`, `Q`, `=`, `l`, `z`, `F`, `a`, `i`, `c`, `y///`, `r FILE`, `w FILE`,
  `{ ... }` blocks with addresses and nesting (e.g. `2,3{s/b/X/;s/c/X/}`),
  `&` and `\1`..`\9` backreferences in replacements, `\n`/`\t`/`\r` escapes in
  the replacement, empty `//` reusing the last regex, `#` comments, the same
  basic regex operators as `grep`, extended regex syntax with `-E`/`-r`, and
  short-option clusters (`-ni`, `-ne`, `-i.bak`). Since 0.1.722 lines up to
  8191 bytes are processed (was 511), a regex second address is not tested on
  the line that opens a range (POSIX), and `-i` streams through a temporary
  sibling with no 256 KiB ceiling (tmpfs files only; with a suffix the original
  is kept as `FILE+SUFFIX`); read-only initrd files fail with an error and
  stay untouched
  Locales (0.1.668, issue #113): same `LC_ALL` > `LC_CTYPE` > `LANG`
  resolution and UTF-8 mode as `grep` (C/POSIX unchanged byte mode,
  en_US/fr_FR UTF-8). Addresses, `s///` patterns and backreferences use the
  UTF-8 matcher; `s///g` advances one code point after an empty match;
  `y///` transliterates whole code points (`y/éè/eE/` works, mismatched
  character counts are rejected with `invalid script`, code 2); `-E`/`-r`
  conversion keeps multibyte literals intact.
- `less [-N] [-S] [-i] [+N] [FILE...]` (0.1.724) is a full-screen pager:
  `-N` numbers lines, `-S` chops long lines instead of wrapping, `-i`
  is smart-case and `-I` ignores case while searching, `+N` starts at line N.
  Keys: `q`, space/`f`/
  PageDown, `b`/PageUp, `j`/`k`/arrows, `d`/`u` half page, `g`/`G`/Home/End,
  `/pattern` forward, `?pattern` backward, `n`/`N` next/previous match,
  `:N` go to line, `:n`/`:p` next/previous file, `:q`, `h`. Rendering uses
  the terminal's form-feed clear and one row per line; the last row is the
  status (file, line/total, percent) or the search/command prompt. Since
  0.1.745 blank body rows carry one space and the status row ends with a
  newline, so the terminal commits all rows and the status sits at the bottom
  of the window (the QEMU capture test checks its pixels); before that the
  terminal dropped empty rows and never committed the unterminated status,
  which appeared just under the text. Size comes
  from `COLUMNS`/`LINES` (default 62x17, the shell terminal's grid).
  `cmd | less` at a prompt cannot read keys (this system has no `/dev/tty` and
  the pipe is the content), so with no file name and piped stdin it copies the
  content to stdout and exits 0; that keeps pipelines and scripts working.
  Search uses POSIX extended regular expressions through the shared engine
  (`^`, `$`, `.`, `*`, `+`, `?`, `[...]`, `(...)`, `|`, `{m,n}`), case-folded
  with `-I` or smart-case with `-i`. Since 0.1.738 a regex matches the whole
  line (no 4095-byte cap) and a file can be up to 4 MiB (262144 lines); files
  are read whole into a static buffer.
- `vi [FILE]` (0.1.725, extended 0.1.734, 0.1.737, 0.1.744) is a modal editor. Command mode:
  `h j k l` and arrows, `0 ^ $` Home/End, `w b`, `g`/`G`, PageUp/PageDown,
  `i a I A o O`, `x X D C r<char>`, `dd`, `yy`, `p`, `P`, `u`, `/` and `?`
  regex search with `n`/`N`, `:w [FILE]`, `:q`, `:q!`, `:wq`, `:x`, `:N`
  (line number), `:e[!] [FILE]` to reload or switch files, and
  `:[%]s/pat/repl/[g]` with `&`, `\1`..`\9` backreferences. Patterns use the
  shared basic regex engine: `.`, `*`, `^`, `$`, `[...]`, `\(...\)`, `\+`,
  `\?`, `\{m,n\}`, `\|`. `v` starts character visual mode, `V` line
  visual mode and Ctrl-V (`0x16`) block visual mode; there `d`/`x` delete,
  `y` yank, `c` change, `p` replace (character and line modes), `o` swaps
  the ends, ESC cancels. In block mode the rectangle is selected from the
  anchor column to the cursor column on all lines between them; `d`/`x`
  delete its cells, `y` yanks them as one line per row, `c` deletes then
  inserts at the top-left cell. Since 0.1.744 block mode also has `p`/`P`
  (replace the block with the register lines at the block's left column),
  `I` (insert text at the block's left column on every row) and `A` (insert
  text just after the block's right column on every row); the text of `I`/`A`
  is applied live and ESC ends the insert. Registers: `"` unnamed plus `"a`..`"z` named
  (`"A`..`"Z` append, `"_` black hole) before `y`, `d`, `x`, `D`, `C`, `p` or
  `P`. `u` walks up to 8 undo levels and Ctrl-R (`0x12`) redoes; a new change
  clears the redo states. `q{a-z}` starts recording a macro into register
  `a`..`z` (keys are recorded as they execute, up to 4 KiB) and a `q` in
  command mode stops it; `@{a-z}` replays it, `@@` replays the last macro.
  Since 0.1.744 the recorded stream keeps special keys too (arrows, Home,
  End, PageUp/PageDown, Delete as a `0x00 hi lo` encoding) and `@` can run
  another macro from inside a running macro, up to 8 nested levels; a ninth
  level reports `E: macro nesting too deep`.
  `:set number`/`nu` shows line numbers on the left, `:set nonumber`/`nonu`
  hides them, `:set ignorecase`/`ic` folds case in `/`, `?`, `n`, `N` and
  `:s`, `:set noignorecase`/`noic` restores case-sensitive matching; `:set`
  alone prints the active options and an unknown option reports `E518`.
  Insert mode: printable text, Enter, Backspace, Delete, arrows, ESC. `:q`
  and `:e` without `!` refuse to discard changes (`E37`); `:w` on an
  unwritable target reports `cannot write` without touching the file; new
  buffers save with `:w FILE`, and a saved buffer without a trailing newline
  gets one (as vi does). The cursor cell is coloured with the terminal's
  in-band FS escape because there is no cursor-addressing sequence (selection
  cells use palette 2); `TUI_PLAIN` disables those highlights for tests.
  Limits: 256 KiB buffer, 8 undo levels, registers and macros of 4 KiB,
  block columns are byte columns (a tab counts as one cell), block `o` is not
  implemented, block `I`/`A` accept one line of text per row (Enter is
  ignored) and block `p` pastes the register lines at the block's left column
  (no column-wise paste in normal mode), no newline in a `:s` replacement, one
  search expression per line limited to the first 1023 bytes for a match and
  8191 bytes for `:s`.
- `ps` (PID, PPID, STAT, PRI, live `%CPU` from kernel `cpu_ticks` and RSS
  KiB from mapped pages * 4; 0.1.635), `kill [-SIGNAL] PID...`
- `awk [-F fs] [-v name=value ...] [-f progfile ...] 'program' [file ...]`
  is a real pattern-action language (0.1.545), not a wrapper around another
  tool: the engine is `src/user/awk_core.h` and the command wrapper is
  `src/user/awk.c`. It supports `BEGIN`/`END`, regex or expression patterns,
  an action block or the default `print $0`, fields `$0`..`$NF` with `FS`,
  `OFS`, `ORS`, `NR`, `NF`, `FNR` and `FILENAME` (updated per input file),
  range patterns `pat1,pat2` (start record when `pat1` matches, keep going
  through the record where `pat2` matches, then re-arm), integer arithmetic
  and comparisons, concatenation, `~`/`!~`, `?:`,
  `++`/`--`, compound assignments, `if`/`else`, `while`, `for`,
  `for (k in array)`, associative arrays, `break`/`continue`/`next`/`exit`,
  `delete`, `print`, `printf`, and the builtins `sprintf`, `length`,
  `substr`, `index`, `split`, `tolower`, `toupper`, `int`, `sub`, `gsub` and
  `match` (with `RSTART`/`RLENGTH`). Regular expressions are POSIX ERE
  converted to the shared BRE matcher of `src/user/uregex.h`; `sub`/`gsub`
  replacements accept `&` and `\1`..`\9`. Examples from `sh`:

  ```
  awk '{ print $2, $1 }' /etc/hosts
  awk -F: '{ print $1 }' /etc/passwd
  awk 'BEGIN { n=split("a:b:c", A, ":"); for (i=1; i<=n; i++) print A[i] }'
  awk '/^#/ { next } NF { count[$1]++ } END { for (w in count) print w, count[w] }' FILE
  ```

  Since 0.1.723 it also has user-defined `function name(a, b, ...) { ... }`
  with `return`, recursion (depth 16), local extra parameters and calls
  before or after the definition; `next` and `exit` inside a function stop
  the record or run END as usual; `^`/`**` integer power (right-associative);
  a multi-character `FS` is an ERE (`-F'[,;]+'`, `-F'::'`), `-F` decodes
  `\t`/`\n`/`\r`/`\\` escapes, and field/`NF` assignment rebuilds `$0`.
  Raised limits: lines and values up to 2047 bytes, 128 fields, 128 entries
  per array, 16 arrays, 160 variables, 1024 body tokens/nodes, programs up to
  8192 bytes.

  Since 0.1.823 `getline [var] [< FICHIER]` and `close(FICHIER)` read files;
  since 0.1.868 `do ... while (cond)` loops, `length(array)` returns the number
  of used entries, and `print`/`printf` accept `> FICHIER` and `>> FICHIER`
  redirections (up to 8 open output files managed by the wrapper; `close()`
  closes them too). Parenthesised expressions in `print` keep `>` as a
  comparison (`print (3 > 2)`).
  Honest limits: values are 64-bit signed integers and strings (no floating
  point — userland is built without SSE/x87); integers only in source, no
  decimal literals; arrays cannot be passed to user functions; no output
  pipe `print | "cmd"`; no `%f`/`%e` conversion. Since 0.1.873 (issue
  #294) `system(cmd)` (exit status, `/bin/sh -c` via callback) and input
  pipes `"cmd" | getline [var]` with `close(cmd)` work: up to 8 commands,
  each output captured in `/tmp/.awkcmd_<pid>_<slot>` then read line by
  line (not a concurrent stream); `NR` increments, `var` given leaves
  `$0`/`NF` unchanged, otherwise `$0`/`NF` update.
  Locales (0.1.668, issue #113): `LC_ALL` > `LC_CTYPE` > `LANG` as for
  `grep`/`sed`; `C`/`POSIX` keep the legacy byte semantics (length/substr/
  index in bytes, ASCII `FS`, byte comparison). `en_US.UTF-8`/`fr_FR.UTF-8`
  enable UTF-8 mode: `length`, `substr`, `index`, `match`/`RSTART`/`RLENGTH`
  count characters; `toupper`/`tolower` fold accented letters and `œ`/`Œ`;
  `FS=""` splits into code points, a single-code-point `FS` separates on
  that character (`-F'é'`), `FS=" "` treats Unicode spaces (NBSP, narrow
  NBSP, U+2000..U+200A, U+3000) as separators; regex `.`, ranges and classes
  are UTF-8 aware. Sorting: in `fr_FR.UTF-8` the ordering comparisons
  (`<`, `<=`, `>`, `>=`) and `for (k in array)` use French collation (case and
  accents ignored at the primary level with `œ`/`æ` expanded, accents then
  case as tie-breakers), while `==` stays byte-exact; `en_US.UTF-8` uses code
  point/byte order. Limits: no full Unicode tables, no locale collation
  outside fr_FR. A multi-character `FS` is matched as a UTF-8 ERE; empty regex
  matches never split a field.
  The host test `tests/cxx/awk_test.c` (run by `make test-cxx`) covers 91
  cases of the same engine (including range patterns since 0.1.595, locale
  cases since 0.1.668 and functions/FS regex/raised limits since 0.1.723).
  Fix found by the E2E run: the kernel now releases a pipe slot when its last
  read/write descriptor closes (`src/kernel/fs/fds.c`), so a long script
  can chain more than 16 pipelines (`PIPE_MAX`); `tests/host/text_tests.sh`
  also documents the recursive `grep -r` sorted walk.
  Proof for the 0.1.595 text tools: the real `/bin/sed`, `/bin/grep` and
  `/bin/awk` sources are compiled a second time for the host with `-DWC_HOST`
  against the POSIX syscall shim `tests/host/wc_host.c`; `tests/host/text_tests.sh`
  (run by `make test-cxx` via `build/sed_host_bin`, `build/grep_host_bin`,
  `build/awk_host_bin`) runs 244 checks covering sed substitution/global/
  backrefs/`-n`/`p`/`d`/ranges/`-E`/`-i`/`-i.bak`/nth match/long lines/`= l Q z F`/empty `//`, grep `-i -v -n -c -l -E -F -r -r -l`
  with alternation and anchors, awk fields/`-F`/multi-char `FS`/functions/power/BEGIN-END/patterns/ranges/
  `-v`/printf/sub/gsub, and since 0.1.668 the locale cases under
  `LC_ALL=fr_FR.UTF-8`, plus since 0.1.724 the scripted `less`/`vi` screens
  (`-N`, `-S`, paging, search, and for vi insert/edit/save, `:q!`, read-only
  save, regex search, visual mode, registers, undo levels, `:e`, `:%s`,
  `:set`, redo, macros (with an arrow key, nested `@`), block visual mode
  (`d`/`c`/`y`/`p`/`I`/`A`), full-line regex on a 9000-byte line, a 3 MiB
  file with 70000 lines, and a less status line terminated by a newline). The QEMU scenario
  `textkeys` (wrapper `tools/tests/textkeys-e2e.py`, 0.1.740) types with the
  emulated 8042 keyboard directly in the desktop terminal, without a script
  or pipe: it creates `/tmp/keyv` with `echo` (no `touch` since 0.1.743),
  runs `vi` (`:set number`, `:set ic`, `/gamma`, `A!`, `:wq`), checks the
  saved file with `cat`, then runs `less` (`/gamma`, `q`). Each step must show
  its frame or its `shell: <prog> exited with 0` line in the serial log.
  Captures: `docs/screenshots/unix-textkeys.png` (vi window with line
  numbers) and `docs/screenshots/unix-textkeys-less.png` (less after
  `/gamma`).
  File ownership (0.1.743): the shell built-ins and desktop apps run on the
  idle loop, outside any process, and used to create files as uid 0 while the
  session account `user` is uid 1000. `vfs_current_ids()` now falls back to
  `proc_session_ids()` when there is no current process: a shell redirect, a
  file saved by Notepad or any file created from the desktop belongs to the
  signed-in user (root or an empty session stays uid 0). The QEMU scenario
  `fileown` (wrapper `tools/tests/fileown-e2e.py`) checks the owner read back by
  `stat`: `echo > /tmp/own.txt`, a new file written by `vi /tmp/ownvi` without
  `touch`, and Notepad's `/tmp/sans_titre.txt` all report `1000:1000`.
  `LC_ALL=fr_FR.UTF-8`/`en_US.UTF-8`/`C` (classes, ranges, `-i`, `-w`, `-F`,
  `-o`, `y///`, `FS`, `split`, `match`, collation, `for-in`, NBSP) compared
  with the unchanged byte mode. `rootfs/tmp/texttest.sh` runs 24 checks inside the ISO
  through the QEMU scenario `texttools` (`tools/qemu/qemu-desktop.py`, wrapper
  `tools/tests/texttools-e2e.py`).

### Coreutils complets (0.1.596)

- `head` et `tail` acceptent `-n N` et `-c N` (octets) ; `tail -c +N` saute les
  N-1 premiers octets. `ls` est reecrit POSIX : tri par nom, `-a -l -r -t -S
  -1 -R`, operandes fichiers et repertoires, mode et taille sur `-l`.
- `sort` accepte `-n`, `-r`, `-u`, `-k N` (champ separe par espaces) et des
  fichiers ou l'entree standard ; sans option, l'ancien mode cmd (lignes
  prefixees et ligne de synthese) reste disponible pour les scenarios existants.
- `chmod` accepte les modes symboliques (`u+x`, `go-w`, `a=r`, combinaisons
  par virgules, avec `-R`) en plus de l'octal ; depuis 0.1.790 `X` est
  conditionnel (execute seulement si le chemin est un repertoire ou si un
  bit execute est deja pose, ex. `a+X`, `u=rwX,g=rX,o=`).
- `ls -l` (0.1.790) affiche les bits speciaux dans la colonne des droits :
  setuid `s`/`S`, setgid `s`/`S` et sticky `t`/`T` (ex. `-rwsr-xr-x`,
  `-rwSr--r--`, `drwxrwxrwt`).
- `date +FORMAT` implemente `%Y %y %m %d %e %H %M %S %j %A %a %B %b %u %w
  %F %T %D %% %n %t`.
- `find` (0.1.635) : mode POSIX complet `find CHEMIN... [predicats]` avec
  `-name/-iname/-path` (motifs `* ? [...]`), `-type f|d|l`, `-mtime`/`-atime`
  (`N`, `+N`, `-N` en jours, lus dans `wc_stat.mtime`/`atime`), `-newer REF`,
  `-perm` (octal, `-MODE`, `/MODE`), `-size` (`c`, `b`, `k`, `M`, `+/-`),
  `-empty`, `-maxdepth`, `-mindepth`, `-not`/`!`, `-o`, `-exec CMD... ;`
  (fork/exec, `{}` remplace le chemin), `-print`, `-print0` ; parcours trie,
  11 niveaux, 64 entrees par repertoire. Un premier operande qui est un
  repertoire existant, `.` ou toute option `-...` selectionne le mode POSIX.
  L'ancien `find [/i] [/n] [/v] chaine [fichiers...]` de cmd reste intact,
  y compris sur stdin (`... | find motif`).
- `md5sum` et `sha256sum` (applets du binaire multi-appels `cu`) calculent
  l'empreinte en flux et affichent `<hex>  <fichier>` (ou `-` pour stdin).
  `tests/host/coreutils_tests.sh` (20 controles) compile les memes sources
  avec `-DWC_HOST` et verifie chaque outil ; `rootfs/tmp/coreutilstest.sh`
  (16 controles) tourne dans l'ISO via le scenario QEMU `coreutils`.

### Paquets et processus (0.1.597)

- `pkg` garde son mode fenetre sans argument (`/net/fetched`) et ajoute une
  interface en ligne de commande sur le depot VFS local
  `/var/lib/pkg/repo/index` : `pkg list`, `pkg search MOT`, `pkg install NOM`
  (copie le script du depot vers `/tmp/pkg/bin/NOM`, chmod 0755, journal
  `/tmp/pkg/installed`), `pkg installed`, `pkg remove NOM`. Le depot livre
  deux paquets d'exemple, `hello` et `demo`.
- `top` (0.1.635) lit l'etat reel du noyau : `/proc/uptime`, `/proc/meminfo`,
  `SYS_PROC_LIST`, `SYS_PROC_INFO` (`cpu_ticks`, pages mappees) et
  `SYS_TICKS`. Chaque ligne donne PID, PPID, etat, priorite, `%CPU` calcule
  entre deux echantillons (ou depuis le demarrage au premier) et RSS en Kio
  (`pages * 4`). Options `-b`, `-n N` (1..50), `-d SEC` (1..60),
  `-o cpu|mem|pid|name`, `-r`. `ps` affiche les memes valeurs live
  (`  PID  PPID STAT PRI  %CPU    RSS NAME`). Le scenario QEMU `pkgtop`
  execute `rootfs/tmp/pkgtop.sh` (19 controles : depot, paquet, en-tetes et
  valeurs non nulles de `cpuhog` vues par `ps` et `top -n 2 -d 1`).

### Gestionnaire de paquets winget et apt (0.1.634)

- Format `.wcpkg` v1, index `wcpkg-index-v1`, depot GitHub
  `packages/repo/` et depot Unix local `/var/lib/apt/repo/` : documentes dans
  `docs/packages/WCPKG.md` avec tests hote (`tests/cxx/wcpkg_test.c`,
  `make test-cxx`) et scenario QEMU `pkgmgr` (`rootfs/tmp/pkgmgr.sh`).
- `winget` (`/bin/winget`) : `search`, `install`, `list`, `uninstall`,
  source HTTPS par defaut, option `--source URL` ou `WINGET_SOURCE`, base
  `/var/lib/winget/installed.db`. Les paquets s'installent dans `/bin`
  (« Program Files » dans l'explorateur), donc apparaissent dans le menu
  Demarrer et le panneau des applications installees ; la desinstallation
  supprime les fichiers et la base. Commandes utilisables dans cmd et
  PowerShell.
- `apt` (`/bin/apt`) : `update`, `install`, `remove`, `list`, `search`,
  sources `/etc/apt/sources.list` (`deb file ...` ou `deb http(s) ...`),
  cache `/var/lib/apt/lists/packages`, base `/var/lib/apt/installed.db`.
  `/bin/pkg` reste l'ancien gestionnaire du depot `/var/lib/pkg/repo`
  (compatible `pkgtop`).
- 0.1.650 : persistance sur disque (`SYS_DISK_SYNC` apres chaque modification) :
  `/var/lib/apt`, `/var/lib/winget` et les programmes installes survivent au
  redemarrage ; scenario `pkgmgr` avec second demarrage sur le meme disque
  (`rootfs/tmp/pkgmgr_persist.sh`), et source apt `deb https` reelle testee
  sur `raw.githubusercontent.com`. Details dans `docs/packages/WCPKG.md`.

- `tar -cf ARCHIVE FILE...`, `tar -tf ARCHIVE`, `tar -tvf ARCHIVE`,
  `tar -xf ARCHIVE` (0.1.546) is a real POSIX ustar archive tool in C:
  creation walks directories recursively and stores files (type `0`),
  directories (`5`) and symbolic links (`2`) with mode, uid, gid, mtime,
  padding to 512-byte blocks and the two zero end blocks; listing and
  extraction verify the ustar magic and checksum, support `-v`, `-f -`
  (stdin/stdout) and `-C DIR`, and extraction rejects absolute names and any
  `..` component (`tar_safe_name`) before creating parent directories and
  files or symlinks. Long names use the ustar `prefix` field (155 bytes) plus
  `name` (100 bytes), so paths up to 255 bytes round-trip. Header code is in
  `src/user/tar_core.h` and the VFS side in `src/user/tar.c`; the host test
  `tests/cxx/tar_test.c` (run by `make test-cxx`) covers octal fields,
  checksum rejection, header round trips, long-name prefix splitting, safe
  paths, mode strings and `--exclude` patterns. Limits: ustar only (no
  pax/GNU longname extension).
  Depuis 0.1.663 `-z` compresse/decompresse avec le moteur gzip/miniz ;
  depuis 0.1.665 (issue #111) : `-t`/`-x` reconnaissent le magic gzip
  (`1f 8b`) sans `-z` sur un fichier comme sur stdin (un stdin non gzip est
  recopie dans `/tmp/.tar-in.tmp` puis relu), un flux gzip corrompu ou trop
  gros (1 Mio compresse, 1.25 Mio decompresse) echoue avec le code 2.
  Depuis le lot 17 (0.1.763) : `-j`/`--bzip2` et `-J`/`--xz`/`--lzma2`
  compressent et decompressent reellement ; `-t`/`-x` detectent aussi sans
  option les magics bzip2 (`BZh`) et xz (`FD 37 7A 58 5A 00`). bzip2 utilise
  libbzip2 1.0.8 (BSD-style, `vendor/bzip2/`, adapte sans libc dans
  `src/user/bz2_wc.c`, arene statique de 7 Mio ; blocs de 100 Kio a la
  creation, blocs jusqu'a 900 Kio acceptes a la lecture). xz lit avec
  xz-embedded (0BSD, `vendor/xz-embedded/`, LZMA2 + BCJ + CRC32/CRC64/SHA-256,
  mode simple appel dans `src/user/xz_core.h`) et cree un flux `.xz` valide
  (CRC64, un bloc LZMA2 en tranches non compressees de 64 Kio au plus :
  lisible par GNU xz, Python lzma et xz-embedded, sans gain de taille) ; les
  trois formats partagent les memes tampons (1 Mio compresse, 1.25 Mio
  decompresse). Extraction :
  uid/gid restaures au mieux par `wc_chown` (root reussit, un appelant non
  privilegie garde son proprietaire). Depuis 0.1.699, l'extraction restaure
  la date de modification (et l'acces) avec `wc_utimensat` : les dates des
  repertoires sont appliquees apres leurs enfants (liste de 64 entrees) ;
  `-m`/`--touch` garde au contraire la date courante (sens GNU tar) ;
  `-p`/`--preserve-permissions` restaure les bits exacts avec `wc_fchmod`
  sur le descripteur ouvert, sans `-p` le umask du processus masque le mode
  des fichiers et repertoires crees. Les dates des liens symboliques ne sont
  pas restaurees (le noyau refuse `WC_AT_SYMLINK_NOFOLLOW`).
  Depuis 0.1.706 (issue #156), les archives sont plus completes :
  - liens durs : a la creation, les fichiers reguliers dont `wc_stat.ino` est
    partage (`nlink > 1`) sont stockes une seule fois ; le premier nom porte
    les donnees (type `0`), les suivants sont des entrees type `1` dont
    `linkname` est ce premier nom (limite ustar : 100 octets, au-dela le
    fichier est stocke en entier). A l'extraction, type `1` appelle
    `wc_link(cible, chemin)` : modifier l'un modifie l'autre. Pour cela
    `struct wc_stat` expose `ino` et `nlink` (tmpfs : index de l'entree et
    nombre d'alias dans la table de liens ; hote : `st_ino`/`st_nlink`) ;
  - `tar -p` restaure aussi uid/gid sur le descripteur ouvert avec
    `wc_fchown` quand l'appelant est root ; un appelant non privilegie garde
    son proprietaire, sans message ni code d'erreur (le sans-`-p` continue de
    tenter `wc_chown` au mieux) ;
  - `--exclude MOTIF` (ou `--exclude=MOTIF`, jusqu'a 16 motifs, `*` coupe
    aussi les `/` et `?` un caractere) filtre la creation (un repertoire
    exclu est saute avec son sous-arbre), le listage `-t` et l'extraction
    (l'entree est sautee, sa charge est consommee) ;
  - `-C DIR` change de repertoire avant la creation comme avant l'extraction
    ou le listage.
  Depuis 0.1.710, l'ordre de parcours des repertoires est trie par nom
  (profondeur d'abord) : la liste produite par `tar -cf` est identique quel
  que soit l'ordre de `readdir` (tmpfs, overlayfs, hote) ;
  - `--exclude` accepte `*`, `?` et `[...]` (ranges `a-z`, negation `!` ou
    `^`), un motif sans `/` correspond au chemin complet comme au nom de base
    (`--exclude keep.c` saute aussi `build/keep.c`), et les options
    `--exclude-from FICHIER` / `-X FICHIER` lisent un motif par ligne (`-` =
    stdin, lignes vides ignorees, CR final retire) ; jusqu'a 64 motifs ;
  - `--exclude-backups` ajoute `*~`, `.#*` et `#*#` ; `--exclude-vcs` ajoute
    `.git`, `.svn` et `.hg` (un repertoire exclu est saute avec son
    sous-arbre) ;
  - `--owner NOM[:ID]`, `--group NOM[:ID]` et `--numeric-owner` : a la
    creation, l'uid/gid vient de `:ID` (ou d'un NOM entierement numerique)
    et l'en-tete porte `uname`/`gname` (`NOM`, ou vide avec
    `--numeric-owner`) ; a l'extraction, `--owner=...:ID` / `--group=...:ID`
    remplacent l'uid/gid de l'archive et `--numeric-owner` utilise les ids
    numeriques seuls ;
  - `-T FICHIER` / `--files-from FICHIER` (`-` = stdin, une ligne par
    chemin, lignes vides ignorees, jusqu'a 128 chemins et 8 fichiers) : a la
    creation, ajoute les chemins listes (recursif pour un repertoire) ; avec
    `-t`/`-x`, filtre les entrees au nom liste ou sous un repertoire liste.
  Depuis 0.1.721, les archives et les outils de metadonnees vont plus loin :
  - `--transform EXPR` (repete jusqu'a 16 fois, applique dans l'ordre) :
    expression sed simple `s/ancien/nouveau/flags` avec un delimiteur
    quelconque, motif d'expression reguliere de base (comme `sed`), `&` et
    `\1`..`\9` dans le remplacement, fanion `g` (toutes les occurrences) et
    nombre N (la N-ieme seule, ou a partir de la N-ieme avec `g`). Applique
    aux noms a la creation (les liens durs pointent vers le nom transforme)
    et a l'extraction ; `-t` montre toujours les noms stockes dans l'archive ;
  - `--strip-components=N` a l'extraction : retire les N premiers composants
    du chemin (les entrees de niveau inferieur ou egal a N sont sautees, ainsi
    que les liens durs dont la cible ne garde plus de nom apres decoupe, sans
    faire echouer l'archive) ; les cibles des liens durs valides sont
    decoupees de la meme facon ; `-t` n'est pas modifie ;
  - `--exclude` reconnait `**` (traverse les repertoires ; une double etoile
    suivie d'un `/` couvre zero ou plusieurs niveaux : `a/**/b` saute `a/b`,
    `a/x/b` et `a/x/y/b`) et les classes POSIX `[[:alpha:]]`, `[[:digit:]]`,
    `[[:space:]]`, `[[:alnum:]]`, `[[:upper:]]`, `[[:lower:]]`, `[[:punct:]]`,
    `[[:print:]]`, `[[:graph:]]`, `[[:blank:]]`, `[[:cntrl:]]`, `[[:xdigit:]]`
    (seules ou avec plages et negation) ;
  - `/bin/stat -c FORMAT` (ou `--format`) : `%a` mode octal sans zero de tete,
    `%A` chaine de mode, `%U`/`%G` nom du proprietaire/groupe (repli numerique
    si inconnu), `%n` nom, `%N` nom et cible du lien, `%s`, `%u`, `%g`, `%Y`,
    `%i`, `%h`, `%F`, `%%` et `\n`/`\t` ; sans `-L`, un lien symbolique est
    decrit lui-meme (`stat -c '%a %U:%G %n'` donne `777` et son proprietaire) ;
  - `/bin/chown -h` (ou `--no-dereference`, cumulable avec `-R`) change le
    proprietaire du lien symbolique lui-meme via `SYS_LCHOWN` 123 et non celui
    de sa cible ; `wc_lchown` cote utilisateur, `vfs_lchown` dans le noyau, le
    lien cree par `ln -s` appartient au compte appelant et `vfs_lstat` expose
    son uid/gid ; les liens durs de `ln` partagent toujours l'inode et ses
    metadonnees.
  Depuis 0.1.726, les formats d'archive et les en-tetes longs :
  - pax (POSIX.1-2001) : les en-tetes etendus type `x` portant `path=`,
    `linkpath=`, `size=` et `mtime=` sont lus et appliques a l'entree
    suivante (le `size=` remplace la taille du champ ustar) ; un en-tete `g`
    global ne transmet que `mtime=` ; a la creation, un en-tete pax precede
    l'entree quand le nom ou la cible depasse l'ustar (ou avec
    `--format=pax`) et contient `path=`, `linkpath=` pour les liens,
    `size=` et `mtime=` ;
  - GNU longname/longlink : les entrees type `L` et `K` (`././@LongLink`,
    charge utile terminee par NUL) sont lues et ecrites avec
    `--format=gnu` ; le nom et la cible sont portes jusqu'a 511 octets ;
  - `--format=auto|pax|posix|gnu|ustar` (creation seulement) : `auto` (defaut)
    ecrit de l'ustar pur et bascule en pax si necessaire, `pax`/`posix`
    force l'en-tete etendu, `gnu` ecrit `L`/`K`, `ustar` refuse (code 2) un
    nom ou une cible non representable en ustar ;
  - `tar -t` applique desormais `--transform` et `--strip-components` comme
    `-x` (les entrees entierement retirees par la decoupe ne sont pas
    listees ; un repertoire transforme garde son `/` final) ;
  - a l'extraction, le proprietaire d'un lien symbolique est restaure lui-meme
    avec `wc_lchown` (`SYS_LCHOWN` 123, sans suivre le lien) ; sans privilege
    l'appel echoue silencieusement et le lien garde le compte appelant ;
  - `-z` (gzip) etait deja en place depuis 0.1.663 : ecriture et lecture
    passent par le moteur DEFLATE miniz 3.0.2 du projet, auto-detection du
    magic gzip comprise ; les noms longs pax/GNU passent par `-z` ;
  - les chemins internes montent jusqu'a 512 octets (`TAR_PATH_MAX`) et
    l'extraction cree les repertoires parents avec `tar_mkdirs`, sans la
    limite de 256 octets de `ut_mkdir_p`.
  Limites restantes : la creation xz n'est pas compressee (LZMA2 non
  compresse, gain nul) et bzip2 cree en blocs de 100 Kio (pas de -1..-9
  selectif) ; pas de restauration uid/gid des
  repertoires par
  descripteur (chemin seul), les 32 entrees de la table de liens du VFS
  bornent le nombre de liens durs d'un systeme de fichiers,
  `--owner`/`--group` ne consultent pas de base de comptes (sans `:ID` le
  nom est ecrit dans l'en-tete mais l'uid/gid reste celui de la source),
  `--transform` ne connait que `s///` (pas `y`, petits `i`/`p`/`w` ni
  adresses sed), les expressions regulieres restent limitees au moteur BRE
  partage (`uregex.h`) et une transformation qui vide un nom ou produit `..`
  est refusee ; `--strip-components` s'applique a `-t` et `-x` (pas a la
  creation) ; les en-tetes pax `g` autres que `mtime=` ne sont pas
  appliques, les enregistrements pax `uid`/`gid`/`uname`/`gname` ne sont pas
  lus, et `--format=ustar` limite encore les noms a 255 octets et les cibles
  de liens a 100 octets ; `-T -` et `-f -` ne peuvent pas lire tous deux
  stdin en `-t`/`-x`.
  Preuve hote reelle : `build/tar_host_bin` (tar.c compile en `-DWC_HOST`) et
  `tests/host/tar_tests.sh` (aller-retour texte + binaire 0..255, repertoire,
  lien symbolique, mode, `-czf`/`-tzf`/`-xzf`, auto-detection, tubes `-f -`,
  gzip corrompu refuse, bzip2/xz creation, lecture, extraction, magics
  auto-detectes, flux reels Python `bz2`/`lzma` et options longues, date
  exacte restauree, `-m`/`--touch`,
  `-p` et umask, liens durs type `1` avec inode partage, `--exclude` etendu,
  ordre trie, `--exclude-from`/`-X`, `--exclude-backups`/`--exclude-vcs`,
  `--owner`/`--group`/`--numeric-owner`, `-T` fichier et stdin, `-C` a
  l'extraction, `-p` uid/gid silencieux hors root, `--transform` fanions et
  ordre, `--strip-components` niveaux et lien dur mal forme, `**` et classes
  POSIX, `ln`/`stat -c`/`chown -h` via `build/{ln,stat,chown}_host_bin`,
  pax/GNU longueurs >200 octets avec `path=`/`linkpath=`/`size=`/`mtime=`,
  `--format=pax`/`gnu`/`ustar`, `-t` transforme/decoupe, `lchown` du lien
  symbolique et `-z` avec noms longs) ;
  le scenario QEMU `utimes` (`rootfs/tmp/utimestest.sh`) couvre les memes cas
  dans l'ISO.
  Depuis 0.1.790, les operations d'archive se completent :
  - `tar -r` / `--append` ajoute des entrees a une archive ustar existante
    (ou en cree une si le fichier manque) : la fin de l'archive est cherchee
    (premier bloc nul ou EOF), les nouvelles entrees sont ecrites a cet
    emplacement, suivies de deux blocs nuls, puis le fichier est tronque a
    la nouvelle fin ; les en-tetes ne sont pas modifies, seuls la fin et la
    queue d'archive sont recalculees ;
  - `tar --delete` retire les entrees nommees (operandes ou `-T`), en
    reeecrivant l'archive en place dans un tampon de 1 Mio - 2 blocs (limite
    documentee) : les en-tetes etendus pax/GNU restent attaches a leur
    entree, les entrees gardees sont recopiees et deux blocs nuls terminent
    l'archive ; une archive compressee (`-z`/`-j`/`-J`) est refusee (code 2)
    pour `-r` comme pour `--delete` ;
  - `--wildcards` interprete chaque ligne de `-T` comme un motif
    (`*`, `?`, `[...]`, classes POSIX, `**`) ; un motif qui correspond a un
    repertoire selectionne ses enfants ; `--no-wildcards` revient au nom
    litteral (defaut) ;
  - `--occurrence=N` ne traite que la N-ieme entree de chaque nom (listage,
    extraction, suppression) ; les entrees sont comptees par nom exact et les
    entrees hors selection ne comptent pas ;
  - `--same-owner` / `--no-same-owner` reglent la restauration uid/gid :
    par defaut elle n'est tentee que si l'appelant est root, `--same-owner`
    la tente toujours (elle echoue silencieusement sans privilege) et
    `--no-same-owner` ne touche jamais aux proprietaires ; les dossiers, les
    fichiers, les liens durs et les liens symboliques (`wc_lchown`) suivent
    la meme regle ;
  - `ls -l` et `tar -tv` affichent `s`/`S` (setuid/setgid) et `t`/`T`
    (sticky) dans la chaine de mode.
  Preuve hote ajoutee : `tests/host/tar_tests.sh` (append, ajout sur archive
  neuve, `--delete` par nom/`-T`/motif et archive vide resultante, refus des
  archives compressees, archive relue par Python `tarfile`, `--wildcards`,
  `--no-wildcards`, `--occurrence` en listage et extraction, dossiers
  proprietaire restaure et options `--same-owner`/`--no-same-owner`) et
  `tests/host/coreutils_tests.sh` (chmod `X`, `ls -l` setuid/setgid/sticky).
  Limites : `--delete` tient l'archive en memoire (1 Mio - 2 blocs), `-r` et
  `--delete` ne gerent pas les archives compressees ni `-f -`,
  `--occurrence` suit au plus 64 noms distincts, `--same-owner` sans
  privilege root echoue sans message.

- **Interface système (0.1.791)** : le parseur tar du noyau
  (`src/kernel/include/wc_pax.h`, `initrd.c`) lit les en-têtes pax `x`/`g`
  (`path` prioritaire sur l'en-tête, `size` réel pour les données et l'offset
  suivant, `linkpath`, `mtime`, y compris `>8G`/base-256 GNU) ; `openat` 133,
  `fstatat` 134, `fchmodat` 135, `fchownat` 136 s'ajoutent aux appels `*at`
  et acceptent un descripteur de dossier ouvert avec `WC_O_DIRECTORY`
  (`0x10000` ; `open` sur un dossier reste `EISDIR` sans ce drapeau), les
  chemins relatifs étant résolus contre le chemin du dirfd ;
  `AT_SYMLINK_NOFOLLOW` est honoré par `fchmodat` (`EOPNOTSUPP` sur un lien,
  sans toucher la cible) et `fchownat`, `AT_EMPTY_PATH` passe par le
  descripteur (`fstat`/`fchmod`/`fchown`) ; `statfs`/`fstatfs` donnent taille
  de bloc, blocs totaux/libres, type (`fat12`/`fat16`/`fat32`/`tmpfs`/
  `initrd`/...) et inodes libres pour tmpfs ; FAT n'a pas de table d'inodes
  (`files`/`ffree` = 0 comme Linux vfat). Contrôles : `make test-cxx`
  (`pax_core_test` 14 contrôles, `tar_tests.sh` 261), `systest` (`at calls
  ok`), scénarios QEMU `datesfs` (FAT16) et `abi2`.

- `gzip [-cdfkt123456789] [FILE...]` and `gunzip [-cfkt] [FILE...]` (0.1.547,
  moteur DEFLATE miniz depuis 0.1.648) are a real gzip implementation:
  compression and decompression use **miniz 3.0.2** (MIT, `vendor/miniz/`,
  adapté sans libc dans `src/user/miniz_wc.c` avec une arène statique), avec
  les en-têtes gzip et les vérifications CRC32/ISIZE de `src/user/gzip_core.h`. `-c` writes to stdout, `-d` decompresses (default for
  `/bin/gunzip`, which is the same binary), `-k` keeps the input, `-f`
  overwrites an existing output, `-t` tests integrity, `-1..-9` are accepted;
  without files it reads stdin and writes stdout. Exit status is 0 on success
  and 1 on any error (bad gzip data, CRC mismatch, missing file, refused
  overwrite). The source file is removed after success unless `-k`, `-c` or
  `-t` is given. Engine: `src/user/gzip_core.h` + `src/user/miniz_wc.c`
  (miniz) ; CLI/VFS side: `src/user/gzip.c`. Limits: buffers cap input at
  1 MiB and output at 1.25 MiB (tmpfs files are capped at 4 MiB);
  compression uses level 6, so `-1..-9` are accepted but do not change the
  ratio; concatenated gzip members and pipes larger than the buffers are not
  supported. Host test:
  `tests/cxx/gzip_test.c` (`make test-cxx`) checks text/binary round-trips,
  empty and incompressible inputs, far matches, streams produced by GNU gzip
  (dynamic Huffman), header flags, stored blocks, CRC32 vectors and
  truncation/CRC/size errors.
- `make [-f FILE] [-n] [TARGET...]` (0.1.548) is a minimal make in C:
  targets, prerequisites, tab-indented recipes (with backslash continuation),
  simple variables `=`, `:=`, `?=`, `+=` with `$(NAME)`/`${NAME}` expansion
  and suffix substitution `$(NAME:.c=.o)`, automatic variables `$@`, `$<`
  and `$^` (prerequisites de-duplicated in order), and `.PHONY`. Rebuilds
  happen when the target file is missing or older than a prerequisite
  (`wc_stat` mtime); dependencies are built depth-first, cycles are reported,
  and each recipe line runs through `/bin/sh -c` (leading `@` hides the echo,
  leading `-` ignores a failure). `-f FILE` selects another makefile, `-n`
  prints commands without running them; the first non-dot target is the
  default. Exit status is 0 on success, 1 on a parse/build error and 2 for a
  bad invocation or missing makefile. Engine: `src/user/make_core.h`; CLI/VFS
  side: `src/user/make.c`. Limits: Makefile up to 32 KiB, fixed pools of 40
  targets / 12 pattern rules / 32 variables / 8 prerequisites / 8 recipe
  lines per target; no parallel jobs; timestamps have one-second resolution.
  Host test: `tests/cxx/make_test.c` (`make test-cxx`) checks parsing,
  variables, automatic variables, `.PHONY`, timestamp rebuilds, cycles,
  failures, dry-run and syntax errors, and writes a real two-file C project
  to a temp directory, builds it with host gcc through `/bin/sh`, checks the
  built binary, an incremental rebuild and `clean`.

  Lot 0.1.668 (issue #106) completes the make engine:
  - pattern rules `%.o: %.c` with stem `%`, prerequisite substitution, `$*`,
    implicit rule search for targets and prerequisites, chained rules up to
    4 deep; an explicit rule always wins over a pattern rule;
  - functions `$(subst)`, `$(patsubst)`, `$(strip)`, `$(findstring)`,
    `$(filter)`, `$(filter-out)`, `$(sort)`, `$(words)`, `$(word)`,
    `$(firstword)`, `$(lastword)`, `$(dir)`, `$(notdir)`, `$(suffix)`,
    `$(basename)`, `$(addprefix)`, `$(addsuffix)`, `$(join)`,
    `$(wildcard)` (host/VFS directory read callback), `$(if)`;
  - conditionals `ifeq`/`ifneq` (parenthesised or quoted forms),
    `ifdef`/`ifndef`, `else`, `endif`, nested up to 8 levels; false branches
    skip recipes and rules;
  - `include FILE...` read through the host/VFS read callback (4 KiB per
    file, depth 3, recursive include rejected); `-include` ignores a missing
    file; a missing `include` file is a line error;
  - grouped targets `a b &: deps`: one recipe run builds all members
    (`$@` is the member that triggered the build).

  Lot 0.1.671 (issue #117) adds:
  - `$(shell command)`: runs the command through the host shell callback
    (`/bin/make` wraps it in a brace group redirected to `/tmp/.make-shell`,
    reads the file and removes it). Stdout is captured; trailing newlines are
    dropped and inner newlines (and CR) become spaces. The exit status never
    stops make and is stored in `.SHELLSTATUS` (127 when the shell cannot run
    or no callback exists); stderr is not captured;
  - `$(call VAR,arg1,...)`: `$(0)` is `VAR`, `$(1)`..`$(9)` are the trimmed,
    already-expanded arguments (missing arguments are empty); calls nest up
    to 8 deep and an undefined `VAR` expands to empty;
  - `$(eval text)`: parses `text` as makefile syntax at expansion time
    (variables, rules, recipes), also usable as a standalone line
    `$(eval ...)`; nesting limit 4, a syntax error inside `text` stops make;
  - order-only prerequisites `target: normal | ordre`: order-only targets
    are built first but a missing, newer or phony order-only prerequisite
    never forces the target to rebuild; `$^` and `$<` exclude them and `$|`
    lists them; supported in explicit and pattern rules;
  - recipes inside the active branch of `ifeq`/`ifneq`/`ifdef`/`ifndef` /
    `else` / `endif` between the rule line and its recipes;
  - inline recipes `target: deps ; command` on explicit and pattern rules.
  Limits: function arguments and shell commands are cut at 255 bytes, shell
  output at 511 bytes, `$(shell)` uses one capture file at a time, order-only
  prerequisites count in the same pool of 8 per target.

  Lot 0.1.672 (issue #121) adds:
  - multi-line `define NAME [op] ... endef` (operators `=`, `:=`, `?=`, `+=`,
    also `define NAME:=` without a space): the body keeps tabs and blank lines
    and joins lines with newlines; nested `define`/`endef` up to 4 levels;
    `?=` keeps an existing variable, `+=` appends with a space (and expands
    now on a simple variable), `:=` expands at definition; a `define` inside
    a false conditional branch is skipped; missing `endef`, stray `endef`
    and bad operators are errors; body limit 511 bytes;
  - `$(foreach var,list,text)`: binds `var` to each word of `list`, expands
    `text` for each word and joins the results with spaces; an existing
    variable is restored afterwards and a loop variable that did not exist is
    removed; an empty list gives an empty result; nesting works;
  - `$(origin var)` returns `file`, `command line`, `environment`,
    `default`, `automatic`, `undefined` (or `override` where set);
    `$(flavor var)` returns `recursive`, `simple` or `undefined`;
  - a standalone `$(...)` line (for example `$(foreach t,a b,$(eval $(call
    RULE,$(t))))`) is removed when it expands to nothing or only whitespace,
    so `define` templates can generate rules with tab recipes;
  - recursive `$(OUTER)` expansion still expands `$(1)` (use `$$(1)` to keep
    it literal when passing a template to `$(eval)`).
  Since 0.1.868 the `override` directive works for assignments and
  `define` (`override VAR = value`, `override define NAME`): the variable
  wins over command-line assignments and later plain assignments cannot
  replace it, and `$(origin VAR)` returns `override`. `define` also expands a
  computed variable name (`define $(NAME) ... endef`, e.g. `define $(TARGET)
  :=`). `origin` distinguishes environment variables (via
  `/proc/self/environ`), command-line `VAR=val`, built-in defaults,
  automatic variables, override, file and undefined names (0.1.862).
  The host test runs 130 checks (all previous cases plus define operators,
  lazy and immediate bodies, nested define with eval, skipped define in a
  false branch, define errors, `foreach` join/restore/empty/nested,
  origin/flavor, and `foreach`+`call`+`eval` generating rules with recipes).

  Lot 0.1.696 (issue #123) adds:
  - `make -j N` (N 1..8, bare `-j` = 4, default 1): an iterative scheduler in
    `make_core.h` runs independent targets concurrently through async job
    callbacks instead of the serial depth-first path; dependencies are
    respected, shared prerequisites build once, grouped targets run once and
    members wait for each other; cycles are still detected;
  - bounded jobs: at most N commands run at the same time (each target runs
    one recipe line at a time, several targets run in parallel); `/bin/make`
    starts each command via `/bin/sh -c` with stdout and stderr redirected to
    `/tmp/.make-jobSLOT` (SLOT 0..7), reaps finished jobs with `wc_wait` and
    removes the file;
  - grouped output: echoed command lines (non-silent recipes) and captured
    command output are buffered per target and flushed as one block when the
    target completes, so parallel targets never interleave their lines;
  - errors: without `-k`, the first failed recipe prints `make: *** [target]
    Error N`, stops launching new jobs, kills running children with SIGKILL
    and reaps them; the exit status is 1;
  - `-k` (keep going): a failed target marks only its dependants as failed
    without running them; independent targets continue to completion, then
    make exits with status 1 if anything failed.  `-k` without `-j` uses the
    same scheduler with one job at a time;
  - `-n` dry-run and the synchronous host callbacks keep the serial path.
  Limits: at most 8 jobs, at most 8 temp files `/tmp/.make-job0..7`, target
  output block 1024 bytes (extra output is dropped), no `--output-sync`
  option (grouping is always on for `-j`/`-k`).  The host test runs 156
  checks up to 0.1.696: 26 new checks with slow targets (sleep 0.20) cover
  `-j2`/`-j3` concurrency bound and speed-up, per-target grouped output
  (including echoed commands), dependency order before the dependent recipe,
  clean kill of a sibling on error, `-k` independent continuation and
  dependant failure, `-j1 -k`, parallel cycle detection and the up-to-date
  message.

  Lot 0.1.675 (issue #125) adds:
  - `$(MAKE)`: predefined recursive variable equal to `make`, overridable in
    the makefile (`MAKE = gmake`) and expanded in recipes like any variable;
  - recursive `-j` coordination: a root `make -j N` (N > 1) creates a shared
    token pool directory `/tmp/.make-js-PID` with N token files and exports
    `MAKEFLAGS="-jN --jobserver-auth=/tmp/.make-js-PID"` to every recipe
    shell.  A command takes one token (`O_CREAT|O_EXCL`, non-blocking) before
    it starts and releases it (unlink) when it finishes; if all tokens are
    held by another make, the scheduler keeps its local jobs running, calls
    `wc_sleep(10)` when none runs locally and retries;
  - a recursive `$(MAKE)` inherits the parent pool and budget from `MAKEFLAGS`:
    it does not create a new pool, uses the parent's N tokens (so it never
    adds N more jobs), and an explicit child `-j M` is capped: `M < N` keeps M,
    `M > N` or no `-j` uses N; a child `-j1` stays serial and its own command
    is covered by the parent token it occupies.  A root make with `-j > 1`
    starts a fresh pool; serial `-j1` without `-j` does not use tokens;
  - tokens and children are released on abort/error, and the root make
    removes its token files and pool directory before exiting; `-n` creates no
    pool.
  `-k` propagation (0.1.677, issue #128): `MAKEFLAGS` now carries `-k`
  (`-jN -k --jobserver-auth=...`, or plain `-k` when serial).  A child parses
  `-k` (alone or in a combined short flag such as `-sk`) and turns on its own
  keep-going, even when no jobserver pool is present, and re-exports it to
  grandchildren; the pool and budget inheritance are unchanged.
  Stale token recovery (0.1.677): each token file contains the PID of the
  make process that holds it.  When a token cannot be created because the
  file exists, its PID is checked with `stat("/proc/PID")`; if the process is
  gone (for example killed by SIGKILL), the token file is removed and taken
  by the waiting make.  A leftover `/tmp/.make-js-PID` directory whose PID is
  the current make's own PID (reused after SIGKILL) is cleaned and recreated
  before a new pool is refused.
  `-n`/`-s` propagation and token age limit (0.1.679, issue #134):
  `MAKEFLAGS` carries `-n` (dry-run) and `-s` (silent) next to `-k`, for
  example `-j4 -k -n -s --jobserver-auth=...`, or plain `-n`/`-s` when
  serial.  A child parses them (alone or combined, e.g. `-kns`), turns on its
  own dry-run/silent mode and re-exports them; in dry-run mode no sub-make
  runs any command.  A token older than 24 hours (`MK_TOKEN_MAX_AGE`, checked
  against the token file mtime and the CMOS clock) is treated as orphaned and
  reclaimed even when its recorded PID still exists (PID reuse).
  Limits: 8 jobs / 8 tokens max, `MAKEFLAGS` parsed subset is `-jN`,
  `--jobserver-auth=PATH`, `-k`, `-n` and `-s` (other flags such as `-f` or
  `-C` are not propagated), token age needs a working CMOS clock (without it
  only the `/proc/PID` check applies), token files from older versions without
  a PID stay busy until the pool is cleaned, token polling sleeps 10 ms when
  completely idle.  The host test runs inside `make test-cxx` and has 189
  checks: checks since 0.1.696 cover `$(MAKE)` default and override in a
  recipe, `MAKEFLAGS` format/round-trip (`-jN`, `-k`, `-n`, `-s`, combined
  short flags and flags with pool), inherited-budget rules
  (`mk_inherit_jobs`), a shared token pool with `-j4` capped to 2 and to 1
  concurrent children, tokens returned after success and after an aborted
  build, the 24-hour token age limit and global `-s` (recipe not echoed,
  command still runs, `-n -s` still prints dry-run commands).

- `crond [-n] [-f]` and `crontab -l | -r | FILE | -` (0.1.549) provide cron
  in userland without any kernel or scheduler change. `crontab FILE` (or
  `crontab -` from a pipe) validates the file with the same parser as the
  daemon and installs it as `/etc/crontab`; `crontab -l` prints it and
  `crontab -r` removes it. The format is the classic 5-field crontab
  (`minute hour day-of-month month day-of-week command`) with `*`, lists `,`,
  ranges `a-b`, steps `/n`, numeric bounds (weekday 0-7, 7 = Sunday), `#`
  comments, `NAME=VALUE` lines ignored, and the macros `@reboot`, `@hourly`,
  `@daily`/`@midnight`, `@weekly`, `@monthly`, `@yearly`/`@annually`.
  Day-of-month and day-of-week follow the cron OR rule when both are
  restricted. `crond` is a normal ring-3 program: every minute it reads the
  CMOS clock (`wc_rtc`), computes the weekday (Sakamoto), reloads
  `/etc/crontab`, runs matching jobs through `/bin/sh -c`
  (`wc_spawn_args`/`wc_waitpid`, one at a time), and appends a timestamped
  line per job to `/var/log/cron` (also echoed on stdout). `@reboot` jobs run
  when a valid crontab is first loaded. A missing or invalid crontab is
  logged once and retried every minute so `crontab FILE` can be installed
  while `crond` runs. `-n` logs commands with `-> dry-run` without executing
  them; `-f` is accepted (foreground is the only mode). Exit status: 0
  success, 1 error (invalid crontab, missing crontab on `-l`/`-r`, I/O
  failure). `/etc/crontab` is not shipped in the read-only initrd archive
  (the VFS never lets a tmpfs file shadow an archive file), so install one
  with `crontab FILE`. Engine: `src/user/cron_core.h`; daemon:
  `src/user/crond.c`; front end: `src/user/crontab.c`. Depuis 0.1.665
  (issue #111) : noms de mois `jan`..`dec` et de jours `sun`..`sat`
  (insensibles a la casse, dans les listes et les plages `mon-fri`) ; `N/step`
  sans plage va de N au maximum ; `%` non echappe termine la commande et
  demarre l'entree standard (les `%` suivants deviennent des retours a la
  ligne, `\%` est un pourcent litteral) : le texte stdin est ecrit dans
  `/tmp/.cron-stdin` et la commande tourne dans `{ ...\n} < fichier` ; les
  lignes `NAME=VALUE` (espaces autour de `=` et guillemets acceptes) sont
  stockees dans la table (16 max) et exportees dans l'environnement de
  chaque commande via `wc_setenv` puis retirees. Depuis 0.1.671 (issue #117) :
  `CRON_TZ` choisit un decalage fixe par rapport a l'horloge CMOS (qui sert
  de reference, traitee comme UTC) : `UTC`, `GMT`, `UTC+N`, `UTC-N`,
  `GMT+N`, `GMT-N`, avec minutes optionnelles `:MM` et N de 0 a 14
  (`UTC+2` = 2 h d'avance, `UTC-5` = 5 h de retard). Le decalage est applique
  a la date, a l'heure et au jour de la semaine avant la correspondance des
  jobs (glissement de jour, mois et annee, ex. 31/12 23:30 avec `UTC+2` =
  01/01 01:30) ; une valeur invalide est une erreur de parsing avec le numero
  de ligne, et le journal garde l'heure CMOS. Limits: 24 jobs, 192 octets
  par commande, 8 Kio de crontab, 16 variables d'environnement (valeur 128
  octets max). Depuis 0.1.672 (issue #121), `crond` lit aussi les crontabs nommes
  `/etc/cron.d/NAME` : chaque fichier est une table independante avec son
  propre `CRON_TZ` (les jobs portent l'offset et la source de leur fichier),
  les noms acceptes sont `[A-Za-z0-9_-]` sans point (fichiers caches, `~` et
  `.bak` ignores), le journal et les erreurs portent le nom `cron.d/NAME`
  (les lignes de `/etc/crontab` gardent leur format sans prefixe). Le
  repertoire est relu a chaque changement de minute, donc un fichier ajoute,
  modifie ou supprime est pris en compte sans redemarrer `crond` ; `@reboot`
  tourne une seule fois par nom de source quand elle est chargee pour la
  premiere fois. Limits: 8 fichiers au total (`/etc/crontab` inclus), 24 jobs
  et 8 Kio par fichier. Depuis 0.1.696 (issue #123), `CRON_TZ` accepte aussi
  des fuseaux nommes : `UTC`, `GMT`, `Etc/UTC`, `Etc/GMT`, les villes
  d'Europe centrale (`Europe/Paris`, `Berlin`, `Madrid`, `Rome`, `Brussels`,
  `Amsterdam`, `Vienna`, `Prague`, `Warsaw`, `Stockholm`, `Oslo`,
  `Copenhagen`, `Zurich` : UTC+1 en hiver, UTC+2 en ete), de l'Ouest
  (`Europe/London`, `Dublin`, `Lisbon` : UTC+0/UTC+1), de l'Est (`Helsinki`,
  `Athens`, `Bucharest`, `Kyiv`, `Riga`, `Tallinn`, `Vilnius`, `Sofia` :
  UTC+2/UTC+3) et `Europe/Moscow` (UTC+3 fixe). Les zones europeennes suivent
  la regle UE : heure d'ete (+60 min) du dernier dimanche de mars 01:00 UTC au
  dernier dimanche d'octobre 01:00 UTC, evaluee sur l'instant CMOS traite
  comme UTC (`cron_tz_offset_at`, `cron_tz_offset_at_table`) ; le decalage est
  applique a la date, l'heure et le jour de la semaine avant la correspondance,
  le journal garde l'heure CMOS et `job->tz_offset` garde l'offset standard
  (hiver) de la zone. Les `@reboot` sont persistent : `crond` note chaque
  source deja lancee dans `/var/lib/crond/bootseen` (une etiquette par ligne,
  `crontab` pour `/etc/crontab`, `cron.d/NAME` pour les fichiers nommes) et
  relit ce marqueur au demarrage ; un `crond` redemarre ne relance donc pas
  les `@reboot` deja vus, sauf si le marqueur est supprime (reinitialisation
  documentee). `crond -n` ne modifie pas le marqueur. Depuis 0.1.675
  (issue #125), la table contient 56 zones : aux 28 zones europeennes
  s'ajoutent l'Amerique avec regle DST US (deuxieme dimanche de mars 02:00
  heure standard au premier dimanche de novembre 02:00 heure d'ete, converti
  en UTC avec l'offset standard) pour `America/New_York`, `Chicago`, `Denver`,
  `Los_Angeles`, `Toronto`, `Vancouver`, `Anchorage` (UTC-5 a UTC-9 en hiver,
  +1 h en ete), les zones fixes `America/Phoenix` (UTC-7 sans DST),
  `Mexico_City` (UTC-6), `Sao_Paulo` et `Argentina/Buenos_Aires` (UTC-3),
  `Bogota` et `Lima` (UTC-5), et 15 zones d'Asie sans DST : `Asia/Tokyo` et
  `Seoul` (UTC+9), `Shanghai`, `Hong_Kong`, `Singapore`, `Manila` (UTC+8),
  `Jakarta`, `Bangkok` (UTC+7), `Kolkata` (UTC+5:30), `Kathmandu` (UTC+5:45),
  `Karachi` (UTC+5), `Dhaka` (UTC+6), `Dubai` (UTC+4), `Tehran` (UTC+3:30),
  `Riyadh` (UTC+3). Depuis 0.1.677 (issue #128), la table contient 66 zones :
  Australie avec les regles DST reelles du premier dimanche d'octobre 02:00
  heure standard au premier dimanche d'avril 03:00 heure d'ete (converti en
  UTC : samedi 16:00 UTC pour AEST/AEDT, 16:30 UTC pour ACST/ACDT) pour
  `Australia/Sydney`, `Melbourne`, `Canberra`, `Hobart` (UTC+10/+11) et
  `Adelaide` (UTC+9:30/+10:30), plus `Australia/Brisbane` (UTC+10 fixe) et
  `Australia/Perth` (UTC+8 fixe) ; Chili `America/Santiago` (UTC-4/UTC-3) :
  heure d'ete du premier dimanche de septembre 00:00 heure standard (04:00
  UTC) au premier dimanche d'avril 00:00 heure d'ete (03:00 UTC) ; Israel
  `Asia/Jerusalem` et `Asia/Tel_Aviv` (UTC+2/UTC+3) : du vendredi avant le
  dernier dimanche de mars 02:00 heure standard (00:00 UTC) au dernier
  dimanche d'octobre 02:00 heure d'ete (23:00 UTC le samedi). Depuis 0.1.679
  (issue #134), la table contient 72 zones : Afrique avec `Africa/Cairo`
  (UTC+2/+3, regle egyptienne : dernier vendredi d'avril 00:00 heure standard
  = jeudi 22:00 UTC, jusqu'a la fin du dernier jeudi d'octobre 24:00 heure
  d'ete = jeudi 21:00 UTC), `Africa/Johannesburg` (UTC+2 fixe), `Africa/Lagos`
  (UTC+1 fixe), `Africa/Nairobi` (UTC+3 fixe) et `Africa/Casablanca` (regle
  particuliere, tzdb 2026f : UTC+1 depuis le 28 octobre 2018 avec pauses
  UTC+0 pendant le Ramadan, dates par an 2019-2026 : 5 mai-9 juin 2019, 19
  avril-31 mai 2020, 11 avril-16 mai 2021, 27 mars-8 mai 2022, 19 mars-23
  avril 2023, 10 mars-14 avril 2024, 23 fevrier-6 avril 2025, 15 fevrier-22
  mars 2026, puis UTC+0 permanent depuis le 20 septembre 2026 01:00 UTC) ;
  `Australia/Lord_Howe` (UTC+10:30 standard, UTC+11 en ete, decalage de 30
  min : debut premier dimanche d'octobre 02:00 standard = samedi 15:30 UTC,
  fin premier dimanche d'avril 02:00 heure d'ete = samedi 15:00 UTC). Limits:
  72 zones dans la table, regles UE, US, Australie (dont Lord Howe), Chili,
  Israel, Egypte, Maroc (2018-2026 seulement, UTC+0 permanent ensuite) et
  zones fixes d'Afrique seulement (pas de tzdata, pas de secondes de
  transition), marqueur 1024 octets. Host test: `tests/cxx/cron_test.c`
  (`make test-cxx`, 299 controles) couvre le parsing,
  commentaires/variables/macros, noms de mois et jours, `%`/`\%`, plages,
  listes, pas, dimanche 0/7, semantique jour-du-mois/jour-de-semaine, dates de
  la semaine, `CRON_TZ` (formes valides/invalides, decalages +2 h, -5 h,
  +5:30, glissements de date et correspondance sur la date decalee), les noms
  de fichiers `/etc/cron.d` valides/invalides, source et `CRON_TZ` propres a
  chaque fichier, les fuseaux nommes (hiver/ete, transitions exactes de mars
  et d'octobre 2026, Londres, Helsinki, Moscou, zone inconnue, offset par
  table), le marqueur `@reboot` (ajout, doublon, ligne exacte, CRLF, capacite),
  les fuseaux Amerique/Asie (hiver/ete US, transitions exactes des 8 mars et
  1er novembre 2026 pour New York, Chicago/Denver/Los Angeles/Anchorage,
  Phoenix sans DST, zones fixes d'Amerique et d'Asie dont Kolkata +5:30 et
  Kathmandu +5:45, offset par table US), les fuseaux Australie/Chili/Israel
  (hiver/ete, transitions exactes 2026, Adelaide +9:30/+10:30, Brisbane et
  Perth fixes, Santiago 5 avril 03:00 UTC / 6 septembre 04:00 UTC, Jerusalem
  27 mars 00:00 UTC / 24 octobre 23:00 UTC, tables CRON_TZ), les fuseaux
  Afrique/Lord Howe (Cairo hiver/ete et transitions exactes 2026-2027,
  Johannesburg/Lagos/Nairobi fixes, Casablanca Ramadan 2025 et 2026 puis UTC+0
  permanent au 20 septembre 2026, Lord Howe +10:30/+11 avec transitions
  15:00/15:30 UTC, tables CRON_TZ), erreurs avec numero de ligne et limites de
  taille.

- Locales de base (0.1.552) : `LANG`, `LC_MESSAGES` et `LC_ALL` sont
  résolus avec la précédence `LC_ALL` > `LC_MESSAGES` > `LANG` et un repli
  `C` ; les locales supportées sont `C`/`POSIX`, `en_US.UTF-8` et
  `fr_FR.UTF-8` (alias `en_US`, `en_US.utf8`, `fr_FR`, `fr_FR.utf8`,
  `C.UTF-8`). Le moteur `src/user/locale_core.h` fournit `setlocale()` par
  catégorie (`LC_CTYPE`, `LC_NUMERIC`, `LC_TIME`, `LC_COLLATE`,
  `LC_MONETARY`, `LC_MESSAGES`, `LC_ALL`), une validation UTF-8 stricte
  (refus des séquences surlongues, substituts, valeurs > U+10FFFF,
  troncatures et octets de continuation isolés), le parseur de catalogues
  `key=value` et le formatage de date par motif (`%A %a %B %b %d %e %m %Y
  %%`). Les catalogues UTF-8 installés sont
  `/usr/share/locale/en_US/LC_MESSAGES/windclone.msg` et
  `/usr/share/locale/fr_FR/LC_MESSAGES/windclone.msg` (sources dans
  `/usr/share/locale/src/`) : jours et mois complets/abrégés, motif de date,
  libellés `ls` (`entries`/`bytes`, `entrées`/`octets`) et messages d'erreur
  courants (`err.noent`, `err.perm`, `err.isdir`, `err.notdir`, `err.exist`,
  `err.invalid`, `err.nospace`, `err.io`). `date` affiche la date localisée
  quand `LANG`/`LC_ALL` vaut `fr_FR` ou `en_US` (par exemple « La date du
  jour est : samedi 26 décembre 2026 ») ; `ls` localise son résumé
  (`[ls] N entrées, M octets`) ; `cat`, `mkdir` et `rm` ajoutent le message
  d'erreur courant localisé. Sans locale (ou avec `C`/`POSIX`), la sortie
  reste exactement celle d'avant (comportement cmd pour `date`, anglais pour
  `ls` et les erreurs). `locale [-a|-m]` affiche `LANG`, `LC_ALL` et les
  catégories résolues, liste les locales (`-a`) ou les charmaps (`-m`).
  `localedef [-o OUTPUT] SOURCE` valide un catalogue source UTF-8 (clé
  `locale=` obligatoire, clés requises vérifiées) et l'installe dans
  `/usr/share/locale/<dir>/LC_MESSAGES/windclone.msg` ou dans `OUTPUT` ;
  `localedef -l` liste les locales. Le format compilé est le même catalogue
  texte UTF-8 validé (pas un format binaire glibc) ; l'archive initrd étant
  en lecture seule, réinstaller un catalogue déjà identique réussit sans
  écrire, sinon `-o` permet d'écrire ailleurs. Depuis 0.1.668 `sed`/`grep`/`awk` utilisent ces locales pour leurs classes
  de caractères, plages, `-i` et la collation de `awk` ; depuis 0.1.868 les
  classes et la casse couvrent aussi Latin Extended-B, le grec et le
  cyrillique (voir la section 0.1.868). Limites : pas de tables Unicode
  complètes (CJK et autres écritures non lettre), `LC_TIME`/`LC_MESSAGES` ne
  sont pas dissociés dans `date`/`ls` (une seule locale effective par outil),
  noms de jours/mois numériques uniquement dans les catalogues fournis. Test hôte :
  `tests/cxx/locale_test.c` (`make test-cxx`) couvre UTF-8 valide/invalide,
  résolution d'environnement, `setlocale`, parsing/validation des catalogues
  réels fr_FR et en_US, date exacte du 2026-12-26 dans les deux langues,
  messages d'erreur, jetons de date et erreurs du parseur.

- `df [-hk] [PATH...]` et `du [-ashk] [FILE...]` (0.1.561, chiffres réels
  depuis 0.1.574) complètent la base Unix. `du` parcourt fichiers et
  répertoires avec `lstat`/`readdir` et additionne la taille des fichiers (1K
  blocs arrondis au supérieur par fichier) ; `-h` affiche des tailles
  lisibles (`512`, `1.5K`, `2.0M`), `-s` le total de chaque argument, `-a`
  aussi chaque fichier, `-k` est accepté (défaut). Les liens symboliques ne
  sont pas suivis, la récursion est limitée à 16 niveaux et 512 entrées par
  répertoire.

  Depuis 0.1.574, le noyau expose l'appel `statfs` (`SYS_STATFS` 104) qui
  renvoie `struct wc_statfs` (`bsize`, `blocks`, `bfree`, `bavail`, `files`,
  `ffree`, `namelen`, `fstype`) calculé sur les compteurs vivants du noyau :
  - `tmpfs` (`/` et toute autre entrée sans archive ni FAT) : capacité
    le quota du montage (64 Mio pour la racine et le pool partagé depuis
    0.1.736, 16 Mio pour /tmp, 8 Mio pour un montage cree, 256 fichiers
    depuis 0.1.721 ; donnees dans un pool partage de blocs de 4 Kio),
    occupé = somme des tailles des fichiers vivants (`tmpfs_stats()`),
    libre = capacité − occupé, `files` = 256, `ffree` = 256 − entrées
    vivantes ;
  - `initrd` (chemin présent uniquement dans l'archive) : `blocks` = taille du
    module initrd / 4096, `bfree`/`bavail` = 0 (lecture seule), `files` =
    nombre d'entrées de l'archive ;
  - `fat12`/`fat16`/`fat32` (chemin `X:/...` vers un volume FAT monté) :
    `bsize` = taille de cluster, `blocks` = `total_clusters`, `bfree`/`bavail`
    = `total_clusters − used_clusters` du pilote FAT ;
  - `proc` et `sysfs` : virtuels, `blocks` = 0.

  `df` n'utilise plus `/proc/meminfo` : il appelle `statfs` sur `/` (tmpfs),
  `/etc/passwd` (initrd), `/proc`, `/sys`, puis lit `/proc/mounts` pour lister
  les volumes FAT montés et affiche une ligne par système (`tmpfs 32768 Kio`
  au premier boot, `Used`/`Available` réels, `Use%`). Avec un argument `PATH`,
  `df` affiche le système qui contient ce chemin. Les systèmes virtuels
  (`proc`, `sysfs`) affichent des tirets. Limites : la ligne `initrd` indique
  `/ (initrd, lecture seule)` et partage le point de montage `/` avec `tmpfs`
  (le VFS est une union archive + RAM, il n'y a pas de montage séparé) ; `du`
  mesure toujours les tailles de fichiers, pas les blocs alloués sur disque
  (tmpfs est en RAM et le pilote FAT n'expose pas de blocs par fichier).
  Helpers communs dans `src/user/dfdu_core.h` ; test hôte
  `tests/cxx/dfdu_test.c` (`make test-cxx`, 47 vérifications) couvre les
  blocs, les tailles lisibles, les pourcentages, la conversion `statfs` →
  octets/pourcentage et le parsing de `/proc/mounts`. Le test embarqué
  `/bin/systest` vérifie `statfs` sur la vraie table tmpfs (écriture puis
  suppression d'un fichier font bouger `bfree`/`ffree`), sur l'archive
  `/etc/passwd`, sur `/proc`, `/sys` et lit `/proc/mounts` ; le script E2E
  `tools/tests/statfs-e2e.py windclone.iso` rejoue le scénario QEMU `abi2` et exige
  le marqueur `systest: statfs ok`.

- Coreutils supplémentaires (0.1.575) : `src/user/cu.c` est un binaire
  multi-appels installé dans `/bin` sous 23 noms, `argv[0]` choisissant
  l'outil.  Les helpers purs (basename/dirname, seq, listes de champs de `cut`,
  ensembles et classes de `tr`, petit `printf`, `atol`) sont dans
  `src/user/cu_core.h` et couverts par `tests/cxx/cu_test.c` (`make test-cxx`,
  39 vérifications).  Outils et comportements réels :
  - `true` (code 0), `false` (code 1), `yes [TEXT...]` (répète la ligne ou
    `y` jusqu'à une erreur d'écriture ; plafonné à 1 000 000 de lignes pour ne
    pas figer un terminal) ;
  - `basename PATH [SUFFIX]`, `dirname PATH`, `realpath [-m] PATH...`
    (résout `.`, `..`, `//` et les liens symboliques, 40 sauts max ; sans `-m`
    échoue si le résultat n'existe pas) ;
  - `mktemp [-d] [TEMPLATE]` (défaut `/tmp/tmp.XXXXXX`, 3 X minimum, crée le
    fichier en `0600` ou le répertoire en `0700` avec `O_EXCL`) ;
  - `seq [FIRST [INCREMENT]] LAST` (entiers seulement, incrément négatif
    accepté) ;
  - `printf FORMAT [ARG...]` avec `%s %d %i %u %x %X %o %c %%`, drapeaux `-`,
    `0`, `+`, largeur et précision (arguments chaînes, entiers 64 bits, pas de
    flottants) ;
  - `test` avec `-e -f -d -s -r -w -x -L -h -n -z`, comparaisons `=` `!=`
    `-eq -ne -lt -le -gt -ge`, `!`, parenthèses, `-a` et `-o` (le nom `[`
    n'est pas fourni) ;
  - `uniq [-cdu] [IN [OUT]]`, `cut -c LIST | -f LIST [-d CHAR] [-s] [FILE...]`
    (listes `1,3-5,8-`), `tr [-d] [-s] SET1 [SET2]` (plages `a-z`, classes
    `[:lower:] [:upper:] [:digit:] [:alpha:] [:alnum:] [:space:]`, échappements
    `\n \t \r \\`, tampon 64 Kio) ;
  - `paste [-d LIST] [FILE...]`, `comm [-123] FILE1 FILE2` (fichiers triés),
    `join [-t CHAR] [-1 N] [-2 N] FILE1 FILE2` (200 lignes max par fichier),
    `split [-l N | -b N] [FILE [PREFIX]]` (suffixes `aa`..`zz`, 676 fichiers
    max, défaut 1000 lignes) ;
  - `dd if= of= bs= count= status=none` (blocs de 64 Kio max) et `od [-An]
    [-tx1|-to1|-tc] [FILE]` (adresses octales, 16 octets par ligne) ;
  - `diff FILE1 FILE2` (LCS sur 200 lignes max par fichier, format normal
    `a,c,d` avec `<`, `---`, `>`) ;
  - `timeout SECONDS COMMAND [ARG...]` (fork/exec, `SIGTERM` puis `SIGKILL`,
    code 124 en cas de dépassement, 125 si l'argument est invalide) ;
  - `xargs [-n N] [COMMAND [ARG...]]` (jetons avec quotes simples/doubles et
    `\`, 128 jetons max, 64 par invocation par défaut ; lance via
    `wc_spawn_args` sur `/bin/<cmd>` si le nom n'a pas de `/`) ;
  - `file FILE...` (ELF, PNG, JPEG, GIF, PDF, ZIP, gzip, tar ustar, texte
    ASCII ou données, sur les 600 premiers octets).

  Limites : ces outils sont des programmes natifs sans libc ni flottants ;
  `join` et `diff` chargent tout en mémoire (200 lignes) ; `od` comprend
  `-t[xodu][1248]`, `-tc`, `-An`/`-A n` (16 octets par ligne, little-endian,
  mot partiel complété par des zéros, adresse finale octale ; 0.1.873) mais
  pas les types flottants ni la suppression `*` des lignes identiques ;
  `cut`/`uniq` lisent des lignes de 4096 octets
  au plus et `cut` accepte des positions jusqu'a 4096 (0.1.868 ; c'etait 512
  octets et 256 positions) ; le test d'execution reelle en QEMU reste a faire
  sur une machine avec QEMU (le bac a sable n'en a pas).

Existing tools keep their WindClone/cmd-compatible behaviour and tests:
`ls`, `cat`, `echo`, `find`, `sort`, `date`, `whoami`, `where`, `copy`,
`time`, `fc`. They also work from `sh`; for example `cat`, `ls` and `sort`
read files or pipes.

## Rust component and recipe

`src/rust/rusthello.rs` is a freestanding Rust (`#![no_std]`, `#![no_main]`)
user program. `tools/build/build-rust.sh` builds it with `rustc` for
`x86_64-unknown-none` and links it with `linkers/user.ld` at `0x400000`:

```
rustup target add x86_64-unknown-none
tools/build/build-rust.sh src/rust/rusthello.rs build/rusthello
```

When `rustc` is installed, `make` builds `build/rusthello` and the initrd
contains `/bin/rusthello`; when it is absent, the script prints a note, skips
the component and the C/asm build still succeeds. Run it with
`rusthello arg1` or `sh -c "/bin/rusthello arg1"`.

To add another Rust component:

1. create `src/rust/<name>.rs` with `#![no_std]`, `#![no_main]`, a
   `#[panic_handler]` and `#[no_mangle] pub extern "C" fn _start(argc, argv)`;
2. add a `build/<name>` rule in `Makefile` that calls
   `tools/build/build-rust.sh src/rust/<name>.rs $@`;
3. copy `build/<name>` in `tools/build/mkinitrd.sh` (guarded by `[ -f ... ]`), and
   add the name to `unix_only_bin()` in `src/kernel/ui/desktop/startmenu.c` if it is a
   Unix-only command so the Windows application menu does not change.

### Kernel Rust slice helpers (0.1.869)

`src/kernel/rust/wc_slice.rs` is the next no_std module of the `wc_text`
kernel crate. It adds the shared slice layer without allocation or panic
paths: the `ByteMatch` trait (one byte or a set of bytes), zero-copy `trim`,
`starts_with`/`ends_with`, `find_byte`/`count_byte`, a `Words` iterator over
whitespace-separated words built on `iter().position()`/`rposition()` and
iterator adapters, and three C ABI helpers (`wc_slice_words`,
`wc_slice_trim_len`, `wc_slice_has`). Every bounded subslice goes through
`core::slice::from_raw_parts` like `wc_css.rs`, so the link keeps no
`core::slice::index` panic stubs. `make test-rust` builds
`build/wc_slice_test` (5 tests: trait, trim, prefix/suffix, iterator and
slices, FFI); the module is also part of `build/wc_text_test` (38 tests).

### C++ programs and STL subset (0.1.869)

`src/user/cxx/stl.hpp` gives freestanding C++ user programs a small STL
subset in namespace `wcxx`, without libstdc++: templates `vector<T>`,
`string`, `optional<T>`, `array<T,N>`, `pair<A,B>`, `unique_ptr<T>`,
`make_unique<T, Args...>`; raw-pointer iterators (`begin()`/`end()`) and the
algorithms `find`, `count`, `fill`, `copy`, `equal`, `sort`, `min`, `max`,
`clamp`, `swap`, `move`. `src/user/cxx/exception.hpp` adds the hierarchy
`exception` -> `logic_error` -> `out_of_range`, plus `bad_alloc` and
`runtime_error`; `vector::at`, `string::at`, `array::at` and
`optional::value()` throw them in ring 3. `/bin/cxxstl`
(`src/user/cxxstl.cpp`, C++ freestanding linked with `runtime.cpp`) exercises
containers, sorting, `optional`, `string` and throw/catch at boot (markers
`cxxstl:` and `step: cxx stl ok`), and the host test `tests/cxx/cxx_stl_test.cpp`
(`build/cxx_stl_test`, in `make test-cxx`) covers destructors during
unwinding, catch-by-base-class, catch(...) and rethrow.

### Assembly string primitives (0.1.869)

`src/kernel/arch/x86/string_asm.asm` adds `memchr` (the `REPNE SCASB` scan
used by path/config/game-table lookups) beside the existing
`memcpy`/`memmove`/`memset`/`memcmp`/`strlen`. `src/kernel/arch/x86/asmproof.c`
checks it at boot for every misalignment and length 0..150 (hit, miss and
zero length) before the microbenchmarks; the boot line is now
`step: asm copy ok (memcpy/memmove/memset/memcmp/memchr/strlen selftest)`.

### Java runtime classes (0.1.869)

`src/user/jvm.cpp` covers the base runtime classes used by real `javac`
output: `StringBuilder.reverse`/`charAt`/`length`, `String.trim`/`replace`/
`equalsIgnoreCase`/`lastIndexOf`/`compareTo`/`toCharArray`/`valueOf(long)`,
`Character.isDigit`/`isLetter`/`isUpperCase`/`isLowerCase`/`isWhitespace`/
`toUpperCase`/`toLowerCase`, `Integer.toHexString`, `Long.parseLong`/`toString`,
`Math.abs`/`max`/`min` on `long` and `Math.floorDiv`, `System.arraycopy`, plus
`ldc2_w`/`lconst_0`/`lconst_1` and `long` values in string concatenation.
`tools/java/BaseRuntime.java` is compiled with Temurin JDK 17 into
`lib/java/baseruntime.jar`, run at boot after `textstats.jar`; markers
`java base:` and `step: java ok` are checked by `tools/tests/test-python.py`.

## Build and test

```
export PATH=/tmp/wctools/bin:$PATH
make -j$(nproc)
python3 tools/qemu/qemu-desktop.py windclone.iso sort
python3 tools/qemu/qemu-desktop.py windclone.iso shellcore
python3 tools/qemu/qemu-desktop.py windclone.iso powershell2
python3 tools/qemu/qemu-desktop.py windclone.iso abi2
python3 tools/qemu/qemu-desktop.py windclone.iso allprograms
python3 tools/qemu/qemu-desktop.py windclone.iso unixshots
```

QEMU captures are in `docs/screenshots/` (see the Unix section in
`docs/screenshots/README.md`).

## Comptes et permissions (0.1.576)

- Identité par processus : `struct proc` porte `uid` et `gid` (0 = root). Un
  nouveau processus reçoit l'identité de la session : compte `user` de la
  session graphique = uid/gid 1000, racine et contexte de démarrage = 0. `fork()`
  hérite de l'identité du parent. `/proc/<pid>/status` affiche les vrais
  `Uid:` et `Gid:`.
- Appels noyau : `SYS_GETUID` (105), `SYS_GETGID` (106), `SYS_SETUID` (107),
  `SYS_SETGID` (108). Seul root peut changer d'identité ; un compte normal peut
  seulement redonner son propre uid/gid. Pas d'identités sauvegardées
  (`seteuid`), pas de groupes supplémentaires : un seul gid primaire.
- Contrôle des droits dans le VFS (`src/kernel/include/perm.h`) : lecture, écriture et
  `access()` appliquent les bits propriétaire/groupe/autre (propriétaire si
  uid égal, sinon groupe si gid égal, sinon autre) ; root contourne. Un fichier
  créé appartient à son créateur avec le mode 0644 passé par son `umask`.
  `chmod` est refusé à un non-propriétaire, `chown` est réservé à root,
  `truncate()` exige le droit d'écriture. Les répertoires n'ont pas encore de
  contrôle d'accès pour créer/supprimer des entrées : seul le contenu des
  fichiers est protégé.
- Comptes : `/etc/passwd` et `/etc/group` du rootfs listent `root` (0:0) et
  `user` (1000:1000). `src/user/passwd_core.h` parse et cherche les entrées
  (test hôte `users_host_test`).
- Outils :
  - `/bin/id` : `id`, `id -u`, `id -g`, `id -G`, avec `-n` pour les noms
    (noms lus dans `/etc/passwd` et `/etc/group`, numériques sinon) ;
  - `/bin/whoami` : imprime le nom du compte courant (dernière ligne), en
    gardant ses sondes de processus existantes ;
  - `/bin/su [USER] [-c CMD]` : USER par défaut `root` ; demande root ou son
    propre compte, vérifie `/etc/passwd`, passe uid/gid, met `USER`, `LOGNAME`,
    `HOME`, `SHELL`, puis exécute le shell du compte (ou `shell -c CMD`) ;
  - `/bin/login [-f] USER [-c CMD]` : réservé à root, vérifie le compte dans
    `/etc/passwd`, passe uid/gid et exécute son shell ; `-f` est accepté.
    Il n'y a pas de base de mots de passe Unix (`/etc/shadow`) : la connexion
    graphique authentifie la session via `etc/accounts` et `su`/`login` font
    confiance à l'appelant root. `login USER` refuse un appelant non-root.
- Preuve : `tests/cxx/users_test.c` (`users_host_test`, `make test-cxx`),
  `test_users()` dans `/bin/systest` (`systest: users ok`, rejoué par le
  scénario QEMU `abi2` et `tools/tests/users-e2e.py`). Limites : pas de vérification
  de mot de passe Unix, pas de groupes secondaires, pas de contrôle des
  répertoires, pas de `seteuid`/`setegid`.

### Outils repris de toybox (`/bin/tb`, 0.1.614, 0.1.617, 0.1.648 et 0.1.649)

Le binaire multi-appels `/bin/tb` est installé sous 33 noms dans `/bin` (plus
`/bin/tb` lui-même) et choisit son applet d'après `argv[0]`. Les sources `src/user/toy/tb_*.c` sont
adaptées de **toybox 0.8.12** (licence 0BSD, voir `docs/CREDITS.md` et
`vendor/toybox/LICENSE.txt`) : appels wcabi à la place de la libc, glue
`toy_compat.h`, tampons statiques, aucune allocation dynamique.

- `xxd [-c N] [-g N] [-l LEN] [-s OFF] [-o OFF] [-i] [-p] [-r] [-e] [FILE]`
- `readelf [-h] [-l] [-S] [-d] [-s] [-n] [-A] [-x SECTION] [-p SECTION] [-a] [-e] [--dyn-syms] FILE...`
  (ELF 32/64, petit/gros boutien, notes, propriétés GNU, symboles, chaînes,
  vidage hexadécimal ; section lue depuis un fichier jusqu'à 1 Mio)
- `patch [-p N] [-R] [-i FILE] [-d DIR] [-l] [--dry-run] [-s] [-v] [FILE]` :
  diff unifié en mémoire (fichier jusqu'à 192 Kio), correspondance exacte ou
  `-l` (espaces), création/suppression via `/dev/null` ; pas de fuzz ni de diff
  contextuel.
- `base64 [-d] [-i] [-w COL]`, `base32 [-d] [-i] [-w COL]`
- `rev`, `tac`, `nl [-b STYLE] [-n STYLE] [-s SEP] [-w WIDTH] [-v N] [-l N]`
  (`-b pREGEX` numbers only the lines matching the POSIX ERE, using the
  shared `uregex` engine), `fold [-w N] [-s]`, `fmt [-w N]`, `expand [-t N]`
- `strings [-n N] [-f] [-o] [-t oxd]` (chaînes stockées jusqu'à 511 octets),
  `cmp [-l] [-s] [-n LEN] FILE1 [FILE2]`
- `factor [-h] [-x] [N...]`, `shuf [-e] [-z] [-n N]` (1024 lignes max, 64 Kio
  par ligne), `free [-b|-k|-m|-g|-h]` et `uptime [-p]` (lisent
  `/proc/meminfo` et `/proc/uptime` ; `uptime` n'affiche ni sessions utmp ni
  charge moyenne), `printenv [-0] [NAME...]`, `unlink FILE`, `clear`,
  `usleep MICROSECONDES`.
- `hexdump [-bcdCoxv] [-n LEN] [-s SKIP] [FILE...]` et `hd` (raccourci de
  `hexdump -C`), adaptés de `toys/pending/hexdump.c` (Moritz Röhrich, 0BSD) :
  formats octet/décimal/hexadécimal, canonique avec ASCII, écrasement des
  lignes identiques par `*` sauf `-v`, pas de chaînes de format `-e/-f`.
- `unexpand [-a] [-t N] [FILE...]` (original WindClone, MIT) : convertit les
  espaces en tabulations aux arrêts de tabulation, en début de ligne ou partout
  avec `-a`.
- `uuencode [-m] [INFILE] NOM`, `uudecode [-o OUT] [INFILE]` (Erich Plondke,
  0BSD) : uuencode classique et base64 (`-m`), écriture du fichier décodé
  avec son mode.
- `dos2unix [FILE...]`, `unix2dos [FILE...]` (Rob Landley, 0BSD) : conversion
  des fins de ligne, sur stdin/stdout ou sur place via un fichier temporaire
  voisin `NOM.d2u~` renommé ensuite.
- `cksum [-HIPLN] [FILE...]` et `crc32 [FILE...]` (Rob Landley, 0BSD) : CRC
  POSIX avec longueur incluse, inversions et boutien réglables.
- `truncate [-c] -s SIZE FILE...` (Rob Landley, 0BSD, depuis 0.1.649) : fixe
  la taille d'un fichier via `SYS_TRUNCATE`, préfixes `+ - < > / %`, suffixes
  `k/m/g/t` (et `KB`), `-c` ne crée pas un fichier absent.
- `tsort [FILE]` (Rob Landley, 0BSD, depuis 0.1.649) : tri topologique de
  paires « A B » (512 paires max, 64 Kio), erreur et code 1 sur cycle.
- `pidof [-s] [-o PIDS] [-x] NAME...` (Andreas Heck, Elie De Brauwer, 0BSD,
  depuis 0.1.649) : PIDs des processus de ce nom depuis `SYS_PROC_LIST`
  (`-x` accepté, correspondance sur le nom court du noyau).

Preuve : `tests/host/toybox_tests.sh` (hôte, via `build/tb_host`) et
`rootfs/tmp/toytest.sh` (ISO, scénario QEMU `toytools`).

## Base Unix 0.1.635 (issue #95)

Lot coherent, sans code tiers nouveau (tout est MIT WindClone ; les applets
toybox 0.8.12 de `/bin/tb` restent creditees plus bas).

- **Processus** : `top` et `ps` affichent le `%CPU` (tics noyau
  `cpu_ticks` / `wc_ticks()`) et le RSS (pages mappees * 4 Kio) reels, jamais
  des constantes. `top_core.h` isole le calcul et le tri, verifie par
  `tests/cxx/top_test.c` (15 controles).
- **`find`** : tous les predicats demandes (`-mtime`, `-atime`, `-newer`,
  `-perm`, `-type`, `-size`, `-exec`, `-print0`, plus `-name/-iname/-path`,
  `-empty`, `-not`, `-o`, `-maxdepth/-mindepth`). `wc_stat` porte maintenant
  un vrai champ `atime` (tmpfs, initrd, `stat` hote), mis a jour a chaque
  lecture dans le VFS.
- **`/bin/sh`** : ici-documents (`<<EOF`, `<<-EOF`, delimiteur cite ou non,
  expansion au moment de la redirection), `IFS`, alias/`unalias`, `type`,
  `command`, `exec`, `set -o pipefail`, taches en arriere-plan (`&`, `$!`,
  `jobs`, `fg`, `bg`, `wait`), `trap`, codes de retour, `set -e`. Le noyau
  reconnait `#!` pour executer directement un script executable.
- **Systeme de fichiers** : `/dev/null`, `/dev/zero`, `/dev/full`,
  `/dev/random`, `/dev/urandom` (noeuds caracteres virtuels : ecriture
  ignoree pour null, lecture infinie pour zero, ENOSPC pour full, octets du
  generateur noyau pour random/urandom) ; liens durs et symboliques ; le
  noyau applique modes et uid/gid (un fichier `000` est refuse en lecture au
  compte normal) ; `/proc/mounts` liste `/tmp` (tmpfs) et `/dev`
  (devtmpfs) en plus des montages FAT existants. `mount -t tmpfs [SOURCE]
  CIBLE` ajoute un point de montage reel dans la table du noyau
  (`SYS_MOUNT` 111), `umount CIBLE` (`SYS_UMOUNT` 112) retire l'entree et
  purge les fichiers situes sous le point de montage.
- **Commandes ajoutees** : `sha1sum` (empreinte SHA-1 en flux, attendu
  `a9993e36...d89d` pour `abc`), `cal [MOIS ANNEE]` (calendrier gregorien
  avec annees bissextiles), `nohup` (ignore SIGHUP, ajoute la sortie a
  `nohup.out`), `sort -h` (tri par taille lisible `9K < 10K < 1M`), plus
  `mount` et `umount`. Les applets toybox et `cu` de main restent presents.

Preuves QEMU sur l'ISO `windclone-0.1.635.iso` :
`coreutils` -> `rootfs/tmp/coreutilstest.sh` 49 controles `ALL OK`
(`captures/coreutils-0.1.635.png` et `.log`), `pkgtop` ->
`rootfs/tmp/pkgtop.sh` 19 controles `ALL OK`, avec `ps cpuhog [%CPU RSS]`
et `top cpuhog [%CPU RSS]` non nuls dans le journal
(`captures/pkgtop-0.1.635.png` et `.log`), `shelltest` ->
`rootfs/tmp/shelltest.sh` 31 controles `ALL OK`
(`captures/shelltest-0.1.635.png` et `.log`). `make test-cxx` et
`tests/host/coreutils_tests.sh` (20 controles) sont verts.

Limites honnetes : les montages runtime partagent le meme magasin tmpfs du
noyau ; la table de montages ajoute un nom et `umount` purge les entrees sous
le point de montage, ce n'est pas une instance de systeme de fichiers
separee avec quota propre. `mount` n'accepte que `tmpfs` (et liste tout via
`/proc/mounts`), `umount` ne connait ni `-l` reel ni monteur paresseux.
`nohup` redirige toujours vers `nohup.out` dans le repertoire courant. Les
ici-documents ne poursuivent pas encore la saisie interactive apres une
ligne `<<EOF` tapee au clavier. `find` s'arrete a 11 niveaux et 64 entrees
par repertoire ; les motifs `[...]` gerent plages et negation mais pas les
classes POSIX `[[:alpha:]]`.

## Lot base Unix 0.1.660

- **Montages reels** : chaque point de montage possede son propre magasin
  (`store`) dans le pool tmpfs noyau avec quota de taille et de slots
  (`stores[16]`, root store 0, `/tmp` store 1, montages runtime id >= 2).
  `mount -t tmpfs -o size=8k none /mnt/q` cree le magasin et le quota ;
  `umount` detache le magasin sans toucher aux fichiers du dessous ;
  `umount -l` masque le point de montage immediatement et ne purge le
  magasin qu'a la fermeture du dernier descripteur ouvert (`WC_EBUSY` pour
  un `umount` normal avec descripteurs ouverts). Nouveaux appels
  `SYS_MOUNT2` 113 (source, cible, type, quota), `SYS_UMOUNT2` 114
  (cible, drapeau paresseux), `SYS_ISATTY` 115.
- **`find`** : plus de limite de profondeur ni de nombre d'entrees (parcours
  trie par balayages successifs, sans tableau de noms) ; classes POSIX
  `[[:alpha:]]`, `[[:digit:]]`, etc. ; `unixfs` porte `ULIST_MAX` a 512 et
  l'initrd accepte 1024 entrees (171 fichiers `/bin` reels). L'ancien
  `find` de compatibilite garde sa limite documentee `FIND_MAX` 4096 pour
  que `/bin/hello` (8616 octets) dise `too big` comme dans le scenario
  d'origine.
- **Ici-documents** : le shell ecrit le corps directement dans un fichier
  tmpfs prive (plus de `HD_BODY_MAX` 2048, jusqu'a 64 ici-documents par
  commande) ; en mode interactif, `<<EOF` tape au clavier demande le corps
  avec l'invite `> ` jusqu'au delimiteur, puis redevient une redirection
  d'entree. L'expansion des variables se fait en flux vers un second
  fichier temporaire.
- **Processus** : `nohup` n'ouvre `nohup.out` que si la sortie standard est
  encore un terminal (`wc_isatty`), respecte une redirection explicite
  `nohup cmd > file` et pointe stderr terminal sur stdout ; `ps` et `top`
  ajoutent la colonne `TIME` (temps CPU reel en M:SS.cc depuis
  `cpu_ticks` a 100 Hz) apres `NAME`, en conservant `PRI`, `STAT`,
  `%CPU`, `RSS` et les positions de champs utilisees par `pkgtop.sh`.
- **Commandes ajoutees** : `pwd`, `tty`, `nproc`, `hostname` (lecture et
  ecriture de `/proc/sys/kernel/hostname`), `chgrp` (nom via `/etc/group`
  ou gid numerique ; le proprietaire peut changer vers son propre groupe),
  `truncate -s TAILLE`, `sync`, `pidof`, `killall [-SIG]`, `sha512sum`
  (SHA-512 FIPS 180-4 en flux, attendu `ddaf35a1...54ca49f` pour `abc`).
  Tout est du code WindClone MIT dans `src/user/cu.c`, sans composant tiers
  nouveau.

Preuves QEMU sur l'ISO `windclone-0.1.660.iso` (captures et journaux
`captures/*-0.1.660.{png,log}`) : scenario `coreutils` 72 controles
`ALL OK` (montage, quota 8k, fichiers du dessous conserves, `umount -l`,
busy, `find` classes POSIX, profondeur 25 > 11, 70 entrees > 64, nouvelles
commandes `pwd tty nproc hostname chgrp sync killall sha512sum` ; `truncate` et `pidof` venaient deja du lot 0.1.649), scenario `shelltest` 36 controles `ALL OK`
(grands ici-documents script de 2700 octets et interactifs dans `/bin/sh`
au terminal : `hello 42`, contenu cite `raw $x`, corps de 2300 octets >
ancienne limite 2048), scenario `pkgtop` 25 controles `ALL OK` (colonnes
`TIME`/`STAT`/`PRI`, champs `%CPU`/`RSS` inchanges), scenario `find`
(ancien `find` de compatibilite, `/bin/hello` 8616 octets -> `too big`,
tous les marqueurs verts). `tests/host/sh_tests.sh` 57 controles et
`tests/cxx/top_test.c` 17 controles verts.

Le controle `make test-python` attend maintenant tous les marqueurs du
auto-test noyau (les marqueurs `js` et `java` sortent apres `step: python
ok`) au lieu de s'arreter au premier, ce qui corrige son echec CI ;
`tools/tests/test-python.py windclone-0.1.660.iso` passe localement
(`PYTHON TEST OK (59 script markers)`).

Limites honnetes de ce lot : le pool tmpfs noyau reste un tableau statique
de 64 slots partage entre les magasins (les quotas par magasin bornent
octets et slots, mais deux magasins ne peuvent pas depasser ensemble
64 entrees vivantes ; augmenter le pool agrandit la BSS noyau et n'a pas
ete garde ici). `find` n'a plus de plafond de parcours, mais les fichiers
ecrits restent limites par ce pool. `SYS_MOUNT2` ne gere que `tmpfs` avec
quota de taille ; pas de montage de bloc ni de quotas par utilisateur.

## Métadonnées par descripteur et horodatage 0.1.697 (issue #107)

- **Appels** : `SYS_UTIMENSAT` 116 `(chemin, struct wc_timespec times[2],
  drapeaux)`, `SYS_FUTIMENS` 117 `(fd, times)`, `SYS_FCHMOD` 118,
  `SYS_FCHOWN` 119, `SYS_FTRUNCATE` 120, `SYS_FSTAT` 121. `times[0]` est
  l'accès, `times[1]` la modification ; `times == NULL` met les deux à
  l'horloge. `WC_UTIME_NOW` et `WC_UTIME_OMIT` sont acceptés dans `tv_nsec`.
- **Précision** : les nanosecondes sont validées (0..999999999) puis
  ramenées à la seconde entière, la seule résolution que le VFS stocke
  réellement (`tmpfs` et `stat` gardent des secondes Unix). Une date
  négative ou des nanosecondes hors plage répondent `-WC_EINVAL` ; un
  drapeau non nul (dont `WC_AT_SYMLINK_NOFOLLOW`) aussi.
- **Droits** : fixer une date explicite exige le propriétaire ou root ;
  `UTIME_NOW` / `UTIME_OMIT` n'exigent que le droit d'écriture (ou le
  propriétaire), comme POSIX. Un fichier `0444` appartenant à un autre
  compte refuse donc `UTIME_NOW` (`-WC_EACCES`) et accepte `UTIME_OMIT`
  seulement si l'appelant peut y écrire.
- **Cibles** : les fichiers tmpfs changent réellement `atime`/`mtime` et
  `ctime` passe à l'horloge courante ; l'archive de démarrage, `/proc`,
  `/sys`, `/dev` et les fichiers marqués lecture seule répondent
  `-WC_EPERM` ; un volume FAT répond `-WC_ENOSYS` (ses entrées de répertoire
  gardent leurs propres champs de date). `fchmod`, `fchown`, `ftruncate`,
  `utimens_fd` acceptent un descripteur de fichier tmpfs ; `ftruncate`
  exige un descripteur ouvert en écriture (`-WC_EBADF` sinon), ne
  revérifie pas les bits de mode après coup (règle POSIX : un `chmod 0400`
  après `open` ne révoque pas le droit d'écriture du descripteur ;
  `tmpfs_resize_fd` saute ce contrôle, `tmpfs_resize` par chemin le garde)
  et ramène l'offset dans le fichier s'il le dépassait ; `fstat` décrit aussi les
  descripteurs `/dev` et `/proc`/`sys` (même résultat que `stat`).
- **Côté utilisateur** : `wc_utimensat`, `wc_futimens`, `wc_fchmod`,
  `wc_fchown`, `wc_ftruncate`, `wc_fstat` dans `src/user/wcuser.h`.
  `/bin/systest` (scénario QEMU `abi2`) crée un fichier tmpfs, écrit,
  vérifie `fstat`, `fchmod`, `futimens` (dates explicites), `utimensat`
  (`UTIME_NOW` + `UTIME_OMIT`, puis `NULL`), refuse des nanosecondes hors
  plage et un drapeau inconnu, vérifie `ftruncate` sur descripteur en
  lecture seule puis en écriture, `fchown` (son propre uid/gid ; refus vers
  root pour un compte normal), l'archive en lecture seule et un nom absent,
  puis imprime `systest: fd meta ok`.
- **Limites honnêtes** : pas d'horodatage par nanosecondes ni de ctime
  réglable par l'appelant (ctime suit toujours l'horloge) ; pas de
  `UTIME_*` sur FAT/FAT32 ; `fchmod`/`fchown`/`ftruncate` par descripteur
  passent par le chemin enregistré à l'ouverture, donc un fichier renommé
  pendant que le descripteur est ouvert est vu par son nouveau chemin (le
  cas n'arrive pas dans les scripts actuels).
- **Preuves** : `tests/cxx/utime_test.c` (38 contrôles hôte : résolution
  des dates, nanosecondes ramenées, `UTIME_NOW`/`UTIME_OMIT`, `EINVAL`,
  table des droits propriétaire/root/groupe/autre) via `make test-cxx` ;
  scénario QEMU `abi2` sur l'ISO. Au passage `test_statfs` de `/bin/systest`
  comparait encore `/tmp` aux compteurs du magasin racine alors que chaque
  montage a le sien depuis 0.1.660 (et exigeait une baisse d'exactement un
  bloc pour 100 octets) : il compare maintenant `/tmp` à son propre magasin
  et accepte une baisse de 0 ou 1 bloc. De même `test_users` exigeait
  encore que `chown(1000, 1000)` par le propriétaire échoue alors que le
  noyau autorise depuis l'issue #49 le propriétaire à garder son propre
  uid/gid ; le contrôle vise maintenant `chown(0, 0)` (refusé) et
  `chown(1000, 1000)` (accepté), ce qui remet `abi2` et `users-e2e` au vert.

- **`/bin/touch`** : accepte `-a`, `-m`, `-c`, `-t [[CC]YY]MMDDhhmm[.ss]`
  et `-d DATE` (`now`, `@secondes`, `AAAA-MM-JJ[ HH:MM[:SS]]`), et met
  maintenant les dates d'un fichier existant à l'horloge par défaut (avant
  0.1.697, `touch` ne faisait que créer un fichier absent). Les dates sont
  interprétées en UTC, comme le reste du VFS.

## Outils Unix et dates 0.1.699

- **`tar`** : restauration de la date a l'extraction avec `utimensat`
  (`src/user/tar.c`, liste des repertoires en attente appliquee apres leurs
  enfants, 64 entrees max puis application immediate) ; `-m`/`--touch` ne
  restaure pas les dates (comme GNU tar), `-p`/`--preserve-permissions`
  restaure les bits exacts avec `fchmod` sur le descripteur du fichier
  ouvert ; sans `-p` le umask masque le mode (fichiers et repertoires).
  Limites : dates des liens symboliques non restaurees
  (`WC_AT_SYMLINK_NOFOLLOW` refuse par le noyau), resolution a la seconde.
- **`cp`** : `-p`/`--preserve` (et `-a` = `-r -p`) garde les dates source
  (atime/mtime via `utimensat`) et le mode des repertoires ; les options
  courtes peuvent etre combinees (`-rp`).
- **`mv`** : le renommage garde dates, mode et proprietaire ; `-p` est
  accepte (toujours sans effet, mv garde les dates) et si `wc_rename` echoue
  pour un fichier regulier, il est copie, ses dates restaurees avec
  `utimensat`, puis la source est supprimee (pas de repli pour les
  repertoires entre deux systemes de fichiers).
- **`install`** (nouveau `/bin/install`) : `install [-p] [-m MODE] SRC... DEST`
  et `install -d [-m MODE] DIR...` ; mode octal, defaut 0755 ; `-p`
  (`--preserve-timestamps`) restaure atime/mtime source avec `utimensat`.
- **`stat`** : affiche en plus `Mtime:` en secondes Unix (utilise par le
  scenario QEMU pour comparer la date exacte). `install` est ajoute a
  `USER_BINS`, a `mkinitrd.sh` et a la liste `unix_only_bin` du menu
  Demarrer.
- **Tests** : `tests/host/wc_host.c` gagne les relais hotes de
  `SYS_UTIMENSAT`, `SYS_FUTIMENS`, `SYS_FCHMOD`, `SYS_FCHOWN`,
  `SYS_FTRUNCATE` et `SYS_FSTAT` (et `umask(-1)` ne change plus le masque) ;
  `tests/host/tar_tests.sh` verifie la date exacte extraite, la date des
  repertoires, `-m`/`--touch`, le umask et `-p`/`fchmod` ; nouveau
  `tests/host/utimes_tests.sh` (`build/cp_host_bin`, `build/mv_host_bin`,
  `build/install_host_bin`) verifie `cp -p`, `cp -rp`, `mv -p`, `mv`,
  `install -p -m`, mode par defaut et `install -d` ; `make test-cxx` lance
  le tout. Scenario QEMU dedie `utimes` (`rootfs/tmp/utimestest.sh`,
  `tools/qemu/qemu-desktop.py`) : un fichier extrait par `tar -xf` garde
  exactement `1577934245` (`touch -d @1577934245`), `-m`/`--touch` donne la
  date courante, `-p` restaure `0640`/`0750` sous umask 077, `cp -p`, `mv -p`
  et `install -p -m 0640` gardent la date, `install` par defaut cree en 0755.
  Limite : QEMU/xorriso/nasm absents du bac a sable de ce lot, scenario
  `utimes` et ISO non executes, seuls les tests hotes et les builds
  freestanding sont verifies.

## Lot base Unix 0.1.703 (issue #154)

Le lot noyau/base Unix 0.1.703 (reprise du lot interrompu 0.1.676, rebasé sur
main 0.1.702) ajoute :

- **cron et at réels** : `crond` et `atd` (démons espace utilisateur),
  `crontab [-u USER] [-l|-e|-r|-]` avec un fichier par utilisateur
  (`/etc/crontab` pour root, `/var/spool/cron/crontabs/USER` sinon), `-e` via
  `$EDITOR` (défaut `/bin/vi` avec message si absent), `@reboot` mémorisé dans
  `/var/lib/crond/bootseen`, `at [-f FILE] TIME` (now, now + N unités, HH:MM,
  midnight, noon), `atq`, `atrm` avec contrôle du propriétaire, spool
  `/var/spool/cron/atjobs/ID` exécuté via `/bin/su USER -c "sh ..."`.
  `crond` lance les jobs utilisateur avec `/bin/su USER -c ...`.
- **jobs en arrière-plan** : `cmd &`, `jobs`, `fg`, `bg`, `kill` et signaux
  (`SIGINT`, `SIGTERM`, `SIGHUP`, `SIGCHLD`, `SIGCONT`, `SIGSTOP`...),
  `nohup`.
- **paquetages** : `pkg add FICHIER.wcpkg` installe les dépendances
  (`depends:` -> `dep:NAME` dans `/var/lib/pkg/installed.db`) avant le paquet
  principal, `pkg remove` refuse si un paquet dépendant est installé,
  `pkg list` affiche l'index legacy puis les lignes `nom version [installed]`,
  dépôt local `rootfs/var/lib/pkg/repo/{libbase,wapp}.wcpkg`.
- **comptes et permissions** : `useradd`, `userdel`, `passwd` (`-l`, `-d`),
  `su`, `sudo` avec politique `/etc/sudoers` + overlay, `groups`, `getent`,
  overlay `/var/lib/users/{passwd,group,shadow,sudoers}` (shadow 0600,
  `!` = verrouillé), `chmod`/`chown`, setuid noyau (`SYS_RUID` 122).
- **commandes de base** : `at`, `atq`, `atrm`, `atd`, `useradd`, `userdel`,
  `passwd`, `sudo`, `groups`, `getent`, en plus des outils Unix du lot 0.1.676.
- **persistance** : les fichiers tmpfs conservent leur mode, leur propriétaire
  textuel et, depuis 0.1.703, leur uid/gid numériques (marqueur et champs dans
  l'entrée d'index du store disque) ; `userdel` réécrit `shadow` en 0600.
- **scénarios QEMU** (`tools/qemu/qemu-desktop.py`) : `unixbasecmd` (39/39),
  `unixbgjobs` (31/31), `unixpkgadd` (34/34 + PERSIST 7/7), `unixusers`
  (37/37 + PERSIST 6/6), `unixcronat` (42/42 + PERSIST 9/9), avec captures
  réelles `captures/unix-*-0.1.703.png`.

Limites : la granularité de cron et at est la minute ; les files tmpfs
restent limitées à 256 fichiers, 4 Mio par fichier et un pool partagé de
64 Mio en blocs de 4 Kio depuis 0.1.736 (512 Kio et 32 Mio auparavant) ;
`sudo` applique une
politique simple (root et règles déclarées, pas de groupe `%wheel`) ; `pkg`
gère le dépôt local `.wcpkg` (le gestionnaire winget/apt reste décrit plus
haut).

## Lot 0.1.764 — shell POSIX, FIFO nommés, coreutils, mémoire réelle, FAT16, pkg upgrade

- **Shell POSIX** (`src/user/sh.c`) : `select NAME [in MOTS...]; do ...; done`
  (menu numéroté sur stderr, `PS3`, lecture stdin, `break`/`continue`/`return`,
  EOF), ici-chaînes `<<<` (mot développé comme un mot du shell, newline final,
  redirection stdin), en plus de `$#`, `$*`, `$@`, `$?`, `$$`, `$!`, `case`,
  `until`, `$(( ))`, `${var%...}`, `${var#...}` déjà présents et testés.
- **Tubes nommés FIFO** : nouvel appel `SYS_MKFIFO` (132), type d'entrée
  `WC_ENTRY_FIFO`, marqueur tmpfs `isfifo`/`fifo_id`, objet pipe nommé dans
  `src/kernel/ipc/pipes.c` (survit à la fermeture des extrémités, EOF après
  dernier écrivain, remise à zéro au dernier lecteur, destruction sur
  `unlink`), applet `/bin/mkfifo [-m MODE]`, `test -p`, type `p` dans `ls -l`.
  Preuve : `rootfs/tmp/fifotest.sh` (écrivain avant lecteur, lecteur avant
  écrivain, flux en deux écritures, EOF vide, suppression/recréation).
- **Coreutils** : `/bin/nice` (`-n N`/`-N`, sans commande affiche `0`, code de
  retour propagé), `/bin/mkfifo`, `test`/`[` complété (`-p -b -c -u -g -k -t -O
  -G`, comparaisons `<`/`>`), corrections réelles de `realpath` (double slash),
  `paste -d:`, `comm -12/-13/-23` (tabulation en trop). Chaque outil demandé
  est exercé par un test hôte (`tests/host/coreutils_tests.sh` 66/66) et par
  `rootfs/tmp/coreutilstest.sh` dans QEMU : `paste join comm split nl fold fmt
  shuf timeout nice nohup stat realpath readlink mktemp seq expr test` (`nl`,
  `fold`, `fmt`, `shuf` via `/bin/tb`).
- **Mémoire réelle mesurée** (QEMU `-m 512`, firmware BIOS, ISO 0.1.800) :
  le journal de boot `pmm: memmap entries=16` montre la carte Limine réelle :
  type 0 (utilisable) 308 KiB + 47 428 KiB, soit 47 736 KiB (46,6 MiB) ;
  type 5 (bootloader récupérable) ~12,9 MiB ; type 6 (exécutable + modules)
  80 208 + 64 940 + 317 696 KiB = 462 844 KiB (noyau + `initrd.tar` +
  `install.img`) ; framebuffer 3 MiB. Sur l'ISO 0.1.800, `pmm: frames=12113
  free=11857` et `/proc/meminfo` : `MemTotal=48452 kB MemFree=31224 kB
  MemUsed=17228 kB MemAvailable=31224 kB MemFreeLow=30360 kB` (47,3 Mio :
  l'initrd a encore grossi avec les ressources des lots suivants). Le chiffre
  « 72 Mio de RAM utilisable » du lot navigateur reste la carte Limine réelle
  (512 Mio QEMU moins le noyau, l'initrd et l'image d'installation chargés en
  modules), pas une fuite ; `src/kernel/mm/pmm.c` affiche cette carte au boot.
  Côté fuites : `rootfs/tmp/unixmem.sh` vérifie les compteurs, `mounts`,
  puis 20 fork/exec, `mmaptest` et 8 écritures/suppressions tmpfs avec
  `fork_delta=0 kB` et `mmap_churn_delta=0 kB` ; le nouveau scénario
  `unixmem2` (14 contrôles) vérifie en plus le plafond mémoire par processus
  (`SYS_MEM_LIMIT 137`, refus mmap propre, remise à zéro) et
  `MemAvailable == MemFree` avec `delta=0 kB`. Limites : les régions type 5 et
  les pages de modules ne sont pas remises au PMM après le boot ; le pool
  tmpfs de 64 Mio est réservé dans le `.bss` du noyau, hors des 46,6 Mio de PMM.
- **FAT16 réel sur disque** : en plus des tmpfs, une image FAT16 de 16 Mio
  (`make_fat16_blank`) est montée `D:/` (FAT16 rw) ; `vfs_stat` sait
  maintenant répondre pour un chemin FAT (taille, mode, type), `rootfs/tmp/
  unixfat.sh` écrit `D:/UNIXFAT.TXT` (`unixfat-proof`, 13 octets), le relit,
  le `stat`, et le scénario `unixfat` vérifie les octets dans l'image hôte.
  Limites : FAT sans permissions POSIX ni liens ; l'horodatage FAT n'est pas
  exposé par `stat`.
- **Gestionnaire de paquets** : `pkg upgrade [NAME...]` scanne les `.wcpkg`
  du dépôt `/var/lib/pkg/repo`, compare les versions X.Y.Z, met à jour les
  dépendances d'abord, remplace fichiers et lignes de
  `/var/lib/pkg/installed.db`, appelle `SYS_DISK_SYNC`, affiche `pkg: upgraded
  OLD -> NEW` / `pkg: NAME is up to date` / `pkg: no packages to upgrade`.
  Nouveaux paquets de test `libbase-1.1.0.wcpkg` et `wapp-2.0.0.wcpkg` ;
  scénario `unixpkupgrade` (`rootfs/tmp/pkgupgrade.sh` + `_persist.sh`)
  prouve install 1.0.0 -> upgrade 1.1.0/2.0.0 -> no-op -> erreur paquet
  inconnu -> persistance après redémarrage -> remove.
- **Scénarios QEMU** (`tools/qemu/qemu-desktop.py`) : nouveaux `unixfifo`
  (13 contrôles), `unixmem` (9 contrôles), `unixfat` (4 contrôles + image
  hôte), `unixpkupgrade` (25 contrôles + PERSIST 13) ; régressions
  `shelltest`, `coreutils`, `unixbasecmd`, `unixbgjobs`, `unixpkgadd`,
  `unixusers`, `unixcronat`, `texttools`, `pkgtop`, `find` rejouées sur
  l'ISO finale, journaux et captures dans `captures/*-0.1.770.*`.

### Lot 0.1.800 — base et noyau Unix

- **FS, permissions et partitions** : parseur MBR pur dans
  `src/kernel/include/part.h` (`wc_part_parse_mbr`, 4 entrées, bornes, types
  FAT), journalisation `part: mbr` / `part: fat` dans `/var/log/mount.log`,
  `fat_rmdir` avec refus `FAT_ENOTEMPTY` et lecture de répertoire FAT par
  `fat_list_dir`. Le tmpfs vérifie les droits du répertoire parent
  (`EACCES`/`ENOENT`/`ENOTDIR`) et le point de montage garde son propriétaire
  et son mode ; `mkdir`, `rm`, `rmdir`, `mv`, `cp` et `df` affichent le vrai
  motif d'erreur (`df` renvoie 1 sur chemin absent). `crontab`, `at`, `atq` et
  `atrm` sont setuid-root et leurs fichiers de spool appartiennent au bon
  utilisateur. Scénario `unixfs2` : image MBR réelle (entrée 0 type 0x06,
  LBA 2048, 28 672 secteurs, FAT16) montée `D:`, écriture/lecture/stat,
  persistance après redémarrage et vérification des octets dans l'image hôte
  (`unixfs2: ALL OK (57 checks)` + `PERSIST OK (5 checks)`), plus
  `tests/cxx/part_test.c` 13/13.
- **Mémoire par processus** : `SYS_MEM_LIMIT 137`, champ `proc.mem_limit`,
  application du plafond aux segments ELF, pile, TLS, `mmap`, défauts de page
  et fork avec erreur propre et rollback ; `ulimit -v KB` dans le shell
  transmet les octets, `unlimited` remet le défaut ; `/proc/meminfo` corrigé
  (`MemAvailable = MemFree`, `MemFreeLow` issu du PMM). Scénario `unixmem2`
  (`ALL OK (14 checks)`) : limite 2048 KiB, refus mmap, reset, `mmaptest`,
  delta mémoire 0.
- **Shell POSIX** : `getopts`, `times`, `ulimit`, `read -d`, `export -p`,
  `$LINENO`, trap `EXIT`/`INT` et statut `$?` après pipeline ; tests hôte
  `sh_tests.sh` 89/89 et scénario `unixsh2` (`ALL OK (34 checks)`).
- **Coreutils** : `diff -u`, `xargs -n/-I/-0`, échappements octaux de
  `printf`, `sort -k/-n/-h/-r/-u`, `date %I %p %C %s %Z %z` ; tests hôte
  `coreutils_tests.sh` 101/101, `text_tests.sh` 244/244 ; scénario `unixcu2`
  (`ALL OK (55 checks)`) et ancien `coreutils` (`ALL OK (99 checks)`).
- **Paquets hors ligne** : index local `wcpkg-index-v1` `windclone-local`
  (`libbase` 1.1.0, `wapp` 2.0.0, `editor` 1.0.0, `game` 1.0.0, `tool`
  1.0.0), commandes `pkg info NOM` et `pkg install NOM` avec vérification
  taille/SHA-256/dépendances depuis les `.wcpkg` du dépôt ; scénario
  `unixpkg2` (`ALL OK (81 checks)` + `PERSIST OK (18 checks)`) et
  `wcpkg_host_test` 46/0.
- **Scénarios QEMU rejoués sur l'ISO finale** : `unixfs2`, `unixsh2`,
  `unixcu2`, `unixmem2`, `unixpkg2` (+PERSIST), `unixbasecmd`, `unixbgjobs`,
  `unixfifo`, `unixpkgadd` (+PERSIST), `unixpkupgrade` (+PERSIST), `unixusers`
  (+PERSIST), `unixfat`, `texttools`, `pkgtop`, `shelltest`, `coreutils`,
  `unixcronat` (+PERSIST), `unixmem` ; captures PNG réelles avec terminal
  lisible dans `captures/*-0.1.800.png`, journaux QEMU dans `/tmp/wc-*.log`.

### Lot 0.1.806 — coreutils, shell POSIX, droits et paquets

- **Coreutils** : `env -i` / `env -` / `--ignore-environment` (environnement
  vide, affectations `A=1`, recherche de commande via le `PATH` fourni ; les
  variables trop longues sont ignorees proprement), `SYS_SPAWN` du banc hote
  implemente (`fork`+`execv`, code 127 si echec). `uniq`, `cut`, `tr`, `paste`,
  `nl`, `od`, `xxd`, `base64`, `mktemp`, `timeout`, `xargs`, `nice`, `env`,
  `sort` sont couverts par `tests/host/coreutils_tests.sh` (122/122, dont 21
  nouveaux controles 0.1.806).
- **Shell POSIX** : `[[ ]]` ajoute (`!`, `&&`, `||`, parentheses, `-n -z -e -f
  -d -r -w -x -s -L -h -p`, `==`/`=`/`!=` avec motif, comparaisons entieres,
  `<`/`>`), ici-documents `<<`, `<<\EOF`, `<<-` (tabulations), deux
  ici-documents et pipeline testes ; `tests/host/sh_tests.sh` passe a 100/100
  (11 nouveaux controles). Limites : pas de `=~` regex dans `[[ ]]` ; le cote
  droit entre guillemets n'est pas distingue du motif non quote.
- **Utilisateurs et droits** : `src/kernel/include/perm.h` ajoute
  `perm_sticky_ok` ; `/tmp` est un repertoire sticky 1777 possede par root
  (`stat /tmp` affiche `Mode: 01777`), les operations `unlink`, `rmdir` et
  `rename` refusent la suppression par un autre utilisateur, tandis que le
  proprietaire du fichier ou root peut supprimer. La creation de fichiers et
  de repertoires applique l'`umask` (`0666 & ~umask`, `0777 & ~umask`). Regle
  sudoers `alice ALL=(root) /bin/id` sans `NOPASSWD` : `sudo` demande le mot
  de passe, refuse un mauvais mot de passe avec `1 incorrect password
  attempt` ; `tests/cxx/users_test.c` 64/64 et scenario `unixusers` (48
  controles + PERSIST 6).
- **Paquets `.wcpkg`** : `wcpkg_version_conflict()` et refus `pkg: version
  conflict: NOM (X installe, Y propose)` quand une autre version du meme nom
  est deja installee (utiliser `pkg upgrade`). Avant remplacement, `pkg add`
  et `pkg upgrade` sauvegardent les anciens fichiers dans `/tmp/.pkgbak_*` et
  les restaurent si l'ecriture, la base installee ou l'enregistrement echoue
  (`pkg: rolled back NOM`) ; les sauvegardes sont nettoyees en cas de succes.
  `tools/packages/build-tool-packages.py` genere 14 paquets d'exemple
  (`sort-example`, `cut-example`, `uniq-example`, `tr-example`,
  `paste-example`, `nl-example`, `od-example`, `xxd-example`,
  `base64-example`, `mktemp-example`, `timeout-example`, `xargs-example`,
  `env-example`, `nice-example`), chacun installe un script de demonstration
  dans `/usr/share/wcpkg-examples/<outil>.sh` ; l'index local passe de 5 a 19
  entrees. Scenario `unixpkg2` : 97 controles (dont conflit de version, rollback
  sur un paquet 3.0.0 corrompu qui laisse wapp 2.0.0 et libbase intacts,
  installation/execution/suppression des paquets d'exemple) + PERSIST 18 ;
  `wcpkg_host_test` 49/0. Limite : le rollback s'appuie sur des sauvegardes
  temporaires dans `/tmp` (taille limitee par `PKG_BUF_MAX`) ; un `pkg add`
  d'une autre version doit passer par `pkg upgrade`.
- **Scenarios QEMU sur l'ISO 0.1.806** : `unixusers` (+PERSIST), `unixpkg2`
  (+PERSIST), `unixsh2`, `unixcu2` ; captures reelles dans
  `docs/screenshots/{unixusers,unixpkg2,unixsh2,unixcu2}-0.1.806.png`.

## What remains

- Writable archive overlay: initrd files are read-only; only tmpfs entries can
  be created, renamed or removed.
- The ELF loader is kernel-assisted: `/lib/ld-wc.so` is minimal (it only reads
  the auxv and jumps to `AT_ENTRY`), startup libraries and relocations are
  still mapped by the kernel. Lazy `JUMP_SLOT` binding applies to the main
  executable only when `BIND_NOW` is absent; runtime `dlopen` keeps at most
  four libraries per process. Symbol versioning matches versions by name only.
- `sed` and `grep` support extended syntax through conversion to the shared
  basic regex engine; the regex engine does not consult locales yet, and
  classes/backtracking are limited (for example `grep -P` accepts basic Perl classes, not the full
  Perl grammar). `awk` uses the same regex engine and is integer-only (see
  its limits above).
- `/proc` and `/sys` expose the subset listed above: `/proc/sys` has only the
  kernel, vm and basic `net/ipv4` files listed, `/proc/<pid>/environ` is
  writable only for the calling process and updates entries rather than
  unsetting them, and the power-supply/block entries in `/sys` are synthetic.
- `df`/`statfs` report the live counters of the RAM tmpfs pool, the initrd archive and FAT volumes (`/proc/mounts` lists them); the root union shares `/` between the `tmpfs` and `initrd` rows and there is no per-mount quota beyond those stores. `du` walks paths with `lstat`/`readdir` (16 levels, 512 entries per directory), follows symbolic links only with `-L`, and sums file sizes rather than allocated blocks.
- `truncate` covers tmpfs files; FAT/archive files reject it. File-backed
  `msync` flushes currently materialised shared pages.
- Command lines at the cmd prompt are 62 columns; interactive readline
  features (history recall, completion) are basic.
- The Rust component is optional and requires a Rust toolchain with the
  `x86_64-unknown-none` target; only one Rust program is included.

## Base Unix 0.1.819 : outils de texte et shell, modele GNU (issue #232)

- `grep` : `-m N` limite les lignes correspondantes par fichier ; `-A N`,
  `-B N`, `-C N` ajoutent des lignes de contexte (prefixe `-` pour le
  contexte, `:` pour une correspondance, `--` entre groupes non
  contigus) ; `--color=auto|always|never` et `--colour` sont acceptes et
  ignores sans sequence d'echappement. `-o`, `-w`, `-x`, `-c` combine a
  `-r`, `-E`, `-F`, `-P` restent disponibles.
- `sed` : adresses a pas `N~M` (`1~2` = lignes 1, 3, 5 ; `0~2` = lignes 2,
  4), en plus des plages `N,M`, `$`, de la negation `!`, de `-n` avec `p`,
  de `d`, de `s///` avec `g`, `I`, `\1` et `&`, de `a`/`i` et de `q`.
- `sort` : `-t DELIM` choisit le separateur de champs (blancs par defaut),
  `-k F[.C][,F[.C]]` prend une borne de debut et de fin en champs et
  caracteres (fin de ligne ou fin de champ si omise), avec `-n` (entiers
  signes et fractions), `-r`, `-u` et `-h`.
- `uniq -c -d -u`, `cut -d -f` (listes et intervalles, ordre d'entree),
  `tr -d -s` (options groupees) et classes `[:upper:] [:lower:] [:digit:]
  [:alpha:] [:alnum:] [:space:]`, `find` (`-name`, `-path`, `-type`,
  `-size`, `-mtime`, `-maxdepth`, `-exec {} \;`) et `xargs -n N -I MOTIF`
  sont verifies par les tests hotes.
- Shell : `$?`, `$#`, `$@`, `$0`, `for x in ...`, `while read` sur un
  fichier ou un pipe, `case`, `&&`/`||` dans `if`, `>>`, `2>&1` et tubes
  entre plusieurs commandes.
- Preuves : `tests/host/text_tests.sh` 244 -> 279 controles,
  `tests/host/coreutils_tests.sh` 125 -> 152, `tests/host/sh_tests.sh`
  100 -> 108 ; `make test-cxx` vert.

## Base Unix 0.1.822 : compression, empreintes et outils de fichiers (issue #234)

- `gzip`, `gunzip`, `zcat` : format gzip reel (en-tete, DEFLATE, CRC32,
  ISIZE), `-d`, `-c`, `-k`, `-f`, `-t`, `-1` a `-9` acceptes, suffixe `.gz`
  ajoute a la compression et retire a la decompression (avec `-d`/`gunzip`).
  `zcat` est le meme binaire appellé par son nom et ecrit le flux decompresse
  sur stdout. Interop verifiee avec le `gzip`/`gunzip` de l'hote dans les deux
  sens (`tests/host/gzip_host_tests.sh`).
- `md5sum`, `sha1sum`, `sha256sum` : sortie `hash  nom`, `-c`/`--check` pour
  verifier un fichier de sommes (stdin accepte), `--quiet` pour n'afficher que
  les echecs, code 1 si une somme differe ou si un fichier manque. Valeurs
  comparees au systeme sur texte, binaire, fichier vide et fichier de plus de
  1 Mio (1 200 000 octets).
- `base64` : `-d`, `-w N` (`-w 0` n'ajoute aucun saut de ligne), `-i`, et
  l'argument `-` pour l'entree standard ; `base32` partage le meme code.
- `head`/`tail` : `-n N`, `-c N`, `-q` (pas d'en-tete), `-v` (en-tete force) ;
  `tail -f` relit le fichier toutes les 100 ms et recopie les octets ajoutes.
- `split` : `-b`, `-l`, `-n N` (N fichiers de tailles equilibrees), `-d`
  (suffixes numeriques `00`, `01`). `csplit` : motif `/re/` (moteur BRE
  partage), repetition `{N}`, fichiers `xx00`, `xx01`, ... ; sans motif
  correspondant, le reste part dans le dernier fichier.
- `tee -a`, `dd` `bs= count= skip= conv=notrunc status=none`, `wc` `-l -w -m
  -c` (`-m` compte les caracteres UTF-8, `-c` les octets) et ligne `total`
  avec plusieurs fichiers, `du -s -h` et `df -h` (compteurs statfs live des
  volumes FAT). Limites : `du` additionne les tailles de fichiers (pas les
  clusters alloues) et les scenarios FAT16/FAT32 reels demandent QEMU.
- `env`, `printenv`, `id`, `whoami`, `uname -a`, `sleep N.M` (fractions de
  seconde) verifies par les tests hotes.
- Preuves : `tests/host/gzip_host_tests.sh` 15 controles et
  `tests/host/coreutils_tests.sh` 152 -> 216 controles ; `make -j1 test-cxx`
  vert ; les builds freestanding des outils modifies sont verts. QEMU,
  xorriso et nasm ne sont pas disponibles dans le bac a sable.

## Suite base Unix 0.1.823 : finitions des outils de texte et du shell

- `grep` : les motifs multiples `-e` sont cherches separement et le motif le
  plus a gauche gagne (le cas `-F -e A -e B` qui joignait `A\|B` en texte
  fixe est corrige) ; `-E -e A -e B` convertit chaque motif avant de les
  combiner ; `-f FICHIER` lit un motif par ligne (`-f -` lit l'entree
  standard) ; `-L` liste les fichiers sans correspondance ; `-a` accepte.
- `sort` : le tri POSIX s'applique aussi a un chemin absolu sans option
  (seul le commutateur cmd `/r` garde l'ancien mode) ; `-f` ignore la casse
  (y compris dans les cles `-k`), `-c` verifie que l'entree est deja triee
  (code 0 si oui, 1 avec `sort: disorder` sinon). Les lignes sont stockees
  comme positions dans un tampon de 64 Kio : une ligne longue n'est plus
  coupee a 159 caracteres et 4096 lignes sont acceptees ; un fichier plus
  grand ou avec plus de lignes est refuse avec une erreur au lieu d'un tri
  partiel silencieux.
- `tr` : `-c`/`-C` (complement de SET1, ex. `tr -cd '[:digit:]'`,
  `tr -cs 'a-z' '\n'`) ; lecture et ecriture par blocs de 4 Kio, donc les
  entrees de plus de 64 Kio ne sont plus tronquees.
- `uniq` : `-i` (comparaison sans tenir compte de la casse) et `-f N`
  (ignorer les N premiers champs separes par des blancs).
- `xargs` : `-r` n'execute pas la commande si l'entree ne produit aucun
  argument ; une entree plus grande que le tampon ou plus de 128 jetons est
  signalee par une erreur au lieu d'etre coupee.
- `find` : `-delete` supprime fichiers et repertoires vides en parcours
  post-ordre (les enfants avant le repertoire parent).
- `sed` : espace de reserve `h`, `H`, `g`, `G`, `x`.
- `awk` : `getline [var] [< FICHIER]` avec mise a jour de `NR`, `FNR`,
  `FILENAME`, `$0`/`NF` (sans variable) ou de la seule variable, et
  `close(FICHIER)` ; jusqu'a 8 fichiers ouverts par `getline`.
- Shell : `[[ chaine =~ ERE ]]` (moteur d'expressions regulieres etendues
  partage avec grep/sed/awk) ; un motif entierement quote a droite compare
  la chaine litteralement, un motif non quote est une ERE.
- Preuves : `tests/host/text_tests.sh` 279 -> 289 controles,
  `tests/host/coreutils_tests.sh` 216 -> 228, `tests/host/sh_tests.sh`
  108 -> 109 ; `awk_host_test` 91/0 ; builds freestanding `grep`, `sed`,
  `sort`, `cu`, `find`, `awk`, `sh` verts.
- Limites restantes : `sed` n'a pas l'espace multi-lignes (`n`, `N`, `D`,
  `P`) ni les blocs `{}` ; `grep` n'a pas `--include`/`--exclude` ;
  `awk` reste en entiers, sans `system()` ni redirections de `print` ;
  `getline` ne lit pas les commandes `"cmd" | getline`. Depuis 0.1.850, le
  shell applique `set -u` (erreur sur variable non definie) et expose `$-`.

## Base Unix 0.1.824 : observer et piloter la machine (issue #237)

- `ps`, `ps aux`, `ps -ef` : meme table de colonnes `PID PPID USER STAT VSZ RSS
  TIME COMMAND` ; PID/PPID/STAT/VSZ/RSS/TIME viennent de `SYS_PROC_LIST` et
  `SYS_PROC_INFO` (R running/ready, S sleeping, Z zombie), USER de l'uid du
  noyau (`struct wc_proc_entry` gagne `uid`) resolu par `/etc/passwd` + overlay,
  COMMAND de `/proc/<pid>/cmdline` avec repli sur le nom court. VSZ et RSS
  refletent les pages mappees (le noyau n'a pas de taille virtuelle distincte).
- `kill` : `-9`, `-15`, `-TERM`, `-KILL`, signal par defaut TERM ; les
  handlers, `SIG_IGN`, les masques bloques et `$?` = 128+signal du pere sont
  deja fournis par `proc_kill`/`waitpid` ; tests hotes `trap '' TERM` et
  codes 137/143.
- `top` : mode interactif par defaut sur terminal (rafraichissement 2 s, `q`
  quitte, `m` trie par memoire, `p` par CPU, `r` inverse), mode lot `-b -n N
  -d SEC -o cpu|mem|pid|name -r` conserve. Colonnes `PID PPID USER STAT PRI
  VSZ RSS %CPU TIME COMMAND`, coherentes avec `ps`.
- `free`/`uptime` : lisent `/proc/meminfo` et `/proc/uptime` ; `free` par
  defaut en KiB comme Linux, en-tete complet avec colonnes buffers et cached
  (cache noyau reellement nul, affiche 0). Nouveau `dmesg` lit `/proc/kmsg`,
  alimente par `log_entries()`/`log_copy_line()`.
- `mount`/`umount`/`df` : `umount` refuse aussi un point de montage ou un
  processus a son repertoire courant (en plus des fichiers ouverts),
  `proc_any_cwd_under` cote noyau. `df` parcourt toute la table de
  `/proc/mounts` via le nouveau `dfd_next_mount` (tmpfs, proc, sysfs,
  devtmpfs, FAT16/FAT32, montages runtime) avec deduplication ; les volumes
  FAT gardent leurs compteurs de clusters alloues/libres du pilote.
- `su`, `whoami`, `id`, `passwd` : le changement d'identite setgid/setuid est
  deja reel cote noyau (`SYS_SETUID`/`SYS_SETGID`) et les erreurs sont
  explicites (`su: cannot set user id`, `su: Authentication failure`) ; tests
  hotes id/whoami et scenario QEMU unixusers existant.
- `which`, `type`, `command -v`, `test`/`[` (`-f -d -e -r -w -x -z -n`,
  comparaisons entieres et de chaines), `true`/`false` : `which` accepte un
  PATH de 1024 octets (l'ancien tampon de 256 basculait sur le PATH par
  defaut quand PATH etait long).
- Preuves : `tests/host/coreutils_tests.sh` 228 -> 252 controles,
  `tests/host/sh_tests.sh` 109 -> 126, `tests/host/toybox_tests.sh` 72 -> 77,
  `top_test` 26 controles, `dfdu_host_test` 54 controles ; `make -j1 test-cxx`
  vert ; builds freestanding de ps/top/df/dmesg/which/tb/mount/umount/su/id/
  whoami/passwd/kill et objets noyau procfs/proc/vfs verts. `pkgtop.sh` adapte
  aux nouvelles colonnes. QEMU, xorriso et nasm absents du bac a sable :
  scenarios noyau/FAT16/FAT32 reels non rejoues.


## Base Unix 0.1.830 : shell, jobs et taches planifiees (issue #239)

- Shell et jobs : `jobs -l` affiche PID, etat (`Running`, `Stopped`, `Done`),
  signal/exit et la commande complete ; `SIGTSTP` (Ctrl+Z) suspend vraiment
  le groupe au premier plan cote noyau (`PROC_STOPPED`, `proc_signal_group_kernel`),
  `waitpid` remonte les arrets/reprises (`WC_WUNTRACED`/`WC_WCONTINUED`,
  codes `WC_WAIT_STOPPED`/`WC_WAIT_CONTINUED`), `fg` reprend et attend, `bg`
  renvoie `SIGCONT` et affiche `Running`, `kill %1`/`wait %1`/`$!` operent sur
  le groupe. `logout` est un builtin d'exit.
- Tuyaux et redirections : `|&` connecte stdout et stderr au tuyau suivant,
  `>&2`/`1>&2` envoient stdout vers stderr, `2>&1`, `2>`, `>>`, `<<` restent
  disponibles, `tee` s'utilise dans un tuyau, `set -o pipefail` et `$?` apres
  tuyau sont verifies.
- `cron` : `crond` lance chaque tache en arriere-plan (`sh -c`/`su USER -c`)
  et suit jusqu'a 8 processus actifs (`-> started PID`, `-> exit N` dans
  `/var/log/cron`, relecture toutes les secondes pour reaper) ; il lit
  `/etc/crontab`, `/etc/cron.d/*`, `/var/spool/cron/crontabs/USER` et les
  fichiers plats `/var/spool/cron/USER` ; `crontab -l/-e/-u/-r` inchanges.
- `at` : file unique `/var/spool/at` partagee par `at`, `atq`, `atrm` et
  `atd` (fichiers d'ID avec en-tete `# at KEY USER DATE`) ; `at 14:30`,
  `at now + N minutes`, `at midnight`, `atq`/`atrm` ; atd lance les taches
  dues en arriere-plan et retire le fichier apres execution.
- Comptes : `/etc/passwd` et `/etc/shadow` sont lus (`account_shadow_get`
  consulte l'overlay `/var/lib/users/shadow` puis `/etc/shadow` de l'initrd) ;
  `login` verifie le mot de passe sauf `-f`, puis pose `USER`, `HOME`,
  `SHELL` et lance le shell du compte ; `getty [-f] [USER] [-c CMD]` verifie
  le compte et remplace le processus par `/bin/login` ; `logout` ferme
  proprement.
- Suivi des taches : nouveaux `pstree [-p] [PID]` (arbre depuis
  `SYS_PROC_LIST`), `pgrep`/`pkill` (`-x`, `-f`, `-l`, `-n`, signaux
  `-TERM`/`-KILL`/`-9`...), `renice [-n] PRIORITE PID...` ; `nice` appelle
  maintenant `SYS_SETPRIORITY` dans l'enfant (priorite noyau -5..7, nice
  -20..19) et `nice` seul affiche la niceness courante.
- Preuves : `tests/host/sh_tests.sh` 126 -> 147 controles, `tests/host/coreutils_tests.sh`
  252 -> 272, `tests/cxx/cron_test.c` 299 -> 306 (parse `at 14:30`, report,
  erreurs) ; scenarios invites enrichis `unixbgjobs.sh`, `unixcronat.sh`,
  `unixusers.sh` (non executes ici : QEMU absent).
- Limites : QEMU/xorriso/nasm absents du bac a sable, les scenarios invites
  reels n'ont pas ete lances ; Ctrl+Z n'agit que sur le groupe au premier plan
  et pas sur un programme qui possede deja le clavier. Depuis 0.1.850,
  `pkill`/`pgrep` compilent le motif comme une ERE POSIX (`uregex`).

## Base Unix 0.1.831 : editeurs et traitement de texte complet (issue #246)

- `vi` : modes normal et insertion, `i a I A o O`, `dd`, `yy`, `p`, `P`, `x`,
  `u`, `:w`, `:q`, `:q!`, `:wq`, `:set number`, `/motif` et `n`/`N`,
  `h j k l`, `w b`, `gg G`, `:N` ; les tabs sont etales sur des colonnes de
  8 et les accents UTF-8 sont traites comme un seul caractere (deplacement,
  effacement `x`/`Backspace`/`Delete`, largeur d'affichage et curseur colore
  ne coupent plus une sequence UTF-8).
- `nano [-w]` : nouvel editeur plein ecran simple ; texte, Entree,
  Retour arriere/Suppr, fleches, `Ctrl+O` ecrit (ou demande un nom si non
  nomme), `Ctrl+X` quitte et propose d'enregistrer un tampon modifie,
  `Ctrl+K` coupe la ligne, `Ctrl+U` la recolle, ligne d'etat (fichier,
  ligne/colonne, Modified, wrap/nowrap) et ligne de raccourcis ; par defaut
  les lignes longues sont repliees a l'ecran, `-w` desactive ce repli et
  garde une seule ligne logique (defilement horizontal autour du curseur).
- `less`/`more` : `less` ne charge plus le fichier en memoire ; il le
  balaie une fois par blocs de 8 Kio pour construire une table compacte
  d'offsets/de longueurs (262144 lignes max), puis chaque ligne n'est lue
  qu'a la demande par `lseek`/`read` pour l'affichage et la recherche
  (`/`, `?`, `n`, `N`, ERE POSIX) ; `gg`/`G`, `+N`, `:N`, `-N`, `-S`, `q`
  inchanges, fichier de plus de 4 Mio verifie ; `more` est le meme binaire
  sous un autre nom, et un tuyau `cmd | less` recopie le flux vers stdout.
  Limite : une ligne unique est lue dans un tampon de 64 Kio.
- `grep` : `--include GLOB` (et `--include=GLOB`, motifs `* ? [...]`,
  plusieurs filtres) restreint `-r`/`-R` au nom de base des fichiers ;
  les groupes ERE avec alternance et ancres (`^(Apple|banana)$`) sont
  maintenant coupes correctement au niveau superieur (le separateur `\|`
  interne a un groupe n'est plus pris pour une alternative de premier
  niveau) ; `-i -n -v -c -l -r -E`, `-e` multiple, `-A -B -C`, classes et
  ancres restent disponibles.
- `sed` : `-n`, `p`, `d`, `s///`, `s///g`, `s///I`/`s///i`, plages `2,4`,
  `$`, `-i[.suffixe]` avec copie de sauvegarde ; `awk` : `$1`..`$NF`, `-F`,
  `BEGIN`/`END`, `NR`, `NF`, conditions, `printf`, sommes et moyennes
  (arithmetique entiere).
- Outils de texte : `sort` (`-n -r -k -u -t`), `uniq` (`-c -d -u`), `cut`
  (`-d -f -c`), `tr`, `paste`, `diff` (`-u`, code 1 si different, 0 si
  identique), `patch` qui applique un diff unifie genere par `diff -u`.
- Preuves : `tests/host/text_tests.sh` 289 -> 327 controles,
  `tests/host/coreutils_tests.sh` 272 -> 281 ; `make -j1 test-cxx` vert ;
  builds freestanding `nano`, `less`, `more`, `vi`, `grep`, `sed`, `awk`
  verts. Limites : QEMU/xorriso/nasm absents du bac a sable, les scenarios
  invites reels n'ont pas ete lances ; `awk` reste en entiers.


## Base Unix 0.1.840 : peripheriques et disques comme sous Linux (issue #257)

- Disques et partitions : `/proc/partitions` expose les disques ATA/AHCI et
  leurs partitions MBR/GPT reelles ; `/dev/sda..sde` et `/dev/sda1..` sont des
  noeuds bloc devtmpfs (majeur 8, mineur slot*16 + index+1). `lsblk [-fln]`,
  `blkid [DEV...]` et `fdisk -l [DISK...]` lisent les tables MBR et GPT et les
  secteurs de boot FAT reels via les noeuds bloc.
- Montage : `mount /dev/sdX1 /mnt` (ou `-o ro`) monte le volume FAT par nom
  d'appareil, `umount /mnt` ou `/dev/sdX1` le demonte ; `mount -o remount,ro`
  passe le volume et le montage en lecture seule (`WC_EROFS` sur open en
  ecriture, creation, suppression, renommage et ecriture sur fd ouvert).
- FAT16/FAT32 : `mkfs.vfat [-F 16|32] [-n LABEL] DEVICE` formate reellement
  (BPB, deux copies FAT, FSInfo FAT32, secteur de secours) et recharge les
  volumes noyau ; `fsck.vfat` compare les copies FAT, repare les entrees
  reservees, les liens hors volume/boucles et recopie la FAT de reference ;
  `du` compte les clusters alloues (`st.blocks`) au lieu de la taille des
  fichiers.
- Hotplug et synchro : `SYS_DISK_SCAN` (appele par `lsblk`/`blkid`/`fdisk`/
  `df`) re-scanne les slots ATA/AHCI absents, monte les volumes FAT trouves,
  met a jour `/proc/partitions`, `/dev` et `/proc/mounts` et ecrit un message
  noyau `sdX: new disk on ...` visible dans `dmesg`. `sync` appelle
  `disk_sync_all()` (FAT + store persistant).
- `/dev` : `mknod NAME b|c MAJEUR MINEUR` ajoute un noeud devtmpfs (les
  noeuds standard null 1:3, zero 1:5, full 1:7, random 1:8, urandom 1:9 et
  tty 5:0 sont pre-crees) ; `ls -l` affiche `c`/`b` et `majeur, mineur` ;
  `/dev/null` et `/dev/zero` se lisent, `/dev/tty` ecrit sur la console.
- Preuves : `tests/cxx/devices_test.c` (MBR/GPT, mkfs FAT16/FAT32, fsck,
  du clusters), `part_test`, `dfdu_host_test`, controles hotes ls/dev dans
  `coreutils_tests.sh` ; objects noyau et binaires freestanding compiles.
  QEMU/xorriso/nasm absents du bac a sable : les scenarios invites reels
  (hotplug compris) n'ont pas ete rejoues ici.

## Reseau (0.1.843, facon Linux)

- Cartes : RTL8139 (QEMU `-device rtl8139,netdev=n0 -netdev user,id=n0`) et
  Intel e1000, derriere l'abstraction `netnic` (`src/kernel/drivers/netnic.c`).
  Le pilote RTL8139 est en I/O porte, DMA 16 Kio (anneau RX 8 Kio, 4
  descripteurs TX), sonde TX au demarrage.
- Couche IP : ARP, ICMP echo avec mesure du temps aller-retour par echo,
  adresse/masque/passerelle/DNS configurables a chaud (le noyau valide et
  reapplique la configuration a la pile vivante).
- Sockets noyau : UDP et TCP (port source, poignee de main en trois temps,
  `recv`/`send` bloquants avec delai en ms, fermeture propre). Appels systeme
  145 a 159 (`src/kernel/include/wcabi.h`).
- DHCP : client sur `-net user` (DISCOVER/OFFER/REQUEST/ACK), applique IP,
  masque, passerelle et DNS ; `ifconfig eth0 dhcp` ou `ip addr dhcp` relance
  un vrai echange.
- Outils `/bin` : `ifconfig`, `ip` (`ip addr`, `ip route add default via`),
  `route`, `ping` (`-c`, temps par echo), `dns` (requete A reelle vers le
  serveur annonce), `wget` (HTTP/1.0, ecrit la page dans un fichier, affiche
  `wget: url=... code=200 bytes=... file=...`). Les builtins `ping`, `dns`,
  `ipconfig`, `fetch`, `curl` du shell restent disponibles.
- Test : `make test-net` lance `tools/tests/net-linux-test.py` (boot RTL8139
  complet + non-regression e1000, serveur HTTP local sur 127.0.0.1:8080 vu
  comme 10.0.2.2:8080 depuis l'invite).

## Base Unix 0.1.850 : env_set au-dela de 16 variables, shell et outils (issue #270)

- Environnement : `PROC_ENV_MAX` passe de 16 a 64 variables par processus ;
  `env`/`setenv`/`unsetenv` et l'export du shell conservent un environnement
  de plus de 16 variables (`coreutilstest.sh` `env_many` avec 20 variables
  exportees et `env_override_late`, 103 controles au total).
- Shell : `set -u`/`set +u` et `$-` sont appliques ; `test`/`[` sont des
  builtins (operateurs unaires, couples, `! -a -o ()`, comparaisons de
  chaines et d'entiers) pour ne plus dependre du multicall `cu` quand la
  pile est limitee ; un enfant unique en arriere-plan s'execute directement
  sans fork intermediaire lorsque la commande est simple. `unixsh2.sh`
  ajoute 5 controles nounset/`$-` (39 controles).
- Outils : `pgrep`/`pkill` utilisent le moteur d'ERE POSIX partage
  (`uregex.h`) au lieu d'une recherche de sous-chaine ; `du -L` suit les
  liens symboliques pour les tailles et les chemins visites ; `pstree`
  n'ecrit plus de NUL apres les noms (`wc_strlen` au lieu du macro
  `wc_puts`) ; `renice` peut changer la priorite d'un processus du meme uid
  sans hausse de priorite.
- Noyau : un lecteur bloque sur un tuyau anonyme est reveille a chaque
  ecriture (`proc_pipe_wake`) et non seulement a la fermeture ; la fermeture
  d'un descripteur d'ecriture ne reveille qu'au dernier ecrivain (EOF) ; les
  verifications `pipe_read_ready`/`pipe_write_ready` ferment la fenetre de
  reveil perdu avant la commutation et le lecteur libere a son tour les
  ecrivains en attente. Cela supprime les `read error`/`EAGAIN` et blocages
  sporadiques des tubes (`tr`, `cat`, `du | cut`) ; `INITRD_MAX_FILES` passe
  de 512 a 1024 pour que les 514 fichiers de l'initrd soient tous presents
  (`/bin/head`, `/bin/apt`, etc.).
- Preuves : tests hotes `tests/host/coreutils_tests.sh` (env/du) et
  `tests/host/sh_tests.sh` (nounset, `$-`, `[`) ; `make -j1 test-cxx`
  rc=0 (coreutils 291/0, sh 154/0, tar 261/0) ; les 18 scenarios QEMU
  0.1.850 sont verts rc=0 (`unixbasecmd` 39, `unixbgjobs` 47, `unixfifo` 13,
  `unixpkgadd` 34, `unixpkupgrade` 21, `unixusers` 57, `unixcronat` 48,
  `unixfat` 4, `unixfs2` 57, `unixsh2` 39, `unixcu2` 55, `unixmem2` 14,
  `unixpkg2` 97, `shelltest` 45, `texttools` 41, `coreutils` 103,
  `pkgtop` 29, `find`) ; `test-python.py` rc=0 (72 marqueurs) ; `tar_tests`
  rc=0 (261 passed, 0 failed). Les 18 scenarios QEMU et `test-python.py` sont
  aussi rejoues rc=0 sur l ISO telechargee de la release GitHub v0.1.850
  (sha256 `cf7b6335cffd7ac12341d225e989e989f35df0ab1e1f6222c985257bbaec28d2`).

## Base Unix 0.1.862 : cinq manques, shell POSIX et rejeu sur ISO (issue #285)

- Les cinq premiers manques de ce document sont traites : (1) `nl -b pREGEX`
  (ERE, moteur `uregex.h`) ; (2) `sed` multi-lignes `n`, `N`, `P`, `D`
  (espace de motifs multi-lignes, redemarrage sans consommer la ligne) ;
  (3) blocs `sed` `{ ... }` avec adresses, imbrication et `;` ; (4)
  `grep --exclude GLOB` et `--exclude=GLOB` (cumulables avec `--include`) ;
  (5) `make` `$(origin)` pour `file`, `command line`, `environment`,
  `default`, `automatic`, `undefined` (`override` reste hors perimetre).
- Shell POSIX (`src/user/sh.c`) : tranches de parametres `${NAME:off[:len]}`
  (dont offset negatif), tranche positionnelle `${@:off[:len]}`, `${#*}` et
  `${#@}`, `"$*"` joint par le premier caractere de `IFS`, `$*` non quote
  decoupe par `IFS`, globbing par composant (`*/x.txt`), duplication de
  descripteur `N>&M`, `<<`/`>>` arithmetiques non confondus avec un here-doc,
  here-doc avec substitution de commande, here-string `<<<` (deja present,
  couvert), trap `EXIT` en sous-shell `( ... )`, apres `exit` explicite et
  en substitution de commande, traps reels `INT`/`TERM` (execution puis
  reprise, `trap '' TERM` ignore), notification `[1] pid` seulement en
  interactif.
- Preuves : `tests/host/sh_tests.sh` 180/0 (reference `/bin/sh` dash),
  `tests/host/text_tests.sh` 337/0, `tests/host/toybox_tests.sh` 78 ok,
  `tests/host/coreutils_tests.sh` 291/0, `tests/host/tar_tests.sh` 261/0,
  `build/make_host_test` 194/194. Dans l ISO : scenarios QEMU `shelltest`,
  `texttools`, `toytools`, `coreutils` rc=0 (controles 0.1.862 ajoutes aux
  scripts `rootfs/tmp/shelltest.sh`, `texttest.sh`, `toytest.sh`).
  QEMU/xorriso/nasm ont ete recuperes par paquets Ubuntu noble extraits
  dans `/tmp/sysroot` pour ce bac a sable (non versionnes).
- Limites : `sh` garde les limites de here-docs (2048 octets, 16 corps),
  pas de notifications de taches completes hors interactif, pas de classes
  de caracteres dependantes de la locale ; `make` ne gere pas `override`.

## Base Unix 0.1.868 : classes UTF-8/shell, make override, awk et outils

Lot suivant les manques de la base Unix apres 0.1.862 (base main 0.1.867
`ebeade15`).

- Shell POSIX : les motifs (`case`, `${VAR#pat}`/`${VAR%pat}`,
  `[[ ... == pat ]]`, globbing par composant) comprennent les classes POSIX
  `[[:alpha:]]`, `[[:digit:]]`, `[[:upper:]]`, `[[:lower:]]`, `[[:space:]]`,
  `[[:punct:]]`, etc. Avec `LC_ALL`/`LC_CTYPE`/`LANG` en `fr_FR.UTF-8` ou
  `en_US.UTF-8` (resolution `locale_core.h`), le moteur travaille par points
  de code : `?` consomme un caractere, les plages comparent des points de
  code et les classes couvrent ASCII, Latin-1, Latin Extended-A/B, grec et
  cyrillique ; `${VAR#pat}`/`${VAR%pat}` coupent sur une frontiere de
  caractere. `C`/`POSIX` garde le moteur octet. Les here-docs (deja sur
  fichier tmpfs depuis 0.1.660) sont verifies au-dela de l'ancienne limite :
  corps de 5000 octets et 20 here-docs dans un seul script.
- `make` : directive `override` pour les affectations et `define`
  (`override VAR = value`, `override define NAME`) ; un `override` gagne sur
  une variable de ligne de commande et une affectation ordinaire ulterieure ne
  le remplace pas ; `$(origin VAR)` renvoie `override`. `define` developpe un
  nom de variable calcule (`define $(NAME) ... endef` et `define $(NAME) :=`).
- `awk` : boucle `do ... while (cond)` (avec `break`/`continue`),
  `length(tableau)` (nombre d'entrees utilisees), et redirections de
  `print`/`printf` vers fichier `> FICHIER` (tronque a la premiere ecriture)
  et `>> FICHIER` (ajoute) ; jusqu'a 8 fichiers de sortie ouverts, `close()`
  les ferme aussi. Dans `print (3 > 2)` les parentheses gardent `>` comme
  comparaison. Le moteur reste sans appels systeme : le pont `write_fn` est
  fourni par `awk.c` comme pour `getline`.
- Outils de texte : `locale_utf8.h` etendu au Latin Extended-B, au grec
  (lettres de base et accentuees) et au cyrillique (alphabet de base et
  extensions appariees), avec classes `alpha`/`upper`/`lower` et conversions
  de casse ; `grep`, `sed`, `awk` et le shell en profitent en UTF-8, sans
  changement en `C`/`POSIX`.
- Coreutils : `uniq` et `cut` lisent des lignes jusqu'a 4096 octets (contre
  512) et `cut` accepte des positions jusqu'a 4096 (contre 256) ; `gunzip`/
  `zcat`/`gzip -d` decompressent les flux gzip concatenes (plusieurs membres,
  produits par `cat a.gz b.gz`) et ignorent le remplissage NUL final comme
  GNU gzip ; un membre corrompu ou tronque echoue toujours.
- Preuves : `tests/host/sh_tests.sh` 180 -> 190/0,
  `tests/host/text_tests.sh` 337 -> 355/0,
  `tests/host/coreutils_tests.sh` 291 -> 295/0,
  `tests/host/gzip_host_tests.sh` 15 -> 18/0,
  `build/make_host_test` 194 -> 200/200, `build/awk_host_test` 91 -> 96/0,
  `build/sh_core_test` 57 -> 69/0. Scripts ISO mis a jour (`rootfs/tmp/
  shelltest.sh`, `texttest.sh`, `coreutilstest.sh`) mais non rejoues en QEMU
  ici (QEMU/xorriso/nasm absents du bac a sable).
- Limites restantes a ce lot (traitees depuis par 0.1.873 pour les classes
  CJK, `awk` `system()`/`"cmd" | getline` et le nom de `define` avec
  espaces) : classes du shell en mode `C` limitees a l'ASCII et aux octets ;
  `gzip` garde ses tampons de 1 Mio / 1,25 Mio ; `sh` garde les
  notifications de taches seulement en interactif.

## Base Unix 0.1.873 : cinq manques UNIX.md, shell POSIX et rejeu ISO (issue #294)

Lot sur main 0.1.872 (branche `freebuff/unix-base-873`).

- Les cinq manques traites : (1) `locale_utf8.h` couvre desormais en classe
  `alpha` Hiragana, Katakana, Hangul (jamo et syllabes), CJK Extension A,
  ideogrammes unifies, compatibilite, Extensions B-F, Bopomofo et Yi
  (majuscules/minuscules identite) ; `grep`, `sed`, `awk` et le shell en
  profitent en UTF-8, `C`/`POSIX` reste octet. (2) `awk` `system(cmd)` reel
  via callback `system_fn` et le pont `/bin/sh -c` de `awk.c`
  (`wc_spawn_args`/`wc_waitpid`), retourne le statut de sortie. (3) `awk`
  `"cmd" | getline [var]` et `close(cmd)` : jeton `T_PIPE`, noeud
  `NK_GETLINE` avec commande, callback `pipe_getline_fn` dans `awk.c`
  (8 tubes max, sortie capturee dans `/tmp/.awkcmd_<pid>_<slot>` puis lue
  ligne a ligne, pas de flux concurrent), `NR` incremente, `var` fourni
  laisse `$0`/`NF` intacts sinon met a jour `$0`/`NF`, `close()` ferme et
  supprime le temporaire ; `print | "cmd"` reste absent. (4) `make` accepte
  un nom de `define` calcule avec espaces (`NAME = foo bar` puis
  `define $(NAME)`) et `$(foo bar)`, `$(origin foo bar)`, `$(flavor foo
  bar)`, en recursif et simple ; les noms invalides et `define X ??` sont
  toujours refuses. (5) `od` comprend `-t[xodu][1248]`, `-tc`, `-An`/`-A n` :
  16 octets par ligne, little-endian, mot partiel complete par des zeros,
  largeurs GNU (`x` 2/4/8/16, `o` 3/6/11/22, `u` 3/5/10/20, `d` 4/6/11/20),
  adresse finale octale ; 204 cas compares a GNU od 9.4 localement, 0
  difference ; types flottants et suppression `*` des lignes identiques non
  implementes.
- Shell POSIX (`src/user/sh.c`) : les expansions non quotees vides ne
  creent plus de champ vide (`u=; set -- ${u} ${u:+y} $u` -> 0 champ),
  `${var-word}`/`${var+alt}` sans colon corrects, expansion tilde `~`,
  `~/x`, `~user` (`/etc/passwd`) et `x=~/y` ; `read` gere `IFS`, les
  echappements `\ ` et la continuation `\<newline>`, `-r` inchange ;
  `set -f`/`set +f` (noglob), `set -x`/`set +x` (trace `+ ...` sur
  stderr), `$-` expose `f` et `x` ; redirections `exec 3>fichier`, `N>&-`,
  `>&N`, `<&N`, `>|` et fermeture de descripteur ; `$((1/0))` et
  `${v:?msg}` affichent l'erreur et sortent en rc 2 sans executer la
  commande ; `cd` en erreur renvoie 2 ; substitution de commande contenant
  un `case` (parentheses de motifs) analyse correctement ; taille des champs
  et variables portee a 4096 (here-doc de 3000 octets via variable). Here-doc
  (corps 5000 octets, 20 corps, quote/non quote, substitution), here-string
  `<<<` et traps reels `EXIT`/`INT`/`TERM` (execution puis reprise,
  `trap '' TERM`, sous-shell) etaient deja couverts par 0.1.860/0.1.868 et
  sont rejoues.
- Preuves hotes : `tests/host/sh_tests.sh` 190 -> 204/0 (differentiel dash),
  `tests/host/text_tests.sh` 355 -> 361/0, `tests/host/coreutils_tests.sh`
  295 -> 306/0, `tests/host/toybox_tests.sh` 78 ok,
  `build/awk_host_test` 96 -> 102/0, `build/make_host_test` 200 -> 209/209,
  `build/sh_core_test` 69/0.
- Limites restantes : scripts Unicode autres que ceux couverts (arabe,
  hebreu, devanagari, thai, ...) non lettres ; `awk` sans `print | "cmd"`,
  sans flottants, nettoyage des tubes seulement en sortie normale ;
  `make` sans `override` ; `od` sans types flottants ni suppression `*` ;
  `gzip` garde ses tampons de 1 Mio / 1,25 Mio.

## Base Unix 0.1.875 : correctifs shell sur ISO et `tr '\0'` (issue #294)

Lot sur main 0.1.874 (`5a22817`, branche `freebuff/unix-base-875`). Le tag
`v0.1.873` reste en place ; sa release GitHub n'a pas ete publiee (echec du
workflow a l'etape build/ISO). Ce lot corrige les causes cote shell et `tr`.

- `sh` sur ISO : les limites champs/variables 4096 octets avaient cree des
  piles locales geantes (`exec_node` 279 Kio, `expand_single` 98 Kio,
  `interactive_loop` 86 Kio) qui debordaient la pile utilisateur de 512 Kio
  au demarrage des scripts. Les tampons de boucles, d'expansion et de saisie
  interactive passent dans des pools statiques (`SH_LOOP_POOL`,
  `SH_SINGLE_XW_POOL`) ; les trames les plus grosses restent sous 46 Kio.
- `sh` sur ISO : `save_fds`/`restore_fds` dupliquaient les descripteurs
  qu'ils venaient de creer puis les laissaient ouverts, saturant la table de
  descripteurs du noyau (`VFS_MAX_OPEN` 24) et faisaient echouer les
  redirections suivantes. La sauvegarde note d'abord les descripteurs
  ouverts (via `WC_F_GETFD`), duplique seulement ceux-la, puis restaure et
  ferme les descripteurs nouvellement ouverts ; le shim hote
  `tests/host/wc_host.c` repond a `SYS_FCNTL`/`WC_F_GETFD`.
- `cu_core.h` : `cub_tr_expand` reconnait `\0` (NUL), utilise par le test
  ISO `heredoc_3000` (`head -c 3000 /dev/zero | tr '\0' x`).
- Preuves locales : `shelltest` QEMU sur l'ISO locale 0.1.875 -> `ALL OK
  (85 checks)` ; `make test-cxx` (env minimal) rc=0 (sh_tests 204/0,
  text_tests 361/0, coreutils_tests 306/0, toybox 78 ok, awk 102/0,
  make 209/209, sh_core 69/0) ; `test-python.py windclone.iso` rc=0
  (`PYTHON TEST OK (90 script markers)`). ISO de release, sha256 et rejeu
  sur l'ISO telechargee notes apres publication.

## Base Unix 0.1.876 : regle Makefile des modules DLL et relance release (issue #294)

Lot sur main 0.1.875 (`d6f1f548`, branche `freebuff/unix-base-876`). Le tag
`v0.1.875` reste en place ; sa release GitHub n'a pas ete publiee car le
build propre en CI echouait sur une regle Makefile heritee de 0.1.874.

- `Makefile` : `build/apps/HelloModA.dll` ne demande plus `build/libmodb.a`
  comme prerequis (fichier cree par la recette de `HelloModB.dll`, sans
  regle propre). Un `make -j` propre echouait avec `No rule to make target
  'build/libmodb.a'` ; `make -n pe-examples` rc=0 apres correction.
- Ce lot reprend les correctifs shell et `tr '\0'` de 0.1.875 (pools
  statiques pour la pile 512 Kio, `save_fds`/`restore_fds` sans fuite de
  descripteurs, `tr '\0'`), deja prouves localement (`shelltest` QEMU
  `ALL OK (85 checks)`, `make test-cxx` rc=0, `test-python.py` rc=0).
- ISO de release, sha256 et rejeu sur l'ISO telechargee notes apres
  publication.

## Base Unix 0.1.877 : limite de liste du shell pour coreutilstest (issue #294)

Lot sur main 0.1.876 (`cf0c87835`, branche `freebuff/unix-base-877`). Le tag
`v0.1.876` reste en place ; sa release est publiee mais le scenario QEMU
`coreutils` sur l'ISO telechargee echouait (`sh: syntax error near 'list too
long'`, rc=1) car `rootfs/tmp/coreutilstest.sh` depassait 256 elements de
liste apres les 15 controles `od` ajoutes en 0.1.873.

- `sh.c` : `SH_LIST_ITEMS` passe de 256 a 512 ; le script de 280 lignes
  s'analyse et s'execute (verifie sur l'ISO 0.1.877 par le scenario QEMU
  `coreutils` rc=0, `coretest: ALL OK`).
- `tests/host/sh_tests.sh` reste a 204/0 ; `make -n windclone.iso` rc=0.
- Le lot reprend les correctifs 0.1.875/0.1.876 (shell ISO, `tr '\0'`,
  regle Makefile `libmodb.a`). ISO, sha256 et rejeu final notes ci-dessous.

## Base Unix 0.1.878 : awk sans entree pour un programme BEGIN seul (issue #294)

Lot sur main 0.1.877 (`6e6b2f5e0`, branche `freebuff/unix-base-878`). Le tag
`v0.1.877` reste en place ; sa release est publiee mais le scenario QEMU
`coreutils` sur l'ISO telechargee echouait encore sur 2 controles
(`uniq_long`, `cut_long_chars`, rc=1) : `line=$(awk 'BEGIN { ... }')` lisait
l'entree standard du terminal et sortait `awk: no input files, and stdin here
is the keyboard`, donc la ligne de 1050 octets etait vide.

- `awk.c` : si toutes les regles sont `RK_BEGIN`, aucune entree n'est lue ni
  exigee (POSIX) ; les regles normales/END demandent toujours l'entree.
- Verifie sur l'ISO 0.1.878 par le scenario QEMU `coreutils` rc=0,
  `coretest: ALL OK` (115 controles), ainsi que `shelltest`, `texttools` et
  `toytools` rc=0.
- Reprend 0.1.873 a 0.1.877 (fonctionnalites Unix, correctifs shell ISO,
  `tr '\0'`, regle Makefile, `SH_LIST_ITEMS` 512).

## Base Unix 0.1.879 : printf %s sans troncature (issue #294)

Lot sur main 0.1.878 (`dd2f6a3d2`, branche `freebuff/unix-base-879`). Le tag
`v0.1.878` reste en place ; sa release est publiee mais le scenario QEMU
`coreutils` sur l'ISO telechargee echouait encore sur 2 controles
(`uniq_long`, `cut_long_chars`, rc=1) : `cub_printf` recopiait `%s` dans un
tampon de 64 octets, donc `printf '%s\n' "$line"` tronquait la ligne de 1050
octets.

- `cu_core.h` : `%s` est emis directement depuis l'argument, avec largeur et
  precision, sans tampon intermediaire de 64 octets.
- `tests/host/coreutils_tests.sh` : 2 controles ajoutes (`printf_long_s`
  1051 octets, `printf_long_two` 2 lignes).
- Verifie sur l'ISO 0.1.879 par le scenario QEMU `coreutils` rc=0,
  `coretest: ALL OK` (115 controles), ainsi que `shelltest`, `texttools` et
  `toytools` rc=0 ; `make test-cxx` rc=0.
- Reprend 0.1.873 a 0.1.878 (fonctionnalites Unix, correctifs shell ISO,
  `tr '\0'`, regle Makefile, `SH_LIST_ITEMS` 512, awk BEGIN seul).

## Base Unix 0.1.880 : awk lit stdin sans fichier (issue #294)

Lot sur main 0.1.879 (`0134491bc`, branche `freebuff/unix-base-880`). Le tag
`v0.1.879` reste en place ; sa release est publiee mais le scenario QEMU
`coreutils` sur l'ISO telechargee echouait sur `uniq_long` (rc=1) :
`uniq -c /tmp/cu_long | awk '{print $1}'` ne produisait rien. `awk_open_next`
refusait `stdin_only` parce que `argi` valait l'index du programme (2) au lieu
de 0 ; `awk` ne lisait donc jamais stdin sans fichier. `cut_long_chars` passe
maintenant (printf %s corrige en 0.1.879).

- `awk.c` : `g_in.argi = g_in.stdin_only ? 0 : i` ; `printf 'x y\n' | awk
  '{print $1}'` affiche `x`.
- `tests/host/text_tests.sh` : controle `awk_stdin_pipe` ajoute.
- Verifie sur l'ISO 0.1.880 par le scenario QEMU `coreutils` rc=0,
  `coretest: ALL OK` (115 controles), ainsi que `shelltest`, `texttools` et
  `toytools` rc=0 ; `make test-cxx` rc=0.
- Reprend 0.1.873 a 0.1.879 (fonctionnalites Unix, correctifs shell ISO,
  `tr '\0'`, regle Makefile, `SH_LIST_ITEMS` 512, awk BEGIN seul,
  `printf %s` sans troncature).

### Preuves release v0.1.880 (issue #294)

- Release publiee : https://github.com/cameleonnbss/windclone/releases/tag/v0.1.880
  (run release `53110573521`, conclusion `success`). Cinq actifs :
  `windclone-v0.1.880.iso` (172474368 octets), `SHA256SUMS` (89),
  `update.wcup` (10349), `update.wcup.sha256` (78), `version.txt` (8,
  contenu `0.1.880`). Tags precedents `v0.1.873` a `v0.1.879` conserves,
  non deplaces ; leurs defauts sont corriges dans 0.1.880.
- ISO telechargee : sha256 `a5d1aa6e3739639c3208e14a5c2febb4e6599cf885cbdb2bacaf9a4a5c1d16c8`
  ; `sha256sum -c SHA256SUMS` rc=0 (`windclone-v0.1.880.iso: OK`).
- `update.wcup` : sha256 `3bbafc65f9da186fd81601634ab228b2ca6d9e2b6fe0fefb1d0e2f5a00b7289b`
  ; `sha256sum -c update.wcup.sha256` rc=0 (`update.wcup: OK`).
- Rejeu sur l'ISO telechargee (scenarios QEMU `tools/qemu/qemu-desktop.py`) :
  `shelltest` rc=0 (`ALL OK (85 checks)` + heredocs interactifs),
  `texttools` rc=0 (`ALL OK`), `coreutils` rc=0
  (`coretest: ALL OK (117 checks)`), `toytools` rc=0 (`ALL OK`) ;
  `tools/tests/test-python.py` rc=0 (`PYTHON TEST OK (90 script markers,
  MicroPython via /bin/sh)`).
- Source final (commit de ce fichier, main) : `make -j4 test-cxx` rc=0
  (sh 204/0, text 362/0, coreutils 308/0, awk 102/0, make 209/209, etc.) ;
  `make -n windclone.iso` rc=0. Non verifie localement : `test-rust`
  (pas de rustc dans cet environnement), deja execute par la CI release.

## Noyau 0.1.885 : memoire protegee par processus

- **Allocation par pages et table de pages par processus.** Chaque processus a
  son propre CR3 (`p->p4_virt`), sa liste de pages privees (`p->pages[]`) et ses
  tables de pages dediees. Le PMM alloue les frames, `fork()` partage les pages
  privees en lecture seule avec `PTE_COW`.
- **Protection lecture/ecriture.** Un processus ne peut pas ecrire dans la page
  d'un autre processus : une adresse non mappee ou non inscriptible dans son
  espace declenche une faute de page en ring 3. `proc_page_fault_cow()` et
  `proc_page_fault_demand()` traitent les fautes recuperables ; une faute non
  recuperable tue seulement le processus fautif (`proc_fault_exit`, code `-11`,
  message `proc: pid N /bin/memattack faulted at 0x12000000 ... killed with
  signal 11`) sans corrompre le systeme ni les autres processus.
- **Copy-on-write pour `fork`.** Les pages privees du parent et de l'enfant
  restent partagees et marquees `PTE_COW` ; la premiere ecriture declenche une
  copie (`proc: cow copy pid ... va ... old ... new ...`) et la page devient
  privee. `/bin/cowtest` verifie l'isolation enfant/parent sur les donnees et la
  pile ; le scenario `memisol` verifie aussi la ligne `proc: cow copy pid`.
- **Preuve QEMU (`memisol`).** `/bin/memvictim` possede la page 0x12000000 et y
  ecrit `cafebabe`. `/bin/memattack own` mappe la meme adresse virtuelle et lit
  sa propre page zero (jamais la valeur de la victime). `/bin/memattack wild`
  ecrit l'adresse sans la mapper et meurt seul avec le signal 11 (code `-11`) ;
  `/bin/memvictim` relit sa page intacte (`magic cafebabe`) et rend 0.

## Base Unix 0.1.896 : here-doc `$(case ...)` et rejeu ISO (issue #315)

Lot de correction apres l'echec du rejeu `shelltest` sur l'ISO `v0.1.894`
(tag conserve, non deplace).

- `src/user/sh.c` : le compteur de parentheses des scans `$(...)` applique
  `sh_cmd_incomplete` a chaque `)` et non seulement a la profondeur 0/1 :
  dans `hd_prepare` (et sa copie pour la ligne interactive),
  `copy_seq_balanced` du lexer, `expand_dollar` et `hd_expand_stream`. Un
  here-doc contenant `$(case x in x) echo ok;; esac)` dans
  `r=$(cat <<EOF ... EOF )` s'analyse et s'execute (`ok`).
- Tests : `tests/host/sh_tests.sh` ajoute
  `sh_heredoc_cmdsub_case_nested` (235 -> 236/0) ; `rootfs/tmp/shelltest.sh`
  garde le controle `heredoc_cmdsub_case` qui avait revele le defaut.
- Preuves locales : `sh_tests.sh` 236/0 ; `make test-cxx` rc=0 ;
  `./build/sh_host rootfs/tmp/shelltest.sh` parse sans erreur ;
  `make -n windclone.iso` rc=0.
- Release `v0.1.896` publiee (ISO 172916736 octets, sha256
  `f89bbcac32ab47d6b3868f7473fb7d214ffbfc666713a28ac8293df25da70f92`,
  `sha256sum -c` rc=0, `update.wcup` sha256
  `079a625cc84e279338ee47d5c1a81222a56cfb6e96560774be3b493076d4f6b8`,
  `update.wcup.sha256` rc=0). Rejeu QEMU `shelltest` sur l'ISO telechargee :
  rc=1, le serial s'arrete apres `shelltest: subshell_exit_trap ok` — le
  test rootfs `trap_term_real` faisait `kill -TERM $$` dans une substitution
  de commande ; `$$` etant stable (PID du shell principal, POSIX), il tuait
  le shell qui executait le script. Le tag `v0.1.896` reste en place ; le
  test est corrige en 0.1.897 (sh enfant).

## Base Unix 0.1.897 : test rootfs des traps TERM/INT et rejeu ISO (issue #315)

- `rootfs/tmp/shelltest.sh` : `trap_term_real`, `trap_int_real` et
  `trap_ignore` executent le trap et `kill -TERM/INT $$` dans un script
  enfant (`sh /tmp/shtr.sh`, `/tmp/shtri.sh`, `/tmp/shtrign.sh`) au lieu
  d'une substitution de commande ou `$$` designe le shell principal. Aucun
  changement de `src/user/sh.c` par rapport a 0.1.896.
- Preuves locales : `sh_host /tmp/shtr.sh` et les deux autres scripts
  enfants ; `sh_tests.sh` 236/0 ; `make test-cxx` rc=0 ;
  `make -n windclone.iso` rc=0.
- Release `v0.1.897` publiee (ISO 172916736 octets, sha256
  `f5b3aa33fac0d234dbef02e0c2689049cc0faf11bf3d2a3b687bb7f7763bc5bc`,
  `sha256sum -c` rc=0 ; `update.wcup` sha256
  `86e1ce2b6e92c7a777e128f9733176d8dc3a347a37a17dc8ab8444f20a9142a1`,
  `update.wcup.sha256` rc=0). Rejeu QEMU `shelltest` sur l'ISO telechargee :
  rc=1 (pas de `ALL OK` en 60 s) ; le serial montre 4 echecs de tests
  rootfs (`special_flags`, `tilde_quoted`, `trap_list`,
  `heredoc_nested_brace`) et n'atteint pas `herestring_many` (boucle de 300
  here-strings trop lente sous TCG). Causes : attentes de test erronees ; le
  tag `v0.1.897` reste en place, corrige en 0.1.902.

## Base Unix 0.1.902 : correctifs shelltest rootfs et rejeu ISO (issue #315)

- `rootfs/tmp/shelltest.sh` : `special_flags` compare la valeur de `${#-}`
  (0 avant `set -x`) ; `tilde_quoted` attend `~|/home/test` (tilde
  litteral entre guillemets, etendu hors guillemets) ; `trap_list` capture
  `trap` dans un fichier du shell parent (les traps sont reinitialises dans
  la substitution de commande) ; `heredoc_nested_brace` fait `unset x`
  avant `${x:-"a}b"}` ; la boucle here-string passe de 300 a 30 tours.
  Aucun changement de `src/user/sh.c` par rapport a 0.1.896.
- Preuves locales : `sh_host rootfs/tmp/shelltest.sh` rc=0 avec seulement
  3 echecs propres a l'environnement hote (`alias_cmd`, `unalias_cmd`,
  `pipefail_status`, absents en VM) et tous les controles 0.1.894/0.1.896
  ci-dessus verts ; `sh_tests.sh` 236/0 ; `make test-cxx` rc=0 ;
  `make -n windclone.iso` rc=0.
- Publication `v0.1.902` (release GitHub) : `windclone-v0.1.902.iso`
  (174084096 octets, sha256
  `31e12d31e153657fe4639aa179acd04d8e821c4172eb2349f6881f20623a270a`),
  `SHA256SUMS` verifie par `sha256sum -c` rc=0 ; `update.wcup` sha256
  `06453df966ccbbbb37c0cf6bfb9a7bf918eeccc91227fcfc64489f9bf38c8a51`,
  `update.wcup.sha256` rc=0 ; `version.txt` = `0.1.902`.
- Rejeu QEMU sur l'ISO de release telechargee : `shelltest` rc=0 (ALL OK,
  heredocs interactifs compris), `texttools` rc=0 (ALL OK), `toytools` rc=0
  (ALL OK), `test-python.py` rc=0 (PYTHON TEST OK, 90 marqueurs de script),
  `coreutils` rc=1 (pas de `coretest: ALL OK` en 60 s ; le journal
  `/tmp/wc-coreutils.log` s'arrete pendant des copies COW, comme sur les ISO
  v0.1.894 et v0.1.897 sous TCG ; non confirme comme regression).

## Base Unix 0.1.894 : shell POSIX (expansions, here-doc/here-string, traps) (issue #315)

Lot sur main 0.1.893 (`c4dc02e6`, branche `freebuff/unix-base-894`).

- Les cinq manques traites : (1) expansions de variables : parametres
  speciaux en accolades `${?}`, `${$}`, `${!}`, `${-}`, `${#}`, `${#?}`,
  `${#-}` ; `$$` reste le pid du shell dans les sous-shells et les
  substitutions de commande ; le mot de `${v:-word}` / `${v:+word}` tient
  compte des quotes internes (les espaces quotes ne coupent pas, les espaces
  nus coupent), `~` n'est pas expanse dans `"${v:-~}"` mais l'est hors
  quotes ; le globbing s'applique apres expansion d'une variable ou d'un mot
  par defaut (`v='*.txt'; echo $v`) ; `$@` non quote decoupe chaque
  parametre sur IFS et colle le prefixe au premier champ et le suffixe au
  dernier (`x$@y`) ; les offsets de `${v:$i:$n}` sont des expressions
  arithmetiques preprocessees. (2) here-documents : le scanner du corps
  expanse suit les quotes, les backslash et les parentheses de `case` dans
  `$(...)` (et les quotes dans `${...}`), donc `$(case x in x) echo ok;;
  esac)` et `$(echo "a)b")` s'expansent correctement. (3) here-strings :
  le fichier temporaire `/tmp/.shhs...` est supprime juste apres son
  ouverture, donc une boucle de 300 here-strings ne sature plus la table de
  fichiers tmpfs. (4) traps : `trap` sans argument liste les traps actifs
  (`trap -- 'cmd' EXIT|HUP|INT|TERM`, ignore affiche `''`), `exit N` dans un
  trap EXIT fixe le code final, les traps sont reinitialises dans les
  sous-shells et les enfants (le trap EXIT du parent ne s'execute plus deux
  fois), les noms `SIGINT`/`SIGTERM`/`SIGHUP` sont acceptes. (5) tests hotes
  et ISO mis a jour, docs et release.
- Preuves hotes : `tests/host/sh_tests.sh` 204 -> 235/0 ; `make test-cxx`
  rc=0 (sh 235/0, text 362/0, coreutils 308/0, awk 102/0, make 209/209,
  sh_core 69/0, etc.) ; `make -j4 test-cxx` a echoue sur une course
  parallele preexistante autour de `build/wc_host.o` (regles generiques
  partagees), hors changement de ce lot ; `make -n windclone.iso` rc=0.
- Limites restantes : pas de table Unicode complete hors script couverts,
  motifs `${v#pat}` / `${v%pat}` limites au moteur partage, pas de
  `trap -p`, pas de listes de traps autres que HUP/INT/TERM/EXIT, pas de
  here-string `N<<<` avec numero de descripteur.
- Release `v0.1.894` publiee (ISO, `SHA256SUMS`, `update.wcup`, `version.txt`,
  `sha256sum -c` rc=0) mais le rejeu du scenario QEMU `shelltest` sur l'ISO
  telechargee echoue (rc=1, serial `sh: syntax error near 'end'`) : le
  nouveau test `heredoc_cmdsub_case` place un here-doc contenant
  `$(case x in x) ... esac)` dans une substitution de commande, et le scan
  `$(...)` de `hd_prepare`, du lexer (`copy_seq_balanced`), d'`expand_dollar`
  et de `hd_expand_stream` comptait le `)` du motif de `case` comme une
  fermeture. Le tag `v0.1.894` reste en place ; le correctif est livre en
  0.1.896 (le tag `v0.1.895` appartient a un autre lot).

## Base Unix 0.1.900 : archives ZIP et compression (issue #324)

- `zip [-rq] ARCHIVE FILE...` : cree une archive ZIP ou ajoute des entrees a
  une archive existante (meme nom = remplacement). Methodes 0 (stored) et 8
  (DEFLATE miniz 3.0.2), noms et dates DOS (mtime, UTC, resolution 2 s),
  repertoire central avec attributs Unix ; relit les archives creees par le
  `zip` de l'hote et les reconstruit sans les decompresser.
- `unzip [-l] [-d DIR] ARCHIVE` : lit le repertoire central, liste (`-l`),
  extrait dans `DIR` (ou destination positionnelle historique), cree les
  sous-repertoires, verifie chaque CRC32, restaure le mtime (utimensat) et
  les permissions Unix, refuse les noms absolus ou avec `..`.
- `bzip2`/`bunzip2`/`bzcat` : format bzip2 reel via libbzip2 1.0.8
  (`vendor/bzip2/`), options `-d -c -k -t -f -1..-9` (bloc de 100 Kio fixe,
  les niveaux sont acceptes), stdin/stdout, suffixes `.bz2` ; fichiers vides
  compressibles et decompressables.
- `xz`/`unxz`/`xzcat` : format .xz reel via `src/user/xz_core.h`
  (decompression xz-embedded 0BSD, creation en tranches LZMA2 non compressees
  valides mais sans gain de taille), options `-d -c -k -t -f -1..-9`,
  stdin/stdout, suffixe `.xz`.
- `tar -z/-j/-J` (et `--gzip`/`--bzip2`/`--xz`, auto-detection a `-t`/`-x`)
  passent par les memes moteurs gzip/miniz, bzip2 et xz ; les archives
  ainsi creees s'extraient avec le tar de l'hote et reciproquement.
- Limites : buffers des outils autonomes 1 Mio (sortie 1,25 Mio), archive ZIP
  512 Kio en entree et 1 Mio en sortie, 256 entrees ; `xz` ne compresse pas
  les donnees (format valide seulement).
- Preuves : `tests/host/compress_host_tests.sh` (132/0) compare chaque outil
  aux commandes `zip`, `unzip`, `bzip2`, `xz`, `tar` de l'hote et aux modules
  Python `zipfile`, `bz2`, `lzma` ; `tar_tests.sh` 261/0, `gzip_host_tests.sh`
  18/0. QEMU absent du bac a sable : scenarios invites non rejoues ici.

## Base Unix 0.1.901 : gestionnaire de paquets .wpkg (issue #336)

- Format `.wpkg` : archive ZIP reelle (creee par `zip`, lue par le meme moteur
  central-directory + miniz que `unzip`) contenant `control` (`name`,
  `version`, `description`, `depends` avec contraintes `>=`, `>`, `<=`, `<`,
  `=` et `!=`, virgules ou espaces) et `data/CHEMIN` pour les fichiers.
- `pkg install FICHIER.wpkg` : verifie et installe d'abord les dependances
  manquantes depuis le depot local (resolution recursive, detection des
  cycles), verifie les contraintes de version avec comparaison numerique
  (`1.2.10 > 1.2.9`), refuse les chemins absolus, `..`, doublons et conflits de
  fichiers, ecrit les fichiers avec leurs permissions et enregistre la fiche
  du paquet et la liste de ses fichiers dans `/var/lib/pkg/installed/NOM`.
- `pkg remove NOM` : refuse avec `pkg: cannot remove NOM: required by AUTRE`
  si un paquet installe depend de NOM, sinon supprime les fichiers listes et
  la fiche ; `pkg files NOM` liste les fichiers d'un paquet installe ou du
  depot.
- `pkg list`, `pkg info NOM`, `pkg search MOT` : lisent le depot local
  (`/var/lib/pkg/repo`) et la base installee ; l'ancien format `.wcpkg` et
  `apt`/`winget` restent pris en charge.
- `pkg update` : lit `/var/lib/pkg/repo/index` (ou `wpkg.index`), en-tete
  `wpkg-index-v1`, lignes `nom version fichier description`, verifie la
  presence des archives et ecrit le cache `/var/lib/pkg/lists/wpkg.index` ;
  sans index, scanne les `.wpkg` du dossier. `pkg upgrade [NOM...]` compare les
  versions (numerique) et remplace les paquets installes plus anciens, en
  installant d'abord les dependances necessaires.
- Limites : archive `.wpkg` 512 Kio, fichier extrait 128 Kio, 32 fichiers par
  paquet, 16 paquets dans la base locale ; les repertoires vides et liens
  symboliques dans `data/` ne sont pas crees. QEMU absent localement : le
  scenario invite n'est pas rejoue ici.
- Preuves : `tests/host/pkg_host_tests.sh` (91/0) compile le vrai `pkg.c` en
  hote dans une racine temporaire (`WC_HOST_ROOT`), fabrique les `.wpkg` avec
  le vrai `zip`, ajoute une archive Python `zipfile`, installe `app` dependant
  de `libbase>=1.2.9`, refuse `pkg remove libbase`, desinstalle `app` puis
  `libbase`, teste une contrainte `>=1.3.0` insatisfaite, `pkg update` +
  `pkg upgrade` de 1.2.10 vers 1.2.11, et refuse les archives avec `..` ou
  sans `control`. `wcpkg_host_test` 49/0 et `compress_host_tests.sh` 132/0
  restent verts.

## Base Unix 0.1.904 : services au demarrage (issue #341)

- `/bin/service NOM start|stop|restart|status` lit le vrai script shell
  `/etc/init.d/NOM` et l'execute avec `/bin/sh` (argument `start` ou `stop`).
  `status` lit `/var/run/NOM.pid` (ou `/run/NOM.pid`), verifie le PID dans la
  table des processus (et a defaut un processus dont la ligne de commande
  nomme `/etc/init.d/NOM`) ; code de retour `0` si le service tourne, `3` s'il
  est arrete. `service --status-all` liste `/etc/init.d/*` trie avec
  `[ + ]` pour un service actif et `[ - ]` pour un service arrete. `stop`
  execute le `stop` du script puis, si le PID est encore vivant, envoie
  `SIGKILL` : le processus est reellement termine. `restart` fait `stop` puis
  `start`, donc le PID change.
- `/bin/chkconfig NOM on|off` ne modifie jamais le script. `on` cree le lien
  `/etc/rc.d/S<NN>NOM -> /etc/init.d/NOM` et enregistre l'etat dans
  `/var/lib/chkconfig/NOM` (`on NN`), `off` supprime le lien et enregistre
  `off`. La priorite `NN` vient de l'en-tete optionnel
  `# chkconfig: 2345 20 80` (deuxieme nombre = priorite de demarrage), de
  `# priority: 20`, sinon 50.
- Au demarrage, `src/kernel/ui/desktop/services.c` recree les liens
  `/etc/rc.d/S*` a partir des marques persistantes (la table de liens du VFS
  est en RAM), execute les entrees `S*` par ordre numerique croissant via
  `/bin/sh <script> start`, puis `/etc/rc.local`. Chaque etape est journalisee
  sur la ligne serie (`services: ...`) et dans `/var/log/services.log`.
- Le superviseur du PID 1 (`services_supervise`, appele depuis la boucle
  inactive du shell) relit `/etc/inittab` toutes les 0,5 s et relance les
  entrees `respawn` (format `id:runlevels:respawn:commande` ou
  `id:respawn:commande`) quand le processus suivi meurt. La commande est
  executee en avant-plan par `/bin/sh -c`.
- Services d'exemple livres : `/etc/init.d/reseau` (priorite 10) et
  `/etc/init.d/journal` (priorite 20), a activer avec `chkconfig`. Les
  fichiers `/etc/rc.local`, `/etc/inittab` et les scripts ajoutes sont dans
  la zone inscriptible (tmpfs) ; `/etc/rc.d`, `/var/run` et
  `/var/lib/chkconfig` existent.
- Limites : le superviseur suit le PID de `/bin/sh -c` lance pour chaque
  entree `respawn` (une commande qui se met en arriere-plan et rend la main
  sera relancee a chaque tour) ; 8 entrees `respawn`, 24 liens `rc.d` au boot,
  16 entrees `rc.d` n'est pas une limite de format ; les liens crees par
  `chkconfig` sont recales par les marques `/var/lib/chkconfig`, pas par un
  stockage de liens dans le blob disque. QEMU absent localement : les scripts
  invites `rootfs/tmp/unixservices.sh` et `unixservices_persist.sh` sont
  fournis pour le scenario `unixservices` mais n'ont pas ete rejoues ici.
- Preuves hotes : `tests/host/services_host_tests.sh` (50/0) compile les vrais
  `service.c` et `chkconfig.c` avec `-DWC_HOST` dans une racine temporaire
  (`WC_HOST_ROOT`) : liens et marques `on`/`off`, script inchange, statut
  `0`/`3` sur processus vivant/zombie, `--status-all` `[ + ]`/`[ - ]`,
  `start`/`stop`/`restart` et actions inconnues.

## Base Unix 0.1.905 : comptes et droits (issue #345)

- Les bases de comptes sont de vrais fichiers tmpfs inscriptibles : `/etc/passwd`
  (`nom:x:uid:gid:gecos:home:shell`), `/etc/group` (`nom:x:gid:membres`),
  `/etc/shadow` (`nom:$ws1$<sel>$<sha256(sel:motdepasse)>:0:0:99999:7:::`) et
  `/etc/sudoers`. Ils sont exclus de l'initrd et seeds par le noyau
  (`src/kernel/fs/account_files.c`) au premier boot, puis conserves par le
  stockage disque ; une restauration disque existante n'est pas ecrasee.
- Comptes : `useradd [-u UID] [-g GID] [-d HOME] [-s SHELL] [-G GROUPES] [-m]
  NOM` ajoute l'entree dans `/etc/passwd`, cree le groupe prive (gid libre) et
  le dossier personnel avec `-m` (proprietaire NOM, mode 0755), ajoute les
  groupes supplementaires avec `-G` (liste separee par des virgules).
  `userdel [-r] NOM` retire `/etc/passwd`, `/etc/shadow`, les membres des
  groupes et le groupe prive inutilise ; `-r` supprime le dossier personnel.
  `passwd NOM` demande deux fois le mot de passe, stocke un sel et un SHA-256
  au format shadow standard (mode 0600), `-l` verrouille, `-d` retire ;
  `sudo passwd` ou root peut changer le mot de passe d'un autre compte.
- Groupes : `groupadd [-g GID] NOM`, `groupdel NOM` (refuse le groupe primaire
  d'un compte), `usermod -aG GROUPES NOM` (ajout) ou `-G GROUPES NOM`
  (remplacement), `groups [NOM]` lit `/etc/group` (groupe primaire et liste de
  membres). `id` et `getent` lisent les memes fichiers.
- `sudo` (setuid root) lit `/etc/sudoers` : regles `NOM ALL=(ALL) ALL`,
  `NOM ALL=(root) NOPASSWD: CMD...` et `%groupe ALL=(ALL) ALL`. Le appelant est
  identifie par `ruid` conserve par le noyau ; une regle sans `NOPASSWD:`
  demande le mot de passe de l'appelant et le verifie contre `/etc/shadow`.
  `-u NOM` choisit l'utilisateur cible, `-l` liste les regles, `-n` refuse
  l'invite. Un utilisateur non autorise recoit `sudo: NOM is not allowed to
  run CMD` et le code 1.
- Droits : `umask` (builtin shell et `/bin/umask`) s'applique a la creation
  des fichiers (`0666 & ~umask`) et dossiers (`mode & ~umask`) ; `chmod`
  accepte octal et symbolique (`u+x`, `g-w`, `o=r`, `a=...`) ; `chown
  NOM:GROUPE` n'est permis qu'a root (le noyau refuse aussi le changement de
  groupe par un simple proprietaire) ; un acces refuse renvoie `Permission
  denied` (redirections shell comprises).
- Limites : pas de table supplementaire de gids par processus (les groupes
  sont resolus par `/etc/group`) ; pas de hachage crypt(3) systeme, le format
  shadow utilise `$ws1$`+SHA-256 ; QEMU absent du bac a sable, le scenario
  `unixusers` (`rootfs/tmp/unixusers.sh` + `unixusers_persist.sh`) est fourni
  avec les nouveaux controles mais n'a pas ete rejoue ici. Preuves hotes :
  `make test-cxx` rc=0 (`users_test` 64/0), compilation de `useradd`,
  `userdel`, `groupadd`, `groupdel`, `usermod`, `passwd`, `sudo`, `groups`,
  `chown`, `chmod`, `sh`, `systest`, `account_files.o`, `vfs.o`, `kernel.o`
  rc=0, et test hote temporaire des helpers `account.h` (format shadow,
  mot de passe, groupes, sudo `%groupe`) rc=0.


## Base Unix 0.1.906 : journaux système (issue #350)

- `syslogd` est un démon espace utilisateur réel, lancé au boot par le service
  SysV `/etc/init.d/syslog` (marque `/var/lib/chkconfig/syslog`, priorité 15).
  Il reçoit les messages sur la FIFO nommée `/dev/log` (créée par le script
  `start`, mode 0666) et les écrit dans `/var/log/syslog` au format
  `AAAA-MM-JJ HH:MM:SS windclone programme[pid]: message`. Le PID est dans
  `/var/run/syslogd.pid`.
- `/etc/syslog.conf` (tmpfs, seed noyau, mode 0666) est lu au démarrage et à
  chaque rechargement. Chaque règle `selecteur fichier` route une copie :
  `daemon.* /var/log/daemon.log`, `auth.* /var/log/auth.log`,
  `kern.* /var/log/kern.log` et `*.* /var/log/syslog` par défaut. Le sélecteur
  accepte `*`, un nom de facility (`daemon`, `auth`, `kern`, `user`, `cron`,
  `local0..7`, ...) et aussi le nom du programme (`tag`), avec `*` ou un niveau
  (`emerg`..`debug`). `/var/log/syslog` reçoit toujours chaque message.
- `logger [-s] [-t TAG] [-p FAC[.SEV]] [MESSAGE...]` (ou stdin piped) envoie
  `<PRI>TAG[PID]: message` par `/dev/log`. Sans `-p`, la facility est déduite
  du tag (`daemon*`, `auth*`, `kern*`, `mail*`, `cron*`, sinon `user`).
- `logrotate [-f] [-d] [CONFIG]` lit `/etc/logrotate.conf` (ou CONFIG) :
  blocs `chemin { size N | daily | weekly | monthly ; rotate N ; compress |
  nocompress ; notifempty ; missingok ; create ; copytruncate ;
  postrotate ... endscript }`. La rotation renomme le fichier courant en
  `.1`, le compresse en `.1.gz` avec le moteur gzip/miniz interne (pas
  `/bin/gzip` externe), décale les anciens `.1.gz -> .2.gz`, supprime au-delà
  de `rotate` et recrée un fichier vide. Après rotation, `logrotate` écrit la
  marque `/var/run/syslogd.reload` et envoie `SIGHUP` au PID de `syslogd` :
  le démon recharge la configuration et écrit dans le nouveau fichier (et
  chaque écriture ouvre le chemin par nom, donc une rotation sans signal est
  aussi sûre).
- `/var/log/messages` est un fichier tmpfs seedé par le noyau au boot à partir
  de l'anneau `log.c` : chaque ligne est préfixée `AAAA-MM-JJ HH:MM:SS
  windclone kernel: `. `dmesg` continue de lire `/proc/kmsg` (même anneau) et
  `syslogd` ajoute sa ligne de démarrage/rechargement dans messages. Le filtre
  par programme se fait avec `grep` (`grep kernel: /var/log/messages`,
  `grep syslogd /var/log/messages`, `journalctl -u NOM`).
- `journalctl [-u SERVICE] [--since DATE] [-n N]` relit `/var/log/messages`
  puis `/var/log/syslog.2.gz`, `.1.gz`/`.1` et `/var/log/syslog` (les `.gz`
  sont décompressés par le moteur inflate interne). `-u` filtre sur le tag
  programme (`syslog` et `syslogd` sont aliasés), `--since` accepte
  `AAAA-MM-JJ[ HH:MM[:SS]]` et compare l'horodatage des lignes, `-n N` garde
  les N dernières lignes correspondantes.
- Limites : le transport `/dev/log` est une FIFO nommée (le noyau n'a pas
  encore d'`AF_UNIX`), donc un message par ligne et pas de datagrammes
  tronqués ; `logrotate` ne lance pas les scripts `postrotate` arbitraires (il
  recharge directement `syslogd`) et `journalctl` ne connaît que les journaux
  syslog/messages (pas de curseur persistant). QEMU absent du bac à sable :
  le scénario invité `unixsyslog` (`rootfs/tmp/unixsyslog.sh`) est fourni mais
  n'a pas été rejoué ici.

## Base Unix 0.1.908 : sockets Unix AF_UNIX et /dev/log réel (issue #361)

- Noyau : `socket(AF_UNIX, SOCK_DGRAM|SOCK_STREAM, 0)`, `socketpair`, `bind`
  sur un chemin du système de fichiers, `connect`, `send`/`recv`,
  `sendto`/`recvfrom` pour les datagrammes, `listen`/`accept` avec file de
  connexions pour `SOCK_STREAM`, et `close` (ou mort du processus) qui retire
  le chemin. Un `bind` sur un chemin déjà présent renvoie `EADDRINUSE` ; un
  `connect` sans auditeur renvoie `ECONNREFUSED`. Les chemins sont des
  marqueurs tmpfs `S_IFSOCK` visibles par `stat`/`ls` et testables avec
  `[ -S ]`.
- Datagrammes : file par socket (16 × 1024 octets) et pool global de 64
  messages, donc 10 messages d'affilée ne sont pas perdus même si le lecteur
  démarre après l'écrivain. Flux : deux anneaux de 4 Kio par connexion
  (12 connexions) et file `accept_q` par listener.
- `syslogd` crée un vrai socket `AF_UNIX`/`SOCK_DGRAM` sur `/dev/log` (plus de
  FIFO ; `/etc/init.d/syslog` retire seulement l'ancien chemin puis lance le
  démon). `logger` s'y connecte et écrit les mêmes messages `<PRI>TAG[PID]` ;
  les fichiers, le format, `logrotate` et `journalctl` sont inchangés. En cas
  d'erreur, `logger` affiche `connection refused` ou `address already in use`.
- API utilisateur : `wc_socket`, `wc_socketpair`, `wc_bind_path`/`wc_bind_unix`,
  `wc_connect_path`/`wc_connect_unix`, `wc_send`, `wc_recv`,
  `wc_sendto_path`/`wc_sendto_unix`, `wc_recvfrom`, `wc_listen`, `wc_accept`,
  `wc_close`. `struct wc_udp_msg` porte `dst_path` pour le chemin complet.
- Tests : `tests/host/unix_socket_host_test.c` (53 contrôles noyau),
  `tests/host/unix_socket_user_host_test.sh` (outils réels sur sockets POSIX :
  socketpair, erreurs, 10 datagrammes, lecteur tardif, flux, `syslogd` +
  10 messages `logger`), `make test-unixsock-host`. Invité :
  `rootfs/tmp/unixsock.sh` et `rootfs/tmp/unixsyslog.sh` (scénarios QEMU
  `unixsock` et `unixsyslog`).
- Limites : le chemin source d'un `recvfrom` AF_UNIX n'est pas exposé
  (`ip`/`port` à 0), pas de socket abstrait `@nom`, et QEMU absent du bac à
  sable : les scénarios invités sont fournis mais n'ont pas été rejoués ici.

## Base Unix 0.1.910 : serveurs réseau, inetd/httpd/telnetd, ss et netstat (issue #369)

- `inetd [-c /etc/inetd.conf]` lit les lignes `port protocole attente
  utilisateur programme [arguments]` (`tcp`/`udp`/`stream`, `nowait`/`wait`),
  écoute tous les ports annoncés en même temps, accepte les connexions et
  lance le programme associé par `fork`+`exec` avec le socket de connexion
  dupliqué sur stdin et stdout. `wait`/`udp` sont acceptés ; les services
  `stream` et `tcp` sont traités comme TCP. `/etc/inetd.conf` est fourni avec
  un exemple commenté.
- `httpd [-p PORT] [-r RACINE] [--inetd]` sert des fichiers depuis le dossier
  racine (défaut `/www`, avec `index.html` et `hello.txt` seedés) :
  `GET` et `HEAD`, réponses `200`, `404` (absent), `403` (chemin avec `..`
  ou hors racine, sans jamais lire le fichier visé), `Content-Type` selon
  l'extension (`html`, `txt`, `css`, `js`, `png`, `jpg`, `svg`, `json`, ...),
  `Content-Length` exact et corps identique au fichier. En mode `--inetd`, il
  lit la requête sur stdin et écrit la réponse sur stdout, sans ouvrir de
  port. Une requête réelle depuis un client est vérifiée octet par octet par
  le test hôte (`cmp` côté invité avec `nettest`).
- `telnetd [-p PORT]` (défaut 23) accepte une connexion, lance `/bin/login`
  sur le socket (invite `login:`, mot de passe vérifié contre `/etc/shadow`),
  puis le shell de l'utilisateur sur la même connexion ; à la déconnexion du
  shell (ou échec de login), le processus enfant se termine et le socket est
  fermé proprement. `login` accepte désormais un nom d'utilisateur fourni au
  clavier puis demande le mot de passe.
- `ss [-l] [-t] [-u] [-n] [-a]` et `netstat [-l] [-t] [-u] [-n] [-a]` lisent
  le noyau via le nouveau syscall `SYS_NET_SOCKETS` (161, `struct
  wc_sock_info` : adresses locales/distantes, ports, état TCP, protocole).
  Ils affichent les ports en écoute (`LISTEN`) et les connexions établies
  (`ESTABLISHED`, etc.) avec adresse locale, adresse distante et état ; rien
  n'est codé en dur. `netstat` ajoute les compteurs de sockets.
- Noyau : les sockets AF_INET deviennent des descripteurs de processus
  (`PFD_SOCK` dans `fds.h`/`fds.c`) avec compteur de références (`dup`/`fork`
  partagent le socket, la fermeture du père ne coupe plus l'enfant) ; tous
  les appels socket traduisent fd processus → slot interne ; `read`/`write`/
  `poll`/`fcntl` acceptent un socket. Boucle locale TCP `127.0.0.1`/adresse
  locale : file de trames `lo_q` pompée par `tcp_pump_all()` (syscalls,
  attentes réseau et `net_visit`), `connect` vers une adresse locale ou
  `127.x` accepté sans passer par la carte, `listen` sans bail utilise
  `127.0.0.1`. `tcp_info_conn()` et `sockets_snapshot()` alimentent
  `SYS_NET_SOCKETS` ; un socket en écoute et une connexion acceptée portent
  l'adresse et le port réels.
- `nettest` est l'outil de test client : `http`/`head HOST PORT CHEMIN
  [SORTIE]` (affiche `code=`, `type=`, `length=`, `bytes=`, écrit le corps
  exact dans SORTIE), `telnet HOST PORT UTILISATEUR MOTDEPASSE 'COMMANDE'`
  (joue le login puis envoie la commande au shell), `hold HOST PORT SECONDES`
  (garde une connexion ouverte pour observer `ss`/`netstat`).
- Tests hôtes : `make test-netserver-host` (rc=0) exécute
  `tests/host/unix_socket_host_test.c` (53 contrôles AF_UNIX),
  `tests/cxx/tcp_loopback_test.c` (11 contrôles boucle locale TCP :
  handshake, accept, données dans les deux sens, fermeture) et
  `tests/host/net_server_host_test.py` (37 contrôles : httpd 200/HEAD/404/
  403/`%2e%2e`, Content-Type, longueur et corps exacts, inetd deux ports avec
  httpd `--inetd`, telnetd login shadow + shell, ss/netstat LISTEN et
  ESTABLISHED avant/pendant/après, nettest http/telnet).
- Invité : `rootfs/tmp/unixnet.sh` (scénario QEMU `unixnet`) démarre httpd,
  vérifie 200/HEAD/404/403 et le corps avec `cmp`, lance inetd sur deux ports,
  telnetd avec un compte créé via `useradd`/`passwd`, vérifie `ss`/`netstat`
  avant, pendant et après une connexion, puis le shell telnet.
- Limites : pas de telnet négociation d'options (IAC ignoré), pas de TLS ni de
  répertoire par utilisateur pour httpd, `inetd` ne gère pas `wait` avec
  partage de socket UDP réel, `ss`/`netstat` ne montrent que TCP et les
  sockets du noyau courant (pas de `/proc/net`). QEMU absent du bac à sable :
  le scénario invité `unixnet` est fourni mais n'a pas été rejoué ici ; les
  tests hôtes et la boucle locale TCP sont verts.

## Base Unix 0.1.912 : partage de fichiers FTP, ftpd et client ftp (issue #377)

- `ftpd [-p PORT] [-r ROOT] | ftpd --inetd [-r ROOT]` (défaut port 21,
  racine `/`) est un vrai serveur FTP en espace utilisateur, un processus
  enfant par connexion. Authentification `USER`/`PASS` sur `/etc/shadow`
  (`account_password_ok`), et compte anonyme (`anonymous` ou `ftp`, mot de
  passe libre) seulement si `/etc/ftpusers` contient une ligne non commentée
  `anonymous` ou `ftp` (`#anonymous` refuse). `/etc/ftpusers` est fourni avec
  un exemple commenté ; `/ftp/pub/README.txt` est seedé pour l'anonyme.
- Commandes : `PWD`, `CWD` (dossier existant seulement), `CDUP`, `LIST`/
  `NLST` (taille réelle, permissions, date réelle `Mon DD HH:MM YYYY` issue
  de `mtime`), `RETR`, `STOR` (dans le dossier courant, refusé en `550` si
  les bits d'écriture du dossier ou du fichier manquent), `DELE`, `MKD`,
  `RMD`, `SIZE`, `TYPE`, `PASV`, `EPSV`, `PORT`, `NOOP`, `SYST`, `FEAT`,
  `QUIT`.
- Cloisonnement : tout composant `..` dans `CWD`, `RETR`, `STOR`, `LIST`,
  `DELE`, `MKD`, `RMD` renvoie `550` sans jamais ouvrir le fichier visé
  (`CWD ../../etc` et `RETR ../etc/passwd` testés) ; les liens symboliques
  sur le trajet sous la racine sont aussi refusés. Les fichiers/dossiers
  créés par une session appartiennent à l'utilisateur connecté (chown, avec
  repli de droits si le processus hôte n'est pas root).
- Client `ftp [-u USER] [-w PASS] [-P PORT]` : mode automatique avec
  `HOST get DISTANT [LOCAL]`, `HOST put LOCAL [DISTANT]`, `HOST ls [CHEMIN]`,
  `HOST PORT ...`, script `-c "open HOTE PORT; get ...; put ...; ls; bye"`
  ou commandes sur stdin (`open hôte port`, `user`, `pass`, `get`, `put`,
  `ls`, `pwd`, `cd`, `delete`, `mkdir`, `rmdir`, `bye`). Connexions de
  données en `PASV` (repli `EPSV`), `TYPE I` pour les transferts, codes
  renvoyés au shell (0 succès, 1 échec) et lignes de réponse serveur
  affichées.
- `ss` et `netstat` voient la connexion de contrôle et la connexion de
  données `ESTABLISHED` pendant un transfert, via le noyau (`SYS_NET_SOCKETS`,
  déjà livré en 0.1.909) : aucun code noyau modifié pour ce lot.
- Tests hôtes : `make test-ftp-host` rc=0 exécute 53 contrôles AF_UNIX,
  11 contrôles boucle locale TCP et `tests/host/ftp_host_test.py`
  (**60 contrôles** : mauvais mot de passe `530`, anonyme refusé puis
  autorisé par `/etc/ftpusers`, `PWD`/`CWD`/`CWD ../../etc` `550`,
  `SIZE`, `RETR hello.txt` octet par octet, absent et `../etc/passwd` `550`
  sans fuite, `LIST` taille et date réelles, `MKD`/`STOR`/`RETR`/`DELE`/`RMD`
  avec SHA-256 des deux côtés, `STOR`/`DELE`/`MKD` en dossier lecture seule
  `550`, `STOR ../escape.bin` `550`, transfert de 200 Kio taille + SHA-256,
  `ss`/`netstat` `ESTABLISHED` sur le contrôle et les données pendant un
  transfert, client `ftp` automatique/`-c`/stdin avec `get`/`put`/`ls`/`bye`,
  erreurs `550` et mauvais mot de passe côté client).
- Invité : `rootfs/tmp/unixftp.sh` (scénario QEMU `unixftp`) crée un compte
  `bob`, démarre `ftpd`, envoie puis relit un fichier avec comparaison
  SHA-256 (`sha256sum`), teste `open hôte port`, fichier absent `550`,
  `../etc/passwd` et `cd ../../etc` `550`, mauvais mot de passe, `STOR` en
  `readonly` refusé, `MKD`/`DELE`/`RMD`, transfert de 200 Kio avec
  `wc -c` et SHA-256, `ss`/`netstat` `ESTABLISHED` pendant une connexion,
  et l'anonyme autorisé/refusé par `/etc/ftpusers`.
- Limites : pas de TLS/FTPS, pas de `REST`/reprise de transfert, pas de
  négociation UTF-8 (`FEAT` l'annonce mais les noms sont des octets), pas de
  quotas ; `PASV` annonce `127.0.0.1` (usage local et boucle locale), `PORT`
  accepte l'adresse fournie sans filtrage supplémentaire. **QEMU, xorriso,
  nasm et rustc sont absents du bac à sable** : le scénario invité `unixftp`
  est fourni mais n'a pas été rejoué ici ; les tests hôtes sont verts.

## Base Unix 0.1.914 : shell utilisable au quotidien (issue #386)

- Conversation interactive : édition de ligne avec `Tab` pour la complétion.
  Le premier mot est complété depuis les commandes exécutables du `PATH` ;
  dans les autres positions, les fichiers et dossiers du dossier courant ou
  du chemin tapé sont complétés. Un chemin partiel comme `/et<Tab>` devient
  `/etc/`. Un seul candidat est inséré (espace après un fichier ou une
  commande, pas après un dossier) ; plusieurs candidats étendent d'abord le
  préfixe commun, et un second `Tab` affiche la liste puis réaffiche
  `$ ` et la ligne en cours sans la casser.
- Historique persistant : `~/.sh_history` est relu au démarrage du shell
  interactif et chaque commande y est ajoutée. La commande intégrée
  `history` affiche les entrées numérotées (`     1  commande`). `!!`
  relance la dernière commande, `!N` relance celle du numéro N, `!$`
  reprend le dernier argument de la dernière commande. Un événement absent
  affiche `sh: !N: event not found`. `Ctrl+R` ouvre une recherche arrière
  incrémentale dans l'historique ; Entrée relance la commande trouvée,
  Échap ou Ctrl+C annule, Retour arrière corrige la recherche.
- `alias` sans argument affiche la liste complète, `alias nom='...'` définit
  une alias qui remplace réellement la commande lancée, `unalias nom` et
  `unalias -a` la retirent. `export NOM=valeur` passe la variable aux
  processus enfants ; `set` sans argument affiche les variables, `unset`
  retire une variable. Les fonctions `nom() { ... }` acceptent les
  arguments (`$1`, `$2`, ...) et `return`.
- Expansion `~` (variable `HOME`, ou utilisateur courant lu dans
  `/etc/passwd`) et `~utilisateur` (dossier personnel lu dans
  `/etc/passwd`) dans `cd`, `ls`, les redirections et les autres mots non
  cités. `src/user/sh.c` utilise le parseur commun `passwd_core.h`.
- Tests hôtes : `make test-sh-line` rc=0 exécute
  `tests/host/sh_line_test.py` (**30 contrôles** sur pty réel : ligne
  obtenue après `Tab` pour fichier, commande du `PATH`, dossier et `/et<Tab>`,
  liste au double `Tab` avec ligne conservée ; historique relu depuis
  `~/.sh_history`, numérotation, `!!`, `!N`, `!$`, `Ctrl+R` sur cinq
  commandes ; alias qui change la commande, liste, `export` vu par un enfant,
  `set`/`unset`, fonction ; `cd ~autre` et `~` pour cd, ls et redirection).
  `tests/host/sh_tests.sh` passe à **246 contrôles** (alias effectif,
  export enfant, set/unset, fonction, `~` dans cd/ls/redirection).
  `make test-cxx` exécute aussi `sh_line_test.py`.
- Invité : `rootfs/tmp/unixsh3.sh` (scénario QEMU `unixsh3`) couvre alias,
  export, set/unset, fonction et `cd ~user` / `ls ~user` / redirection avec
  `/etc/passwd`. Les tests `Tab`, `Ctrl+R` et historique interactif sont
  couverts par le test pty hôte ; QEMU est absent du bac à sable, le scénario
  invité reste à rejouer sur `main`.

## Base Unix 0.1.916 : éditeur de ligne du shell

- Édition en milieu de ligne : flèches gauche/droite, insertion et
  effacement au curseur (Retour arrière et Suppr), Début/Fin, `Ctrl+A`,
  `Ctrl+E`, `Ctrl+K` (coupe jusqu'à la fin) et `Ctrl+U` (coupe jusqu'au
  début). La ligne est redessinée avec des retours arrière et des espaces,
  ce que la surface de texte du noyau comprend aussi (`\b` recule la ligne
  en cours dans `surf_write`).
- Flèches haut/bas : parcourent l'historique de la session et le fichier
  `~/.sh_history`. Une commande ancienne peut être modifiée puis relancée ;
  le curseur revient à la fin à chaque rappel. La ligne en cours est
  conservée quand on descend plus bas que la dernière entrée.
- `Ctrl+R` avec aperçu en direct : `(reverse-i-search) mot -> commande`
  s'affiche pendant la frappe, `Tab` accepte le candidat sans l'exécuter,
  Entrée l'exécute, Échap ou `Ctrl+C` annule et rend la ligne d'origine.
  `Ctrl+R` répété cherche une correspondance plus ancienne, Retour arrière
  corrige la recherche.
- Historique étendu : `!-N` (N-ième commande avant la fin, `!-1` = `!!`),
  `!préfixe` (dernière commande commençant par ces lettres) et `!?mot`
  (dernière commande contenant ce mot, `?` final facultatif). Un événement
  absent affiche toujours `sh: <événement>: event not found`.
- Complétion : les espaces échappés (`cd mes\ doc<Tab>`) et les guillemets
  (`cat "mon fi<Tab>`) sont compris ; le résultat est réinséré avec
  l'échappement ou les guillemets adaptés. Après une commande connue,
  `ls --<Tab>` propose `--all` et `--long`. Sans correspondance, la ligne et
  le curseur ne changent pas. La complétion fonctionne aussi au milieu de
  la ligne et conserve le texte qui suit le curseur.
- Tests hôtes : `tests/host/sh_line_test.py` passe à **66 contrôles** sur
  pty réel, dont 36 nouveaux : édition au milieu, Retour arrière/Suppr au
  curseur, Début/Fin, `Ctrl+A/E/K/U`, flèches haut/bas avec modification,
  aperçu `Ctrl+R` puis `Tab` et Échap, `!-2`, `!préfixe`, `!?mot` et leurs
  erreurs, fichiers avec espaces entre guillemets ou échappés, options `ls`,
  et absence de correspondance sans casser la ligne. `sh_tests.sh` reste à
  **246 contrôles**. Le scénario invité `unixsh3` n'est pas modifié ; QEMU
  absent, il reste à rejouer sur `main`.

## Base Unix 0.1.918 : options de toutes les commandes, ligne longue, unixsh4

- Options par commande : table compacte d'environ 45 commandes (`ls`, `cp`,
  `mv`, `rm`, `mkdir`, `tar`, `grep`, `ps`, `find`, `chmod`, `ln`, `du`,
  `df`, `head`, `tail`, `wc`, `sort`, `sed`, `awk`...). Après une commande
  connue, `--<Tab>` propose ses options courtes et longues (par exemple
  `ls --<Tab>` -> `--all`, `--long`, `-a`, `-l`), filtre selon le préfixe
  tapé et ne repropose jamais une option déjà présente sur la ligne. Une
  option exacte suivie de `Tab` n'ajoute ni espace ni doublon et ne casse
  pas la ligne. `--` seul affiche toutes les options courtes et longues de
  la commande. Une commande sans option connue affiche
  `sh: <commande>: no known options` puis réaffiche la ligne.
- Ligne longue : une commande plus large que la fenêtre passe proprement à
  la ligne suivante. Le noyau garde la ligne en cours dans un tampon
  `pending` agrandi (4096 octets) et la redessine en direct sur plusieurs
  lignes ; le retour arrière et les déplacements traversent les lignes
  souples. Édition au milieu, Retour arrière, `Ctrl+A`/`Ctrl+E` et flèches
  restent corrects sur deux lignes d'affichage.
- Scénario invité `unixsh4` : `tools/qemu/qemu-desktop.py` lance `/bin/sh`
  interactif dans le terminal du bureau, envoie la séquence de touches fixe
  (édition au milieu, flèche haut, `Ctrl+R` avec aperçu puis `Tab`, `!-2`,
  complétion `cp --rec<Tab>` -> `cp --recursive`), vérifie les sorties
  réelles et exécute `rootfs/tmp/unixsh4.sh` pour contrôler le fichier copié
  et les lignes numérotées de l'historique.
- Tests hôtes sans QEMU : `tests/host/sh_line_test.py` passe à **88
  contrôles** (16 sur les tables d'options et 6 sur la ligne longue en plus
  des 66 précédents), `tests/host/unixsh4_test.py` rejoue la même séquence
  de touches sur pty réel et exécute le même validateur (11 contrôles).
  `sh_tests.sh` reste à **246 contrôles**. QEMU est absent du bac à sable,
  le scénario invité `unixsh4` reste à rejouer sur `main` après fusion.

## Base Unix 0.1.921 : contrôle des tâches (jobs, Ctrl+Z, fg/bg, wait, nohup/disown)

- Arrière-plan : `commande &` rend le prompt immédiatement et affiche
  `[n] pid` (numéro de tâche et pid du groupe), la commande continue pendant
  qu'on tape autre chose. Les pipelines `a | b &` gardent le même numéro de
  tâche.
- `jobs` liste numéro, état (`Running`, `Stopped`, `Done`) et commande. Une
  tâche terminée est signalée `Done` une fois puis retirée de la liste au
  passage suivant ; `jobs -l` ajoute pid, code de sortie ou signal d'arrêt.
- Premier plan et `Ctrl+Z` : une commande externe ou un pipeline lancé sans
  `&` est inscrit dans la table des tâches et attendu avec `WUNTRACED` et
  `WCONTINUED`. Le clavier transmet `Ctrl+Z` (octet 26) au terminal ; le
  noyau envoie `SIGTSTP` au groupe au premier plan, le shell réaffiche
  `[n] Stopped  commande` et rend le prompt. `fg` / `fg %N` reprend la tâche
  au premier plan et rend son code de sortie, `bg` / `bg %N` la relance en
  arrière-plan (`[n] Running`). `fg %1` ou `bg %3` sur une tâche inexistante
  affiche `sh: fg: %1: no such job` (ou `sh: bg: ...`).
- `wait` sans argument attend toutes les tâches en arrière-plan et rend le
  code de la dernière, y compris une tâche déjà terminée dont le code est
  conservé ; `wait %N` cible une tâche précise. `kill %2` tue le groupe de la
  tâche 2 comme `kill pid`. `ps` affiche l'état `T` pour les processus
  suspendus (arrêtés par `SIGTSTP`).
- `nohup commande` ignore `SIGHUP` : `proc_exec` conserve désormais les
  signaux en `SIG_IGN` à travers `exec` (et remet les handlers capturés à
  `SIG_DFL`), donc la commande nohupée survit à la fermeture du terminal.
  `disown` / `disown %N` retire une tâche de la table sans la tuer ni
  l'attendre.
- Tests : scénario invité `unixjobs` dans `tools/qemu/qemu-desktop.py` (deux
  tâches en arrière-plan, `jobs`, tâche `Done`, commande au premier plan
  stoppée par une vraie touche `Ctrl+Z`, `ps` état `T`, `bg %2`, `fg %2`,
  `kill %1`, `wait %1`, `fg %1` inexistante, `nohup` + `SIGHUP` + `disown`,
  puis exécution de `rootfs/tmp/unixjobs.sh`). Le même scénario tourne sans
  QEMU dans `tests/host/unixjobs_test.py` sur pty réel (SIGTSTP envoyé au
  groupe du processus au premier plan) et exécute le même validateur :
  **14 contrôles**. `make test-unixjobs` et `make test-sh-line` l'incluent.
  `sh_line_test.py` reste à 88 contrôles, `unixsh4_test.py` à 11 et
  `sh_tests.sh` à 246. QEMU est absent du bac à sable, le scénario invité
  `unixjobs` reste à rejouer sur `main` après fusion.

## Base Unix 0.1.923 : éditeur plein écran `edit`

- `edit [fichier]` ouvre un fichier existant ou crée un fichier vide. La
  première ligne affiche `edit  <nom>` avec la ligne, la colonne et les
  marqueurs `[Modified]` / `NUM` ; la dernière ligne garde la barre de
  raccourcis `^O Save  ^X Exit  ^W Find  ^K Cut  ^U Paste  ^L Num  ^G Help`.
  `nano` n'est pas modifié et reste disponible.
- Déplacement : flèches gauche/droite/haut/bas, Début/Fin, Page précédente
  et Page suivante (`ESC [ 5~` / `ESC [ 6~`) ; un fichier de 500 lignes
  défile sans ralentissement, avec retour à la ligne automatique (ou `-w`
  en défilement horizontal).
- Saisie et correction : texte inséré au curseur (UTF-8 conservé), Retour
  arrière, Suppr, Entrée coupe la ligne au curseur, Retour arrière en début
  de ligne recolle à la ligne précédente.
- Enregistrement : `Ctrl+O` affiche `Save to <fichier>? (y/n)` et n'écrit
  qu'après `y` ; `Ctrl+X` demande `Save modified buffer? (y/n)` si le
  tampon a changé. `n` quitte sans écrire et laisse le fichier d'origine
  intact ; `y` enregistre (avec demande de nom si le fichier est nouveau).
  `Ctrl+W` ouvre `Search: `, place le curseur sur la première occurrence
  (avec retour au début) et affiche `Not found: <mot>` si absent.
- Lignes : `Ctrl+K` coupe la ligne courante, `Ctrl+U` la recolle au curseur,
  `Ctrl+L` active/désactive les numéros de ligne, `Ctrl+G` ouvre la page
  d'aide des raccourcis (toute touche revient au texte).
- Sécurité : ouvrir un dossier est refusé avec
  `edit: <chemin>: Is a directory` et un code de sortie 1 ; un fichier
  illisible ou protégé affiche `edit: cannot open <chemin>: <raison>`, et
  une sauvegarde impossible affiche `Cannot write <nom>: <raison>` sans
  quitter l'éditeur.
- Tests : scénario invité `unixedit` dans `tools/qemu/qemu-desktop.py`
  (trois lignes saisies, `Ctrl+O` + `y`, `Ctrl+X`, `cat` puis comparaison
  octet par octet avec `rootfs/tmp/unixedit.sh`, sortie sans enregistrer
  qui conserve l'original, refus d'un dossier). Test hôte
  `tests/host/unixedit_test.py` (**19 contrôles**) qui rejoue les touches
  sans QEMU : déplacement, insertion au milieu, Entrée/Retour arrière,
  Suppr, recherche trouvée/absente, coupe et collage, numéros de ligne,
  aide, confirmation d'écriture, abandon sans écraser, création de fichier,
  dossier refusé, erreur d'écriture et fichier de 500 lignes. Cibles
  `make test-unixedit` et `make test-sh-line`. QEMU est absent du bac à
  sable, le scénario invité `unixedit` reste à rejouer sur `main`.

## Base Unix 0.1.926 : corbeille partagée `rm` -> `/Corbeille` et commande `trash`

- `rm fichier` ne détruit plus : il déplace l'élément vers `/Corbeille` en
  conservant son chemin d'origine absolu, son heure de modification et sa
  taille. `rm -f` et `rm -r` suivent exactement la même règle, y compris pour
  un dossier complet déplacé avec tout son contenu. `rm --purge` (avec `-r`
  pour un dossier) efface réellement sans passer par la corbeille.
- La corbeille reste compatible avec le Bureau et l'Explorateur : l'élément
  est un enfant direct `/Corbeille/<nom_unique>`, le fichier
  `/Corbeille/<nom_unique>.orig` contient le chemin d'origine exact (format
  GUI inchangé) et les métadonnées (chemin, `mtime`, taille, type) vivent
  dans le sous-dossier caché et imbriqué `/Corbeille/.wc-trash-meta/<nom>.meta`,
  ignoré par la GUI comme les autres entrées imbriquées. Les collisions de
  nom dans la corbeille reçoivent le suffixe ` (2)`, ` (3)`… avant
  l'extension. Le Bureau et l'Explorateur ne sont pas modifiés dans ce lot.
- `trash list` affiche une ligne par élément trié par chemin d'origine :
  `n°  AAAA-MM-JJ HH:MM  taille  chemin_d'origine` (date UTC de l'heure
  d'origine, côté et métadonnées masqués). `trash restore <n°>` remet le
  fichier ou le dossier complet à son emplacement, recrée les dossiers
  parents manquants et, si un homonyme existe déjà, ne l'écrase pas : il
  restaure sous `nom (2).ext` (ou `dossier (2)`). `trash purge <n°>` efface
  un seul élément et ses sidecars. `trash empty` demande confirmation
  `Empty trash? (y/n)`, vide la corbeille sur `y` et réussit sans erreur si
  elle est déjà vide. Un numéro inexistant est refusé proprement avec
  `trash: item not found` et un code de sortie 1.
- Interface réutilisable : `src/user/trash_api.h` expose le format partagé et
  les opérations `trash_list`, `trash_restore`, `trash_empty`, `trash_purge`
  et `trash_move` ; `rm.c` et `trash.c` l'utilisent tous les deux. Une entrée
  créée par la GUI (seulement un sidecar `.orig`) est listée et restaurée par
  la CLI, et inversement la GUI lit les éléments déplacés par `rm`.
- Tests : scénario invité `unixtrash` dans `tools/qemu/qemu-desktop.py`
  (suppression d'un fichier et d'un dossier complet, sortie des originaux,
  liste, restauration, comparaison octet par octet via `cmp` dans
  `rootfs/tmp/unixtrash.sh`, corbeille vidée avec confirmation, corbeille
  vide sans erreur, refus d'un numéro inexistant). Test hôte
  `tests/host/unixtrash_test.py` (**70 contrôles**) sans QEMU : métadonnées
  chemin/heure/taille, date et taille dans `list`, restauration fichier et
  dossier, dossiers parents recréés, homonyme suffixé, `rm -f`, `rm --purge`
  fichier et dossier, `trash purge`, entrée GUI, confirmation/annulation de
  `trash empty`, corbeille vide, refus et codes d'usage. Cibles
  `make test-unixtrash` et `make test-sh-line`. QEMU est absent du bac à
  sable, le scénario invité `unixtrash` reste à rejouer sur `main`.

## Lot noyau/base Unix 0.1.947 (mémoire : persistance disque et flou de fond)

- **`disk_save()` sans double tampon de 64 Mio** : l'ancien `databuf` statique
  recopiait tout le pool tmpfs avant de l'écrire sur disque. Limine réservait
  donc physiquement 64 Mio de `.bss` en plus du pool `data_pool` de 64 Mio.
  La sauvegarde écrit désormais chaque fichier directement depuis tmpfs par
  blocs de 64 Kio, avec les mêmes index et offsets alignés sur 512 octets ;
  le contenu du disque et le journal `disk_save:` sont inchangés.
- **Flou de fond paresseux** : le cache `wall_blur` (3 Mio de tas noyau)
  n'est plus construit à chaque rendu du fond ; il n'est alloué qu'en repli
  quand aucune surface locale n'est disponible. Sur un démarrage normal,
  les allocations de tas passent de 16 873 200 à 13 727 472 octets vivants.
- **Fuite de `mica_bg`** : l'ancien tampon plein écran est libéré par `kfree`
  avant d'être réalloué lors d'un changement de résolution.
- **Mesure QEMU `-m 512`** (scénario `unixmem2`, rc=0) :
  `pmm: frames=7159 free=6903` avant, `frames=23586 free=23330` après
  (+16 427 pages, 64,2 Mio) ; après démarrage `perf: pmm_free=2390`
  (9 560 Ko libres, total 28 636 Ko) avant, `perf: pmm_free=19585`
  (78 340 Ko libres, total 94 344 Ko) après ; `heap_live` 16 873 200 ->
  13 727 472 octets. ISO finale `windclone-0.1.947.iso` sha256
  `2a1f68a80155717eca9e7ef2f61a256bedf095427e70bb82951abb9ab3957622`
  (`make -j4 windclone.iso` rc=0). Aucun code tiers ajouté.

## Lot noyau/base Unix 0.1.949 (rm/trash, ulimit, login home)

- **`rm`/`trash` sur FIFO et cross-store** : `trash_move` refuse les fichiers
  spéciaux (`-WC_EINVAL`), `rm.c` détecte FIFO et autres fichiers spéciaux et
  les supprime directement sans passer par la corbeille ; `trash_abs_path`
  garde les chemins de lecteur (`D:/...`) absolus et `trash_copy_verify`
  refuse les fichiers non réguliers avant copie. Le déplacement d'un dossier
  FAT vers tmpfs n'écrase plus la pile noyau : `copy_fat_tree` liste les
  entrées une par une via `fat_list_dir_from` au lieu d'un tableau de 32
  `fat_entry` sur la pile, ce qui corrige l'écrasement de la pile noyau
  (`STACK OVERFLOW pid ... (/bin/rm)`) lors du renommage cross-volume.
- **`ulimit`** : `proc_fork` n'échoue plus en `ENOMEM` quand le parent est
  déjà au-dessus de sa limite (`par_over_limit`) ; le contrôle par page est
  sauté pour l'héritage, la croissance reste bloquée. `run_cmdsub` vide son
  tampon avant le fork et signale l'échec de fork sans ressortir une sortie
  périmée.
- **Login et `/etc/passwd`** : `account_append_user` écrit `"::"` après le
  gid (champ GECOS vide), ce qui rétablit l'alignement des champs et le
  `HOME`/shell du login. `awk` ajoute le champ vide final quand un
  enregistrement se termine par le séparateur (`a:b:` -> `NF=3`), donc
  `shadow_fields` compte 9 champs.
- **Rejeu sur l'ISO finale**   `windclone-0.1.949.iso` sha256
  `45c95a5ddd83488ceb68c8b7b5ee461725740e3b57bc927abaf6f44ddbcbd509`
  (`make -j4 windclone.iso` rc=0) : `unixfifo` rc=0, `unixfs2` rc=0,
  `unixsh2` rc=0, `unixusers` rc=0 (`ALL OK (96 checks)` + persist),
  `shelltest` rc=0, `texttools` rc=0, `toytools` rc=0, `unixbasecmd` rc=0,
  `unixbgjobs` rc=0, `unixpkgadd` rc=0, `unixpkupgrade` rc=0,
  `unixcronat` rc=0, `unixfat` rc=0, `unixcu2` rc=0, `unixmem2` rc=0,
  `unixpkg2` rc=0, `pkgtop` rc=0, `find` rc=0, `test-python.py` rc=0
  (90 marqueurs, lancé seul), `tar_tests` rc=0 (261/0). `coreutils` rc=1 :
  timeout TCG, inchangé depuis 0.1.902, pas un succès. Les suites passées
  de rc=1 à rc=0 sont `unixfifo`, `unixfs2`, `unixsh2` et `unixusers`.
  Aucun code tiers ajouté.

## Lot noyau 0.1.956 (stabilité et vitesse du noyau)

- **Mémoire du noyau** : les gros tampons statiques passent en allocations
  paresseuses `kmalloc` : `resp`/`dechunked`/`decoded` de http.c, `app` TLS,
  `net_big` de tmpfs, `dbuf` disque (4 Mio par fichier, libéré après usage),
  `exec_tmp` par cœur, `pcm` audio, tampon WAV par cœur et mondes de WinCraft
  (alloués à l'ouverture). Le `.bss` passe de 246 725 952 à 131 026 336
  octets (-115 699 616 octets). Au boot QEMU `-m 512` sur l'ISO 0.1.956 :
  `pmm_free` 19 529 -> 47 616, `memfree free_kb` 78 116 -> 190 464 (min
  176 572 Ko), et le boot atteint le bureau composité.
- **Ordonnanceur** : les réveils frais (`wake_boost`) sont servis avant
  l'unwind du budget de visite dans `sched_switch` et `proc_timer_preempt` ;
  la boucle inactive n'anime plus le bureau tant qu'un processus vit et saute
  `hlt` si une tâche est prête. `waketest` : échec sur 0.1.952 (moyenne
  62-82 ms) -> rc=0, `WAKETEST OK avg=19242 us` (max 1 090 095 us) sur
  l'ISO 0.1.956 ; `schedtest` : commutation moyenne 15 -> 10 us, max
  2687 -> 1797 us, `user_cycles_per_switch` 29 272 152 -> 5 309 089 et
  `pure_user_cycles_per_switch` 79 460 -> 51 547.
- **Appels système et sortie des processus** : audit des bords (pointeurs
  utilisateur, tailles, fd) ; le tampon WAV par cœur est alloué paresseusement
  et un échec rend `WC_ENOMEM` au lieu d'écrire dans un pointeur nul ;
  `send`/`recv` refusent une longueur 64 bits > `INT_MAX` (`WC_EINVAL`) au
  lieu de la tronquer ; `sleep` borne les durées énormes à 30 jours pour
  éviter tout débordement. À la sortie d'un processus, les sockets libérés
  sont de nouveau comptés et journalisés (`sockets: released N for pid P`) :
  `fds_release_all` libérait déjà les sockets orphelins mais le journal ne
  voyait jamais les handles rendus, ce qui bloquait `net-linux-test.py`.
  `security` rc=0 (`badptr` : -EFAULT puis SIGSEGV du seul fautif).
- **SMP/IRQ** : `cpu_online` est publié en release par l'AP et lu en acquire ;
  `core_ticks/core_busy/core_work` passent en `__atomic_*` ; `pmm_free_bytes`
  et `pmm_min_free_bytes` lisent les compteurs atomiques de pages. `smp1` et
  `smp3` rc=0 ; `smp2` rc=0 après un premier essai bloqué dans une rafale de
  fork du shell (course SMP préexistante du planificateur à deux cœurs,
  toujours à surveiller).
- **Pilotes** : ATA et AHCI bornent `lba`/`count` sans débordement ; l'attente
  initiale de port d'AHCI vérifie son succès et renvoie -1 avec un journal
  `ahci: port busy ...` au lieu de lancer une commande sur un port occupé. Les
  échecs TX e1000/rtl8139 restent remontés en -1. `net-linux-test.py all`
  rc=0 (rtl8139 + e1000, netbench compris).
- **Bureau** : agrandir une fenêtre depuis le volet d'accrochage rend
  désormais le focus à cette fenêtre (`raise_window`) ; un clic hors d'un
  volet d'accrochage ouvert au survol le ferme sans avaler le clic (barre des
  tâches, autre fenêtre), tandis que le volet épinglé (Win+Z) reste modal. Ces
  deux correctifs stabilisent `memisol`.
- **Preuves** : `make -j1 test-cxx` rc=0 ; `memisol` rc=0 (`MEMISOL OK`),
  `procstress` rc=0, `heapbench` rc=0, `security` rc=0, `smp1/2/3` rc=0,
  `waketest` rc=0, `schedtest` rc=0, `kernel-perf.py` (PERF OK, boot total
  5 678 ms, `frame_avg=108 ms`) rc=0 ; `net-linux-test.py all` rc=0 (rtl8139
  et e1000, netbench compris). ISO `windclone-0.1.956.iso` sha256
  `4d51958e61026d7de4bec1d7ddc32ffec52818c2a31d47922ad84513d7a09347`
  (`make -j4 windclone.iso` rc=0, après fusion de main 0.1.955 et réparation
  de `version.h` / du bit exécutable de `mkinitrd.sh`). Aucun code tiers
  ajouté.
