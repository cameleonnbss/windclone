/* WindClone — runtime system information shared by the UI.
 *
 * Two values change at run time and must never be a compile-time copy:
 *   - the version string: a staged update package can install a newer
 *     version, and the About screens must report it on the next boot;
 *   - safe mode: the Limine "mode sans echec" entry tells the kernel to
 *     skip user settings and start with a clean, minimal configuration.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SYSINFO_H
#define WINDCLONE_SYSINFO_H

/* Current reported version. Defaults to WC_VERSION (version.h) and is
 * replaced at boot when a persisted /etc/version file is valid. */
const char *wc_version(void);
int  wc_version_valid(const char *v);
void wc_version_set(const char *v);

/* Safe mode boot flag, set from the boot module boot/safemode.flag. */
int  wc_safe_mode(void);
void wc_set_safe_mode(int on);

/* Kernel command line passed by Limine (limine.conf `cmdline:`). Used by
 * the unattended installer (`autoinstall` and autoinstall.key=value). */
void        wc_set_boot_cmdline(const char *s);
const char *wc_boot_cmdline(void);
int         wc_cmdline_flag(const char *flag);       /* "autoinstall" or "autoinstall=..." */
int         wc_cmdline_value(const char *key, char *out, int cap);

#endif
