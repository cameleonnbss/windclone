/* WindClone — ICMPv6 echo (ping -6), lot 17.
 *
 * Real IPv6 packets: ::1 loopback is built and parsed through the same reply
 * matcher as the wire path; an on-link destination is resolved with NDP
 * (Neighbor Solicitation / Advertisement) and probed with a real ICMPv6 echo
 * request / reply carrying the IPv6 pseudo-header checksum.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_ICMP6_H
#define WINDCLONE_ICMP6_H

#include <stdint.h>

/* Parse a literal IPv6 address (hex groups, one "::", no zone or brackets).
 * Returns 1 and fills out[16] on success, 0 otherwise. */
int ipv6_ping_parse(const char *s, uint8_t out[16]);

/* Real ICMPv6 echo loop used by the shell `ping -6` builtin.
 * `addr` is an IPv6 literal. Sends `count` (1..10) echo requests with
 * `size` payload bytes and stops waiting after `timeout_ms` per packet.
 * Reports sent/received counts, RTT bounds in milliseconds (100 Hz ticks),
 * the reply hop limit and whether the target was the kernel loopback ::1.
 * Returns 0 on success, -1 bad address, -2 network not ready/link down,
 * -3 transmit refused or frame too large. */
int net_ping_ip6(const char *addr, int count, int timeout_ms, int size,
                 int *sent_out, int *recv_out, int *rtt_min, int *rtt_max,
                 int *hop_limit, int *is_loopback);

#endif
