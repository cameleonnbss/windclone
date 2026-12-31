/* WindClone — helpers partages par les outils reseau de l'espace utilisateur
 * (/bin/ifconfig, /bin/ip, /bin/route, /bin/ping, /bin/dns, /bin/wget).
 * Freestanding comme le reste de /bin : pas de libc, juste des boucles.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_NETTOOL_H
#define WINDCLONE_NETTOOL_H

#include "wcstr.h"

static inline void nt_puts(const char *s)
{
    wc_write(1, s, wc_strlen(s));
}

static inline unsigned nt_app(char *out, unsigned n, unsigned max,
                              const char *s)
{
    while (*s && n + 1 < max)
        out[n++] = *s++;
    return n;
}

static inline unsigned nt_app_dec(char *out, unsigned n, unsigned max,
                                  unsigned long v)
{
    char d[24];
    unsigned k = 0;
    if (v == 0)
        d[k++] = '0';
    while (v > 0 && k < sizeof d) {
        d[k++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (k > 0 && n + 1 < max)
        out[n++] = d[--k];
    return n;
}

/* Ligne complete en un seul appel d'ecriture : les marqueurs de test ne se
 * coupent pas avec la sortie d'un autre programme. */
static inline void nt_line(char *line, unsigned n)
{
    if (n + 1 < 200)
        line[n++] = '\n';
    wc_write(1, line, n);
}

static inline void nt_put_ip(const uint8_t ip[4], char out[16])
{
    unsigned p = 0;
    for (int i = 0; i < 4; i++) {
        unsigned v = ip[i];
        char d[4];
        unsigned k = 0;
        if (v == 0)
            d[k++] = '0';
        while (v > 0) {
            d[k++] = (char)('0' + (v % 10));
            v /= 10;
        }
        while (k > 0)
            out[p++] = d[--k];
        out[p++] = (i == 3) ? '\0' : '.';
    }
}

static inline int nt_same(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* "a.b.c.d" -> 4 octets. Rend 1 si l'adresse est valide, 0 sinon. */
static inline int nt_parse_ip(const char *s, uint8_t out[4])
{
    if (s == 0 || s[0] == '\0')
        return 0;
    int part = 0, v = 0, digits = 0;
    for (int i = 0;; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            if (digits >= 3)
                return 0;
            v = v * 10 + (c - '0');
            digits++;
            if (v > 255)
                return 0;
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || part >= 4)
                return 0;
            out[part++] = (uint8_t)v;
            v = 0;
            digits = 0;
            if (c == '\0')
                break;
        } else {
            return 0;
        }
    }
    return part == 4;
}

static inline int nt_is_ip(const char *s)
{
    uint8_t tmp[4];
    return nt_parse_ip(s, tmp);
}

static inline unsigned nt_prefix_of_mask(const uint8_t m[4])
{
    unsigned p = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t b = m[i];
        while (b & 0x80) {
            p++;
            b = (uint8_t)(b << 1);
        }
    }
    return p;
}

static inline int nt_mask_from_prefix(int p, uint8_t out[4])
{
    if (p < 0 || p > 32)
        return 0;
    for (int i = 0; i < 4; i++) {
        int bits = p - i * 8;
        if (bits >= 8)
            out[i] = 255;
        else if (bits <= 0)
            out[i] = 0;
        else
            out[i] = (uint8_t)(0xFF << (8 - bits));
    }
    return 1;
}

static inline void nt_mask_str(const uint8_t m[4], char out[16])
{
    nt_put_ip(m, out);
}

static inline unsigned nt_app_ip(char *out, unsigned n, unsigned max,
                                 const uint8_t ip[4])
{
    char s[16];
    nt_put_ip(ip, s);
    return nt_app(out, n, max, s);
}

static inline void nt_format_mac(const uint8_t m[6], char out[18])
{
    static const char hex[] = "0123456789abcdef";
    unsigned p = 0;
    for (int i = 0; i < 6; i++) {
        out[p++] = hex[m[i] >> 4];
        out[p++] = hex[m[i] & 0xF];
        if (i < 5)
            out[p++] = ':';
    }
    out[p] = '\0';
}

static inline void nt_mac_str(const uint8_t m[6], char out[18])
{
    nt_format_mac(m, out);
}

#endif
