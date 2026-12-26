/* WindClone — threads noyau cooperatifs, attentes, mutex, auto-test.
 * SPDX-License-Identifier: MIT
 */
#include "thread.h"
#include "lock.h"
#include "list.h"
#include "rbtree.h"
#include "runqueue.h"
#include "ipc.h"
#include "serial.h"
#include "string.h"
#include "kassert.h"

extern void thread_ctx_switch(uint64_t *old_rsp, uint64_t new_rsp);

#define THREAD_STACK_SIZE 16384

static struct wc_thread threads[THREAD_MAX];
static uint8_t thread_stacks[THREAD_MAX][THREAD_STACK_SIZE]
    __attribute__((aligned(16)));
static LIST_HEAD(ready_list);
static int current_id;
static int next_id = 1;
static int done_count;
static uint64_t sched_rsp;

static void thread_trampoline(void);

void thread_init(void)
{
    memset(threads, 0, sizeof threads);
    list_init(&ready_list);
    current_id = 0;
    next_id = 1;
    done_count = 0;
}

int thread_create(const char *name, void (*fn)(void *), void *arg)
{
    int slot = -1;
    for (int i = 0; i < THREAD_MAX; i++) {
        if (threads[i].state == THREAD_UNUSED || threads[i].state == THREAD_DONE) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    struct wc_thread *t = &threads[slot];
    memset(t, 0, sizeof *t);
    t->id = next_id++;
    t->state = THREAD_READY;
    t->name = name;
    t->fn = fn;
    t->arg = arg;
    uintptr_t top = ((uintptr_t)thread_stacks[slot] +
                     THREAD_STACK_SIZE) & ~(uintptr_t)15;
    uint64_t *sp = (uint64_t *)(top - 64);
    for (int i = 0; i < 6; i++)
        sp[i] = 0;
    sp[6] = (uint64_t)(uintptr_t)thread_trampoline;
    t->rsp = (uint64_t)(uintptr_t)sp;
    t->stack_top = top;
    list_add_tail(&t->link, &ready_list);
    return t->id;
}

int thread_current_id(void) { return current_id; }
int thread_done_count(void) { return done_count; }

static struct wc_thread *thread_by_id(int id)
{
    for (int i = 0; i < THREAD_MAX; i++)
        if (threads[i].state != THREAD_UNUSED && threads[i].id == id)
            return &threads[i];
    return NULL;
}

static void thread_trampoline(void)
{
    struct wc_thread *t = thread_by_id(current_id);
    if (t != NULL) {
        int rc = 0;
        if (t->fn != NULL)
            t->fn(t->arg);
        t->exit_code = rc;
        t->state = THREAD_DONE;
        done_count++;
        current_id = 0;
        thread_ctx_switch(&t->rsp, sched_rsp);
    }
    for (;;)
        __asm__ volatile("hlt");
}

void thread_yield(void)
{
    if (current_id == 0)
        return;
    struct wc_thread *t = thread_by_id(current_id);
    if (t == NULL)
        return;
    t->state = THREAD_READY;
    list_add_tail(&t->link, &ready_list);
    current_id = 0;
    thread_ctx_switch(&t->rsp, sched_rsp);
}

void thread_block(void)
{
    if (current_id == 0)
        return;
    struct wc_thread *t = thread_by_id(current_id);
    if (t == NULL)
        return;
    t->state = THREAD_WAITING;
    current_id = 0;
    thread_ctx_switch(&t->rsp, sched_rsp);
}

void thread_wake(int id)
{
    struct wc_thread *t = thread_by_id(id);
    if (t == NULL || t->state != THREAD_WAITING)
        return;
    t->state = THREAD_READY;
    list_add_tail(&t->link, &ready_list);
}

void thread_run_all(void)
{
    while (!list_empty(&ready_list)) {
        struct wc_thread *t = list_first_entry(&ready_list, struct wc_thread, link);
        list_del(&t->link);
        t->state = THREAD_RUNNING;
        current_id = t->id;
        thread_ctx_switch(&sched_rsp, t->rsp);
        current_id = 0;
    }
}

int thread_join(int id)
{
    struct wc_thread *t = thread_by_id(id);
    if (t == NULL)
        return -1;
    thread_run_all();
    return t->state == THREAD_DONE ? t->exit_code : -1;
}

/* --- fichiers d'attente ------------------------------------------------ */

#define WAIT_ENTRY_POOL 32
static struct wait_entry wait_pool[WAIT_ENTRY_POOL];
static int wait_pool_used[WAIT_ENTRY_POOL];

void wait_queue_init(struct wait_queue *wq)
{
    list_init(&wq->head);
}

struct wait_entry *wait_queue_add(struct wait_queue *wq, int id)
{
    for (int i = 0; i < WAIT_ENTRY_POOL; i++) {
        if (wait_pool_used[i])
            continue;
        wait_pool_used[i] = 1;
        wait_pool[i].id = id;
        list_init(&wait_pool[i].link);
        list_add_tail(&wait_pool[i].link, &wq->head);
        return &wait_pool[i];
    }
    return NULL;
}

void wait_queue_remove(struct wait_queue *wq, struct wait_entry *e)
{
    (void)wq;
    if (e == NULL)
        return;
    list_del(&e->link);
    for (int i = 0; i < WAIT_ENTRY_POOL; i++)
        if (&wait_pool[i] == e)
            wait_pool_used[i] = 0;
}

int wait_queue_wake_one(struct wait_queue *wq)
{
    if (list_empty(&wq->head))
        return -1;
    struct wait_entry *e = list_first_entry(&wq->head, struct wait_entry, link);
    int id = e->id;
    wait_queue_remove(wq, e);
    thread_wake(id);
    return id;
}

int wait_queue_wake_all(struct wait_queue *wq)
{
    int n = 0;
    while (!list_empty(&wq->head)) {
        if (wait_queue_wake_one(wq) > 0)
            n++;
    }
    return n;
}

/* --- mutex ------------------------------------------------------------- */

void mutex_lock(struct mutex *m)
{
    while (__atomic_test_and_set(&m->locked, __ATOMIC_ACQUIRE)) {
        m->waiters++;
        thread_yield();
        m->waiters--;
    }
    m->owner = current_id;
}

int mutex_trylock(struct mutex *m)
{
    if (__atomic_test_and_set(&m->locked, __ATOMIC_ACQUIRE))
        return 0;
    m->owner = current_id;
    return 1;
}

void mutex_unlock(struct mutex *m)
{
    m->owner = 0;
    __atomic_clear(&m->locked, __ATOMIC_RELEASE);
}

/* --- auto-test threads + listes + attente + IPC ------------------------ */

static int counter_a, counter_b;
static struct mutex test_mutex;
static struct wait_queue test_wq;
static int wq_woken;

static void worker_yield(void *arg)
{
    int *c = (int *)arg;
    for (int i = 0; i < 4; i++) {
        mutex_lock(&test_mutex);
        (*c)++;
        mutex_unlock(&test_mutex);
        thread_yield();
    }
}

static void waiter_fn(void *arg)
{
    (void)arg;
    struct wait_entry *e = wait_queue_add(&test_wq, thread_current_id());
    (void)e;
    thread_block();
    wq_woken = 1;
}

static void waker_fn(void *arg)
{
    (void)arg;
    thread_yield();
    wait_queue_wake_one(&test_wq);
}

/* Petits tests d'arbre rouge-noir et de liste intrusive. */
static void rbtree_list_selftest(void)
{
    static struct rq_node nodes[16];
    struct runqueue rq;
    rq_init(&rq);
    static const uint64_t vt[8] = { 50, 20, 20, 10, 30, 10, 40, 10 };
    for (int i = 0; i < 8; i++)
        rq_insert(&rq, &nodes[i], i, vt[i], (uint64_t)i);
    int expect[8];
    for (int k = 0; k < 8; k++) {
        struct rq_node *m = rq_min(&rq);
        if (m == NULL)
            kassert(0);
        expect[k] = m->pid;
        rq_remove(&rq, m);
    }
    kassert(expect[0] == 3);
    kassert(expect[1] == 5);
    kassert(expect[2] == 7);
    kassert(rq_min(&rq) == NULL);

    LIST_HEAD(h);
    struct test_el { struct list_head link; int v; };
    static struct test_el els[3];
    for (int i = 0; i < 3; i++) {
        els[i].v = i;
        list_add_tail(&els[i].link, &h);
    }
    int sum = 0, n = 0;
    struct test_el *pos;
    list_for_each_entry(pos, &h, link) {
        sum += pos->v;
        n++;
    }
    kassert(n == 3 && sum == 3);
    list_del(&els[1].link);
    kassert(h.next == &els[0].link && h.next->next == &els[2].link &&
            h.next->next->next == &h);
}

static void ipc_threads_selftest(void)
{
    thread_init();
    wait_queue_init(&test_wq);
    mutex_init(&test_mutex);
    counter_a = counter_b = 0;
    wq_woken = 0;

    int ta = thread_create("ya", worker_yield, &counter_a);
    int tb = thread_create("yb", worker_yield, &counter_b);
    thread_run_all();
    (void)thread_join(ta);
    (void)thread_join(tb);
    kassert(counter_a == 4 && counter_b == 4);
    kassert(thread_done_count() == 2);

    int tw = thread_create("waiter", waiter_fn, NULL);
    int tk = thread_create("waker", waker_fn, NULL);
    thread_run_all();
    (void)thread_join(tw);
    (void)thread_join(tk);
    kassert(wq_woken == 1);

    rbtree_list_selftest();
    serial_write("threads: listes, rbtree, mutex et wait queue ok\n");
    ipc_selftest();
}

void thread_selftest(void)
{
    serial_write("threads: selftest (threads noyau cooperatifs, listes, "
                 "rbtree, mutex, attente, IPC)\n");
    ipc_threads_selftest();
    thread_init();
    serial_write("threads: selftest ok\n");
}
