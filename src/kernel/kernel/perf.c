/* WindClone — kernel performance counters and boot timing.
 *
 * The numbers here are measured on the guest CPU with RDTSC and calibrated
 * against the PIT, so they are independent of how fast the host runs QEMU.
 * Every milestone is a timestamp taken where the work actually happens; the
 * shell `perf` command and the automatic summary print the same fields the
 * tests read.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include <stddef.h>

#include "perf.h"
#include "serial.h"
#include "timer.h"
#include "kmalloc.h"
#include "proc.h"
#include "pmm.h"
#include "gfx.h"
#include "desktop.h"
#include "shell.h"
#include "io.h"
#include "vfs.h"
#include "disk.h"

static uint64_t boot_tsc;
static uint64_t tsc_per_ms;
static int calibrated;

static const char *mark_name[PERF_MAX_MARKS];
static uint64_t mark_tsc[PERF_MAX_MARKS];
static int mark_count;
static uint64_t calib_span;
static uint64_t calib_end_tsc;

static uint64_t syscall_count;
static uint64_t ctx_count;
static uint64_t ctx_tsc_total;
static uint64_t ctx_tsc_max;
static uint64_t frame_count;
static uint64_t frame_tsc_total;
static uint64_t frame_tsc_max;

static uint64_t bench_text_tsc[2];
static uint64_t bench_flip_tsc;

uint64_t perf_rdtsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

uint64_t perf_tsc_per_ms(void)
{
    return tsc_per_ms;
}

void perf_start(void)
{
    boot_tsc = perf_rdtsc();
}

void perf_mark(const char *name)
{
    if (mark_count >= PERF_MAX_MARKS)
        return;
    mark_name[mark_count] = name;
    mark_tsc[mark_count] = perf_rdtsc();
    mark_count++;
}

static void put_ms(const char *label, uint64_t tsc)
{
    uint64_t ms = tsc_per_ms ? (tsc * 1000ULL) / (tsc_per_ms * 1000ULL) : 0;
    uint64_t rem = tsc_per_ms ? ((tsc * 1000ULL) % (tsc_per_ms * 1000ULL)) / tsc_per_ms : 0;
    serial_write(label);
    serial_write_dec(ms);
    serial_write(".");
    if (rem < 100)
        serial_write("0");
    if (rem < 10)
        serial_write("0");
    serial_write_dec(rem);
    serial_write(" ms");
}

void perf_calibrate(void)
{
    uint64_t t0 = timer_ticks();
    uint64_t s0 = perf_rdtsc();
    /* Five PIT ticks at 100 Hz = 50 ms. Short enough not to matter at boot,
     * long enough that one tick of rounding is 2%. */
    while (timer_ticks() < t0 + 5)
        hlt();
    uint64_t s1 = perf_rdtsc();
    uint64_t elapsed = timer_ticks() - t0;
    if (elapsed == 0)
        elapsed = 5;
    tsc_per_ms = (s1 - s0) / (elapsed * 10ULL);
    if (tsc_per_ms == 0)
        tsc_per_ms = 1;
    calib_span = s1 - s0;
    calib_end_tsc = s1;
    calibrated = 1;
    serial_write("perf: tsc ");
    serial_write_dec(tsc_per_ms / 1000ULL);
    serial_write(" kHz/1000 calibrated over ");
    serial_write_dec(elapsed * 10ULL);
    serial_write(" ms\n");
}

void perf_report_boot(void)
{
    if (!calibrated)
        return;
    uint64_t prev = boot_tsc;
    for (int i = 0; i < mark_count; i++) {
        uint64_t adj = (mark_tsc[i] > calib_end_tsc) ? calib_span : 0;
        uint64_t prev_adj = (prev > calib_end_tsc) ? calib_span : 0;
        serial_write("perf: boot ");
        serial_write(mark_name[i]);
        serial_write(" ");
        put_ms("", mark_tsc[i] - boot_tsc - adj);
        serial_write(" (+");
        put_ms("", (mark_tsc[i] - prev) - (adj - prev_adj));
        serial_write(")\n");
        prev = mark_tsc[i];
    }
    uint64_t now = perf_rdtsc();
    if (now > calib_end_tsc)
        now -= calib_span;
    serial_write("perf: boot total ");
    put_ms("", now - boot_tsc);
    serial_write("\n");
}

void perf_count_syscall(void)
{
    syscall_count++;
}

void perf_count_ctx(uint64_t cycles)
{
    ctx_count++;
    ctx_tsc_total += cycles;
    if (cycles > ctx_tsc_max)
        ctx_tsc_max = cycles;
}

void perf_count_frame(uint64_t ns)
{
    (void)ns;
}

void perf_note_frame(uint64_t cycles)
{
    frame_count++;
    frame_tsc_total += cycles;
    if (cycles > frame_tsc_max)
        frame_tsc_max = cycles;
}

void perf_bench(void)
{
    if (!gfx_has_backbuffer())
        return;
    static const char sample[] =
        "WindClone performance benchmark 0123456789 abcdefghijklmnopqrstuvwxyz";
    /* Text: render the same caption 400 times. This is the path every window
     * title, menu row and Explorer label goes through. */
    uint64_t t0 = perf_rdtsc();
    for (int i = 0; i < 400; i++)
        gfx_text_ui(20, 20, sample, 0x202020);
    uint64_t t1 = perf_rdtsc();
    bench_text_tsc[0] = t1 - t0;

    t0 = perf_rdtsc();
    for (int i = 0; i < 400; i++)
        gfx_text8(20, 40, sample, 0x202020);
    t1 = perf_rdtsc();
    bench_text_tsc[1] = t1 - t0;

    t0 = perf_rdtsc();
    for (int i = 0; i < 8; i++)
        gfx_flip_rect(0, 0, 320, 200);
    t1 = perf_rdtsc();
    bench_flip_tsc = t1 - t0;
}

static uint64_t perf_bench_disk_write(void)
{
    static uint8_t buf[4096];
    for (int i = 0; i < (int)sizeof buf; i++)
        buf[i] = (uint8_t)(i * 37 + 11);
    int fd = (int)vfs_open_flags("/perfbench.tmp",
                                 WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC);
    if (fd < 0)
        return 0;
    uint64_t t0 = perf_rdtsc();
    int ok = 1;
    for (int i = 0; i < 64; i++) {
        if (vfs_write(fd, buf, sizeof buf) != (int64_t)sizeof buf) {
            ok = 0;
            break;
        }
    }
    if (vfs_close(fd) != 0)
        ok = 0;
    disk_save();
    uint64_t t1 = perf_rdtsc();
    (void)vfs_remove("/perfbench.tmp");
    disk_save();
    return ok ? t1 - t0 : 0;
}

void perf_run_bench(void)
{
    if (!calibrated) return;
    uint64_t render = desktop_perf_render(3);
    uint64_t open = desktop_perf_open(5);
    uint64_t sw = desktop_perf_switch(10);
    uint64_t disk = perf_bench_disk_write();
    serial_write("perf: bench vm desktop=3 reps ");
    put_ms("", render);
    serial_write(" open=5 reps ");
    put_ms("", open);
    serial_write(" switch=10 reps ");
    put_ms("", sw);
    serial_write(" disk=262144 bytes ");
    put_ms("", disk);
    serial_write("\n");
}

void perf_report(void)
{
    struct heap_stats hs;
    heap_get_stats(&hs);
    serial_write("perf: syscalls=");
    serial_write_dec(syscall_count);
    serial_write(" heap_live=");
    serial_write_dec(hs.live_bytes);
    serial_write(" heap_peak=");
    serial_write_dec(hs.peak_bytes);
    serial_write(" heap_mapped=");
    serial_write_dec(hs.mapped);
    serial_write(" heap_used=");
    serial_write_dec(hs.used);
    serial_write(" heap_allocs=");
    serial_write_dec(hs.alloc_calls);
    serial_write(" heap_frees=");
    serial_write_dec(hs.free_calls);
    serial_write(" heap_blocks=");
    serial_write_dec(hs.blocks);
    uint64_t ctx_avg = ctx_count ? ctx_tsc_total / ctx_count : 0;
    uint64_t ctx_avg_us = 0, ctx_max_us = 0;
    if (tsc_per_ms) {
        ctx_avg_us = ctx_avg * 1000ULL / tsc_per_ms;
        ctx_max_us = ctx_tsc_max * 1000ULL / tsc_per_ms;
    }
    serial_write(" ctx=");
    serial_write_dec(ctx_count);
    serial_write(" ctx_avg=");
    serial_write_dec(ctx_avg);
    serial_write(" cycles ctx_max=");
    serial_write_dec(ctx_tsc_max);
    serial_write(" ctx_avg_us=");
    serial_write_dec(ctx_avg_us);
    serial_write(" ctx_max_us=");
    serial_write_dec(ctx_max_us);
    serial_write("\n");

    uint64_t wake_count = 0, wake_avg_cycles = 0, wake_max_cycles = 0;
    proc_wake_stats(&wake_count, &wake_avg_cycles, &wake_max_cycles);
    uint64_t wake_avg_us = 0, wake_max_us = 0;
    if (tsc_per_ms) {
        wake_avg_us = wake_avg_cycles * 1000ULL / tsc_per_ms;
        wake_max_us = wake_max_cycles * 1000ULL / tsc_per_ms;
    }
    serial_write("perf: sched wake_count=");
    serial_write_dec(wake_count);
    serial_write(" wake_avg_cycles=");
    serial_write_dec(wake_avg_cycles);
    serial_write(" wake_max_cycles=");
    serial_write_dec(wake_max_cycles);
    serial_write(" wake_avg_us=");
    serial_write_dec(wake_avg_us);
    serial_write(" wake_max_us=");
    serial_write_dec(wake_max_us);
    serial_write("\n");

    uint64_t free_frames = pmm_free_frames();
    serial_write("perf: pmm_free=");
    serial_write_dec(free_frames);
    serial_write(" procs=");
    serial_write_dec((uint64_t)proc_live_count());
    serial_write(" frames=");
    serial_write_dec(frame_count);
    if (tsc_per_ms) {
        serial_write(" frame_avg=");
        uint64_t avg = frame_count ? (frame_tsc_total / frame_count) / tsc_per_ms : 0;
        serial_write_dec(avg);
        serial_write(" ms frame_max=");
        serial_write_dec(frame_tsc_max / tsc_per_ms);
        serial_write(" ms");
    }
    serial_write("\n");

    /* Free-memory counter readable from the diagnostic `perf` command and the
     * boot log: KiB free right now, total managed KiB and the low-water mark
     * reached since pmm_init (the lowest free count under load). */
    serial_write("perf: memfree free_kb=");
    serial_write_dec(pmm_free_bytes() / 1024);
    serial_write(" total_kb=");
    serial_write_dec(pmm_total_bytes() / 1024);
    serial_write(" min_free_kb=");
    serial_write_dec(pmm_min_free_bytes() / 1024);
    serial_write("\n");

    if (tsc_per_ms) {
        /* RDTSC cycles per ms is TSC frequency in kHz * 1000 / 1000... the
         * value calibrated above is ticks per millisecond; report the bench
         * in milliseconds with two decimals by printing tenths. */
        serial_write("perf: bench text_ui=400 reps ");
        serial_write_dec((bench_text_tsc[0] / tsc_per_ms));
        serial_write(" ms text8=400 reps ");
        serial_write_dec((bench_text_tsc[1] / tsc_per_ms));
        serial_write(" ms flip=8x320x200 ");
        serial_write_dec((bench_flip_tsc / tsc_per_ms));
        serial_write(" ms\n");
    }
}
