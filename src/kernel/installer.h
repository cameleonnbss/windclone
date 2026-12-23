/* WindClone — graphical installer (full-screen, keyboard-driven). */
#ifndef INSTALLER_H
#define INSTALLER_H

#include <stdint.h>

/* Unattended install: call before installer_open() when the boot command line
 * carries `autoinstall`. cfg is the optional autoinstall.cfg module. */
void installer_set_auto(const char *cmdline, const uint8_t *cfg, uint64_t cfg_len);

void installer_open(void);
int  installer_active(void);
void installer_close(void);
void installer_key(int ch);
void installer_draw(int W, int H);

#endif