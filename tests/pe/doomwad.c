/* WindClone — mini DOOM (WAD reader + textured raycaster) example (v0.1.732).
 *
 * DoomWad.exe is a small, real playable game built with mingw-w64 against the
 * Win32 runtime of WindClone:
 *   - opens the real Freedoom IWAD at /games/freedoom1.wad with CreateFileA /
 *     SetFilePointer / ReadFile, reads the 12-byte header and the lump
 *     directory, then loads the E1M1 lumps (THINGS, LINEDEFS, SIDEDEFS,
 *     VERTEXES, SECTORS, PLAYPAL) plus TEXTURE1/TEXTURE2, PNAMES and the
 *     patch lumps for the wall textures;
 *   - builds a 64x64 pattern of PLAYPAL indices for every wall texture used
 *     by E1M1's sidedefs by composing its patches (column posts, 0 = clear),
 *     with a deterministic two-tone 64x64 pattern as fallback when the WAD
 *     has no usable texture definition;
 *   - starts at the player-1 start thing of E1M1 and renders the map with a
 *     320x200 segment raycast: walls sample their 64x64 texel pattern (U from
 *     the hit position along the segment, V from the slice height), floor and
 *     ceiling colours come from the sector flats, with distance shading via a
 *     precomputed shaded palette; the 320x200 buffer is scaled into a 480x300
 *     window through a top-down DIB and StretchDIBits, with a GDI HUD
 *     (health, ammo) drawn by TextOutA;
 *   - reads the keyboard and the mouse through DirectInput8 (GUID_SysKeyboard
 *     and GUID_SysMouse): W/S forward/back, A/D strafe, Left/Right arrows turn,
 *     relative mouse X turns, left mouse button "fires" (one bullet of the 50
 *     of the HUD), F12 quits.
 * Serial log lines (`pe-doom: ...`) are what tests/test-pe-seh.py reads.
 *
 * No C runtime: small local string/memory helpers, no libm (own sine).
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

void mainCRTStartup(void);
int WINAPI WinMainCRTStartup(void);

/* One absolute pointer keeps a .reloc directory in the image. */
void *doom_reloc_anchor = (void *)&WinMainCRTStartup;

/* --- tiny stdlib replacements ----------------------------------------- */
void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    for (size_t i = 0; i < n; i++)
        p[i] = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++)
        p[i] = q[i];
    return d;
}

static int slen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static HANDLE g_out;

static void say(const char *s)
{
    DWORD w = 0;
    WriteConsoleA(g_out, s, (DWORD)slen(s), &w, 0);
}

static void say_dec(long long v)
{
    char b[24];
    int n = 0;
    if (v < 0) {
        say("-");
        v = -v;
    }
    if (v == 0)
        b[n++] = '0';
    while (v > 0) {
        b[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) {
        char c = b[--n];
        WriteConsoleA(g_out, &c, 1, 0, 0);
    }
}

/* --- little-endian helpers --------------------------------------------- */
static unsigned rd16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int rd16s(const unsigned char *p)
{
    int v = (int)rd16(p);
    return v >= 0x8000 ? v - 0x10000 : v;
}

static unsigned rd32(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
           ((unsigned)p[3] << 24);
}

/* --- WAD data ----------------------------------------------------------- */
#define MAX_VERT   16384
#define MAX_LINE   16384
#define MAX_SIDE   16384
#define MAX_SECT   4096
#define MAX_THING  4096

static unsigned char wad_vert[MAX_VERT * 4];
static unsigned char wad_line[MAX_LINE * 14];
static unsigned char wad_side[MAX_SIDE * 30];
static unsigned char wad_sect[MAX_SECT * 26];
static unsigned char wad_thing[MAX_THING * 10];
static unsigned char wad_pal[768];
static unsigned nvert, nline, nside, nsect, nthing;

static unsigned long wad_size;
static unsigned long wad_lumps;

/* The eight-byte WAD texture names are compared as fixed 8-byte keys. */
static unsigned name_hash(const unsigned char *nm, unsigned extra)
{
    unsigned h = 2166136261u ^ extra;
    for (int i = 0; i < 8; i++) {
        h ^= nm[i];
        h *= 16777619u;
    }
    return h;
}

/* Pick a visible colour of the WAD PLAYPAL for a texture/flat name. */
static unsigned char g_good[256];
static unsigned g_ngood;
static unsigned char g_cmap[4096];      /* hash -> palette index cache */
static unsigned char g_cvalid[4096];

static unsigned pal_index(const unsigned char *nm, unsigned extra)
{
    unsigned h = name_hash(nm, extra);
    unsigned slot = h & 4095;
    if (g_cvalid[slot])
        return g_cmap[slot];
    unsigned idx = g_ngood ? g_good[h % g_ngood] : (h & 0xFF);
    g_cmap[slot] = (unsigned char)idx;
    g_cvalid[slot] = 1;
    return (unsigned char)idx;
}

static unsigned long pal_rgb(unsigned char idx)
{
    const unsigned char *p = wad_pal + (unsigned)idx * 3;
    return ((unsigned long)p[0] << 16) | ((unsigned long)p[1] << 8) | p[2];
}

static unsigned long shade_rgb(unsigned long rgb, int shade /* 0..256 */)
{
    unsigned long r = ((rgb >> 16) & 0xFF) * (unsigned long)shade >> 8;
    unsigned long g = ((rgb >> 8) & 0xFF) * (unsigned long)shade >> 8;
    unsigned long b = (rgb & 0xFF) * (unsigned long)shade >> 8;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (r << 16) | (g << 8) | b;
}

/* --- framing: 320x200 back buffer, 480x300 window ----------------------- */
#define FB_W 320
#define FB_H 200
#define WIN_W 480
#define WIN_H 300

static unsigned long g_fb[FB_W * FB_H];
static HWND g_hwnd;
static BITMAPINFO g_bmi;

static int read_at(HANDLE h, unsigned off, void *dst, unsigned n)
{
    SetFilePointer(h, (LONG)off, 0, FILE_BEGIN);
    unsigned char *p = (unsigned char *)dst;
    unsigned got = 0;
    while (got < n) {
        DWORD ask = n - got;
        if (ask > 32768)
            ask = 32768;
        DWORD nr = 0;
        if (!ReadFile(h, p + got, ask, &nr, 0) || nr == 0)
            return -1;
        got += (unsigned)nr;
    }
    return 0;
}

struct wad_dir {
    unsigned off, size;
    char name[9];
};

struct lump_map {
    unsigned char *dst;
    unsigned cap;
    unsigned *count_out;
    unsigned recsize;
    const char *name;
    unsigned got;
};

static int load_lump(HANDLE h, const struct wad_dir *dir, unsigned ndir,
                     unsigned after, const char *name, unsigned char *dst,
                     unsigned cap, unsigned **count_out, unsigned recsize)
{
    for (unsigned i = after; i < ndir; i++) {
        const char *a = dir[i].name, *b = name;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (*a || *b)
            continue;
        unsigned n = dir[i].size;
        if (n > cap) {
            /* PLAYPAL holds several 768-byte palettes (Freedoom1: 10752
             * bytes); only palette 0 is needed for the colours. */
            if (cap == sizeof wad_pal)
                n = cap;
            else
                return -1;
        }
        if (read_at(h, dir[i].off, dst, n) != 0)
            return -2;
        if (count_out)
            **count_out = dir[i].size / recsize;
        return 0;
    }
    return -3;
}

/* --- own float trigonometry (no libm) ----------------------------------- */
#define PI 3.14159265358979f

static float fsin(float x)
{
    while (x > PI)
        x -= 2.0f * PI;
    while (x < -PI)
        x += 2.0f * PI;
    float x2 = x * x;
    float t = x;
    float s = x;
    /* Taylor series to x^9: enough for angles used every frame. */
    t *= x2; s -= t / 6.0f;
    t *= x2; s += t / 120.0f;
    t *= x2; s -= t / 5040.0f;
    t *= x2; s += t / 362880.0f;
    return s;
}

static float fcos(float x)
{
    return fsin(x + PI * 0.5f);
}

static float fsqrt_(float x)
{
    if (x <= 0)
        return 0;
    float r = x;
    for (int i = 0; i < 12; i++)
        r = 0.5f * (r + x / r);
    return r;
}

/* --- geometry ----------------------------------------------------------- */
static int vx(unsigned i)
{
    return rd16s(wad_vert + i * 4);
}

static int vy(unsigned i)
{
    return rd16s(wad_vert + i * 4 + 2);
}

static unsigned line_v1(unsigned i)
{
    return rd16(wad_line + i * 14);
}

static unsigned line_v2(unsigned i)
{
    return rd16(wad_line + i * 14 + 2);
}

static unsigned line_front(unsigned i)
{
    return rd16(wad_line + i * 14 + 10);
}

static unsigned line_back(unsigned i)
{
    return rd16(wad_line + i * 14 + 12);
}

/* Sidedef (30 bytes), Doom mapsidedef_t layout: xoff(2) yoff(2) toptex(8)
 * bottex(8) midtex(8) sector(2). */
static const unsigned char *side_tex(unsigned i, int which)
{
    return wad_side + i * 30 + 4 + which * 8;
}

static unsigned side_sector(unsigned i)
{
    return rd16(wad_side + i * 30 + 28);
}

static const unsigned char *sect_flat(unsigned i, int ceil)
{
    return wad_sect + i * 26 + (ceil ? 12 : 4);
}

/* Player state. */
static float g_x, g_y, g_angle;
static int g_deg;
static int g_start_x, g_start_y, g_start_a;

static const unsigned char g_none_tex[8] = { '-', 0, 0, 0, 0, 0, 0, 0 };

/* --- wall textures (TEXTURE1/TEXTURE2 + PNAMES + patches) ---------------- */
#define MAX_TEX 128
#define TEX_W 64
#define TEX_H 64
#define TBUF_W 256
#define TBUF_H 128
#define PATCH_MAX 65536

static unsigned char g_texbits[MAX_TEX][TEX_W * TEX_H];
static unsigned char g_texname[MAX_TEX][8];
static unsigned g_ntex;
static unsigned g_stat_patches, g_stat_real, g_stat_fallback;
static unsigned char g_side_tex[MAX_SIDE];      /* 255 = none */
static unsigned char g_tbuf[TBUF_W * TBUF_H];
static unsigned char g_patch[PATCH_MAX];
static unsigned char *g_tex1, *g_tex2, *g_pnames;
static unsigned g_tex1_size, g_tex2_size, g_pnames_size;

static unsigned char *load_tex_lump(HANDLE h, const struct wad_dir *dir,
                                    unsigned nlump, const char *name,
                                    unsigned cap, unsigned *size_out)
{
    for (unsigned i = 0; i < nlump; i++) {
        const char *a = dir[i].name, *b = name;
        while (*a && *b && *a == *b) { a++; b++; }
        if (*a || *b)
            continue;
        if (dir[i].size == 0 || dir[i].size > cap)
            return 0;
        unsigned char *buf = (unsigned char *)VirtualAlloc(0, cap, 0x3000, 0x04);
        if (buf == 0)
            return 0;
        for (unsigned k = 0; k < cap; k++)
            buf[k] = 0;
        if (read_at(h, dir[i].off, buf, dir[i].size) != 0)
            return 0;
        if (size_out)
            *size_out = dir[i].size;
        return buf;
    }
    return 0;
}

/* Last lump whose 8-byte name matches `nm8` (a PNAMES entry). */
static const struct wad_dir *find_patch_lump(const struct wad_dir *dir,
                                             unsigned nlump,
                                             const unsigned char *nm8)
{
    const struct wad_dir *found = 0;
    for (unsigned i = 0; i < nlump; i++) {
        int same = 1;
        for (int k = 0; k < 8; k++)
            if ((unsigned char)dir[i].name[k] != nm8[k]) { same = 0; break; }
        if (same)
            found = &dir[i];
    }
    return found;
}

/* Draw one patch (column posts) into the 256x128 composition buffer. */
static void compose_patch(const unsigned char *p, unsigned psz, int ox,
                          int oy, unsigned th)
{
    if (psz < 12)
        return;
    unsigned pw = rd16(p);
    if (pw == 0 || pw > TBUF_W || 8 + pw * 2 > psz)
        return;
    for (unsigned cx = 0; cx < pw; cx++) {
        int x = ox + (int)cx;
        if (x < 0 || x >= TBUF_W)
            continue;
        unsigned cp = rd16(p + 8 + cx * 2);
        if (cp >= psz)
            continue;
        while (cp + 1 < psz) {
            int td = p[cp];
            if (td == 0xFF)
                break;
            unsigned ln = p[cp + 1];
            cp += 3;
            if (cp + ln > psz)
                break;
            for (unsigned k = 0; k < ln; k++) {
                int y = oy + td + (int)k;
                if (y < 0 || y >= TBUF_H || y >= (int)th)
                    continue;
                unsigned char px = p[cp + k];
                if (px)
                    g_tbuf[(unsigned)y * TBUF_W + (unsigned)x] = px;
            }
            cp += ln + 1;
        }
    }
}

/* Find a texture definition by its 8-byte name in TEXTURE1 or TEXTURE2. */
static int texdef_find(const unsigned char *nm8, const unsigned char *buf,
                       unsigned bsz, unsigned *w_out, unsigned *h_out,
                       unsigned *np_out, const unsigned char **base_out)
{
    if (buf == 0 || bsz < 4)
        return 0;
    unsigned nt = rd32(buf);
    if (nt == 0 || 4 + nt * 4 > bsz)
        return 0;
    for (unsigned i = 0; i < nt; i++) {
        unsigned off = rd32(buf + 4 + i * 4);
        if (off + 22 > bsz)
            continue;
        const unsigned char *p = buf + off;
        int same = 1;
        for (int k = 0; k < 8; k++)
            if (p[k] != nm8[k]) { same = 0; break; }
        if (!same)
            continue;
        unsigned np = rd16(p + 20);
        if (off + 22 + np * 10 > bsz)
            return 0;
        *w_out = rd16(p + 12);
        *h_out = rd16(p + 14);
        *np_out = np;
        *base_out = p;
        return 1;
    }
    return 0;
}

/* Texture id for a wall texture name: real 64x64 pattern composed from the
 * WAD patches, or a deterministic two-tone 64x64 fallback. */
static int tex_for_name(HANDLE h, const struct wad_dir *dir, unsigned nlump,
                        const unsigned char *nm8)
{
    for (unsigned i = 0; i < g_ntex; i++) {
        int same = 1;
        for (int k = 0; k < 8; k++)
            if (g_texname[i][k] != nm8[k]) { same = 0; break; }
        if (same)
            return (int)i;
    }
    if (g_ntex >= MAX_TEX)
        return 0;
    unsigned id = g_ntex;
    int made = 0;
    if (g_pnames != 0) {
        unsigned tw = 0, th = 0, np = 0;
        const unsigned char *base = 0;
        int found = texdef_find(nm8, g_tex1, g_tex1_size, &tw, &th, &np, &base);
        if (!found)
            found = texdef_find(nm8, g_tex2, g_tex2_size, &tw, &th, &np, &base);
        if (found && tw > 0 && th > 0 && tw <= TBUF_W && th <= TBUF_H) {
            unsigned npat = rd32(g_pnames);
            for (unsigned k = 0; k < TBUF_W * TBUF_H; k++)
                g_tbuf[k] = 0;
            for (unsigned j = 0; j < np; j++) {
                const unsigned char *tp = base + 22 + j * 10;
                int ox = rd16s(tp);
                int oy = rd16s(tp + 2);
                unsigned pidx = rd16(tp + 4);
                if (g_pnames_size < 4 || pidx >= npat ||
                    4 + pidx * 8 + 8 > g_pnames_size)
                    continue;
                const struct wad_dir *pl =
                    find_patch_lump(dir, nlump, g_pnames + 4 + pidx * 8);
                if (pl == 0 || pl->size == 0 || pl->size > sizeof g_patch)
                    continue;
                if (read_at(h, pl->off, g_patch, pl->size) != 0)
                    continue;
                compose_patch(g_patch, pl->size, ox, oy, th);
                g_stat_patches++;
            }
            int nz = 0;
            for (unsigned k = 0; k < TBUF_W * TBUF_H; k++)
                if (g_tbuf[k]) { nz = 1; break; }
            if (nz) {
                for (unsigned y = 0; y < TEX_H; y++) {
                    unsigned sy = (y * th) >> 6;
                    if (sy >= TBUF_H)
                        sy = TBUF_H - 1;
                    for (unsigned x = 0; x < TEX_W; x++) {
                        unsigned sx = (x * tw) >> 6;
                        if (sx >= TBUF_W)
                            sx = TBUF_W - 1;
                        g_texbits[id][y * TEX_W + x] = g_tbuf[sy * TBUF_W + sx];
                    }
                }
                made = 1;
                g_stat_real++;
            }
        }
    }
    if (!made) {
        unsigned h1 = name_hash(nm8, 0x61);
        unsigned h2 = name_hash(nm8, 0x62);
        unsigned char a = g_ngood ? g_good[h1 % g_ngood] : 0x77;
        unsigned char b = g_ngood ? g_good[h2 % g_ngood] : 0x05;
        unsigned kind = h1 & 3;
        for (unsigned y = 0; y < TEX_H; y++) {
            for (unsigned x = 0; x < TEX_W; x++) {
                int pick;
                if (kind == 0)
                    pick = (((x >> 3) + (y >> 3)) & 1);
                else if (kind == 1)
                    pick = (((x + y) >> 3) & 1);
                else if (kind == 2)
                    pick = ((x >> 2) & 1);
                else
                    pick = (((x >> 4) + (y >> 2)) & 1);
                g_texbits[id][y * TEX_W + x] = pick ? a : b;
            }
        }
        g_stat_fallback++;
    }
    for (int k = 0; k < 8; k++)
        g_texname[id][k] = nm8[k];
    g_ntex++;
    return (int)id;
}

/* Load the texture lumps, build every sidedef's pattern, log counts. */
static void build_textures(HANDLE h, const struct wad_dir *dir, unsigned nlump)
{
    g_tex1 = load_tex_lump(h, dir, nlump, "TEXTURE1", 131072, &g_tex1_size);
    g_tex2 = load_tex_lump(h, dir, nlump, "TEXTURE2", 65536, &g_tex2_size);
    g_pnames = load_tex_lump(h, dir, nlump, "PNAMES", 16384, &g_pnames_size);
    for (unsigned i = 0; i < MAX_SIDE; i++)
        g_side_tex[i] = 255;
    for (unsigned i = 0; i < nside; i++) {
        const unsigned char *wt = side_tex(i, 2);
        if (wt[0] == '-' || wt[0] == 0)
            wt = g_none_tex;
        g_side_tex[i] = (unsigned char)tex_for_name(h, dir, nlump, wt);
    }
    say("pe-doom: textures patches=");
    say_dec((long long)g_stat_patches);
    say(" real=");
    say_dec((long long)g_stat_real);
    say(" fallback=");
    say_dec((long long)g_stat_fallback);
    say("\r\n");
}

/* 9 distance-shade levels (128..256, step 16) of the PLAYPAL. */
static unsigned long g_shpal[9][256];

static void build_shpal(void)
{
    for (int l = 0; l < 9; l++) {
        int sh = 128 + l * 16;
        for (int i = 0; i < 256; i++)
            g_shpal[l][i] = shade_rgb(pal_rgb((unsigned char)i), sh);
    }
}

/* Does the 2D point (px,py) collide with a solid (one-sided) wall? */
static int blocked(float px, float py)
{
    const float rad = 16.0f;
    for (unsigned i = 0; i < nline; i++) {
        if (line_back(i) != 0xFFFF)
            continue;
        unsigned a = line_v1(i), b = line_v2(i);
        float ax = (float)vx(a), ay = (float)vy(a);
        float bx = (float)vx(b), by = (float)vy(b);
        float sx = bx - ax, sy = by - ay;
        float len2 = sx * sx + sy * sy;
        if (len2 < 0.01f)
            continue;
        float t = ((px - ax) * sx + (py - ay) * sy) / len2;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        float cx = ax + sx * t, cy = ay + sy * t;
        float dx = px - cx, dy = py - cy;
        if (dx * dx + dy * dy < rad * rad)
            return 1;
    }
    return 0;
}

/* Cast one ray; returns hit distance (0 = no wall), the fallback wall colour,
 * the ceiling/floor colours, the wall texture id and the hit position along
 * the wall segment in map units (texture U). */
static float cast_ray(float ox, float oy, float dx, float dy,
                      unsigned long *wall_rgb, unsigned long *ceil_rgb,
                      unsigned long *floor_rgb, int *wall_tex, float *wall_u)
{
    float best = 1e30f;
    float best_u = 0, best_len = 0;
    int hit = -1;
    for (unsigned i = 0; i < nline; i++) {
        if (line_back(i) != 0xFFFF)
            continue;
        unsigned a = line_v1(i), b = line_v2(i);
        float ax = (float)vx(a), ay = (float)vy(a);
        float sx = (float)(vx(b) - vx(a)), sy = (float)(vy(b) - vy(a));
        float den = dx * sy - dy * sx;
        if (den > -0.00001f && den < 0.00001f)
            continue;
        float qx = ax - ox, qy = ay - oy;
        float t = (qx * sy - qy * sx) / den;
        if (t <= 0.5f || t >= best)
            continue;
        float u = (qx * dy - qy * dx) / den;
        if (u < 0.0f || u > 1.0f)
            continue;
        best = t;
        best_u = u;
        best_len = fsqrt_(sx * sx + sy * sy);
        hit = (int)i;
    }
    if (hit < 0) {
        *wall_rgb = 0;
        *wall_tex = -1;
        *wall_u = 0;
        *ceil_rgb = shade_rgb(pal_rgb(pal_index(g_none_tex, 0x11)), 96);
        *floor_rgb = shade_rgb(pal_rgb(pal_index(g_none_tex, 0x22)), 64);
        return 0;
    }
    unsigned front = line_front((unsigned)hit);
    unsigned sd = side_sector(front);
    const unsigned char *wt = side_tex(front, 2);     /* middle texture */
    if (wt[0] == '-' || wt[0] == 0)
        wt = g_none_tex;
    unsigned char pi = pal_index(wt, 0x33);
    *wall_rgb = pal_rgb(pi);
    *wall_tex = (front < MAX_SIDE && g_side_tex[front] < g_ntex)
                ? (int)g_side_tex[front] : 0;
    *wall_u = best_u * best_len;
    if (sd < nsect) {
        *ceil_rgb = pal_rgb(pal_index(sect_flat(sd, 1), 0x44));
        *floor_rgb = pal_rgb(pal_index(sect_flat(sd, 0), 0x55));
    } else {
        *ceil_rgb = 0x404040ul;
        *floor_rgb = 0x202020ul;
    }
    return best;
}

static void render_frame(void)
{
    const float fov_plane = 0.66f;           /* tan(33 deg) */
    float dirx = fcos(g_angle), diry = fsin(g_angle);
    float planex = -diry * fov_plane, planey = dirx * fov_plane;

    for (int x = 0; x < FB_W; x++) {
        float camx = (2.0f * (float)x + 1.0f) / (float)FB_W - 1.0f;
        float dx = dirx + planex * camx;
        float dy = diry + planey * camx;
        unsigned long wc = 0, cc = 0, fc = 0;
        float wu = 0;
        int wt = 0;
        float t = cast_ray(g_x, g_y, dx, dy, &wc, &cc, &fc, &wt, &wu);
        float perp = 1e30f;
        if (t > 0) {
            float norm = fsqrt_(1.0f + camx * camx);
            perp = t / norm;
        }
        int top = 0, bot = FB_H - 1, lineh = 0;
        if (t > 0) {
            float h = 150.0f * 320.0f / (perp > 1.0f ? perp : 1.0f);
            lineh = (int)h;
            if (lineh > 4000)
                lineh = 4000;
            int mid = FB_H / 2;
            top = mid - lineh / 2;
            bot = mid + lineh / 2;
        }
        int shade_w = 256 - (int)(perp * 0.16f);
        if (shade_w < 128) shade_w = 128;
        if (shade_w > 256) shade_w = 256;
        int shade_f = 224 - (int)(perp * 0.12f);
        if (shade_f < 96) shade_f = 96;
        if (shade_f > 224) shade_f = 224;
        int shade_c = 208 - (int)(perp * 0.10f);
        if (shade_c < 96) shade_c = 96;
        int lev = (shade_w - 128) >> 4;
        if (lev > 8) lev = 8;
        if (lev < 0) lev = 0;
        unsigned long crgb = shade_rgb(cc, shade_c);
        unsigned long frgb = shade_rgb(fc, shade_f);
        if (t > 0 && lineh > 0) {
            /* Sample the 64x64 wall texture: U from the hit position along
             * the segment, V from the row inside the wall slice. */
            const unsigned char *bits = g_texbits[wt >= 0 && wt < MAX_TEX ? wt : 0];
            int tx = (int)wu & (TEX_W - 1);
            int y0 = top < 0 ? 0 : top;
            int y1 = bot > FB_H - 1 ? FB_H - 1 : bot;
            for (int y = 0; y < FB_H; y++) {
                unsigned long rgb;
                if (y < y0)
                    rgb = crgb;
                else if (y > y1)
                    rgb = frgb;
                else {
                    int ty = ((y - top) * TEX_H) / lineh;
                    if (ty < 0) ty = 0;
                    if (ty >= TEX_H) ty = TEX_H - 1;
                    rgb = g_shpal[lev][bits[ty * TEX_W + tx]];
                }
                g_fb[y * FB_W + x] = rgb;
            }
        } else {
            for (int y = 0; y < FB_H; y++) {
                unsigned long rgb;
                if (y < top)
                    rgb = crgb;
                else if (y > bot)
                    rgb = frgb;
                else
                    rgb = wc;
                g_fb[y * FB_W + x] = rgb;
            }
        }
    }
}

/* --- DirectInput8 (same minimal COM surface as tests/pe/hello_input.c) -- */
typedef struct { unsigned long d1; unsigned short d2, d3; unsigned char d4[8]; } MYGUID;

static const MYGUID GUID_SysKeyboard = {
    0x6F1D2B61u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};
static const MYGUID GUID_SysMouse = {
    0x6F1D2B60u, 0xD5A0, 0x11CF, { 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0, 0 }
};
static const MYGUID IID_IDirectInput8A = {
    0xBF798030u, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 }
};

extern long DirectInput8Create(void *hinst, unsigned long version, const void *riid,
                               void **out, void *outer);

#define VT(d, i) (((void **)(((void **)(d))[0]))[i])

static long dinput_create_device(void *di, const void *guid, void **dev, void *outer)
{
    typedef long (*fn_t)(void *, const void *, void **, void *);
    return ((fn_t)VT(di, 3))(di, guid, dev, outer);
}

static long dev_release(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 2))(dev);
}

static long dev_set_format(void *dev, const void *fmt)
{
    typedef long (*fn_t)(void *, const void *);
    return ((fn_t)VT(dev, 11))(dev, fmt);
}

static long dev_set_coop(void *dev, void *hwnd, unsigned long flags)
{
    typedef long (*fn_t)(void *, void *, unsigned long);
    return ((fn_t)VT(dev, 13))(dev, hwnd, flags);
}

static long dev_acquire(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 7))(dev);
}

static long dev_unacquire(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 8))(dev);
}

static long dev_poll(void *dev)
{
    typedef long (*fn_t)(void *);
    return ((fn_t)VT(dev, 25))(dev);
}

static long dev_state(void *dev, unsigned long cb, void *data)
{
    typedef long (*fn_t)(void *, unsigned long, void *);
    return ((fn_t)VT(dev, 9))(dev, cb, data);
}

static void *g_kb, *g_mouse;

struct mouse_state { long x, y, z; unsigned char btn[4]; };

/* --- game state / controls --------------------------------------------- */
static const int DIK_W = 0x11, DIK_A = 0x1E, DIK_S = 0x1F, DIK_D = 0x20;
static const int DIK_F12 = 0x58, DIK_LEFT = 0xCB, DIK_RIGHT = 0xCD;

static struct { const char *name; int dik; int down; } g_keys[] = {
    { "W", 0x11, 0 }, { "S", 0x1F, 0 }, { "A", 0x1E, 0 }, { "D", 0x20, 0 },
    { "LEFT", 0xCB, 0 }, { "RIGHT", 0xCD, 0 }, { "F12", 0x58, 0 },
};
#define NKEYS ((int)(sizeof g_keys / sizeof g_keys[0]))

static int g_ok = 1;
static int g_quit;
static int g_fire_down;
static int g_first_frame;
static int g_health = 100;
static int g_ammo = 50;

static void fail_line(const char *what)
{
    g_ok = 0;
    say("pe-doom: FAIL ");
    say(what);
    say("\r\n");
}

static void key_event(int k, int now)
{
    if (g_keys[k].down == now)
        return;
    g_keys[k].down = now;
    say("pe-doom: key ");
    say(g_keys[k].name);
    say(now ? " down\r\n" : " up\r\n");
}

static void poll_input(void)
{
    unsigned char ks[256];
    struct mouse_state ms;
    memset(ks, 0, sizeof ks);
    memset(&ms, 0, sizeof ms);
    if (g_kb) {
        dev_poll(g_kb);
        dev_state(g_kb, sizeof ks, ks);
        for (int i = 0; i < NKEYS; i++)
            key_event(i, (ks[g_keys[i].dik] & 0x80) ? 1 : 0);
    }
    if (g_mouse) {
        dev_poll(g_mouse);
        dev_state(g_mouse, sizeof ms, &ms);
        if (ms.x != 0) {
            g_angle += (float)ms.x * 0.011f;
            say("pe-doom: mouse dx=");
            say_dec(ms.x);
            say("\r\n");
        }
        int fire = (ms.btn[0] & 0x80) ? 1 : 0;
        if (fire && !g_fire_down) {
            if (g_ammo > 0) {
                g_ammo--;
                say("pe-doom: fire ammo=");
                say_dec(g_ammo);
                say("\r\n");
                say("pe-doom: hud health=");
                say_dec(g_health);
                say(" ammo=");
                say_dec(g_ammo);
                say("\r\n");
            } else {
                say("pe-doom: fire empty\r\n");
            }
        }
        g_fire_down = fire;
    }
}

static int key_down(int dik)
{
    for (int i = 0; i < NKEYS; i++)
        if (g_keys[i].dik == dik)
            return g_keys[i].down;
    return 0;
}

static float norm_deg(float a)
{
    float d = a * 180.0f / PI;
    while (d < 0)
        d += 360.0f;
    while (d >= 360.0f)
        d -= 360.0f;
    return d;
}

static void update(float dt)
{
    float dirx = fcos(g_angle), diry = fsin(g_angle);
    float rightx = -diry, righty = dirx;
    float fwd = 0.0f, strafe = 0.0f, turn = 0.0f;
    if (key_down(DIK_W)) fwd += 1.0f;
    if (key_down(DIK_S)) fwd -= 1.0f;
    if (key_down(DIK_D)) strafe += 1.0f;
    if (key_down(DIK_A)) strafe -= 1.0f;
    if (key_down(DIK_RIGHT)) turn += 1.0f;
    if (key_down(DIK_LEFT)) turn -= 1.0f;
    if (turn != 0.0f)
        g_angle += turn * 2.2f * dt;
    if (fwd == 0.0f && strafe == 0.0f)
        return;
    float len = fsqrt_(fwd * fwd + strafe * strafe);
    float vx_ = (dirx * fwd + rightx * strafe) / len * 220.0f * dt;
    float vy_ = (diry * fwd + righty * strafe) / len * 220.0f * dt;
    if (!blocked(g_x + vx_, g_y))
        g_x += vx_;
    if (!blocked(g_x, g_y + vy_))
        g_y += vy_;
}

/* --- window ------------------------------------------------------------- */
static char g_hud[32];

static void hud_text(void)
{
    int n = 0;
    const char *hs = "HEALTH ";
    for (int i = 0; hs[i]; i++)
        g_hud[n++] = hs[i];
    int h = g_health;
    char b[8];
    int k = 0;
    if (h == 0)
        b[k++] = '0';
    while (h > 0) {
        b[k++] = (char)('0' + (h % 10));
        h /= 10;
    }
    while (k > 0)
        g_hud[n++] = b[--k];
    const char *as = "  AMMO ";
    for (int i = 0; as[i]; i++)
        g_hud[n++] = as[i];
    int a = g_ammo;
    k = 0;
    if (a == 0)
        b[k++] = '0';
    while (a > 0) {
        b[k++] = (char)('0' + (a % 10));
        a /= 10;
    }
    while (k > 0)
        g_hud[n++] = b[--k];
    g_hud[n] = '\0';
}

static void draw_screen(HDC dc)
{
    StretchDIBits(dc, 0, 0, WIN_W, WIN_H, 0, 0, FB_W, FB_H, g_fb, &g_bmi,
                  DIB_RGB_COLORS, SRCCOPY);
    TextOutA(dc, 8, 6, "DOOM E1M1 - FREEDOOM", 20);
    hud_text();
    TextOutA(dc, 8, WIN_H - 34, g_hud, slen(g_hud));
    TextOutA(dc, 8, WIN_H - 18, "W/S move  A/D strafe  arrows/mouse turn  F12 quit", 49);
}

static void present(void)
{
    /* EndPaint pushes the raster (DIB + GDI text) to the window surface;
     * GetDC/ReleaseDC alone would leave the TextOutA HUD unpublished. */
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(g_hwnd, &ps);
    if (dc == 0)
        return;
    draw_screen(dc);
    EndPaint(g_hwnd, &ps);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (dc != 0)
            draw_screen(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:
        g_quit = 1;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void cleanup(void)
{
    if (g_mouse) { dev_unacquire(g_mouse); dev_release(g_mouse); g_mouse = 0; }
    if (g_kb) { dev_unacquire(g_kb); dev_release(g_kb); g_kb = 0; }
}

/* --- main --------------------------------------------------------------- */
int WINAPI WinMainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-doom: start\r\n");

    HANDLE h = CreateFileA("C:/games/freedoom1.wad", GENERIC_READ, 0, 0,
                           OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        h = CreateFileA("/games/freedoom1.wad", GENERIC_READ, 0, 0,
                        OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) {
        fail_line("wad open");
        return 1;
    }
    DWORD wsize = GetFileSize(h, 0);
    if (wsize == (DWORD)-1) {
        fail_line("wad size");
        return 1;
    }
    wad_size = wsize;
    unsigned char hdr[12];
    if (read_at(h, 0, hdr, 12) != 0) {
        fail_line("wad header");
        return 1;
    }
    if (hdr[0] != 'I' || hdr[1] != 'W' || hdr[2] != 'A' || hdr[3] != 'D') {
        fail_line("wad magic");
        return 1;
    }
    unsigned nlump = rd32(hdr + 4), diroff = rd32(hdr + 8);
    wad_lumps = nlump;
    if (nlump == 0 || nlump > 65536 || diroff + nlump * 16 > wad_size) {
        fail_line("wad directory");
        return 1;
    }
    say("pe-doom: wad /games/freedoom1.wad size=");
    say_dec((long long)wad_size);
    say(" lumps=");
    say_dec((long long)wad_lumps);
    say("\r\n");

    struct wad_dir *dir = (struct wad_dir *)VirtualAlloc(0, nlump * sizeof *dir,
                                                         0x3000, 0x04);
    unsigned char *raw = (unsigned char *)VirtualAlloc(0, nlump * 16, 0x3000, 0x04);
    if (dir == 0 || raw == 0 || read_at(h, diroff, raw, nlump * 16) != 0) {
        fail_line("wad read directory");
        return 1;
    }
    for (unsigned i = 0; i < nlump; i++) {
        const unsigned char *e = raw + i * 16;
        dir[i].off = rd32(e);
        dir[i].size = rd32(e + 4);
        for (int k = 0; k < 8; k++)
            dir[i].name[k] = (char)e[8 + k];
        dir[i].name[8] = '\0';
    }
    unsigned mapi = nlump;
    for (unsigned i = 0; i < nlump; i++)
        if (dir[i].name[0] == 'E' && dir[i].name[1] == '1' &&
            dir[i].name[2] == 'M' && dir[i].name[3] == '1') {
            mapi = i;
            break;
        }
    if (mapi == nlump) {
        fail_line("map E1M1 missing");
        return 1;
    }
    unsigned after = mapi + 1;
    if (load_lump(h, dir, nlump, after, "THINGS", wad_thing, sizeof wad_thing,
                  0, 0) != 0) { fail_line("lump THINGS"); return 1; }
    if (load_lump(h, dir, nlump, after, "LINEDEFS", wad_line, sizeof wad_line,
                  0, 0) != 0) { fail_line("lump LINEDEFS"); return 1; }
    if (load_lump(h, dir, nlump, after, "SIDEDEFS", wad_side, sizeof wad_side,
                  0, 0) != 0) { fail_line("lump SIDEDEFS"); return 1; }
    if (load_lump(h, dir, nlump, after, "VERTEXES", wad_vert, sizeof wad_vert,
                  0, 0) != 0) { fail_line("lump VERTEXES"); return 1; }
    if (load_lump(h, dir, nlump, after, "SECTORS", wad_sect, sizeof wad_sect,
                  0, 0) != 0) { fail_line("lump SECTORS"); return 1; }
    if (load_lump(h, dir, nlump, 0, "PLAYPAL", wad_pal, sizeof wad_pal,
                  0, 0) != 0) { fail_line("lump PLAYPAL"); return 1; }
    /* Recover the counts from the directory entries (the helper above only
     * needs them for the THINGS size). */
    for (unsigned i = after; i < nlump && i < after + 8; i++) {
        if (dir[i].name[0] == 'T' && dir[i].name[1] == 'H')
            nthing = dir[i].size / 10;
        if (dir[i].name[0] == 'L' && dir[i].name[1] == 'I')
            nline = dir[i].size / 14;
        if (dir[i].name[0] == 'S' && dir[i].name[1] == 'I')
            nside = dir[i].size / 30;
        if (dir[i].name[0] == 'V' && dir[i].name[1] == 'E')
            nvert = dir[i].size / 4;
        if (dir[i].name[0] == 'S' && dir[i].name[1] == 'E')
            nsect = dir[i].size / 26;
    }
    if (nvert == 0 || nline == 0 || nside == 0 || nsect == 0 || nthing == 0) {
        fail_line("lump counts");
        return 1;
    }

    /* Palette: keep the indices whose colour is visible on screen. */
    g_ngood = 0;
    for (unsigned i = 0; i < 256; i++) {
        unsigned r = wad_pal[i * 3], g = wad_pal[i * 3 + 1], b = wad_pal[i * 3 + 2];
        unsigned luma = (r * 3 + g * 6 + b) / 10;
        if (luma >= 45 && luma <= 220)
            g_good[g_ngood++] = (unsigned char)i;
    }
    build_shpal();
    build_textures(h, dir, nlump);

    /* Player 1 start (thing type 1). */
    g_start_x = 0;
    g_start_y = 0;
    g_start_a = 0;
    for (unsigned i = 0; i < nthing; i++) {
        const unsigned char *t = wad_thing + i * 10;
        if (rd16(t + 6) == 1) {
            g_start_x = rd16s(t);
            g_start_y = rd16s(t + 2);
            g_start_a = rd16s(t + 4);
            break;
        }
    }
    g_x = (float)g_start_x;
    g_y = (float)g_start_y;
    g_angle = (float)g_start_a * PI / 180.0f;

    say("pe-doom: map E1M1 vertices=");
    say_dec((long long)nvert);
    say(" linedefs=");
    say_dec((long long)nline);
    say(" sidedefs=");
    say_dec((long long)nside);
    say(" sectors=");
    say_dec((long long)nsect);
    say(" start=");
    say_dec(g_start_x);
    say(",");
    say_dec(g_start_y);
    say(",");
    say_dec(g_start_a);
    say("\r\n");

    /* Window + DIB. */
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = WndProc;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.lpszClassName = "DoomWadClass";
    RegisterClassA(&wc);
    g_hwnd = CreateWindowExA(0, "DoomWadClass", "DOOM - E1M1", WS_OVERLAPPEDWINDOW,
                             40, 40, WIN_W, WIN_H, 0, 0, (HINSTANCE)0, 0);
    if (g_hwnd == 0) {
        fail_line("window");
        return 1;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    memset(&g_bmi, 0, sizeof g_bmi);
    g_bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_bmi.bmiHeader.biWidth = FB_W;
    g_bmi.bmiHeader.biHeight = -FB_H;
    g_bmi.bmiHeader.biPlanes = 1;
    g_bmi.bmiHeader.biBitCount = 32;
    g_bmi.bmiHeader.biCompression = BI_RGB;
    say("pe-doom: window ");
    say_dec(WIN_W);
    say("x");
    say_dec(WIN_H);
    say("\r\n");

    /* DirectInput8 keyboard + mouse. */
    void *di = 0;
    long hr = DirectInput8Create(0, 0x0800, &IID_IDirectInput8A, &di, 0);
    if (hr != 0 || di == 0) {
        fail_line("dinput");
        return 1;
    }
    if (dinput_create_device(di, &GUID_SysKeyboard, &g_kb, 0) != 0 || g_kb == 0) {
        fail_line("dinput kbd");
        return 1;
    }
    if (dinput_create_device(di, &GUID_SysMouse, &g_mouse, 0) != 0 || g_mouse == 0) {
        fail_line("dinput mouse");
        return 1;
    }
    dev_set_format(g_kb, 0);
    dev_set_format(g_mouse, 0);
    dev_set_coop(g_kb, g_hwnd, 5);
    dev_set_coop(g_mouse, g_hwnd, 5);
    dev_acquire(g_kb);
    dev_acquire(g_mouse);

    /* First frame, then the loop. */
    unsigned long long t0 = GetTickCount64();
    unsigned long long tprev = t0;
    int tprev_ms = (int)timeGetTime();
    long frames = 0;
    int printed_pos = -100;
    render_frame();
    present();
    frames++;
    say("pe-doom: OK doom\r\n");
    say("pe-doom: hud health=");
    say_dec(g_health);
    say(" ammo=");
    say_dec(g_ammo);
    say("\r\n");
    g_first_frame = 1;

    while (!g_quit) {
        MSG msg;
        while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_quit = 1;
                break;
            }
            DispatchMessageA(&msg);
        }
        if (g_quit)
            break;
        poll_input();
        if (key_down(DIK_F12)) {
            g_quit = 1;
            break;
        }
        int nowms = (int)timeGetTime();
        int dms = nowms - tprev_ms;
        tprev_ms = nowms;
        if (dms < 1)
            dms = 1;
        if (dms > 100)
            dms = 100;
        update((float)dms * 0.001f);
        render_frame();
        present();
        frames++;
        if (frames - printed_pos >= 5) {
            printed_pos = (int)frames;
            g_deg = (int)norm_deg(g_angle);
            say("pe-doom: pos x=");
            say_dec((int)(g_x < 0 ? g_x - 0.5f : g_x + 0.5f));
            say(" y=");
            say_dec((int)(g_y < 0 ? g_y - 0.5f : g_y + 0.5f));
            say(" angle=");
            say_dec(g_deg);
            say(" frame=");
            say_dec(frames);
            say("\r\n");
        }
        if ((GetTickCount64() - t0) > 4000000ULL) {
            fail_line("timeout");
            g_quit = 1;
        }
    }

    g_deg = (int)norm_deg(g_angle);
    cleanup();
    say("pe-doom: exit frames=");
    say_dec(frames);
    say(" x=");
    say_dec((int)(g_x < 0 ? g_x - 0.5f : g_x + 0.5f));
    say(" y=");
    say_dec((int)(g_y < 0 ? g_y - 0.5f : g_y + 0.5f));
    say(" angle=");
    say_dec(g_deg);
    say("\r\n");
    if (g_ok && g_first_frame)
        say("pe-doom: OK doom\r\n");
    (void)tprev;
    ExitProcess(g_ok ? 0 : 1);
    return g_ok ? 0 : 1;
}

void mainCRTStartup(void)
{
    WinMainCRTStartup();
}
