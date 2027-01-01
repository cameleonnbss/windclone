/* WindClone — TCP : plusieurs connexions simultanees et sockets en ecoute.
 *
 * Le client historique (http.c, tls.c) garde son API globale :
 * tcp_connect()/tcp_send()/tcp_read()/tcp_close() pilotent la connexion par
 * defaut. La couche sockets (socket.c) utilise l'API par handle : tcp_open()
 * pour un client, tcp_listen_open()/tcp_listen_accept() pour un serveur, et
 * tcp_send_conn()/tcp_read_conn()/tcp_close_conn()/tcp_release() par
 * connexion. Chaque connexion a son propre numero de sequence, ses anneaux
 * d'emission/reception et son port local ; tcp_input() demultiplexe une
 * trame par (port local, IP/port distants) ou par port d'ecoute.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_TCP_H
#define WINDCLONE_TCP_H

#include <stdint.h>

#define TCP_MAX_CONN 8

/* --- API historique (connexion par defaut) ----------------------------- */

/* Ouvre une connexion vers `dst_ip`:`port` depuis l'adresse source, via
 * `gw_mac`. Remplace la connexion par defaut precedente. */
void tcp_connect(const uint8_t *src_ip, const uint8_t *dst_ip,
                 const uint8_t *gw_mac, uint16_t port);

int tcp_connected(void);
int tcp_failed(void);
int tcp_peer_closed(void);
uint16_t tcp_port(void);
int tcp_send(const uint8_t *data, int len);
int tcp_read(uint8_t *out, int cap);
void tcp_close(void);
int tcp_visit(void);

/* --- API par handle (multi-connexions) --------------------------------- */

/* Ouvre une connexion cliente. Retourne un handle 0..TCP_MAX_CONN-1 ou -1
 * quand la table est pleine. */
int tcp_open(const uint8_t *src_ip, const uint8_t *dst_ip,
             const uint8_t *gw_mac, uint16_t port);

/* Ouvre une socket en ecoute sur `port`. Retourne un handle ou -1 (table
 * pleine) / -98 (port deja ecoute). */
int tcp_listen_open(const uint8_t *src_ip, uint16_t port);

/* Prend une connexion etablie sur la socket d'ecoute `listen_id`. Retourne
 * son handle et son pair, ou -11 (EAGAIN) quand aucune n'est prete, -9/-22
 * pour un handle qui n'ecoute pas. */
int tcp_listen_accept(int listen_id, uint8_t peer_ip[4], uint16_t *peer_port);

int  tcp_connected_conn(int h);
int  tcp_failed_conn(int h);
int  tcp_peer_closed_conn(int h);
uint16_t tcp_local_port_conn(int h);
int  tcp_send_conn(int h, const uint8_t *data, int len);
int  tcp_read_conn(int h, uint8_t *out, int cap);
void tcp_close_conn(int h);

/* Demande la fermeture puis libere le handle des que la connexion est finie
 * (FIN envoye, ou abandon). Immediate pour une socket en ecoute ou une
 * connexion jamais etablie. */
void tcp_release(int h);

/* Renseigne l'etat et les adresses d'une connexion pour ss/netstat.
 * Retourne 1 si le handle est vivant, 0 sinon. */
int tcp_info_conn(int h, uint8_t local_ip[4], uint16_t *local_port,
                  uint8_t remote_ip[4], uint16_t *remote_port, int *state);

/* Nombre de connexions vivantes dans la table (y compris en fermeture). */
int tcp_active_count(void);

/* Octets de tampons RX/TX immobilises par ces connexions (32 Kio + 32 Kio
 * par slot actif depuis 0.1.883) : sert a mesurer les fuites de tampons. */
int tcp_buffer_bytes(void);

/* 1 tant qu'une connexion a du travail a pomper (donnees, ACK differe,
 * poignee de main, fermeture) : la boucle d'inactivite evite alors hlt. */
int tcp_want_poll(void);

/* Disponibilite sans consommation pour les attentes bloquees BLOCK_NET. */
int tcp_read_ready_conn(int h);
int tcp_send_room_conn(int h);
int tcp_listen_accept_ready(int listen_id);

/* --- Pompe ------------------------------------------------------------- */

/* Consomme une trame recue (Ethernet/IPv4/TCP) : la demultiplexe et la traite. */
void tcp_input(const uint8_t *frame, int n);

/* Envoie ce qui est du pour toutes les connexions (SYN, donnees, FIN, retrans). */
void tcp_pump_all(void);

/* tcp_input + tcp_pump_all en bouclant sur e1000_rx, pour les tests et le
 * chemin HTTP/TLS. */
void tcp_poll(void);

#endif
