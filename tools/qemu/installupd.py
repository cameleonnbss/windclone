"""Windows Update reelle : telechargement, ecran paquets, application, reboot.

1. Demarre l'ISO live ; dans le terminal, telecharge en HTTP (curl) le paquet
   update.wcup vers /upd/update.wcup et un paquet corrompu vers
   /upd/bad.wcup, puis redemarre (store persiste sur le disque).
2. Redemarre avec l'option noyau `winupdateui` : l'ecran Mise a jour Windows
   liste les paquets (nom, version, taille, etat disponible / echec), affiche
   le journal (touche J), applique le paquet (Entree) : ecriture reelle dans
   /Windows/, /etc/version mis a jour, journal /var/log/update.log.
3. Redemarre : la version runtime est la nouvelle et /Windows/ contient le
   fichier du paquet ; le journal persiste sur le disque.

Captures : captures/winupdate-paquets.png, captures/winupdate-journal.png,
captures/winupdate-installe.png, captures/winupdate-apres-redemarrage.png.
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
PORT_GOOD = 18091
PORT_BAD = 18092


def capture(mon, name, label):
    H.screenshot(mon, os.path.join(H.CAPTURES, name))
    print("    capture: captures/%s (%s)" % (name, label))


def open_terminal(qd, mon, log, W, H_):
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
    disk = H.fresh_disk("/tmp/wc-installupd.img", 128)

    good = tempfile.mkdtemp(prefix="wc-winupd-good-")
    bad = tempfile.mkdtemp(prefix="wc-winupd-bad-")
    mk = os.path.join(ROOT, "tools", "build", "mkupdate.py")
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", good], check=True)
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", bad,
                    "--corrupt-hash"], check=True)
    servers = []
    for port, d in ((PORT_GOOD, good), (PORT_BAD, bad)):
        servers.append(subprocess.Popen(
            [sys.executable, os.path.join(ROOT, "tools", "net", "wcweb.py"), str(port), d],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    time.sleep(1.0)

    try:
        # 1. Telechargement reel des paquets dans le terminal.
        l = "/tmp/wc-installupd-dl.log"
        proc, mon, W, H_ = qd._wc_boot(iso, disk, l,
                                       "/tmp/wc-installupd-dl-mon",
                                       "/tmp/wc-installupd-dl-qmp",
                                       use_cd=True, boot_cd=True, mem=1024)
        try:
            open_terminal(qd, mon, l, W, H_)
            for dest, port in (("/upd/update.wcup", PORT_GOOD),
                               ("/upd/bad.wcup", PORT_BAD)):
                mark = qd._log_size(l)
                qd._ui_term_type(mon, W, H_,
                                 "curl -s http://10.0.2.2:%d/update.wcup -o %s\n" % (port, dest))
                qd._settings_wait_after(
                    l, mark,
                    r"shell: curl url=http://10\.0\.2\.2:%d/update\.wcup .*ok=1" % port,
                    40)
                time.sleep(0.2)
            proc_store = H.read_store_files(disk)
            mark = qd._log_size(l)
            qd._ui_term_type(mon, W, H_, "reboot\n")
            qd._settings_wait_after(l, mark, r"power: reboot requested", 30)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: telechargement HTTP reel -> /upd/update.wcup et /upd/bad.wcup")
        time.sleep(0.5)

        # 2. Ecran Mise a jour Windows (option noyau winupdateui).
        var_iso = H.mkiso_variant("/tmp/wc-installupd-winui.iso", "WindClone",
                                  extra_cmdline="winupdateui")
        l = "/tmp/wc-installupd-ui.log"
        proc, mon = H.launch_vm(qd, var_iso, disk, l,
                                "/tmp/wc-installupd-ui-mon",
                                "/tmp/wc-installupd-ui-qmp",
                                use_cd=True, net=False, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"update: ecran Mise a jour Windows demande", 60)
            qd._settings_wait(l, r"winupdate: screen opened installed=%s packages=2"
                              % OLD.replace(".", r"\."), 30)
            txt = open(l, errors="replace").read()
            for need in ("winupdate: package name=upd/update.wcup version=%s" % NEW,
                         "winupdate: package name=upd/bad.wcup version=inconnue",
                         "state=echec"):
                if need not in txt:
                    raise SystemExit("winupdate: missing %r in screen log" % need)
            time.sleep(0.5)
            capture(mon, "winupdate-paquets.png",
                    "ecran Mise a jour : 2 paquets, taille et etat (disponible, echec)")
            mark = qd._log_size(l)
            mon.key("ret")
            qd._settings_wait_after(l, mark, r"winupdate: applying name=upd/update\.wcup", 15)
            qd._settings_wait_after(l, mark, r"winupdate: applied version=%s previous=%s"
                                    % (NEW.replace(".", r"\."), OLD.replace(".", r"\.")), 60)
            qd._settings_wait_after(l, mark,
                r"winupdate: package=upd/update\.wcup state=installe version=%s" % NEW.replace(".", r"\."), 20)
            time.sleep(0.5)
            capture(mon, "winupdate-installe.png", "paquet applique, etat installe, journal en bas")
            mark = qd._log_size(l)
            mon.key("j")
            qd._settings_wait_after(l, mark, r"winupdate: journal bytes=\d+ lines=[1-9]\d*", 15)
            qd._settings_wait_after(l, mark, r"winupdate: journal .*winupdate: applique upd/update\.wcup version=%s" % NEW.replace(".", r"\."), 10)
            time.sleep(0.5)
            capture(mon, "winupdate-journal.png", "journal des mises a jour consultable a l'ecran (touche J)")
            mon.key("j")
            time.sleep(0.3)
            mon.key("r")
            qd._settings_wait(l, r"winupdate: rebooting", 15)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        files = H.read_store_files(disk)
        if files.get("etc/version", b"").strip().decode() != NEW:
            raise SystemExit("winupdate: etc/version = %r" % files.get("etc/version"))
        win = files.get("Windows/windclone-update.txt", b"")
        if NEW.encode() not in win:
            raise SystemExit("winupdate: /Windows/windclone-update.txt = %r" % win)
        journal = files.get("var/log/update.log", b"")
        if b"winupdate: applique upd/update.wcup" not in journal:
            raise SystemExit("winupdate: journal missing: %r" % journal[:200])
        print("    ok: ecran -> paquets listes (taille, etat), journal, application dans /Windows/")
        print("    ok: /Windows/windclone-update.txt ecrit, /etc/version=%s, journal /var/log/update.log (%d octets)"
              % (NEW, len(journal)))
        time.sleep(0.5)

        # 3. Redemarrage : nouvelle version lue au demarrage, fichier et journal presents.
        l = "/tmp/wc-installupd-reboot.log"
        proc, mon, W, H_ = qd._wc_boot(iso, disk, l,
                                       "/tmp/wc-installupd-reboot-mon",
                                       "/tmp/wc-installupd-reboot-qmp",
                                       use_cd=True, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"winupdate: boot windows_file=/Windows/windclone-update\.txt", 60)
            qd._settings_wait(l, r"version: runtime %s" % NEW.replace(".", r"\."), 20)
            txt = open(l, errors="replace").read()
            if ("winupdate: boot windows_file=/Windows/windclone-update.txt bytes=" not in txt
                    or ("version=%s content=" % NEW) not in txt):
                raise SystemExit("winupdate: boot check missing in log")
            time.sleep(0.5)
            capture(mon, "winupdate-apres-redemarrage.png",
                    "bureau apres redemarrage, version %s" % NEW)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: apres redemarrage -> version runtime %s, /Windows/windclone-update.txt present, journal persiste" % NEW)
        print("WINDOWS UPDATE OK")
    finally:
        for s in servers:
            s.terminate()


if __name__ == "__main__":
    main()
