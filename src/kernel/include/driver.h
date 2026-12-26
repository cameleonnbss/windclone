/* WindClone — couche d'enregistrement des pilotes.
 *
 * Chaque pilote (clavier, souris, e1000, ATA/AHCI, VBE/VGA, timer, serie,
 * audio, PCI, RTC) est decrit par un struct wc_driver et enregistre aupres
 * du noyau. Le noyau peut ensuite lister les pilotes, savoir lequel gere un
 * peripherique et, plus tard, charger un pilote sous forme de module .wcm.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_DRIVER_H
#define WINDCLONE_DRIVER_H

#include <stdint.h>

enum wc_driver_class {
    WC_DRV_SERIAL = 0,
    WC_DRV_TIME,
    WC_DRV_INPUT,
    WC_DRV_BLOCK,
    WC_DRV_NET,
    WC_DRV_VIDEO,
    WC_DRV_AUDIO,
    WC_DRV_BUS,
    WC_DRV_MISC
};

struct wc_driver {
    const char       *name;
    const char       *description;
    enum wc_driver_class cls;
    int (*init)(void);
    int state;              /* 0 = absent, 1 = ok, -1 = erreur */
    const char       *module;   /* nom du module .wcm si pilote module */
};

#define WC_DRIVER_MAX 32

/* Enregistre un pilote (appele par drivers_init ou par un module). */
int  driver_register(const struct wc_driver *drv);

/* Enregistre les pilotes integres et imprime la liste. */
void drivers_init(void);

const struct wc_driver *driver_find(const char *name);
int  driver_count(void);
const struct wc_driver *driver_at(int index);
void drivers_list(void);

const char *driver_class_name(enum wc_driver_class cls);

#endif
