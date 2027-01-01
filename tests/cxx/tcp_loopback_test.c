/* WindClone — hote: boucle locale TCP (0.1.910). Compile le vrai tcp.c avec
 * des stubs timer/NIC : ecoute 127.0.0.1, connexion cliente sur la meme
 * adresse, handshake complet, donnees dans les deux sens, fermeture. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include "tcp.h"

static int fails, checks;
static void ok(int cond, const char *name)
{
    checks++;
    if (!cond) { fails++; printf("FAIL %s\n", name); }
}
static uint64_t ticks;
static int tx_frames;
uint64_t timer_ticks(void) { return ticks; }
void serial_write(const char *s) { (void)s; }
void serial_write_dec(uint64_t v) { (void)v; }
void klog(const char *fmt, ...) { (void)fmt; }
void proc_net_wake(void) { }
void netnic_mac(uint8_t out[6])
{
    static const uint8_t m[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
    memcpy(out, m, 6);
}
int netnic_tx(const uint8_t *f, int len) { (void)f; tx_frames++; return len; }
int netnic_rx(uint8_t *o, int m) { (void)o; (void)m; return 0; }

int main(void)
{
    static const uint8_t lo[4] = { 127, 0, 0, 1 };
    static const uint8_t mac[6] = { 0, 0, 0, 0, 0, 0 };
    int l = tcp_listen_open(lo, 7777);
    ok(l >= 0, "listen on 127.0.0.1:7777");
    int c = tcp_open(lo, lo, mac, 7777);
    ok(c >= 0, "client connection opened to loopback");
    for (int i = 0; i < 20; i++)
        tcp_pump_all();
    ok(tcp_connected_conn(c), "client ESTABLISHED via loopback");
    uint8_t pip[4];
    uint16_t pport = 0;
    int a = tcp_listen_accept(l, pip, &pport);
    ok(a >= 0, "server accept on loopback");
    ok(pport != 0 && pip[0] == 127 && pip[1] == 0 && pip[2] == 0 && pip[3] == 1,
       "peer addresses loopback");
    ok(tcp_send_conn(c, (const uint8_t *)"hello loop", 10) == 10,
       "client send queued");
    for (int i = 0; i < 10; i++)
        tcp_pump_all();
    uint8_t buf[64];
    int n = tcp_read_conn(a, buf, (int)sizeof buf);
    ok(n == 10 && memcmp(buf, "hello loop", 10) == 0, "server read exact bytes");
    ok(tcp_send_conn(a, (const uint8_t *)"reply", 5) == 5, "server reply queued");
    for (int i = 0; i < 10; i++)
        tcp_pump_all();
    n = tcp_read_conn(c, buf, (int)sizeof buf);
    ok(n == 5 && memcmp(buf, "reply", 5) == 0, "client read reply");
    uint8_t lip[4], rip[4];
    uint16_t lp = 0, rp = 0;
    int st = -1;
    ok(tcp_info_conn(c, lip, &lp, rip, &rp, &st) == 1 && st == 1 &&
       lp == tcp_local_port_conn(c) && rp == 7777 &&
       lip[0] == 127 && rip[0] == 127,
       "tcp_info_conn reports ESTABLISHED and addresses");
    tcp_close_conn(c);
    tcp_release(c);
    tcp_close_conn(a);
    tcp_release(a);
    tcp_close_conn(l);
    tcp_release(l);
    for (int i = 0; i < 20; i++)
        tcp_pump_all();
    ok(tcp_active_count() == 0, "connections released");
    if (fails) {
        printf("tcp_loopback_test: %d/%d checks failed\n", fails, checks);
        return 1;
    }
    printf("tcp_loopback_test: %d checks ok\n", checks);
    return 0;
}
