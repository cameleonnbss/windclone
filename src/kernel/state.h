/* WindClone — small persistent state files (VFS + FAT fallback). */
#ifndef WINDCLONE_STATE_H
#define WINDCLONE_STATE_H
#include <stdint.h>

/* Read path (for example "/calc.ini") into buf, NUL-terminated. Returns the
 * byte count, or -1 when the file does not exist. */
int state_load(const char *path, char *buf, int cap);

/* Write data to path, flush to the data disk or first FAT volume, and return
 * 0 on success, -1 on failure. */
int state_save(const char *path, const char *data, int len);

#endif
