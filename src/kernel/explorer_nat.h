/* WindClone — C ABI to the C++ Explorer natural-order comparator.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_EXPLORER_NAT_H
#define WINDCLONE_EXPLORER_NAT_H

#ifdef __cplusplus
extern "C" {
#endif

/* Natural, case-insensitive compare: "f2" < "f10"; exact ties use raw bytes. */
int ex_natcmp_c(const char *a, const char *b);

/* Boot self-test: prints markers and panics on a mismatch. */
void explorer_nat_selftest(void);

#ifdef __cplusplus
}
#endif

#endif
