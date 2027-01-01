/* WindClone — COM1 serial driver implementation.
 * SPDX-License-Identifier: MIT
 */
#include "serial.h"
#include "io.h"
#include "spinlock.h"

/* Un seul coeur ecrit a la fois sur COM1 (0.1.910). */
static spinlock_t serial_lock = SPINLOCK_INIT;

/* --- 16550 UART registers ------------------------------------------ */

#define COM1 0x3F8

#define DATA       (COM1 + 0)
#define IER        (COM1 + 1)  /* interrupt enable           */
#define FCR        (COM1 + 2)  /* FIFO control               */
#define LCR        (COM1 + 3)  /* line control               */
#define MSR        (COM1 + 4)  /* modem status               */
#define LSR        (COM1 + 5)  /* line status                */
#define LSR_READY  0x20        /* transmitter holding empty  */

void serial_init(void)
{
    outb(IER, 0x00);                    /* no interrupts yet       */
    outb(LCR, 0x80);                    /* enable DLAB             */
    outb(DATA, 0x03);                   /* divisor lo (38400 baud) */
    outb(IER, 0x00);                    /* divisor hi              */
    outb(LCR, 0x03);                    /* 8 bits, 1 stop, none    */
    outb(FCR, 0xC7);                    /* enable + clear FIFOs    */
    while ((inb(LSR) & 0x40) == 0)      /* wait for modem ready    */
        ;
}

/* The 16550 has a 16-byte transmit FIFO (FCR 0xC7 enables it in serial_init).
 * Waiting for THRE before every byte made the boot log (396 initrd lines and
 * the boot selftests) cost tens of milliseconds of port I/O under QEMU. Wait
 * once per FIFO-sized chunk and push up to 16 bytes back to back. */
#define SERIAL_FIFO 16

static void serial_wait_ready(void)
{
    while ((inb(LSR) & LSR_READY) == 0)
        ;
}

static void serial_putc_raw(char c)
{
    serial_wait_ready();
    outb(DATA, (uint8_t)c);
    if (c == '\n') {
        serial_wait_ready();
        outb(DATA, (uint8_t)'\r');
    }
}

void serial_putc(char c)
{
    uint64_t irqf;
    spin_lock_irqsave(&serial_lock, &irqf);
    serial_putc_raw(c);
    spin_unlock_irqrestore(&serial_lock, irqf);
}

/* Emit a chunk with at most SERIAL_FIFO bytes in the FIFO at any time. A
 * newline expands to CR+LF, so both bytes count against the limit. */
static void serial_write_block(const char *s, size_t n)
{
    uint64_t irqf;
    spin_lock_irqsave(&serial_lock, &irqf);
    size_t i = 0;
    while (i < n) {
        serial_wait_ready();
        int used = 0;
        while (used < SERIAL_FIFO && i < n) {
            char c = s[i++];
            outb(DATA, (uint8_t)c);
            used++;
            if (c == '\n') {
                if (used >= SERIAL_FIFO) {
                    serial_wait_ready();
                    used = 0;
                }
                outb(DATA, (uint8_t)'\r');
                used++;
            }
        }
    }
    spin_unlock_irqrestore(&serial_lock, irqf);
}

void serial_write(const char *s)
{
    size_t n = 0;
    while (s[n] != '\0')
        n++;
    serial_write_block(s, n);
}

/* Byte-counted write: initrd files are *not* NUL-terminated (they are
 * slices of a tar archive), so they need the length, not a terminator. */
void serial_write_len(const char *s, size_t n)
{
    serial_write_block(s, n);
}

void serial_write_dec(uint64_t value)
{
    char buf[21];
    int i = 0;
    do {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0);
    uint64_t irqf;
    spin_lock_irqsave(&serial_lock, &irqf);
    while (i > 0)
        serial_putc_raw(buf[--i]);
    spin_unlock_irqrestore(&serial_lock, irqf);
}

/* The signed form, because the interesting numbers in this kernel's log are
 * negative: an exit code of -SIGKILL, a -WC_EPERM, a -WC_ECHILD. Printing one
 * through the unsigned writer turns -9 into a twenty-digit number that was
 * never in the table at all. The magnitude is taken in unsigned so even
 * INT64_MIN, whose negation cannot be represented, comes out right. */
void serial_write_signed(int64_t value)
{
    if (value < 0) {
        serial_putc('-');
        serial_write_dec((uint64_t)0 - (uint64_t)value);
        return;
    }
    serial_write_dec((uint64_t)value);
}

static const char hex_digits[] = "0123456789abcdef";

void serial_write_hex(uint64_t value)
{
    serial_write("0x");
    /* print from the highest non-zero nibble */
    int started = 0;
    for (int shift = 60; shift >= 0; shift -= 4) {
        uint8_t nibble = (uint8_t)((value >> shift) & 0xF);
        if (!started && nibble == 0 && shift > 0)
            continue;
        started = 1;
        serial_putc(hex_digits[nibble]);
    }
}
