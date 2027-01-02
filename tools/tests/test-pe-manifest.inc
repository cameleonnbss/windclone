        # ---- 31. Manifeste PE (v0.1.948) ----------------------------------
        print("[31] HelloManifest.exe / HelloManifestBad.exe (manifeste PE)")
        require(r"pe: manifest none", start=0,
                what="un binaire sans manifeste garde le comportement par defaut")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloManifest.exe\n")
        require(r"pe: manifest bytes \d+", start=mark, timeout=30.0,
                what="ressource RT_MANIFEST lue")
        require(r"pe: manifest requestedExecutionLevel level=asInvoker uiAccess=false",
                start=mark, what="niveau d'execution asInvoker lu")
        require(r"pe: manifest dpiAware=true", start=mark,
                what="dpiAware=true lu")
        require(r"pe: manifest visualStyles=6", start=mark,
                what="theme visuel commun comctl32 6 lu")
        require(r"pe: manifest supportedOS=1", start=mark,
                what="supportedOS compte")
        require(r"win32: SetProcessDPIAware manifest_dpi=1", start=mark,
                what="SetProcessDPIAware tient compte du manifeste")
        require(r"win32: InitCommonControlsEx manifest_theme=1", start=mark,
                what="InitCommonControlsEx tient compte du manifeste")
        require(r"pe-manifest: dpi=ok theme=ok done", start=mark,
                timeout=15.0, what="HelloManifest.exe resultat")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (HelloManifest)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloManifestBad.exe\n")
        require(r"pe: manifest invalid", start=mark, timeout=30.0,
                what="manifeste invalide journalise et ignore")
        require(r"win32: SetProcessDPIAware manifest_dpi=0", start=mark,
                what="manifeste invalide : DPI par defaut")
        require(r"win32: InitCommonControlsEx manifest_theme=0", start=mark,
                what="manifeste invalide : theme par defaut")
        require(r"pe-manifest-bad: ran default", start=mark, timeout=15.0,
                what="HelloManifestBad.exe tourne sans erreur")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (HelloManifestBad)")

