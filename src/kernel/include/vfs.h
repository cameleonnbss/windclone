/* WindClone — VFS: one file layer for the kernel, the shell and ring 3.
 *
 * Before this, every reader of the initrd called initrd_find() and walked
 * the returned bytes itself. That works while there is one archive and no
 * state, and it breaks the moment a program has to be able to read part of a
 * file, or a real disk driver wants to replace the archive behind the same
 * interface. So the rule from here is: *nothing* outside this file holds a
 * pointer into the initrd. Callers get a descriptor and ask it for bytes.
 *
 * What is real, and what is not:
 *   - two stores answer one path. The initrd is a boot archive whose files are
 *     read-only slices of RAM, and tmpfs is a fixed pool of RAM blobs that are
 *     not: open() looks in the archive first, then in the store, and a path
 *     resolves to whichever has it. Nothing here is a disk, so nothing survives
 *     a reboot;
 *   - fd 0/1/2 are the console. Writing to 1 and 2 reaches the serial port
 *     (what CI greps) and, when there is a text screen, the screen;
 *   - reading fd 0 is not this file's business. Since v0.1.20 the syscall layer
 *     intercepts read(0) before it reaches the VFS and hands it to the scheduler,
 *     which may put the caller to *sleep* until a keystroke arrives — a file
 *     layer cannot block, so the keyboard belongs to whoever can. vfs_read()'s
 *     fd-0 branch stays as the honest answer for the one place that still has no
 *     process to sleep: outside the scheduler, where it returns -WC_ENOSYS rather
 *     than the 0 that would look exactly like end-of-file;
 *   - writing to a descriptor depends on what it was opened from. A tmpfs file
 *     opened for writing stores the bytes and reads back later, including from
 *     another process. An archive file is read-only whatever the caller asked
 *     for: open(..., O_WRONLY) on it answers -WC_EPERM rather than handing back
 *     a descriptor that would lie, and writing to one opened read-only answers
 *     -WC_EBADF, which is also what Linux says. A write that was accepted is a
 *     write that happened; that is the rule this whole file is built on.
 *
 * Offsets live in the descriptor, never in the caller, so two programs with
 * the same file open cannot step on each other's read position.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_VFS_H
#define WINDCLONE_VFS_H

#include <stdint.h>
#include <stddef.h>

#include "wcabi.h"

/* fd 3 .. 3+VFS_MAX_OPEN-1. Small on purpose: there is no process table to
 * grow into yet, and a fixed array is what lets a syscall path allocate
 * nothing while interrupts stay enabled. */
#define VFS_MAX_OPEN 24

/* Called after initrd_init(): the descriptor table itself has no backing
 * store, only slots. */
void vfs_init(void);

/* Path lookups are the kernel's job; a user path is copied into a kernel
 * buffer before reaching here (see syscall.c). Returns fd >= 3, or
 * -WC_ENOENT / -WC_EINVAL / -WC_EMFILE. */
int64_t vfs_open(const char *path);

/* The same resolution with intent attached, for the caller that wants to write.
 * `flags` is the WC_O_* set from wcabi.h (SYS_OPEN2's second argument), and only
 * the access mode plus CREAT / TRUNC / EXCL are honoured — anything else is
 * ignored, on purpose, so a program that passes a bit invented after this file
 * was frozen still gets the file it asked for.
 *
 * Resolution order is the archive first, then the writable store, and the two
 * never share a name: a program cannot shadow /bin/hello by saving a file under
 * it. Returns fd >= 3, or -WC_ENOENT (nothing has that path), -WC_EPERM (the
 * archive has it and the caller wants to write), -WC_EEXIST (O_CREAT | O_EXCL on
 * a name that is already in the store), -WC_ENOSPC (the pool is full),
 * -WC_EMFILE (no descriptor slot) or -WC_EINVAL. */
int64_t vfs_open_flags(const char *path, uint64_t flags);

/* Read at the descriptor's offset and advance it. 0 means clean EOF. */
int64_t vfs_read(int fd, void *buf, uint64_t len);

/* Same, at an explicit offset, without touching the descriptor's position.
 * This is what the ELF loader uses to walk program headers and segment data
 * without disturbing a fd a program may be holding. */
int64_t vfs_pread(int fd, void *buf, uint64_t len, uint64_t off);

/* fd 1/2 go to the console. A descriptor from vfs_open_flags() that was opened
 * for writing stores the bytes at its own offset and advances it, so a program
 * that wrote 40 bytes reads 40 back. Everything else answers -WC_EBADF. */
int64_t vfs_write(int fd, const void *buf, uint64_t len);
int64_t vfs_close(int fd);

/* Size of the open file — the smallest slice of fstat() the loader needs,
 * because it must know how far the program headers go before mapping. */
int64_t vfs_size(int fd);
int64_t vfs_fsync(int fd);
int vfs_mount_fstab(void);

/* Arret propre (0.1.932) : synchronise tous les montages (ext2, FAT, disque)
 * sans demonter, puis demonte les systemes de fichiers amovibles. */
int vfs_sync_all(void);
int vfs_shutdown(void);

/* Delete a file, the way DEL does. The rule this header opened with decides
 * every answer here: the archive is read-only, so a name the initrd owns is
 * refused (-WC_EPERM) rather than freed from a store that never held it — and
 * a program file a person meant to delete is not the same thing as a note,
 * which is why the refusal is its own error instead of a silent -WC_ENOENT.
 * A store file any descriptor still holds (same slot *and* same generation,
 * so a recycled slot does not count) is refused -WC_EBUSY: tmpfs could free
 * the bytes, but a DEL that throws away a file while another process is
 * mid-write to it is data loss the caller could not have expected. 0 on
 * success; -WC_ENOENT when neither store has the path; -WC_EINVAL /
 * -WC_ENAMETOOLONG on a path the store cannot name. */
int64_t vfs_remove(const char *path);

/* Recursive delete: a file is vfs_remove, a directory removes its whole
 * subtree first (writable store or FAT volume). Used by replace and cut. */
int64_t vfs_remove_tree(const char *path);

/* Create a directory in the writable store. -WC_EPERM when the archive owns
 * the name, -WC_EEXIST when either store does, -WC_ENOSPC when the pool is
 * full. A directory has no bytes; it is a name that children use as a prefix. */
int64_t vfs_mkdir(const char *path);

/* Named FIFO in the writable store (0.1.764). Same rules as mkdir; the
 * backing pipe object is bound on first open and released on unlink. */
int64_t vfs_mkfifo(const char *path);
int64_t vfs_mksock(const char *path);
int64_t vfs_fifo_id(const char *path);
int64_t vfs_fifo_set_id(const char *path, int id);

/* Is this path a store directory? 1 yes, 0 no (a file or the archive), -1 no
 * such path. */
/* Path following: resolve links and return the target path, or -WC_ELOOP. */
int vfs_resolve_links(const char *path, char *out, size_t cap, int follow_final);
int vfs_isdir(const char *path);

/* Rename inside the writable store — REN's whole claim: the bytes stay, the
 * name moves. Either side being an archive name is -WC_EPERM, a busy source
 * is -WC_EBUSY (the same guard as vfs_remove, checked before the edit so a
 * refused rename changes nothing), and a destination already in use is
 * -WC_EEXIST rather than an overwrite: cmd asks before replacing, and this
 * has no question to ask, so it refuses. Renaming a file onto its own name
 * succeeds and does nothing. */
int64_t vfs_rename(const char *from, const char *to);

/* --- symbolic and hard links (v0.1.486) -------------------------------
 * Links live in a small VFS table above the flat stores. A symlink stores a
 * target string and is followed component by component; a hard link stores
 * another path for the same file. lstat reports a symlink itself, readlink
 * returns its target. */
#define VFS_LINK_PATH 128
int64_t vfs_symlink(const char *target, const char *linkpath);
int64_t vfs_link(const char *oldpath, const char *newpath);
int64_t vfs_readlink(const char *path, char *buf, size_t cap);
int64_t vfs_lstat(const char *path, struct wc_stat *st);
int64_t vfs_chown(const char *path, uint32_t uid, uint32_t gid);
int64_t vfs_lchown(const char *path, uint32_t uid, uint32_t gid);
int vfs_link_count(void);
int vfs_link_at(int idx, char *path, size_t cap, int *symlink, uint64_t *size);

/* Copy one file, or a whole directory tree, into the writable store. `from`
 * may be an archive file; a directory must live in tmpfs because the archive
 * does not record which names are folders. `to` is created, and every child
 * keeps its relative path. On success 0 and, when the counters are non-NULL,
 * the number of files and bytes copied. A directory that already exists is
 * merged; a file target is replaced. Copying a directory into itself, or into
 * one of its own children, is -WC_EINVAL. */
int64_t vfs_copy_path(const char *from, const char *to,
                      unsigned *files_out, uint64_t *bytes_out);

/* Does this path resolve to anything? The shell needs the yes/no answer to
 * decide whether a word is a program, and it must not have to reach into the
 * initrd to get it — that is the rule this header opened with. Both stores are
 * asked, in the same order open() uses. */
int vfs_exists(const char *path);

/* Real modification time (Unix seconds) for an archive file (from the ustar
 * header) or a tmpfs entry, 0 when the path has none. */
uint64_t vfs_mtime(const char *path);
uint32_t vfs_mtime_sub(const char *path);
uint32_t vfs_mtime_seq(const char *path);

/* Creation time (Unix seconds), same sources and 0 when unknown. */
uint64_t vfs_ctime(const char *path);
int64_t vfs_set_ctime(const char *path, uint64_t ctime);

/* Set the modification time of a tmpfs entry (a no-op for FAT, -WC_EPERM
 * for a read-only archive name). A copy calls this with the source's value. */
int64_t vfs_set_mtime(const char *path, uint64_t mtime);
int64_t vfs_set_hidden(const char *path, int hidden);
int vfs_is_hidden(const char *path);
int64_t vfs_set_readonly(const char *path, int readonly);
int vfs_is_readonly(const char *path);
int64_t vfs_set_system(const char *path, int system);
int vfs_is_system(const char *path);
int64_t vfs_set_archive(const char *path, int archive);
int vfs_is_archive(const char *path);
/* Autotest NTFS (fichier 4 Mio + suppression au milieu d'un index) sur le
 * montage NTFS couvrant path. Renvoie 0 si le test passe. */
int vfs_ntfs_selftest_big(const char *path);
int64_t vfs_truncate(const char *path, uint64_t len);
/* Truncate an already open descriptor (SetEndOfFile, v0.1.677). */
int64_t vfs_ftruncate(int fd, uint64_t len);

/* Is this path owned by the writable store? The archive is read-only, and the
 * Explorer needs that answer to refuse a cut without refusing a copy. */
int vfs_writable(const char *path);

/* One entry of the file layer by position, for a program that wants to list it
 * and for the desktop's start menu. The writable store is enumerated first, then
 * the archive, so `index` runs over every name either side has and a caller loop
 * that stops at -WC_ENOENT sees the whole filesystem rather than one half of it.
 * 0 = wrote it, -WC_ENOENT once `index` is past the last file (that is how a
 * caller loop finds the end without a separate count call), -WC_EINVAL on a null
 * pointer. Kernel-side struct only: syscall.c copies it out to ring 3 after
 * validating. */
int64_t vfs_dirent(uint64_t index, struct wc_dirent *out);

/* Where a program's write(1)/write(2) lands when there is something on the
 * screen that wants it. Serial always gets every byte — it is what CI greps —
 * and the sink is what a human sees. NULL restores the VGA text console. */
/* `fd` is the stream the bytes came from: 1 for stdout, 2 for stderr. A sink
 * that ignores it treats the two alike, which is what every sink did before
 * `2>` existed; the shell's router uses it to send stderr somewhere else. */
typedef void (*vfs_sink_fn)(int fd, const char *data, uint64_t len);
void vfs_set_console_sink(vfs_sink_fn fn);

/* Unix compatibility layer: shared references, stat, chmod, directories. */
int vfs_ref(int fd);
int64_t vfs_stat(const char *path, struct wc_stat *st);

/* Descriptor-based metadata and real timestamps (0.1.697, issue #107).
 * The f* calls take a VFS descriptor (vfs_open* or a process fd's PFD_VFS
 * target) and answer -WC_EBADF for a pipe, console or unknown descriptor.
 * utimes applies a resolved change (see utime_core.h): an explicit date needs
 * the owner or root, UTIME_NOW/OMIT needs write access (or ownership); the
 * boot archive, /proc, /sys and /dev answer -WC_EPERM, FAT volumes answer
 * -WC_ENOSYS (their directory entries keep their own date fields). */
struct wc_utime_resolved;
int64_t vfs_utimes(const char *path, const struct wc_utime_resolved *spec);
/* nofollow != 0 keeps a final symbolic link: its own mtime is set (lutimes
 * and utimensat(AT_SYMLINK_NOFOLLOW), 0.1.724).  A non-link path behaves as
 * the following form. */
int64_t vfs_utimes_at(const char *path, const struct wc_utime_resolved *spec,
                      int nofollow);
int64_t vfs_utimes_fd(int fd, const struct wc_utime_resolved *spec);
int64_t vfs_fstat(int fd, struct wc_stat *st);
/* Path behind a directory descriptor (opened with WC_O_DIRECTORY): 0 ok,
 * -WC_EBADF for an unknown fd, -WC_ENOTDIR when it is not a directory. */
int64_t vfs_fd_path(int fd, char *out, size_t cap);
int64_t vfs_fchmod(int fd, uint32_t mode);
int64_t vfs_fchown(int fd, uint32_t uid, uint32_t gid);

/* File system statistics for the store that holds `path` (0.1.573):
 *  - a FAT drive path (D:/...) reports that volume's real cluster counters;
 *  - /proc and /sys are virtual (proc, sysfs; zero blocks);
 *  - a path that lives only in the initrd archive reports the archive module
 *    (read-only: bfree/bavail are 0);
 *  - everything else reports the tmpfs store of that path: quota bytes/slots
 *    of the store (256 files by default since 0.1.721, backed by a shared
 *    32 MiB pool of 4 KiB blocks), used = tmpfs_stats().  No number comes
 *    from /proc/meminfo. */
int64_t vfs_statfs(const char *path, struct wc_statfs *st);
/* Same counters for the file system behind an open descriptor (fstatfs,
 * 0.1.724): a FAT descriptor reports its volume, everything else the store
 * of the opened path. */
int64_t vfs_fstatfs(int fd, struct wc_statfs *st);
int64_t vfs_chmod(const char *path, uint32_t mode);
int64_t vfs_mknod(const char *path, uint32_t mode, uint32_t major, uint32_t minor);
int64_t vfs_rmdir(const char *path);
int64_t vfs_readdir(const char *path, uint64_t index, struct wc_dirent *out);
int64_t vfs_seek(int fd, int64_t off, int whence);
int vfs_file_key(int fd, uint64_t *key);
int vfs_set_status_flags(int fd, uint64_t flags);

/* Live descriptors, for the boot report and for leaking tests. */
unsigned vfs_open_count(void);
int vfs_release_pid(int pid);

int vfs_get_status_flags(int fd);
int vfs_describe_fd(int fd, char *out, unsigned cap);

#endif
