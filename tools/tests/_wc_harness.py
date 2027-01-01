"""Shared helpers for the install / update / fsck CI scenarios.

They reuse the monitor, QMP and serial-wait primitives from
tools/qemu/qemu-desktop.py so the scenarios drive the same real PS/2 mouse and
keyboard path as the other WindClone tests.
SPDX-License-Identifier: MIT
"""
import importlib.util
import os
import struct
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CAPTURES = os.path.join(ROOT, "captures")


def iso_version():
    """The version the ISO under test reports, read from the kernel header.

    The update/upgrade scenarios serve a package for the next version and
    assert that the running kernel reports the installed one. Hard-coding
    0.1.447 made those scenarios fail on every later release for a reason
    that had nothing to do with the updater."""
    import re
    path = os.path.join(ROOT, "src", "kernel", "include", "version.h")
    with open(path, "r", encoding="utf-8") as fh:
        m = re.search(r'#define\s+WC_VERSION\s+"([^"]+)"', fh.read())
    if not m:
        raise SystemExit("WC_VERSION missing from %s" % path)
    return m.group(1)


def next_version(version):
    parts = version.split(".")
    parts[-1] = str(int(parts[-1]) + 1)
    return ".".join(parts)


def load_qd():
    path = os.path.join(ROOT, "tools", "qemu", "qemu-desktop.py")
    spec = importlib.util.spec_from_file_location("wc_qemu_desktop", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def iso_path():
    if len(sys.argv) > 1:
        return sys.argv[1]
    return os.path.join(ROOT, "windclone.iso")


def fresh_disk(path, mb=64):
    try:
        os.remove(path)
    except FileNotFoundError:
        pass
    with open(path, "wb") as fh:
        fh.truncate(mb * 1024 * 1024)
    return path


def _ppm_to_png(ppm_path, png_path):
    """Convert QEMU screendump PPM (P6) to a real PNG with the standard
    library, so captures are PNG even without Pillow installed."""
    data = open(ppm_path, "rb").read()
    pos = 0
    tokens = []
    while len(tokens) < 4:
        while pos < len(data) and data[pos:pos + 1] in b" \t\r\n":
            pos += 1
        if data[pos:pos + 1] == b"#":
            while pos < len(data) and data[pos:pos + 1] != b"\n":
                pos += 1
            continue
        start = pos
        while pos < len(data) and data[pos:pos + 1] not in b" \t\r\n":
            pos += 1
        tokens.append(data[start:pos])
    if tokens[0] != b"P6":
        raise SystemExit("screenshot: unsupported PPM magic %r" % tokens[0])
    w, h, maxv = int(tokens[1]), int(tokens[2]), int(tokens[3])
    pos += 1
    raw = data[pos:pos + w * h * 3]
    if maxv != 255 or len(raw) != w * h * 3:
        raise SystemExit("screenshot: unsupported PPM layout")
    rows = b"".join(b"\x00" + raw[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload +
                struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff))

    with open(png_path, "wb") as fh:
        fh.write(b"\x89PNG\r\n\x1a\n")
        fh.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        fh.write(chunk(b"IDAT", zlib.compress(rows, 6)))
        fh.write(chunk(b"IEND", b""))
    try:
        os.remove(ppm_path)
    except OSError:
        pass


def screenshot(mon, path):
    """Take a QEMU screendump and store it as a real PNG at path."""
    tmp = path + ".ppm"
    mon.shot(tmp)
    _ppm_to_png(tmp, path)


# Used by tools/qemu/qemu-desktop.py's self-contained safemode scenario.
screenshot_mon = screenshot


def mkiso_variant(out, entry, cfg=None, extra_cmdline=None):
    """Build a temporary ISO from the workspace isodir/ with ENTRY moved first
    (1 s timeout), optionally replacing boot/autoinstall.cfg and appending
    tokens to the entry's cmdline. Returns the output path."""
    cmd = [os.path.join(ROOT, "tools", "build", "mkiso-variant.sh"), out, entry]
    cmd.append(cfg or "")
    cmd.append(extra_cmdline or "")
    subprocess.run(cmd, cwd=ROOT, check=True)
    return out


def launch_vm(qd, iso, disk, log, mon_path, qmp_path, use_cd=True, net=True,
              boot_cd=False, mem=512):
    """Launch QEMU and return (proc, mon) without sending any key or waiting
    for a desktop. The monitor is only attached once its socket exists."""
    for f in (log, mon_path, qmp_path):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass
    args = ["qemu-system-x86_64", "-m", str(mem), "-display", "none", "-no-reboot",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm"]
    if use_cd:
        args += ["-cdrom", iso]
    if disk:
        args += ["-drive", "file=%s,format=raw" % disk]
    if boot_cd:
        args += ["-boot", "d"]
    if net:
        args += ["-device", "e1000,netdev=n0", "-netdev", "user,id=n0"]
    args += ["-serial", "file:%s" % log,
             "-monitor", "unix:%s,server,nowait" % mon_path,
             "-qmp", "unix:%s,server,nowait" % qmp_path]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.time() + 10.0
    while time.time() < deadline and not os.path.exists(mon_path):
        time.sleep(0.1)
    mon = qd.Monitor(mon_path, log)
    mon.qmp = qd.Qmp(qmp_path)
    return proc, mon


def read_store_files(disk):
    """Read the persistent store of an installed disk image and return
    {name: bytes}. Uses the same layout as tools/tests/wc-fsck.py (0x99 partition or
    LBA 0 superfloppy store). Raises SystemExit when the store is missing."""
    with open(disk, "rb") as fh:
        img = fh.read()
    magic = b"WINDCLONE-DISK"
    start = 0
    if img[:14] != magic:
        found = False
        if img[510:512] == b"\x55\xaa":
            for i in range(4):
                off = 446 + i * 16
                ptype = img[off + 4]
                st, cnt = struct.unpack_from("<II", img, off + 8)
                if ptype == 0x99 and st > 0 and cnt > 0:
                    start, found = st, True
                    break
        if not found:
            raise SystemExit("store: no 0x99 partition or LBA0 store in %s" % disk)
    base = start * 512
    if img[base:base + 14] != magic:
        raise SystemExit("store: missing WINDCLONE-DISK header at LBA %d" % start)
    count = struct.unpack_from("<I", img, base + 20)[0]
    per = 512 // 128
    idx_sectors = max(1, (count + per - 1) // per)
    data_lba = start + 1 + idx_sectors
    out = {}
    for i in range(count):
        e = img[base + 512 + i * 128: base + 512 + (i + 1) * 128]
        name = e[:64].split(b"\x00", 1)[0].decode(errors="replace")
        size = struct.unpack_from("<Q", e, 64)[0]
        isdir = e[72]
        off = struct.unpack_from("<Q", e, 76)[0]
        if isdir or size == 0:
            out[name] = b""
            continue
        pos = data_lba * 512 + off
        out[name] = img[pos:pos + size]
    return out


def load_base(qd):
    base_path = os.path.join(ROOT, "build", "windclone-base.iso")
    if not os.path.isfile(base_path):
        raise SystemExit("missing %s: run 'make iso' first" % base_path)
    with open(base_path, "rb") as fh:
        return fh.read()


def check_installed_image(qd, disk, base):
    """Compare the installed image with the base image: identical except for
    the second MBR entry, which points at the persistent 0x99 partition."""
    with open(disk, "rb") as fh:
        got = fh.read(len(base))
    if got[:462] != base[:462] or got[478:] != base[478:]:
        raise SystemExit("install: installed image differs from windclone-base.iso outside the 0x99 MBR entry")
    entry = got[462:478]
    if entry[4] != 0x99:
        raise SystemExit("install: MBR entry 2 type is 0x%02x, expected 0x99" % entry[4])
    start, count = int.from_bytes(entry[8:12], "little"), int.from_bytes(entry[12:16], "little")
    sectors = (len(base) + 511) // 512
    aligned = ((sectors + 2047) // 2048 + 1) * 2048
    if start != aligned:
        raise SystemExit("install: data partition starts at %d, expected %d" % (start, aligned))
    with open(disk, "rb") as fh:
        fh.seek(0, os.SEEK_END)
        total = fh.tell() // 512
    if start + count != total:
        raise SystemExit("install: data partition does not reach the end of the disk")
    return start, count


def run_wizard(qd, mon, log, shot=None, perso=None):
    """Open the installer icon and walk every wizard screen with the default
    answers (French, AZERTY, first disk, data partition, user 'user', no
    password, personalization, summary, write, reboot). `perso` is an optional
    (theme_key, accent_key) pair such as ('s', '3') to choose a dark theme and
    the third accent colour. Returns the byte offset of the 'installer: opened'
    marker."""
    mark = qd._log_size(log)
    mon.double_click(qd.ICON_X + qd.ICON_W // 2, 428 + 30)
    qd._settings_wait_after(log, mark, r"installer: opened", 20)
    qd._settings_wait_after(log, mark, r"installer: payload \d+ bytes", 20)
    time.sleep(0.4)
    if shot:
        shot("langue")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: step keyboard", 10)
    time.sleep(0.4)
    if shot:
        shot("clavier")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: step disk", 20)
    qd._settings_wait_after(log, m, r"installer: disk found ", 20)
    time.sleep(0.4)
    if shot:
        shot("disque-cible")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: disk selected ", 10)
    qd._settings_wait_after(log, m, r"installer: step partition", 10)
    time.sleep(0.4)
    if shot:
        shot("partition")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: summary lang=fr keyboard=azerty disk=primary master partition=data0x99 user=user password=0", 10)
    qd._settings_wait_after(log, m, r"installer: step account", 10)
    time.sleep(0.4)
    if shot:
        shot("utilisateur")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: step account password", 10)
    time.sleep(0.4)
    if shot:
        shot("mot-de-passe")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: step summary", 10)
    if perso:
        tkey, akey = perso
        m = qd._log_size(log)
        mon.key("p")
        qd._settings_wait_after(log, m, r"installer: step personalization", 10)
        time.sleep(0.4)
        if shot:
            shot("personnalisation")
        mon.key(tkey)
        time.sleep(0.15)
        mon.key(akey)
        time.sleep(0.15)
        mon.key("ret")
        qd._settings_wait_after(log, m, r"installer: personalization theme=%s accent=%d" %
                                ("dark" if tkey == "s" else "light", int(akey) - 1), 10)
        qd._settings_wait_after(log, m, r"installer: step summary", 10)
    time.sleep(0.4)
    if shot:
        shot("resume")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"installer: installing", 10)
    try:
        qd._settings_wait_after(log, m, r"installer: progress (3\d|[4-9]\d)", 60)
        if shot:
            shot("progression")
    except SystemExit:
        pass
    qd._settings_wait_after(log, m, r"installer: verify ok", 300)
    qd._settings_wait_after(log, m, r"installer: store seeded files=3", 30)
    qd._settings_wait_after(log, m, r"installer: complete disk=", 30)
    time.sleep(0.5)
    if shot:
        shot("termine")
    m = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, m, r"power: reboot requested", 20)
    return mark
