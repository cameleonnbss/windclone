/* WindClone — modules chargeables .wcm.
 *
 * Un module .wcm est un ELF64 relogeable (ET_REL) compile avec -mcmodel=large.
 * Il porte une section .wcm_meta (magic, nom, licence, init/exit) et ses
 * symboles globaux definis. Le noyau le copie dans le tas, applique les
 * relocations x86_64 (R_X86_64_64, PC32, PLT32, 32, 32S) contre la table des
 * symboles exportes du noyau, puis appelle init. Les symboles exportes par le
 * module sont consultables par module_find_symbol(nom_module, nom_symbole).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_MODULE_H
#define WINDCLONE_MODULE_H

#include <stdint.h>

#define WCM_MAGIC   0x314D4357u   /* "WCM1" */
#define WCM_MAX     8
#define WCM_SYMS    32

struct wcm_meta {
    uint32_t magic;
    uint16_t abi;
    uint16_t version;
    char     name[24];
    char     license[24];
    int    (*init)(void);
    void   (*exit)(void);
};

struct wcm_symbol {
    char     name[40];
    uint64_t addr;
};

struct wcm_module {
    int      used;
    char     name[24];
    char     license[24];
    void    *image;
    uint64_t size;
    int      nsyms;
    struct wcm_symbol syms[WCM_SYMS];
    int      initialized;
    int      refs;            /* load references; freed at zero           */
    void   (*exit)(void);     /* .wcm_meta exit hook, 0 when none          */
};

/* Charge les modules connus presents dans l'initrd. */
void modules_init(void);

/* Charge un fichier .wcm par son chemin dans l'initrd. 0 = succes. */
int  module_load(const char *path);

/* Decharger le module porte par `name` (nom .wcm_meta) : appelle exit s'il
 * est initialise, libere l'image et compacte la table. 0 = succes. */
int  module_unload(const char *name);

/* Cherche un symbole defini par un module charge. */
void *module_find_symbol(const char *module, const char *name);

/* Nombre de references prises sur `name` (0 = module absent). Chaque
 * module_load() du meme nom incremente le compteur sans recharger l'image ;
 * module_unload() le decremente et ne libere le module qu'a zero. */
int  module_refs(const char *name);

int  module_count(void);
const struct wcm_module *module_at(int index);
void modules_list(void);
void module_driver_bind(void);

/* Auto-test noyau (commande shell modtest) : cycles chargement/dechargement
 * sans fuite + refus propre d'ELF malformes. Retourne 0 si tout est vert. */
int  module_selftest(void);

#endif
