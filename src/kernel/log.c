/* WindClone — boot messages ring buffer (Phase 3).
 *
 * Why a ring and not just the serial port: serial output vanishes the
 * moment QEMU/CI closes the log file, and on real hardware nobody is
 * plugged in. Keeping the last N formatted messages in RAM means the
 * Phase 5 debug shell can show "what the kernel said during boot" even
 * after the fact. Drivers call klog() (echo + record) or log_message()
 * (record only, for noisy per-IRQ lines).
 *
 * The formatter is a deliberately tiny subset of printf: %c %s %d %u
 * %x with optional 0-width (%04x). No floats, no malloc — this must be
 * safe to call from interrupt context, which it is on our single CPU
 * (one writer at a time; the shell only reads between interrupts).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdarg.h>
#include <stdint.h>
#include <stddef.h>

#include "log.h"
#include "serial.h"
#include "timer.h"

#define LOG_MAX  48   /* messages kept */
#define LOG_LINE 128  /* bytes per message */

#define ERR_MAX  32   /* error entries kept */
#define ERR_LINE 160  /* bytes per error entry */

static char ring[LOG_MAX][LOG_LINE];
static int head;     /* next slot to write */
static int filled;   /* valid entries (capped at LOG_MAX) */

static char err_ring[ERR_MAX][ERR_LINE];
static int err_head;     /* next slot to write */
static int err_filled;   /* valid entries (capped at ERR_MAX) */
static unsigned err_total; /* entries recorded since clear */

void log_init(void)
{
    head = 0;
    filled = 0;
    serial_write("step: log ring armed (");
    serial_write_dec(LOG_MAX);
    serial_write(" x ");
    serial_write_dec(LOG_LINE);
    serial_write(" bytes)\n");
}

/* --- tiny scalar formatters (no SSE anywhere, per kernel policy) --- */

static int enc_dec(char *out, int cap, long long v)
{
    char tmp[24];
    int t = 0, n = 0;
    unsigned long long u;
    if (v < 0) {
        if (cap > 0) out[n++] = '-';
        u = (unsigned long long)-(v + 1) + 1ULL; /* safe for LLONG_MIN */
    } else {
        u = (unsigned long long)v;
    }
    do {
        tmp[t++] = (char)('0' + (u % 10));
        u /= 10;
    } while (u && t < 20);
    while (t > 0 && n < cap)
        out[n++] = tmp[--t];
    return n;
}

static int enc_hex(char *out, int cap, unsigned long long v, int width)
{
    static const char dig[] = "0123456789abcdef";
    char tmp[17];
    int t = 0, n = 0;
    do {
        tmp[t++] = dig[v & 0xF];
        v >>= 4;
    } while (v && t < 16);
    while (t < width && t < 16)
        tmp[t++] = '0';
    while (t > 0 && n < cap)
        out[n++] = tmp[--t];
    return n;
}

static int format_line(char *dst, int cap, const char *fmt, va_list ap)
{
    int n = 0;
    while (*fmt && n < cap - 1) {
        if (*fmt != '%') {
            dst[n++] = *fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            dst[n++] = '%';
            fmt++;
            continue;
        }
        int width = 0;
        if (*fmt == '0') {
            fmt++;
            while (*fmt >= '0' && *fmt <= '9')
                width = width * 10 + (*fmt++ - '0');
        }
        switch (*fmt) {
        case 'c':
            dst[n++] = (char)va_arg(ap, int);
            fmt++;
            break;
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (s == NULL) s = "(null)";
            while (*s && n < cap - 1)
                dst[n++] = *s++;
            fmt++;
            break;
        }
        case 'd':
            n += enc_dec(dst + n, cap - 1 - n, (long long)va_arg(ap, int));
            fmt++;
            break;
        case 'u':
            n += enc_dec(dst + n, cap - 1 - n,
                         (long long)va_arg(ap, unsigned int));
            fmt++;
            break;
        case 'x':
            n += enc_hex(dst + n, cap - 1 - n,
                         (unsigned long long)va_arg(ap, unsigned int),
                         width);
            fmt++;
            break;
        case 'p': {
            /* 64-bit pointer, always 0x + 16 hex digits. The old formatter
             * stopped at 32 bits, which is not enough for a kernel RIP or a
             * user address above 4 GiB in an error-journal line. */
            uint64_t pv = (uint64_t)(uintptr_t)va_arg(ap, void *);
            if (n + 2 < cap) {
                dst[n++] = '0';
                dst[n++] = 'x';
            }
            n += enc_hex(dst + n, cap - 1 - n, (unsigned long long)pv, 16);
            fmt++;
            break;
        }
        default:
            /* Unknown spec: emit it literally rather than corrupt the
             * rest of the message. */
            dst[n++] = '%';
            break;
        }
    }
    dst[n] = '\0';
    return n;
}

static void ring_add(const char *msg)
{
    int i = 0;
    for (; i < LOG_LINE - 1 && msg[i] != '\0'; i++)
        ring[head][i] = msg[i];
    ring[head][i] = '\0';
    head = (head + 1) % LOG_MAX;
    if (filled < LOG_MAX)
        filled++;
}

void klog(const char *fmt, ...)
{
    char msg[LOG_LINE];
    va_list ap;
    va_start(ap, fmt);
    format_line(msg, (int)sizeof(msg), fmt, ap);
    va_end(ap);
    ring_add(msg);
    serial_write(msg);
    serial_write("\n");
}

void log_message(const char *fmt, ...)
{
    char msg[LOG_LINE];
    va_list ap;
    va_start(ap, fmt);
    format_line(msg, (int)sizeof(msg), fmt, ap);
    va_end(ap);
    ring_add(msg);
}

/* Most recent n messages, oldest first, " | " separated. */
void log_dump_tail(int n)
{
    if (n > filled)
        n = filled;
    for (int i = n - 1; i >= 0; i--) {
        int idx = (head - 1 - i + 2 * LOG_MAX) % LOG_MAX;
        serial_write(ring[idx]);
        if (i > 0)
            serial_write(" | ");
    }
}

int log_entries(void)
{
    return filled;
}

int log_copy_line(int index, char *out, int cap)
{
    if (out == NULL || cap <= 0 || index < 0 || index >= filled)
        return -1;
    int oldest = (head - filled + 2 * LOG_MAX) % LOG_MAX;
    int idx = (oldest + index) % LOG_MAX;
    int i = 0;
    for (; i < cap - 1 && ring[idx][i] != '\0'; i++)
        out[i] = ring[idx][i];
    out[i] = '\0';
    return 0;
}

/* --- kernel error journal ------------------------------------------------ */

static void err_ring_add(const char *msg)
{
    int i = 0;
    for (; i < ERR_LINE - 1 && msg[i] != '\0'; i++)
        err_ring[err_head][i] = msg[i];
    err_ring[err_head][i] = '\0';
    err_head = (err_head + 1) % ERR_MAX;
    if (err_filled < ERR_MAX)
        err_filled++;
    err_total++;
}

void kerror(const char *fmt, ...)
{
    char msg[ERR_LINE];
    char full[ERR_LINE];
    va_list ap;

    va_start(ap, fmt);
    format_line(msg, (int)sizeof(msg), fmt, ap);
    va_end(ap);

    /* Prefix every entry with the tick time (PIT runs at 100 Hz) so the
     * journal can be ordered against uptime and against the boot log. */
    int n = 0;
    full[n++] = 't';
    full[n++] = '=';
    n += enc_dec(full + n, (int)sizeof(full) - 1 - n,
                 (long long)(timer_ticks() / 100));
    if (n < (int)sizeof(full) - 3) {
        full[n++] = 's';
        full[n++] = ' ';
    }
    for (int i = 0; msg[i] != '\0' && n < (int)sizeof(full) - 1; i++)
        full[n++] = msg[i];
    full[n] = '\0';

    err_ring_add(full);
    serial_write("errlog: recorded ");
    serial_write(full);
    serial_write("\n");
}

int errlog_count(void)
{
    return err_filled;
}

unsigned errlog_total(void)
{
    return err_total;
}

int errlog_copy(int index, char *out, int cap)
{
    if (out == NULL || cap <= 0 || index < 0 || index >= err_filled)
        return -1;
    int oldest = (err_head - err_filled + 2 * ERR_MAX) % ERR_MAX;
    int idx = (oldest + index) % ERR_MAX;
    int i = 0;
    for (; i < cap - 1 && err_ring[idx][i] != '\0'; i++)
        out[i] = err_ring[idx][i];
    out[i] = '\0';
    return 0;
}

void errlog_clear(void)
{
    err_head = 0;
    err_filled = 0;
    err_total = 0;
}

/* Small substring check, kept here instead of pulling a libc helper: the
 * journal's own selftest must not depend on the code it is testing. */
static int has_word(const char *hay, const char *needle)
{
    for (int i = 0; hay[i] != '\0'; i++) {
        int j = 0;
        while (needle[j] != '\0' && hay[i + j] == needle[j])
            j++;
        if (needle[j] == '\0')
            return 1;
    }
    return 0;
}

void errlog_selftest(void)
{
    char buf[ERR_LINE];
    int ok = 1;

    errlog_clear();
    kerror("error journal selftest %d", 42);
    if (errlog_count() != 1 || errlog_total() != 1)
        ok = 0;
    if (errlog_copy(0, buf, (int)sizeof(buf)) != 0 ||
        !has_word(buf, "selftest 42"))
        ok = 0;
    if (errlog_copy(1, buf, (int)sizeof(buf)) != -1)
        ok = 0;
    errlog_clear();
    if (errlog_count() != 0 || errlog_total() != 0)
        ok = 0;

    if (ok)
        serial_write("step: error journal ok (record, copy, clear)\n");
    else
        serial_write("step: error journal FAILED\n");
}
