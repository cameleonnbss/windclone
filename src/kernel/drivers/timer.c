/* WindClone — PIT channel 0 programming + tick accounting.
 *
 * The 8254 chip counts down from a divisor at 1.193182 MHz; when it
 * reaches zero it raises IRQ0. We pick 100 Hz so the log gets a
 * heartbeat once per second without drowning in serial output.
 *
 * SPDX-License-Identifier: MIT
 */
#include "timer.h"
#include "idt.h"
#include "io.h"
#include "smp.h"

#define PIT_CHANNEL0 0x40
#define PIT_COMMAND  0x43

/* Exported so the assembly syscall fast path (stubs.asm, SYS_TICKS) can
 * load the counter directly without pushing a full frame and calling C. */
volatile uint64_t wc_timer_ticks;
static uint16_t timer_divisor;
static uint64_t timer_tick_us;
static uint64_t timer_last_us, timer_last_tick;

void timer_init(uint64_t hz)
{
    uint64_t divisor = PIT_HZ / hz;
    if (divisor == 0 || divisor > 0xFFFF)
        divisor = 0xFFFF;

    timer_divisor = (uint16_t)divisor;
    timer_tick_us = hz ? 1000000ULL / hz : 0;
    timer_last_us = 0;
    timer_last_tick = 0;
    wc_timer_ticks = 0;

    /* 0x36 = channel 0 | access lo-then-hi | mode 3 (square wave) */
    outb(PIT_COMMAND, 0x36);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFF));

    pic_unmask(0);   /* IRQ0 = timer */
}

void timer_tick(void)
{
    wc_timer_ticks++;
    smp_tick(smp_cpu_id());
}

uint64_t timer_ticks(void)
{
    return wc_timer_ticks;
}

/* v0.1.709: sub-tick precision. The IRQ0 counter only moves 100 times a
 * second; reading the latched 8254 count adds the fraction of the current
 * period already spent, so game timing APIs have microsecond resolution. */
uint64_t timer_us(void)
{
    if (timer_divisor == 0)
        return 0;
    outb(PIT_COMMAND, 0x00);            /* counter latch, channel 0 */
    uint8_t lo = inb(PIT_CHANNEL0);
    uint8_t hi = inb(PIT_CHANNEL0);
    uint16_t count = (uint16_t)(lo | ((uint16_t)hi << 8));
    uint64_t down = count <= timer_divisor ? (uint64_t)(timer_divisor - count) : 0;
    /* mode 3 steps the counter by two, so one PIT clock is half a step.
     * The counter sweeps the full range twice per IRQ period (the output
     * toggles on every terminal count, IRQ0 only on every other one), so a
     * sweep seen within the same tick can belong to the second half: when
     * the candidate is behind the previous reading the half is added. */
    uint64_t clk = down / 2;
    uint64_t partial = clk * 1000000ULL / PIT_HZ;
    uint64_t ticks = wc_timer_ticks;
    uint64_t us = ticks * timer_tick_us + partial;
    if (us < timer_last_us && ticks == timer_last_tick)
        us += timer_tick_us / 2;
    if (us < timer_last_us)
        us = timer_last_us;             /* monotonic, never backwards */
    timer_last_us = us;
    timer_last_tick = ticks;
    return us;
}

uint64_t timer_ms(void)
{
    return timer_us() / 1000ULL;
}
