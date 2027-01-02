/* WindClone — spinlocks SMP (0.1.910).
 *
 * Un verrou test-and-set atomique (xchg) et une tentative cmpxchg. Chaque
 * prise coupe les interruptions locales (cli) et rend l'ancien etat IF (pushfq/
 * popfq), donc un gestionnaire d'interruption sur le meme coeur ne peut pas
 * reprendre un code qui tient deja le verrou. Le coeur qui attend tourne avec
 * pause. SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_SPINLOCK_H
#define WINDCLONE_SPINLOCK_H

#include <stdint.h>

typedef struct {
    volatile uint32_t locked;
} spinlock_t;

#define SPINLOCK_INIT { 0 }

static inline uint64_t irq_save(void)
{
    uint64_t flags;
    __asm__ volatile("pushfq; popq %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags)
{
    __asm__ volatile("pushq %0; popfq" : : "r"(flags) : "memory");
}

static inline void cpu_relax(void)
{
    __asm__ volatile("pause" : : : "memory");
}

/* Atomic xchg: sets the lock byte and returns its old value. */
static inline uint32_t spin_xchg(volatile uint32_t *p, uint32_t v)
{
    uint32_t old;
    __asm__ volatile("xchgl %0, %1"
                     : "=r"(old), "+m"(*p) : "0"(v) : "memory");
    return old;
}

/* Atomic cmpxchg: 1 when the lock went from 0 to 1. */
static inline int spin_trylock_raw(volatile uint32_t *p)
{
    uint32_t expected = 0;
    __asm__ volatile("lock cmpxchgl %2, %1"
                     : "+a"(expected), "+m"(*p)
                     : "r"(1u)
                     : "cc", "memory");
    return expected == 0;
}

static inline void spin_lock_raw(spinlock_t *l)
{
    while (spin_xchg(&l->locked, 1u) != 0) {
        while (__atomic_load_n(&l->locked, __ATOMIC_RELAXED) != 0)
            cpu_relax();
    }
    __asm__ volatile("" : : : "memory");
}

static inline void spin_unlock_raw(spinlock_t *l)
{
    __atomic_store_n(&l->locked, 0u, __ATOMIC_RELEASE);
}

static inline void spin_lock_irqsave(spinlock_t *l, uint64_t *flags)
{
    *flags = irq_save();
    spin_lock_raw(l);
}

static inline void spin_unlock_irqrestore(spinlock_t *l, uint64_t flags)
{
    spin_unlock_raw(l);
    irq_restore(flags);
}

#endif
