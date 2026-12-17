/* WindClone - /bin/vidplay: play a sequence of 24-bit bitmaps as a video. */
#include "wcstr.h"

#define IMG_FILE_MAX   8192
#define IMG_RGB_MAX    (128 * 80 * 3)
#define IMG_PATH_MAX   64
#define IMG_MAX_W      128
#define IMG_MAX_H      80
#define RASTER_ESC     0x1E

static char          file[IMG_FILE_MAX];
static unsigned long flen;
static unsigned char rgb[IMG_RGB_MAX];
static unsigned long rgbn;
static char          line[64];
static char          frame[256];
static char          path[IMG_PATH_MAX];
static struct wc_dirent ent;

static unsigned le16(const char *p)
{
    return (unsigned)((unsigned char)p[0] |
                      ((unsigned)((unsigned char)p[1]) << 8));
}

static unsigned long le32(const char *p)
{
    return (unsigned long)((unsigned char)p[0] |
                           ((unsigned long)((unsigned char)p[1]) << 8) |
                           ((unsigned long)((unsigned char)p[2]) << 16) |
                           ((unsigned long)((unsigned char)p[3]) << 24));
}

static void say_len(unsigned n)
{
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
}

static void say_pid(unsigned n)
{
    n = wc_app_str(line, n, " pid ");
    n = wc_app_dec(line, n, (unsigned long)wc_getpid());
    say_len(n);
}

static int ends_with_bmp(const char *s)
{
    unsigned long n = wc_strnlen(s, 64);
    if (n < 4) return 0;
    return s[n-4] == '.' && s[n-3] == 'b' && s[n-2] == 'm' && s[n-1] == 'p';
}

static int starts_with(const char *s, const char *prefix)
{
    unsigned long i = 0;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

static char hexdig(unsigned v)
{
    static const char d[] = "0123456789abcdef";
    return d[v & 0xF];
}

static void emit(const char *p, unsigned long n)
{
    while (n > 0) {
        unsigned long part = (n > 4095) ? 4095 : n;
        long got = wc_write(STDOUT_FILENO, p, part);
        if (got <= 0) break;
        p += (unsigned long)got;
        n -= (unsigned long)got;
    }
}

static void present(int w, int h)
{
    unsigned f = 0;
    char hdr[6];

    frame[f++] = '\f';
    frame[f++] = '\n';
    frame[f++] = 0x1C; frame[f++] = '1';
    frame[f++] = 'V'; frame[f++] = 'I'; frame[f++] = 'D';
    frame[f++] = 'E'; frame[f++] = 'O';
    frame[f++] = '\n';
    emit(frame, f);

    hdr[0] = (char)RASTER_ESC;
    hdr[1] = 'R';
    hdr[2] = hexdig((unsigned)w >> 4);
    hdr[3] = hexdig((unsigned)w);
    hdr[4] = hexdig((unsigned)h >> 4);
    hdr[5] = hexdig((unsigned)h);
    emit(hdr, sizeof hdr);
    emit((const char *)rgb, rgbn);
}

static int decode_bmp(const char *fname)
{
    long fd;
    unsigned i;

    for (i = 0; fname[i] != '\0' && i < IMG_PATH_MAX - 1; i++)
        path[i] = fname[i];
    path[i] = '\0';

    fd = wc_open(path);
    if (fd < 0) return 0;

    flen = 0;
    while (flen < IMG_FILE_MAX) {
        long got = wc_read(fd, file + flen, IMG_FILE_MAX - flen);
        if (got < 0) { wc_close(fd); return 0; }
        if (got == 0) break;
        flen += (unsigned long)got;
    }
    wc_close(fd);

    if (flen < 54 || file[0] != 'B' || file[1] != 'M') return 0;

    int w = (int)le32(file + 18);
    int h = (int)le32(file + 22);
    int topdown = 0;
    if (h < 0) { topdown = 1; h = -h; }
    if (w < 1 || h < 1 || w > IMG_MAX_W || h > IMG_MAX_H) return 0;

    unsigned bpp = le16(file + 28);
    unsigned long comp = le32(file + 30);
    if (bpp != 24 || comp != 0) return 0;

    unsigned long dataoff = le32(file + 10);
    unsigned long stride = ((unsigned long)w * 3 + 3) & ~3UL;
    unsigned long need = dataoff + stride * (unsigned long)h;
    if (dataoff < 54 || need > flen) return 0;

    rgbn = 0;
    for (unsigned long y = 0; y < (unsigned long)h; y++) {
        unsigned long fr = topdown ? y : ((unsigned long)h - 1 - y);
        unsigned long base = dataoff + fr * stride;
        for (unsigned long x = 0; x < (unsigned long)w; x++) {
            unsigned char b = (unsigned char)file[base + x * 3];
            unsigned char g = (unsigned char)file[base + x * 3 + 1];
            unsigned char r = (unsigned char)file[base + x * 3 + 2];
            rgb[rgbn++] = r;
            rgb[rgbn++] = g;
            rgb[rgbn++] = b;
        }
    }

    present(w, h);
    return 1;
}

void _start(int argc, char **argv)
{
    const char *prefix = (argc >= 2) ? argv[1] : "/src/";
    unsigned long frame_count = 0;
    unsigned long loop;

    unsigned n = wc_app_str(line, 0, "vidplay: starting, prefix ");
    n = wc_app_str(line, n, prefix);
    say_pid(n);

    for (loop = 0; loop < 3; loop++) {
        for (unsigned long i = 0; wc_getdirent(i, &ent) == 0; i++) {
            unsigned long nlen = wc_strnlen(ent.name, sizeof ent.name);
            if (nlen == 0) continue;
            if (!starts_with(ent.name, prefix)) continue;
            if (!ends_with_bmp(ent.name)) continue;

            char fname[64];
            for (unsigned long j = 0; j < nlen && j < 63; j++)
                fname[j] = ent.name[j];
            fname[nlen < 63 ? nlen : 63] = '\0';

            if (decode_bmp(fname)) {
                frame_count++;
                for (volatile unsigned long d = 0; d < 2000000; d++)
                    ;
            }
        }
    }

    n = wc_app_str(line, 0, "vidplay: played ");
    n = wc_app_dec(line, n, frame_count);
    n = wc_app_str(line, n, " frames");
    say_pid(n);
    wc_exit(0);
}
