"""Distribution WindClone : page Systeme, notes de version et etat de la distribution.

Verifie les fichiers stables a cote de l'ISO, telecharge un paquet, cree un
point, applique la mise a jour (notes affichees puis relues au redemarrage),
ouvre la page Systeme (bouton Verifier les mises a jour) et l'ecran Etat de
la distribution (version, points restore/ avec date et taille reelles,
paquets appliques du journal). Ligne finale : WINDCLONE DISTRIB OK.
SPDX-License-Identifier: MIT
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "tests"))
import _wc_harness as H

OLD = H.iso_version()
NEW = H.next_version(OLD)
PORT = 18094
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


def check_manifest():
    iso = H.iso_path()
    ver = open(os.path.join(ROOT, "windclone-version.txt"), encoding="utf-8").read().strip()
    if ver != OLD:
        raise SystemExit("distrib: windclone-version.txt = %r, attendu %r" % (ver, OLD))
    h = hashlib.sha256()
    with open(iso, "rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    sha = h.hexdigest()
    shaline = open(os.path.join(ROOT, "windclone.iso.sha256"), encoding="utf-8").read().strip()
    if shaline != "%s  windclone.iso" % sha:
        raise SystemExit("distrib: windclone.iso.sha256 incoherent: %r" % shaline)
    dist = open(os.path.join(ROOT, "windclone-dist.txt"), encoding="utf-8").read()
    for need in ("version=%s\n" % OLD, "iso=windclone.iso\n", "sha256=%s\n" % sha):
        if need not in dist:
            raise SystemExit("distrib: windclone-dist.txt sans %r" % need)
    print("    ok: manifeste stable -> windclone-version.txt=%s, windclone.iso.sha256=%s, windclone-dist.txt" % (ver, sha[:16]))


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    disk = H.fresh_disk("/tmp/wc-distrib.img", 128)
    check_manifest()
    good = tempfile.mkdtemp(prefix="wc-distrib-pkg-")
    mk = os.path.join(ROOT, "tools", "build", "mkupdate.py")
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", good], check=True)
    srv = subprocess.Popen(
        [sys.executable, os.path.join(ROOT, "tools", "net", "wcweb.py"), str(PORT), good],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    try:
        l = "/tmp/wc-distrib-dl.log"
        proc, mon, _, _ = qd._wc_boot(iso, disk, l, "/tmp/wc-distrib-dl-mon",
                                      "/tmp/wc-distrib-dl-qmp", use_cd=True, boot_cd=True, mem=1024)
        try:
            open_terminal(qd, mon, l)
            mark = qd._log_size(l)
            qd._ui_term_type(mon, W, H_, "curl -s http://10.0.2.2:%d/update.wcup -o /upd/update.wcup\n" % PORT)
            qd._settings_wait_after(l, mark,
                r"shell: curl url=http://10\.0\.2\.2:%d/update\.wcup .*ok=1" % PORT, 40)
            time.sleep(0.2)
            qd._ui_term_type(mon, W, H_, "sed -i s/WINDCLONE-PC/PC-DISTRIB/ /settings.ini\n")
            time.sleep(0.5)
            mark = qd._log_size(l)
            qd._ui_term_type(mon, W, H_, "reboot\n")
            qd._settings_wait_after(l, mark, r"power: reboot requested", 30)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        store = H.read_store_files(disk)
        if b"device=PC-DISTRIB" not in store.get("settings.ini", b""):
            raise SystemExit("distrib: settings.ini sans device=PC-DISTRIB")
        print("    ok: paquet %s telecharge par curl -> /upd/update.wcup, settings.ini device=PC-DISTRIB" % NEW)

        var_upd = H.mkiso_variant("/tmp/wc-distrib-ui.iso", "WindClone", extra_cmdline="winupdateui")
        l = "/tmp/wc-distrib-ui.log"
        proc, mon = H.launch_vm(qd, var_upd, disk, l, "/tmp/wc-distrib-ui-mon",
                                "/tmp/wc-distrib-ui-qmp", use_cd=True, net=False, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"winupdate: screen opened installed=%s packages=1" % OLD.replace(".", r"\."), 90)
            mark = qd._log_size(l)
            mon.key("p")
            qd._settings_wait_after(l, mark,
                r"winrestore: point created id=1 files=[1-9]\d* bytes=\d+ version=%s" % OLD.replace(".", r"\."), 20)
            qd._settings_wait_after(l, mark, r"disk_save: done", 20)
            mark = qd._log_size(l)
            mon.key("ret")
            qd._settings_wait_after(l, mark,
                r"winupdate: applied version=%s previous=%s" % (NEW.replace(".", r"\."), OLD.replace(".", r"\.")), 60)
            qd._settings_wait_after(l, mark,
                r"winupdate: notes file=Windows/notes-%s\.txt bytes=[1-9]\d* version=%s"
                % (NEW.replace(".", r"\."), NEW.replace(".", r"\.")), 20)
            qd._settings_wait_after(l, mark,
                r"winupdate: note Notes de version WindClone %s" % NEW.replace(".", r"\."), 10)
            time.sleep(0.5)
            capture(mon, "distrib-notes.png", "notes de version affichees apres application (touche N)")
            mon.key("r")
            qd._settings_wait(l, r"winupdate: rebooting", 15)
            proc.wait(timeout=20)
        finally:
            qd._wc_close(proc, mon)
        store = H.read_store_files(disk)
        notes = store.get("Windows/notes-%s.txt" % NEW, b"")
        if b"Notes de version WindClone %s" % NEW.encode() not in notes:
            raise SystemExit("distrib: notes absentes du magasin: %r" % notes[:80])
        print("    ok: point cree, paquet applique, notes Windows/notes-%s.txt affichees et tracees" % NEW)

        l = "/tmp/wc-distrib-reboot.log"
        proc, mon, _, _ = qd._wc_boot(iso, disk, l, "/tmp/wc-distrib-reboot-mon",
                                      "/tmp/wc-distrib-reboot-qmp", use_cd=True, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"winupdate: boot notes file=Windows/notes-%s\.txt bytes=[1-9]\d* version=%s"
                              % (NEW.replace(".", r"\."), NEW.replace(".", r"\.")), 70)
            qd._settings_wait(l, r"version: runtime %s" % NEW.replace(".", r"\."), 20)
            capture(mon, "distrib-redemarrage.png", "bureau apres redemarrage, version %s" % NEW)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: apres redemarrage -> notes relues au boot, version runtime %s" % NEW)

        var_sys = H.mkiso_variant("/tmp/wc-distrib-sys.iso", "WindClone", extra_cmdline="winsysui")
        l = "/tmp/wc-distrib-sys.log"
        proc, mon = H.launch_vm(qd, var_sys, disk, l, "/tmp/wc-distrib-sys-mon",
                                "/tmp/wc-distrib-sys-qmp", use_cd=True, net=False, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"update: page Systeme demandee", 60)
            qd._settings_wait(l,
                r"winsys: page systeme version=%s source=etc/version device=PC-DISTRIB "
                r"derniere_maj=20\d\d-\d\d-\d\d \d\d:\d\d maj_source=var/log/update\.log "
                r"disque_total=[1-9]\d* disque_libre=\d+ disque_utilise=\d+ disques=\d+ "
                r"memoire_totale=[1-9]\d* memoire_libre=\d+ memoire_utilisee=\d+"
                % NEW.replace(".", r"\."), 30)
            time.sleep(0.5)
            capture(mon, "distrib-systeme.png", "page Systeme reelle (version, date, disque, memoire, nom)")
            mark = qd._log_size(l)
            mon.key("v")
            qd._settings_wait_after(l, mark, r"winsys: bouton Verifier les mises a jour -> ecran Mise a jour reel", 15)
            qd._settings_wait_after(l, mark, r"winupdate: screen opened installed=%s packages=1"
                                    % NEW.replace(".", r"\."), 20)
            mon.key("n")
            qd._settings_wait_after(l, mark,
                r"winupdate: notes file=Windows/notes-%s\.txt bytes=[1-9]\d* version=%s"
                % (NEW.replace(".", r"\."), NEW.replace(".", r"\.")), 15)
            time.sleep(0.5)
            capture(mon, "distrib-notes-apres-redemarrage.png",
                    "notes de version consultables apres redemarrage (touche N)")
            mon.key("e")
            qd._settings_wait_after(l, mark, r"winupdate: continue to desktop", 15)
            mon.key("e")
            qd._settings_wait_after(l, mark, r"winsys: continuer vers le bureau", 15)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: page Systeme reelle + bouton Verifier les mises a jour -> ecran Mise a jour reel, notes apres redemarrage")

        var_dist = H.mkiso_variant("/tmp/wc-distrib-etat.iso", "WindClone", extra_cmdline="windistui")
        l = "/tmp/wc-distrib-etat.log"
        proc, mon = H.launch_vm(qd, var_dist, disk, l, "/tmp/wc-distrib-etat-mon",
                                "/tmp/wc-distrib-etat-qmp", use_cd=True, net=False, boot_cd=True, mem=1024)
        try:
            qd._settings_wait(l, r"update: ecran Etat de la distribution demande", 60)
            qd._settings_wait(l, r"windist: ecran Etat de la distribution version=%s source=etc/version points=2 paquets=1"
                              % NEW.replace(".", r"\."), 30)
            qd._settings_wait(l, r"windist: package name=upd/update\.wcup version=%s source=var/log/update\.log"
                              % NEW.replace(".", r"\."), 10)
            time.sleep(0.5)
            capture(mon, "distrib-etat.png", "etat de la distribution : version, points restore/, paquets appliques")
            mon.key("e")
            qd._settings_wait(l, r"windist: continuer vers le bureau", 15)
        finally:
            qd._wc_close(proc, mon)
        logtxt = open(l, errors="replace").read()
        store = H.read_store_files(disk)
        for pid in ("1", "pre"):
            m = re.search(r"windist: point id=%s date=(20\d\d-\d\d-\d\d \d\d:\d\d) taille=(\d+) octets"
                          % re.escape(pid), logtxt)
            if not m:
                raise SystemExit("distrib: point %s absent du journal windist" % pid)
            real = sum(len(v) for k, v in store.items() if k.startswith("restore/%s/" % pid))
            if int(m.group(2)) != real:
                raise SystemExit("distrib: taille point %s = %s, reelle = %d" % (pid, m.group(2), real))
            if ("date %s" % m.group(1)).encode() not in store.get("restore/%s/manifest" % pid, b""):
                raise SystemExit("distrib: date point %s absente du manifeste" % pid)
        print("    ok: etat distribution -> version %s, points 1 et pre (date et taille reelles), paquet applique" % NEW)
        print("WINDCLONE DISTRIB OK")
    finally:
        srv.terminate()


if __name__ == "__main__":
    main()
