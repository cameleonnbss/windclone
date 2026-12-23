/* WindClone — runtime system information. See sysinfo.h.
 * SPDX-License-Identifier: MIT */
#include "sysinfo.h"
#include "version.h"
#include "serial.h"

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
