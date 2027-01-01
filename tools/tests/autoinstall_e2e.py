"""Unattended install scenario (installation sans surveillance).

Builds an ISO variant whose first entry is the real "WindClone (installation
automatique)" menu entry, with an answer file (lang, keyboard, disk, user,
password, theme, accent) in boot/autoinstall.cfg plus command-line overrides
on the entry (`autoinstall.lang=en`, `autoinstall.keyboard=qwerty`,
`autoinstall.password=secret`, `autoinstall.theme=dark`,
`autoinstall.accent=orange`).
QEMU then boots with a blank disk and the test sends NO key and NO mouse
event at all: the installer reads the answer file + cmdline, writes the disk,
shows its progress/done screens, reboots itself, and the installed disk is
then booted to check the seeded account/password and keyboard layout.

Captures written to captures/:
  installation-automatique-progression.png, installation-automatique-termine.png,
  installation-automatique-bureau.png
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    base = H.load_base(qd)
    disk = H.fresh_disk("/tmp/wc-autoinstall-e2e.img", 128)

    # Answer file: French AZERTY + password "filepass"; the entry cmdline
    # overrides lang/keyboard/password, and leaves user=user from the file.
    cfg = tempfile.NamedTemporaryFile("w", prefix="wc-autoinstall-", suffix=".cfg",
                                      delete=False)
    cfg.write("# WindClone unattended install answer file\n"
              "lang=fr\n"
              "keyboard=azerty\n"
              "disk=first\n"
              "partition=data0x99\n"
              "user=user\n"
              "password=filepass\n"
              "theme=light\n"
              "accent=bleu\n")
    cfg.close()
    variant = H.mkiso_variant(
        "/tmp/wc-autoinstall.iso", "installation automatique", cfg.name,
        "autoinstall.lang=en autoinstall.keyboard=qwerty autoinstall.password=secret"
        " autoinstall.theme=dark autoinstall.accent=orange")

    log, monp, qmpp = ("/tmp/wc-autoe2e-install.log",
                       "/tmp/wc-autoe2e-install-mon",
                       "/tmp/wc-autoe2e-install-qmp")
    proc, mon = H.launch_vm(qd, variant, disk, log, monp, qmpp,
                            use_cd=True, net=False)
    try:
        # No key press, no click: everything below happens by itself.
        qd._settings_wait(log, r"boot: cmdline autoinstall autoinstall\.lang=en autoinstall\.keyboard=qwerty autoinstall\.password=secret", 60)
        qd._settings_wait(log, r"boot: autoinstall mode selected", 20)
        qd._settings_wait(log, r"boot: autoinstall answer file loaded", 20)
        qd._settings_wait(log, r"installer: opened", 30)
        qd._settings_wait(log, r"installer: auto config source=answerfile\+cmdline lang=en keyboard=qwerty disk=first partition=data0x99 user=user password=1 theme=dark accent=3", 20)
        qd._settings_wait(log, r"installer: summary lang=en keyboard=qwerty disk=primary master partition=data0x99 user=user password=1 theme=dark accent=3", 20)
        qd._settings_wait(log, r"installer: auto start", 20)
        qd._settings_wait(log, r"installer: installing", 20)
        try:
            qd._settings_wait(log, r"installer: progress (3\d|[4-9]\d)", 60)
            time.sleep(0.25)
            H.screenshot(mon, os.path.join(H.CAPTURES, "installation-automatique-progression.png"))
            print("    capture: captures/installation-automatique-progression.png (ecriture du disque sans aucune touche)")
        except SystemExit:
            pass
        qd._settings_wait(log, r"installer: complete disk=primary master", 120)
        time.sleep(0.3)
        H.screenshot(mon, os.path.join(H.CAPTURES, "installation-automatique-termine.png"))
        print("    capture: captures/installation-automatique-termine.png (ecran de fin avant redemarrage automatique)")
        qd._settings_wait(log, r"installer: auto rebooting", 30)
        qd._settings_wait(log, r"power: reboot requested", 20)
        txt = open(log, errors="replace").read()
        for need in ("installer: verify ok", "installer: store seeded files=3",
                     "installer: account user=user password=1",
                     "installer: mbr backup lba=", "installer: auto rebooting"):
            if need not in txt:
                raise SystemExit("autoinstall: missing serial marker %r" % need)
        print("    ok: autoinstall -> answer file + cmdline read, disk written, verify ok, auto reboot (0 keys)")
    finally:
        try:
            proc.wait(timeout=20)
        except Exception:
            pass
        qd._wc_close(proc, mon)

    H.check_installed_image(qd, disk, base)
    r = subprocess.run([sys.executable, os.path.join(H.ROOT, "tools", "tests", "wc-fsck.py"),
                        "check", disk], capture_output=True, text=True)
    if r.returncode != 0 or "fsck: store ok" not in r.stdout:
        raise SystemExit("autoinstall: wc-fsck check failed:\n" + r.stdout + r.stderr)
    files = H.read_store_files(disk)
    if files.get("etc/keyboard") != b"qwerty\n":
        raise SystemExit("autoinstall: seeded keyboard is %r, expected qwerty" % files.get("etc/keyboard"))
    settings = files.get("settings.ini", b"").decode(errors="replace")
    if "nom=user" not in settings or "lang=1" not in settings:
        raise SystemExit("autoinstall: settings.ini unexpected: %r" % settings)
    if "theme=1" not in settings or "accent=3" not in settings:
        raise SystemExit("autoinstall: settings.ini missing cmdline personalization: %r" % settings)
    if b"user" not in files.get("etc/accounts", b""):
        raise SystemExit("autoinstall: etc/accounts has no user account")
    print("    ok: autoinstall -> disk valid (wc-fsck ok), etc/keyboard=qwerty, settings lang=en, account user")
    time.sleep(0.5)

    # Boot the auto-installed disk (no CD) and sign in with the cmdline password.
    log2, mon2p, qmp2p = ("/tmp/wc-autoe2e-boot.log",
                          "/tmp/wc-autoe2e-boot-mon",
                          "/tmp/wc-autoe2e-boot-qmp")
    proc, mon = H.launch_vm(qd, iso, disk, log2, mon2p, qmp2p,
                            use_cd=False, net=False)
    try:
        qd._settings_wait(log2, r"gfx: desktop composited 1024x768", 90)
        qd._settings_wait(log2, r"wm: login ready", 60)
        time.sleep(0.4)
        lx, ly = (1024 - 640) // 2, (768 - 460) // 2
        mon.click(lx + 40 + 55, ly + 106 + 12)      # select the "user" chip
        time.sleep(0.3)
        mon.type_text("secret")                     # cmdline override, not filepass
        mon.key("ret")
        qd._settings_wait(log2, r"wm: login session layout=qwerty password=1", 30)
        qd._settings_wait(log2, r"wm: login session user=user", 20)
        qd._settings_wait(log2, r"boot: startup demo complete", 30)
        txt2 = open(log2, errors="replace").read()
        if "wm: oobe activated" in txt2:
            raise SystemExit("autoinstall: installed disk fell back to OOBE")
        if "disk_load: file /etc/accounts" not in txt2 or "disk_load: file /etc/keyboard" not in txt2:
            raise SystemExit("autoinstall: seeded files were not loaded from disk")
        qd._wc_clean_desktop(mon, 1024, 768)
        time.sleep(0.5)
        H.screenshot(mon, os.path.join(H.CAPTURES, "installation-automatique-bureau.png"))
        print("    capture: captures/installation-automatique-bureau.png (bureau apres installation sans surveillance, compte user + mot de passe)")
    finally:
        qd._wc_close(proc, mon)
    print("    ok: autoinstall -> installed disk boots without CD, login layout=qwerty password=1 user=user (secret from cmdline)")
    print("AUTOINSTALL OK")


if __name__ == "__main__":
    main()
