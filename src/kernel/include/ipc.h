/* WindClone — IPC noyau : files de messages et semaphores.
 *
 * Deux mecanismes classiques, avec attente cooperative sur thread.h :
 *   - files de messages (IPC_MQ_MAX files, anneau de messages) ;
 *   - semaphores compteurs (valeur 0 = attente).
 * Les operations bloquantes dorment via thread_block() et sont reveillees
 * par une wait_queue (listes circulaires intrusives).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_IPC_H
#define WINDCLONE_IPC_H

#include <stdint.h>

#define IPC_MQ_MAX     4
#define IPC_MQ_DEPTH   8
#define IPC_MSG_MAX    64
#define IPC_SEM_MAX    8

int  ipc_mq_open(int key);        /* 0..IPC_MQ_MAX-1, ou -1 */
int  ipc_mq_send(int q, const void *data, int len);
int  ipc_mq_recv(int q, void *out, int maxlen);
int  ipc_mq_recv_block(int q, void *out, int maxlen);
int  ipc_mq_count(int q);

int  ipc_sem_open(int key, int value);
int  ipc_sem_wait(int sem);       /* bloque si valeur 0 */
int  ipc_sem_post(int sem);
int  ipc_sem_value(int sem);

void ipc_init(void);
void ipc_selftest(void);

#endif
