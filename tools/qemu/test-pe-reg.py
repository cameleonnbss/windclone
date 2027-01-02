#!/usr/bin/env python3
"""WindClone - preuve QEMU du lot registre partage 0.1.956.

Boote l'ISO, signe en, ouvre le terminal du bureau et lance HelloReg.exe seed :
l'application ecrit dans HKCU\\Software\\WindClone des valeurs REG_SZ,
REG_EXPAND_SZ, REG_DWORD et REG_BINARY, relit les types, enumere les valeurs
et verifie ERROR_FILE_NOT_FOUND et ERROR_MORE_DATA.

Ensuite Regedit est ouvert : une recherche retrouve la valeur de l'application,
un export relit toutes les valeurs, puis la valeur Texte de
HKCU\\Software\\WindClone\\Desk est modifiee en "depuisregedit". Apres la
fermeture de Regedit, HelloReg.exe verify relit la valeur editee et controle
que les autres cles et valeurs sont intactes.

Usage : python3 tools/qemu/test-pe-reg.py [windclone.iso]
SPDX-License-Identifier: MIT
"""
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "tools", "tests"))
import _wc_harness as h  # noqa: E402

ISO = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "windclone.iso")
LOG = os.environ.get("WC_REG_LOG", "/tmp/wc-pe-reg.log")
MON = os.environ.get("WC_REG_MON", "/tmp/wc-pe-reg-mon")
QMP = os.environ.get("WC_REG_QMP", "/tmp/wc-pe-reg-qmp")


def log_text():
    try:
        with open(LOG, "r", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def wait_for(pat, start=0, timeout=30.0):
    rx = re.compile(pat)
    deadline = time.time() + timeout
    while time.time() < deadline:
        m = rx.search(log_text(), start)
        if m:
            return m
        time.sleep(0.1)
    raise SystemExit("test-pe-reg: timed out waiting for %r\n--- serial tail ---\n%s"
                     % (pat, log_text()[-1800:]))


def require(pat, start=0, timeout=30.0, what=None):
    m = wait_for(pat, start=start, timeout=timeout)
    print("  ok  %s" % (what or pat))
    return m


def type_path(mon, text):
    """Type un chemin Regedit ; QEMU refuse send-key avec le caractere \\\."""
    for i, part in enumerate(text.split("\\")):
        if i:
            mon.qmp.chord("backslash")
        if part:
            mon.type_text(part)


def main():
    if not os.path.isfile(ISO):
        raise SystemExit("test-pe-reg: missing ISO %s (run make first)" % ISO)
    for f in (LOG, MON, QMP):
        try:
            os.remove(f)
        except FileNotFoundError:
            pass

    args = ["qemu-system-x86_64", "-m", "768", "-display", "none",
            "-no-reboot", "-accel", "tcg,thread=multi",
            "-rtc", "base=2026-08-21T05:37:13,clock=vm",
            "-cdrom", ISO,
            "-device", "e1000,netdev=n0", "-netdev", "user,id=n0",
            "-serial", "file:%s" % LOG,
            "-monitor", "unix:%s,server,nowait" % MON,
            "-qmp", "unix:%s,server,nowait" % QMP]
    qd_data = os.environ.get("QEMU_DATA_DIR", "")
    if qd_data:
        args[1:1] = ["-L", qd_data]
    proc = subprocess.Popen(args, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 10.0
        while time.time() < deadline and not os.path.exists(MON):
            time.sleep(0.05)
        qd = h.load_qd()
        mon = qd.Monitor(MON, LOG)
        mon.qmp = qd.Qmp(QMP)

        m = require(r"gfx: desktop composited (\d+)x(\d+)", timeout=240.0,
                    what="desktop up")
        W, H = int(m.group(1)), int(m.group(2))
        if "wm: oobe activated" in log_text() and "wm: oobe complete" not in log_text():
            mon.key("ret")
            require(r"wm: oobe complete", timeout=90.0, what="OOBE skipped")
        if "wm: login ready" in log_text():
            lx, ly = max(0, (W - 640) // 2), max(0, (H - 460) // 2)
            for _ in range(4):
                mon.click(lx + 455, ly + 175)
                time.sleep(0.4)
                if "wm: login layout qwerty" in log_text():
                    break
            mon.key("ret")
            require(r"wm: login session", timeout=90.0, what="desktop session")
        require(r"boot: startup demo complete", timeout=120.0, what="boot complete")
        time.sleep(0.8)

        tw = min(qd.TERM_W, W - 40)
        tx, ty = W - tw - 48, H - qd.TASKBAR_H - qd.TERM_H - 60
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)

        print("[1] perun /apps/HelloReg.exe seed (API registre Win32, 4 types, enumeration)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloReg.exe seed\n")
        require(r"pe-reg: start", start=mark, timeout=60.0,
                what="HelloReg.exe demarre")
        require(r"pe-reg: create HKCU\\Software\\WindClone\\RegLot ok",
                start=mark, what="cle HKCU\\Software\\WindClone\\RegLot creee")
        require(r"pe-reg: set REG_SZ REG_EXPAND_SZ REG_DWORD REG_BINARY ok",
                start=mark, what="valeurs des quatre types ecrites")
        require(r"pe-reg: cles voisines Autre et Desk ok", start=mark,
                what="cles voisines Autre et Desk creees")
        require(r"pe-reg: query A : types et valeurs ok", start=mark,
                what="relecture A des types et valeurs")
        require(r"pe-reg: API W : chemin, valeur et enumeration ok",
                start=mark, what="API W : chemin, valeur et enumeration")
        require(r"pe-reg: RegEnumValue : 5 valeurs puis fin ok",
                start=mark, what="RegEnumValue enumere 5 valeurs")
        require(r"pe-reg: ERROR_FILE_NOT_FOUND et ERROR_MORE_DATA ok",
                start=mark, what="codes 2 et 234")
        require(r"pe-reg: RegDeleteKey et cle supprimee absente ok",
                start=mark, what="RegDeleteKey reel")
        require(r"pe-reg: seed ok", start=mark, what="seed ok")
        require(r"pe-reg: all ok", start=mark, what="HelloReg seed all ok")
        require(r"pe: exit=0", start=mark, what="pe: exit=0 (seed)")

        print("[2] Regedit retrouve les valeurs ecrites par l'application Windows")
        mark = len(log_text())
        mon.qmp.chord("meta_l-r")
        require(r"wm: run dialog opened", start=mark, timeout=20.0,
                what="boite Executer ouverte")
        mon.type_text("regedit")
        mon.key("ret")
        require(r"uac: prompt regedit", start=mark, timeout=20.0,
                what="invite UAC regedit")
        mon.key("o")
        require(r"uac: accepted", start=mark, timeout=20.0, what="UAC accepte")
        require(r"regedit: opened \d+ keys", start=mark, timeout=30.0,
                what="Regedit ouvert")
        time.sleep(0.4)
        mon.key("s")
        require(r"regedit: search mode", start=mark, timeout=20.0,
                what="mode recherche Regedit")
        mon.type_text("bonjour")
        mon.key("ret")
        require(r"regedit: search bonjour results [1-9]\d*", start=mark,
                timeout=20.0, what="recherche de la valeur AppText")
        require(r"regedit: found HKEY_CURRENT_USER\\Software\\WindClone\\RegLot",
                start=mark, what="Regedit trouve la cle ecrite par le PE")
        mon.key("g")
        require(r"regedit: path edit", start=mark, timeout=20.0,
                what="saisie de chemin Regedit")
        type_path(mon, "HKEY_CURRENT_USER\\Software\\WindClone\\RegLot")
        mon.key("ret")
        require(r"regedit: jumped HKEY_CURRENT_USER\\Software\\WindClone\\RegLot",
                start=mark, timeout=20.0, what="Regedit saute a la cle du PE")
        mon.key("o")
        require(r"regedit: export value AppText=bonjour-registre", start=mark,
                timeout=20.0, what="export Regedit : AppText=bonjour-registre")
        require(r"regedit: export value AppExpand=%windir%\\RegLot", start=mark,
                what="export Regedit : AppExpand=%windir%\\RegLot")
        require(r"regedit: export value AppDword=305419896", start=mark,
                what="export Regedit : AppDword=305419896")
        require(r"regedit: export value AppBin=DE AD BE EF", start=mark,
                what="export Regedit : AppBin=DE AD BE EF")
        require(r"regedit: export value AppWide=large-registre", start=mark,
                what="export Regedit : AppWide=large-registre")

        print("[3] Regedit modifie la valeur Desk\\Texte")
        mon.key("g")
        require(r"regedit: path edit", start=len(log_text()) - 400,
                timeout=20.0, what="saisie de chemin vers Desk")
        type_path(mon, "HKEY_CURRENT_USER\\Software\\WindClone\\Desk")
        mon.key("ret")
        require(r"regedit: jumped HKEY_CURRENT_USER\\Software\\WindClone\\Desk",
                start=mark, timeout=20.0, what="Regedit saute a Desk")
        time.sleep(0.3)
        mark = len(log_text())
        mon.key("ret")
        require(r"regedit: editing HKEY_CURRENT_USER\\Software\\WindClone\\Desk\\Texte",
                start=mark, timeout=20.0, what="edition de Desk\\Texte")
        for _ in range(7):
            mon.key("backspace")
        mon.type_text("depuisregedit")
        mon.key("ret")
        require(r"regedit: value=depuisregedit type=TEXTE", start=mark,
                timeout=20.0, what="Regedit ecrit depuisregedit")
        require(r"regedit: saved \d+ bytes applied", start=mark,
                timeout=20.0, what="Regedit enregistre /settings.ini")
        mon.key("q")
        require(r"regedit: closed", start=mark, timeout=20.0,
                what="Regedit ferme")

        print("[4] perun /apps/HelloReg.exe verify (valeur Regedit relue, autres cles intactes)")
        time.sleep(0.6)
        mon.click(tx + tw // 2, ty + qd.TITLE_H // 2)
        time.sleep(0.3)
        mark = len(log_text())
        mon.type_text("perun /apps/HelloReg.exe verify\n")
        require(r"pe-reg: start", start=mark, timeout=60.0,
                what="HelloReg.exe verify demarre")
        require(r"pe-reg: valeur editee dans Regedit relue \(desk Texte\) ok",
                start=mark, what="valeur ecrite dans Regedit relue par le PE")
        require(r"pe-reg: cles et valeurs voisines intactes ok", start=mark,
                what="autres cles et valeurs intactes")
        require(r"pe-reg: verify ok", start=mark, what="verify ok")
        require(r"pe-reg: all ok", start=mark, what="HelloReg verify all ok")
        require(r"pe: exit=0", start=mark, what="pe: exit=0 (verify)")

        print("  ok  registre Win32 partage avec le registre du bureau")
        print("TEST-PE-REG OK")
        print("TEST_EXIT=0")
        return 0
    finally:
        try:
            proc.terminate()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait()


if __name__ == "__main__":
    sys.exit(main())
