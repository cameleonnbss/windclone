        # ---- 27. UCRT large : __stdio_common_vfwprintf / vswprintf (0.1.898) ---
        print("[27] HelloCompat ucrtwide (__stdio_common_vfwprintf, __stdio_common_vswprintf)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe ucrtwide\n")
        require(r"pe-compat: ucrtwide ligne bonjour 42 beef 2\.5", start=mark,
                timeout=30.0,
                what="vfwprintf large ecrit sur la sortie standard")
        require(r"pe-compat: ucrtwide vswprintf='SW valeur=7' n1=\d+ result=ok",
                start=mark, timeout=15.0,
                what="vswprintf large remplit le tampon UTF-16")
        require(r"pe-compat: ucrtwide ok", start=mark, what="ucrtwide ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (ucrtwide)")

        # ---- 28. Dialogues depuis les ressources (0.1.898) -----------------
        print("[28] HelloCompat resdlg (DialogBoxParamA DLGTEMPLATE, DialogBoxParamW DLGTEMPLATEEX)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe resdlg\n")
        require(r"win32: DialogBoxParam res bytes \d+", start=mark, timeout=30.0,
                what="ressource RT_DIALOG trouvee")
        require(r"win32: DialogBoxParam hwnd 0x[0-9a-f]+ title 'Dialogue ressource A' items 4",
                start=mark, timeout=15.0,
                what="DLGTEMPLATE ANSI lu : titre et 4 controles")
        require(r"win32: dialog control id 202 ctrl 2 hwnd 0x[0-9a-f]+ text 'Nom :'",
                start=mark, what="STATIC 202 cree depuis la ressource")
        require(r"win32: dialog control id 201 ctrl 3 hwnd 0x[0-9a-f]+ text ''",
                start=mark, what="EDIT 201 cree depuis la ressource")
        require(r"win32: DialogBoxParam hwnd 0x[0-9a-f]+ title 'Dialogue ressource W' items 4",
                start=mark, timeout=20.0,
                what="DLGTEMPLATEEX Unicode lu : titre et 4 controles")
        require(r"win32: EndDialog 42", start=mark,
                what="EndDialog 42 termine DialogBoxParamA")
        require(r"win32: EndDialog 43", start=mark,
                what="EndDialog 43 termine DialogBoxParamW")
        require(r"pe-compat: resdlg A=ok W=ok", start=mark, timeout=15.0,
                what="GetDlgItemText/SetDlgItemText A/W sur controles du modele")
        require(r"pe-compat: resdlg ok", start=mark, what="resdlg ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (resdlg)")

        # ---- 29. GDI : alpha par pixel et BitBlt fenetre -> DC memoire (0.1.898) --
        print("[29] HelloCompat gdi3 (AC_SRC_ALPHA, BitBlt cross-dc fenetre -> memoire)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe gdi3\n")
        require(r"win32: BitBlt cross-dc 4x4", start=mark, timeout=30.0,
                what="BitBlt fenetre -> DC memoire reel")
        require(r"win32: AlphaBlend alpha 255 srcalpha=1", start=mark,
                timeout=15.0,
                what="AlphaBlend lit l'alpha par pixel")
        require(r"pe-compat: gdi3 bitblt=ok alpha32=ok", start=mark,
                timeout=15.0,
                what="pixels copies et melanges exacts")
        require(r"pe-compat: gdi3 ok", start=mark, what="gdi3 ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (gdi3)")

