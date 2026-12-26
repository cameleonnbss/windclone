/* WindClone — verrous noyau.
 *
 * spinlock_t : verrou tournant sur un entier atomique, avec sauvegarde des
 * interruptions (cli/popf) pour les sections critiques courtes.
 * mutex_t : verrou a sommeil pour les sections longues ; il s'appuie sur les
 * attentes cooperatives de kernel/thread.c quand elles sont actives.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_LOCK_H
#define WINDCLONE_LOCK_H

#include <stdint.h>

struct spinlock {
    volatile int locked;
};

static inline void spin_init(struct spinlock *l) { l->locked = 0; }

static inline uint64_t irq_save(void)
{
    uint64_t f;
    __asm__ volatile("pushfq; pop %0; cli" : "=r"(f) : : "memory");
    return f;
}

static inline void irq_restore(uint64_t f)
{
    __asm__ volatile("push %0; popfq" : : "r"(f) : "memory", "cc");
}

static inline void spin_lock(struct spinlock *l)
{
    while (__atomic_test_and_set(&l->locked, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause");
}

static inline void spin_unlock(struct spinlock *l)
{
    __atomic_clear(&l->locked, __ATOMIC_RELEASE);
}

static inline uint64_t spin_lock_irq(struct spinlock *l)
{
    uint64_t f = irq_save();
    spin_lock(l);
    return f;
}

static inline void spin_unlock_irq(struct spinlock *l, uint64_t f)
{
    spin_unlock(l);
    irq_restore(f);
}

struct mutex {
    volatile int locked;
    int owner;              /* identifiant du detenteur, 0 = libre */
    int waiters;
};

static inline void mutex_init(struct mutex *m)
{
    m->locked = 0;
    m->owner = 0;
    m->waiters = 0;
}

void mutex_lock(struct mutex *m);
void mutex_unlock(struct mutex *m);
int  mutex_trylock(struct mutex *m);

#endif
