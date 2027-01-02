#!/usr/bin/env python3
"""Preuve QEMU dediee : Calculatrice scientifique et Securite Windows (0.1.959).

Calculatrice : mode scientifique, touches a la souris et au clavier, valeurs
connues (sin, cos, tan, log, ln, puissance, racine, factorielle, parentheses),
memoire M+/MR/MC, historique et reprise.
Securite Windows : base de signatures datee, protection en temps reel
activable et persistante, analyse rapide d'un dossier contenant un fichier
piege (detection reelle par signature), suppression du fichier puis analyse
propre, historique de detection conserve apres redemarrage.

Usage : python3 tools/qemu/w11_calc_security.py windclone.iso [capture.png]
"""
import importlib.util
import os
import re
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
_SPEC = importlib.util.spec_from_file_location(
    "qemu_desktop", os.path.join(_HERE, "qemu-desktop.py"))
_QD = importlib.util.module_from_spec(_SPEC)
_SPEC.loader.exec_module(_QD)
globals().update({k: v for k, v in vars(_QD).items() if not k.startswith("__")})


def run_calc_security(iso, shot=None):
    disk = _fresh_disk("calcsec")
    log = "/tmp/wc-calcsec.log"
    proc, mon, W, H = _wc_boot(iso, disk, log, "/tmp/wc-calcsec-mon",
                               "/tmp/wc-calcsec-qmp")
    try:
        _wc_clean_desktop(mon, W, H)

        # ---- Calculatrice scientifique ------------------------------------
        _ui_run_open(mon, log, "calc", r"calc: ready", 30)
        time.sleep(0.4)
        mark = _log_size(log)
        mon.click(254, 131)                 # Standard -> Scientifique
        _settings_wait_after(log, mark, r"calc: mode scientifique", 20)
        time.sleep(0.2)

        def calc_case(actions, pattern, label):
            mark = _log_size(log)
            mon.type_text("c")
            actions()
            _settings_wait_after(log, mark, pattern, 20)
            print("    calc: %s" % label)

        calc_case(lambda: (mon.click(248, 296), mon.type_text("30)=")),
                  r"calc: sin\(30\) = 0\.5\b", "sin(30) = 0.5")
        calc_case(lambda: (mon.click(334, 296), mon.type_text("60)=")),
                  r"calc: cos\(60\) = 0\.5\b", "cos(60) = 0.5")
        calc_case(lambda: (mon.click(420, 296), mon.type_text("45)=")),
                  r"calc: tan\(45\) = 1\b", "tan(45) = 1")
        calc_case(lambda: (mon.click(506, 296), mon.type_text("100)=")),
                  r"calc: log\(100\) = 2\b", "log(100) = 2")
        calc_case(lambda: (mon.click(248, 330), mon.click(506, 364), mon.type_text(")=")),
                  r"calc: ln\(e\) = 1\b", "ln(e) = 1")
        calc_case(lambda: (mon.type_text("2"), mon.click(506, 330), mon.type_text("10=")),
                  r"calc: 2 \^ 10 = 1024\b", "2^10 = 1024")
        calc_case(lambda: (mon.click(334, 330), mon.type_text("81)=")),
                  r"calc: sqrt\(81\) = 9\b", "sqrt(81) = 9")
        calc_case(lambda: mon.type_text("(2+3)*4="),
                  r"calc: \(2 \+ 3\) \* 4 = 20\b", "(2+3)*4 = 20")
        # Factorielle : bouton n! de la grille scientifique et clavier.
        calc_case(lambda: (mon.type_text("5"), mon.click(334, 571), mon.type_text("=")),
                  r"calc: 5! = 120\b", "5! = 120")
        calc_case(lambda: (mon.type_text("0"), mon.click(334, 571), mon.type_text("=")),
                  r"calc: 0! = 1\b", "0! = 1")
        calc_case(lambda: (mon.type_text("10"), mon.click(334, 571), mon.type_text("=")),
                  r"calc: 10! = 3628800\b", "10! = 3628800")
        calc_case(lambda: (mon.type_text("(2+3)"), mon.click(334, 571), mon.type_text("=")),
                  r"calc: \(2 \+ 3\)! = 120\b", "(2+3)! = 120")
        # Factorielle au clavier (touche !).
        calc_case(lambda: (mon.type_text("6!"), mon.type_text("=")),
                  r"calc: 6! = 720\b", "6! = 720 (clavier)")

        # Memoire M+ / MR / MC.
        mon.type_text("c")
        mark = _log_size(log)
        mon.type_text("9")
        mon.click(327, 131)
        _settings_wait_after(log, mark, r"calc: memoire stockee", 20)
        _settings_wait_after(log, mark, r"calc: indicateur M on", 20)
        mon.type_text("c")
        mark = _log_size(log)
        mon.click(423, 131)
        _settings_wait_after(log, mark, r"calc: memoire rappelee", 20)
        mon.type_text("=")
        _settings_wait_after(log, mark, r"calc: 9 = 9\b", 20)
        mark = _log_size(log)
        mon.click(471, 131)
        _settings_wait_after(log, mark, r"calc: memoire effacee", 20)
        _settings_wait_after(log, mark, r"calc: indicateur M off", 20)
        print("    calc: memoire M+ / MR / MC -> 9")

        # Historique : ouvrir, selectionner, reprendre puis continuer.
        mark = _log_size(log)
        mon.type_text("h")
        _settings_wait_after(log, mark, r"calc: historique ouvert", 20)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.click(430, 323)
        _settings_wait_after(log, mark, r"calc: historique selection 0", 20)
        mark = _log_size(log)
        mon.click(430, 578)
        _settings_wait_after(log, mark, r"calc: historique reprise 9\b", 20)
        mark = _log_size(log)
        mon.type_text("+1=")
        _settings_wait_after(log, mark, r"calc: 9 \+ 1 = 10\b", 20)
        mark = _log_size(log)
        mon.type_text("h")
        _settings_wait_after(log, mark, r"calc: historique ferme", 20)
        print("    calc: historique -> selection, reprise 9, +1 = 10")
        mark = _log_size(log)
        mon.key("q")
        _settings_wait_after(log, mark, r"calc: closed", 20)
        time.sleep(0.4)

        # ---- Securite Windows : fichier piege sur le Bureau -----------------
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("cmd")
        mon.key("ret")
        _settings_wait_after(log, mark, r"shell: running 'cmd' from the prompt", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.type_text("echo WINCLONE-TEST-THREAT > /Bureau/menace-test.txt\n")
        _settings_wait_after(log, mark, r"shell: echo exited with 0", 30)
        time.sleep(0.3)
        mon.qmp.chord("alt-f4")
        time.sleep(0.4)

        _wc_clean_desktop(mon, W, H)
        _ui_open_settings_page(mon, log, 12, "securite")
        time.sleep(0.4)
        _settings_wait(log, r"security: definitions version=1 date=\d{4}-\d{2}-\d{2} status=up-to-date", 10)
        print("    securite: base de signatures version 1 datee, a jour")

        # Protection en temps reel activable (desactiver puis reactiver).
        mark = _log_size(log)
        mon.click(750, 215)
        _settings_wait_after(log, mark, r"security: realtime off", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        mark = _log_size(log)
        mon.click(750, 215)
        _settings_wait_after(log, mark, r"security: realtime on", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        print("    securite: protection en temps reel desactivee puis reactivee")

        # Analyse rapide du dossier Bureau : le fichier piege est detecte.
        mark = _log_size(log)
        mon.click(700, 452)
        _settings_wait_after(log, mark, r"security: scan start", 20)
        _settings_wait_after(log, mark, r"security: threat Bureau/menace-test\.txt signature=Winclone\.Test\.Threat", 20)
        _settings_wait_after(log, mark, r"security: detection history add .*Winclone\.Test\.Threat - /Bureau/menace-test\.txt", 20)
        _, m1 = _settings_wait_after(log, mark, r"security: scan folder Bureau files=(\d+) threats=1\b", 20)
        _settings_wait_after(log, mark, r"security: scan done files=\d+ threats=1\b", 20)
        _settings_wait_after(log, mark, r"settings: security scan done files=\d+ threats=1\b", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        b_files = int(m1.group(1))
        if b_files <= 0:
            raise SystemExit("calcsec: analyse Bureau sans fichier")
        print("    securite: analyse Bureau -> %d fichiers, 1 menace detectee "
              "(Winclone.Test.Threat dans /Bureau/menace-test.txt)" % b_files)
        time.sleep(0.4)
        _shot_png(mon, "/tmp/wc-calcsec-threat.png")

        # Supprimer le fichier piege depuis le terminal.
        mark = _log_size(log)
        mon.qmp.chord("meta_l-r")
        _settings_wait_after(log, mark, r"wm: run dialog opened", 20)
        mon.type_text("cmd")
        mon.key("ret")
        _settings_wait_after(log, mark, r"shell: running 'cmd' from the prompt", 30)
        time.sleep(0.3)
        mark = _log_size(log)
        mon.type_text("del /Bureau/menace-test.txt\n")
        _settings_wait_after(log, mark, r"shell: deleted /Bureau/menace-test\.txt -", 30)
        time.sleep(0.3)
        mon.qmp.chord("alt-f4")
        time.sleep(0.4)

        # Nouvelle analyse du Bureau : plus aucune menace, un fichier en moins.
        mark = _log_size(log)
        mon.click(700, 452)
        _settings_wait_after(log, mark, r"security: scan start", 20)
        _, m2 = _settings_wait_after(log, mark, r"security: scan folder Bureau files=(\d+) threats=0\b", 20)
        _settings_wait_after(log, mark, r"security: scan done files=\d+ threats=0\b", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        if int(m2.group(1)) != b_files - 1:
            raise SystemExit("calcsec: Bureau files=%s apres suppression, attendu %d" %
                             (m2.group(1), b_files - 1))
        print("    securite: analyse Bureau apres suppression -> %s fichiers, 0 menace"
              % m2.group(1))

        # Analyse rapide de tous les dossiers utilisateur : propre.
        mark = _log_size(log)
        mon.click(450, 446)
        _settings_wait_after(log, mark, r"security: scan start", 20)
        _settings_wait_after(log, mark, r"security: scan folder Images files=\d+ threats=0\b", 20)
        _, m3 = _settings_wait_after(log, mark, r"security: scan done files=(\d+) threats=0\b", 20)
        _settings_wait_after(log, mark, r"settings: security scan done files=\d+ threats=0\b", 20)
        _settings_wait_after(log, mark, r"settings: saved", 20)
        if int(m3.group(1)) <= 0:
            raise SystemExit("calcsec: analyse rapide sans fichier")
        print("    securite: analyse rapide complete -> %s fichiers, 0 menace" % m3.group(1))
        time.sleep(0.4)
        if shot:
            _shot_png(mon, shot)
        _shot_png(mon, "/tmp/wc-calcsec-done.png")
    finally:
        _wc_close(proc, mon)

    # ---- Redemarrage sur le meme disque : etat et historique conserves ----
    time.sleep(0.5)
    log2 = "/tmp/wc-calcsec-boot2.log"
    proc2, mon2, W2, H2 = _wc_boot(iso, disk, log2, "/tmp/wc-calcsec-mon2",
                                   "/tmp/wc-calcsec-qmp2")
    try:
        _settings_wait(log2, r"settings: loaded", 60)
        txt2 = _settings_wait(log2,
            r"security protection=active last=\d{4}-\d{2}-\d{2} \d{2}:\d{2} files=(\d+) rt=on threats=0 base=\d{4}-\d{2}-\d{2} hist=1", 20)
        bm = re.search(
            r"security protection=active last=\d{4}-\d{2}-\d{2} \d{2}:\d{2} files=(\d+) rt=on threats=0 base=\d{4}-\d{2}-\d{2} hist=1", txt2)
        _wc_clean_desktop(mon2, W2, H2)
        _ui_open_settings_page(mon2, log2, 12, "securite")
        time.sleep(0.5)
        _shot_png(mon2, "/tmp/wc-calcsec-reboot.png")
    finally:
        _wc_close(proc2, mon2)
    print("    securite: apres redemarrage -> %s fichiers, protection temps reel "
          "active, historique de detection conserve (1 entree)" % bm.group(1))
    print("    ok: calc_security -> calculatrice scientifique (sin/cos/tan/log/ln/"
          "puissance/racine/factorielle/parentheses/memoire/historique, valeurs "
          "connues exactes) et Securite Windows (base datee, temps reel "
          "activable, analyse Bureau detecte 1 menace puis 0 apres suppression, "
          "analyse rapide 0 menace, historique conserve au redemarrage) OK")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("usage: w11_calc_security.py <iso> [capture.png]")
    run_calc_security(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None)
