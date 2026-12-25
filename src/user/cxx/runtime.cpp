/* WindClone — freestanding C++ runtime (the small part of libstdc++ a user
 * program needs here: storage, exception plumbing, terminate).
 *
 * Why this exists: g++ with -fexceptions emits calls into the Itanium C++ ABI
 * (__cxa_throw, __cxa_begin_catch, __gxx_personality_v0, ...). The compiler
 * support library shipped with gcc (libsupc++.a + libgcc_eh.a) implements
 * those, but assumes a hosted C library and a dynamic loader. WindClone
 * programs are -nostdlib ELFs running ring 3 against int 0x80, so this file
 * supplies the handful of symbols libsupc++ expects:
 *
 *   - a static arena backing operator new/delete and exception objects,
 *   - __cxa_get_globals() (single-threaded program: one global is enough),
 *   - abort()/__stack_chk_fail()/__cxa_pure_virtual() -> a clean refusal,
 *   - _dl_find_object() returning -1 so the unwinder uses the frames that
 *     __register_frame() registered, not glibc's loader,
 *   - the string/memory primitives libgcc_eh itself calls.
 *
 * The unwinder objects in Ubuntu's libgcc_eh.a contain SSE instructions; the
 * kernel enables SSE for ring 3 and saves it per process, so raising and
 * catching a C++ exception is safe there (the kernel itself stays scalar).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stddef.h>
#include <stdint.h>

#include "wcuser.h"
#include "cxx/runtime.hpp"

namespace {

constexpr size_t kPoolSize = 96 * 1024;
constexpr size_t kHeaderSize = 32;
constexpr size_t kAlign = 16;

struct alignas(kAlign) Block {
    size_t size;      /* payload bytes, 16-byte aligned */
    Block *next;
    size_t used;
    size_t pad;
};

alignas(16) unsigned char g_pool[kPoolSize];
Block *g_free;
bool g_ready;
constexpr size_t kMagic = 0x57435858UL;   /* "WCXX" */

size_t rt_strlen(const char *s)
{
    size_t n = 0;
    while (s[n] != '\0')
        n++;
    return n;
}

void rt_put(const char *s)
{
    wc_write(STDOUT_FILENO, s, rt_strlen(s));
}

void rt_terminate(const char *why)
{
    rt_put("[cxx] terminate: ");
    rt_put(why);
    rt_put("\n");
    wc_exit(70);
}

void pool_init()
{
    if (g_ready)
        return;
    g_ready = true;
    g_free = reinterpret_cast<Block *>(g_pool);
    g_free->size = kPoolSize - kHeaderSize;
    g_free->next = nullptr;
    g_free->used = 0;
    g_free->pad = kMagic;
}

void *pool_alloc(size_t bytes)
{
    pool_init();
    if (bytes == 0)
        bytes = 1;
    if (bytes > kPoolSize)
        return nullptr;
    bytes = (bytes + kAlign - 1) & ~(kAlign - 1);

    for (Block *b = g_free; b != nullptr; b = b->next) {
        if (b->used || b->size < bytes)
            continue;
        if (b->size >= bytes + kHeaderSize + kAlign) {
            Block *tail = reinterpret_cast<Block *>(
                reinterpret_cast<unsigned char *>(b) + kHeaderSize + bytes);
            tail->size = b->size - bytes - kHeaderSize;
            tail->next = b->next;
            tail->used = 0;
            tail->pad = kMagic;
            b->next = tail;
            b->size = bytes;
        }
        b->used = 1;
        return reinterpret_cast<unsigned char *>(b) + kHeaderSize;
    }
    return nullptr;
}

void pool_free(void *ptr)
{
    if (ptr == nullptr)
        return;
    Block *b = reinterpret_cast<Block *>(
        reinterpret_cast<unsigned char *>(ptr) - kHeaderSize);
    if (b->pad != kMagic) {
        /* A foreign pointer is a program bug; say so instead of corrupting
         * the arena silently. */
        rt_terminate("foreign delete");
    }
    if (!b->used)
        rt_terminate("double delete");
    b->used = 0;
    /* Forward coalesce adjacent free blocks so a loop that allocates and
     * deletes repeatedly does not leak the arena. */
    Block *walk = g_free;
    while (walk != nullptr && walk->next != nullptr) {
        if (!walk->used && !walk->next->used &&
            reinterpret_cast<unsigned char *>(walk) + kHeaderSize + walk->size ==
                reinterpret_cast<unsigned char *>(walk->next)) {
            walk->size += kHeaderSize + walk->next->size;
            walk->next = walk->next->next;
            continue;
        }
        walk = walk->next;
    }
}

} // namespace

/* --- C++ ABI hooks ---------------------------------------------------- */

struct CxaEhGlobals {
    void *caught;
    unsigned int uncaught;
};

static CxaEhGlobals g_eh;

extern "C" {

CxaEhGlobals *__cxa_get_globals(void) { return &g_eh; }
CxaEhGlobals *__cxa_get_globals_fast(void) { return &g_eh; }

/* libsupc++ reserves a 0x80-byte __cxa_exception header right before the
 * thrown object and computes it as `ptr - 0x80` in __cxa_throw and
 * __cxa_begin_catch (see eh_alloc.cc / eh_throw.cc). The header must be
 * zeroed; the object starts after it. */
constexpr size_t kCxaHeader = 0x80;

void *__cxa_allocate_exception(size_t bytes)
{
    unsigned char *p = static_cast<unsigned char *>(
        pool_alloc(bytes + kCxaHeader));
    if (p == nullptr)
        rt_terminate("exception pool exhausted");
    for (size_t i = 0; i < kCxaHeader; i++)
        p[i] = 0;
    return p + kCxaHeader;
}

void __cxa_free_exception(void *p)
{
    if (p != nullptr)
        pool_free(static_cast<unsigned char *>(p) - kCxaHeader);
}

void *__cxa_allocate_dependent_exception(size_t bytes)
{
    return __cxa_allocate_exception(bytes);
}

void __cxa_free_dependent_exception(void *p) { __cxa_free_exception(p); }

void abort(void)
{
    rt_terminate("abort");
    for (;;)
        ;
}

void __stack_chk_fail(void)
{
    rt_terminate("stack canary");
    for (;;)
        ;
}

void __cxa_pure_virtual(void)
{
    rt_terminate("pure virtual call");
    for (;;)
        ;
}

void __cxa_deleted_virtual(void)
{
    rt_terminate("deleted virtual call");
    for (;;)
        ;
}

int __cxa_atexit(void (*fn)(void *), void *arg, void *dso)
{
    (void)fn;
    (void)arg;
    (void)dso;
    return 0;
}

void *__dso_handle;

/* The unwinder calls this first on glibc builds; -1 makes it fall back to the
 * FDE list __register_frame() populated from the ELF's .eh_frame. */
int _dl_find_object(void *address, void *result)
{
    (void)address;
    (void)result;
    return -1;
}

/* libgcc_eh.a's dw2 unwinder and libsupc++'s type_info code call these. */
size_t strlen(const char *s) { return rt_strlen(s); }
int strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return static_cast<int>(static_cast<unsigned char>(*a)) -
           static_cast<int>(static_cast<unsigned char>(*b));
}
void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = static_cast<unsigned char *>(dst);
    const unsigned char *s = static_cast<const unsigned char *>(src);
    while (n-- > 0)
        *d++ = *s++;
    return dst;
}
void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = static_cast<unsigned char *>(dst);
    const unsigned char *s = static_cast<const unsigned char *>(src);
    if (d < s) {
        while (n-- > 0)
            *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n-- > 0)
            *--d = *--s;
    }
    return dst;
}
void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = static_cast<unsigned char *>(dst);
    while (n-- > 0)
        *d++ = static_cast<unsigned char>(c);
    return dst;
}

/* libgcc_eh.a exposes __register_frame; this is the symbol it consumes. */
extern char __EH_FRAME_BEGIN__[];
void __register_frame(void *begin);

/* The frame-registration btree in libgcc_eh mallocs its nodes; WindClone's
 * runtime backs them with the same static arena as operator new. */
void *malloc(size_t bytes) { return pool_alloc(bytes); }
void free(void *ptr) { pool_free(ptr); }

} // extern "C"

void wcxx::init()
{
    __register_frame(__EH_FRAME_BEGIN__);
}

/* --- operator new / delete -------------------------------------------- */

void *operator new(size_t bytes)
{
    void *p = pool_alloc(bytes);
    if (p == nullptr)
        rt_terminate("out of memory");
    return p;
}

void *operator new[](size_t bytes) { return operator new(bytes); }

void operator delete(void *p) noexcept { pool_free(p); }
void operator delete[](void *p) noexcept { pool_free(p); }
void operator delete(void *p, size_t) noexcept { pool_free(p); }
void operator delete[](void *p, size_t) noexcept { pool_free(p); }

/* libsupc++'s default terminate handler is the verbose one from vterminate.o,
 * which drags in stdio. Defining the same mangled symbol here keeps the link
 * freestanding and routes an uncaught exception to one readable line + exit
 * code 70 instead of a fault. */
namespace __gnu_cxx {
void __verbose_terminate_handler()
{
    rt_terminate("uncaught exception");
    for (;;)
        ;
}
} // namespace __gnu_cxx
