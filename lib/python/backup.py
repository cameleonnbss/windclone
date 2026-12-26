#!/bin/mpy
# WindClone /bin/backup: archive a folder into a plain ustar tar file.
#
#   /bin/backup SRC_DIR [OUT.tar]
#
# The archive keeps the folder's base name as its top entry, includes
# directory entries, stores regular files padded to 512-byte blocks and ends
# with the two zero blocks ustar requires. It uses the WindClone os module
# (listdir/stat/sync) and open() from MicroPython; works from /bin/sh and the
# cmd shell because both run #!/bin/mpy scripts through /bin/mpy.
import sys
import os

BLOCK = 512


def octal(value, width):
    digits = ""
    if value == 0:
        digits = "0"
    while value > 0:
        digits = str(value % 8) + digits
        value //= 8
    if len(digits) > width - 1:
        digits = digits[-(width - 1):]
    return "0" * (width - 1 - len(digits)) + digits + "\0"


def field(text, width):
    if len(text) > width:
        text = text[:width]
    return text + "\0" * (width - len(text))


def tar_header(name, size, mode, typeflag, mtime=0):
    header = (
        field(name, 100)
        + octal(mode, 8)
        + octal(0, 8)
        + octal(0, 8)
        + octal(size, 12)
        + octal(mtime, 12)
        + "        "
        + typeflag
        + field("", 100)
        + "ustar\0"
        + "00"
        + field("", 32)
        + field("", 32)
        + octal(0, 8)
        + octal(0, 8)
        + field("", 155)
        + "\0" * 12
    )
    checksum = 0
    for ch in header:
        checksum += ord(ch)
    return (header[:148] + octal(checksum, 7) + " " + header[156:]).encode()


def join_path(directory, name):
    if directory == "/" or directory == "":
        return "/" + name
    return directory.rstrip("/") + "/" + name


def archive_dir(out, directory, relative):
    files = 0
    dirs = 0
    total = 0
    names = os.listdir(directory)
    names.sort()
    for name in names:
        if name == "":
            continue
        child = join_path(directory, name)
        rel = relative + "/" + name if relative else name
        st = os.stat(child)
        isdir = st[3] == 1 or (st[0] & 0o40000) != 0
        if isdir:
            out.write(tar_header(rel + "/", 0, 0o755, "5"))
            dirs += 1
            f2, d2, t2 = archive_dir(out, child, rel)
            files += f2
            dirs += d2
            total += t2
        else:
            handle = open(child, "rb")
            data = handle.read()
            handle.close()
            raw = data.encode()
            out.write(tar_header(rel, len(raw), 0o644, "0"))
            if raw:
                out.write(raw)
                rem = len(raw) % BLOCK
                if rem:
                    out.write(b"\0" * (BLOCK - rem))
            files += 1
            total += len(raw)
    return files, dirs, total


def main():
    if len(sys.argv) < 2:
        print("usage: backup SRC_DIR [OUT.tar]")
        sys.exit(2)
    src = sys.argv[1].rstrip("/")
    if src == "":
        src = "/"
    out_path = sys.argv[2] if len(sys.argv) > 2 else "/tmp/backup.tar"
    try:
        st = os.stat(src)
    except OSError:
        print("backup: cannot stat", src)
        sys.exit(2)
    if st[3] != 1 and (st[0] & 0o40000) == 0:
        print("backup: not a directory:", src)
        sys.exit(2)
    base = src.split("/")[-1] if src != "/" else "root"
    out = open(out_path, "wb")
    out.write(tar_header(base + "/", 0, 0o755, "5"))
    files, dirs, total = archive_dir(out, src, base)
    out.write(b"\0" * (BLOCK * 2))
    out.close()
    try:
        os.sync()
    except OSError:
        pass
    print("backup: archived", files, "files,", dirs, "dirs,", total, "bytes ->", out_path)
    print("PYTEST backup:", base, files, total)


main()
