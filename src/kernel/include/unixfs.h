/* WindClone — Unix directory and path helpers on top of the flat VFS.
 *
 * The initrd and tmpfs are flat name stores, but a Unix user expects real
 * directories: /bin, /etc, /usr, /home ... exist even when they hold no files
 * of their own. This module makes the standard tree visible, resolves
 * relative and "." / ".." paths, and lists one directory's immediate
 * children for readdir() and shell globbing.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_UNIXFS_H
#define WINDCLONE_UNIXFS_H

#include <stdint.h>
#include "wcabi.h"

/* Turn `in` into a clean absolute path using `cwd` for relative names.
 * Collapses "//", "." and "..". Returns 0 or -WC_* (EINVAL, ENAMETOOLONG). */
int unixfs_resolve(const char *in, const char *cwd, char *out, unsigned cap);

int unixfs_isdir(const char *path);       /* 1 dir, 0 file, -1 absent */
int unixfs_exists(const char *path);
int unixfs_is_std_dir(const char *path);

/* List one directory entry by index (basename only). 0 = wrote, -WC_ENOENT
 * past the end, -WC_ENOTDIR when the path is not a directory. */
int64_t unixfs_readdir(const char *path, uint64_t index, struct wc_dirent *out);

/* Build the child list for globbing/tools; returns count in out[] (cap). */
int unixfs_list(const char *path, struct wc_dirent *out, int cap,
                const char *filter_prefix);

int unixfs_stat(const char *path, struct wc_stat *st);

#endif
