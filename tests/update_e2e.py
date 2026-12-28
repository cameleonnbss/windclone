"""Update scenario: from the Settings > Mise a jour page, check a newer
version online (simulated mirror: version.txt + update.wcup +
update.wcup.sha256), reject a package with a bad header SHA-256 and a valid
package whose detached checksum file disagrees, then download and stage a
valid package whose SHA-256 matches both the header and update.wcup.sha256;
after reboot the kernel applies it and the version shown in A propos is the
new one.

Captures written to captures/:
  mise-a-jour-447-avant.png, mise-a-jour-447-disponible.png,
  mise-a-jour-447-echec-verification.png, mise-a-jour-447-telechargee.png,
  mise-a-jour-447-apres-redemarrage.png, mise-a-jour-447-a-propos.png
SPDX-License-Identifier: MIT
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _wc_harness as H

OLD = H.iso_version()
NEW = H.next_version(OLD)
PORT_BAD = 18084
PORT_GOOD = 18083
PORT_BADSIG = 18085


def main():
    qd = H.load_qd()
    iso = H.iso_path()
    disk = H.fresh_disk("/tmp/wc-update-e2e.img", 128)

    good = tempfile.mkdtemp(prefix="wc-upd-good-")
    bad = tempfile.mkdtemp(prefix="wc-upd-bad-")
    badsig = tempfile.mkdtemp(prefix="wc-upd-badsig-")
    mk = os.path.join(H.ROOT, "tools", "build", "mkupdate.py")
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", good], check=True)
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", bad, "--corrupt-hash"], check=True)
    subprocess.run([sys.executable, mk, "--version", NEW, "--outdir", badsig], check=True)
    # Valid package, but the published detached SHA-256 file is wrong.
    with open(os.path.join(badsig, "update.wcup.sha256"), "w") as fh:
        fh.write("0" * 64 + "  update.wcup\n")
    if not os.path.isfile(os.path.join(good, "update.wcup.sha256")):
        raise SystemExit("update: mkupdate.py did not write update.wcup.sha256")
    web = []
    for port, d in ((PORT_GOOD, good), (PORT_BAD, bad), (PORT_BADSIG, badsig)):
        web.append(subprocess.Popen(
            [sys.executable, os.path.join(H.ROOT, "tools", "net", "wcweb.py"), str(port), d],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    time.sleep(1.0)

    def capture(mon, name, label):
        H.screenshot(mon, os.path.join(H.CAPTURES, name))
        print("    capture: captures/%s (%s)" % (name, label))

    try:
        log, monp, qmpp = ("/tmp/wc-updatee2e-boot1.log",
                           "/tmp/wc-updatee2e-boot1-mon",
                           "/tmp/wc-updatee2e-boot1-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
        try:
            # Point /update.url at the BAD repository first (corrupted hash).
            mark = qd._log_size(log)
            qd._ui_term_type(mon, W, H_, "echo http://10.0.2.2:%d/version.txt > /update.url\n" % PORT_BAD)
            qd._settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
            time.sleep(0.3)
            qd._wc_clean_desktop(mon, W, H_)
            qd._ui_open_settings_page(mon, log, 13, "mise_a_jour")
            time.sleep(0.4)
            capture(mon, "mise-a-jour-447-avant.png", "page Mise a jour, version %s" % OLD)

            mark = qd._log_size(log)
            mon.click(480, 374)   # Verifier les mises a jour
            qd._settings_wait_after(log, mark, r"settings: update online ok installed=%s remote=%s available=1" % (OLD.replace(".", r"\."), NEW.replace(".", r"\.")), 40)
            qd._settings_wait_after(log, mark, r"settings: update last=2026-08-21 05:\d{2} result=Mise à jour disponible : %s" % NEW.replace(".", r"\."), 20)
            time.sleep(0.5)
            capture(mon, "mise-a-jour-447-disponible.png", "%s -> %s disponible" % (OLD, NEW))

            # Download the corrupted package: must be rejected by the hash check.
            mark = qd._log_size(log)
            mon.click(808, 374)   # Telecharger la mise a jour
            qd._settings_wait_after(log, mark, r"settings: update download start http://10\.0\.2\.2:%d/update\.wcup" % PORT_BAD, 20)
            qd._settings_wait_after(log, mark, r"settings: update verify failed sha256 mismatch", 60)
            qd._settings_wait_after(log, mark, r"settings: update download failed verify=1", 20)
            time.sleep(0.5)
            capture(mon, "mise-a-jour-447-echec-verification.png", "paquet invalide refuse (SHA-256)")
            txt = open(log, errors="replace").read()
            if "settings: update staged for reboot" in txt:
                raise SystemExit("update: corrupted package was staged")

            # Valid package but wrong detached SHA-256 file: must be rejected too.
            mon.qmp.chord("alt-f4")
            time.sleep(0.4)
            mark = qd._log_size(log)
            qd._ui_term_type(mon, W, H_, "echo http://10.0.2.2:%d/version.txt > /update.url\n" % PORT_BADSIG)
            qd._settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
            time.sleep(0.3)
            qd._wc_clean_desktop(mon, W, H_)
            qd._ui_open_settings_page(mon, log, 13, "mise_a_jour")
            time.sleep(0.3)
            mark = qd._log_size(log)
            mon.click(480, 374)
            qd._settings_wait_after(log, mark, r"settings: update online ok installed=%s remote=%s available=1 source=server" % (OLD.replace(".", r"\."), NEW.replace(".", r"\.")), 40)
            time.sleep(0.3)
            mark = qd._log_size(log)
            mon.click(808, 374)
            qd._settings_wait_after(log, mark, r"settings: update checksum fetch http://10\.0\.2\.2:%d/update\.wcup\.sha256" % PORT_BADSIG, 30)
            qd._settings_wait_after(log, mark, r"settings: update verify failed sha256 mismatch source=checksum-file", 60)
            qd._settings_wait_after(log, mark, r"settings: update download failed verify=1", 20)
            txt = open(log, errors="replace").read()
            if "settings: update staged for reboot" in txt:
                raise SystemExit("update: package with a wrong detached SHA-256 was staged")

            # Point at the good repository and retry from the same page.
            mon.qmp.chord("alt-f4")
            time.sleep(0.4)
            mark = qd._log_size(log)
            qd._ui_term_type(mon, W, H_, "echo http://10.0.2.2:%d/version.txt > /update.url\n" % PORT_GOOD)
            qd._settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
            time.sleep(0.3)
            qd._wc_clean_desktop(mon, W, H_)
            qd._ui_open_settings_page(mon, log, 13, "mise_a_jour")
            time.sleep(0.3)
            mark = qd._log_size(log)
            mon.click(480, 374)
            qd._settings_wait_after(log, mark, r"settings: update online ok installed=%s remote=%s available=1 source=server" % (OLD.replace(".", r"\."), NEW.replace(".", r"\.")), 40)
            time.sleep(0.3)
            mark = qd._log_size(log)
            mon.click(808, 374)
            qd._settings_wait_after(log, mark, r"settings: update download start http://10\.0\.2\.2:%d/update\.wcup source=server" % PORT_GOOD, 20)
            qd._settings_wait_after(log, mark, r"settings: update checksum fetch http://10\.0\.2\.2:%d/update\.wcup\.sha256" % PORT_GOOD, 30)
            qd._settings_wait_after(log, mark, r"settings: update download ok version=%s verified=1 sha256=ok source=checksum-file staged=1 path=/update/staged\.pkg" % NEW.replace(".", r"\."), 60)
            qd._settings_wait_after(log, mark, r"settings: update staged for reboot", 20)
            time.sleep(0.5)
            capture(mon, "mise-a-jour-447-telechargee.png", "paquet verifie (SHA-256 du paquet) et pret pour le redemarrage")
            # The staged button now really reboots the machine ("Redémarrer
            # pour mettre à jour"): power_reboot syncs the store and resets.
            mark = qd._log_size(log)
            try:
                mon.click(808, 374)
            except (BrokenPipeError, ConnectionResetError, OSError):
                # The reset lands while the button-up event is sent.
                pass
            qd._settings_wait_after(log, mark, r"settings: update apply requested", 20)
            qd._settings_wait_after(log, mark, r"settings: update reboot requested", 20)
            qd._settings_wait_after(log, mark, r"power: reboot requested", 20)
            qd._settings_wait_after(log, mark, r"power: syncing open files", 20)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                raise SystemExit("update: staged button did not reset the machine")
        finally:
            qd._wc_close(proc, mon)
        print("    ok: update -> version %s detected, bad header SHA-256 and bad detached checksum rejected, good package verified (source=checksum-file) and staged" % NEW)
        print("    ok: update -> bouton Redémarrer pour mettre à jour -> reset réel de la machine")
        time.sleep(0.5)

        # Reboot: update_boot applies the staged package before the desktop.
        log2, mon2p, qmp2p = ("/tmp/wc-updatee2e-boot2.log",
                              "/tmp/wc-updatee2e-boot2-mon",
                              "/tmp/wc-updatee2e-boot2-qmp")
        proc2, mon2, W2, H2 = qd._wc_boot(iso, disk, log2, mon2p, qmp2p)
        try:
            qd._settings_wait(log2, r"update: verified sha256 ok version=%s" % NEW.replace(".", r"\."), 60)
            qd._settings_wait(log2, r"update: applied version=%s" % NEW.replace(".", r"\."), 60)
            qd._settings_wait(log2, r"version: runtime %s" % NEW.replace(".", r"\."), 30)
            txt2 = open(log2, errors="replace").read()
            if "update: installed files=" not in txt2:
                raise SystemExit("update: applied package did not install its files")
            time.sleep(0.4)
            qd._wc_clean_desktop(mon2, W2, H2)
            qd._ui_open_settings_page(mon2, log2, 13, "mise_a_jour")
            time.sleep(0.5)
            capture(mon2, "mise-a-jour-447-apres-redemarrage.png", "page Mise a jour apres redemarrage (%s)" % NEW)
            mon2.qmp.chord("alt-f4")
            time.sleep(0.4)
            qd._ui_open_settings_page(mon2, log2, 5, "about")
            qd._settings_wait(log2, r"settings: about name=WindClone version=%s" % NEW.replace(".", r"\."), 30)
            time.sleep(0.5)
            capture(mon2, "mise-a-jour-447-a-propos.png", "A propos apres redemarrage (%s)" % NEW)
        finally:
            qd._wc_close(proc2, mon2)
        print("    ok: update -> staged package applied at boot; A propos shows version %s" % NEW)
        print("UPDATE OK")
    finally:
        for p in web:
            try:
                p.terminate()
                p.wait(timeout=5)
            except Exception:
                try:
                    p.kill()
                except Exception:
                    pass
        shutil.rmtree(good, ignore_errors=True)
        shutil.rmtree(bad, ignore_errors=True)
        shutil.rmtree(badsig, ignore_errors=True)


if __name__ == "__main__":
    main()
