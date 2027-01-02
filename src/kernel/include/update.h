/* WindClone — staged update packages applied at boot.
 *
 * A package is a small self-verifying file served next to version.txt:
 *
 *   WCUPD1\n
 *   version=0.1.447\n
 *   sha256=<64 lowercase hex of the payload>\n
 *   length=<payload bytes>\n
 *   \n
 *   <ustar archive payload>
 *
 * The payload is a ustar tar archive (same format as the initrd) whose
 * files become live tmpfs entries when the package is applied. The Update
 * page downloads and verifies the package, then stages it at
 * /update/staged.pkg in the persisted store. At the next boot, update_boot()
 * verifies it again, extracts the files, writes /etc/version and removes the
 * staged file. The About screens then report the new version.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_UPDATE_H
#define WINDCLONE_UPDATE_H

#include <stdint.h>

#define UPDATE_VERIFY_OK         0
#define UPDATE_VERIFY_FORMAT    -1
#define UPDATE_VERIFY_LENGTH    -2
#define UPDATE_VERIFY_HASH      -3

/* Parse and verify a package buffer. On success writes the package version
 * (NUL-terminated) and the payload offset/length, returns UPDATE_VERIFY_OK. */
int update_verify_package(const uint8_t *buf, int len,
                          char *ver_out, int ver_cap,
                          int *payload_off, int *payload_len);

/* Called once at boot after disk_init() loaded the persisted store:
 *  - reads /etc/version to restore the runtime version;
 *  - applies /update/staged.pkg if present and valid. */
void update_boot(void);

/* Called once the installed desktop is up: confirms the update applied on
 * this boot and drops its rollback data. An update whose trial boot never
 * reaches this point is rolled back at the next boot. */
void update_boot_confirm(void);

/* Boot self-test of the Rust package verifier (src/kernel/rust/wc_update.rs). */
void update_rust_selftest(void);

#endif
