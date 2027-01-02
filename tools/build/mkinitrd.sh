#!/bin/sh
# WindClone — pack rootfs/ into the archive the bootloader hands to the
# kernel as a module.
#
# Format is ustar on purpose: the kernel parses it in place with a few
# hundred bytes of code (no decompression, no filesystem driver, no libc).
# Keep it that way — GNU and BSD tar both spell it `--format=ustar`, and
# neither writes pax extended headers for the short paths we use.
#
#   ./tools/mkinitrd.sh [out.tar] [root-dir]
#
# SPDX-License-Identifier: MIT
set -eu

OUT=${1:-build/initrd.tar}
ROOT=${2:-rootfs}
STAGE=build/initrd-root

[ -d "$ROOT" ] || { echo "[mkinitrd] ERROR: missing $ROOT/" >&2; exit 1; }
mkdir -p "$(dirname "$OUT")"

# Stage = the checked-in rootfs plus the programs we build (they are
# artifacts, not sources, so they never land in the tree). The list below is
# the same set as USER_BINS in the Makefile: a program that is missing simply
# stays out of the archive, which is why `make` builds userland first - and
# why the warning is loud rather than silent, because a /bin with fewer names
# than the Makefile promises shows up at the prompt as "command unknown".
rm -rf "$STAGE"
mkdir -p "$STAGE/bin"
cp -a "$ROOT"/. "$STAGE"/
# The account databases live in writable tmpfs and are seeded by the kernel
# (src/kernel/fs/account_files.c); keep the archive copies out of the initrd.
rm -f "$STAGE/etc/passwd" "$STAGE/etc/shadow" "$STAGE/etc/group" "$STAGE/etc/sudoers"
# Free resources that are not part of rootfs/: the Freedoom IWAD ships in
# the initrd as /games/freedoom1.wad (see resources/ and docs/CREDITS.md).
if [ -f resources/games/freedoom1.wad ]; then
    mkdir -p "$STAGE/games"
    cp resources/games/freedoom1.wad "$STAGE/games/freedoom1.wad"
fi
# Free fonts read by the browser vector engine (resources/fonts/, see
# docs/CREDITS.md): Selawik (sans), Crimson Text (serif regular/bold/italic)
# and JetBrains Mono (mono).
mkdir -p "$STAGE/usr/share/fonts/windclone"
for f in selawk.ttf CrimsonText-Regular.ttf CrimsonText-Bold.ttf CrimsonText-Italic.ttf JetBrainsMono-Regular.ttf; do
    if [ -f "resources/fonts/$f" ]; then
        cp "resources/fonts/$f" "$STAGE/usr/share/fonts/windclone/$f"
    else
        echo "[mkinitrd] WARNING: resources/fonts/$f is missing" >&2
    fi
done
for prog in js md2html cxxstl hello motd ls cat echo tick spin exit waiter bell reaper vanish whoami id su login orphan nest hold save keys note view copy fc find sort certutil where date time pkg service chkconfig browser unzip imgview vidplay vptest fault deep cowtest procstress cycle30 calc audiotest badptr hog udptest procinfo cpuhog mtworker mblock killme expr asmbench wakebench schedbench sh cp mv install rm trash mkdir rmdir touch grep head tail wc uname env which tee sed ps kill ln readlink stat chmod chown umask posixdemo sleep sigtest polltest mmaptest systest pietest texttest tlstest libtest interptest dltest vertest awk less more vi nano tar gzip gunzip zcat zip bzip2 bunzip2 bzcat xz unxz xzcat make crond crontab syslogd logger logrotate journalctl locale localedef df du mpy true false yes basename dirname realpath mktemp seq printf test [ uniq cut tr paste comm join split csplit dd od diff timeout file xargs md5sum sha256sum sha1sum sha512sum cal nohup nice mkfifo top tb xxd readelf patch base64 base32 rev tac nl fold fmt strings cmp expand factor shuf free uptime dmesg printenv unlink clear usleep hexdump hd unexpand uuencode uudecode dos2unix unix2dos cksum crc32 truncate tsort pidof mount umount lsblk blkid fdisk mknod mkfs.vfat fsck.vfat apt winget sha512sum pwd tty nproc hostname chgrp sync killall at atq atrm atd useradd userdel passwd sudo groups groupadd groupdel usermod getent getty pstree pgrep pkill renice ifconfig ip route ping dns wget netfail netbench unixsocktest inetd httpd telnetd ss netstat nettest ftpd ftp memvictim memattack sigcheck sigign; do    if [ ! -f "build/$prog" ]; then
        echo "[mkinitrd] WARNING: build/$prog is missing, /bin/$prog will not exist" >&2
        continue
    fi
    cp "build/$prog" "$STAGE/bin/$prog"
done
# Setuid-root helpers: the kernel elevates them at exec and keeps the caller
# uid in ruid (SYS_RUID) so su/sudo/passwd still know who called them.
for prog in su sudo passwd crontab at atq atrm; do
    if [ -f "$STAGE/bin/$prog" ]; then
        chmod 4755 "$STAGE/bin/$prog"
    fi
done
# /bin/java is built as build/jvm (the source file is jvm.cpp).
if [ -f build/jvm ]; then
    cp build/jvm "$STAGE/bin/java"
else
    echo "[mkinitrd] WARNING: build/jvm is missing, /bin/java will not exist" >&2
fi

# Shared library loaded by the kernel at startup (v0.1.514).
mkdir -p "$STAGE/lib"
for lib in libwc.so libgnu.so libver.so ld-wc.so; do
    if [ -f "build/$lib" ]; then
        cp "build/$lib" "$STAGE/lib/$lib"
    else
        echo "[mkinitrd] WARNING: build/$lib is missing" >&2
    fi
done

# The Win32 Setup.exe installer and winget write to /var/lib/winget/installed.db
# (the parent check of vfs_open_flags needs the directory to exist; the
# initrd only keeps regular files, so a .keep marker holds the directory).
mkdir -p "$STAGE/var/lib/winget"
: > "$STAGE/var/lib/winget/.keep"

# Lot 10 (0.1.801): the side DLL lives under /tests, not /apps, so a probe
# copied to /tmp can prove the LoadLibrary search of the exe's own directory.
if [ -d build/apps ]; then
    mkdir -p "$STAGE/tests"
    if [ -f build/apps/Lot10Side.dll ]; then
        cp build/apps/Lot10Side.dll "$STAGE/tests/Lot10Side.dll"
    fi
fi

# Minimal Win32 runtime DLL and the two PE example programs (v0.1.508).
if [ -f build/win32.dll ]; then
    mkdir -p "$STAGE/win32"
    cp build/win32.dll "$STAGE/win32/win32.dll"
else
    echo "[mkinitrd] WARNING: build/win32.dll is missing, PE programs cannot load" >&2
fi
if [ -d build/apps ]; then
    mkdir -p "$STAGE/apps"
    for exe in HelloConsole.exe HelloWindow.exe HelloDynamic.exe HelloDll.dll HelloThreads.exe HelloDelay.exe HelloProtect.exe HelloNX.exe HelloWin32.exe HelloSeh.exe HelloSehCrash.exe HelloUnwind.exe HelloPropagate.exe HelloInput.exe HelloPad.exe HelloCompat.exe HelloClip.exe HelloMsg.exe HelloResource.exe HelloVersion.exe HelloFwd.dll HelloFwd.exe Lot10Child.exe Lot10Parent.exe Lot10DllProbe.exe Lot10MapProbe.exe Lot10GrowMap.exe Lot10FaultMap.exe Lot10SyncProbe.exe Lot10SyncChild.exe Lot11Threads.exe Lot11SharedReader.exe HelloModules.exe HelloModA.dll HelloModB.dll HelloModSeh.dll DoomWad.exe Tetris.exe Solitaire.exe fzf.exe shfmt.exe jq.exe goawk.exe goawk-test.awk snake.exe pong.exe snakeqr.exe minigzip.exe gron.exe sqlite3.exe nasm.exe picol.exe c4.exe Setup.exe TinyCalc.exe TinyNotebook.exe Shiyin.exe Shiyin-demo.wav; do
        if [ -f "build/apps/$exe" ]; then
            cp "build/apps/$exe" "$STAGE/apps/$exe"
        elif [ -f "resources/freeware/$exe" ]; then
            cp "resources/freeware/$exe" "$STAGE/apps/$exe"
        fi
    done
fi

# Modules noyau chargeables (.wcm), charges au demarrage.
mkdir -p "$STAGE/modules"
if [ -f build/mouse.wcm ]; then
    cp build/mouse.wcm "$STAGE/modules/mouse.wcm"
else
    echo "[mkinitrd] WARNING: build/mouse.wcm is missing" >&2
fi
for m in build/wctest.wcm build/bad_header.wcm build/bad_sections.wcm build/bad_reloc.wcm build/bad_sym.wcm build/bad_meta.wcm; do
    if [ -f "$m" ]; then
        cp "$m" "$STAGE/modules/$(basename "$m")"
    fi
done

# Python test scripts used by the boot self-test and `make test-python`.
if [ -d tests/python ]; then
    mkdir -p "$STAGE/tests/python"
    cp tests/python/*.py "$STAGE/tests/python/"
fi
# Embedded Python standard library / OS utilities (/lib/python on sys.path).
if [ -d lib/js ]; then
    mkdir -p "$STAGE/lib/js"
    cp lib/js/*.js "$STAGE/lib/js/"
fi
if [ -d lib/java ]; then
    mkdir -p "$STAGE/lib/java"
    cp lib/java/*.jar "$STAGE/lib/java/"
fi
if [ -d lib/python ]; then
    mkdir -p "$STAGE/lib/python"
    cp lib/python/*.py "$STAGE/lib/python/"
    # Real system utilities installed as /bin commands with #!/bin/mpy;
    # /bin/sh and the kernel shell run them on /bin/mpy.
    for util in sysinfo backup findfile wcinfo findpkg; do
        if [ -f "lib/python/$util.py" ]; then
            cp "lib/python/$util.py" "$STAGE/bin/$util"
        fi
    done
    if [ -f lib/python/backup.py ]; then
        cp lib/python/backup.py "$STAGE/bin/wcbackup"
    fi
fi

# Optional Rust component (present when rustc built it).
if [ -f build/rusthello ]; then
    cp build/rusthello "$STAGE/bin/rusthello"
else
    echo "[mkinitrd] note: /bin/rusthello skipped (rustc not installed)" >&2
fi

# "." makes tar emit relative entries (./etc/motd); the kernel strips the
# leading "./" so lookups can use "/etc/motd". Directories become typeflag
# '5' entries, which the parser skips.
#
# --owner/--group/--numeric-owner: the uid of whoever runs the build can be
# outside tar's own uid_t range (containers routinely are), and the archive
# does not need real ownership anyway - the kernel ignores those fields.
tar --format=ustar --owner=0 --group=0 --numeric-owner \
    -C "$STAGE" -cf "$OUT" .

echo "[mkinitrd] $OUT ($(wc -c < "$OUT") bytes, $(find "$ROOT" -type f | wc -l) files)"
