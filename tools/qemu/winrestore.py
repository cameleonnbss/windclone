"""Points de restauration et desinstallation d'une mise a jour.

1. Telecharge un paquet 0.1.960 par curl, cree un point de restauration (P),
   revient au bureau, modifie /settings.ini et /etc/logrotate.conf puis ajoute
   /etc/ajoute.txt, puis redemarre.
2. Rouvre l'ecran Mise a jour : restaure le point (T) -> /settings.ini et /etc/logrotate.conf retrouvent
   leur contenu d'origine et /etc/ajoute.txt est supprime.
3. Installe le paquet (Entree ; sauvegarde automatique restore/pre), puis
   desinstalle la mise a jour (U : fichiers remis, version 0.1.959) et
   redemarre : la version runtime est de nouveau 0.1.959.

Captures : captures/winrestore-point.png, captures/winrestore-restaure.png,
captures/winrestore-installe.png, captures/winrestore-desinstalle.png,
captures/winrestore-apres-redemarrage.png.
SPDX-License-Identifier: MIT
"""
import os
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "tests"))
import _wc_harness as H

OLD = H.iso_version()
NEW = H.next_version(OLD)
PORT = 18093
W, H_ = 1024, 768


def capture(mon, name, label):
    H.screenshot(mon, os.path.join(H.CAPTURES, name))
    print("    capture: captures/%s (%s)" % (name, label))


def open_terminal(qd, mon, log):
    mark = qd._log_size(log)
    mon.qmp.chord("meta_l-r")
    qd._settings_wait_after(log, mark, r"wm: run dialog opened", 15)
    mon.type_text("terminal")
    mark = qd._log_size(log)
    mon.key("ret")
    qd._settings_wait_after(log, mark, r"wm: terminal opened at", 30)
    time.sleep(0.5)


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    disk = H.fresh_disk("/tmp/wc-winrestore.img", 128)
    good = tempfile.mkdtemp(prefix="wc-winrestore-pkg-")
    mk = os.path.join(ROOT, "tools", "build", "mkupdate.py")
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", good], check=True)
    srv = subprocess.Popen(
        [sys.executable, os.path.join(ROOT, "tools", "net", "wcweb.py"), str(PORT), good],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    try:
        # 0. Telechargement reel du paquet.
        l = "/tmp/wc-winrestore-dl.log"
        proc, mon, _, _ = qd._wc_boot(iso, disk, l,
                                      "/tmp/wc-winrestore-dl-mon",
                                      "/tmp/wc-winrestore-dl-qmp",
                                      use_cd=True, boot_cd=True, mem=1024)
        try:
            open_terminal(qd, mon, l)
            mark = qd._log_size(l)
            qd._ui_term_type(mon, W, H_,
                             "curl -s http://10.0.2.2:%d/update.wcup -o /upd/update.wcup\n" % PORT)
            qd._settings_wait_after(
                l, mark,
                r"shell: curl url=http://10\.0\.2\.2:%d/update\.wcup .*ok=1" % PORT, 40)
            time.sleep(0.2)
            mark = qd._log_size(l)
            qd._ui_term_type(mon, W, H_, "reboot\n")
            qd._settings_wait_after(l, mark, r"power: reboot requested", 30)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: paquet %s telecharge par curl -> /upd/update.wcup" % NEW)

        # 1. Point de restauration, puis modification de fichiers systeme.
        var_iso = H.mkiso_variant("/tmp/wc-winrestore-ui.iso", "WindClone",
                                  extra_cmdline="winupdateui")
        l = "/tmp/wc-winrestore-a.log"
        proc, mon = H.launch_vm(qd, var_iso, disk, l,
                                "/tmp/wc-winrestore-a-mon",
                                "/tmp/wc-winrestore-a-qmp",
                                use_cd=True, net=False, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"winupdate: screen opened installed=%s packages=1"
                              % OLD.replace(".", r"\."), 90)
            mark = qd._log_size(l)
            mon.key("p")
            qd._settings_wait_after(l, mark,
                r"winrestore: point created id=1 files=[1-9]\d* bytes=\d+ version=%s"
                % OLD.replace(".", r"\."), 20)
            qd._settings_wait_after(l, mark, r"disk_save: done", 20)
            time.sleep(0.5)
            capture(mon, "winrestore-point.png", "point de restauration cree (touche P)")
            orig = H.read_store_files(disk)
            orig_settings = orig.get("settings.ini", b"")
            orig_log = orig.get("etc/logrotate.conf", b"")
            if "restore/1/manifest" not in orig:
                raise SystemExit("winrestore: manifeste du point absent")
            mark = qd._log_size(l)
            mon.key("r")
            qd._settings_wait_after(l, mark, r"winupdate: rebooting", 15)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        # Modification de fichiers systeme dans le bureau (demarrage normal).
        l = "/tmp/wc-winrestore-mod.log"
        proc, mon, _, _ = qd._wc_boot(iso, disk, l,
                                      "/tmp/wc-winrestore-mod-mon",
                                      "/tmp/wc-winrestore-mod-qmp",
                                      use_cd=True, boot_cd=True, mem=1024)
        try:
            open_terminal(qd, mon, l)
            qd._ui_term_type(mon, W, H_, "echo hacked > /settings.ini\n")
            time.sleep(0.5)
            qd._ui_term_type(mon, W, H_, "echo hacked > /etc/logrotate.conf\n")
            time.sleep(0.5)
            qd._ui_term_type(mon, W, H_, "echo ajoute > /etc/ajoute.txt\n")
            time.sleep(0.5)
            mark = qd._log_size(l)
            qd._ui_term_type(mon, W, H_, "reboot\n")
            qd._settings_wait_after(l, mark, r"power: reboot requested", 30)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        mod = H.read_store_files(disk)
        if mod.get("settings.ini") == orig_settings:
            raise SystemExit("winrestore: settings.ini non modifie")
        if mod.get("etc/logrotate.conf") == orig_log:
            raise SystemExit("winrestore: etc/logrotate.conf non modifie")
        if "etc/ajoute.txt" not in mod:
            raise SystemExit("winrestore: /etc/ajoute.txt non cree")
        print("    ok: /settings.ini et /etc/logrotate.conf modifies, /etc/ajoute.txt ajoute apres le point")

        # 2. Restauration du point, installation puis desinstallation.
        l = "/tmp/wc-winrestore-b.log"
        proc, mon = H.launch_vm(qd, var_iso, disk, l,
                                "/tmp/wc-winrestore-b-mon",
                                "/tmp/wc-winrestore-b-qmp",
                                use_cd=True, net=False, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"winupdate: screen opened installed=%s packages=1"
                              % OLD.replace(".", r"\."), 90)
            mark = qd._log_size(l)
            mon.key("t")
            qd._settings_wait_after(l, mark,
                r"winrestore: restored id=1 files=[1-9]\d* removed=[1-9]\d* version=%s"
                % OLD.replace(".", r"\."), 30)
            time.sleep(0.5)
            capture(mon, "winrestore-restaure.png", "point de restauration restaure (touche T)")
            after = H.read_store_files(disk)
            if b"winrestore: restauration point 1" not in after.get("var/log/update.log", b""):
                raise SystemExit("winrestore: journal de restauration absent")
            if after.get("settings.ini") != orig_settings:
                raise SystemExit("winrestore: settings.ini non restaure: %r"
                                 % after.get("settings.ini", b"")[:60])
            if after.get("etc/logrotate.conf") != orig_log:
                raise SystemExit("winrestore: etc/logrotate.conf non restaure")
            if "etc/ajoute.txt" in after:
                raise SystemExit("winrestore: /etc/ajoute.txt toujours present")
            print("    ok: restauration reelle -> /settings.ini et /etc/logrotate.conf d'origine, /etc/ajoute.txt supprime")

            mark = qd._log_size(l)
            mon.key("ret")
            qd._settings_wait_after(l, mark, r"winrestore: point created id=pre files=", 30)
            qd._settings_wait_after(l, mark, r"winupdate: applied version=%s previous=%s"
                                    % (NEW.replace(".", r"\."), OLD.replace(".", r"\.")), 60)
            time.sleep(0.5)
            capture(mon, "winrestore-installe.png", "mise a jour %s installee, sauvegarde pre" % NEW)
            mark = qd._log_size(l)
            mon.key("u")
            qd._settings_wait_after(l, mark,
                r"winrestore: uninstalled version=%s restored_version=%s backup=pre files_restored=[1-9]\d*"
                % (NEW.replace(".", r"\."), OLD.replace(".", r"\.")), 30)
            time.sleep(0.5)
            capture(mon, "winrestore-desinstalle.png", "mise a jour desinstallee, version %s" % OLD)
            fin = H.read_store_files(disk)
            ver = fin.get("etc/version", b"").strip().decode()
            if ver not in ("", OLD):
                raise SystemExit("winrestore: etc/version = %r" % ver)
            if "Windows/windclone-update.txt" in fin:
                raise SystemExit("winrestore: fichier de mise a jour non supprime")
            if b"winrestore: desinstalle mise a jour" not in fin.get("var/log/update.log", b""):
                raise SystemExit("winrestore: journal desinstallation absent")
            print("    ok: desinstallation -> version %s (etc/version retire), /Windows/windclone-update.txt retire" % OLD)
            mon.key("r")
            qd._settings_wait(l, r"winupdate: rebooting", 15)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)

        # 3. Redemarrage normal : version 0.1.959 et sauvegarde pre presente.
        l = "/tmp/wc-winrestore-c.log"
        proc, mon, _, _ = qd._wc_boot(iso, disk, l,
                                      "/tmp/wc-winrestore-c-mon",
                                      "/tmp/wc-winrestore-c-qmp",
                                      use_cd=True, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"winrestore: boot backup=pre present version=%s"
                              % OLD.replace(".", r"\."), 60)
            qd._settings_wait(l, r"version: runtime %s" % OLD.replace(".", r"\."), 20)
            time.sleep(0.5)
            capture(mon, "winrestore-apres-redemarrage.png",
                    "bureau apres desinstallation, version %s" % OLD)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: apres redemarrage -> version runtime %s" % OLD)
        print("WINDOWS RESTORE OK")
    finally:
        srv.terminate()


if __name__ == "__main__":
    main()
