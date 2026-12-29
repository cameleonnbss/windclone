#!/usr/bin/env python3
"""Lot navigateur 0.1.780 : fonctions livrees, verifiees en QEMU sur l'ISO.

    python3 tools/tests/navigateur-lot3.py [iso]

Verifie :
  - favoris editables : renommer, deplacer (haut/bas), supprimer, page about:favoris ;
  - historique avec recherche : about:historique?q=... filtre titre et URL ;
  - reouverture d'un onglet ferme (Ctrl+Shift+T) avec sa page ;
  - restauration de session au redemarrage : onglet actif et onglet d'arriere-plan ;
  - persistance des favoris et de l'historique apres redemarrage.
Captures : captures/navigateur-lot3-*.png ; journaux /tmp/wc-lot3-boot{1,2}.log.
"""
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
spec = importlib.util.spec_from_file_location(
    "qd", os.path.join(os.path.dirname(HERE), "qemu", "qemu-desktop.py"))
qd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qd)

PAGES = {
    "f1.html": "Favori Un",
    "f2.html": "Favori Deux",
    "f3.html": "Page Trois",
}


def lread(log):
    try:
        return open(log, errors="replace").read()
    except OSError:
        return ""


def wait_log(log, mark, pat, timeout=90.0):
    rx = re.compile(pat)
    end = time.time() + timeout
    while time.time() < end:
        m = rx.search(lread(log)[mark:])
        if m:
            return m
        time.sleep(0.3)
    raise SystemExit("navigateur-lot3: missing %r (tail: %s)" %
                     (pat, lread(log)[-700:]))


def main():
    iso = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
    webdir = tempfile.mkdtemp(prefix="wcweb-lot3-")
    for name, ttl in PAGES.items():
        with open(os.path.join(webdir, name), "w") as fh:
            fh.write("<html><head><title>%s</title></head><body>"
                     "<h1>%s</h1><p>Page de test lot navigateur 0.1.780.</p>"
                     "<a href=\"/f2.html\">Lien favori deux</a></body></html>\n"
                     % (ttl, ttl))
    web = subprocess.Popen(
        [sys.executable, os.path.join(os.path.dirname(HERE), "net", "wcweb.py"),
         "0", webdir],
        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    report = web.stdout.readline().strip()
    if not report.startswith("PORT "):
        raise SystemExit("navigateur-lot3: wcweb did not report a port: %r" % report)
    port = int(report.split()[1])
    time.sleep(0.5)
    shots = os.path.join(ROOT, "captures")
    os.makedirs(shots, exist_ok=True)
    base = "http://10.0.2.2:%d" % port
    disk = qd._fresh_disk("lot3")
    log1 = "/tmp/wc-lot3-boot1.log"
    proc = None
    try:
        proc, mon, W, H = qd._settings_boot(
            iso, disk, log1, "/tmp/wc-lot3-boot1-mon", "/tmp/wc-lot3-boot1-qmp")
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log1)
        qd._ui_term_type(mon, W, H, "browser %s/f1.html\n" % base)
        wait_log(log1, mark, r"browser: title Favori Un", 90)
        wait_log(log1, mark, r"browser: status url=" + re.escape(base + "/f1.html") +
                 r" code=200", 30)
        time.sleep(0.5)

        # 1. Deux favoris ajoutes par Ctrl+D.
        mark = qd._log_size(log1)
        mon.key("ctrl-d")
        wait_log(log1, mark, r"browser: favorite " + re.escape(base + "/f1.html"), 20)
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + "/f2.html\n")
        wait_log(log1, mark, r"browser: title Favori Deux", 60)
        wait_log(log1, mark, r"browser: status url=" + re.escape(base + "/f2.html") +
                 r" code=200", 30)
        mark = qd._log_size(log1)
        mon.key("ctrl-d")
        wait_log(log1, mark, r"browser: favorite " + re.escape(base + "/f2.html"), 20)
        print("    ok: favoris ajoutes f1 et f2")

        # 2. Page about:favoris : renommer, deplacer, supprimer.
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("about:favoris\n")
        wait_log(log1, mark, r"browser: favorites page open 2", 30)
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-1-favoris.png"))

        mark = qd._log_size(log1)
        mon.key("r")
        time.sleep(0.4)
        for _ in range(len("Favori Un")):
            mon.key("backspace")
            time.sleep(0.05)
        mon.type_text("Titre Renomme\n")
        wait_log(log1, mark, r"browser: favorite rename " +
                 re.escape(base + "/f1.html") + r" -> Titre Renomme", 30)
        mark = qd._log_size(log1)
        mon.key("bracket_right")
        wait_log(log1, mark, r"browser: favorite move 1 -> 2", 20)
        mark = qd._log_size(log1)
        mon.key("bracket_left")
        wait_log(log1, mark, r"browser: favorite move 2 -> 1", 20)
        mark = qd._log_size(log1)
        mon.key("bracket_right")
        wait_log(log1, mark, r"browser: favorite move 1 -> 2", 20)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-2-favoris-renomme-deplace.png"))
        mark = qd._log_size(log1)
        mon.key("x")
        wait_log(log1, mark, r"browser: favorite remove " +
                 re.escape(base + "/f1.html"), 20)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-3-favoris-supprime.png"))
        print("    ok: favori renomme, deplace 1->2 puis 2->1, favori selectionne supprime")

        # 3. Historique avec recherche.
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("about:historique?q=Deux\n")
        wait_log(log1, mark, r"browser: history page \d+", 30)
        m = wait_log(log1, mark, r"browser: history search Deux shown=(\d+)", 30)
        if int(m.group(1)) != 1:
            raise SystemExit("navigateur-lot3: history search shown=%s" % m.group(1))
        time.sleep(0.5)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-4-historique-recherche.png"))
        print("    ok: historique recherche 'Deux' -> 1 resultat")

        # 4. Onglet ferme puis rouvert par Ctrl+Shift+T.
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + "/f2.html\n")
        wait_log(log1, mark, r"browser: title Favori Deux", 60)
        mark = qd._log_size(log1)
        mon.key("ctrl-t")
        wait_log(log1, mark, r"browser: tab new 2/2", 20)
        wait_log(log1, mark, r"browser: home about:home", 20)
        mark = qd._log_size(log1)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text(base + "/f3.html\n")
        wait_log(log1, mark, r"browser: title Page Trois", 60)
        mark = qd._log_size(log1)
        mon.key("ctrl-w")
        wait_log(log1, mark, r"browser: tab close onglets 1", 20)
        mark = qd._log_size(log1)
        mon.key("ctrl-shift-t")
        wait_log(log1, mark, r"browser: tab reopen " + re.escape(base + "/f3.html"), 30)
        wait_log(log1, mark, r"browser: title Page Trois", 30)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-5-onglet-rouvert.png"))
        print("    ok: Ctrl+Shift+T rouvre l'onglet f3 avec sa page")
        qd._settings_quit(proc, mon)
        proc = None
        time.sleep(0.8)

        # 5. Redemarrage sur le meme disque : session, favoris, historique.
        log2 = "/tmp/wc-lot3-boot2.log"
        proc, mon, W, H = qd._settings_boot(
            iso, disk, log2, "/tmp/wc-lot3-boot2-mon", "/tmp/wc-lot3-boot2-qmp")
        qd._wc_clean_desktop(mon, W, H)
        mark = qd._log_size(log2)
        qd._ui_run_open(mon, log2, "browser", r"wm: program window opened 'browser'", 40)
        wait_log(log2, mark, r"browser: tab restore " + re.escape(base + "/f3.html"), 40)
        wait_log(log2, mark, r"browser: tab background 1/2", 40)
        wait_log(log2, mark, r"browser: tab loaded 1/2 Favori Deux", 60)
        wait_log(log2, mark, r"browser: title Page Trois", 60)
        time.sleep(0.6)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-6-session-restauree.png"))
        mark = qd._log_size(log2)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("about:favoris\n")
        wait_log(log2, mark, r"browser: favorites page open 1", 30)
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-7-favoris-persistes.png"))
        mark = qd._log_size(log2)
        mon.key("ctrl-l")
        time.sleep(0.3)
        mon.type_text("about:historique?q=Trois\n")
        wait_log(log2, mark, r"browser: history page \d+", 30)
        m = wait_log(log2, mark, r"browser: history search Trois shown=(\d+)", 30)
        if int(m.group(1)) < 1:
            raise SystemExit("navigateur-lot3: history persisted shown=%s" % m.group(1))
        time.sleep(0.4)
        qd._shot_png(mon, os.path.join(shots, "navigateur-lot3-8-historique-persiste.png"))
        qd._settings_quit(proc, mon)
        proc = None
        shutil.copyfile(log1, os.path.join(shots, "navigateur-lot3-boot1.log"))
        shutil.copyfile(log2, os.path.join(shots, "navigateur-lot3-boot2.log"))
        print("    ok: session restauree (f3 actif + f2 en arriere-plan), "
              "1 favori et historique persistes apres redemarrage")
        print("NAVIGATEUR LOT3 TEST OK")
    finally:
        if proc is not None:
            qd._settings_quit(proc, mon)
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
