/* Lot jeux et compatibilite .exe 0.1.913 : formatage large UCRT
 * (__stdio_common_vfwprintf, __stdio_common_vswprintf), inclus par win32.c.
 * SPDX-License-Identifier: MIT
 */
/* --- lot 0.1.898 : formatage large UCRT (vfwprintf, vswprintf) ------- */
static int ucrt_read_wfmt(uint64_t addr, uint16_t *out, unsigned cap)
{
    if (addr == 0 || cap == 0) {
        if (cap) out[0] = 0;
        return -1;
    }
    for (unsigned i = 0; i + 1 < cap; i++) {
        uint16_t w = 0;
        if (!u_read(addr + (uint64_t)i * 2, &w, 2)) {
            out[i] = 0;
            return -1;
        }
        out[i] = w;
        if (w == 0)
            return 0;
    }
    out[cap - 1] = 0;
    return 0;
}

static void ucrt_u8_put(char *out, uint64_t cap, uint64_t *pos, uint32_t cp)
{
    if (cp < 0x80) {
        if (*pos + 1 < cap) out[(*pos)++] = (char)cp;
    } else if (cp < 0x800) {
        if (*pos + 2 < cap) {
            out[(*pos)++] = (char)(0xC0 | (cp >> 6));
            out[(*pos)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else {
        if (*pos + 3 < cap) {
            out[(*pos)++] = (char)(0xE0 | (cp >> 12));
            out[(*pos)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[(*pos)++] = (char)(0x80 | (cp & 0x3F));
        }
    }
}

/* Formate une chaine de format large (UTF-16) vers de l'UTF-8. Les
 * conversions numeriques passent par ucrt_fmt_uint comme ucrt_vformat ;
 * en mode large, %s attend une chaine large (sauf %hs/%S) et %c un wchar_t. */
static int ucrt_wformat(char *out, uint64_t cap, const uint16_t *fmt, uint64_t va)
{
    uint64_t pos = 0, argp = va;
    for (const uint16_t *p = fmt; *p; p++) {
        if (*p != '%') {
            if (*p < 0x80) {
                if (pos + 1 < cap) out[pos++] = (char)*p;
            } else {
                ucrt_u8_put(out, cap, &pos, *p);
            }
            continue;
        }
        p++;
        if (*p == '%') {
            if (pos + 1 < cap) out[pos++] = '%';
            continue;
        }
        int left = 0, zero = 0, width = 0, prec = -1;
        for (; *p == '-' || *p == '0' || *p == '+' || *p == ' ' || *p == '#'; p++) {
            if (*p == '-') left = 1;
            if (*p == '0') zero = 1;
        }
        if (*p == '*') {
            uint64_t wv = 0;
            if (u_read(argp, &wv, 8)) { width = (int)wv; argp += 8; }
            p++;
        } else {
            while (*p >= '0' && *p <= '9') { width = width * 10 + (int)(*p - '0'); p++; }
        }
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') {
                uint64_t pv = 0;
                if (u_read(argp, &pv, 8)) { prec = (int)pv; argp += 8; }
                p++;
            } else {
                while (*p >= '0' && *p <= '9') { prec = prec * 10 + (int)(*p - '0'); p++; }
            }
        }
        int lng = 0, hshort = 0;
        for (;;) {
            if (*p == 'l') { lng++; p++; }
            else if (*p == 'h') { lng--; hshort = 1; p++; }
            else if (*p == 'w') { p++; }
            else if (*p == 'z' || *p == 'j' || *p == 't') { lng = 2; p++; }
            else if (*p == 'I') {
                p++;
                if (*p == '6' && p[1] == '4') { lng = 2; p += 2; }
                else if (*p == '3' && p[1] == '2') { lng = 1; p += 2; }
            } else break;
        }
        uint16_t conv16 = *p;
        if (conv16 == 0) break;
        char conv = conv16 < 0x80 ? (char)conv16 : '?';
        char tmp[600];
        int len = 0;
        if (conv == 's' || conv == 'S') {
            uint64_t sp = 0;
            if (u_read(argp, &sp, 8)) argp += 8;
            int narrow = (conv == 'S') || (hshort && lng <= 0);
            unsigned maxn = prec >= 0 ? (unsigned)prec : 500;
            if (maxn > 500) maxn = 500;
            if (sp == 0) {
                const char *ns = "(null)";
                while (ns[len]) len++;
                for (int k = 0; k < len && (unsigned)k < maxn; k++) tmp[k] = ns[k];
                if ((unsigned)len > maxn) len = (int)maxn;
            } else if (narrow) {
                while ((unsigned)len < maxn) {
                    char c = 0;
                    if (!u_read(sp + (uint64_t)len, &c, 1) || c == '\0') break;
                    tmp[len++] = c;
                }
            } else {
                for (unsigned k = 0; k < maxn; k++) {
                    uint16_t wc = 0;
                    if (!u_read(sp + (uint64_t)k * 2, &wc, 2) || wc == 0) break;
                    if (wc < 0x80) {
                        tmp[len++] = (char)wc;
                    } else if (wc < 0x800) {
                        if (len + 2 > 590) break;
                        tmp[len++] = (char)(0xC0 | (wc >> 6));
                        tmp[len++] = (char)(0x80 | (wc & 0x3F));
                    } else {
                        if (len + 3 > 590) break;
                        tmp[len++] = (char)(0xE0 | (wc >> 12));
                        tmp[len++] = (char)(0x80 | ((wc >> 6) & 0x3F));
                        tmp[len++] = (char)(0x80 | (wc & 0x3F));
                    }
                }
            }
        } else if (conv == 'c' || conv == 'C') {
            uint64_t cv = 0;
            if (u_read(argp, &cv, 8)) argp += 8;
            int narrow = (conv == 'C') || (hshort && lng <= 0);
            if (narrow || (cv & 0xFF80) == 0) {
                tmp[len++] = (char)(cv & 0xFF);
            } else {
                uint32_t cp = (uint32_t)cv;
                if (cp < 0x800) {
                    tmp[len++] = (char)(0xC0 | (cp >> 6));
                    tmp[len++] = (char)(0x80 | (cp & 0x3F));
                } else {
                    tmp[len++] = (char)(0xE0 | (cp >> 12));
                    tmp[len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                    tmp[len++] = (char)(0x80 | (cp & 0x3F));
                }
            }
        } else if (conv == 'd' || conv == 'i') {
            uint64_t v = 0;
            if (u_read(argp, &v, 8)) argp += 8;
            int64_t sv;
            if (lng <= 0) sv = (int32_t)(uint32_t)v;
            else if (lng == 1) sv = (int64_t)(int32_t)v;
            else sv = (int64_t)v;
            if (sv < 0) { tmp[len++] = '-'; v = (uint64_t)(-sv); }
            else v = (uint64_t)sv;
            uint64_t q = (uint64_t)len;
            ucrt_fmt_uint(tmp, sizeof tmp, &q, v, 10, 0);
            len = (int)q;
        } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o' || conv == 'p') {
            uint64_t v = 0;
            if (u_read(argp, &v, 8)) argp += 8;
            if (lng <= 0 && conv != 'p') v = (uint32_t)v;
            int base = conv == 'o' ? 8 : (conv == 'u' ? 10 : 16);
            uint64_t q = 0;
            if (conv == 'p') { tmp[q++] = '0'; tmp[q++] = 'x'; }
            ucrt_fmt_uint(tmp, sizeof tmp, &q, v, base, conv == 'X');
            len = (int)q;
        } else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' ||
                   conv == 'g' || conv == 'G') {
            uint64_t bits = 0;
            if (u_read(argp, &bits, 8)) argp += 8;
            int sign = (int)(bits >> 63);
            int exp = (int)((bits >> 52) & 0x7FF);
            uint64_t mant = bits & 0x000FFFFFFFFFFFFFULL;
            if (prec < 0) prec = 6;
            if (prec > 9) prec = 9;
            if (sign) tmp[len++] = '-';
            uint64_t ip = 0, rem = 0;
            int shift = 0;
            if (exp == 0x7FF) {
                tmp[len++] = 'i'; tmp[len++] = 'n'; tmp[len++] = 'f';
            } else {
                uint64_t m = (exp == 0) ? mant : (mant | (1ULL << 52));
                int e2 = (exp == 0 ? -1022 : exp - 1023) - 52;
                if (e2 >= 0) { if (e2 <= 20) ip = m << e2; }
                else {
                    shift = -e2;
                    if (shift < 64) {
                        if (shift == 0) ip = m;
                        else { ip = m >> shift; rem = m & ((1ULL << shift) - 1); }
                    }
                }
                uint64_t q = (uint64_t)len;
                ucrt_fmt_uint(tmp, sizeof tmp, &q, ip, 10, 0);
                len = (int)q;
                if (prec > 0 && len < 500) {
                    tmp[len++] = '.';
                    for (int i = 0; i < prec; i++) {
                        int dg = 0;
                        if (shift > 0 && shift < 60) {
                            rem *= 10;
                            dg = (int)(rem >> shift);
                            rem &= (1ULL << shift) - 1;
                        }
                        tmp[len++] = (char)('0' + (dg > 9 ? 9 : dg));
                    }
                }
            }
        } else {
            tmp[len++] = '%';
            tmp[len++] = conv;
        }
        int pad = width > len ? width - len : 0;
        if (!left)
            for (int i = 0; i < pad; i++)
                if (pos + 1 < cap) out[pos++] = zero ? '0' : ' ';
        for (int i = 0; i < len; i++)
            if (pos + 1 < cap) out[pos++] = tmp[i];
        if (left)
            for (int i = 0; i < pad; i++)
                if (pos + 1 < cap) out[pos++] = ' ';
    }
    if (cap > 0)
        out[pos < cap ? pos : cap - 1] = '\0';
    return (int)pos;
}

static int64_t ucrt_vfwprintf(uint64_t stream, uint64_t ufmt, uint64_t va)
{
    uint16_t wfmt[512];
    if (ucrt_read_wfmt(ufmt, wfmt, 512) < 0) return -1;
    char out[2048];
    int n = ucrt_wformat(out, sizeof out, wfmt, va);
    int fd = (int)ucrt_stream_fd(stream);
    if (fd < 0) fd = 1;
    if (n > 0)
        vfs_write(fd, out, (uint64_t)n);
    return n;
}

static int64_t ucrt_vswprintf(uint64_t buf, uint64_t count, uint64_t ufmt, uint64_t va)
{
    uint16_t wfmt[512];
    if (ucrt_read_wfmt(ufmt, wfmt, 512) < 0) return -1;
    char out[2048];
    int n = ucrt_wformat(out, sizeof out, wfmt, va);
    if (n < 0) n = 0;
    uint16_t wb[1024];
    unsigned wn = 0;
    for (int i = 0; i < n && wn + 1 < 1024; ) {
        uint8_t c = (uint8_t)out[i];
        uint32_t cp = c;
        if (c >= 0xF0) { cp = 0xFFFF; i += 4; }
        else if (c >= 0xE0 && i + 2 < n) {
            cp = ((uint32_t)(c & 0x0F) << 12) |
                 ((uint32_t)(out[i + 1] & 0x3F) << 6) | (uint32_t)(out[i + 2] & 0x3F);
            i += 3;
        } else if (c >= 0xC0 && i + 1 < n) {
            cp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(out[i + 1] & 0x3F);
            i += 2;
        } else {
            i += 1;
        }
        if (cp == 0xFFFF) continue;
        wb[wn++] = (uint16_t)cp;
    }
    if (count == 0) return 0;
    if ((uint64_t)wn >= count) {
        if (buf != 0) {
            uint16_t z = 0;
            for (uint64_t i = 0; i + 1 < count && i < wn; i++)
                u_write(buf + i * 2, &wb[i], 2);
            u_write(buf + (count - 1) * 2, &z, 2);
        }
        return -1;
    }
    for (unsigned i = 0; i < wn; i++) {
        if (!u_write(buf + (uint64_t)i * 2, &wb[i], 2)) return -1;
    }
    uint16_t z = 0;
    u_write(buf + (uint64_t)wn * 2, &z, 2);
    return (int64_t)wn;
}

