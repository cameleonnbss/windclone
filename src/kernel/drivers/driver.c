/* WindClone — couche d'enregistrement des pilotes (voir include/driver.h).
 * SPDX-License-Identifier: MIT
 */
#include "driver.h"
#include "serial.h"
#include "string.h"
#include "e1000.h"
#include "keyboard.h"
#include "mouse.h"
#include "timer.h"
#include "rtc.h"
#include "pci.h"
#include "audio.h"
#include "disk.h"
#include "gfx.h"
#include "vga.h"
#include "serial.h"

static const struct wc_driver *table[WC_DRIVER_MAX];
static int n_drivers;

const char *driver_class_name(enum wc_driver_class cls)
{
    switch (cls) {
    case WC_DRV_SERIAL: return "serial";
    case WC_DRV_TIME:   return "time";
    case WC_DRV_INPUT:  return "input";
    case WC_DRV_BLOCK:  return "block";
    case WC_DRV_NET:    return "net";
    case WC_DRV_VIDEO:  return "video";
    case WC_DRV_AUDIO:  return "audio";
    case WC_DRV_BUS:    return "bus";
    default:            return "misc";
    }
}

int driver_register(const struct wc_driver *drv)
{
    if (drv == NULL || drv->name == NULL)
        return -1;
    if (driver_find(drv->name) != NULL)
        return 0;                    /* idempotent : module deja charge */
    if (n_drivers >= WC_DRIVER_MAX)
        return -1;
    table[n_drivers++] = drv;
    return 0;
}

const struct wc_driver *driver_find(const char *name)
{
    if (name == NULL)
        return NULL;
    for (int i = 0; i < n_drivers; i++)
        if (strcmp(table[i]->name, name) == 0)
            return table[i];
    return NULL;
}

int driver_count(void) { return n_drivers; }

const struct wc_driver *driver_at(int i)
{
    if (i < 0 || i >= n_drivers)
        return NULL;
    return table[i];
}

static int dummy_init(void) { return 1; }

/* Description des pilotes integres. Leur initialisation materielle garde son
 * ordre de demarrage propre (VGA avant le tas, reseau apres le bureau) ; la
 * couche d'enregistrement donne une vue unique de ce qui est present. */
static const struct wc_driver builtin[] = {
    { "serial",  "UART 16550 COM1",              WC_DRV_SERIAL, dummy_init, 1, NULL },
    { "timer",   "PIT 8254 IRQ0 100 Hz",         WC_DRV_TIME,   dummy_init, 1, NULL },
    { "rtc",     "horloge temps reel CMOS",      WC_DRV_TIME,   dummy_init, 1, NULL },
    { "keyboard","clavier PS/2 IRQ1",            WC_DRV_INPUT,  dummy_init, 1, NULL },
    { "mouse",   "souris PS/2 IRQ12",            WC_DRV_INPUT,  dummy_init, 1, NULL },
    { "pci",     "bus PCI configuration",        WC_DRV_BUS,    dummy_init, 1, NULL },
    { "vga",     "texte VGA 80x25",              WC_DRV_VIDEO,  dummy_init, 1, NULL },
    { "gfx",     "framebuffer VBE lineaire",     WC_DRV_VIDEO,  dummy_init, 1, NULL },
    { "ata",     "disque IDE PIO",               WC_DRV_BLOCK,  dummy_init, 1, NULL },
    { "ahci",    "controleur SATA AHCI",         WC_DRV_BLOCK,  dummy_init, 1, NULL },
    { "disk",    "volumes et stockage",          WC_DRV_BLOCK,  dummy_init, 1, NULL },
    { "e1000",   "Intel 82540EM (reseau)",      WC_DRV_NET,    e1000_init, 1, NULL },
    { "audio",   "controleur audio",             WC_DRV_AUDIO,  audio_init, 1, NULL },
};
#define N_BUILTIN ((int)(sizeof builtin / sizeof builtin[0]))

void drivers_init(void)
{
    for (int i = 0; i < N_BUILTIN; i++)
        driver_register(&builtin[i]);
    serial_write("drivers: registered ");
    serial_write_dec((uint64_t)n_drivers);
    serial_write(" ");
    for (int i = 0; i < n_drivers; i++) {
        serial_write(table[i]->name);
        if (i + 1 < n_drivers)
            serial_write(" ");
    }
    serial_write("\n");
}

void drivers_list(void)
{
    for (int i = 0; i < n_drivers; i++) {
        const struct wc_driver *d = table[i];
        serial_write("drivers: ");
        serial_write_dec((uint64_t)i);
        serial_write(" ");
        serial_write(d->name);
        serial_write(" class=");
        serial_write(driver_class_name(d->cls));
        serial_write(" state=");
        serial_write(d->state > 0 ? "ok" : (d->state == 0 ? "absent" : "error"));
        if (d->module != NULL) {
            serial_write(" module=");
            serial_write(d->module);
        }
        serial_write(" - ");
        serial_write(d->description);
        serial_write("\n");
    }
}
