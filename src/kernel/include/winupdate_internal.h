/* WindClone — internes de l'ecran Mise a jour Windows.
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_WINUPDATE_INTERNAL_H
#define WINDCLONE_WINUPDATE_INTERNAL_H

#include <stdint.h>

#define WU_MAX_PKGS  8
#define WU_PKG_BUF   65536
#define WU_JOURNAL   4096
#define WU_NOTES     2048

enum { ST_AVAILABLE = 0, ST_APPLYING, ST_INSTALLED, ST_FAILED };

struct wu_pkg {
    char name[64];
    char ver[32];
    int  bytes;
    int  state;
};

extern struct wu_pkg wu_pkgs[WU_MAX_PKGS];
extern int  wu_npkgs;
extern int  wu_sel;
extern char wu_status[160];
extern int  wu_status_kind;
extern int  wu_show_journal;
extern int  wu_show_notes;
extern char wu_notes_buf[WU_NOTES];
extern int  wu_nlen;
extern char wu_jbuf[WU_JOURNAL];
extern int  wu_jlen;

int  wu_store_read(const char *name, uint8_t *buf, int cap);
int  wu_store_write(const char *name, const uint8_t *data, int len);
int  wu_store_write_str(const char *name, const char *s);
void wu_journal_load(void);
void wu_journal_add(const char *line);
void wu_scan_packages(void);
void wu_dump_journal(void);
int  wu_notes_load_current(void);
void wu_notes_dump(void);
void wu_notes_boot_check(void);
void wu_apply_selected(void);
void wu_draw(void);
const char *wu_state_label(int st);

void wr_create_point(void);
void wr_restore_point(void);
void wr_before_apply(void);
void wr_uninstall(void);
void wr_boot_check(void);

#endif
