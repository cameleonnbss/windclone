/* WindClone — runtime system information. See sysinfo.h.
 * SPDX-License-Identifier: MIT */
#include "sysinfo.h"
#include "version.h"
#include "serial.h"
#include "string.h"

static char runtime_version[24] = WC_VERSION;
static int  safe_mode_flag = 0;

int wc_version_valid(const char *v)
{
    if (!v || !v[0]) return 0;
    int n = 0, digits = 0;
    while (v[n]) {
        char c = v[n];
        if (c >= '0' && c <= '9') { digits++; n++; continue; }
        if (c == '.') { n++; continue; }
        return 0;
    }
    if (digits == 0 || n > 20) return 0;
    return 1;
}

const char *wc_version(void)
{
    return runtime_version;
}

void wc_version_set(const char *v)
{
    if (!wc_version_valid(v)) return;
    int i = 0;
    while (v[i] && i < (int)sizeof runtime_version - 1) {
        runtime_version[i] = v[i];
        i++;
    }
    runtime_version[i] = '\0';
    serial_write("version: runtime ");
    serial_write(runtime_version);
    serial_write("\n");
}

int wc_safe_mode(void) { return safe_mode_flag; }
void wc_set_safe_mode(int on)
{
    safe_mode_flag = on ? 1 : 0;
    if (safe_mode_flag) serial_write("boot: safe mode active\n");
}

static char boot_cmdline[256];

void wc_set_boot_cmdline(const char *s)
{
    int n = 0;
    if (s) {
        while (s[n] && n < (int)sizeof boot_cmdline - 1) {
            boot_cmdline[n] = s[n];
            n++;
        }
    }
    boot_cmdline[n] = '\0';
}

const char *wc_boot_cmdline(void) { return boot_cmdline; }

/* Walk the space-separated tokens of the command line. */
static int cmdline_token(const char **pp, char *tok, int cap)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) { *pp = p; return 0; }
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (n + 1 < cap) tok[n++] = *p;
        p++;
    }
    tok[n] = '\0';
    *pp = p;
    return 1;
}

int wc_cmdline_flag(const char *flag)
{
    int fl = 0;
    while (flag[fl]) fl++;
    const char *p = boot_cmdline;
    char tok[96];
    while (cmdline_token(&p, tok, (int)sizeof tok)) {
        if (strncmp(tok, flag, (size_t)fl) == 0 &&
            (tok[fl] == '\0' || tok[fl] == '='))
            return 1;
    }
    return 0;
}

int wc_cmdline_value(const char *key, char *out, int cap)
{
    int kl = 0;
    while (key[kl]) kl++;
    const char *p = boot_cmdline;
    char tok[128];
    while (cmdline_token(&p, tok, (int)sizeof tok)) {
        if (strncmp(tok, key, (size_t)kl) == 0 && tok[kl] == '=') {
            const char *v = tok + kl + 1;
            int n = 0;
            while (v[n] && n + 1 < cap) { out[n] = v[n]; n++; }
            out[n] = '\0';
            return 1;
        }
    }
    if (cap > 0) out[0] = '\0';
    return 0;
}
