/* WindClone — minimal procfs and sysfs virtual files.
 *
 * /proc/cpuinfo, /proc/meminfo, /proc/uptime, /proc/self and /proc/version
 * are generated on read from kernel state (CPUID, PMM counters, PIT ticks,
 * process table). /sys/kernel holds version, osrelease, ostype and hostname.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_PROCFS_H
#define WINDCLONE_PROCFS_H

#include <stdint.h>
#include "wcabi.h"

int procfs_exists(const char *path);
int procfs_isdir(const char *path);
uint64_t procfs_size(const char *path);
int64_t procfs_read(const char *path, uint64_t off, void *buf, uint64_t len);
int64_t procfs_readdir(const char *dir, uint64_t index, struct wc_dirent *out);
int procfs_writable(const char *path);
int64_t procfs_write(const char *path, const void *buf, uint64_t len);
int64_t procfs_readlink(const char *path, char *buf, size_t cap);
int procfs_islink(const char *path);
const char *procfs_hostname(void);
void procfs_sethostname(const char *name);
const char *procfs_domainname(void);

#endif
