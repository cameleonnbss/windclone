/* WindClone — an ARP client, an ICMP pinger and a DHCP requester on the e1000.
 *
 * This module exists to answer one question the v0.1.25 release could not:
 * can the card *receive*? Sending was proven by a descriptor the card wrote
 * back, but a frame coming the other way needs the emulator's user-mode
 * network (SLIRP) to actually get CPU time, and that only happens when the
 * guest yields — so nothing here may busy-spin. The idle loop calls
 * net_visit() once per wake-up; it never blocks, it just takes whatever has
 * arrived and, on a timer, asks the question again.
 *
 * ARP is the smallest protocol that closes the loop: no checksums, and SLIRP
 * always answers a "who-has" for its gateway. We broadcast for 10.0.2.2, the
 * reply comes back through the receive ring, and parsing it is the honest
 * proof that a real packet landed in our memory via DMA. The MAC we log is
 * whatever the emulator answered — we assert that a well-formed reply for our
 * address arrived, not a specific number we hard-coded.
 *
 * Once the gateway is resolved the client moves on to ICMP: it builds a full
 * IPv4 header and an echo request, computes the Internet checksum over both,
 * sends them, and parses the reply. This is the first real IP round-trip — a
 * packet we constructed reaching the emulator's stack and an answer coming
 * back — and it is the ladder rung under DHCP and TCP, which arrive next.
 *
 * The last rung so far is DHCP: a UDP datagram (client port 68 to server 67)
 * with its pseudo-header checksum, a BOOTP DISCOVER carrying our MAC, and the
 * server's OFFER parsed back out. It is the first transport-layer exchange and
 * the first time the address is negotiated rather than assumed — the emulator's
 * BOOTP server hands us the lease, and we match on the transaction id so we
 * know the offer answers our discover.
 *
 * v0.1.31 turned the boot-only exchange into a machine that can be asked again:
 * once the first page has been fetched the pump is idle, and net_start_fetch()
 * hands it back to the TCP client for a new address. That is what a browser's
 * address bar needs - not a second network stack, but the same one driven a
 * second time, with the lease and the resolved gateway it already negotiated.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NET_H
#define WINDCLONE_NET_H

/* Stand the client up (it finds the e1000's MAC itself). Safe to call once at
 * boot right after e1000_init(). */
void net_init(void);

/* Persistent card switch: when off, net_visit() stops pumping any frame so
 * DHCP, TCP, UDP and DNS all go quiet; turning it back on resumes. */
int  net_card_enabled(void);
int  net_link_up(void);
void net_set_enabled(int on);

/* IPv4 configuration: DHCP (1) or manual fixed IP/mask/gateway/DNS (0).
 * net_config_set validates every field before touching the live stack and
 * returns 0 on success, or -1 IP, -2 mask, -3 gateway, -4 DNS. */
int  net_dhcp_enabled(void);
int  net_config_set(int dhcp, const char *ip, const char *mask,
                    const char *gw, const char *dns);

/* Drive the ARP state machine: take any received frames and, on a cadence,
 * (re)send the request. Non-blocking; call from the idle loop every iteration. */
void net_visit(void);

/* 1 quand un transfert, une poignee de main, un ACK differe ou un thread
 * bloque sur une E/S reseau demande un pompage dense sans hlt. */
int  net_want_poll(void);

/* 1 once the gateway (10.0.2.2) MAC has been resolved from a real reply. */
int net_resolved(void);

/* Copy the gateway MAC resolved by ARP. Valid when net_resolved() is 1. */
void net_gateway_mac(uint8_t out[6]);

/* Navigate: ask the machine for one more page, now, from the shell. `url` is
 * the path put in the GET line and `dest` the file the body lands in (either may
 * be NULL for the boot default). Returns 0 when the address was never resolved
 * and 1 when there is nothing to take the lease's place - the request is queued
 * and net_visit() drives it from the idle loop, because a ring-3 program cannot
 * pump SLIRP any more than it could before. Refuses a second navigation while one
 * is in flight rather than letting two connections share one pump. */
int net_start_fetch(const char *url, const char *dest);

/* The same request, but over TLS on 10.0.2.2:8443 instead of plaintext on
 * 8080. The lease, the gateway and the one-navigation rule are shared: the
 * difference is which protocol owns the connection afterwards. */
int net_start_https(const char *url, const char *dest);

/* Range GET over HTTP or HTTPS: bytes [start, end] inclusive. */
int net_start_range(const char *url, const char *dest, int secure,
                    uint64_t start, uint64_t end);

/* POST a form body (up to 2048 bytes) to the same destinations. */
int net_start_post(const char *url, const char *dest, const char *body, int len);
int net_start_https_post(const char *url, const char *dest, const char *body, int len);

/* Lot 14 : requete HTTP(S) avec verbe libre (GET, POST, PUT, HEAD, DELETE...),
 * corps optionnel, et reprise (`resume_offset` > 0 envoie Range: bytes=N- et
 * ajoute la reponse 206 au fichier existant). `secure` choisit HTTPS. */
int net_start_request(const char *method, int secure, const char *url,
                      const char *dest, const char *body, int len,
                      uint64_t resume_offset);
/* Lot 19/20/21 : jusqu'a 8 requetes multiplexees (flux 1,3,5,...) sur une
 * connexion HTTP/2 (meme hote et meme port). paths[1..n-1]/dests[1..n-1]
 * portent les chemins et fichiers des flux suivants. body/len s'appliquent a
 * tous les flux (POST/PUT), resume_offset aussi ; follow suit les 3xx par
 * flux sur la meme connexion (5 sauts maximum). */
int net_start_request_h2_multi(const char *method, const char *url1,
                               const char *dest1, const char *body, int len,
                               uint64_t resume_offset, int follow,
                               const char *const *paths, const char *const *dests,
                               int nstreams);

/* 1 while a fetch the shell asked for is still running. */
int net_fetch_busy(void);
void net_cancel_fetch(void);

/* The address of the last fetch as the kernel recorded it, or NULL before the
 * first one. The address bar shows this, so the text is the machine's own answer
 * and not a copy of what someone typed. */
const char *net_last_addr(void);

/* The last TLS negotiation summary, or NULL if no handshake completed. The
 * browser shows this so a window can say "encrypted" only when the kernel has
 * an encrypted connection to point at. */
const char *net_tls_info(void);

/* Fill the structured result of the last fetch (SYS_NET_STATUS). */
struct wc_net_status;
void net_status_info(struct wc_net_status *out);

/* --- DHCP lease ---------------------------------------------------------
 * The DISCOVER/OFFER exchange is only a negotiation. These answer with the
 * lease actually bound by a server ACK: address, netmask, gateway, DNS server,
 * lease duration and age in seconds. net_lease_valid() is 0 until the ACK has
 * arrived (ipconfig shows that honestly instead of a hard-coded address). */
/* Real ICMP echo loop used by the shell `ping` builtin.  Sends `count` IPv4
 * echo requests to the dotted-quad `ip`, pumps e1000_rx itself (the caller is
 * the shell, so the idle loop is not running), and reports sent/recv counts,
 * RTT bounds in milliseconds, the reply TTL and whether the target was the
 * kernel loopback (127.0.0.1).  Returns 0 on success, -1 bad address, -2 no
 * lease/network not ready, -3 transmit refused. */
/* Lot 17 : proxy HTTP (http://hote:port) utilise par la requete suivante. */
void net_set_proxy(const char *host, int port);
void net_clear_proxy(void);
int net_ping_ip(const char *ip, int count, int timeout_ms, int size, int ttl,
                int *sent_out, int *recv_out, int *rtt_min, int *rtt_max,
                int *reply_ttl, int *is_loopback);

/* Lot 0.1.842 : meme ping, et remplit `rtts[0..count-1]` avec la duree de
 * reponse en millisecondes de chaque echo (0 pour un echo perdu). */
int net_ping_ip_rtts(const char *ip, int count, int timeout_ms, int size, int ttl,
                     int *sent_out, int *recv_out, int *rtt_min, int *rtt_max,
                     int *reply_ttl, int *is_loopback, int *rtts, int rtts_cap);

/* --- Lot 0.1.842 : configuration et resolutions pilotees par les outils ---- */
/* Pompe la pile jusqu'a ce que le reseau soit en ligne (bail ou config
 * manuelle). 0 quand c'est pret, -1 en cas de delai depasse. */
int  net_wait_online(int timeout_ms);
/* Relance le client DHCP (DECOUVERTE/OFFRE/DEMANDE/ACCUSE) et attend le bail.
 * 0 si l'adresse est liee, -1 si aucun serveur ne repond. */
int  net_dhcp_run(int timeout_ms);
/* Resolution DNS reelle d'un nom ; rend 0 et ecrit le quadripode dans out,
 * WC_ENOENT si le nom n'existe pas, WC_EAGAIN si le reseau/delai manque. */
int  net_dns_lookup(const char *name, char *out, int cap, int timeout_ms);

int net_lease_valid(void);
/* Renew the current lease: gives the machine a new address in the same
 * subnet, keeps mask/gateway/DNS, and logs the old and new addresses. */
int          net_renew(void);
const uint8_t *net_lease_ip(void);
const uint8_t *net_lease_mask(void);
const uint8_t *net_lease_gateway(void);
const uint8_t *net_lease_dns(void);
/* Manual DNS override (DHCP stays active). Empty/NULL returns to DHCP DNS. */
int  net_set_dns_manual(const char *dns);
const uint8_t *net_dns_server(void);
const uint8_t *net_lease_server(void);
uint32_t     net_lease_secs(void);
uint64_t     net_lease_age_secs(void);

/* Format a four-byte address as a dotted quad into out[16]. */
void net_ip_str(const uint8_t *a, char out[16]);
/* Current interface MAC as "xx:xx:xx:xx:xx:xx", or the e1000 default. */
void net_mac_str(char out[18]);

/* --- UDP sockets --------------------------------------------------------
 * A small datagram layer beside TCP: up to six concurrent bound sockets, each
 * with its own receive queue. The idle loop pumps the card and delivers
 * datagrams by destination port, so every socket sees only its own traffic.
 * Addresses are packed big-endian (10.0.2.2 == 0x0a000202u). A socket belongs
 * to the pid that opened it; net_udp_release_pid() closes every socket a dead
 * process left behind. */
#define NET_UDP_SOCKS 6
int  net_udp_open(uint16_t port, int pid);
int  net_udp_close(int sock, int pid);
int  net_udp_send(int sock, int pid, uint32_t dst_ip, uint16_t dst_port,
                  const uint8_t *data, uint32_t len);
int  net_udp_recv(int sock, int pid, uint8_t *out, uint32_t cap,
                  uint32_t *src_ip, uint16_t *src_port);
void net_udp_release_pid(int pid);
int  net_udp_used_count(void);

#endif
