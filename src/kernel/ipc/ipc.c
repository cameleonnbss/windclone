/* WindClone — files de messages et semaphores (voir include/ipc.h).
 * SPDX-License-Identifier: MIT
 */
#include "ipc.h"
#include "thread.h"
#include "lock.h"
#include "serial.h"
#include "string.h"

struct ipc_msg {
    int len;
    uint8_t data[IPC_MSG_MAX];
};

struct ipc_mq {
    int used;
    int key;
    struct ipc_msg ring[IPC_MQ_DEPTH];
    int head, tail, count;
    struct wait_queue rq;
};

struct ipc_sem {
    int used;
    int key;
    int value;
    struct wait_queue wq;
};

static struct ipc_mq queues[IPC_MQ_MAX];
static struct ipc_sem sems[IPC_SEM_MAX];

void ipc_init(void)
{
    memset(queues, 0, sizeof queues);
    memset(sems, 0, sizeof sems);
    for (int i = 0; i < IPC_MQ_MAX; i++)
        wait_queue_init(&queues[i].rq);
    for (int i = 0; i < IPC_SEM_MAX; i++)
        wait_queue_init(&sems[i].wq);
}

int ipc_mq_open(int key)
{
    for (int i = 0; i < IPC_MQ_MAX; i++)
        if (queues[i].used && queues[i].key == key)
            return i;
    for (int i = 0; i < IPC_MQ_MAX; i++) {
        if (!queues[i].used) {
            memset(&queues[i], 0, sizeof queues[i]);
            queues[i].used = 1;
            queues[i].key = key;
            wait_queue_init(&queues[i].rq);
            return i;
        }
    }
    return -1;
}

int ipc_mq_send(int q, const void *data, int len)
{
    if (q < 0 || q >= IPC_MQ_MAX || !queues[q].used)
        return -1;
    if (len < 0 || len > IPC_MSG_MAX)
        return -1;
    struct ipc_mq *m = &queues[q];
    if (m->count >= IPC_MQ_DEPTH)
        return -1;
    struct ipc_msg *msg = &m->ring[m->tail];
    msg->len = len;
    if (len > 0)
        memcpy(msg->data, data, (size_t)len);
    m->tail = (m->tail + 1) % IPC_MQ_DEPTH;
    m->count++;
    wait_queue_wake_one(&m->rq);
    return len;
}

int ipc_mq_recv(int q, void *out, int maxlen)
{
    if (q < 0 || q >= IPC_MQ_MAX || !queues[q].used)
        return -1;
    struct ipc_mq *m = &queues[q];
    if (m->count <= 0)
        return 0;
    struct ipc_msg *msg = &m->ring[m->head];
    int n = msg->len;
    if (n > maxlen)
        n = maxlen;
    if (n > 0)
        memcpy(out, msg->data, (size_t)n);
    m->head = (m->head + 1) % IPC_MQ_DEPTH;
    m->count--;
    return n;
}

int ipc_mq_recv_block(int q, void *out, int maxlen)
{
    for (;;) {
        int n = ipc_mq_recv(q, out, maxlen);
        if (n > 0)
            return n;
        if (q < 0 || q >= IPC_MQ_MAX || !queues[q].used)
            return -1;
        if (thread_current_id() == 0)
            return 0;
        struct wait_entry *e = wait_queue_add(&queues[q].rq,
                                              thread_current_id());
        if (e == NULL)
            return -1;
        thread_block();
    }
}

int ipc_mq_count(int q)
{
    if (q < 0 || q >= IPC_MQ_MAX || !queues[q].used)
        return -1;
    return queues[q].count;
}

int ipc_sem_open(int key, int value)
{
    for (int i = 0; i < IPC_SEM_MAX; i++)
        if (sems[i].used && sems[i].key == key)
            return i;
    for (int i = 0; i < IPC_SEM_MAX; i++) {
        if (!sems[i].used) {
            memset(&sems[i], 0, sizeof sems[i]);
            sems[i].used = 1;
            sems[i].key = key;
            sems[i].value = value;
            wait_queue_init(&sems[i].wq);
            return i;
        }
    }
    return -1;
}

int ipc_sem_wait(int sem)
{
    if (sem < 0 || sem >= IPC_SEM_MAX || !sems[sem].used)
        return -1;
    for (;;) {
        if (sems[sem].value > 0) {
            sems[sem].value--;
            return 0;
        }
        if (thread_current_id() == 0)
            return -1;
        struct wait_entry *e = wait_queue_add(&sems[sem].wq,
                                              thread_current_id());
        if (e == NULL)
            return -1;
        thread_block();
    }
}

int ipc_sem_post(int sem)
{
    if (sem < 0 || sem >= IPC_SEM_MAX || !sems[sem].used)
        return -1;
    sems[sem].value++;
    wait_queue_wake_one(&sems[sem].wq);
    return 0;
}

int ipc_sem_value(int sem)
{
    if (sem < 0 || sem >= IPC_SEM_MAX || !sems[sem].used)
        return -1;
    return sems[sem].value;
}

/* Test de l'IPC avec deux threads : le recepteur dort sur la file vide,
 * l'emetteur depose un message et le reveille. */
static int ipc_rx_len;
static char ipc_rx_buf[16];
static int ipc_q;
static int ipc_sem;
static int ipc_got_sem;
static int ipc_sem_waited;

static void ipc_receiver(void *arg)
{
    (void)arg;
    ipc_rx_len = ipc_mq_recv_block(ipc_q, ipc_rx_buf, sizeof ipc_rx_buf);
    ipc_sem_wait(ipc_sem);
    ipc_got_sem = 1;
}

static void ipc_sender(void *arg)
{
    (void)arg;
    thread_yield();                 /* laisse le recepteur se bloquer */
    ipc_mq_send(ipc_q, "hello", 5);
    ipc_sem_post(ipc_sem);          /* reveille le recepteur apres le message */
}

static void ipc_sem_blocker(void *arg)
{
    (void)arg;
    ipc_sem_wait(ipc_sem);
    ipc_sem_waited = 1;
}

static void ipc_sem_poster(void *arg)
{
    (void)arg;
    thread_yield();
    ipc_sem_post(ipc_sem);
}

void ipc_selftest(void)
{
    ipc_init();
    ipc_q = ipc_mq_open(0x1234);
    ipc_sem = ipc_sem_open(0x5678, 0);
    ipc_rx_len = 0;
    ipc_got_sem = 0;
    ipc_sem_waited = 0;
    int t1 = thread_create("ipc-rx", ipc_receiver, NULL);
    int t2 = thread_create("ipc-tx", ipc_sender, NULL);
    thread_run_all();
    (void)thread_join(t1);
    (void)thread_join(t2);
    if (ipc_rx_len != 5 || memcmp(ipc_rx_buf, "hello", 5) != 0 ||
        !ipc_got_sem || ipc_mq_count(ipc_q) != 0) {
        serial_write("ipc: msgqueue FAIL\n");
        return;
    }
    serial_write("ipc: msgqueue ok (blocage et reveil sur file vide)\n");

    /* Semaphore : un thread attend, l'autre poste. */
    int s = ipc_sem_open(0x9999, 0);
    ipc_sem = s;
    ipc_sem_waited = 0;
    int t3 = thread_create("sem-wait", ipc_sem_blocker, NULL);
    int t4 = thread_create("sem-post", ipc_sem_poster, NULL);
    thread_run_all();
    (void)thread_join(t3);
    (void)thread_join(t4);
    if (!ipc_sem_waited || ipc_sem_value(ipc_sem) != 0) {
        serial_write("ipc: semaphore FAIL\n");
        return;
    }
    ipc_sem_post(ipc_sem);
    if (ipc_sem_value(ipc_sem) != 1) {
        serial_write("ipc: semaphore FAIL\n");
        return;
    }
    serial_write("ipc: semaphore ok\n");
}
