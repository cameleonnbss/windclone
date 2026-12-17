/* WindClone - /bin/vidplay: play a video stream fetched over HTTP. */
#include "wcstr.h"

#define IMG_FILE_MAX   65536
#define IMG_RGB_MAX    (128 * 80 * 3)
#define IMG_PATH_MAX   128
#define IMG_MAX_W      128
#define IMG_MAX_H      80
#define RASTER_ESC     0x1E
#define NET_FETCHED    "/net/fetched"
#define DEFAULT_URL    "http://10.0.2.2:8080/video.bmp"

static char          file[IMG_FILE_MAX];
static unsigned long flen;
static unsigned char rgb[IMG_RGB_MAX];
static unsigned long rgbn;
static char          line[128];
static char          frame[256];
static char          url[IMG_PATH_MAX];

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

static unsigned app_str(char *out, unsigned n, const char *s)
{
    while (*s && n + 1 < 128) out[n++] = *s++;
    return n;
}

static unsigned app_dec(char *out, unsigned n, unsigned long v)
{
    char d[24]; unsigned k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0 && k < sizeof d) { d[k++] = (char)('0' + v % 10); v /= 10; }
    while (k > 0 && n + 1 < 128) out[n++] = d[--k];
    return n;
}

static int is_https(const char *u)
{
    return u[0]=='h' && u[1]=='t' && u[2]=='t' && u[3]=='p' && u[4]=='s' && u[5]==':' ;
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

static int decode_bmp_buf(void)
{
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

static int fetch_url(const char *u)
{
    unsigned pre = 0;
    while (wc_net_busy() && pre < 200000) {
        wc_sched_yield();
        pre++;
    }
    if (wc_net_busy()) return -1;

    int sec = is_https(u) ? 1 : 0;
    long r = wc_fetch(u, sec);
    if (r < 0) return (int)r;

    unsigned spins = 0;
    while (wc_net_busy() && spins < 200000) {
        wc_sched_yield();
        spins++;
    }
    if (wc_net_busy()) return -1;

    long fd = wc_open(NET_FETCHED);
    if (fd < 0) return -1;

    flen = 0;
    while (flen < IMG_FILE_MAX) {
        long got = wc_read(fd, file + flen, IMG_FILE_MAX - flen);
        if (got < 0) { wc_close(fd); return -1; }
        if (got == 0) break;
        flen += (unsigned long)got;
    }
    wc_close(fd);
    return 0;
}

void _start(int argc, char **argv)
{
    const char *u = (argc >= 2) ? argv[1] : DEFAULT_URL;

    unsigned i = 0;
    while (u[i] != '\0' && i < IMG_PATH_MAX - 1) { url[i] = u[i]; i++; }
    url[i] = '\0';

    unsigned n = app_str(line, 0, "vidplay: url ");
    n = app_str(line, n, url);
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);

    unsigned long frames = 0;
    unsigned long loops;
    for (loops = 0; loops < 10; loops++) {
        if (fetch_url(url) == 0 && decode_bmp_buf()) {
            frames++;
            for (volatile unsigned long d = 0; d < 3000000; d++)
                ;
        } else {
            n = app_str(line, 0, "vidplay: fetch/decode failed (flen=");
            n = app_dec(line, n, flen);
            n = app_str(line, n, ")");
            line[n] = '\n';
            wc_write(STDOUT_FILENO, line, n + 1);
            for (volatile unsigned long d = 0; d < 1000000; d++)
                ;
        }
    }

    n = app_str(line, 0, "vidplay: played ");
    n = app_dec(line, n, frames);
    n = app_str(line, n, " frames from ");
    n = app_str(line, n, url);
    line[n] = '\n';
    wc_write(STDOUT_FILENO, line, n + 1);
    wc_exit(0);
}
