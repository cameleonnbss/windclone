# WindClone Unix base

WindClone keeps its Windows-compatible desktop, commands and `.exe` support
and adds a Unix/Linux base underneath it. This document tracks the Unix
filesystem tree, system calls, ELF loader, `/bin/sh`, userland tools and what
is still missing.

## Filesystem tree

The root filesystem is a flat union of the boot initrd and the writable RAM
store, with standard directories provided by the kernel VFS:

```
/bin /sbin /etc /usr /usr/bin /usr/sbin /usr/lib /usr/share
/lib /var /var/log /var/tmp /tmp /proc /sys /dev /home /home/user
/root /mnt /opt /run
```

Base files in `/etc`: `passwd`, `group`, `hosts`, `fstab`, `os-release` and
`profile`.

## Shells in the same terminal

The desktop terminal starts in the WindClone command interpreter (cmd family):
cmd built-ins (`dir`, `set`, `type`, `bat`, `if`, `for`, ...) and `/bin`
programs. Typing `powershell` switches to the PowerShell-family interpreter
(`Get-ChildItem`, `Get-Process`, pipelines, ...); `exit` returns to cmd.
Linux-family commands are available in the same terminal as `/bin` programs
and through the POSIX shell `/bin/sh` (`sh -c '...'` or `sh`).

This file grows with each Unix step.
