"""In-place upgrade scenario (mise a niveau sur place).

Installs the current ISO version (read from src/kernel/version.h) with
the wizard, boots the installed disk without the CD, creates user content
(a document, settings: dark theme + green accent, a browser cookie, a
snipping-tool screenshot), then points the update page at a simulated mirror
serving the next package (one patch above the ISO version) with its detached SHA-256. The
package is downloaded and staged, the disk is rebooted without the CD, the
kernel applies the package at boot, and the test checks that:
  - every user file (document, cookie, screenshot, settings, accounts) is
    still in the persistent store and in the running system,
  - A propos reports the new version.

Captures written to captures/:
  mise-a-niveau-avant.png, mise-a-niveau-paquet.png,
  mise-a-niveau-bureau.png, mise-a-niveau-a-propos.png
SPDX-License-Identifier: MIT
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

OLD = H.iso_version()
NEW = H.next_version(OLD)
PORT = 8080


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    base = H.load_base(qd)
    disk = H.fresh_disk("/tmp/wc-upgrade-e2e.img", 128)

    webdir = tempfile.mkdtemp(prefix="wc-upgrade-web-")
    web = subprocess.Popen(
        [sys.executable, os.path.join(H.ROOT, "tools", "net", "wcweb.py"), str(PORT), webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)

    def capture(mon, name, label):
        H.screenshot(mon, os.path.join(H.CAPTURES, name))
        print("    capture: captures/%s (%s)" % (name, label))

    try:
        # 1. Install OLD from the live ISO with the wizard.
        log1, mon1p, qmp1p = ("/tmp/wc-upgradee2e-install.log",
                              "/tmp/wc-upgradee2e-install-mon",
                              "/tmp/wc-upgradee2e-install-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log1, mon1p, qmp1p)
        try:
            H.run_wizard(qd, mon, log1, None)
            qd._settings_wait(log1, r"power: reboot requested", 30)
        finally:
            qd._wc_close(proc, mon)
        H.check_installed_image(qd, disk, base)
        print("    ok: install -> version %s installed on disk (wizard, no CD boot next)" % OLD)
        time.sleep(0.5)

        # 2. Boot the installed disk and create user content on it.
        log2, mon2p, qmp2p = ("/tmp/wc-upgradee2e-user.log",
                              "/tmp/wc-upgradee2e-user-mon",
                              "/tmp/wc-upgradee2e-user-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log2, mon2p, qmp2p, use_cd=False)
        try:
            qd._settings_wait(log2, r"boot: startup demo complete", 30)
            qd._wc_clean_desktop(mon, W, H_)
            # 2a. User file.
            mark = qd._log_size(log2)
            qd._ui_term_type(mon, W, H_, "echo upgrade-content > /docs/upgrade.txt\n")
            qd._settings_wait_after(log2, mark, r"shell: echo exited with 0", 30)
            # 2b. User settings: dark theme + green accent.
            qd._ui_open_settings_page(mon, log2, 1, "personalization")
            mark = qd._log_size(log2)
            mon.click(619, 505)                   # Sombre
            qd._settings_wait_after(log2, mark, r"settings: theme choice sombre", 20)
            qd._settings_wait_after(log2, mark, r"wm: theme dark", 20)
            qd._settings_wait_after(log2, mark, r"settings: saved", 20)
            mark = qd._log_size(log2)
            mon.click(407, 373)                   # green accent (index 1)
            qd._settings_wait_after(log2, mark, r"settings: accent 1", 20)
            qd._settings_wait_after(log2, mark, r"wm: accent 2", 20)
            qd._settings_wait_after(log2, mark, r"settings: saved", 20)
            mon.qmp.chord("alt-f4")
            time.sleep(0.5)
            # 2c. Browser cookie set by a real HTTP response.
            mark = qd._log_size(log2)
            qd._ui_term_type(mon, W, H_, "browser http://10.0.2.2:8080/setcookie\n")
            qd._settings_wait_after(log2, mark, r"wm: program window opened 'browser'", 60)
            qd._settings_wait_after(log2, mark, r"http: cookie set wc_session=abc123", 60)
            time.sleep(0.5)
            mon.qmp.chord("alt-f4")
            time.sleep(0.5)
            # 2d. Screenshot taken with Win+Shift+S (saved under /Users/user/Pictures).
            mark = qd._log_size(log2)
            mon.qmp.chord("meta_l-shift-s")
            qd._settings_wait_after(log2, mark, r"snipping: started", 20)
            time.sleep(0.5)
            mon.drag(200, 180, 400, 300)
            qd._settings_wait_after(log2, mark, r"snipping: saved (/Users/user/Pictures/Capture_\d{8}-\d{6}\.png) 400x300", 30)
            snap = re.search(r"snipping: saved (/Users/user/Pictures/Capture_\d{8}-\d{6}\.png) 400x300",
                             open(log2, errors="replace").read()[mark:]).group(1)
            time.sleep(0.5)
            qd._wc_clean_desktop(mon, W, H_)
            time.sleep(0.4)
            capture(mon, "mise-a-niveau-avant.png",
                    "version %s installee : theme sombre, fichier, cookie et capture utilisateur" % OLD)
            print("    ok: user content -> /docs/upgrade.txt, sombre + accent vert, cookie wc_session, capture %s" % snap)
            time.sleep(0.5)
        finally:
            qd._wc_close(proc, mon)

        files = H.read_store_files(disk)
        def find(suffix):
            return [k for k in files if k.endswith(suffix)]
        for suffix, label in (("docs/upgrade.txt", "document"),
                              ("cookies.txt", "cookies"),
                              (".png", "capture"),
                              ("settings.ini", "settings")):
            if not find(suffix):
                raise SystemExit("upgrade: before update, no %s in store (keys=%r)" % (label, sorted(files)))
        if b"upgrade-content" not in files[find("docs/upgrade.txt")[0]]:
            raise SystemExit("upgrade: /docs/upgrade.txt content missing")
        if b"wc_session" not in files[find("cookies.txt")[0]]:
            raise SystemExit("upgrade: cookie jar on disk has no wc_session")
        snap_name = [k for k in find(".png") if "Capture_" in k][0]
        print("    ok: store before update: %s, %s, %s, settings.ini" % (
            "docs/upgrade.txt", find("cookies.txt")[0], snap_name))

        # 3. Build the NEW package on the simulated mirror and apply it.
        subprocess.run([sys.executable, os.path.join(H.ROOT, "tools", "build", "mkupdate.py"),
                        "--version", NEW, "--outdir", webdir], check=True)
        log3, mon3p, qmp3p = ("/tmp/wc-upgradee2e-update.log",
                              "/tmp/wc-upgradee2e-update-mon",
                              "/tmp/wc-upgradee2e-update-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log3, mon3p, qmp3p, use_cd=False)
        try:
            qd._wc_clean_desktop(mon, W, H_)
            mark = qd._log_size(log3)
            qd._ui_term_type(mon, W, H_, "echo http://10.0.2.2:8080/version.txt > /update.url\n")
            qd._settings_wait_after(log3, mark, r"shell: echo exited with 0", 30)
            time.sleep(0.3)
            qd._wc_clean_desktop(mon, W, H_)
            qd._ui_open_settings_page(mon, log3, 13, "mise_a_jour")
            mark = qd._log_size(log3)
            mon.click(480, 374)                   # Verifier les mises a jour
            qd._settings_wait_after(log3, mark, r"settings: update online ok installed=%s remote=%s available=1 source=server" % (OLD.replace(".", r"\."), NEW.replace(".", r"\.")), 40)
            time.sleep(0.4)
            mark = qd._log_size(log3)
            mon.click(808, 374)                   # Telecharger la mise a jour
            qd._settings_wait_after(log3, mark, r"settings: update checksum fetch http://10\.0\.2\.2:8080/update\.wcup\.sha256", 30)
            qd._settings_wait_after(log3, mark, r"settings: update download ok version=%s verified=1 sha256=ok source=checksum-file staged=1 path=/update/staged\.pkg" % NEW.replace(".", r"\."), 60)
            qd._settings_wait_after(log3, mark, r"settings: update staged for reboot", 20)
            time.sleep(0.5)
            capture(mon, "mise-a-niveau-paquet.png", "paquet %s telecharge et verifie (SHA-256), pret pour le redemarrage" % NEW)
            # Same button reboots for real this time, keeping files, settings
            # and cookies on the installed disk.
            mark = qd._log_size(log3)
            try:
                mon.click(808, 374)               # Redémarrer pour mettre à jour
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            qd._settings_wait_after(log3, mark, r"settings: update reboot requested", 20)
            qd._settings_wait_after(log3, mark, r"power: reboot requested", 20)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                raise SystemExit("upgrade: staged button did not reset the machine")
        finally:
            qd._wc_close(proc, mon)
        print("    ok: update -> package %s staged on the %s disk (SHA-256 verified), bouton Redémarrer pour mettre à jour -> reset réel" % (NEW, OLD))
        time.sleep(0.5)

        # 4. Reboot the installed disk alone: the package is applied at boot.
        log4, mon4p, qmp4p = ("/tmp/wc-upgradee2e-reboot.log",
                              "/tmp/wc-upgradee2e-reboot-mon",
                              "/tmp/wc-upgradee2e-reboot-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log4, mon4p, qmp4p, use_cd=False)
        try:
            qd._settings_wait(log4, r"update: verified sha256 ok version=%s" % NEW.replace(".", r"\."), 60)
            qd._settings_wait(log4, r"update: applied version=%s" % NEW.replace(".", r"\."), 60)
            qd._settings_wait(log4, r"version: runtime %s" % NEW.replace(".", r"\."), 30)
            qd._settings_wait(log4, r"boot: startup demo complete", 30)
            txt4 = open(log4, errors="replace").read()
            for need in ("disk_load: file /docs/upgrade.txt",
                         "disk_load: file /Users/user/cookies.txt",
                         "wm: account loaded from disk",
                         "wm: login session user=user",
                         "settings: loaded",
                         "wm: theme dark",
                         "wm: accent 2"):
                if need not in txt4:
                    raise SystemExit("upgrade: after reboot, missing log marker %r" % need)
            if ("disk_load: file /" + snap_name) not in txt4:
                raise SystemExit("upgrade: after reboot, screenshot %s was not loaded from disk" % snap_name)
            if "wm: oobe activated" in txt4:
                raise SystemExit("upgrade: upgraded disk fell back to OOBE")

            # The cookie jar still authenticates against the local server.
            qd._wc_clean_desktop(mon, W, H_)
            mark = qd._log_size(log4)
            qd._ui_term_type(mon, W, H_, "browser http://10.0.2.2:8080/cookie-check\n")
            qd._settings_wait_after(log4, mark, r"wm: program window opened 'browser'", 60)
            qd._settings_wait_after(log4, mark, r"browser: title Cookie OK", 60)
            time.sleep(0.4)
            mon.qmp.chord("alt-f4")
            time.sleep(0.4)
            qd._wc_clean_desktop(mon, W, H_)
            time.sleep(0.5)
            capture(mon, "mise-a-niveau-bureau.png", "bureau apres mise a niveau sur place (%s, theme et fichiers conserves)" % NEW)

            # A propos must show the new version.
            mark = qd._log_size(log4)
            qd._ui_open_settings_page(mon, log4, 5, "about")
            qd._settings_wait_after(log4, mark, r"settings: about name=WindClone version=%s" % NEW.replace(".", r"\."), 30)
            time.sleep(0.5)
            capture(mon, "mise-a-niveau-a-propos.png", "A propos apres mise a niveau : version %s" % NEW)
        finally:
            qd._wc_close(proc, mon)

        files = H.read_store_files(disk)
        def find2(suffix):
            return [k for k in files if k.endswith(suffix)]
        if "upgrade-content" not in files[find2("docs/upgrade.txt")[0]].decode(errors="replace"):
            raise SystemExit("upgrade: after upgrade, /docs/upgrade.txt content changed")
        if b"wc_session" not in files[find2("cookies.txt")[0]]:
            raise SystemExit("upgrade: after upgrade, cookie jar lost wc_session")
        if not [k for k in find2(".png") if "Capture_" in k]:
            raise SystemExit("upgrade: after upgrade, screenshot missing from store")
        if find2("docs/mise-a-jour.txt") == []:
            raise SystemExit("upgrade: new package file docs/mise-a-jour.txt was not installed")
        ver = files.get("version", b"").decode(errors="replace").strip()
        if ver != NEW:
            raise SystemExit("upgrade: persisted version file is %r, expected %r" % (ver, NEW))
        print("    ok: after upgrade: document, cookies, screenshot, settings, account and package files all present")
        print("UPGRADE OK")
    finally:
        try:
            web.terminate()
            web.wait(timeout=5)
        except Exception:
            try:
                web.kill()
            except Exception:
                pass
        shutil.rmtree(webdir, ignore_errors=True)


if __name__ == "__main__":
    main()
