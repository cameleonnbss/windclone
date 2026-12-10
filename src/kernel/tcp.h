/* WindClone — a TCP client that carries a byte stream.
 *
 * See tcp.c for the design. The short version: http.c and tls.c build their
 * protocols out of tcp_send()/tcp_read() and never see an IP header.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TCP_H
#define WINDCLONE_TCP_H

#include <stdint.h>

/* Open a connection to 10.0.2.2:`port` from the lease and the gateway MAC the
 * ARP/DHCP ladder negotiated. Non-blocking: the handshake is driven by
 * tcp_visit() from the idle loop, because a ring-3 program cannot give the
 * emulator's stack the CPU time it needs. */
void tcp_connect(const uint8_t *our_ip, const uint8_t *gw_mac, uint16_t port);

/* 1 once the three-way handshake completed. */
int tcp_connected(void);

/* 1 when the connection failed (reset, or no answer after the retry budget). */
int tcp_failed(void);

/* 1 when the peer has closed its direction. Bytes that arrived before the FIN
 * are still readable; tcp_read() reports -1 only when they are gone too. */
int tcp_peer_closed(void);

/* The port this connection talks to, for log lines written by its customer. */
uint16_t tcp_port(void);

/* Queue bytes for transmission. Returns how many were accepted; a caller with
 * more bytes sends the rest on a later visit. */
int tcp_send(const uint8_t *data, int len);

/* Pull received bytes: >0 data, 0 nothing yet, -1 closed and drained, -2 the
 * connection failed. */
int tcp_read(uint8_t *out, int cap);

/* Ask for a polite close once the queue is empty. */
void tcp_close(void);

/* Drive the connection once. Returns 1 when it is over (closed or failed). */
int tcp_visit(void);

#endif
