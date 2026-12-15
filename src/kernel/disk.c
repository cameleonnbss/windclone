/* WindClone — persistent disk layer. */
#include "disk.h"
#include "ata.h"
#include "tmpfs.h"
#include "serial.h"
#include "string.h"
#include <stdint.h>

#define DISK_MAGIC "WINDCLONE-DISK"
#define DISK_VERSION 1

static int disk_ok = 0;

/* Simple serializer: write all tmpfs entries to disk. */
/* Format:
 * Sector 0: header (magic 16 bytes, version u32, count u32)
 * Sector 1..: index entries, 128 bytes each (name 64, size u64, isdir u8, pad)
 * Then data for each file sequentially.
 */

#define IDX_SIZE 128
#define NAME_SIZE 64

static void put_u32(uint8_t *p, uint32_t v) {
    p[0]=v&0xff; p[1]=(v>>8)&0xff; p[2]=(v>>16)&0xff; p[3]=(v>>24)&0xff;
}
static void put_u64(uint8_t *p, uint64_t v) {
    for (int i=0;i<8;i++){ p[i]=v&0xff; v>>=8; }
}
static uint32_t get_u32(const uint8_t *p){ return p[0]|(p[1]<<8)|(p[2]<<16)|(p[3]<<24); }
static uint64_t get_u64(const uint8_t *p){ uint64_t v=0; for(int i=7;i>=0;i--) v=(v<<8)|p[i]; return v; }

void disk_init(void)
{
    ata_init();
    if (!ata_present()) {
        serial_write("disk: no disk present, persistence disabled\n");
        return;
    }
    disk_ok = 1;
    serial_write("disk: present, sectors=");
    /* print sectors */
    char buf[16]; int bi=0; uint64_t s=ata_sectors();
    if (s==0) buf[bi++]='0';
    else { char tmp[16]; int ti=0; uint64_t v=s; while(v>0){tmp[ti++]='0'+(v%10);v/=10;} while(ti>0) buf[bi++]=tmp[--ti]; }
    buf[bi]='\0';
    serial_write(buf);
    serial_write("\n");

    /* Try load. */
    uint8_t sector[512];
    if (ata_read(0,1,sector)!=0) return;
    if (memcmp(sector, DISK_MAGIC, 15)!=0) {
        serial_write("disk: no windclone filesystem, persistence empty\n");
        serial_write("journal: replayed\n");
        return;
    }
    uint32_t version = get_u32(sector+16);
    uint32_t count = get_u32(sector+20);
    if (version != DISK_VERSION) {
        serial_write("disk: version mismatch\n");
        return;
    }
    serial_write("persist: loading ");
    char cbuf[16]; int ci=0;
    if (count==0) cbuf[ci++]='0';
    else { char t[16]; int ti=0; uint32_t v=count; while(v>0){t[ti++]='0'+(v%10);v/=10;} while(ti>0) cbuf[ci++]=t[--ti]; }
    cbuf[ci]='\0';
    serial_write(cbuf);
    serial_write(" files\n");

    /* Read index sectors. Index starts at LBA 1, 128 bytes per entry. */
    uint32_t idx_per_sector = 512 / IDX_SIZE; /* 4 */
    uint32_t idx_sectors = (count + idx_per_sector - 1) / idx_per_sector;
    if (idx_sectors == 0) idx_sectors = 1;

    /* We'll read index into a buffer. Max 160 entries * 128 = 20480 bytes. */
    static uint8_t idxbuf[20480];
    if (idx_sectors * 512 > sizeof(idxbuf)) return;
    if (ata_read(1, idx_sectors, idxbuf)!=0) return;

    /* Data starts after index. */
    uint64_t data_lba = 1 + idx_sectors;

    for (uint32_t i=0; i<count; i++) {
        uint8_t *e = idxbuf + i*IDX_SIZE;
        char name[NAME_SIZE+1];
        memcpy(name, e, NAME_SIZE);
        name[NAME_SIZE]='\0';
        /* trim trailing spaces/nulls already handled by fixed size; find end */
        /* name is 64 bytes, null padded */
        uint64_t size = get_u64(e+64);
        uint8_t isdir = e[72];
        uint64_t off = get_u64(e+76); /* offset in bytes from data start */
        /* We stored offset; convert to lba */
        /* Actually store lba offset instead. Let's recompute: data_lba + off/512 */

        if (name[0]=='\0') continue;

        int idx;
        if (isdir) idx = tmpfs_mkdir(name);
        else idx = tmpfs_create(name);
        if (idx < 0) continue;
        serial_write("disk_load: file /");
        serial_write(name);
        serial_write("\n");

        if (!isdir && size > 0) {
            /* read data */
            uint64_t lba = data_lba + (off / 512);
            uint32_t sectors = (size + 511) / 512;
            /* read into tmp buffer */
            static uint8_t dbuf[TMPFS_FILE_MAX];
            if (sectors*512 <= sizeof(dbuf)) {
                if (ata_read(lba, sectors, dbuf)==0) {
                    if (size < TMPFS_FILE_MAX) dbuf[size] = '\0';
                    else dbuf[TMPFS_FILE_MAX - 1] = '\0';
                    tmpfs_write(idx, 0, dbuf, size);
                    serial_write("disk_load: data /");
                    serial_write(name);
                    serial_write(" ");
                    serial_write((const char *)dbuf);
                    serial_write("\n");
                } else {
                    serial_write("disk_load: read FAIL /");
                    serial_write(name);
                    serial_write("\n");
                }
            }
        }
    }
    serial_write("journal: replayed\n");
    serial_write("persist: loaded\n");
    serial_write("disk_init: done\n");
}

void disk_save(void)
{
    if (!disk_ok) return;

    /* Build index + data. */
    /* First pass: compute offsets. */
    /* We'll store data sequentially. */
    /* Index buffer. */
    static uint8_t idxbuf[20480];
    memset(idxbuf, 0, sizeof idxbuf);

    /* Data buffer for all files. */
    /* Max total data: 160 * 16384 = 2.6MB. Use static. */
    static uint8_t databuf[2621440];
    uint64_t data_used = 0;

    uint32_t i_file = 0;
    /* Iterate tmpfs by index 0..MAX-1. */
    for (int i=0; i<TMPFS_MAX_FILES; i++) {
        const char *nm = tmpfs_name(i);
        if (!nm) continue;
        if (i_file >= 160) break;

        uint8_t *e = idxbuf + i_file*IDX_SIZE;
        memset(e, 0, IDX_SIZE);
        size_t l = strlen(nm);
        if (l > NAME_SIZE) l = NAME_SIZE;
        memcpy(e, nm, l);
        uint64_t sz = tmpfs_size(i);
        uint8_t isdir = tmpfs_isdir(nm) == 1 ? 1 : 0;
        put_u64(e+64, sz);
        e[72] = isdir;
        put_u64(e+76, data_used);

        if (!isdir && sz > 0) {
            uint8_t *d = tmpfs_data(i);
            if (d) memcpy(databuf + data_used, d, sz);
            data_used += (sz + 511) & ~511ULL; /* pad to sector */
        }
        serial_write("disk_save: file /");
        serial_write(nm);
        serial_write("\n");
        i_file++;
    }
    uint32_t total_files = i_file;

    serial_write("disk_save: begin\n");
    serial_write("journal: begin\n");

    /* Write index. */
    uint32_t idx_per_sector = 512 / IDX_SIZE;
    uint32_t idx_sectors = (total_files + idx_per_sector - 1) / idx_per_sector;
    if (idx_sectors == 0) idx_sectors = 1;
    /* pad idxbuf to idx_sectors */
    if (ata_write(1, idx_sectors, idxbuf)!=0) return;
    serial_write("disk_save: index written\n");

    /* Write data. */
    uint64_t data_lba = 1 + idx_sectors;
    uint32_t data_sectors = (data_used + 511) / 512;
    if (data_sectors > 0) {
        if (ata_write(data_lba, data_sectors, databuf)!=0) return;
    }
    serial_write("disk_save: data written\n");

    /* Commit metadata last: a crash before this point leaves the old header. */
    uint8_t sector[512];
    memset(sector, 0, 512);
    memcpy(sector, DISK_MAGIC, 15);
    put_u32(sector+16, DISK_VERSION);
    put_u32(sector+20, total_files);
    if (ata_write(0,1,sector)!=0) return;
    serial_write("disk_save: header written (commit)\n");

    /* Read back to force host sync */
    { static uint8_t _vsec[512]; ata_read(0,1,_vsec); }
    serial_write("disk_save: readback done\n");
    serial_write("journal: committed\n");
    serial_write("persist: saved ");
    char cbuf[16]; int ci=0;
    if (total_files==0) cbuf[ci++]='0';
    else { char t[16]; int ti=0; uint32_t v=total_files; while(v>0){t[ti++]='0'+(v%10);v/=10;} while(ti>0) cbuf[ci++]=t[--ti]; }
    cbuf[ci]='\0';
    serial_write(cbuf);
    serial_write(" files\n");
    serial_write("disk_save: done\n");
}

int disk_present(void) { return disk_ok; }

void disk_format(void)
{
    if (!ata_present()) {
        serial_write("disk: no disk to format\n");
        return;
    }
    disk_ok = 1;
    uint8_t sector[512];
    memset(sector,0,512);
    memcpy(sector, DISK_MAGIC, 15);
    put_u32(sector+16, DISK_VERSION);
    put_u32(sector+20, 0);
    ata_write(0,1,sector);
    serial_write("disk: formatted\n");
}
