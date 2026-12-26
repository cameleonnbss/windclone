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


def parse_octal(raw):
    s = raw.split("\0")[0].strip()
    if not s:
        return 0
    value = 0
    for ch in s:
        if ch < "0" or ch > "7":
            raise ValueError("bad octal field")
        value = value * 8 + (ord(ch) - 48)
    return value


def cstr(raw):
    return raw.split("\0")[0]


def decode_name(raw):
    if isinstance(raw, str):
        return raw
    return raw.decode()


def ensure_dir(path):
    if path == "" or path == "/":
        return
    if path.startswith("/"):
        prefix = "/"
        parts = [p for p in path.split("/") if p]
    else:
        prefix = ""
        parts = [p for p in path.split("/") if p]
    cur = prefix
    for part in parts:
        if part == ".":
            continue
        cur = (cur.rstrip("/") + "/" + part) if cur else part
        try:
            st = os.stat(cur)
            if st[3] != 1 and (st[0] & 0o40000) == 0:
                raise OSError("not a directory: " + cur)
        except OSError:
            try:
                os.mkdir(cur)
            except OSError:
                try:
                    os.stat(cur)
                except OSError:
                    raise


def safe_member(name):
    if not name:
        return None
    if name.startswith("/"):
        return None
    parts = []
    for part in name.split("/"):
        if part == "" or part == ".":
            continue
        if part == "..":
            return None
        parts.append(part)
    if not parts:
        return None
    return "/".join(parts)


def restore_archive(archive, dest):
    f = open(archive, "rb")
    data = f.read()
    f.close()
    if isinstance(data, str):
        data = data.encode()
    if len(data) < BLOCK or b"ustar" not in data[:BLOCK]:
        raise ValueError("not a ustar archive")
    ensure_dir(dest)
    pos = 0
    files = 0
    dirs = 0
    total = 0
    while pos + BLOCK <= len(data):
        header = data[pos:pos + BLOCK]
        pos += BLOCK
        if header == b"\0" * BLOCK:
            break
        if header[257:262] != b"ustar":
            raise ValueError("bad ustar header")
        head = header.decode()
        name = cstr(head[0:100])
        safe = safe_member(name)
        if safe is None:
            raise ValueError("unsafe path in archive: " + name)
        mode = parse_octal(head[100:108])
        size = parse_octal(head[124:136])
        typeflag = head[156]
        target = dest.rstrip("/") + "/" + safe
        if typeflag == "5":
            ensure_dir(target)
            dirs += 1
        elif typeflag == "0" or typeflag == "\0":
            parent = "/".join(target.split("/")[:-1])
            if parent:
                ensure_dir(parent)
            if pos + size > len(data):
                raise ValueError("truncated archive payload")
            payload = data[pos:pos + size]
            out = open(target, "wb")
            if size > 0:
                out.write(payload)
            out.close()
            files += 1
            total += size
        else:
            raise ValueError("unsupported tar entry type: " + typeflag)
        pos += size
        rem = size % BLOCK
        if rem:
            pos += BLOCK - rem
        if pos > len(data):
            raise ValueError("truncated archive padding")
    try:
        os.sync()
    except OSError:
        pass
    return files, dirs, total


def main():
    if len(sys.argv) < 2:
        print("usage: wcbackup SRC_DIR [OUT.tar] | wcbackup --restore ARCHIVE [DEST]")
        sys.exit(2)
    if sys.argv[1] == "--restore":
        if len(sys.argv) < 3:
            print("usage: wcbackup --restore ARCHIVE [DEST]")
            sys.exit(2)
        archive = sys.argv[2]
        dest = sys.argv[3] if len(sys.argv) > 3 else os.getcwd()
        try:
            files, dirs, total = restore_archive(archive, dest)
        except (OSError, ValueError) as exc:
            print("wcbackup: restore failed:", exc)
            sys.exit(2)
        print("wcbackup: restored", files, "files,", dirs, "dirs,", total, "bytes ->", dest)
        print("PYTEST wcbackup restore:", files, total, "True")
        return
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
