/* Lot manifeste PE 0.1.948 : lecture de RT_MANIFEST (type 24) dans le module
 * principal, niveau d'execution, DPI et theme visuel commun. Remis a zero par
 * win32_begin et apres chaque enfant (win32_child_end).
 * SPDX-License-Identifier: MIT */
static int manifest_done, manifest_dpi, manifest_theme;
static int manifest_level_ok, manifest_uia, manifest_supported;
static char manifest_level[24], manifest_dpi_mode[24];

static void manifest_reset(void)
{
    manifest_done = 0;
    manifest_dpi = 0;
    manifest_theme = 0;
    manifest_level_ok = 0;
    manifest_uia = 0;
    manifest_supported = 0;
    manifest_level[0] = 0;
    manifest_dpi_mode[0] = 0;
}
static int manifest_find(const char *s, const char *key)
{
    size_t kl = 0;
    while (key[kl]) kl++;
    for (size_t i = 0; s[i]; i++) {
        size_t j = 0;
        while (j < kl && s[i + j] == key[j]) j++;
        if (j == kl) return (int)i;
    }
    return -1;
}

static void manifest_copy_val(const char *s, int at, char *out, unsigned cap)
{
    unsigned o = 0;
    while (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' ||
           s[at] == '\r' || s[at] == '=') at++;
    if (s[at] == '"' || s[at] == '\'') {
        char q = s[at++];
        while (s[at] && s[at] != q && o + 1 < cap) out[o++] = s[at++];
    } else {
        while (s[at] && s[at] != ' ' && s[at] != '\t' && s[at] != '\n' &&
               s[at] != '\r' && s[at] != '/' && s[at] != '>' && s[at] != '<' &&
               s[at] != '"' && o + 1 < cap) out[o++] = s[at++];
    }
    out[o] = 0;
}

static void manifest_parse(const char *s)
{
    int p = manifest_find(s, "requestedExecutionLevel");
    if (p >= 0) {
        int l = manifest_find(s + p, "level");
        if (l >= 0) {
            manifest_copy_val(s + p, l + 5, manifest_level,
                              sizeof manifest_level);
            manifest_level_ok = manifest_level[0] != 0;
        }
        int u = manifest_find(s + p, "uiAccess");
        if (u >= 0) {
            char v[12];
            manifest_copy_val(s + p, u + 8, v, sizeof v);
            manifest_uia = v[0] == 't' || v[0] == 'T' || v[0] == '1';
        }
        serial_write("pe: manifest requestedExecutionLevel level=");
        serial_write(manifest_level_ok ? manifest_level : "unspecified");
        serial_write(" uiAccess=");
        serial_write(manifest_uia ? "true" : "false");
        serial_write("\n");
    }
    p = manifest_find(s, "dpiAwareness");
    if (p >= 0) {
        int q = p + 12;
        while (s[q] && s[q] != '>') q++;
        if (s[q] == '>') q++;
        manifest_copy_val(s, q, manifest_dpi_mode,
                          sizeof manifest_dpi_mode);
        manifest_dpi = 1;
        serial_write("pe: manifest dpiAwareness=");
        serial_write(manifest_dpi_mode);
        serial_write("\n");
    } else {
        p = manifest_find(s, "dpiAware");
        if (p >= 0) {
            char v[12];
            int q = p + 8;
            while (s[q] && s[q] != '>') q++;
            if (s[q] == '>') q++;
            manifest_copy_val(s, q, v, sizeof v);
            manifest_dpi = v[0] == 't' || v[0] == 'T' || v[0] == '1';
            serial_write("pe: manifest dpiAware=");
            serial_write(manifest_dpi ? "true" : "false");
            serial_write("\n");
        }
    }
    p = manifest_find(s, "Microsoft.Windows.Common-Controls");
    if (p >= 0) {
        int v = manifest_find(s + p, "version");
        if (v >= 0) {
            char ver[24];
            manifest_copy_val(s + p, v + 7, ver, sizeof ver);
            if (ver[0] == '6') {
                manifest_theme = 1;
                serial_write("pe: manifest visualStyles=6\n");
            }
        }
    }
    for (int i = 0; s[i]; i++) {
        if (s[i] == 's' && manifest_find(s + i, "supportedOS") == 0) {
            manifest_supported++;
            i += 10;
        }
    }
    if (manifest_supported > 0) {
        serial_write("pe: manifest supportedOS=");
        serial_write_dec((uint64_t)manifest_supported);
        serial_write("\n");
    }
}

static void manifest_once(void)
{
    if (manifest_done)
        return;
    manifest_done = 1;
    uint64_t hrsrc = 0, data = 0;
    uint32_t size = 0;
    int rc = pe_find_resource(st.exe_base, 24, NULL, 1, NULL, 0,
                              &hrsrc, &data, &size);
    if (rc != 0)
        rc = pe_find_resource(st.exe_base, 24, NULL, 2, NULL, 0,
                              &hrsrc, &data, &size);
    if (rc != 0 || size == 0) {
        serial_write("pe: manifest none\n");
        return;
    }
    static char xml[4096];
    if (size >= sizeof xml) {
        serial_write("pe: manifest invalid size=");
        serial_write_dec((uint64_t)size);
        serial_write("\n");
        return;
    }
    if (!u_read(data, xml, size)) {
        serial_write("pe: manifest invalid unreadable\n");
        return;
    }
    xml[size] = 0;
    if (manifest_find(xml, "<assembly") < 0 ||
        manifest_find(xml, "</assembly>") < 0) {
        serial_write("pe: manifest invalid xml\n");
        return;
    }
    serial_write("pe: manifest bytes ");
    serial_write_dec((uint64_t)size);
    serial_write("\n");
    manifest_parse(xml);
}
