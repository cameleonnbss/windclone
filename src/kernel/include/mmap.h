/* WindClone — memory mappings: shared frames, demand paging, VMAs.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_MMAP_H
#define WINDCLONE_MMAP_H

#include <stdint.h>
#include "proc.h"

int64_t proc_mmap_region(struct proc *p, uint64_t addr, uint64_t len,
                         uint64_t prot, uint64_t flags, int vfd, uint64_t off);
int64_t proc_munmap_region(struct proc *p, uint64_t addr, uint64_t len);
int64_t proc_mprotect_region(struct proc *p, uint64_t addr, uint64_t len,
                             uint64_t prot);
int64_t proc_msync_region(struct proc *p, uint64_t addr, uint64_t len,
                          uint64_t flags);
int  proc_page_fault_demand(uint64_t addr, int write);
void proc_mmap_cleanup(struct proc *p);
void proc_mmap_fork_copy(struct proc *dst, struct proc *src);
void proc_mmap_fork_cleanup(struct proc *p);
void unix_mmap_release_frame(uint64_t phys, int shared);
int  unix_mmap_shared_addref(uint64_t phys);
struct proc_vma *proc_find_vma(struct proc *p, uint64_t va);

#endif
