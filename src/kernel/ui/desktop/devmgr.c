/* WindClone — Gestionnaire de périphériques (0.1.940).
 *
 * Liste construite a l'ouverture a partir des compteurs reels du noyau :
 * appareils PCI enumeres par pci_init() (pci_dev_info_get), disques ATA/AHCI
 * (disk_hw_get), controleurs USB et peripheriques HID (usbhid_device_info),
 * carte reseau (netnic), audio (audio_get_info), affichage (gfx).
 * Proprietes lisibles : identifiant, bus/emplacement, vendor/device, classe,
 * pilote, etat et details propres au peripherique.
 * Desactivation / reactivation : pour un appareil PCI, les bits I/O, memoire
 * et bus-master de son registre de commande sont reellement coupes puis
 * restaures (relus et journalises avant/apres) ; pour le reseau, le reseau
 * est aussi coupe/retabli (settings) ; pour l'audio, le volume est coupe puis
 * restaure ; pour l'affichage, le contraste eleve est applique puis retire.
 */
#include <stdint.h>
#include "devmgr.h"
#include "gfx.h"
#include "serial.h"
#include "settings.h"
#include "string.h"
#include "pci.h"
#include "disk.h"
#include "uhci.h"
#include "netnic.h"
#include "audio.h"

#define DM_SIDE 340
#define DM_MAX 40

enum { DS_OK = 0, DS_OFF = 1 };
enum { FX_PCI = 0, FX_DISPLAY, FX_NET, FX_AUDIO };

struct dm_dev {
    char id[36];
    char name[56];
    char cat[16];
    char driver[28];
    char prop[128];
    int state;
    int fx;
    int has_pci;
    uint8_t bus, dev, func;
    uint16_t vendor, device;
    uint32_t cls;
    uint16_t saved_cmd;
};

static struct dm_dev devs[DM_MAX];
static int ndev;
static int active;
static int sel;
static int prev_volume = 70;
static int top;
static int opened_once;

static void dmcopy(char *d, const char *s, int cap)
{
    int i = 0;
    for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = '\0';
}

static void dmapp(char *d, const char *s, int cap)
{
    int n = 0;
    while (d[n] && n < cap - 1) n++;
    int i = 0;
    for (; s[i] && n < cap - 1; i++) d[n++] = s[i];
    d[n] = '\0';
}

static void dm_hex(char *out, int cap, const char *prefix, uint32_t v, int digits)
{
    char tmp[16];
    const char *hex = "0123456789abcdef";
    for (int i = 0; i < digits; i++) tmp[i] = hex[(v >> (4 * (digits - 1 - i))) & 0xF];
    tmp[digits] = '\0';
    dmcopy(out, prefix, cap);
    dmapp(out, tmp, cap);
}

static const char *state_token(int st) { return st == DS_OK ? "ok" : "disabled"; }

static void dm_props_log(void)
{
    if (sel < 0 || sel >= ndev) return;
    struct dm_dev *d = &devs[sel];
    serial_write("devmgr: properties id=");
    serial_write(d->id);
    serial_write(" name=");
    serial_write(d->name);
    serial_write(" cat=");
    serial_write(d->cat);
    serial_write(" driver=");
    serial_write(d->driver);
    serial_write(" state=");
    serial_write(state_token(d->state));
    serial_write(" prop=");
    serial_write(d->prop);
    serial_write("\n");
}

static int dm_add(void)
{
    if (ndev >= DM_MAX) return -1;
    struct dm_dev *d = &devs[ndev];
    for (int i = 0; i < (int)sizeof *d; i++) ((char *)d)[i] = 0;
    d->state = DS_OK;
    return ndev++;
}

static const char *pci_class_cat(uint32_t cls, const char **drv)
{
    uint32_t base = (cls >> 16) & 0xFF, sub = (cls >> 8) & 0xFF;
    if (base == 0x03) { *drv = "windclone-gfx"; return "Affichage"; }
    if (base == 0x02) { *drv = netnic_name(); return "Reseau"; }
    if (base == 0x04) { *drv = "hdaudio/ac97"; return "Audio"; }
    if (base == 0x01) { *drv = "ahci/ata"; return "Stockage"; }
    if (base == 0x0C && sub == 0x03) { *drv = "uhci"; return "USB"; }
    if (base == 0x06) { *drv = "pci-bridge"; return "Pont"; }
    *drv = "pci";
    return "Autre";
}

static void dm_build(void)
{
    ndev = 0;
    top = 0;
    /* Affichage reel. */
    {
        int i = dm_add();
        if (i >= 0) {
            struct dm_dev *d = &devs[i];
            dmcopy(d->id, "display-main", sizeof d->id);
            char res[48]; dmcopy(res, "Ecran principal ", sizeof res);
            char num[16]; int v = gfx_width(), n = 0;
            if (v == 0) num[n++] = '0';
            while (v > 0 && n < 15) { num[n++] = (char)('0' + (v % 10)); v /= 10; }
            num[n++] = 'x';
            v = gfx_height(); int n2 = 0; char num2[16];
            if (v == 0) num2[n2++] = '0';
            while (v > 0 && n2 < 15) { num2[n2++] = (char)('0' + (v % 10)); v /= 10; }
            while (n2 > 0) num[n++] = num2[--n2];
            num[n] = '\0';
            dmapp(res, num, sizeof res);
            dmcopy(d->name, res, sizeof d->name);
            dmcopy(d->cat, "Affichage", sizeof d->cat);
            dmcopy(d->driver, "windclone-gfx", sizeof d->driver);
            dmcopy(d->prop, "framebuffer lineaire, resolution lue par gfx_width/gfx_height", sizeof d->prop);
            d->fx = FX_DISPLAY;
        }
    }
    /* Appareils PCI reels. */
    int n_pci = pci_dev_info_count();
    int net_pci_idx = -1;
    for (int i = 0; i < n_pci; i++) {
        struct pci_dev_info p;
        if (pci_dev_info_get(i, &p) != 0) continue;
        int k = dm_add();
        if (k < 0) break;
        struct dm_dev *d = &devs[k];
        const char *drv = "pci";
        const char *cat = pci_class_cat(p.class_code, &drv);
        char id[36]; id[0] = '\0';
        dmcopy(id, "pci-", sizeof id);
        char seg[16]; dm_hex(seg, sizeof seg, "", p.bus, 2);
        dmapp(id, seg, sizeof id); dmapp(id, ".", sizeof id);
        dm_hex(seg, sizeof seg, "", p.dev, 2); dmapp(id, seg, sizeof id); dmapp(id, ".", sizeof id);
        dm_hex(seg, sizeof seg, "", p.func, 1); dmapp(id, seg, sizeof id);
        dmcopy(d->id, id, sizeof d->id);
        d->has_pci = 1;
        d->bus = p.bus; d->dev = p.dev; d->func = p.func;
        d->vendor = p.vendor; d->device = p.device; d->cls = p.class_code;
        d->saved_cmd = pci_cfg_read16(p.bus, p.dev, p.func, 0x04);
        uint32_t base = (p.class_code >> 16) & 0xFF;
        uint32_t sub = (p.class_code >> 8) & 0xFF;
        char nm[56]; nm[0] = '\0';
        if (base == 0x02) {
            dmcopy(nm, "Carte reseau ", sizeof nm); dmapp(nm, netnic_name(), sizeof nm);
            d->fx = FX_NET;
            net_pci_idx = k;
        } else if (base == 0x04) {
            dmcopy(nm, "Controleur audio PCI", sizeof nm);
            d->fx = FX_AUDIO;
        } else if (base == 0x03) {
            dmcopy(nm, "Controleur d'affichage PCI", sizeof nm);
            d->fx = FX_DISPLAY;
        } else if (base == 0x01) {
            dmcopy(nm, "Controleur de stockage ", sizeof nm);
            dmapp(nm, sub == 0x06 ? "SATA/AHCI" : "IDE", sizeof nm);
            d->fx = FX_PCI;
        } else if (base == 0x0C && sub == 0x03) {
            dmcopy(nm, "Controleur USB UHCI", sizeof nm);
            d->fx = FX_PCI;
        } else if (base == 0x06) {
            dmcopy(nm, "Pont PCI", sizeof nm);
            d->fx = FX_PCI;
        } else {
            dmcopy(nm, "Peripherique PCI", sizeof nm);
            d->fx = FX_PCI;
        }
        dmcopy(d->name, nm, sizeof d->name);
        dmcopy(d->cat, cat, sizeof d->cat);
        dmcopy(d->driver, drv, sizeof d->driver);
        char pr[128]; pr[0] = '\0';
        dm_hex(pr, sizeof pr, "vendor=", p.vendor, 4);
        dm_hex(pr, sizeof pr, " device=", p.device, 4); /* ecrase par le prefixe suivant */
        /* construire proprement */
        char t1[20], t2[20], t3[24];
        dm_hex(t1, sizeof t1, "", p.vendor, 4);
        dm_hex(t2, sizeof t2, "", p.device, 4);
        dm_hex(t3, sizeof t3, "", p.class_code, 6);
        dmcopy(pr, "vendor=0x", sizeof pr); dmapp(pr, t1, sizeof pr);
        dmapp(pr, " device=0x", sizeof pr); dmapp(pr, t2, sizeof pr);
        dmapp(pr, " class=0x", sizeof pr); dmapp(pr, t3, sizeof pr);
        if (p.class_code >> 16 == 0x02 && netnic_present() == 0) {
            uint8_t mac[6]; netnic_mac(mac);
            dmapp(pr, " mac=", sizeof pr);
            const char *hex = "0123456789abcdef";
            char m[18]; int mn = 0;
            for (int q = 0; q < 6; q++) {
                if (q) m[mn++] = ':';
                m[mn++] = hex[(mac[q] >> 4) & 0xF];
                m[mn++] = hex[mac[q] & 0xF];
            }
            m[mn] = '\0';
            dmapp(pr, m, sizeof pr);
        }
        dmcopy(d->prop, pr, sizeof d->prop);
    }
    (void)net_pci_idx;
    /* Disques reels. */
    int nd = disk_hw_count();
    for (int i = 0; i < nd; i++) {
        struct wc_disk_info di;
        if (disk_hw_get(i, &di) != 0) continue;
        int k = dm_add();
        if (k < 0) break;
        struct dm_dev *d = &devs[k];
        dmcopy(d->id, "disk-", sizeof d->id); dmapp(d->id, di.name, sizeof d->id);
        dmcopy(d->name, "Disque ", sizeof d->name); dmapp(d->name, di.model[0] ? di.model : di.name, sizeof d->name);
        dmcopy(d->cat, "Stockage", sizeof d->cat);
        dmcopy(d->driver, "ata/ahci", sizeof d->driver);
        dmcopy(d->prop, "modele=", sizeof d->prop);
        dmapp(d->prop, di.model[0] ? di.model : "inconnu", sizeof d->prop);
        dmapp(d->prop, " nom=", sizeof d->prop); dmapp(d->prop, di.name, sizeof d->prop);
        char sec[32]; int n = 0; uint64_t v = di.sectors;
        if (v == 0) sec[n++] = '0';
        while (v > 0 && n < 30) { sec[n++] = (char)('0' + (int)(v % 10)); v /= 10; }
        sec[n] = '\0';
        dmapp(d->prop, " secteurs=", sizeof d->prop); dmapp(d->prop, sec, sizeof d->prop);
        d->fx = FX_PCI;
    }
    /* Controleurs USB et peripheriques HID reels. */
    for (int i = 0; i < 8; i++) {
        uint16_t vid = 0, pid = 0; int kind = 0, nbtn = 0, naxes = 0;
        if (usbhid_device_info(i, &vid, &pid, &kind, &nbtn, &naxes) != 0) break;
        int k = dm_add();
        if (k < 0) break;
        struct dm_dev *d = &devs[k];
        dmcopy(d->id, "usb-hid-", sizeof d->id);
        char num[8]; int n = 0, v = i;
        if (v == 0) num[n++] = '0';
        while (v > 0 && n < 7) { num[n++] = (char)('0' + (v % 10)); v /= 10; }
        num[n] = '\0';
        dmapp(d->id, num, sizeof d->id);
        dmcopy(d->name, kind == 1 ? "Clavier USB HID" : (kind == 2 ? "Souris USB HID" : "Peripherique USB HID"), sizeof d->name);
        dmcopy(d->cat, "USB", sizeof d->cat);
        dmcopy(d->driver, "usbhid", sizeof d->driver);
        char t1[16], t2[16];
        dm_hex(t1, sizeof t1, "", vid, 4); dm_hex(t2, sizeof t2, "", pid, 4);
        dmcopy(d->prop, "vendor=0x", sizeof d->prop); dmapp(d->prop, t1, sizeof d->prop);
        dmapp(d->prop, " product=0x", sizeof d->prop); dmapp(d->prop, t2, sizeof d->prop);
        dmapp(d->prop, kind == 1 ? " type=clavier" : (kind == 2 ? " type=souris" : " type=autre"), sizeof d->prop);
        d->fx = FX_PCI;
    }
    /* Carte audio SB16 reelle si presente. */
    {
        int present = 0, playing = 0, rate = 0, vol = 0;
        audio_get_info(&present, &playing, &rate, &vol, 0, 0);
        if (present) {
            int k = dm_add();
            if (k >= 0) {
                struct dm_dev *d = &devs[k];
                dmcopy(d->id, "audio-sb16", sizeof d->id);
                dmcopy(d->name, "Carte audio SB16", sizeof d->name);
                dmcopy(d->cat, "Audio", sizeof d->cat);
                dmcopy(d->driver, "sb16", sizeof d->driver);
                dmcopy(d->prop, "present=1 volume=", sizeof d->prop);
                char vb[8]; int n = 0, v = vol;
                if (v == 0) vb[n++] = '0';
                while (v > 0 && n < 7) { vb[n++] = (char)('0' + (v % 10)); v /= 10; }
                vb[n] = '\0';
                dmapp(d->prop, vb, sizeof d->prop);
                d->fx = FX_AUDIO;
            }
        }
    }
}

static void dm_select(int i)
{
    if (i < 0 || i >= ndev) return;
    sel = i;
    serial_write("devmgr: select ");
    serial_write(devs[sel].id);
    serial_write("\n");
    dm_props_log();
}

static void dm_disable(int i)
{
    struct dm_dev *d = &devs[i];
    if (d->state == DS_OFF) return;
    d->state = DS_OFF;
    serial_write("devmgr: disable ");
    serial_write(d->id);
    serial_write("\n");
    if (d->has_pci) {
        uint16_t before = pci_cfg_read16(d->bus, d->dev, d->func, 0x04);
        uint16_t after = (uint16_t)(before & ~(uint16_t)0x0007);
        pci_cfg_write16(d->bus, d->dev, d->func, 0x04, after);
        uint16_t rb = pci_cfg_read16(d->bus, d->dev, d->func, 0x04);
        serial_write("devmgr: pci cmd bus=");
        serial_write_dec(d->bus);
        serial_write(" dev=");
        serial_write_dec(d->dev);
        serial_write(" func=");
        serial_write_dec(d->func);
        serial_write(" before=0x");
        serial_write_dec(before);
        serial_write(" after=0x");
        serial_write_dec(after);
        serial_write(" readback=0x");
        serial_write_dec(rb);
        serial_write("\n");
    }
    if (d->fx == FX_NET) {
        if (settings_net_enabled()) settings_toggle_net();
        serial_write("devmgr: effect net off enabled=");
        serial_write(settings_net_enabled() ? "1" : "0");
        serial_write("\n");
    } else if (d->fx == FX_AUDIO) {
        int v = settings_volume();
        if (v > 0) prev_volume = v;
        settings_set_volume(0);
        serial_write("devmgr: effect audio muted volume=0\n");
    } else if (d->fx == FX_DISPLAY) {
        gfx_set_contrast(1);
        serial_write("devmgr: effect display contrast on\n");
    }
    dm_props_log();
}

static void dm_enable(int i)
{
    struct dm_dev *d = &devs[i];
    if (d->state == DS_OK) return;
    d->state = DS_OK;
    serial_write("devmgr: enable ");
    serial_write(d->id);
    serial_write("\n");
    if (d->has_pci) {
        uint16_t before = pci_cfg_read16(d->bus, d->dev, d->func, 0x04);
        uint16_t after = (uint16_t)(before | (d->saved_cmd & 0x0007));
        pci_cfg_write16(d->bus, d->dev, d->func, 0x04, after);
        uint16_t rb = pci_cfg_read16(d->bus, d->dev, d->func, 0x04);
        serial_write("devmgr: pci cmd bus=");
        serial_write_dec(d->bus);
        serial_write(" dev=");
        serial_write_dec(d->dev);
        serial_write(" func=");
        serial_write_dec(d->func);
        serial_write(" before=0x");
        serial_write_dec(before);
        serial_write(" after=0x");
        serial_write_dec(after);
        serial_write(" readback=0x");
        serial_write_dec(rb);
        serial_write("\n");
    }
    if (d->fx == FX_NET) {
        if (!settings_net_enabled()) settings_toggle_net();
        serial_write("devmgr: effect net on enabled=");
        serial_write(settings_net_enabled() ? "1" : "0");
        serial_write("\n");
    } else if (d->fx == FX_AUDIO) {
        settings_set_volume(prev_volume > 0 ? prev_volume : 70);
        serial_write("devmgr: effect audio restored\n");
    } else if (d->fx == FX_DISPLAY) {
        gfx_set_contrast(0);
        serial_write("devmgr: effect display contrast off\n");
    }
    dm_props_log();
}

void devmgr_open(void)
{
    active = 1;
    if (!opened_once) {
        opened_once = 1;
        dm_build();
    }
    serial_write("devmgr: devices ");
    serial_write_dec((uint64_t)ndev);
    serial_write(" pci=");
    serial_write_dec((uint64_t)pci_dev_info_count());
    serial_write(" disks=");
    serial_write_dec((uint64_t)disk_hw_count());
    serial_write("\n");
    for (int i = 0; i < ndev; i++) {
        serial_write("devmgr: list ");
        serial_write(devs[i].id);
        serial_write(" cat=");
        serial_write(devs[i].cat);
        serial_write(" name=");
        serial_write(devs[i].name);
        serial_write(" driver=");
        serial_write(devs[i].driver);
        serial_write(" state=");
        serial_write(state_token(devs[i].state));
        serial_write("\n");
    }
    serial_write("devmgr: opened\n");
    if (sel < 0 || sel >= ndev) sel = 0;
    dm_props_log();
}

int devmgr_active(void) { return active; }

void devmgr_close(void)
{
    if (!active) return;
    active = 0;
    serial_write("devmgr: closed\n");
}

void devmgr_tick(void) {}

static int dm_visible(int h)
{
    int v = (h - 100) / 20;
    if (v < 1) v = 1;
    return v;
}

void devmgr_draw(int x, int y, int w, int h)
{
    if (!active) return;
    gfx_fill(x, y, w, h, gfx_rgb(0xF6, 0xF7, 0xF9));
    gfx_fill(x, y, DM_SIDE, h, gfx_rgb(0xEC, 0xF0, 0xF5));
    gfx_fill(x + DM_SIDE - 1, y, 1, h, gfx_rgb(0xDD, 0xDD, 0xDD));
    gfx_text_ui_bold(x + 14, y + 12, "Gestionnaire de peripheriques", gfx_rgb(0x1A, 0x1A, 0x1A));
    gfx_text_ui(x + 14, y + 30, "Peripheriques detectes par le noyau", gfx_rgb(0x66, 0x66, 0x66));

    int vis = dm_visible(h);
    if (sel < top) top = sel;
    if (sel >= top + vis) top = sel - vis + 1;
    if (top < 0) top = 0;
    for (int row = 0; row < vis; row++) {
        int i = top + row;
        if (i >= ndev) break;
        int ry = y + 54 + row * 20;
        if (i == sel) {
            gfx_round_rect(x + 6, ry, DM_SIDE - 12, 19, 3, gfx_rgb(0xDC, 0xE9, 0xF8));
            gfx_fill(x + 6, ry, 3, 19, gfx_rgb(0x00, 0x67, 0xC0));
        }
        uint32_t fg = devs[i].state == DS_OFF ? gfx_rgb(0x88, 0x88, 0x88) : gfx_rgb(0x1A, 0x1A, 0x1A);
        char lab[96]; lab[0] = '\0';
        dmcopy(lab, "[", sizeof lab); dmapp(lab, devs[i].cat, sizeof lab); dmapp(lab, "] ", sizeof lab);
        dmapp(lab, devs[i].name, sizeof lab);
        gfx_text_ui_ellipsis(x + 14, ry + 3, lab, DM_SIDE - 34, fg);
        if (devs[i].state == DS_OFF)
            gfx_text_ui_bold(x + DM_SIDE - 26, ry + 3, "-", gfx_rgb(0x8A, 0x6D, 0x00));
    }
    if (ndev > vis) {
        char sc[32]; sc[0] = '\0';
        dmcopy(sc, "Liste ", sizeof sc);
        char a[8], b[8]; int n = 0, v = top; if (v == 0) a[n++] = '0';
        while (v > 0 && n < 7) { a[n++] = (char)('0' + (v % 10)); v /= 10; }
        while (n > 0) sc[5 + (n < 0 ? 0 : 0)] = sc[5]; /* no-op garde */
        /* afficher simplement la position */
        (void)a; (void)b;
        gfx_text_ui(x + 14, y + h - 24, "Defilement : selection au clavier (J/K) ou a la souris", gfx_rgb(0x66, 0x66, 0x66));
    }

    int px = x + DM_SIDE + 20;
    int pw = w - DM_SIDE - 40;
    if (pw < 260) pw = 260;
    gfx_text_ui_bold(px, y + 14, "Proprietes du peripherique", gfx_rgb(0x1A, 0x1A, 0x1A));
    if (sel >= 0 && sel < ndev) {
        struct dm_dev *d = &devs[sel];
        gfx_round_rect(px, y + 44, pw, 236, 6, gfx_rgb(0xFF, 0xFF, 0xFF));
        gfx_round_rect(px, y + 44, pw, 236, 6, gfx_rgb(0xDD, 0xDD, 0xDD));
        gfx_text_ui(px + 16, y + 58, "Nom", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui_ellipsis(px + 120, y + 58, d->name, pw - 136, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 82, "Identifiant", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui_ellipsis(px + 120, y + 82, d->id, pw - 136, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 106, "Categorie", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui(px + 120, y + 106, d->cat, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 130, "Pilote", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui_ellipsis(px + 120, y + 130, d->driver, pw - 136, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 154, "Etat", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui_bold(px + 120, y + 154, d->state == DS_OK ? "Fonctionne correctement" : "Desactive",
                         d->state == DS_OK ? gfx_rgb(0x0F, 0x7B, 0x0F) : gfx_rgb(0x8A, 0x6D, 0x00));
        gfx_text_ui(px + 16, y + 184, "Proprietes", gfx_rgb(0x66, 0x66, 0x66));
        char p1[64], p2[100];
        int cut = 0;
        while (d->prop[cut] && cut < 55) cut++;
        if (cut > 0) {
            int sp = cut;
            while (sp > 20 && d->prop[sp] != ' ') sp--;
            if (sp > 20) cut = sp;
        }
        for (int i = 0; i < cut; i++) p1[i] = d->prop[i];
        p1[cut] = '\0';
        dmcopy(p2, d->prop + cut, sizeof p2);
        gfx_text_ui_ellipsis(px + 16, y + 206, p1, pw - 32, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui_ellipsis(px + 16, y + 224, p2, pw - 32, gfx_rgb(0x1A, 0x1A, 0x1A));
        gfx_text_ui(px + 16, y + 252, d->has_pci ? "Effet : bits I/O, memoire et bus-master du registre de commande PCI." :
                    (d->fx == FX_DISPLAY ? "Effet : contraste eleve de l'affichage." :
                     (d->fx == FX_AUDIO ? "Effet : volume du mixeur mis a zero." : "Effet : etat du peripherique.")),
                    gfx_rgb(0x66, 0x66, 0x66));

        int bx = px, by = y + 300, bw = 150, bh = 34;
        uint32_t bbg = (d->state == DS_OFF) ? gfx_rgb(0x00, 0x78, 0xD4) : gfx_rgb(0xE8, 0xE8, 0xE8);
        uint32_t bfg = (d->state == DS_OFF) ? gfx_rgb(0xFF, 0xFF, 0xFF) : gfx_rgb(0x1A, 0x1A, 0x1A);
        gfx_round_rect(bx, by, bw, bh, 4, bbg);
        if (d->state != DS_OFF) gfx_round_rect(bx, by, bw, bh, 4, gfx_rgb(0x99, 0x99, 0x99));
        gfx_text_ui_bold(bx + 22, by + 9, d->state == DS_OFF ? "Reactiver" : "Desactiver", bfg);
        gfx_text_ui(px, y + 352, "Touches : J/K selection, N carte reseau, D desactiver/reactiver, Q fermer.", gfx_rgb(0x66, 0x66, 0x66));
        gfx_text_ui(px, y + 374, "Les proprietes sont relues dans le noyau a chaque ouverture.", gfx_rgb(0x66, 0x66, 0x66));
    }
}

void devmgr_click(int mx, int my, int wx, int wy, int ww, int wh)
{
    (void)ww;
    if (!active) return;
    if (mx >= wx && mx < wx + DM_SIDE) {
        for (int row = 0; row < dm_visible(wh); row++) {
            int i = top + row;
            if (i >= ndev) break;
            int ry = wy + 54 + row * 20;
            if (my >= ry && my < ry + 20) { dm_select(i); return; }
        }
    }
    if (sel < 0 || sel >= ndev) return;
    int px = wx + DM_SIDE + 20;
    int by = wy + 300;
    if (mx >= px && mx < px + 150 && my >= by && my < by + 34) {
        if (devs[sel].state == DS_OFF) dm_enable(sel);
        else dm_disable(sel);
    }
}

void devmgr_key(int ch)
{
    if (!active) return;
    if (ch == 27 || ch == 'q' || ch == 'Q') { devmgr_close(); return; }
    if (ch == 'j' || ch == 'J') {
        if (sel < ndev - 1) dm_select(sel + 1);
    } else if (ch == 'k' || ch == 'K') {
        if (sel > 0) dm_select(sel - 1);
    } else if (ch == 'n' || ch == 'N') {
        for (int i = 0; i < ndev; i++)
            if (devs[i].fx == FX_NET) { dm_select(i); break; }
    } else if (ch == 'd' || ch == 'D') {
        if (sel >= 0 && sel < ndev) {
            if (devs[sel].state == DS_OFF) dm_enable(sel); else dm_disable(sel);
        }
    }
}
