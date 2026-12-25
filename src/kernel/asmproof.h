/* WindClone — assembly hot-path selftest and microbenchmarks.
 *
 * asmproof_boot() runs during boot: it checks the byte-copy primitives
 * (memcpy/memmove/memset/memcmp/strlen) on edge sizes and alignments, then
 * times the kernel's own copies with RDTSC so the before/after effect of the
 * assembly implementations is visible in the serial log.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ASMBENCH_H
#define WINDCLONE_ASMBENCH_H

void asmproof_boot(void);

#endif
