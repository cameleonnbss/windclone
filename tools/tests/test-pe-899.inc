        # ---- 30. Presse-papiers Win32 (0.1.914) ---------------------------
        print("[30] HelloCompat clip (OpenClipboard, CF_TEXT, CF_UNICODETEXT)")
        mark = len(log_text())
        mon.type_text("perun /apps/HelloCompat.exe clip\n")
        require(r"win32: OpenClipboard", start=mark, timeout=30.0,
                what="OpenClipboard reel")
        require(r"win32: SetClipboardData fmt 1 bytes 32", start=mark,
                what="SetClipboardData CF_TEXT copie un bloc de 32 octets")
        require(r"win32: GetClipboardData fmt 1 bytes 32", start=mark,
                timeout=15.0, what="GetClipboardData CF_TEXT rend un HGLOBAL")
        require(r"win32: SetClipboardData fmt 13 bytes 32", start=mark,
                timeout=15.0, what="SetClipboardData CF_UNICODETEXT")
        require(r"win32: GetClipboardData fmt 1 bytes 12", start=mark,
                timeout=15.0, what="conversion Unicode vers texte")
        require(r"pe-compat: clip set=ok get=ok wide=ok", start=mark,
                timeout=15.0, what="presse-papiers texte et Unicode")
        require(r"pe-compat: clip ok", start=mark, what="clip ok")
        require(r"pe: exit=0", start=mark, timeout=40.0,
                what="pe: exit=0 (clip)")

