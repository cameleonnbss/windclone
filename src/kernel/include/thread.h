/* WindClone — threads noyau cooperatifs et primitives d'attente.
 *
 * Chaque thread a sa pile statique, un contexte sauvegarde par
 * thread_ctx_switch (arch/x86/context_asm.asm) et un etat READY/RUNNING/
 * WAITING/DONE. Le passage d'un thread a l'autre est cooperatif
 * (thread_yield, thread_block, thread_wake) ; les processus ring 3 restent
 * geres par proc.c. Les listes d'attente (wait_queue) utilisent les listes
 * circulaires intrusives de include/list.h.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_THREAD_H
#define WINDCLONE_THREAD_H

#include <stdint.h>
#include "list.h"

#define THREAD_MAX 12

enum thread_state {
    THREAD_UNUSED = 0,
    THREAD_READY,
    THREAD_RUNNING,
    THREAD_WAITING,
    THREAD_DONE
};

struct wc_thread {
    struct list_head link;      /* maillon dans la liste prete */
    int      id;
    int      state;
    const char *name;
    void   (*fn)(void *);
    void    *arg;
    uint64_t rsp;
    uint64_t stack_top;
    int      exit_code;
};

void thread_init(void);
int  thread_create(const char *name, void (*fn)(void *), void *arg);
void thread_yield(void);
void thread_block(void);
void thread_wake(int id);
int  thread_join(int id);       /* execute les threads prets jusqu'a la fin */
void thread_run_all(void);
int  thread_current_id(void);
int  thread_done_count(void);

/* Files d'attente (wait queues) sur identifiants de threads. */
struct wait_queue {
    struct list_head head;
};

struct wait_entry {
    struct list_head link;
    int id;
};

void wait_queue_init(struct wait_queue *wq);
struct wait_entry *wait_queue_add(struct wait_queue *wq, int id);
void wait_queue_remove(struct wait_queue *wq, struct wait_entry *e);
int  wait_queue_wake_one(struct wait_queue *wq);
int  wait_queue_wake_all(struct wait_queue *wq);

/* Auto-test : threads, listes, mutex, attente et IPC. */
void thread_selftest(void);

#endif
