/* WindClone — tmpfs: the writable half of the file layer.

 * The initrd is a boot archive: its files are slices of RAM that the
 * bootloader handed us, and there is nowhere for a changed byte to go. Until
 * now that meant the whole file layer could only answer reads, so "save a file"
 * was not implementable — a text editor that pretended to save would have been
 * a screenshot of a save dialog.
 *
 * This is the store that makes write() mean something. What it is:
 *   - a fixed pool of named blobs in the kernel's own .bss, so opening,
 *     writing and closing never allocate. That is not laziness: vfs.c's rule is
 *     that no allocation happens on the syscall path, because a syscall runs in
 *     whatever interrupt state the program left, and a kmalloc there would be a
 *     lock we do not have. Static buffers are the honest way to keep that rule.
 *   - RAM-only. Nothing here survives a reboot, and no test may claim
 *     otherwise. Persistence across boots needs a block device driver, and
 *     there is none yet (PCI is enumerated, no disk is read); what this release
 *     proves is that bytes a program wrote are readable by *another* program,
 *     which is the part that has nothing to do with media.
 *   - names are stored the way initrd stores them: no leading '/'. The VFS
 *     normalises before calling in, so both sides of the archive boundary speak
 *     the same path.
 *
 * Error convention: every WC_* macro in wcabi.h is *already* negative, so the
 * code below returns `WC_ENOENT` and the caller sees -2. The "-WC_ENOENT"
 * spelled in the comments is the same number, written the way vfs.h writes it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TMPFS_H
#define WINDCLONE_TMPFS_H

#include <stddef.h>
#include <stdint.h>

#include "vfs.h"          /* struct wc_dirent lives in wcabi.h, pulled by vfs.h */

#define TMPFS_MAX_FILES  256    /* files in the store (was 64 before 0.1.721) */
#define TMPFS_NAME_MAX   64     /* per file, NUL-terminated, no leading '/' */
#define TMPFS_FILE_MAX   (4 * 1024 * 1024) /* 4 MiB per regular file (1024 blocks) */
#define TMPFS_BLOCK      4096   /* data is stored in 4 KiB blocks shared by all files */
#define TMPFS_BLOCKS_PER_FILE (TMPFS_FILE_MAX / TMPFS_BLOCK) /* 1024 */
#define TMPFS_POOL_BLOCKS 16384 /* 64 MiB total data pool for every store */
#define TMPFS_POOL_BYTES ((uint64_t)TMPFS_POOL_BLOCKS * TMPFS_BLOCK)
#define TMPFS_NET_MAX    8454144 /* /net/fetched holds pages and 8 MiB scripts */
#define TMPFS_STORES_MAX 16      /* separate mounts, each with its own quota */
#define TMPFS_DEFAULT_BYTES TMPFS_POOL_BYTES
#define TMPFS_DEFAULT_SLOTS TMPFS_MAX_FILES
#define TMPFS_MOUNT_DEFAULT_BYTES (8u * 1024u * 1024u)
#define TMPFS_MOUNT_DEFAULT_SLOTS TMPFS_MAX_FILES

/* Zero the pool. Called from vfs_init(), before any path lookup can happen. */
void tmpfs_init(void);

/* Human-readable reason for the most recent -WC_ENOSPC from tmpfs (empty
 * string when nothing failed): which limit is full and how to free it. */
const char *tmpfs_full_reason(void);

/* Per-mount stores: id 0 is the root writable overlay, id 1 is /tmp; every
 * runtime tmpfs mount gets a fresh id >= 2 with its own namespace quota.
 * detach(lazy=0) refuses with -WC_EBUSY while descriptors still hold files;
 * detach(lazy=1) hides the store at once and frees its slots when the last
 * descriptor closes. */
int  tmpfs_store_new(uint64_t quota_bytes, uint32_t quota_slots);
int  tmpfs_store_detach(int store, int lazy);
void tmpfs_store_ref(int store);
void tmpfs_store_unref(int store);
void tmpfs_store_info(int store, uint64_t *used_bytes, unsigned *used_slots,
                      uint64_t *quota_bytes, unsigned *quota_slots);
int  tmpfs_store_of(const char *name);

/* Set the currently logged-in user. Files created afterwards are owned by
 * this user; "" means the shared/system context (boot, installer). */
void tmpfs_set_user(const char *name);
const char *tmpfs_current_user(void);

/* Normalise a path into the store's name form (strip a leading '/'). Returns
 * 0 on success, WC_EINVAL on empty, WC_ENAMETOOLONG past TMPFS_NAME_MAX-1. */
int tmpfs_norm(const char *path, char *out, size_t outsz);

/* -1 when no file has that (already normalised) name, else its index. */
int tmpfs_lookup(const char *name);

/* Create an empty file. Index on success, -WC_EEXIST when the name is taken,
 * -WC_ENOSPC when the pool is full, -WC_EINVAL on a bad name. */
int tmpfs_create(const char *name);

/* The same slot, marked as a directory. The store stays flat: a directory is
 * a name that other names use as a prefix, which is enough for Explorer to
 * show "tmp/Projets" and for its children to live under "tmp/Projets/". */
int tmpfs_mkdir(const char *name);

/* 1 = the live entry is a directory, 0 = a file, -1 = no such entry. */
int tmpfs_isdir(const char *name);

/* Named FIFO (0.1.764): a marker entry with no bytes, backed by a pipe id. */
int tmpfs_mkfifo(const char *name);
int tmpfs_isfifo(const char *name);
int tmpfs_mksock(const char *name);
int tmpfs_issock(const char *name);
int tmpfs_fifo_id(const char *name);
int tmpfs_set_fifo_id(const char *name, int id);

/* Forget a file and free its slot. 0 / -WC_ENOENT. */
int tmpfs_remove(const char *name);

/* Is any live entry a child of this directory name (prefix `name/`)? */
int tmpfs_has_children(const char *name);

/* Give a live file a new name, in place: the bytes and the slot stay where
 * they are, and the generation does not move, so this is a rename and not a
 * copy-with-a-delete. 0 on success; -WC_ENOENT when `name` holds nothing,
 * -WC_EEXIST when `newname` is already taken, -WC_EINVAL / -WC_ENAMETOOLONG
 * when the new name is not a name the store can hold. The VFS refuses a rename
 * out of the archive before reaching here, and refuses one whose file any
 * descriptor still holds; neither rule is checked in this file. */
int tmpfs_rename(const char *name, const char *newname);

/* Rename a directory and every child that uses it as a prefix. The caller has
 * already checked that the target name is free; this moves the whole subtree
 * as one operation, or changes nothing at all. */
int tmpfs_rename_dir(const char *name, const char *newname);

/* Live-file count, in pool order. Also the number of entries the merged
 * directory enumeration has to offer before the archive's turn comes. */
unsigned tmpfs_count(void);

/* Live usage of the store for statfs: sum of the block-rounded sizes of the
 * live regular files (each file costs ceil(size / 4096) 4 KiB blocks, so a
 * new non-empty file always consumes one block of statfs bfree) and number of
 * live slots (files and directories).  Either pointer may be NULL. */
void tmpfs_stats(uint64_t *used_bytes, unsigned *used_slots);

/* Accessors for an index returned by tmpfs_lookup/create. NULL-safe: a caller
 * that passes a slot it no longer holds gets NULL / 0 rather than a wild
 * pointer into someone else's file. Since 0.1.721 file bytes live in a shared
 * pool of 4 KiB blocks, so there is no single pointer: use tmpfs_read() to
 * copy bytes out (tmpfs_write already copies them in). */
const char *tmpfs_name(int idx);
int64_t     tmpfs_read(int idx, uint64_t off, void *buf, uint64_t len);
uint64_t    tmpfs_size(int idx);
uint64_t    tmpfs_capacity(int idx);
void        tmpfs_truncate(int idx);
int64_t     tmpfs_resize(int idx, uint64_t len);
/* ftruncate() on a descriptor already opened for writing: skips the mode-bit
 * check that truncate() by path performs (POSIX ftruncate rule, 0.1.697). */
int64_t     tmpfs_resize_fd(int idx, uint64_t len);

/* Set or clear the owning account of an entry. "" makes it shared/system; the
 * owner is persisted in the disk index so isolation survives a reboot. */
void        tmpfs_set_owner(int idx, const char *owner);

/* Real modification time (Unix seconds), stamped on create/write and
 * restored by a copy so the destination keeps the source's date. */
uint64_t    tmpfs_mtime(int idx);
uint32_t    tmpfs_mtime_sub(int idx);
uint32_t    tmpfs_mtime_seq(int idx);
void        tmpfs_set_mtime(int idx, uint64_t mtime);
void        tmpfs_set_hidden(int idx, int hidden);
int         tmpfs_hidden(int idx);
void        tmpfs_set_readonly(int idx, int readonly);
int         tmpfs_readonly(int idx);
void        tmpfs_set_system(int idx, int system);
int         tmpfs_system(int idx);
void        tmpfs_set_archive(int idx, int archive);
int         tmpfs_archive(int idx);
/* POSIX-style mode bits (type + permissions). Default 0644 for files and
 * 0755 for directories; chmod() updates the permission bits. */
uint32_t    tmpfs_mode(int idx);
void        tmpfs_set_mode(int idx, uint32_t mode);
uint64_t    tmpfs_ctime(int idx);
void        tmpfs_set_ctime(int idx, uint64_t ctime);
uint64_t    tmpfs_atime(int idx);
void        tmpfs_set_atime(int idx, uint64_t atime);
void        tmpfs_touch_atime(int idx);

/* Numeric owner and group of an entry (chown). */
uint32_t    tmpfs_uid(int idx);
uint32_t    tmpfs_gid(int idx);
void        tmpfs_set_uidgid(int idx, uint32_t uid, uint32_t gid);

/* The slot's generation: a number that goes up every time that pool entry
 * becomes a *file*, and 0 while it is free. It exists for one reason — a slot
 * index is a position in an array, and a position can be reused by a different
 * file after a remove. A caller that kept an index (the VFS's open descriptors
 * do) has to be able to ask whether what sits there now is still the thing it
 * opened, and 0-means-nothing-here is what makes "no file" a value a real
 * generation can never collide with. */
uint32_t    tmpfs_gen(int idx);

/* Write len bytes at off. Grows the file when the write runs past its end, and
 * pads the gap with NULs — the same answer a sparse write gives on a real
 * filesystem, stated here because there is no sparse machinery behind it.
 * Returns the bytes stored (0 when the file is already full), or -WC_ENOENT for
 * a slot nobody holds. A write that would pass TMPFS_FILE_MAX is clipped to the
 * capacity rather than refused, so a program can never wedge the store by
 * asking for too much. */
int64_t tmpfs_write(int idx, uint64_t off, const void *buf, uint64_t len);

/* Read one directory entry by position among the live files, exactly like
 * vfs_dirent does for the archive: 0 when `out` holds a name, -WC_ENOENT past
 * the last one. The kernel-side struct is filled; copying it to ring 3 stays
 * syscall.c's job. */
int64_t tmpfs_dirent(uint64_t index, struct wc_dirent *out);

#endif
