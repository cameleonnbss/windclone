#include "wcabi.h"

static inline long wc_sys1(long nr, long a)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "D"(a)
                     : "rcx", "r11", "memory");
    return r;
}
static inline long wc_sys2(long nr, long a, long b)
{
    long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(nr), "D"(a), "S"(b)
                     : "rcx", "r11", "memory");
    return r;
}

void *dlopen(const char *path, int flags)
{
    (void)flags;
    long h = wc_sys1(SYS_DLOPEN, (long)path);
    return h > 0 ? (void *)(long)h : 0;
}

void *dlsym(void *handle, const char *name)
{
    long a = wc_sys2(SYS_DLSYM, (long)handle, (long)name);
    return a > 0 ? (void *)a : 0;
}

int dlclose(void *handle)
{
    long r = wc_sys1(SYS_DLCLOSE, (long)handle);
    return r == 0 ? 0 : -1;
}
/* WindClone — tiny shared library loaded by the kernel at startup.
 * Compiled -fPIC; exports data, PLT functions and a global-dynamic TLS value.
 * SPDX-License-Identifier: MIT */
int libwc_data = 40;
__thread int libwc_tls = 3;

int libwc_add(int a, int b)
{
    return a + b;
}

int libwc_tls_get(void)
{
    return libwc_tls;
}

int libwc_tls_set(int v)
{
    libwc_tls = v;
    return libwc_tls;
}
