/* WindClone — a minimal DNS client (A record, IPv4).
 *
 * It resolves one name at a time by asking the gateway's DNS server
 * (10.0.2.3 under QEMU's SLIRP). The transport is UDP on port 53, built
 * on the same e1000 driver and IPv4/UDP framing as the rest of net.c.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DNS_H
#define WINDCLONE_DNS_H

#include <stdint.h>

void dns_init(void);

/* Queue a name for resolution. Returns 1 when accepted, 0 when busy or bad. */
int dns_resolve(const char *name);

/* Drive the client once. Call from the idle loop. */
void dns_visit(void);

int dns_busy(void);
int dns_done(void);
int dns_failed(void);

/* Four-byte IPv4 result when dns_done() is 1, otherwise NULL. */
const uint8_t *dns_result(void);

#endif