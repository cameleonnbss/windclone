"""Update rollback scenario (annulation d'une mise a jour en cas d'echec).

1. Install WindClone on a blank disk with the wizard, point /update.url at a
   simulated mirror serving the next version, then, from Parametres > Mise a
   jour, check, download (SHA-256 verified) and press the restart button.
2. Boot the installed disk alone: the kernel applies the package and arms the
   boot guard. The machine is powered off before the desktop can start (the
   update never gets confirmed).
3. Boot again: the boot guard sees the unconfirmed trial and rolls the update
   back: previous version and files restored, history line written, runtime
   version back to the installed one.
4. Download and apply the same package again, let the desktop start: the
   update is confirmed and stays installed on the next boot.

Captures written to captures/:
  mise-a-jour-annulation-installee.png, mise-a-jour-annulation-retour.png,
  mise-a-jour-annulation-confirmee.png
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
PORT = 8086


def main():
    qd = H.load_qd()
    iso = H.iso_path()

    webdir = tempfile.mkdtemp(prefix="wc-updroll-web-")
    subprocess.run([sys.executable, os.path.join(H.ROOT, "tools", "build", "mkupdate.py"),
                    "--version", NEW, "--outdir", webdir], check=True,
                   stdout=subprocess.DEVNULL)
    web = subprocess.Popen(
        [sys.executable, os.path.join(H.ROOT, "tools", "net", "wcweb.py"), str(PORT), webdir],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)

    def capture(mon, name, label):
        H.screenshot(mon, os.path.join(H.CAPTURES, name))
        print("    capture: captures/%s (%s)" % (name, label))

    def install(tag):
        disk = H.fresh_disk("/tmp/wc-updroll-%s.img" % tag, 128)
        log, monp, qmpp = ("/tmp/wc-updroll-%s-install.log" % tag,
                           "/tmp/wc-updroll-%s-install-mon" % tag,
                           "/tmp/wc-updroll-%s-install-qmp" % tag)
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp)
        try:
            H.run_wizard(qd, mon, log, None)
            qd._settings_wait(log, r"power: reboot requested", 30)
        finally:
            qd._wc_close(proc, mon)
        print("    ok: install (%s) -> version %s installed on a blank disk" % (tag, OLD))
        time.sleep(0.5)
        return disk

    def stage_from_ui(disk, tag, capture_name):
        """Open Parametres > Mise a jour, check, download and press restart."""
        log, monp, qmpp = ("/tmp/wc-updroll-%s-stage.log" % tag,
                           "/tmp/wc-updroll-%s-stage-mon" % tag,
                           "/tmp/wc-updroll-%s-stage-qmp" % tag)
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
        try:
            qd._settings_wait(log, r"boot: startup demo complete", 30)
            qd._wc_clean_desktop(mon, W, H_)
            mark = qd._log_size(log)
            qd._ui_term_type(mon, W, H_, "echo http://10.0.2.2:%d/version.txt > /update.url\n" % PORT)
            qd._settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
            time.sleep(0.3)
            qd._wc_clean_desktop(mon, W, H_)
            opened = False
            for _attempt in range(4):
                mark = qd._log_size(log)
                mon.right_click(512, 24)
                try:
                    qd._settings_wait_after(log, mark, r"wm: context menu desktop", 10)
                    opened = True
                    break
                except SystemExit:
                    qd._wc_clean_desktop(mon, W, H_)
            if not opened:
                raise SystemExit("rollback: desktop context menu did not open")
            qd._desk_menu_click(mon, 512, 24, 7)
            qd._settings_wait(log, r"wm: desktop personalize", 30)
            qd._settings_wait(log, r"settings: page personalization", 30)
            time.sleep(0.3)
            mark = qd._log_size(log)
            mon.click(191, 88 + 112 + 13 * 30 + 15)
            qd._settings_wait_after(log, mark, r"settings: page mise_a_jour", 30)
            time.sleep(0.3)
            mark = qd._log_size(log)
            mon.click(480, 374)                   # Rechercher des mises a jour
            qd._settings_wait_after(log, mark, r"settings: update online ok installed=%s remote=%s available=1 source=server" % (OLD.replace(".", r"\."), NEW.replace(".", r"\.")), 40)
            time.sleep(0.4)
            mark = qd._log_size(log)
            mon.click(808, 374)                   # Telecharger la mise a jour
            qd._settings_wait_after(log, mark, r"settings: update checksum fetch http://10\.0\.2\.2:%d/update\.wcup\.sha256" % PORT, 30)
            qd._settings_wait_after(log, mark, r"settings: update download ok version=%s verified=1 sha256=ok source=checksum-file staged=1 path=/update/staged\.pkg" % NEW.replace(".", r"\."), 60)
            qd._settings_wait_after(log, mark, r"settings: update staged for reboot", 20)
            time.sleep(0.5)
            capture(mon, capture_name,
                    "paquet %s verifie (SHA-256) et pret, bouton Redemarrer pour mettre a jour" % NEW)
            mark = qd._log_size(log)
            try:
                mon.click(808, 374)               # Redemarrer pour mettre a jour
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            qd._settings_wait_after(log, mark, r"settings: update reboot requested", 20)
            qd._settings_wait_after(log, mark, r"power: reboot requested", 20)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                raise SystemExit("rollback: restart button did not reset the machine")
        finally:
            qd._wc_close(proc, mon)
        print("    ok: stage (%s) -> package %s downloaded, SHA-256 verified and staged from Parametres > Mise a jour" % (tag, NEW))
        time.sleep(0.5)

    try:
        # Part 1: a confirmed update stays installed.
        disk_ok = install("ok")
        stage_from_ui(disk_ok, "ok", "mise-a-jour-annulation-installee.png")
        log, monp, qmpp = ("/tmp/wc-updroll-ok-apply.log",
                           "/tmp/wc-updroll-ok-apply-mon",
                           "/tmp/wc-updroll-ok-apply-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk_ok, log, monp, qmpp, use_cd=False)
        try:
            qd._settings_wait(log, r"update: applied version=%s" % NEW.replace(".", r"\."), 60)
            qd._settings_wait(log, r"update: boot guard armed version=%s" % NEW.replace(".", r"\."), 20)
            qd._settings_wait(log, r"update: boot confirmed version=%s" % NEW.replace(".", r"\."), 30)
            qd._settings_wait(log, r"boot: startup demo complete", 30)
            txt = open(log, errors="replace").read()
            for need in ("update: verified sha256 ok version=%s" % NEW,
                         "update: applied version=%s" % NEW,
                         "update: installed files=4",
                         "Mise à jour %s installée" % NEW,
                         "update: boot confirmed version=%s" % NEW):
                if need not in txt:
                    raise SystemExit("rollback: apply boot missing %r" % need)
            time.sleep(0.5)
            capture(mon, "mise-a-jour-annulation-confirmee.png",
                    "bureau apres mise a jour confirmee : version %s" % NEW)
        finally:
            qd._wc_close(proc, mon)
        time.sleep(0.5)

        log, monp, qmpp = ("/tmp/wc-updroll-ok-final.log",
                           "/tmp/wc-updroll-ok-final-mon",
                           "/tmp/wc-updroll-ok-final-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk_ok, log, monp, qmpp, use_cd=False)
        try:
            qd._settings_wait(log, r"boot: startup demo complete", 30)
            txt = open(log, errors="replace").read()
            if "update: rollback" in txt:
                raise SystemExit("rollback: a confirmed update was rolled back on the next boot")
            if "version: runtime %s" % NEW not in txt:
                raise SystemExit("rollback: confirmed update did not keep version %s" % NEW)
        finally:
            qd._wc_close(proc, mon)
        files = H.read_store_files(disk_ok)
        etcver = files.get("etc/version", b"").decode(errors="replace").strip()
        if etcver != NEW:
            raise SystemExit("rollback: /etc/version is %r after confirmed update, expected %r" % (etcver, NEW))
        if not any(k.endswith("docs/mise-a-jour.txt") for k in files):
            raise SystemExit("rollback: confirmed update files are missing")
        if "update/boot.state" in files or "update/rollback.dat" in files:
            raise SystemExit("rollback: boot guard data left after confirmation")
        hist = files.get("update_history.ini", b"").decode(errors="replace")
        if ("Mise à jour %s installée" % NEW) not in hist:
            raise SystemExit("rollback: update_history.ini has no install entry: %r" % hist)
        print("    ok: confirmed update -> version %s kept across the next boot, guard data removed, history entry written" % NEW)
        time.sleep(0.5)

        # Part 2: an update whose first boot never reaches the desktop is rolled back.
        disk = install("bad")
        stage_from_ui(disk, "bad", "mise-a-jour-annulation-etape.png")
        log, monp, qmpp = ("/tmp/wc-updroll-bad-trial.log",
                           "/tmp/wc-updroll-bad-trial-mon",
                           "/tmp/wc-updroll-bad-trial-qmp")
        proc, mon = H.launch_vm(qd, iso, disk, log, monp, qmpp, use_cd=False, net=False)
        armed = False
        confirmed = False
        deadline = time.time() + 90
        while time.time() < deadline:
            try:
                data = open(log, "rb").read()
            except OSError:
                data = b""
            if b"update: boot confirmed version=" in data:
                confirmed = True
                break
            if b"update: applied version=%s" % NEW.encode() in data and b"update: boot guard armed" in data:
                proc.kill()
                armed = True
                break
            time.sleep(0.002)
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill()
        qd._wc_close(proc, mon)
        txt = open(log, errors="replace").read()
        if confirmed or not armed:
            raise SystemExit("rollback: could not stop the machine before confirmation (confirmed=%r armed=%r)" % (confirmed, armed))
        for need in ("update: verified sha256 ok version=%s" % NEW,
                     "update: applied version=%s" % NEW,
                     "update: boot guard armed version=%s" % NEW):
            if need not in txt:
                raise SystemExit("rollback: trial boot missing %r" % need)
        if "update: boot confirmed" in txt:
            raise SystemExit("rollback: trial boot confirmed the update before it was stopped")
        print("    ok: trial boot -> package %s applied, boot guard armed, machine stopped before the desktop confirmed" % NEW)
        time.sleep(0.5)

        log, monp, qmpp = ("/tmp/wc-updroll-bad-revert.log",
                           "/tmp/wc-updroll-bad-revert-mon",
                           "/tmp/wc-updroll-bad-revert-qmp")
        proc, mon, W, H_ = qd._wc_boot(iso, disk, log, monp, qmpp, use_cd=False)
        try:
            qd._settings_wait(log, r"update: boot guard pending tries=1 version=%s" % NEW.replace(".", r"\."), 30)
            qd._settings_wait(log, r"update: rollback reason=boot-failure installed=%s" % OLD.replace(".", r"\."), 20)
            qd._settings_wait(log, r"update: rollback complete installed=%s" % OLD.replace(".", r"\."), 20)
            qd._settings_wait(log, r"update: history .*Mise à jour %s annulée : échec au démarrage" % NEW.replace(".", r"\."), 20)
            qd._settings_wait(log, r"boot: startup demo complete", 30)
            txt = open(log, errors="replace").read()
            if "update: boot confirmed version=%s" % NEW in txt:
                raise SystemExit("rollback: the rolled back update was confirmed")
            if "version: runtime %s" % NEW in txt:
                raise SystemExit("rollback: runtime version is still %s" % NEW)
            if "update: removed /docs/mise-a-jour.txt" not in txt:
                raise SystemExit("rollback: file installed by the package was not removed")
            time.sleep(0.5)
            capture(mon, "mise-a-jour-annulation-retour.png",
                    "bureau apres retour arriere : version %s retablie" % OLD)
        finally:
            qd._wc_close(proc, mon)
        files = H.read_store_files(disk)
        etcver = files.get("etc/version", b"").decode(errors="replace").strip()
        if etcver not in ("", OLD):
            raise SystemExit("rollback: /etc/version is %r after rollback, expected %r or absent" % (etcver, OLD))
        if any(k.endswith("docs/mise-a-jour.txt") for k in files):
            raise SystemExit("rollback: file installed by the package is still present: %r" % sorted(files))
        hist = files.get("update_history.ini", b"").decode(errors="replace")
        if ("Mise à jour %s annulée : échec au démarrage" % NEW) not in hist:
            raise SystemExit("rollback: update_history.ini has no rollback entry: %r" % hist)
        if ("Mise à jour %s installée" % NEW) not in hist:
            raise SystemExit("rollback: update_history.ini has no install entry: %r" % hist)
        print("    ok: rollback -> version %s restored (etc/version %s), package files removed, history has install + rollback entries" % (OLD, etcver or "absent"))
        print("UPDATE ROLLBACK OK")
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
