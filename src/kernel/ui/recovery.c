/* WindClone — recovery console. See recovery.h.
 * SPDX-License-Identifier: MIT */
#include "recovery.h"
#include "gfx.h"
#include "keyboard.h"
#include "disk.h"
#include "serial.h"
#include "power.h"
#include "io.h"
#include <stdint.h>

static void num_to_str(uint64_t v, char *out)
{
    char tmp[24];
    int ti = 0, n = 0;
    if (v == 0) tmp[ti++] = '0';
    else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
    while (ti > 0) out[n++] = tmp[--ti];
    out[n] = '\0';
}

static void recovery_draw(const char *status, int status_kind)
{
    int W = gfx_width(), H = gfx_height();
    gfx_fill(0, 0, W, H, gfx_rgb(0x10, 0x18, 0x28));
    gfx_text_ui_big(48, 40, "Console de recuperation WindClone",
                    gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui(48, 92, "Reparation du disque et du demarrage (sans lancer le bureau).",
                gfx_rgb(0xB8, 0xC8, 0xE0));
    gfx_text_ui_bold(48, 150, "F   Verifier et reparer le disque (fsck)", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui_bold(48, 186, "B   Reparer le demarrage (restaurer le MBR de secours)", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui_bold(48, 222, "M   Restaurer l'entree MBR de la partition 0x99", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui_bold(48, 258, "R   Redemarrer", gfx_rgb(0xFF, 0xFF, 0xFF));
    gfx_text_ui_bold(48, 294, "Echap   Continuer vers le bureau", gfx_rgb(0xFF, 0xFF, 0xFF));
    if (status && status[0]) {
        uint32_t col = status_kind == 0 ? gfx_rgb(0x9C, 0xE8, 0x9C)
                     : status_kind == 1 ? gfx_rgb(0xFF, 0x80, 0x80)
                                        : gfx_rgb(0xFF, 0xE0, 0x80);
        gfx_text_ui_bold(48, 372, status, col);
    }
    gfx_text_ui(48, H - 64, "Journal detaille sur le port serie (recovery: ...).",
                gfx_rgb(0xB8, 0xC8, 0xE0));
    gfx_flip();
}

void recovery_run(void)
{
    static char status[160];
    status[0] = '\0';
    int kind = 2;
    serial_write("recovery: console opened\n");
    serial_write("recovery: actions fsck(F) boot(B) mbr(M) reboot(R) continue(Esc)\n");
    recovery_draw(status, kind);
    for (;;) {
        int ch = keyboard_take_char();
        if (ch < 0) {
            hlt();
            continue;
        }
        if (ch == 27) {
            serial_write("recovery: continue to desktop\n");
            return;
        }
        if (ch == 'f' || ch == 'F') {
            int kept = disk_recovery_fsck();
            if (kept < 0) {
                serial_write("recovery: fsck failed (no disk or store)\n");
                const char *m = "fsck : impossible (aucun disque ou store)";
                int i = 0;
                while (m[i]) { status[i] = m[i]; i++; }
                status[i] = '\0';
                kind = 1;
            } else {
                char num[24];
                int n = 0;
                const char *m = "fsck : termine, fichiers=";
                while (m[n]) { status[n] = m[n]; n++; }
                num_to_str((uint64_t)kept, num);
                int k = 0;
                while (num[k]) status[n++] = num[k++];
                status[n] = '\0';
                kind = 0;
            }
        } else if (ch == 'b' || ch == 'B') {
            uint64_t start = 0, count = 0;
            if (disk_recovery_repair_boot(&start, &count) == 0) {
                char num[24];
                int n = 0;
                const char *m = "demarrage : MBR restaure (entree 0x99, lba=";
                while (m[n]) { status[n] = m[n]; n++; }
                num_to_str(start, num);
                int k = 0;
                while (num[k]) status[n++] = num[k++];
                status[n++] = ')';
                status[n] = '\0';
                kind = 0;
            } else {
                const char *m = "demarrage : echec (aucune sauvegarde MBR)";
                int i = 0;
                while (m[i]) { status[i] = m[i]; i++; }
                status[i] = '\0';
                kind = 1;
                serial_write("recovery: boot repair failed\n");
            }
        } else if (ch == 'm' || ch == 'M') {
            uint64_t start = 0, count = 0;
            if (disk_recovery_restore_mbr(&start, &count) == 0) {
                char num[24];
                int n = 0;
                const char *m = "MBR : entree 0x99 restauree, start=";
                while (m[n]) { status[n] = m[n]; n++; }
                num_to_str(start, num);
                int k = 0;
                while (num[k]) status[n++] = num[k++];
                status[n] = '\0';
                kind = 0;
            } else {
                const char *m = "MBR : echec (store introuvable ou disque absent)";
                int i = 0;
                while (m[i]) { status[i] = m[i]; i++; }
                status[i] = '\0';
                kind = 1;
                serial_write("recovery: mbr restore failed\n");
            }
        } else if (ch == 'r' || ch == 'R') {
            serial_write("recovery: reboot requested\n");
            power_reboot();
        }
        recovery_draw(status, kind);
    }
}
