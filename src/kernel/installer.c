/* WindClone — graphical installer, full-screen, keyboard-driven.
 *
 * The live ISO carries a complete bootable base-system image as the Limine
 * module boot():/boot/install.img. The installer writes that image raw to the
 * chosen ATA/AHCI disk (sector 0 included, so the disk boots without the CD)
 * and verifies the first sector by reading it back. It never calls disk_format
 * or disk_save afterwards; disk_detach_for_install() makes sure a shutdown or
 * reboot cannot overwrite the new boot sector with the live store header.
 */
#include <stdint.h>
#include <stddef.h>
#include "installer.h"
#include "gfx.h"
#include "icons.h"
#include "keyboard.h"
#include "serial.h"
#include "string.h"
#include "ata.h"
#include "disk.h"
#include "initrd.h"
#include "power.h"

#define C_BG    gfx_rgb(0x00,0x5A,0x9E)
#define C_WHITE gfx_rgb(0xFF,0xFF,0xFF)
#define C_INK   gfx_rgb(0x1A,0x1A,0x1A)
#define C_BTN   gfx_rgb(0x00,0x78,0xD4)
#define C_RED   gfx_rgb(0xFF,0x80,0x80)
#define C_GREEN gfx_rgb(0x9C,0xE8,0x9C)

#define WRITE_CHUNK 128          /* sectors per ata_dev_write call (64 KiB) */

static int active = 0;
static int screen = 0;           /* 0 welcome, 1 disk, 2 confirm, 3 write, 4 done */
static int lang = 0;
static int kbd = 0;
static int selected_slot = -1;
static char status[128];
static int progress = 0;
static int write_started = 0;
static int write_failed = 0;
static uint64_t payload_bytes = 0;
static uint64_t payload_sectors = 0;
static int no_disk_logged = 0;
static uint8_t wbuf[WRITE_CHUNK * 512];
static int confirm_pending = 0;

static void cpy(char *dst, const char *src) {
    int i = 0;
    while (src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void append_str(char *dst, int cap, const char *src) {
    int n = 0;
    while (dst[n] && n < cap - 1) n++;
    int i = 0;
    while (src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = '\0';
}

static void append_u64(char *dst, int cap, uint64_t v) {
    char tmp[24]; int ti = 0;
    if (v == 0) tmp[ti++] = '0';
    else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
    int n = 0;
    while (dst[n] && n < cap - 1) n++;
    while (ti > 0 && n < cap - 1) dst[n++] = tmp[--ti];
    dst[n] = '\0';
}

static int choose_slot(void) {
    int slot = disk_data_slot();
    if (slot >= 0 && ata_dev_present(slot))
        return slot;
    return ata_first_slot();
}

static void refresh_payload(void) {
    const uint8_t *img = initrd_install_image(&payload_bytes);
    if (img == NULL || payload_bytes < 512)
        payload_bytes = 0;
    payload_sectors = (payload_bytes + 511) / 512;
}

static void draw_centered(int y, const char *s) {
    int w = gfx_text_ui_width(s);
    gfx_text_ui_bold((gfx_width() - w) / 2, y, s, C_WHITE);
}

static void draw_no_disk(int H) {
    draw_centered(40, lang ? "No disk detected" : "Aucun disque detecte");
    gfx_text_ui(40, 120, lang ? "No ATA or AHCI disk answers on this machine."
                              : "Aucun disque ATA ou AHCI ne repond sur cette machine.", C_WHITE);
    gfx_text_ui(40, 148, lang ? "Connect a disk, then reopen Install WindClone."
                              : "Branchez un disque, puis rouvrez Installer Windclone.", C_WHITE);
    gfx_text_ui(40, 176, lang ? "Nothing was written. The live system is unchanged."
                              : "Rien n'a ete ecrit. Le systeme en direct reste intact.", C_GREEN);
    gfx_text_ui(40, H - 70, lang ? "Esc = close" : "Echap = fermer", C_WHITE);
}

static void draw_disk(int W, int H) {
    (void)W;
    int slot = selected_slot;
    if (slot < 0 || !ata_dev_present(slot)) {
        draw_no_disk(H);
        return;
    }
    draw_centered(40, lang ? "Choose a disk" : "Choisir un disque");
    const struct ata_dev_info *di = ata_dev(slot);
    char info[128]; info[0] = '\0';
    append_str(info, sizeof info, lang ? "Disk: " : "Disque : ");
    append_str(info, sizeof info, ata_dev_slot_name(slot));
    if (di) {
        append_str(info, sizeof info, "  ");
        append_str(info, sizeof info, di->model);
    }
    append_str(info, sizeof info, "  ");
    append_u64(info, sizeof info, ata_dev_sectors(slot));
    append_str(info, sizeof info, lang ? " sectors" : " secteurs");
    gfx_text_ui(40, 86, info, C_WHITE);

    if (payload_bytes == 0) {
        gfx_text_ui(40, 124, lang ? "Install source missing (boot/install.img)."
                                  : "Source d'installation introuvable (boot/install.img).", C_RED);
        gfx_text_ui(40, 152, lang ? "Boot the live ISO to install."
                                  : "Demarrez depuis l'ISO en direct pour installer.", C_WHITE);
        gfx_text_ui(40, H - 70, lang ? "Esc = close" : "Echap = fermer", C_WHITE);
        return;
    }
    if (ata_dev_sectors(slot) < payload_sectors) {
        gfx_text_ui(40, 124, lang ? "This disk is too small for the system image."
                                  : "Ce disque est trop petit pour l'image du systeme.", C_RED);
        gfx_text_ui(40, H - 70, lang ? "Esc = close" : "Echap = fermer", C_WHITE);
        return;
    }
    gfx_text_ui(40, 124, lang ? "System image to write:" : "Image systeme a ecrire :", C_WHITE);
    char isz[100]; isz[0] = '\0';
    append_u64(isz, sizeof isz, payload_sectors);
    append_str(isz, sizeof isz, lang ? " sectors (" : " secteurs (");
    append_u64(isz, sizeof isz, payload_bytes);
    append_str(isz, sizeof isz, lang ? " bytes)" : " octets)");
    gfx_text_ui(40, 150, isz, C_WHITE);
    gfx_text_ui(40, 196, lang ? "WARNING: the selected disk will be ERASED."
                              : "ATTENTION : le disque choisi sera EFFACE.", C_RED);
    gfx_text_ui(40, H - 100, lang ? "Type O or Y to confirm and continue"
                                  : "Tapez O ou Y pour confirmer et continuer", C_WHITE);
    gfx_text_ui(40, H - 70, lang ? "Esc = close" : "Echap = fermer", C_WHITE);
}

static void draw_confirm(int W, int H) {
    (void)W;
    draw_centered(40, lang ? "Confirm installation" : "Confirmer l'installation");
    char info[128]; info[0] = '\0';
    append_str(info, sizeof info, lang ? "Target disk: " : "Disque cible : ");
    append_str(info, sizeof info, ata_dev_slot_name(selected_slot));
    gfx_text_ui(40, 100, info, C_WHITE);
    char isz[100]; isz[0] = '\0';
    append_str(isz, sizeof isz, lang ? "Write " : "Ecrire ");
    append_u64(isz, sizeof isz, payload_bytes);
    append_str(isz, sizeof isz, lang ? " bytes at sector 0." : " octets au secteur 0.");
    gfx_text_ui(40, 128, isz, C_WHITE);
    gfx_text_ui(40, 172, lang ? "All data on this disk will be replaced."
                              : "Toutes les donnees de ce disque seront remplacees.", C_RED);
    gfx_text_ui(40, H - 100, lang ? "Enter = install   Esc = cancel"
                                  : "Entree = installer   Echap = annuler", C_WHITE);
    gfx_text_ui(40, H - 70, lang ? "The live system stays untouched until you reboot."
                                  : "Le systeme en direct reste intact jusqu'au redemarrage.", C_GREEN);
}

static void draw_progress(int W, int H) {
    draw_centered(40, lang ? "Installing WindClone..." : "Installation de Windclone...");
    int bw = W - 80;
    gfx_round_rect(40, H / 2, bw, 24, 4, C_WHITE);
    int fill = (bw - 2) * progress / 100;
    if (fill > 0)
        gfx_round_rect(41, H / 2 + 1, fill, 22, 3, C_BTN);
    char pbuf[24]; pbuf[0] = '\0';
    append_u64(pbuf, sizeof pbuf, (uint64_t)progress);
    append_str(pbuf, sizeof pbuf, "%");
    gfx_text_ui(W / 2 - 12, H / 2 + 34, pbuf, C_WHITE);
    gfx_text_ui(40, H / 2 + 70, status, C_WHITE);
}

static void draw_done(int W, int H) {
    (void)W;
    draw_centered(H / 2 - 50, lang ? "Installation complete" : "Installation terminee");
    char info[128]; info[0] = '\0';
    append_str(info, sizeof info, lang ? "Written on " : "Ecrit sur ");
    append_str(info, sizeof info, ata_dev_slot_name(selected_slot));
    gfx_text_ui(40, H / 2 - 4, info, C_GREEN);
    gfx_text_ui(40, H / 2 + 24, lang ? "The disk now boots WindClone without the CD."
                                     : "Le disque demarre Windclone sans le CD.", C_WHITE);
    gfx_text_ui(40, H - 70, lang ? "Enter = reboot" : "Entree = redemarrer", C_WHITE);
}

/* Write the raw image, verify sector 0 and the last sector, detach the disk
 * from the live store. Returns 0 on success. */
static int install_image(int slot) {
    const uint8_t *img = initrd_install_image(&payload_bytes);
    if (img == NULL || payload_bytes < 512) {
        serial_write("installer: payload missing\n");
        cpy(status, lang ? "Install source missing." : "Source d'installation introuvable.");
        return -1;
    }
    payload_sectors = (payload_bytes + 511) / 512;
    uint64_t disk_sectors = ata_dev_sectors(slot);
    serial_write("installer: writing slot ");
    serial_write(ata_dev_slot_name(slot));
    serial_write(" sectors ");
    serial_write_dec(payload_sectors);
    serial_write(" bytes ");
    serial_write_dec(payload_bytes);
    serial_write("\n");
    if (disk_sectors < payload_sectors) {
        serial_write("installer: disk too small\n");
        cpy(status, lang ? "Disk too small." : "Disque trop petit.");
        return -2;
    }
    uint64_t lba = 0;
    while (lba < payload_sectors) {
        uint32_t chunk = WRITE_CHUNK;
        if ((uint64_t)chunk > payload_sectors - lba)
            chunk = (uint32_t)(payload_sectors - lba);
        uint64_t off = lba * 512;
        uint64_t bytes = (uint64_t)chunk * 512;
        if (off + bytes > payload_bytes) {
            memset(wbuf, 0, bytes);
            if (payload_bytes > off)
                memcpy(wbuf, img + off, (size_t)(payload_bytes - off));
        } else {
            memcpy(wbuf, img + off, (size_t)bytes);
        }
        if (ata_dev_write(slot, lba, chunk, wbuf) != 0) {
            serial_write("installer: write failed\n");
            cpy(status, lang ? "Write failed." : "Ecriture impossible.");
            return -3;
        }
        lba += chunk;
        progress = (int)((lba * 100) / payload_sectors);
        if (progress > 99) progress = 99;
        if ((lba % 2048) == 0 || lba == payload_sectors) {
            serial_write("installer: progress ");
            serial_write_dec((uint64_t)progress);
            serial_write("\n");
        }
        /* One chunk per frame: keep the UI alive and visible on slow disks. */
        if ((lba / WRITE_CHUNK) % 32 == 0) {
            installer_draw(gfx_width(), gfx_height());
            gfx_flip();
        }
    }
    ata_dev_flush(slot);

    uint8_t check[512];
    if (ata_dev_read(slot, 0, 1, check) != 0 ||
        memcmp(check, img, 512) != 0) {
        serial_write("installer: verify failed at sector 0\n");
        cpy(status, lang ? "Verification failed." : "Verification impossible.");
        return -4;
    }
    uint64_t last = payload_sectors - 1;
    uint64_t last_bytes = payload_bytes - last * 512;
    if (ata_dev_read(slot, last, 1, check) != 0 ||
        memcmp(check, img + last * 512, (size_t)last_bytes) != 0) {
        serial_write("installer: verify failed at last sector\n");
        cpy(status, lang ? "Verification failed." : "Verification impossible.");
        return -5;
    }
    serial_write("installer: verify ok\n");
    disk_detach_for_install();
    serial_write("installer: complete disk=");
    serial_write(ata_dev_slot_name(slot));
    serial_write(" slot=");
    serial_write_dec((uint64_t)slot);
    serial_write(" sectors=");
    serial_write_dec(payload_sectors);
    serial_write(" bytes=");
    serial_write_dec(payload_bytes);
    serial_write("\n");
    return 0;
}

void installer_open(void) {
    active = 1;
    screen = 0;
    lang = 0;
    kbd = 0;
    selected_slot = -1;
    status[0] = '\0';
    progress = 0;
    write_started = 0;
    write_failed = 0;
    no_disk_logged = 0;
    confirm_pending = 0;
    refresh_payload();
    serial_write("installer: opened\n");
    if (payload_bytes == 0) {
        serial_write("installer: payload missing\n");
    } else {
        serial_write("installer: payload ");
        serial_write_dec(payload_bytes);
        serial_write(" bytes\n");
    }
}

int installer_active(void) { return active; }

void installer_close(void) { active = 0; }

void installer_key(int ch) {
    if (!active) return;
    if (screen == 3) {
        /* While writing, ignore Escape so the disk is never left half written. */
        return;
    }
    if (ch == 27) {
        serial_write("installer: closed\n");
        installer_close();
        return;
    }

    if (screen == 0) {
        if (ch == '\n') {
            refresh_payload();
            selected_slot = choose_slot();
            screen = 1;
            if (selected_slot < 0) {
                serial_write("installer: no disk\n");
                cpy(status, lang ? "No disk detected." : "Aucun disque detecte.");
                no_disk_logged = 1;
            } else {
                serial_write("installer: disk found ");
                serial_write(ata_dev_slot_name(selected_slot));
                serial_write("\n");
            }
            return;
        }
        if (ch == '\t') { kbd = !kbd; }
        else if (ch == 'f' || ch == 'F') { lang = 0; }
        else if (ch == 'e' || ch == 'E') { lang = 1; }
        else if (ch == 'a' || ch == 'A') { kbd = 0; }
        else if (ch == 'q' || ch == 'Q') { kbd = 1; }
        return;
    }

    if (screen == 1) {
        if (selected_slot < 0) {
            if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y') {
                if (!no_disk_logged) serial_write("installer: no disk\n");
                serial_write("installer: refused, no disk\n");
                cpy(status, lang ? "No disk detected." : "Aucun disque detecte.");
            }
            return;
        }
        if (payload_bytes == 0) {
            if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y')
                serial_write("installer: refused, payload missing\n");
            return;
        }
        if (ata_dev_sectors(selected_slot) < payload_sectors) {
            if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y')
                serial_write("installer: refused, disk too small\n");
            return;
        }
        if (ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y') {
            serial_write("installer: disk confirmed ");
            serial_write(ata_dev_slot_name(selected_slot));
            serial_write("\n");
            screen = 2;
            confirm_pending = 1;
        }
        return;
    }

    if (screen == 2) {
        if (ch == '\n') {
            screen = 3;
            progress = 0;
            status[0] = '\0';
            write_started = 0;
            serial_write("installer: installing\n");
        }
        return;
    }

    if (screen == 4) {
        if (ch == '\n') {
            serial_write("installer: rebooting\n");
            power_reboot();
        }
        return;
    }
}

void installer_draw(int W, int H) {
    gfx_fill(0, 0, W, H, C_BG);

    if (screen == 0) {
        draw_centered(H / 2 - 100, lang ? "Install WindClone" : "Installer Windclone");
        char lbuf[80]; lbuf[0] = '\0';
        append_str(lbuf, sizeof lbuf, lang ? "Language: F=French  E=English (current: "
                                           : "Langue : F=Francais  E=Anglais (actuel : ");
        append_str(lbuf, sizeof lbuf, lang ? "English)" : "Francais)");
        gfx_text_ui(40, H / 2 - 52, lbuf, C_WHITE);
        gfx_text_ui(40, H / 2 - 20, lang ? "Keyboard: A=AZERTY  Q=QWERTY"
                                         : "Clavier : A=AZERTY  Q=QWERTY", C_WHITE);
        char kbuf[48]; kbuf[0] = '\0';
        append_str(kbuf, sizeof kbuf, lang ? "Current: " : "Actuel : ");
        append_str(kbuf, sizeof kbuf, kbd ? "QWERTY" : "AZERTY");
        gfx_text_ui(40, H / 2 + 12, kbuf, C_WHITE);
        gfx_text_ui(40, H / 2 + 56, lang ? "This writes the live system to a disk, so it can boot without the CD."
                                         : "Cette operation ecrit le systeme en direct sur un disque pour demarrer sans le CD.", C_WHITE);
        gfx_text_ui(40, H - 70, lang ? "Enter = continue   Esc = close"
                                     : "Entree = continuer   Echap = fermer", C_WHITE);
        return;
    }

    if (screen == 1) {
        draw_disk(W, H);
        return;
    }

    if (screen == 2) {
        draw_confirm(W, H);
        return;
    }

    if (screen == 3) {
        if (!write_started) {
            write_started = 1;
            if (install_image(selected_slot) == 0) {
                progress = 100;
                screen = 4;
                cpy(status, lang ? "Done." : "Termine.");
            } else {
                write_failed = 1;
                cpy(status, lang ? "Installation failed." : "Installation impossible.");
                serial_write("installer: failed\n");
            }
        }
        draw_progress(W, H);
        if (write_failed) {
            gfx_text_ui(40, H - 70, lang ? "Esc = close" : "Echap = fermer", C_WHITE);
        }
        return;
    }

    if (screen == 4) {
        draw_done(W, H);
        return;
    }
}
