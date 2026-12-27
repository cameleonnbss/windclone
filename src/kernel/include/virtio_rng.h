/* WindClone — lecteur du peripherique virtio-rng (PCI 1af4:1005).
 *
 * Fournit des octets aleatoires fournis par l'hote (QEMU virtio-rng-pci) via
 * la virtqueue 0 en mode legacy I/O. Sans peripherique, init() renvoie 0 et
 * le noyau se rabat sur RDSEED/RDRAND puis sur le DRBG ChaCha20.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_VIRTIO_RNG_H
#define WINDCLONE_VIRTIO_RNG_H

#include <stdint.h>

/* Sonde le bus PCI, initialise la file 0 si le peripherique est present.
 * Retourne 1 quand le peripherique est pret, 0 sinon. */
int virtio_rng_init(void);

/* 1 quand le peripherique a ete initialise et n'a pas echoue depuis. */
int virtio_rng_present(void);

/* Remplit out[0..len) par des requetes de 32 octets sur la virtqueue.
 * Retourne le nombre d'octets remplis (len en cas de succes), ou -1 si le
 * peripherique ne repond plus. */
int virtio_rng_bytes(uint8_t *out, int len);

#endif
