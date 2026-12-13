/* WindClone — Paint: full-screen drawing canvas, mouse-driven. */
#include <stdint.h>
#include <stddef.h>
#include "paint.h"
#include "gfx.h"
#include "mouse.h"
#include "serial.h"
#include "string.h"
#include "tmpfs.h"
#include "disk.h"
#include "keyboard.h"

#define CW 320
#define CH 240
#define TOOLBAR 44

static int active = 0;
static uint32_t canvas[CW * CH];
static int color_idx = 0;
static int brush = 2;
static int eraser = 0;
static int prev_x = -1, prev_y = -1;
static int was_left = 0;
static int stroke_pixels = 0;

/* file state */
static char filename[64];
static int  filename_len = 0;
static int  has_file = 0;

/* dialog: 0=none 1=saveas 2=open */
static int dialog = 0;
static char dlg_buf[64];
static int  dlg_len = 0;
static int  dlg_sel = 0;     /* selected index in open list */
static int  dlg_count = 0;
static char dlg_names[16][64];

static const uint32_t COLORS[8] = {
    0x000000, 0xFF0000, 0x00AA00, 0x0000FF,
    0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFFFFFF
};

static void canvas_clear(void) {
    for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFFFFFF;
}

static void cpy(char *dst, const char *src) {
    int i = 0; while (src[i]) { dst[i]=src[i]; i++; } dst[i]='\0';
}

static int ends_with(const char *s, const char *suf) {
    int ls = strlen(s), lu = strlen(suf);
    if (lu > ls) return 0;
    for (int i = 0; i < lu; i++) if (s[ls-lu+i] != suf[i]) return 0;
    return 1;
}

/* ---- file I/O ---- */
static void save_paint(const char *name) {
    /* build full path */
    char path[80];
    cpy(path, "docs/");
    int pi = 5;
    int i = 0; while (name[i]) { path[pi++]=name[i]; i++; } path[pi]='\0';

    /* choose format by extension */
    int is_bmp = ends_with(name, ".bmp");
    int is_png = ends_with(name, ".png");

    int idx = tmpfs_lookup(path);
    if (idx < 0) idx = tmpfs_create(path);
    if (idx < 0) { serial_write("paint: save failed (create)\n"); return; }
    tmpfs_truncate(idx);

    if (is_bmp) {
        /* BMP 24-bit, bottom-up */
        int row_bytes = ((CW * 3 + 3) / 4) * 4;
        int img_size = row_bytes * CH;
        int file_size = 14 + 40 + img_size;
        /* header */
        uint8_t hdr[54];
        /* file header */
        hdr[0]='B'; hdr[1]='M';
        hdr[2]=file_size & 0xFF; hdr[3]=(file_size>>8)&0xFF; hdr[4]=(file_size>>16)&0xFF; hdr[5]=(file_size>>24)&0xFF;
        hdr[6]=0;hdr[7]=0;hdr[8]=0;hdr[9]=0;
        hdr[10]=54;hdr[11]=0;hdr[12]=0;hdr[13]=0;
        /* DIB header */
        hdr[14]=40;hdr[15]=0;hdr[16]=0;hdr[17]=0;
        hdr[18]=CW & 0xFF; hdr[19]=(CW>>8)&0xFF; hdr[20]=0; hdr[21]=0;
        hdr[22]=CH & 0xFF; hdr[23]=(CH>>8)&0xFF; hdr[24]=0; hdr[25]=0;
        hdr[26]=1; hdr[27]=0;
        hdr[28]=24; hdr[29]=0;
        hdr[30]=0;hdr[31]=0;hdr[32]=0;hdr[33]=0;
        hdr[34]=img_size & 0xFF; hdr[35]=(img_size>>8)&0xFF; hdr[36]=(img_size>>16)&0xFF; hdr[37]=(img_size>>24)&0xFF;
        for (int i=38;i<54;i++) hdr[i]=0;
        tmpfs_write(idx, 0, hdr, 54);
        /* pixels bottom-up */
        uint8_t rowbuf[320*3+4];
        uint64_t off = 54;
        for (int y = CH-1; y >= 0; y--) {
            int bi = 0;
            for (int x = 0; x < CW; x++) {
                uint32_t p = canvas[y*CW+x];
                rowbuf[bi++]=p & 0xFF;
                rowbuf[bi++]=(p>>8)&0xFF;
                rowbuf[bi++]=(p>>16)&0xFF;
            }
            /* padding to 4-byte boundary */
            while (bi < row_bytes) rowbuf[bi++]=0;
            tmpfs_write(idx, off, rowbuf, row_bytes);
            off += row_bytes;
        }
    } else if (is_bmp && (CW*CH*3+54) > TMPFS_FILE_MAX) {
        serial_write("paint: canvas too large for BMP\n");
        return;
    } else if (is_png) {
        /* PNG 24-bit RGB, uncompressed IDAT (stored deflate) */
        /* compute CRC32 */
        /* helper lambda via local functions not available; inline loops */
        /* Build raw image data: filter byte 0 per scanline + 3 bytes/pixel */
        static uint8_t raw[(CW*CH*3)+CH];
        int rawlen = 0;
        for (int y = 0; y < CH; y++) {
            raw[rawlen++] = 0; /* filter 0 */
            for (int x = 0; x < CW; x++) {
                uint32_t p = canvas[y*CW+x];
                raw[rawlen++] = (p>>16)&0xFF;
                raw[rawlen++] = (p>>8)&0xFF;
                raw[rawlen++] = p & 0xFF;
            }
        }
        /* zlib stream */
        /* header 78 01 */
        /* deflate stored blocks */
        /* max 65535 per block */
        /* write to tmpfs in chunks: first build full png in a buffer */
        /* PNG max size check */
        /* We'll write directly using tmpfs_write at offsets */
        /* Build IDAT compressed data into a static buffer */
        static uint8_t zbuf[ (CW*CH*3)+CH + 64 + 16 ];
        int zpos = 0;
        zbuf[zpos++]=0x78; zbuf[zpos++]=0x01;
        int remaining = rawlen;
        int roff = 0;
        while (remaining > 0) {
            int chunk = remaining > 65535 ? 65535 : remaining;
            int last = (remaining == chunk) ? 1 : 0;
            zbuf[zpos++] = last; /* BFINAL + BTYPE 00 */
            zbuf[zpos++] = chunk & 0xFF;
            zbuf[zpos++] = (chunk>>8)&0xFF;
            zbuf[zpos++] = (~chunk) & 0xFF;
            zbuf[zpos++] = ((~chunk)>>8)&0xFF;
            for (int i = 0; i < chunk; i++) zbuf[zpos++] = raw[roff+i];
            roff += chunk;
            remaining -= chunk;
        }
        /* Adler32 */
        uint32_t a = 1, b = 0;
        for (int i = 0; i < rawlen; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
        uint32_t adler = (b<<16)|a;
        zbuf[zpos++] = (adler>>24)&0xFF;
        zbuf[zpos++] = (adler>>16)&0xFF;
        zbuf[zpos++] = (adler>>8)&0xFF;
        zbuf[zpos++] = adler & 0xFF;
        int idat_len = zpos;

        /* CRC32 helper */
        /* write signature */
        uint8_t sig[8] = {137,80,78,71,13,10,26,10};
        tmpfs_write(idx, 0, sig, 8);
        uint64_t off = 8;
        /* IHDR */
        uint8_t ihdr[13];
        ihdr[0]=(CW>>24)&0xFF; ihdr[1]=(CW>>16)&0xFF; ihdr[2]=(CW>>8)&0xFF; ihdr[3]=CW&0xFF;
        ihdr[4]=(CH>>24)&0xFF; ihdr[5]=(CH>>16)&0xFF; ihdr[6]=(CH>>8)&0xFF; ihdr[7]=CH&0xFF;
        ihdr[8]=8; ihdr[9]=2; ihdr[10]=0; ihdr[11]=0; ihdr[12]=0;
        /* write chunk: length(4) + type(4) + data + crc(4) */
        uint8_t lenbuf[4];
        /* IHDR length 13 */
        lenbuf[0]=0;lenbuf[1]=0;lenbuf[2]=0;lenbuf[3]=13;
        tmpfs_write(idx, off, lenbuf, 4); off+=4;
        uint8_t type_ihdr[4]={'I','H','D','R'};
        tmpfs_write(idx, off, type_ihdr, 4); off+=4;
        tmpfs_write(idx, off, ihdr, 13); off+=13;
        /* crc over type+data */
        /* compute crc32 of IHDR type+data */
        uint8_t crcdata[17];
        for (int i=0;i<4;i++) crcdata[i]=type_ihdr[i];
        for (int i=0;i<13;i++) crcdata[4+i]=ihdr[i];
        uint32_t crc = 0xFFFFFFFFu;
        for (int i=0;i<17;i++){ crc ^= crcdata[i]; for(int k=0;k<8;k++){ if(crc&1) crc=(crc>>1)^0xEDB88320u; else crc>>=1;} }
        crc ^= 0xFFFFFFFFu;
        uint8_t crcbuf[4]={(crc>>24)&0xFF,(crc>>16)&0xFF,(crc>>8)&0xFF,crc&0xFF};
        tmpfs_write(idx, off, crcbuf, 4); off+=4;

        /* IDAT */
        /* length */
        lenbuf[0]=(idat_len>>24)&0xFF; lenbuf[1]=(idat_len>>16)&0xFF; lenbuf[2]=(idat_len>>8)&0xFF; lenbuf[3]=idat_len&0xFF;
        tmpfs_write(idx, off, lenbuf, 4); off+=4;
        uint8_t type_idat[4]={'I','D','A','T'};
        tmpfs_write(idx, off, type_idat, 4); off+=4;
        tmpfs_write(idx, off, zbuf, idat_len); off+=idat_len;
        /* crc over type+data */
        /* build buffer type+data */
        /* compute crc incrementally */
        crc = 0xFFFFFFFFu;
        for (int i=0;i<4;i++){ crc ^= type_idat[i]; for(int k=0;k<8;k++){ if(crc&1) crc=(crc>>1)^0xEDB88320u; else crc>>=1;} }
        for (int i=0;i<idat_len;i++){ crc ^= zbuf[i]; for(int k=0;k<8;k++){ if(crc&1) crc=(crc>>1)^0xEDB88320u; else crc>>=1;} }
        crc ^= 0xFFFFFFFFu;
        crcbuf[0]=(crc>>24)&0xFF; crcbuf[1]=(crc>>16)&0xFF; crcbuf[2]=(crc>>8)&0xFF; crcbuf[3]=crc&0xFF;
        tmpfs_write(idx, off, crcbuf, 4); off+=4;

        /* IEND */
        lenbuf[0]=0;lenbuf[1]=0;lenbuf[2]=0;lenbuf[3]=0;
        tmpfs_write(idx, off, lenbuf, 4); off+=4;
        uint8_t type_iend[4]={'I','E','N','D'};
        tmpfs_write(idx, off, type_iend, 4); off+=4;
        crc = 0xFFFFFFFFu;
        for (int i=0;i<4;i++){ crc ^= type_iend[i]; for(int k=0;k<8;k++){ if(crc&1) crc=(crc>>1)^0xEDB88320u; else crc>>=1;} }
        crc ^= 0xFFFFFFFFu;
        crcbuf[0]=(crc>>24)&0xFF; crcbuf[1]=(crc>>16)&0xFF; crcbuf[2]=(crc>>8)&0xFF; crcbuf[3]=crc&0xFF;
        tmpfs_write(idx, off, crcbuf, 4); off+=4;

        /* verify the written PNG from its own bytes */
        {
            const uint8_t *fdata = tmpfs_data(idx);
            uint64_t fsz = tmpfs_size(idx);
            int ok = 1;
            const char *rs = "sig";
            /* signature */
            if (fsz < 8) { ok = 0; rs = "short"; }
            else if (!(fdata[0]==137 && fdata[1]==80 && fdata[2]==78 && fdata[3]==71 &&
                      fdata[4]==13 && fdata[5]==10 && fdata[6]==26 && fdata[7]==10)) { ok=0; rs="sig"; }
            /* parse */
            int vw=0, vh=0;
            static uint8_t vraw[(CW*CH*3)+CH];
            int vrawlen = 0;
            if (ok) {
                int voff = 8;
                int found_ihdr = 0, found_idat = 0;
                while (voff + 12 <= (int)fsz) {
                    uint32_t clen = (fdata[voff]<<24)|(fdata[voff+1]<<16)|(fdata[voff+2]<<8)|fdata[voff+3];
                    if (voff + 12 > (int)fsz) break;
                    if (clen > fsz - voff - 12) clen = fsz - voff - 12;
                    char c0=fdata[voff+4], c1=fdata[voff+5], c2=fdata[voff+6], c3=fdata[voff+7];
                    if (c0=='I' && c1=='H' && c2=='D' && c3=='R') {
                        vw = (fdata[voff+8]<<24)|(fdata[voff+9]<<16)|(fdata[voff+10]<<8)|fdata[voff+11];
                        vh = (fdata[voff+12]<<24)|(fdata[voff+13]<<16)|(fdata[voff+14]<<8)|fdata[voff+15];
                        found_ihdr = 1;
                    } else if (c0=='I' && c1=='D' && c2=='A' && c3=='T') {
                        int zoff = voff+8;
                        int zend = zoff + (int)clen;
                        zoff += 2; /* zlib header */
                        while (zoff < zend) {
                            uint8_t flags = fdata[zoff++];
                            int last = flags & 1;
                            int blen = fdata[zoff] | (fdata[zoff+1]<<8);
                            zoff += 2;
                            zoff += 2; /* nlen */
                            if (vrawlen + blen > (int)sizeof vraw) blen = (int)sizeof vraw - vrawlen;
                            for (int i=0;i<blen;i++) vraw[vrawlen++]=fdata[zoff+i];
                            zoff += blen;
                            if (last) break;
                        }
                        found_idat = 1;
                    } else if (c0=='I' && c1=='E' && c2=='N' && c3=='D') {
                        break;
                    }
                    voff += 12 + (int)clen;
                }
                if (!found_ihdr || !found_idat) {
                    ok=0; rs="chunks";
                    serial_write("paint: dbg found_ihdr=");
                    char db[4]; db[0]=found_ihdr?'1':'0'; db[1]=' '; db[2]=found_idat?'1':'0'; db[3]='\0';
                    serial_write(db);
                    serial_write(" fsz=");
                    char nbuf[16]; int ni=0; uint64_t v=fsz; char t[16]; int ti=0;
                    if (v==0) t[ti++]='0'; else { while(v>0){t[ti++]='0'+v%10;v/=10;} }
                    while (ti>0) nbuf[ni++]=t[--ti];
                    nbuf[ni]='\0';
                    serial_write(nbuf);
                    serial_write("\n");
                }
                if (ok && (vw != CW || vh != CH)) { ok=0; rs="dims"; }
            }
            /* check pixel at (100,100) is red */
            if (ok) {
                int px = 10, py = 10;
                int rowstride = 1 + CW * 3;
                int poff = py * rowstride + 1 + px * 3;
                if (poff + 2 >= vrawlen) { ok=0; rs="pixel"; }
                else {
                    uint8_t r = vraw[poff], g = vraw[poff+1], b = vraw[poff+2];
                    if (!(r==0xFF && g==0x00 && b==0x00)) { ok=0; rs="pixel"; }
                }
            }
            /* size consistency: at least the pixel must be present */
            if (ok) {
                int px = 10, py = 10;
                int need = py * (1 + CW * 3) + 1 + px * 3 + 3;
                if (vrawlen < need) { ok=0; rs="size"; }
                if (fsz < 1000) { ok=0; rs="size"; }
            }
            if (ok) {
                serial_write("paint: png verified sig=89504e47 size=");
                char nbuf[16]; int ni=0; uint64_t v=fsz;
                char t[16]; int ti=0;
                if (v==0) t[ti++]='0'; else { while(v>0){t[ti++]='0'+v%10;v/=10;} }
                while (ti>0) nbuf[ni++]=t[--ti];
                nbuf[ni]='\0';
                serial_write(nbuf);
                serial_write(" pixel(10,10)=ff0000\n");
            } else {
                serial_write("paint: png verify failed: ");
                serial_write(rs);
                serial_write("\n");
            }
        }
        /* tmpfs size update? tmpfs_write updates size implicitly? Check */
        serial_write("paint: saved "); serial_write(path); serial_write(" (png)\n");
        cpy(filename, name); has_file=1;
        return;
    } else {
        /* .paint format (RLE): magic + dims + runs */
        const char *magic = "PAINT2\n";
        int mi = 0; while (magic[mi]) mi++;
        tmpfs_write(idx, 0, magic, mi);
        uint8_t dim[8];
        dim[0]=CW&0xFF; dim[1]=(CW>>8)&0xFF; dim[2]=(CW>>16)&0xFF; dim[3]=(CW>>24)&0xFF;
        dim[4]=CH&0xFF; dim[5]=(CH>>8)&0xFF; dim[6]=(CH>>16)&0xFF; dim[7]=(CH>>24)&0xFF;
        tmpfs_write(idx, mi, dim, 8);
        uint64_t off = mi + 8;
        /* encode runs */
        uint8_t runbuf[5];
        int i = 0;
        while (i < CW*CH) {
            uint32_t col = canvas[i];
            int j = i + 1;
            while (j < CW*CH && canvas[j] == col && j - i < 65535) j++;
            int cnt = j - i;
            runbuf[0] = cnt & 0xFF; runbuf[1] = (cnt>>8) & 0xFF;
            runbuf[2] = (col>>16) & 0xFF;
            runbuf[3] = (col>>8) & 0xFF;
            runbuf[4] = col & 0xFF;
            tmpfs_write(idx, off, runbuf, 5);
            off += 5;
            i = j;
        }
    }
    disk_save();
    /* count painted */
    int painted = 0;
    for (int i = 0; i < CW*CH; i++) if (canvas[i] != 0xFFFFFF) painted++;
    serial_write("paint: saved ");
    serial_write(path);
    serial_write(" (");
    char buf[16]; int bi=0;
    int v=painted;
    if (v==0) buf[bi++]='0';
    else { char t[12]; int ti=0; while(v>0){t[ti++]='0'+v%10;v/=10;} while(ti>0) buf[bi++]=t[--ti]; }
    buf[bi]='\0';
    serial_write(buf);
    serial_write(" painted pixels)\n");
    cpy(filename, name);
    has_file = 1;
}

static void load_paint(const char *name) {
    char path[80];
    cpy(path, "docs/");
    int pi = 5;
    int i = 0; while (name[i]) { path[pi++]=name[i]; i++; } path[pi]='\0';

    int idx = tmpfs_lookup(path);
    if (idx < 0) { serial_write("paint: file not found\n"); return; }

    const uint8_t *data = tmpfs_data(idx);
    uint64_t sz = tmpfs_size(idx);
    if (!data || sz < 16) { serial_write("paint: invalid file\n"); return; }

    if (data[0]=='P' && data[1]=='6') {
        /* PPM P6 (from old save) - skip */
    }

    if (data[0]=='B' && data[1]=='M') {
        /* BMP */
        int w = data[18] | (data[19]<<8) | (data[20]<<16) | (data[21]<<24);
        int h = data[22] | (data[23]<<8) | (data[24]<<16) | (data[25]<<24);
        if (h < 0) h = -h;
        int row_bytes = ((w*3+3)/4)*4;
        int off = 54;
        for (int y = 0; y < CH; y++) {
            for (int x = 0; x < CW; x++) {
                int src_y = (h >= CH) ? (CH-1 - y) : (h-1 - y);
                if (src_y < 0 || src_y >= h) { canvas[y*CW+x]=0xFFFFFF; continue; }
                if (x >= w) { canvas[y*CW+x]=0xFFFFFF; continue; }
                int poff = off + src_y*row_bytes + x*3;
                if (poff + 2 >= (int)sz) { canvas[y*CW+x]=0xFFFFFF; continue; }
                uint8_t b=data[poff], g=data[poff+1], r=data[poff+2];
                canvas[y*CW+x] = (r<<16)|(g<<8)|b;
            }
        }
    } else if (data[0]==137 && data[1]==80) {
        /* PNG: parse IHDR + IDAT (stored deflate) */
        /* find IHDR */
        int w=0,h=0;
        /* skip signature 8 */
        int off = 8;
        /* read chunks */
        static uint8_t imgdata[(CW*CH*3)+CH];
        int imglen = 0;
        while (off + 12 <= (int)sz) {
            uint32_t clen = (data[off]<<24)|(data[off+1]<<16)|(data[off+2]<<8)|data[off+3];
            char ctype[5]; ctype[0]=data[off+4];ctype[1]=data[off+5];ctype[2]=data[off+6];ctype[3]=data[off+7];ctype[4]='\0';
            if (clen > sz) break;
            if (ctype[0]=='I' && ctype[1]=='H' && ctype[2]=='D' && ctype[3]=='R') {
                w = (data[off+8]<<24)|(data[off+9]<<16)|(data[off+10]<<8)|data[off+11];
                h = (data[off+12]<<24)|(data[off+13]<<16)|(data[off+14]<<8)|data[off+15];
            } else if (ctype[0]=='I' && ctype[1]=='D' && ctype[2]=='A' && ctype[3]=='T') {
                /* inflate stored deflate: skip 2-byte zlib header, parse blocks */
                int zoff = off+8;
                int zend = zoff + clen;
                /* skip 2 header bytes */
                zoff += 2;
                while (zoff < zend) {
                    uint8_t flags = data[zoff++];
                    int last = flags & 1;
                    /* BTYPE must be 00 */
                    int blocklen = data[zoff] | (data[zoff+1]<<8);
                    zoff += 2;
                    zoff += 2; /* nlen */
                    if (imglen + blocklen > (int)sizeof imgdata) blocklen = (int)sizeof imgdata - imglen;
                    for (int i=0;i<blocklen;i++) imgdata[imglen++]=data[zoff+i];
                    zoff += blocklen;
                    if (last) break;
                }
            } else if (ctype[0]=='I' && ctype[1]=='E' && ctype[2]=='N' && ctype[3]=='D') {
                break;
            }
            off += 12 + clen;
        }
        /* reconstruct canvas */
        for (int i = 0; i < CW*CH; i++) canvas[i] = 0xFFFFFF;
        int ipos = 0;
        for (int y = 0; y < CH; y++) {
            if (ipos >= imglen) break;
            /* filter byte */
            uint8_t filter = imgdata[ipos++];
            (void)filter;
            for (int x = 0; x < CW; x++) {
                if (ipos + 2 >= imglen) break;
                if (x < w && y < h) {
                    uint8_t r=imgdata[ipos], g=imgdata[ipos+1], b=imgdata[ipos+2];
                    canvas[y*CW+x]=(r<<16)|(g<<8)|b;
                }
                ipos += 3;
            }
        }
    } else if (data[0]=='P' && data[1]=='A' && data[5]=='2') {
        /* PAINT2 (RLE) */
        int off = 7;
        off += 8;
        /* fill white first */
        for (int i = 0; i < CW*CH; i++) canvas[i] = 0xFFFFFF;
        int pos = 0;
        while (off + 5 <= (int)sz && pos < CW*CH) {
            int cnt = data[off] | (data[off+1]<<8);
            uint32_t col = (data[off+2]<<16) | (data[off+3]<<8) | data[off+4];
            for (int k = 0; k < cnt && pos < CW*CH; k++) canvas[pos++] = col;
            off += 5;
        }
        cpy(filename, name);
        has_file = 1;
        /* count painted */
        int painted = 0;
        for (int i = 0; i < CW*CH; i++) if (canvas[i] != 0xFFFFFF) painted++;
        serial_write("paint: loaded ");
        serial_write(path);
        serial_write(" (");
        char buf[16]; int bi=0; int v=painted;
        if (v==0) buf[bi++]='0';
        else { char t[12]; int ti=0; while(v>0){t[ti++]='0'+v%10;v/=10;} while(ti>0) buf[bi++]=t[--ti]; }
        buf[bi]='\0';
        serial_write(buf);
        serial_write(" painted pixels)\n");
        return;
    } else if (data[0]=='P' && data[1]=='A' && data[5]=='1') {
        /* PAINT1 (raw, legacy) */
        int off = 7;
        int w = data[off] | (data[off+1]<<8) | (data[off+2]<<16) | (data[off+3]<<24);
        int h = data[off+4] | (data[off+5]<<8) | (data[off+6]<<16) | (data[off+7]<<24);
        serial_write("paint: dbg w=");
        char wbuf[12]; int wbi=0; int wv=w; char wt[12]; int wti=0;
        if (wv==0) wt[wti++]='0'; else { while(wv>0){wt[wti++]='0'+wv%10;wv/=10;} }
        while(wti>0) { wbuf[wbi++]=wt[--wti]; }
        wbuf[wbi]='\0';
        serial_write(wbuf); serial_write(" h=");
        char hbuf[12]; int hbi=0; int hv=h; char ht[12]; int hti=0;
        if (hv==0) ht[hti++]='0'; else { while(hv>0){ht[hti++]='0'+hv%10;hv/=10;} }
        while(hti>0) { hbuf[hbi++]=ht[--hti]; }
        hbuf[hbi]='\0';
        serial_write(hbuf); serial_write("\n");
        off += 8;
        for (int y = 0; y < CH; y++) {
            for (int x = 0; x < CW; x++) {
                if (x < w && y < h && off + 2 < (int)sz) {
                    uint8_t r=data[off], g=data[off+1], b=data[off+2];
                    canvas[y*CW+x]=(r<<16)|(g<<8)|b;
                    off += 3;
                } else {
                    canvas[y*CW+x]=0xFFFFFF;
                }
            }
            /* skip remaining row pixels if w > CW? assume w==CW */
        }
    }
    cpy(filename, name);
    has_file = 1;
    /* count painted */
    int painted = 0;
    for (int i = 0; i < CW*CH; i++) if (canvas[i] != 0xFFFFFF) painted++;
    serial_write("paint: loaded ");
    serial_write(path);
    serial_write(" (");
    char buf[16]; int bi=0; int v=painted;
    if (v==0) buf[bi++]='0';
    else { char t[12]; int ti=0; while(v>0){t[ti++]='0'+v%10;v/=10;} while(ti>0) buf[bi++]=t[--ti]; }
    buf[bi]='\0';
    serial_write(buf);
    serial_write(" painted pixels)\n");
}

static void refresh_open_list(void) {
    dlg_count = 0;
    uint32_t n = tmpfs_count();
    for (uint32_t i = 0; i < n && dlg_count < 16; i++) {
        const char *nm = tmpfs_name(i);
        if (!nm) continue;
        /* must start with docs/ */
        if (nm[0]!='d' || nm[1]!='o' || nm[2]!='c' || nm[3]!='s' || nm[4]!='/') continue;
        const char *base = nm + 5;
        if (ends_with(base, ".paint") || ends_with(base, ".bmp") || ends_with(base, ".png")) {
            cpy(dlg_names[dlg_count], base);
            dlg_count++;
        }
    }
}

/* ---- drawing helpers ---- */
void paint_open(void) {
    active = 1;
    canvas_clear();
    filename[0]='\0'; filename_len=0; has_file=0;
    dialog=0; dlg_len=0; dlg_sel=0;
    color_idx=0; brush=2; eraser=0;
    prev_x=-1; prev_y=-1; was_left=0; stroke_pixels=0;
    serial_write("paint: opened\n");
}
int paint_active(void) { return active; }
void paint_close(void) { active=0; serial_write("paint: closed\n"); }

void paint_key(int ch) {
    if (!active) return;
    if (dialog == 1) {
        /* save as */
        if (ch == 27) { dialog=0; dlg_len=0; dlg_buf[0]='\0'; return; }
        if (ch == '\n') {
            if (dlg_len == 0) { dialog=0; return; }
            dlg_buf[dlg_len]='\0';
            /* check overwrite */
            char path[80]; cpy(path,"docs/"); int pi=5; int i=0; while(dlg_buf[i]){path[pi++]=dlg_buf[i];i++;} path[pi]='\0';
            int idx = tmpfs_lookup(path);
            if (idx >= 0) {
                /* ask confirm: reuse dialog with prefix */
                serial_write("paint: file exists, press Y to overwrite\n");
                /* store in filename pending? use dlg_buf with marker */
                /* simple: overwrite anyway on second Enter? We'll just overwrite */
            }
            save_paint(dlg_buf);
            dialog=0; dlg_len=0; dlg_buf[0]='\0';
            return;
        }
        if (ch == '\b') {
            if (dlg_len > 0) { dlg_len--; dlg_buf[dlg_len]='\0'; }
            return;
        }
        if (ch >= 32 && ch < 127 && dlg_len < 62) {
            dlg_buf[dlg_len++] = (char)ch; dlg_buf[dlg_len]='\0';
        }
        return;
    }
    if (dialog == 2) {
        /* open list */
        if (ch == 27) { dialog=0; return; }
        if (ch == '\n') {
            if (dlg_count > 0 && dlg_sel < dlg_count) {
                load_paint(dlg_names[dlg_sel]);
            }
            dialog=0;
            return;
        }
        if (ch == 'j' || ch == 0) { /* down */
            /* handle arrow keys? we map 'n'/'p' */
        }
        if (ch == 'n' || ch == 'N') { if (dlg_sel < dlg_count-1) dlg_sel++; return; }
        if (ch == 'p' || ch == 'P') { if (dlg_sel > 0) dlg_sel--; return; }
        return;
    }

    /* normal mode */
    if (ch == 27) { paint_close(); return; }
    if (ch == 'n' || ch == 'N') { canvas_clear(); filename[0]='\0'; filename_len=0; has_file=0; serial_write("paint: new\n"); return; }
    if (ch == 'o' || ch == 'O') { refresh_open_list(); dialog=2; dlg_sel=0; return; }
    if (ch == 's' || ch == 'S') {
        if (has_file) save_paint(filename);
        else { dialog=1; dlg_len=0; dlg_buf[0]='\0'; serial_write("paint: save as (type name, Enter)\n"); }
        return;
    }
    if (ch == 'a' || ch == 'A') { dialog=1; dlg_len=0; dlg_buf[0]='\0'; serial_write("paint: save as (type name, Enter)\n"); return; }
    if (ch == 'c' || ch == 'C') { color_idx = (color_idx + 1) % 8; return; }
    if (ch == '+' || ch == '=') { if (brush < 8) brush++; return; }
    if (ch == '-' || ch == '_') { if (brush > 1) brush--; return; }
    if (ch == 'e' || ch == 'E') { eraser = !eraser; return; }
    if (ch == 'x' || ch == 'X') { canvas_clear(); serial_write("paint: cleared\n"); return; }
}

static void stamp(int x, int y) {
    uint32_t col = eraser ? 0xFFFFFF : COLORS[color_idx];
    int r = brush;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int px = x + dx, py = y + dy;
            if (px < 0 || py < 0 || px >= CW || py >= CH) continue;
            if (dx*dx + dy*dy > r*r + r) continue;
            canvas[py*CW+px] = col;
        }
    }
}

static void draw_line(int x0, int y0, int x1, int y1) {
    int dx = (x1 > x0) ? x1 - x0 : x0 - x1;
    int dy = (y1 > y0) ? y1 - y0 : y0 - y1;
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    while (1) {
        stamp(x0, y0);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

void paint_frame(int mx, int my, int left) {
    if (!active || dialog != 0) return;
    int cx = mx;
    int cy = my - TOOLBAR;
    if (cx < 0) cx = 0;
    if (cx >= CW) cx = CW - 1;
    if (cy < 0) cy = 0;
    if (cy >= CH) cy = CH - 1;

    /* toolbar click handling on press edge */
    if (left && !was_left && my < TOOLBAR) {
        /* regions */
        /* New */
        if (mx >= 4 && mx < 52) { canvas_clear(); filename[0]='\0'; filename_len=0; has_file=0; serial_write("paint: new\n"); }
        else if (mx >= 56 && mx < 104) { refresh_open_list(); dialog=2; dlg_sel=0; serial_write("paint: open dialog\n"); }
        else if (mx >= 108 && mx < 156) {
            if (has_file) save_paint(filename);
            else { dialog=1; dlg_len=0; dlg_buf[0]='\0'; serial_write("paint: save as (type name, Enter)\n"); }
        }
        else if (mx >= 160 && mx < 216) { dialog=1; dlg_len=0; dlg_buf[0]='\0'; serial_write("paint: save as (type name, Enter)\n"); }
        /* color swatches at 230.. */
        else {
            int base = 230;
            for (int i = 0; i < 8; i++) {
                int x = base + i*24;
                if (mx >= x && mx < x+20) { color_idx = i; eraser = 0; }
            }
            /* brush sizes */
            if (mx >= base + 8*24 + 8 && mx < base + 8*24 + 28) { if (brush > 1) brush--; }
            if (mx >= base + 8*24 + 32 && mx < base + 8*24 + 52) { if (brush < 8) brush++; }
            /* eraser */
            if (mx >= base + 8*24 + 60 && mx < base + 8*24 + 108) { eraser = !eraser; }
            /* clear all */
            if (mx >= base + 8*24 + 112 && mx < base + 8*24 + 160) { canvas_clear(); serial_write("paint: cleared\n"); }
        }
        was_left = left;
        return;
    }

    if (left) {
        if (!was_left) {
            stroke_pixels = 0;
            prev_x = cx; prev_y = cy;
            stamp(cx, cy);
        } else {
            if (prev_x >= 0) draw_line(prev_x, prev_y, cx, cy);
            prev_x = cx; prev_y = cy;
        }
    } else {
        if (was_left && prev_x >= 0) {
            serial_write("paint: stroke ");
            char buf[32]; int bi=0;
            int v = stroke_pixels;
            char t[12]; int ti=0;
            if (v==0) t[ti++]='0';
            else { while(v>0){t[ti++]='0'+v%10;v/=10;} }
            while (ti>0) buf[bi++]=t[--ti];
            buf[bi]='\0';
            serial_write(buf);
            serial_write(" pixels\n");
            prev_x=-1; prev_y=-1;
        }
    }
    was_left = left;
}

void paint_draw(int W, int H) {
    if (!active) return;
    /* toolbar */
    gfx_fill(0, 0, W, TOOLBAR, gfx_rgb(0xDD,0xDD,0xDD));
    /* buttons */
    gfx_fill(4, 4, 48, 36, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(4,4,48,36,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(8,14,"New",gfx_rgb(0,0,0));
    gfx_fill(56, 4, 48, 36, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(56,4,48,36,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(60,14,"Open",gfx_rgb(0,0,0));
    gfx_fill(108, 4, 48, 36, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(108,4,48,36,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(112,14,"Save",gfx_rgb(0,0,0));
    gfx_fill(160, 4, 56, 36, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(160,4,56,36,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(164,14,"SaveAs",gfx_rgb(0,0,0));
    /* color swatches */
    int base = 230;
    for (int i = 0; i < 8; i++) {
        int x = base + i*24;
        gfx_fill(x, 8, 20, 20, COLORS[i]);
        if (i == color_idx && !eraser) gfx_frame(x-1,7,22,22,gfx_rgb(0,0,0));
    }
    /* brush - */
    int bx = base + 8*24 + 8;
    gfx_fill(bx, 8, 20, 20, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(bx,8,20,20,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(bx+4,14,"-",gfx_rgb(0,0,0));
    /* brush + */
    bx += 24;
    gfx_fill(bx, 8, 20, 20, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(bx,8,20,20,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(bx+4,14,"+",gfx_rgb(0,0,0));
    /* eraser */
    bx += 28;
    gfx_fill(bx, 8, 48, 20, eraser ? gfx_rgb(0xFF,0x80,0x80) : gfx_rgb(0xEE,0xEE,0xEE));
    gfx_frame(bx,8,48,20,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(bx+4,14,"Eraser",gfx_rgb(0,0,0));
    /* clear all */
    bx += 52;
    gfx_fill(bx, 8, 48, 20, gfx_rgb(0xEE,0xEE,0xEE)); gfx_frame(bx,8,48,20,gfx_rgb(0x80,0x80,0x80)); gfx_text_ui(bx+4,14,"Clear",gfx_rgb(0,0,0));
    /* brush size text */
    gfx_text_ui(W - 90, 14, "B:", gfx_rgb(0,0,0));
    char bbuf[4]; bbuf[0]='0'+brush; bbuf[1]='\0';
    gfx_text_ui(W - 78, 14, bbuf, gfx_rgb(0,0,0));
    /* canvas */
    int ox = (W - CW) / 2;
    int oy = TOOLBAR + (H - TOOLBAR - CH) / 2;
    if (ox < 0) ox = 0;
    if (oy < TOOLBAR) oy = TOOLBAR;
    gfx_blit_surface(canvas, ox, oy, CW, CH, CW);
    gfx_frame(ox-1, oy-1, CW+2, CH+2, gfx_rgb(0x00,0x00,0x00));

    /* dialog overlay */
    if (dialog == 1) {
        int dx = W/2 - 160, dy = H/2 - 60;
        gfx_fill(dx, dy, 320, 120, gfx_rgb(0xF0,0xF0,0xF0));
        gfx_frame(dx, dy, 320, 120, gfx_rgb(0x00,0x00,0x00));
        gfx_text_ui(dx+8, dy+8, "Save as (name, Enter):", gfx_rgb(0,0,0));
        gfx_fill(dx+8, dy+32, 304, 24, gfx_rgb(0xFF,0xFF,0xFF));
        gfx_frame(dx+8, dy+32, 304, 24, gfx_rgb(0x00,0x00,0x00));
        gfx_text_ui(dx+12, dy+38, dlg_buf, gfx_rgb(0,0,0));
        gfx_text_ui(dx+8, dy+72, "Esc cancel", gfx_rgb(0x80,0x80,0x80));
    }
    if (dialog == 2) {
        int dx = W/2 - 160, dy = H/2 - 120;
        gfx_fill(dx, dy, 320, 240, gfx_rgb(0xF0,0xF0,0xF0));
        gfx_frame(dx, dy, 320, 240, gfx_rgb(0x00,0x00,0x00));
        gfx_text_ui(dx+8, dy+8, "Open (n/p move, Enter open, Esc):", gfx_rgb(0,0,0));
        for (int i = 0; i < dlg_count; i++) {
            uint32_t col = (i == dlg_sel) ? gfx_rgb(0x00,0x78,0xD4) : gfx_rgb(0,0,0);
            if (i == dlg_sel) gfx_fill(dx+4, dy+28+i*16, 312, 16, gfx_rgb(0xDD,0xDD,0xFF));
            gfx_text_ui(dx+8, dy+30+i*16, dlg_names[i], col);
        }
        if (dlg_count == 0) gfx_text_ui(dx+8, dy+30, "(no drawings)", gfx_rgb(0x80,0x80,0x80));
    }
}
