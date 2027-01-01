/* WindClone — graphical installer, full-screen, keyboard-driven wizard.
 *
 * Steps: language -> keyboard -> target disk -> partition -> account
 * (username, default "user", and optional password) -> personalization
 * (light/dark theme and accent color) -> summary -> write -> done/reboot.
 * The chosen theme and accent are seeded into settings.ini so the installed
 * system starts with them at the first sign-in.
 *
 * The live ISO carries the bootable base-system image as the Limine module
 * boot():/boot/install.img. The installer writes that image raw to the chosen
 * ATA/AHCI disk (sector 0 included, so the disk boots without the CD),
 * verifies sector 0 and the last sector, then creates the WindClone data
 * partition (MBR type 0x99) at the end of the disk and seeds it with the
 * chosen keyboard layout and account so that the installed system starts
 * with the right sign-in and keeps files across reboots.
 *
 * SPDX-License-Identifier: MIT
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
#include "sha256.h"
#include "io.h"
#include "timer.h"
#include "sysinfo.h"

#define C_BG    gfx_rgb(0x00,0x5A,0x9E)
#define C_WHITE gfx_rgb(0xFF,0xFF,0xFF)
#define C_INK   gfx_rgb(0x1A,0x1A,0x1A)
#define C_BTN   gfx_rgb(0x00,0x78,0xD4)
#define C_RED   gfx_rgb(0xFF,0x80,0x80)
#define C_GREEN gfx_rgb(0x9C,0xE8,0x9C)
#define C_SEL   gfx_rgb(0x00,0x3E,0x7A)

#define WRITE_CHUNK 128          /* sectors per ata_dev_write call (64 KiB) */
#define PART_TYPE   0x99         /* MBR partition type: WindClone data store */
#define PART_GAP    2048         /* sectors kept between image end and data */
#define STORE_VERSION 1

enum {
    SCR_LANG = 0, SCR_KBD, SCR_DISK, SCR_PART, SCR_USER, SCR_PASS,
    SCR_CONFIRM, SCR_CUSTOM, SCR_SUMMARY, SCR_WRITE, SCR_DONE
};

/* Accent palette: same five colours as Settings > Personnalisation. */
static const uint32_t accent_rgb[5] = {
    0x0078D4, 0x107C10, 0x714CB0, 0xC24B0C, 0xD13438
};

static int active = 0;
static int screen = SCR_LANG;
static int lang = 0;             /* 0 francais, 1 english */
static int kbd = 0;              /* 0 AZERTY, 1 QWERTY */
static int disk_idx = 0;         /* index into the list of present slots */
static int part_all = 0;         /* 0 = data partition on all free space, 1 = none */
static int theme = 0;            /* 0 clair, 1 sombre */
static int accent = 0;           /* 0..4, index into accent_rgb[] */
static char user_buf[32] = "user";
static int user_len = 4;
static int user_fresh = 1;
static char pass_buf[32];
static int pass_len = 0;
static char confirm_buf[32];
static int confirm_len = 0;
static int password_set = 0;
static char status[128];
static int progress = 0;
static int write_started = 0;
static int write_failed = 0;
static uint64_t payload_bytes = 0;
static uint64_t payload_sectors = 0;
static int selected_slot = -1;
static int no_disk_logged = 0;
static uint8_t wbuf[WRITE_CHUNK * 512];

static void cpy(char *dst, const char *src);
static int present_slots(int *out, int max);
static void log_summary(void);

/* Unattended install: configured from the boot command line (`autoinstall`)
 * plus the Limine module autoinstall.cfg. */
static int  auto_pending = 0;
static int  auto_mode = 0;
static char auto_cmdline[192];
static char auto_cfg[512];
static int  auto_cfg_len = 0;

void installer_set_auto(const char *cmdline, const uint8_t *cfg, uint64_t cfg_len)
{
    auto_pending = 1;
    auto_mode = 0;
    auto_cmdline[0] = '\0';
    auto_cfg[0] = '\0';
    auto_cfg_len = 0;
    if (cmdline) {
        int i = 0;
        while (cmdline[i] && i < (int)sizeof auto_cmdline - 1) {
            auto_cmdline[i] = cmdline[i];
            i++;
        }
        auto_cmdline[i] = '\0';
    }
    if (cfg && cfg_len > 0) {
        int n = (int)cfg_len;
        if (n > (int)sizeof auto_cfg - 1) n = (int)sizeof auto_cfg - 1;
        int w = 0;
        for (int i = 0; i < n; i++) {
            unsigned char c = cfg[i];
            if (c == '\r' || c == '\0') continue;
            auto_cfg[w++] = (char)c;
        }
        auto_cfg[w] = '\0';
        auto_cfg_len = w;
    }
}

static int lower_eq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

/* Read key=value from the answer file (one per line, # or ; comments). */
static char lower_char(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int cfg_value(const char *key, char *out, int cap)
{
    int kl = 0;
    while (key[kl]) kl++;
    const char *p = auto_cfg;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (*p == '#' || *p == ';') {
            while (*p && *p != '\n') p++;
            continue;
        }
        const char *ls = p;
        while (*p && *p != '\n') p++;
        const char *le = p;
        if (*p == '\n') p++;
        while (le > ls && (le[-1] == ' ' || le[-1] == '\t')) le--;
        if (le - ls < kl + 1) continue;
        int same = 1;
        for (int k = 0; k < kl; k++)
            if (lower_char(ls[k]) != lower_char(key[k])) { same = 0; break; }
        if (!same || ls[kl] != '=') continue;
        const char *v = ls + kl + 1;
        while (v < le && (*v == ' ' || *v == '\t')) v++;
        int n = 0;
        while (v < le && n + 1 < cap) out[n++] = *v++;
        out[n] = '\0';
        return 1;
    }
    return 0;
}

/* Command-line override wins over the answer file. */
static int auto_value(const char *key, const char *cmdkey, char *out, int cap)
{
    if (wc_cmdline_value(cmdkey, out, cap)) return 1;
    return cfg_value(key, out, cap);
}

/* Apply the answer file, then the command-line overrides. */
static void apply_auto_config(void)
{
    char val[64];
    val[0] = '\0';
    if (auto_value("lang", "autoinstall.lang", val, sizeof val))
        lang = (lower_eq(val, "en") || lower_eq(val, "english") || lower_eq(val, "us")) ? 1 : 0;
    val[0] = '\0';
    if (auto_value("keyboard", "autoinstall.keyboard", val, sizeof val))
        kbd = (lower_eq(val, "qwerty") || lower_eq(val, "us")) ? 1 : 0;
    val[0] = '\0';
    if (auto_value("user", "autoinstall.user", val, sizeof val)) {
        int ok = val[0] != '\0';
        for (int i = 0; val[i]; i++)
            if (val[i] <= ' ' || val[i] >= 127) ok = 0;
        if (ok) {
            cpy(user_buf, val);
            user_len = 0;
            while (user_buf[user_len]) user_len++;
        }
    }
    val[0] = '\0';
    if (auto_value("password", "autoinstall.password", val, sizeof val)) {
        int n = 0;
        while (val[n] && n < 31) { pass_buf[n] = val[n]; n++; }
        pass_buf[n] = '\0';
        pass_len = n;
        password_set = n > 0;
    }
    val[0] = '\0';
    if (auto_value("partition", "autoinstall.partition", val, sizeof val))
        part_all = lower_eq(val, "none") ? 1 : 0;
    val[0] = '\0';
    if (auto_value("theme", "autoinstall.theme", val, sizeof val)) {
        if (lower_eq(val, "dark") || lower_eq(val, "sombre") || lower_eq(val, "1")) theme = 1;
        else if (lower_eq(val, "light") || lower_eq(val, "clair") || lower_eq(val, "0")) theme = 0;
    }
    val[0] = '\0';
    if (auto_value("accent", "autoinstall.accent", val, sizeof val)) {
        if (lower_eq(val, "blue") || lower_eq(val, "bleu")) accent = 0;
        else if (lower_eq(val, "green") || lower_eq(val, "vert")) accent = 1;
        else if (lower_eq(val, "purple") || lower_eq(val, "violet")) accent = 2;
        else if (lower_eq(val, "orange")) accent = 3;
        else if (lower_eq(val, "red") || lower_eq(val, "rouge")) accent = 4;
        else if (val[0] >= '0' && val[0] <= '4' && val[1] == '\0') accent = val[0] - '0';
    }
    val[0] = '\0';
    if (auto_value("disk", "autoinstall.disk", val, sizeof val)) {
        int slots[ATA_MAX_DEV];
        int n = present_slots(slots, ATA_MAX_DEV);
        int sel = -1;
        if (lower_eq(val, "first") || lower_eq(val, "auto") || val[0] == '\0')
            sel = 0;
        else if (val[0] == '0' && val[1] == '\0')
            sel = 0;
        else if (val[0] == '1' && val[1] == '\0')
            sel = 1;
        else {
            for (int i = 0; i < n; i++)
                if (lower_eq(val, ata_dev_slot_name(slots[i]))) { sel = i; break; }
        }
        if (sel >= 0 && sel < n) disk_idx = sel;
        else serial_write("installer: auto disk not found\n");
    }
}

static void startup_auto(void)
{
    int had_cfg = auto_cfg_len > 0;
    apply_auto_config();
    serial_write("installer: auto config source=");
    serial_write(had_cfg ? "answerfile+cmdline" : "cmdline");
    serial_write(" lang=");
    serial_write(lang ? "en" : "fr");
    serial_write(" keyboard=");
    serial_write(kbd ? "qwerty" : "azerty");
    serial_write(" disk=first");
    serial_write(" partition=");
    serial_write(part_all == 0 ? "data0x99" : "none");
    serial_write(" user=");
    serial_write(user_buf);
    serial_write(" password=");
    serial_write_dec(password_set ? 1 : 0);
    serial_write(" theme=");
    serial_write(theme ? "dark" : "light");
    serial_write(" accent=");
    serial_write_dec((uint64_t)accent);
    serial_write("\n");
    if (payload_bytes == 0) {
        serial_write("installer: auto failed payload missing\n");
        cpy(status, lang ? "Install source missing." : "Source d'installation introuvable.");
        return;
    }
    int slots[ATA_MAX_DEV];
    int n = present_slots(slots, ATA_MAX_DEV);
    if (n == 0) {
        no_disk_logged = 1;
        serial_write("installer: no disk\n");
        serial_write("installer: auto failed no disk\n");
        cpy(status, lang ? "No disk detected." : "Aucun disque detecte.");
        screen = SCR_DISK;
        return;
    }
    if (disk_idx < 0 || disk_idx >= n) disk_idx = 0;
    selected_slot = slots[disk_idx];
    serial_write("installer: disk found ");
    serial_write(ata_dev_slot_name(selected_slot));
    serial_write("\n");
    log_summary();
    screen = SCR_WRITE;
    progress = 0;
    status[0] = '\0';
    write_started = 0;
    write_failed = 0;
    serial_write("installer: auto start\n");
    serial_write("installer: installing\n");
}

static void cpy(char *dst, const char *src)
{
    int i = 0;
    while (src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void append_str(char *dst, int cap, const char *src)
{
    int n = 0;
    while (dst[n] && n < cap - 1) n++;
    int i = 0;
    while (src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = '\0';
}

static void append_u64(char *dst, int cap, uint64_t v)
{
    char tmp[24]; int ti = 0;
    if (v == 0) tmp[ti++] = '0';
    else { while (v > 0) { tmp[ti++] = (char)('0' + (v % 10)); v /= 10; } }
    int n = 0;
    while (dst[n] && n < cap - 1) n++;
    while (ti > 0 && n < cap - 1) dst[n++] = tmp[--ti];
    dst[n] = '\0';
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xff); p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff); p[3] = (uint8_t)((v >> 24) & 0xff);
}

static void put_u64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) { p[i] = (uint8_t)(v & 0xff); v >>= 8; }
}

static int present_slots(int *out, int max)
{
    int n = 0;
    for (int s = 0; s < ATA_MAX_DEV && n < max; s++)
        if (ata_dev_present(s))
            out[n++] = s;
    return n;
}

static void refresh_payload(void)
{
    const uint8_t *img = initrd_install_image(&payload_bytes);
    if (img == NULL || payload_bytes < 512)
        payload_bytes = 0;
    payload_sectors = (payload_bytes + 511) / 512;
}

static void partition_geom(int slot, uint64_t *start, uint64_t *count, int *can)
{
    uint64_t disk_sectors = slot >= 0 ? ata_dev_sectors(slot) : 0;
    uint64_t st = ((payload_sectors + PART_GAP + 2047) / 2048) * 2048;
    *start = st;
    *count = disk_sectors > st ? disk_sectors - st : 0;
    *can = (slot >= 0 && payload_sectors > 0 && st + 2048 <= disk_sectors) ? 1 : 0;
}

static void draw_centered(int y, const char *s)
{
    int w = gfx_text_ui_width(s);
    gfx_text_ui_bold((gfx_width() - w) / 2, y, s, C_WHITE);
}

static void draw_option(int x, int y, int w, int selected, const char *text)
{
    if (selected) {
        gfx_round_rect(x - 8, y - 4, w + 16, 28, 4, C_SEL);
        gfx_frame(x - 8, y - 4, w + 16, 28, C_WHITE);
    }
    gfx_text_ui(x, y, text, selected ? C_WHITE : C_GREEN);
}

static void draw_header(const char *title, int step)
{
    int W = gfx_width();
    draw_centered(30, lang ? "Install WindClone" : "Installer Windclone");
    if (step > 0) {
        char sb[40]; sb[0] = '\0';
        append_str(sb, sizeof sb, lang ? "Step " : "Etape ");
        append_u64(sb, sizeof sb, (uint64_t)step);
        append_str(sb, sizeof sb, " / 7");
        gfx_text_ui(W - gfx_text_ui_width(sb) - 40, 34, sb, C_WHITE);
    }
    gfx_text_ui(40, 40, title, C_GREEN);
}

static void draw_footer(const char *left, const char *right)
{
    int H = gfx_height();
    if (left) gfx_text_ui(40, H - 70, left, C_WHITE);
    if (right) gfx_text_ui(gfx_width() - gfx_text_ui_width(right) - 40, H - 70, right, C_WHITE);
}

static void draw_no_disk(int H)
{
    (void)H;
    draw_header(lang ? "No disk detected" : "Aucun disque detecte", 3);
    gfx_text_ui(40, 120, lang ? "No ATA or AHCI disk answers on this machine."
                              : "Aucun disque ATA ou AHCI ne repond sur cette machine.", C_WHITE);
    gfx_text_ui(40, 148, lang ? "Connect a disk, then reopen Install WindClone."
                              : "Branchez un disque, puis rouvrez Installer Windclone.", C_WHITE);
    gfx_text_ui(40, 176, lang ? "Nothing was written. The live system is unchanged."
                              : "Rien n'a ete ecrit. Le systeme en direct reste intact.", C_GREEN);
    draw_footer(lang ? "Esc = close" : "Echap = fermer", NULL);
}

static void draw_lang(void)
{
    int H = gfx_height();
    draw_header(lang ? "Language" : "Langue", 1);
    draw_option(60, 110, 420, lang == 0, "F  -  Francais");
    draw_option(60, 148, 420, lang == 1, "E  -  English");
    gfx_text_ui(40, H - 130, lang ? "Choose the installer language. It is used for the installer screens."
                                  : "Choisissez la langue de l'installateur. Elle s'applique a ses ecrans.", C_WHITE);
    draw_footer(lang ? "F / E = language   Enter = continue" : "F / E = langue   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_kbd(void)
{
    int H = gfx_height();
    draw_header(lang ? "Keyboard layout" : "Disposition du clavier", 2);
    draw_option(60, 110, 420, kbd == 0, "AZERTY  (Tab)");
    draw_option(60, 148, 420, kbd == 1, "QWERTY  (Tab)");
    char cur[80]; cur[0] = '\0';
    append_str(cur, sizeof cur, lang ? "Current layout: " : "Disposition actuelle : ");
    append_str(cur, sizeof cur, kbd ? "QWERTY" : "AZERTY");
    gfx_text_ui(40, H - 130, cur, C_GREEN);
    gfx_text_ui(40, H - 104, lang ? "The installed system keeps this sign-in keyboard layout."
                                  : "Le systeme installe conserve cette disposition a la connexion.", C_WHITE);
    draw_footer(lang ? "Tab = change   Enter = continue" : "Tab = changer   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_disk(void)
{
    int H = gfx_height();
    int slots[ATA_MAX_DEV];
    int n = present_slots(slots, ATA_MAX_DEV);
    if (n == 0) {
        draw_no_disk(H);
        return;
    }
    if (disk_idx < 0) disk_idx = 0;
    if (disk_idx >= n) disk_idx = n - 1;
    draw_header(lang ? "Choose a disk" : "Choisir un disque", 3);
    for (int i = 0; i < n; i++) {
        int slot = slots[i];
        const struct ata_dev_info *di = ata_dev(slot);
        char info[128]; info[0] = '\0';
        append_str(info, sizeof info, ata_dev_slot_name(slot));
        if (di) {
            append_str(info, sizeof info, "  ");
            append_str(info, sizeof info, di->model);
        }
        append_str(info, sizeof info, "  ");
        append_u64(info, sizeof info, ata_dev_sectors(slot) / 2048);
        append_str(info, sizeof info, lang ? " MiB" : " Mio");
        draw_option(50, 104 + i * 34, 720, i == disk_idx, info);
    }
    gfx_text_ui(40, 104 + n * 34 + 30, lang ? "WARNING: the selected disk will be ERASED."
                                            : "ATTENTION : le disque choisi sera EFFACE.", C_RED);
    if (payload_bytes == 0) {
        gfx_text_ui(40, 104 + n * 34 + 58, lang ? "Install source missing (boot/install.img)."
                                                : "Source d'installation introuvable (boot/install.img).", C_RED);
    }
    draw_footer(lang ? "Tab = next disk   Enter = continue" : "Tab = disque suivant   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_part(void)
{
    int H = gfx_height();
    int slots[ATA_MAX_DEV];
    int n = present_slots(slots, ATA_MAX_DEV);
    if (n == 0) { draw_no_disk(H); return; }
    if (disk_idx >= n) disk_idx = n - 1;
    int slot = slots[disk_idx];
    uint64_t start = 0, count = 0; int can = 0;
    partition_geom(slot, &start, &count, &can);
    if (!can) part_all = 1;
    draw_header(lang ? "Partition the target disk" : "Partitionner le disque cible", 4);
    char line[128]; line[0] = '\0';
    append_str(line, sizeof line, lang ? "System image: " : "Image systeme : ");
    append_u64(line, sizeof line, payload_bytes);
    append_str(line, sizeof line, lang ? " bytes, " : " octets, ");
    append_u64(line, sizeof line, payload_sectors);
    append_str(line, sizeof line, lang ? " sectors (partition 1)" : " secteurs (partition 1)");
    gfx_text_ui(40, 96, line, C_WHITE);

    char opt[160]; opt[0] = '\0';
    append_str(opt, sizeof opt, lang ? "0 - Data partition (type 0x99) on all free space: "
                                     : "0 - Partition de donnees (type 0x99) sur tout l'espace libre : ");
    if (can) {
        append_u64(opt, sizeof opt, (count * 512) / (1024 * 1024));
        append_str(opt, sizeof opt, lang ? " MiB" : " Mio");
    } else {
        append_str(opt, sizeof opt, lang ? "not enough space" : "espace insuffisant");
    }
    draw_option(50, 140, 720, part_all == 0, opt);
    draw_option(50, 178, 720, part_all == 1,
                lang ? "1 - No data partition (whole disk only, no persistence)"
                     : "1 - Aucune partition de donnees (disque entier, sans persistance)");

    char detail[160]; detail[0] = '\0';
    if (can && part_all == 0) {
        append_str(detail, sizeof detail, lang ? "Data partition: start LBA " : "Partition de donnees : LBA debut ");
        append_u64(detail, sizeof detail, start);
        append_str(detail, sizeof detail, lang ? ", sectors " : ", secteurs ");
        append_u64(detail, sizeof detail, count);
        gfx_text_ui(40, 232, detail, C_GREEN);
        gfx_text_ui(40, 260, lang ? "Files, settings and the account are stored there across reboots."
                                  : "Les fichiers, les reglages et le compte y sont conserves entre deux demarrages.", C_WHITE);
    } else {
        gfx_text_ui(40, 232, lang ? "Without a data partition, files are lost at reboot."
                                  : "Sans partition de donnees, les fichiers sont perdus au redemarrage.", C_RED);
    }
    draw_footer(lang ? "Tab / Space = choice   Enter = continue" : "Tab / Espace = choix   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_field(int y, const char *text, int len, int masked)
{
    gfx_round_rect(40, y, 520, 32, 4, C_WHITE);
    gfx_frame(40, y, 520, 32, C_INK);
    char show[40];
    int n = len < 31 ? len : 31;
    for (int i = 0; i < n; i++) show[i] = masked ? '*' : text[i];
    show[n] = '_'; show[n + 1] = '\0';
    gfx_text_ui(50, y + 9, show, C_INK);
}

static void draw_user(void)
{
    int H = gfx_height();
    draw_header(lang ? "Account name" : "Nom du compte", 5);
    gfx_text_ui(40, 100, lang ? "User name (default: user):" : "Nom de l'utilisateur (defaut : user) :", C_WHITE);
    draw_field(132, user_buf, user_len, 0);
    gfx_text_ui(40, 190, lang ? "Allowed: letters, digits, '_', '-', '.'" : "Autorise : lettres, chiffres, '_', '-', '.'", C_WHITE);
    gfx_text_ui(40, H - 104, lang ? "The Windows account remains \"user\" unless you type another name."
                                  : "Le compte Windows reste \"user\" sauf si vous saisissez un autre nom.", C_WHITE);
    draw_footer(lang ? "Type a name   Enter = continue" : "Saisissez un nom   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_pass(void)
{
    int H = gfx_height();
    draw_header(lang ? "Optional password" : "Mot de passe facultatif", 5);
    gfx_text_ui(40, 100, lang ? "Password (leave empty for no password):" : "Mot de passe (laisser vide pour aucun mot de passe) :", C_WHITE);
    draw_field(132, pass_buf, pass_len, 1);
    gfx_text_ui(40, H - 104, lang ? "The password is stored as a salted SHA-256 hash on the disk."
                                  : "Le mot de passe est stocke sous forme de hachage SHA-256 sale sur le disque.", C_WHITE);
    draw_footer(lang ? "Type a password   Enter = continue" : "Saisissez un mot de passe   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_confirm(void)
{
    draw_header(lang ? "Confirm password" : "Confirmer le mot de passe", 5);
    gfx_text_ui(40, 100, lang ? "Type the password again:" : "Saisissez a nouveau le mot de passe :", C_WHITE);
    draw_field(132, confirm_buf, confirm_len, 1);
    if (status[0]) gfx_text_ui(40, 180, status, C_RED);
    draw_footer(lang ? "Enter = continue" : "Entree = continuer", lang ? "Esc = close" : "Echap = fermer");
}

static const char *accent_label(int idx, int english)
{
    static const char *const names_fr[5] = { "Bleu", "Vert", "Violet", "Orange", "Rouge" };
    static const char *const names_en[5] = { "Blue", "Green", "Purple", "Orange", "Red" };
    if (idx < 0 || idx > 4) idx = 0;
    return english ? names_en[idx] : names_fr[idx];
}

static void draw_custom(void)
{
    int H = gfx_height();
    draw_header(lang ? "Personalization" : "Personnalisation", 6);
    gfx_text_ui(40, 96, lang ? "Choose a theme:" : "Choisissez un theme :", C_WHITE);
    draw_option(60, 126, 260, theme == 0, lang ? "C  -  Light" : "C  -  Clair");
    draw_option(60, 164, 260, theme == 1, lang ? "S  -  Dark" : "S  -  Sombre");
    gfx_text_ui(40, 216, lang ? "Choose an accent color:" : "Choisissez une couleur d'accentuation :", C_WHITE);
    for (int i = 0; i < 5; i++) {
        int bx = 64 + i * 70, by = 248;
        if (i == accent)
            gfx_round_rect(bx - 4, by - 4, 32, 32, 16, C_WHITE);
        gfx_round_rect(bx, by, 24, 24, 12,
                       gfx_rgb((accent_rgb[i] >> 16) & 0xff,
                               (accent_rgb[i] >> 8) & 0xff,
                               accent_rgb[i] & 0xff));
        char nb[4]; nb[0] = (char)('1' + i); nb[1] = '\0';
        gfx_text_ui(bx + 12 - gfx_text_ui_width(nb) / 2, by + 34, nb,
                    i == accent ? C_WHITE : C_GREEN);
    }
    char cur[128]; cur[0] = '\0';
    append_str(cur, sizeof cur, lang ? "Current: theme " : "Actuel : theme ");
    append_str(cur, sizeof cur, theme ? (lang ? "Dark" : "Sombre") : (lang ? "Light" : "Clair"));
    append_str(cur, sizeof cur, lang ? ", accent " : ", accent ");
    append_str(cur, sizeof cur, accent_label(accent, lang));
    gfx_text_ui(40, 326, cur, C_GREEN);
    gfx_text_ui(40, H - 130, lang ? "The theme and accent apply at the first sign-in of the installed system."
                                  : "Le theme et la couleur d'accentuation s'appliquent a la premiere connexion du systeme installe.", C_WHITE);
    draw_footer(lang ? "C / S = theme   1-5 or Tab = accent   Enter = continue"
                     : "C / S = theme   1-5 ou Tab = accent   Entree = continuer",
                lang ? "Esc = close" : "Echap = fermer");
}

static void draw_summary(void)
{
    int H = gfx_height();
    int slots[ATA_MAX_DEV];
    int n = present_slots(slots, ATA_MAX_DEV);
    if (n == 0) { draw_no_disk(H); return; }
    if (disk_idx >= n) disk_idx = n - 1;
    int slot = slots[disk_idx];
    uint64_t start = 0, count = 0; int can = 0;
    partition_geom(slot, &start, &count, &can);
    draw_header(lang ? "Summary" : "Resume", 7);
    char line[160];

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "Language: " : "Langue : ");
    append_str(line, sizeof line, lang ? "English" : "Francais");
    gfx_text_ui(60, 96, line, C_WHITE);

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "Keyboard: " : "Clavier : ");
    append_str(line, sizeof line, kbd ? "QWERTY" : "AZERTY");
    gfx_text_ui(60, 122, line, C_WHITE);

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "Target disk: " : "Disque cible : ");
    append_str(line, sizeof line, ata_dev_slot_name(slot));
    if (ata_dev(slot)) { append_str(line, sizeof line, "  "); append_str(line, sizeof line, ata_dev(slot)->model); }
    gfx_text_ui(60, 148, line, C_WHITE);

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "Partition: " : "Partition : ");
    if (part_all == 0 && can) {
        append_str(line, sizeof line, lang ? "data partition 0x99, LBA " : "partition de donnees 0x99, LBA ");
        append_u64(line, sizeof line, start);
        append_str(line, sizeof line, lang ? " + " : " + ");
        append_u64(line, sizeof line, count);
        append_str(line, sizeof line, lang ? " sectors" : " secteurs");
    } else {
        append_str(line, sizeof line, lang ? "none (whole disk)" : "aucune (disque entier)");
    }
    gfx_text_ui(60, 174, line, C_WHITE);

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "User: " : "Utilisateur : ");
    append_str(line, sizeof line, user_buf);
    append_str(line, sizeof line, password_set ? (lang ? "  (password set)" : "  (mot de passe defini)")
                                               : (lang ? "  (no password)" : "  (sans mot de passe)"));
    gfx_text_ui(60, 200, line, C_WHITE);

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "System image: " : "Image systeme : ");
    append_u64(line, sizeof line, payload_bytes);
    append_str(line, sizeof line, lang ? " bytes" : " octets");
    gfx_text_ui(60, 226, line, C_WHITE);

    line[0] = '\0';
    append_str(line, sizeof line, lang ? "Personalization: theme " : "Personnalisation : theme ");
    append_str(line, sizeof line, theme ? (lang ? "Dark" : "Sombre") : (lang ? "Light" : "Clair"));
    append_str(line, sizeof line, lang ? ", accent " : ", accent ");
    append_str(line, sizeof line, accent_label(accent, lang));
    gfx_text_ui(60, 252, line, C_WHITE);

    gfx_text_ui(60, 290, lang ? "WARNING: all data on the target disk will be replaced."
                              : "ATTENTION : toutes les donnees du disque cible seront remplacees.", C_RED);
    gfx_text_ui(60, 316, lang ? "The live system stays untouched until you reboot."
                              : "Le systeme en direct reste intact jusqu'au redemarrage.", C_GREEN);
    gfx_text_ui(60, 344, lang ? "P = personalization (theme, accent)"
                              : "P = personnalisation (theme, accent)", C_GREEN);
    draw_footer(lang ? "Enter = install now   P = personalize" : "Entree = installer maintenant   P = personnaliser",
                lang ? "Esc = cancel" : "Echap = annuler");
}

static void draw_progress(int W, int H)
{
    draw_header(lang ? "Installing WindClone..." : "Installation de Windclone...", 7);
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
    gfx_text_ui(40, H / 2 + 100, lang ? "Writing the disk - do not power off." : "Ecriture du disque - ne pas eteindre.", C_WHITE);
}

static void draw_done(int W, int H)
{
    (void)W;
    draw_centered(H / 2 - 74, lang ? "Installation complete" : "Installation terminee");
    char line[160];
    line[0] = '\0';
    append_str(line, sizeof line, lang ? "System written on " : "Systeme ecrit sur ");
    append_str(line, sizeof line, ata_dev_slot_name(selected_slot));
    gfx_text_ui(60, H / 2 - 30, line, C_GREEN);
    if (part_all == 0) {
        line[0] = '\0';
        append_str(line, sizeof line, lang ? "Data partition created for user " : "Partition de donnees creee pour l'utilisateur ");
        append_str(line, sizeof line, user_buf);
        append_str(line, sizeof line, password_set ? (lang ? " (password set)" : " (mot de passe defini)")
                                                   : (lang ? " (no password)" : " (sans mot de passe)"));
        gfx_text_ui(60, H / 2 + 2, line, C_WHITE);
    }
    gfx_text_ui(60, H / 2 + 34, lang ? "The disk now boots WindClone without the CD."
                                     : "Le disque demarre Windclone sans le CD.", C_WHITE);
    gfx_text_ui(60, H / 2 + 62, lang ? "Remove the CD or keep it out of the boot order."
                                     : "Retirez le CD ou sortez-le de l'ordre de demarrage.", C_WHITE);
    {
        char pbuf[128]; pbuf[0] = '\0';
        append_str(pbuf, sizeof pbuf, lang ? "First use: theme " : "Premiere utilisation : theme ");
        append_str(pbuf, sizeof pbuf, theme ? (lang ? "Dark" : "Sombre") : (lang ? "Light" : "Clair"));
        append_str(pbuf, sizeof pbuf, lang ? ", accent " : ", accent ");
        append_str(pbuf, sizeof pbuf, accent_label(accent, lang));
        gfx_text_ui(60, H / 2 + 90, pbuf, C_GREEN);
    }
    draw_footer(lang ? "Enter = reboot" : "Entree = redemarrer", NULL);
}

/* Build the seeded store: etc/accounts and etc/keyboard. Returns the number
 * of files written (0 on failure). */
static void build_account_line(char *out, int cap, const char *user, const char *pass)
{
    uint8_t salt[16];
    int ul = 0; while (user[ul] && ul < 31) ul++;
    for (int i = 0; i < 16; i++)
        salt[i] = (uint8_t)(0x31 + i * 7 + ul * 3 + (ul > 0 ? (unsigned char)user[0] : 0));
    uint8_t hash[32];
    sha256_ctx c;
    sha256_init(&c);
    sha256_update(&c, salt, 16);
    int pl = 0; while (pass[pl] && pl < 31) pl++;
    if (pl > 0) sha256_update(&c, pass, (size_t)pl);
    sha256_final(&c, hash);
    static const char *hexd = "0123456789abcdef";
    int n = 0;
    for (int i = 0; user[i] && n < cap - 10; i++) out[n++] = user[i];
    out[n++] = '|';
    out[n++] = '0';
    out[n++] = '|';
    for (int i = 0; i < 16; i++) { out[n++] = hexd[salt[i] >> 4]; out[n++] = hexd[salt[i] & 15]; }
    out[n++] = '|';
    for (int i = 0; i < 32; i++) { out[n++] = hexd[hash[i] >> 4]; out[n++] = hexd[hash[i] & 15]; }
    out[n++] = '|';
    out[n++] = pl > 0 ? '1' : '0';
    out[n++] = '\n';
    out[n] = '\0';
}

static int seed_store(int slot, uint64_t start, uint64_t count)
{
    char kbd_data[16];
    const char *k = kbd ? "qwerty\n" : "azerty\n";
    int klen = 0;
    while (k[klen]) { kbd_data[klen] = k[klen]; klen++; }
    char acc[256];
    build_account_line(acc, (int)sizeof acc, user_buf, pass_buf);
    int alen = 0; while (acc[alen]) alen++;
    /* settings.ini: an installed system boots straight to the desktop as the
     * chosen account (no OOBE) with the language picked in the wizard. */
    char cfg[192]; int clen = 0;
    const char *p1 = "[utilisateur]\nnom=";
    for (int i = 0; p1[i]; i++) cfg[clen++] = p1[i];
    for (int i = 0; user_buf[i] && clen < 120; i++) cfg[clen++] = user_buf[i];
    const char *p3 = "\n[bureau]\nfond=0\naccent=";
    for (int i = 0; p3[i]; i++) cfg[clen++] = p3[i];
    cfg[clen++] = (char)('0' + (accent >= 0 && accent <= 4 ? accent : 0));
    const char *p4 = "\ntheme=";
    for (int i = 0; p4[i]; i++) cfg[clen++] = p4[i];
    cfg[clen++] = theme ? '1' : '0';
    const char *p5 = "\n[reseau]\nactif=1\ndhcp=1\nlang=";
    for (int i = 0; p5[i]; i++) cfg[clen++] = p5[i];
    cfg[clen++] = lang ? '1' : '0';
    cfg[clen++] = '\n';
    cfg[clen] = '\0';

    static uint8_t idx[512];
    memset(idx, 0, sizeof idx);
    /* entry 0: etc/keyboard */
    memcpy(idx, "etc/keyboard", 12);
    put_u64(idx + 64, (uint64_t)klen);
    idx[72] = 0;
    put_u64(idx + 76, 0);
    /* entry 1: etc/accounts at data offset 512 */
    uint8_t *e1 = idx + 128;
    memcpy(e1, "etc/accounts", 12);
    put_u64(e1 + 64, (uint64_t)alen);
    e1[72] = 0;
    put_u64(e1 + 76, 512);
    /* entry 2: settings.ini at data offset 1024 */
    uint8_t *e2 = idx + 256;
    memcpy(e2, "settings.ini", 12);
    put_u64(e2 + 64, (uint64_t)clen);
    e2[72] = 0;
    put_u64(e2 + 76, 1024);

    uint64_t idx_sectors = 1;
    uint64_t data_lba = start + 1 + idx_sectors;
    uint64_t data_bytes = 1024 + ((clen + 511) / 512) * 512;
    if (1 + idx_sectors + data_bytes / 512 > count)
        return 0;

    memset(wbuf, 0, WRITE_CHUNK * 512);
    memcpy(wbuf, kbd_data, (size_t)klen);
    memcpy(wbuf + 512, acc, (size_t)alen);
    memcpy(wbuf + 1024, cfg, (size_t)clen);
    uint32_t data_sectors = (uint32_t)(data_bytes / 512);

    uint8_t hdr[512];
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "WINDCLONE-DISK", 14);
    put_u32(hdr + 16, STORE_VERSION);
    put_u32(hdr + 20, 3);

    if (ata_dev_write(slot, start + 1, 1, idx) != 0) return 0;
    if (ata_dev_write(slot, data_lba, data_sectors, wbuf) != 0) return 0;
    if (ata_dev_write(slot, start, 1, hdr) != 0) return 0;
    ata_dev_flush(slot);
    return 3;
}

static int install_partition(int slot, uint64_t start, uint64_t count)
{
    uint8_t sec[512];
    if (ata_dev_read(slot, 0, 1, sec) != 0) return -1;
    uint8_t *p = sec + 446 + 16;      /* MBR entry 2 */
    memset(p, 0, 16);
    p[0] = 0x00;                       /* not bootable */
    p[1] = 0xFE; p[2] = 0xFF; p[3] = 0xFF;
    p[4] = PART_TYPE;
    p[5] = 0xFE; p[6] = 0xFF; p[7] = 0xFF;
    put_u32(p + 8, (uint32_t)start);
    put_u32(p + 12, (uint32_t)count);
    sec[510] = 0x55; sec[511] = 0xAA;
    if (ata_dev_write(slot, 0, 1, sec) != 0) return -2;
    ata_dev_flush(slot);
    uint8_t back[512];
    if (ata_dev_read(slot, 0, 1, back) != 0) return -3;
    if (memcmp(back + 446 + 16, p, 16) != 0) return -4;
    /* Keep a copy of the complete MBR (boot code + 0x99 entry) just before
     * the data partition; the recovery console restores it when the boot
     * sector or the partition entry is damaged. */
    if (start >= 1) {
        if (ata_dev_write(slot, start - 1, 1, back) != 0) return -5;
        ata_dev_flush(slot);
        serial_write("installer: mbr backup lba=");
        serial_write_dec(start - 1);
        serial_write("\n");
    }
    serial_write("installer: partition start=");
    serial_write_dec(start);
    serial_write(" sectors=");
    serial_write_dec(count);
    serial_write(" type=0x99\n");
    return 0;
}

/* Write the raw image, verify sector 0 and the last sector, create and seed
 * the data partition, detach the disk from the live store. Returns 0 ok. */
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

    uint64_t start = 0, count = 0; int can = 0;
    partition_geom(slot, &start, &count, &can);
    if (part_all == 0 && can) {
        if (install_partition(slot, start, count) != 0) {
            serial_write("installer: partition failed\n");
            cpy(status, lang ? "Partition step failed." : "Creation de la partition impossible.");
            return -6;
        }
        int seeded = seed_store(slot, start, count);
        if (seeded <= 0) {
            serial_write("installer: store seed failed\n");
            cpy(status, lang ? "Could not create the data partition." : "Impossible de creer la partition de donnees.");
            return -7;
        }
        serial_write("installer: store seeded files=");
        serial_write_dec((uint64_t)seeded);
        serial_write("\n");
    } else if (part_all == 0 && !can) {
        part_all = 1;
        serial_write("installer: partition skipped no space\n");
    }
    serial_write("installer: account user=");
    serial_write(user_buf);
    serial_write(" password=");
    serial_write_dec(password_set ? 1 : 0);
    serial_write("\n");

    disk_detach_for_install();
    serial_write("installer: complete disk=");
    serial_write(ata_dev_slot_name(slot));
    serial_write(" slot=");
    serial_write_dec((uint64_t)slot);
    serial_write(" sectors=");
    serial_write_dec(payload_sectors);
    serial_write(" bytes=");
    serial_write_dec(payload_bytes);
    serial_write(" partition=");
    if (part_all == 0) {
        serial_write("0x99 start=");
        serial_write_dec(start);
        serial_write(" sectors=");
        serial_write_dec(count);
    } else {
        serial_write("none");
    }
    serial_write(" user=");
    serial_write(user_buf);
    serial_write("\n");
    return 0;
}

static void log_summary(void)
{
    int slots[ATA_MAX_DEV];
    int n = present_slots(slots, ATA_MAX_DEV);
    if (disk_idx >= n) disk_idx = n > 0 ? n - 1 : 0;
    serial_write("installer: summary lang=");
    serial_write(lang ? "en" : "fr");
    serial_write(" keyboard=");
    serial_write(kbd ? "qwerty" : "azerty");
    serial_write(" disk=");
    serial_write(n > 0 ? ata_dev_slot_name(slots[disk_idx]) : "none");
    serial_write(" partition=");
    serial_write(part_all == 0 ? "data0x99" : "none");
    serial_write(" user=");
    serial_write(user_buf);
    serial_write(" password=");
    serial_write_dec(password_set ? 1 : 0);
    serial_write(" theme=");
    serial_write(theme ? "dark" : "light");
    serial_write(" accent=");
    serial_write_dec((uint64_t)accent);
    serial_write("\n");
}

void installer_open(void)
{
    active = 1;
    screen = SCR_LANG;
    lang = 0;
    kbd = 0;
    disk_idx = 0;
    part_all = 0;
    theme = 0;
    accent = 0;
    cpy(user_buf, "user");
    user_len = 4;
    user_fresh = 1;
    pass_len = 0; pass_buf[0] = '\0';
    confirm_len = 0; confirm_buf[0] = '\0';
    password_set = 0;
    selected_slot = -1;
    status[0] = '\0';
    progress = 0;
    write_started = 0;
    write_failed = 0;
    no_disk_logged = 0;
    refresh_payload();
    serial_write("installer: opened\n");
    serial_write("installer: step language\n");
    if (payload_bytes == 0) {
        serial_write("installer: payload missing\n");
    } else {
        serial_write("installer: payload ");
        serial_write_dec(payload_bytes);
        serial_write(" bytes\n");
    }
    auto_mode = 0;
    if (auto_pending) {
        auto_pending = 0;
        auto_mode = 1;
        startup_auto();
    }
}

int installer_active(void) { return active; }
void installer_close(void) { active = 0; }

static void go_account(void)
{
    screen = SCR_USER;
    serial_write("installer: step account\n");
}

static void go_custom(void)
{
    screen = SCR_CUSTOM;
    serial_write("installer: step personalization\n");
}

static void go_summary(void)
{
    screen = SCR_SUMMARY;
    log_summary();
    serial_write("installer: step summary\n");
}

void installer_key(int ch)
{
    if (!active) return;
    if (screen == SCR_WRITE) {
        /* While writing, ignore Escape so the disk is never left half written. */
        return;
    }
    if (ch == 27) {
        serial_write("installer: closed\n");
        installer_close();
        return;
    }

    if (screen == SCR_LANG) {
        if (ch == 'f' || ch == 'F') lang = 0;
        else if (ch == 'e' || ch == 'E') lang = 1;
        else if (ch == '\n') {
            screen = SCR_KBD;
            serial_write("installer: step keyboard\n");
        }
        return;
    }
    if (screen == SCR_KBD) {
        if (ch == '\t' || ch == 'a' || ch == 'A' || ch == 'q' || ch == 'Q') kbd = !kbd;
        else if (ch == '\n') {
            int slots[ATA_MAX_DEV];
            int n = present_slots(slots, ATA_MAX_DEV);
            refresh_payload();
            disk_idx = 0;
            if (n == 0) {
                serial_write("installer: no disk\n");
                cpy(status, lang ? "No disk detected." : "Aucun disque detecte.");
                no_disk_logged = 1;
                serial_write("installer: refused, no disk\n");
            } else {
                selected_slot = slots[0];
                serial_write("installer: disk found ");
                serial_write(ata_dev_slot_name(selected_slot));
                serial_write("\n");
            }
            screen = SCR_DISK;
            serial_write("installer: step disk\n");
        }
        return;
    }
    if (screen == SCR_DISK) {
        int slots[ATA_MAX_DEV];
        int n = present_slots(slots, ATA_MAX_DEV);
        if (n == 0) {
            if (ch == '\n' || ch == 'o' || ch == 'O' || ch == 'y' || ch == 'Y') {
                if (!no_disk_logged) serial_write("installer: no disk\n");
                serial_write("installer: refused, no disk\n");
                cpy(status, lang ? "No disk detected." : "Aucun disque detecte.");
            }
            return;
        }
        if (ch == 'r' || ch == 'R') {
            refresh_payload();
            return;
        }
        if (ch == 256 + 1 || ch == 'k' || ch == 'K') {          /* up */
            disk_idx = (disk_idx + n - 1) % n;
            selected_slot = slots[disk_idx];
            return;
        }
        if (ch == 256 + 2 || ch == 'j' || ch == 'J' || ch == '\t') { /* down */
            disk_idx = (disk_idx + 1) % n;
            selected_slot = slots[disk_idx];
            return;
        }
        if (ch == '\n' || ch == ' ') {
            selected_slot = slots[disk_idx];
            serial_write("installer: disk selected ");
            serial_write(ata_dev_slot_name(selected_slot));
            serial_write("\n");
            serial_write("installer: step partition\n");
            screen = SCR_PART;
        }
        return;
    }
    if (screen == SCR_PART) {
        int slots[ATA_MAX_DEV];
        int n = present_slots(slots, ATA_MAX_DEV);
        if (n == 0) { screen = SCR_DISK; return; }
        if (disk_idx >= n) disk_idx = n - 1;
        uint64_t start = 0, count = 0; int can = 0;
        partition_geom(slots[disk_idx], &start, &count, &can);
        if (ch == 256 + 1 || ch == 256 + 2 || ch == '\t' || ch == ' ' || ch == 'p' || ch == 'P') {
            if (can) part_all = part_all ? 0 : 1;
            return;
        }
        if (ch == '\n') {
            if (!can) part_all = 1;
            log_summary();
            go_account();
        }
        return;
    }
    if (screen == SCR_USER) {
        if (ch == '\b' || ch == 127) {
            if (user_fresh) { user_fresh = 0; user_len = 0; user_buf[0] = '\0'; }
            else if (user_len > 0) { user_len--; user_buf[user_len] = '\0'; }
            return;
        }
        if (ch == '\n') {
            if (user_len == 0) { cpy(user_buf, "user"); user_len = 4; }
            serial_write("installer: step account password\n");
            screen = SCR_PASS;
            return;
        }
        if (ch >= 32 && ch < 127) {
            int ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                     (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
            if (!ok) return;
            if (user_fresh) { user_fresh = 0; user_len = 0; user_buf[0] = '\0'; }
            if (user_len < 31) { user_buf[user_len++] = (char)ch; user_buf[user_len] = '\0'; }
        }
        return;
    }
    if (screen == SCR_PASS) {
        if (ch == '\b' || ch == 127) {
            if (pass_len > 0) { pass_len--; pass_buf[pass_len] = '\0'; }
            return;
        }
        if (ch == '\n') {
            if (pass_len == 0) {
                password_set = 0;
                go_summary();
            } else {
                confirm_len = 0; confirm_buf[0] = '\0'; status[0] = '\0';
                screen = SCR_CONFIRM;
            }
            return;
        }
        if (ch >= 32 && ch < 127 && pass_len < 31) {
            pass_buf[pass_len++] = (char)ch;
            pass_buf[pass_len] = '\0';
        }
        return;
    }
    if (screen == SCR_CONFIRM) {
        if (ch == '\b' || ch == 127) {
            if (confirm_len > 0) { confirm_len--; confirm_buf[confirm_len] = '\0'; }
            return;
        }
        if (ch == '\n') {
            int same = 1;
            for (int i = 0; i <= pass_len; i++)
                if (pass_buf[i] != confirm_buf[i]) { same = 0; break; }
            if (!same) {
                serial_write("installer: password mismatch\n");
                cpy(status, lang ? "Passwords do not match. Try again." : "Les mots de passe ne correspondent pas. Reessayez.");
                confirm_len = 0; confirm_buf[0] = '\0';
                return;
            }
            password_set = 1;
            go_summary();
            return;
        }
        if (ch >= 32 && ch < 127 && confirm_len < 31) {
            confirm_buf[confirm_len++] = (char)ch;
            confirm_buf[confirm_len] = '\0';
        }
        return;
    }
    if (screen == SCR_CUSTOM) {
        if (ch == 'c' || ch == 'C') { theme = 0; return; }
        if (ch == 's' || ch == 'S') { theme = 1; return; }
        if (ch >= '1' && ch <= '5') { accent = ch - '1'; return; }
        if (ch == '0') { accent = 0; return; }
        if (ch == '\t' || ch == ' ' || ch == 256 + 3 || ch == 256 + 4) {
            accent = (accent + 1) % 5;
            return;
        }
        if (ch == '\n') {
            serial_write("installer: personalization theme=");
            serial_write(theme ? "dark" : "light");
            serial_write(" accent=");
            serial_write_dec((uint64_t)accent);
            serial_write("\n");
            go_summary();
        }
        return;
    }
    if (screen == SCR_SUMMARY) {
        if (ch == 'p' || ch == 'P') {
            go_custom();
            return;
        }
        if (ch == '\n') {
            screen = SCR_WRITE;
            progress = 0;
            status[0] = '\0';
            write_started = 0;
            write_failed = 0;
            serial_write("installer: installing\n");
        }
        return;
    }
    if (screen == SCR_DONE) {
        if (ch == '\n') {
            serial_write("installer: rebooting\n");
            power_reboot();
        }
        return;
    }
}

void installer_draw(int W, int H)
{
    gfx_fill(0, 0, W, H, C_BG);

    if (screen == SCR_LANG) { draw_lang(); return; }
    if (screen == SCR_KBD) { draw_kbd(); return; }
    if (screen == SCR_DISK) { draw_disk(); return; }
    if (screen == SCR_PART) { draw_part(); return; }
    if (screen == SCR_USER) { draw_user(); return; }
    if (screen == SCR_PASS) { draw_pass(); return; }
    if (screen == SCR_CONFIRM) { draw_confirm(); return; }
    if (screen == SCR_CUSTOM) { draw_custom(); return; }
    if (screen == SCR_SUMMARY) { draw_summary(); return; }
    if (screen == SCR_WRITE) {
        if (!write_started) {
            write_started = 1;
            int slots[ATA_MAX_DEV];
            int n = present_slots(slots, ATA_MAX_DEV);
            if (n == 0 || selected_slot < 0) {
                write_failed = 1;
                cpy(status, lang ? "No disk." : "Aucun disque.");
                serial_write("installer: failed no disk\n");
            } else if (install_image(selected_slot) == 0) {
                progress = 100;
                screen = SCR_DONE;
                cpy(status, lang ? "Done." : "Termine.");
                if (auto_mode) {
                    /* Show the completion screen briefly, then reboot with no
                     * key press at all. */
                    gfx_fill(0, 0, W, H, C_BG);
                    draw_done(W, H);
                    gfx_flip();
                    serial_write("installer: auto rebooting\n");
                    uint64_t t0 = timer_ticks();
                    while (timer_ticks() - t0 < 250) hlt();
                    serial_write("installer: rebooting\n");
                    power_reboot();
                }
            } else {
                write_failed = 1;
                serial_write("installer: failed\n");
            }
        }
        draw_progress(W, H);
        if (write_failed) {
            gfx_text_ui(40, H - 70, lang ? "Esc = close" : "Echap = fermer", C_WHITE);
        }
        return;
    }
    if (screen == SCR_DONE) { draw_done(W, H); return; }
}
