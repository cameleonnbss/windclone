/* WindClone — mini DOOM (WAD reader + textured raycaster) example (v0.1.778).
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
 *   - draws floors and ceilings with flat casting from the real 64x64 flat
 *     lumps (F_START..F_END), and doors with a real opening height: the leaf
 *     (two-sided line whose back sector is a closed door sector) slides up
 *     from the ceiling when SPACE is pressed nearby, the player walks under
 *     it once the opening reaches 56 units, and it closes again after a 4 s
 *     hold (unless someone stands in the doorway); the gap under the leaf
 *     shows the room behind;
 *   - starts at the player-1 start thing of E1M1 and renders the map with a
 *     320x200 segment raycast: walls sample their 64x64 texel pattern (U from
 *     the hit position along the segment, V from the slice height), with
 *     distance shading via a precomputed shaded palette; the 320x200 buffer is
 *     scaled into a 480x300 window through a top-down DIB and StretchDIBits,
 *     with a GDI HUD (health, ammo, score, high score) drawn by TextOutA;
 *   - imps (THINGS type 3001) are drawn as billboard sprites, chase the player
 *     when they see them (70 units/s, stopping at walls, each other and the
 *     player), block the player's path when adjacent and leave a corpse when
 *     they die after three hitscan shots from the left mouse button (+100
 *     score); they throw fireballs that hurt the player (10 per hit); at 0
 *     health a death screen shows for 2.5 s and the scene restarts in place
 *     with health 100 and ammo 50; ammo is limited (50 start, 200 max) and
 *     the three ammo clip things (THINGS type 2007) give +10 when walked
 *     over; the high score lives in D:/scores.ini (or E:/, F:,
 *     /tmp/scores.ini) and is reloaded at startup;
 *   - health and armor pickups from the real THINGS list: medikits (+25),
 *     stimpacks (+10), green armor (100), armor bonuses (+1 up to 200); green
 *     armor absorbs one third of every hit; the HUD shows HEALTH, ARMOR,
 *     AMMO, SHELLS, SCORE, HI and the active weapon;
 *   - the shotgun (THINGS type 2001) is a second weapon with its own shells
 *     (types 2008 / 2049, +4 / +20, max 50): 7 pellets in a +-10 degree fan,
 *     8 damage each; keys 1 (pistol) and 2 (shotgun) switch both ways;
 *   - the real E1M1 exit switch (linedef special 11, or walk-over 52/124) is
 *     used with SPACE: the game loads the next map (E1M2, E1M3 ...) from the
 *     WAD with its own geometry, textures, flats, doors, imps and pickups
 *     while keeping health, armor, ammo, shells, shotgun and score;
 *   - WAD sounds (DSPISTOL, DSDOROPN, DSDORCLS, DSFIRSHT, DSPODTH1, DSPLPAIN,
 *     DSITEMUP) are played as in-memory WAV files through winmm PlaySoundA;
 *   - reads the keyboard and the mouse through DirectInput8 (GUID_SysKeyboard
 *     and GUID_SysMouse): W/S forward/back, A/D strafe, Left/Right arrows turn,
 *     relative mouse X turns, left mouse button fires, SPACE opens a door,
 *     F12 quits.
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

static int has_flag(const char *s, const char *f)
{
    for (const char *p = s; p && *p; p++) {
        const char *a = p, *b = f;
        while (*a && *b && *a == *b) { a++; b++; }
        if (!*b)
            return 1;
    }
    return 0;
}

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
#define MAX_TEX 192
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

/* Load the texture lumps, build every sidedef's pattern, log counts.
 * The cache is per level: each level load resets it (MAX_TEX holds one map). */
static void build_textures(HANDLE h, const struct wad_dir *dir, unsigned nlump,
                           int quiet)
{
    if (g_pnames == 0) {
        g_tex1 = load_tex_lump(h, dir, nlump, "TEXTURE1", 131072, &g_tex1_size);
        g_tex2 = load_tex_lump(h, dir, nlump, "TEXTURE2", 65536, &g_tex2_size);
        g_pnames = load_tex_lump(h, dir, nlump, "PNAMES", 16384, &g_pnames_size);
    }
    g_ntex = 0;
    g_stat_patches = 0;
    g_stat_real = 0;
    g_stat_fallback = 0;
    for (unsigned i = 0; i < MAX_SIDE; i++)
        g_side_tex[i] = 255;
    for (unsigned i = 0; i < nside; i++) {
        const unsigned char *wt = side_tex(i, 2);
        if (wt[0] == '-' || wt[0] == 0)
            wt = g_none_tex;
        g_side_tex[i] = (unsigned char)tex_for_name(h, dir, nlump, wt);
    }
    if (quiet)
        return;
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

/* --- shared game state -------------------------------------------------- */
static int g_health = 100;
/* Test-only flag: --test-invulnerable floors health at 20 so a scripted
 * run never dies. Never set by default; the rest of the game is normal. */
static int g_test_invulnerable;
static int g_test_inv_after;  /* active after the first restart only */
static int g_test_god;        /* --test-god: floor at 20 from the start */
static int g_test_ammo;       /* --test-ammo: ammo/shells refill when empty */
static int g_test_noblock;    /* --test-noblock: imps do not stop the player */
static int g_test_lot11;      /* --test-lot11: E2M1 bestiary + weapons + saves */
static int g_test_lot12;      /* --test-lot12: maps E1M2-E1M4, sounds, volume */
static int g_test_noalert;    /* legacy scripted modes: no gunshot alert */
static int g_armor;             /* green armor + armor bonuses, 0..200 */
static int g_ammo = 50;         /* pistol bullets, 0..200 */
static int g_shells;            /* shotgun shells, 0..50 */
static int g_weapon;            /* 0 = pistol, 1 = shotgun, 2 = chaingun */
static int g_shotgun_owned;
static int g_chaingun_owned;
static float g_cg_cd;           /* chaingun shot cooldown */
static int g_cg_idx;            /* chaingun dispersion index */
static int g_quit;
static int g_score, g_hi, g_hi_start;
static int g_dead;              /* death screen until the scene restarts */
static float g_dead_t;
static float g_block_log_t;     /* rate limit for the "blocked imp" line */
static float g_imp_log_t;       /* nearest living imp trace every 0.5 s */
/* Lot 10 (0.1.801): --test-imps-only keeps the E1M1 imp choreography of the
 * earlier scenario; normal play and E1M2/E1M3 spawn all three monster kinds. */
static int g_test_imps_only;

/* WAD handle + directory, kept for level changes (E1M1 -> E1M2 ...). */
static HANDLE g_wad_h;
static const struct wad_dir *g_dir;
static unsigned g_nlump;
static unsigned g_map_idx;
static char g_map_name[9];      /* "E1M1" */

/* --- WAD sounds (DMX lumps -> in-memory WAV -> winmm PlaySoundA) --------- */
#define WAV_PCM_MAX 12000
static unsigned char g_wav[44 + WAV_PCM_MAX];
static int g_snd_vol = 100;    /* in-game sound volume, 0..100 */
static HANDLE g_sh;
static const struct wad_dir *g_sdir;
static unsigned g_snlump;

static int nm8_eq(const char *nm, const char *lit)
{
    for (int k = 0; k < 8; k++) {
        char c = lit[k];
        if (nm[k] != c)
            return 0;
        if (c == 0)
            return 1;
    }
    return 1;
}

static void play_sound(const char *name)
{
    if (g_sh == 0 || g_sdir == 0)
        return;
    const struct wad_dir *d = 0;
    for (unsigned i = 0; i < g_snlump; i++) {
        if (nm8_eq(g_sdir[i].name, name)) { d = &g_sdir[i]; break; }
    }
    if (d == 0 || d->size < 16)
        return;
    unsigned char hdr[8];
    if (read_at(g_sh, d->off, hdr, 8) != 0)
        return;
    unsigned fmt = rd16(hdr), rate = rd16(hdr + 2);
    unsigned len = rd32(hdr + 4);
    if (fmt != 3 && fmt != 1)
        return;
    if (rate < 4000 || rate > 48000)
        rate = 11025;
    if (len > d->size - 8)
        len = d->size - 8;
    if (len > WAV_PCM_MAX)
        len = WAV_PCM_MAX;
    if (len < 16)
        return;
    if (read_at(g_sh, d->off + 8, g_wav + 44, len) != 0)
        return;
    unsigned char *w = g_wav;
    unsigned riff = 36 + len;
    w[0] = 'R'; w[1] = 'I'; w[2] = 'F'; w[3] = 'F';
    w[4] = (unsigned char)riff; w[5] = (unsigned char)(riff >> 8);
    w[6] = (unsigned char)(riff >> 16); w[7] = (unsigned char)(riff >> 24);
    w[8] = 'W'; w[9] = 'A'; w[10] = 'V'; w[11] = 'E';
    w[12] = 'f'; w[13] = 'm'; w[14] = 't'; w[15] = ' ';
    w[16] = 16; w[17] = 0; w[18] = 0; w[19] = 0;
    w[20] = 1; w[21] = 0;                    /* PCM */
    w[22] = 1; w[23] = 0;                    /* mono */
    w[24] = (unsigned char)rate; w[25] = (unsigned char)(rate >> 8);
    w[26] = (unsigned char)(rate >> 16); w[27] = (unsigned char)(rate >> 24);
    w[28] = (unsigned char)rate; w[29] = (unsigned char)(rate >> 8);
    w[30] = (unsigned char)(rate >> 16); w[31] = (unsigned char)(rate >> 24);
    w[32] = 1; w[33] = 0;                    /* block align */
    w[34] = 8; w[35] = 0;                    /* bits */
    w[36] = 'd'; w[37] = 'a'; w[38] = 't'; w[39] = 'a';
    w[40] = (unsigned char)len; w[41] = (unsigned char)(len >> 8);
    w[42] = (unsigned char)(len >> 16); w[43] = (unsigned char)(len >> 24);
    /* In-game volume: scale the 8-bit unsigned PCM around silence (128). */
    if (g_snd_vol < 100) {
        for (unsigned k = 0; k < len; k++) {
            int sv = 128 + (((int)g_wav[44 + k] - 128) * g_snd_vol) / 100;
            if (sv < 0) sv = 0;
            if (sv > 255) sv = 255;
            g_wav[44 + k] = (unsigned char)sv;
        }
    }
    PlaySoundA((const char *)g_wav, 0, 0x0005);   /* SND_MEMORY|SND_ASYNC */
    say("pe-doom: sound ");
    say(name);
    say(" vol=");
    say_dec(g_snd_vol);
    say("\r\n");
}

/* In-game volume step (keys - and = change it by 10, clamped to 0..100). */
static void snd_vol_step(int d)
{
    g_snd_vol += d;
    if (g_snd_vol < 0)
        g_snd_vol = 0;
    if (g_snd_vol > 100)
        g_snd_vol = 100;
    say("pe-doom: volume=");
    say_dec(g_snd_vol);
    say("\r\n");
}

/* --- flats (F_START..F_END, 64x64 palette indices) --------------------- */
#define MAX_FLAT 96
#define FLAT_N 4096
static unsigned char g_flatbits[MAX_FLAT][FLAT_N];
static unsigned char g_flatname[MAX_FLAT][8];
static unsigned g_nflat;
static unsigned g_flat_real, g_flat_fallback;
static unsigned char g_sect_flat[MAX_SECT][2];   /* 255 = fallback colour */

static int flat_for_name(HANDLE h, const struct wad_dir *dir, unsigned nlump,
                         unsigned fstart, unsigned fend,
                         const unsigned char *nm8)
{
    for (unsigned i = 0; i < g_nflat; i++) {
        int same = 1;
        for (int k = 0; k < 8; k++)
            if (g_flatname[i][k] != nm8[k]) { same = 0; break; }
        if (same)
            return (int)i;
    }
    if (g_nflat >= MAX_FLAT)
        return -1;
    int found = 0;
    for (unsigned i = fstart + 1; i < fend && i < nlump; i++) {
        int same = 1;
        for (int k = 0; k < 8; k++)
            if ((unsigned char)dir[i].name[k] != nm8[k]) { same = 0; break; }
        if (!same)
            continue;
        if (dir[i].size == FLAT_N &&
            read_at(h, dir[i].off, g_flatbits[g_nflat], FLAT_N) == 0)
            found = 1;
        break;
    }
    if (!found) {
        g_flat_fallback++;
        return -1;
    }
    unsigned id = g_nflat++;
    for (int k = 0; k < 8; k++)
        g_flatname[id][k] = nm8[k];
    g_flat_real++;
    return (int)id;
}

static void build_flats(HANDLE h, const struct wad_dir *dir, unsigned nlump,
                        int quiet)
{
    unsigned fstart = nlump, fend = nlump;
    for (unsigned i = 0; i < nlump; i++) {
        if (nm8_eq(dir[i].name, "F_START")) { fstart = i; break; }
    }
    for (unsigned i = fstart + 1; i < nlump; i++) {
        if (nm8_eq(dir[i].name, "F_END")) { fend = i; break; }
    }
    g_nflat = 0;
    g_flat_real = 0;
    g_flat_fallback = 0;
    for (unsigned i = 0; i < MAX_SECT; i++) {
        g_sect_flat[i][0] = 255;
        g_sect_flat[i][1] = 255;
    }
    for (unsigned s = 0; s < nsect && s < MAX_SECT; s++) {
        for (int ce = 0; ce < 2; ce++) {
            const unsigned char *nm = sect_flat(s, ce);
            if (nm[0] == '-' || nm[0] == 0 || fend == nlump || fend <= fstart)
                continue;
            int id = flat_for_name(h, dir, nlump, fstart, fend, nm);
            if (id >= 0)
                g_sect_flat[s][ce] = (unsigned char)id;
        }
    }
    if (quiet)
        return;
    say("pe-doom: flats real=");
    say_dec((long long)g_flat_real);
    say(" fallback=");
    say_dec((long long)g_flat_fallback);
    say("\r\n");
}

/* --- persistent high scores: D:/scores.ini, E:, F: (never /tmp) -------- */
static char g_score_path[32];
static const char *const g_score_cand[3] = {
    "D:/scores.ini", "E:/scores.ini", "F:/scores.ini"
};

static int scores_read(const char *path, char *buf, int cap)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0,
                           OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    DWORD sz = GetFileSize(h, 0);
    if (sz == (DWORD)-1) {
        CloseHandle(h);
        return -1;
    }
    if ((int)sz > cap - 1)
        sz = (DWORD)(cap - 1);
    DWORD got = 0;
    if (sz > 0)
        ReadFile(h, buf, sz, &got, 0);
    buf[got] = 0;
    CloseHandle(h);
    return (int)got;
}

static int scores_key(const char *buf, const char *key, int *out)
{
    int klen = slen(key);
    int i = 0;
    while (buf[i]) {
        int j = i;
        while (buf[j] && buf[j] != '\n' && buf[j] != '\r')
            j++;
        int m = 1;
        for (int k = 0; k < klen; k++) {
            if (buf[i + k] != key[k]) { m = 0; break; }
        }
        if (m && buf[i + klen] == '=') {
            int v = 0, n = 0, p = i + klen + 1;
            while (buf[p] >= '0' && buf[p] <= '9') {
                v = v * 10 + (buf[p] - '0');
                p++;
                n++;
            }
            if (n > 0) { *out = v; return 1; }
        }
        i = j;
        while (buf[i] == '\n' || buf[i] == '\r')
            i++;
    }
    return 0;
}

static void load_scores(void)
{
    char buf[512];
    g_score_path[0] = 0;
    g_hi = 0;
    g_hi_start = 0;
    for (int c = 0; c < 3; c++) {
        if (scores_read(g_score_cand[c], buf, (int)sizeof buf) < 0)
            continue;
        for (int k = 0; g_score_cand[c][k] && k < 31; k++)
            g_score_path[k] = g_score_cand[c][k];
        g_score_path[slen(g_score_cand[c])] = 0;
        say("pe-doom: scores file ");
        say(g_score_cand[c]);
        say("\r\n");
        int v = 0;
        if (scores_key(buf, "doom", &v))
            g_hi = v;
        g_hi_start = g_hi;
        say("pe-doom: scores loaded doom=");
        say_dec(g_hi);
        say("\r\n");
        return;
    }
    say("pe-doom: scores file none\r\n");
    say("pe-doom: scores loaded doom=0\r\n");
}

static void save_scores(void)
{
    if (g_score > g_hi)
        g_hi = g_score;
    if (g_hi <= g_hi_start)
        return;
    char in[512];
    int has_in = 0;
    if (g_score_path[0] && scores_read(g_score_path, in, (int)sizeof in) >= 0)
        has_in = 1;
    char out[512];
    int n = 0;
    if (has_in) {
        int i = 0;
        while (in[i]) {
            int j = i;
            while (in[j] && in[j] != '\n' && in[j] != '\r')
                j++;
            int l = j - i;
            int isdoom = (l >= 5 && in[i] == 'd' && in[i + 1] == 'o' &&
                          in[i + 2] == 'o' && in[i + 3] == 'm' && in[i + 4] == '=');
            if (!isdoom && l > 0 && n + l + 2 < (int)sizeof out) {
                for (int k = 0; k < l; k++)
                    out[n++] = in[i + k];
                out[n++] = '\n';
            }
            i = j;
            while (in[i] == '\n' || in[i] == '\r')
                i++;
        }
    }
    if (n + 24 < (int)sizeof out) {
        const char *dk = "doom=";
        for (int k = 0; dk[k]; k++)
            out[n++] = dk[k];
        int v = g_hi;
        char b[12];
        int nb = 0;
        if (v == 0)
            b[nb++] = '0';
        while (v > 0) {
            b[nb++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (nb > 0)
            out[n++] = b[--nb];
        out[n++] = '\n';
    }
    out[n] = 0;
    int wrote = 0;
    if (g_score_path[0]) {
        HANDLE h = CreateFileA(g_score_path, GENERIC_WRITE, 0, 0,
                               CREATE_ALWAYS, 0, 0);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD w = 0;
            WriteFile(h, out, (DWORD)n, &w, 0);
            CloseHandle(h);
            wrote = 1;
        }
    }
    for (int c = 0; c < 3 && !wrote; c++) {
        HANDLE h = CreateFileA(g_score_cand[c], GENERIC_WRITE, 0, 0,
                               CREATE_ALWAYS, 0, 0);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        DWORD w = 0;
        WriteFile(h, out, (DWORD)n, &w, 0);
        CloseHandle(h);
        wrote = 1;
        for (int k = 0; g_score_cand[c][k] && k < 31; k++)
            g_score_path[k] = g_score_cand[c][k];
        g_score_path[slen(g_score_cand[c])] = 0;
        say("pe-doom: scores file ");
        say(g_score_cand[c]);
        say("\r\n");
    }
    if (wrote) {
        g_hi_start = g_hi;
        say("pe-doom: scores saved doom=");
        say_dec(g_hi);
        say("\r\n");
    }
}

/* --- monsters (7 kinds of the WAD), projectiles ------------------------- */
#define MAX_MON 256
#define MAX_BALL 128
#define MAX_PICK 256
#define MON_IMP      0   /* THINGS 3001: 60 hp, walks to contact, fireball */
#define MON_SOLDIER  1   /* THINGS 3004: 20 hp, holds range, one bullet  */
#define MON_SERGEANT 2   /* THINGS    9: 30 hp, holds range, 3 pellets  */
#define MON_DEMON    3   /* THINGS 3002: 150 hp, runs to contact, bite  */
#define MON_BARON    4   /* THINGS 3003: 1000 hp, holds range, big ball */
#define MON_CACO     5   /* THINGS 3005: 400 hp, holds range, plasma   */
#define MON_LOST     6   /* THINGS 3006: 100 hp, fast charge, bite     */
#define BALL_IMP     0
#define BALL_BULLET  1
#define BALL_PELLET  2
#define BALL_BARON   3
#define BALL_CACO    4
struct mon { float x, y; int hp; int alive; int corpse; int kind; float t_attack;
            int alerted; };
static struct mon g_mon[MAX_MON];
static int g_nmon;
static int g_cnt_imp, g_cnt_soldier, g_cnt_sergeant;
static int g_cnt_demon, g_cnt_baron, g_cnt_caco, g_cnt_lost;
struct fball { float x, y, vx, vy, ttl; int alive; int kind; int dmg; };
static struct fball g_ball[MAX_BALL];

static int mon_hp(int kind)
{
    switch (kind) {
    case MON_DEMON: return 150;
    case MON_BARON: return 1000;
    case MON_CACO: return 400;
    case MON_LOST: return 100;
    case MON_IMP: return 60;
    case MON_SOLDIER: return 20;
    default: return 30;
    }
}
static const char *mon_name(int kind)
{
    switch (kind) {
    case MON_IMP: return "imp";
    case MON_SOLDIER: return "soldier";
    case MON_SERGEANT: return "sergeant";
    case MON_DEMON: return "demon";
    case MON_BARON: return "baron";
    case MON_CACO: return "caco";
    default: return "lost";
    }
}
static float mon_speed(int kind)
{
    switch (kind) {
    case MON_IMP: return 70.0f;
    case MON_SOLDIER: return 60.0f;
    case MON_SERGEANT: return 55.0f;
    case MON_DEMON: return 110.0f;
    case MON_BARON: return 75.0f;
    case MON_CACO: return 85.0f;
    default: return 150.0f;
    }
}
static float mon_interval(int kind)
{
    switch (kind) {
    case MON_IMP: return 2.2f;
    case MON_SOLDIER: return 1.7f;
    case MON_SERGEANT: return 2.4f;
    case MON_DEMON: return 1.4f;
    case MON_BARON: return 1.9f;
    case MON_CACO: return 2.0f;
    default: return 1.2f;
    }
}
static const char *mon_death_sound(int kind)
{
    switch (kind) {
    case MON_IMP: return "DSPODTH1";
    case MON_SOLDIER: return "DSPODTH2";
    case MON_SERGEANT: return "DSPODTH3";
    case MON_DEMON: return "DSBGDTH1";
    case MON_BARON: return "DSBRSDTH";
    case MON_CACO: return "DSCACDTH";
    default: return "DSPLDETH";
    }
}
enum {
    PICK_CLIP,          /* 2007: +10 bullets (max 200) */
    PICK_SHELLS,        /* 2008: +4 shells (max 50) */
    PICK_SHELLBOX,      /* 2049: +20 shells (max 50) */
    PICK_MEDIKIT,       /* 2012: +25 health (max 100) */
    PICK_STIMPACK,      /* 2011: +10 health (max 100) */
    PICK_GREENARMOR,    /* 2018: armor to 100 when below */
    PICK_ARMORBONUS,    /* 2015: +1 armor (max 200) */
    PICK_SHOTGUN,       /* 2001: the shotgun weapon */
    PICK_CHAINGUN       /* 2002: the chaingun weapon */
};
struct pickup { float x, y; int got; int kind; };
static struct pickup g_pick[MAX_PICK];
static int g_npick;
static int g_cnt_clip, g_cnt_medikit, g_cnt_stimpack, g_cnt_armor;
static int g_cnt_shotgun, g_cnt_shells, g_cnt_chaingun;

static int iround(float v)
{
    return (int)(v < 0 ? v - 0.5f : v + 0.5f);
}

/* (Re)spawn the imps and the pickups of the current map at their THINGS
 * positions; used at start, after the death screen and on a new level. */
static int blocked_at(float px, float py, float rad);
static int clear_line(float ax, float ay, float bx, float by);

static void mon_add(int kind, float x, float y)
{
    if (g_nmon >= MAX_MON)
        return;
    struct mon *m = &g_mon[g_nmon];
    m->x = x;
    m->y = y;
    m->kind = kind;
    m->hp = mon_hp(kind);
    m->alive = 1;
    m->corpse = 0;
    m->alerted = 0;
    m->t_attack = 0.8f + (float)(g_nmon % 4) * 0.35f +
                  (float)kind * 0.25f;
    switch (kind) {
    case MON_IMP: g_cnt_imp++; break;
    case MON_SOLDIER: g_cnt_soldier++; break;
    case MON_SERGEANT: g_cnt_sergeant++; break;
    case MON_DEMON: g_cnt_demon++; break;
    case MON_BARON: g_cnt_baron++; break;
    case MON_CACO: g_cnt_caco++; break;
    default: g_cnt_lost++; break;
    }
    g_nmon++;
}

static void actors_reset(void)
{
    g_nmon = 0;
    g_cnt_imp = g_cnt_soldier = g_cnt_sergeant = 0;
    g_cnt_demon = g_cnt_baron = g_cnt_caco = g_cnt_lost = 0;
    {
        int e1m1 = nm8_eq(g_map_name, "E1M1");
        for (unsigned i = 0; i < nthing && g_nmon < MAX_MON; i++) {
            const unsigned char *t = wad_thing + i * 10;
            int type = (int)rd16(t + 6);
            int kind;
            if (type == 3001) kind = MON_IMP;
            else if (type == 3004) kind = MON_SOLDIER;
            else if (type == 9) kind = MON_SERGEANT;
            else if (type == 3002) kind = MON_DEMON;
            else if (type == 3003) kind = MON_BARON;
            else if (type == 3005) kind = MON_CACO;
            else if (type == 3006) kind = MON_LOST;
            else continue;
            if (g_test_imps_only && e1m1 && kind != MON_IMP)
                continue;
            mon_add(kind, (float)rd16s(t), (float)rd16s(t + 2));
        }
    }
    /* Test-only flag --test-lot11: one demon, caco, lost soul and baron in
     * sight of the player start (plus the weapons at the start). */
    int tsx = g_start_x, tsy = g_start_y, tsa = g_start_a;
    for (unsigned i = 0; i < nthing; i++) {
        const unsigned char *t = wad_thing + i * 10;
        if (rd16(t + 6) == 1) {
            tsx = rd16s(t);
            tsy = rd16s(t + 2);
            tsa = rd16s(t + 4);
            break;
        }
    }
    if (g_test_lot11) {
        /* Demon, cacodemon and baron stand on the player's facing line (they
         * attack from range / stop at 46); the lost soul charges from another
         * clear direction so the demon does not block its run to the player. */
        static const int kinds[3] = { MON_DEMON, MON_CACO, MON_BARON };
        static const float dists[3] = { 100.0f, 160.0f, 280.0f };
        int prim = -1;
        for (int a = 0; a < 4; a++) {
            float ang = (float)(tsa + a * 90) * PI / 180.0f;
            float ux = fcos(ang), uy = fsin(ang);
            int ok = 1;
            for (int k = 0; k < 3; k++) {
                float tx = (float)tsx + ux * dists[k];
                float ty = (float)tsy + uy * dists[k];
                if (blocked_at(tx, ty, 20.0f) ||
                    !clear_line((float)tsx, (float)tsy, tx, ty)) {
                    ok = 0;
                    break;
                }
            }
            if (ok) {
                prim = a;
                break;
            }
        }
        if (prim < 0)
            prim = 3;
        {
            float ang = (float)(tsa + prim * 90) * PI / 180.0f;
            float ux = fcos(ang), uy = fsin(ang);
            for (int k = 0; k < 3; k++)
                mon_add(kinds[k], (float)tsx + ux * dists[k],
                        (float)tsy + uy * dists[k]);
        }
        int lostr = -1;
        for (int a = 0; a < 4; a++) {
            if (a == prim)
                continue;
            float ang = (float)(tsa + a * 90) * PI / 180.0f;
            float tx = (float)tsx + fcos(ang) * 100.0f;
            float ty = (float)tsy + fsin(ang) * 100.0f;
            if (!blocked_at(tx, ty, 20.0f) &&
                clear_line((float)tsx, (float)tsy, tx, ty)) {
                lostr = a;
                break;
            }
        }
        if (lostr < 0)
            lostr = prim;
        {
            float ang = (float)(tsa + lostr * 90) * PI / 180.0f;
            mon_add(MON_LOST, (float)tsx + fcos(ang) * 100.0f,
                    (float)tsy + fsin(ang) * 100.0f);
        }
    }
    g_npick = 0;
    g_cnt_clip = g_cnt_medikit = g_cnt_stimpack = g_cnt_armor = 0;
    g_cnt_shotgun = g_cnt_shells = g_cnt_chaingun = 0;
    for (unsigned i = 0; i < nthing && g_npick < MAX_PICK; i++) {
        const unsigned char *t = wad_thing + i * 10;
        int type = (int)rd16(t + 6);
        int kind = -1;
        if (type == 2007) { kind = PICK_CLIP; g_cnt_clip++; }
        else if (type == 2008) { kind = PICK_SHELLS; g_cnt_shells++; }
        else if (2049 == type) { kind = PICK_SHELLBOX; g_cnt_shells++; }
        else if (type == 2012) { kind = PICK_MEDIKIT; g_cnt_medikit++; }
        else if (type == 2011) { kind = PICK_STIMPACK; g_cnt_stimpack++; }
        else if (type == 2018) { kind = PICK_GREENARMOR; g_cnt_armor++; }
        else if (type == 2015) { kind = PICK_ARMORBONUS; g_cnt_armor++; }
        else if (type == 2001) { kind = PICK_SHOTGUN; g_cnt_shotgun++; }
        else if (type == 2002) { kind = PICK_CHAINGUN; g_cnt_chaingun++; }
        if (kind < 0)
            continue;
        g_pick[g_npick].x = (float)rd16s(t);
        g_pick[g_npick].y = (float)rd16s(t + 2);
        g_pick[g_npick].got = 0;
        g_pick[g_npick].kind = kind;
        g_npick++;
    }
    if (g_test_lot11) {
        static const int tk[3] = { PICK_CHAINGUN, PICK_SHOTGUN, PICK_SHELLBOX };
        for (int k = 0; k < 3 && g_npick < MAX_PICK; k++) {
            g_pick[g_npick].x = (float)tsx;
            g_pick[g_npick].y = (float)tsy;
            g_pick[g_npick].got = 0;
            g_pick[g_npick].kind = tk[k];
            if (tk[k] == PICK_CHAINGUN) g_cnt_chaingun++;
            else if (tk[k] == PICK_SHOTGUN) g_cnt_shotgun++;
            else g_cnt_shells++;
            g_npick++;
        }
    }
    for (int b = 0; b < MAX_BALL; b++)
        g_ball[b].alive = 0;
}

static void init_monsters(void)
{
    actors_reset();
    say("pe-doom: monsters imps=");
    say_dec((long long)g_cnt_imp);
    say(" soldiers=");
    say_dec((long long)g_cnt_soldier);
    say(" sergeants=");
    say_dec((long long)g_cnt_sergeant);
    say(" demons=");
    say_dec((long long)g_cnt_demon);
    say(" barons=");
    say_dec((long long)g_cnt_baron);
    say(" cacos=");
    say_dec((long long)g_cnt_caco);
    say(" losts=");
    say_dec((long long)g_cnt_lost);
    say("\r\n");
    say("pe-doom: pickups clips=");
    say_dec((long long)g_cnt_clip);
    say(" medikits=");
    say_dec((long long)g_cnt_medikit);
    say(" stimpacks=");
    say_dec((long long)g_cnt_stimpack);
    say(" armors=");
    say_dec((long long)g_cnt_armor);
    say(" shotguns=");
    say_dec((long long)g_cnt_shotgun);
    say(" shells=");
    say_dec((long long)g_cnt_shells);
    say(" chainguns=");
    say_dec((long long)g_cnt_chaingun);
    say("\r\n");
}

/* --- doors: two-sided leaves whose back sector is closed (height 0) ----- */
#define MAX_DOOR 64
#define DOOR_TOP 150.0f         /* renderer world height of the ceiling */
#define DOOR_PASS 56.0f         /* opening height where the player fits under */
#define DOOR_SPEED (DOOR_TOP / 0.8f)
#define DOOR_HOLD 6.0f         /* open hold delay (lot 11: room for a fight) */
enum { DOOR_CLOSED, DOOR_OPENING, DOOR_OPEN, DOOR_CLOSING };
static int g_line_door[MAX_LINE];       /* group index or -1 */
static int g_door_sect[MAX_DOOR];
static int g_door_tag[MAX_DOOR];
static int g_door_tex[MAX_DOOR];
static float g_door_h[MAX_DOOR];        /* opening height: 0 closed .. 150 open */
static int g_door_state[MAX_DOOR];
static float g_door_hold[MAX_DOOR];
static int g_ndoor;
static int g_door_sect_group[MAX_SECT];

static float point_seg_dist(float px, float py, unsigned i)
{
    unsigned a = line_v1(i), b = line_v2(i);
    float ax = (float)vx(a), ay = (float)vy(a);
    float sx = (float)(vx(b) - vx(a)), sy = (float)(vy(b) - vy(a));
    float l2 = sx * sx + sy * sy;
    if (l2 < 0.01f)
        return 1e30f;
    float t = ((px - ax) * sx + (py - ay) * sy) / l2;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float cx = ax + sx * t, cy = ay + sy * t;
    float dx = px - cx, dy = py - cy;
    return fsqrt_(dx * dx + dy * dy);
}

/* 1 when the player or a living imp stands in a door opening: a closing door
 * then waits instead of closing on top of them. */
static int door_occupied(int g)
{
    for (unsigned i = 0; i < nline && i < MAX_LINE; i++) {
        if (g_line_door[i] != g)
            continue;
        if (point_seg_dist(g_x, g_y, i) < 40.0f)
            return 1;
        for (int m = 0; m < g_nmon; m++)
            if (g_mon[m].alive &&
                point_seg_dist(g_mon[m].x, g_mon[m].y, i) < 32.0f)
                return 1;
    }
    return 0;
}

static void init_doors(HANDLE h, const struct wad_dir *dir, unsigned nlump,
                       int quiet)
{
    for (unsigned i = 0; i < MAX_LINE; i++)
        g_line_door[i] = -1;
    for (unsigned i = 0; i < MAX_SECT; i++)
        g_door_sect_group[i] = -1;
    g_ndoor = 0;
    for (unsigned i = 0; i < nline && i < MAX_LINE; i++) {
        if (line_back(i) == 0xFFFF)
            continue;
        unsigned back = side_sector(line_back(i));
        unsigned front = line_front(i);
        if (back >= nsect || front >= nside)
            continue;
        int fh = (int)rd16s(wad_sect + back * 26 + 2) -
                 (int)rd16s(wad_sect + back * 26);
        if (fh > 0)
            continue;                       /* not a closed door sector */
        const unsigned char *tt = side_tex(front, 0);
        if (tt[0] == '-' || tt[0] == 0) {
            tt = side_tex(front, 2);
            if (tt[0] == '-' || tt[0] == 0)
                tt = g_none_tex;
        }
        int g = g_door_sect_group[back];
        if (g < 0) {
            if (g_ndoor >= MAX_DOOR)
                continue;
            g = g_ndoor++;
            g_door_sect_group[back] = g;
            g_door_sect[g] = (int)back;
            g_door_tex[g] = tex_for_name(h, dir, nlump, tt);
            g_door_h[g] = 0.0f;
            g_door_state[g] = DOOR_CLOSED;
            g_door_hold[g] = 0.0f;
            int tg = (int)rd16(wad_line + i * 14 + 8);
            if (tg == 0)
                tg = (int)rd16(wad_sect + back * 26 + 24);
            g_door_tag[g] = tg;
            if (g_door_tex[g] < 0)
                g_door_tex[g] = 0;
        }
        g_line_door[i] = g;
    }
    if (quiet)
        return;
    say("pe-doom: doors n=");
    say_dec(g_ndoor);
    say("\r\n");
}

static void door_use(void)
{
    int best = -1;
    float bd = 1e30f;
    for (unsigned i = 0; i < nline && i < MAX_LINE; i++) {
        if (g_line_door[i] < 0)
            continue;
        unsigned a = line_v1(i), b = line_v2(i);
        float mx = ((float)vx(a) + (float)vx(b)) * 0.5f;
        float my = ((float)vy(a) + (float)vy(b)) * 0.5f;
        float dx = mx - g_x, dy = my - g_y;
        float d2 = dx * dx + dy * dy;
        if (d2 < bd) { bd = d2; best = (int)i; }
    }
    if (best < 0 || bd > 80.0f * 80.0f) {
        say("pe-doom: door none\r\n");
        return;
    }
    int g = g_line_door[best];
    if (g_door_state[g] == DOOR_OPEN) {         /* hold it open longer */
        g_door_hold[g] = DOOR_HOLD;
        return;
    }
    if (g_door_state[g] == DOOR_OPENING)
        return;
    /* closed, or closing: open again */
    g_door_state[g] = DOOR_OPENING;
    say("pe-doom: door open tag=");
    say_dec(g_door_tag[g]);
    say("\r\n");
    play_sound("DSDOROPN");
}

/* --- level exit: E1M1 exit switch -> next map (E1M2 ...) ---------------- */
static void hud_log(void);      /* defined with the HUD below */

static int line_exit_special(unsigned i)
{
    unsigned spc = rd16(wad_line + i * 14 + 6);
    return spc == 11 || spc == 52 || spc == 124;   /* S1 / W1 / W1 secret */
}

/* Load the ten lumps of map `mapi` into the global wad_* buffers. */
static int load_map_lumps(unsigned mapi)
{
    unsigned after = mapi + 1;
    if (load_lump(g_wad_h, g_dir, g_nlump, after, "THINGS", wad_thing,
                  sizeof wad_thing, 0, 0) != 0)
        return -1;
    if (load_lump(g_wad_h, g_dir, g_nlump, after, "LINEDEFS", wad_line,
                  sizeof wad_line, 0, 0) != 0)
        return -1;
    if (load_lump(g_wad_h, g_dir, g_nlump, after, "SIDEDEFS", wad_side,
                  sizeof wad_side, 0, 0) != 0)
        return -1;
    if (load_lump(g_wad_h, g_dir, g_nlump, after, "VERTEXES", wad_vert,
                  sizeof wad_vert, 0, 0) != 0)
        return -1;
    if (load_lump(g_wad_h, g_dir, g_nlump, after, "SECTORS", wad_sect,
                  sizeof wad_sect, 0, 0) != 0)
        return -1;
    g_map_idx = mapi;
    for (int k = 0; k < 8; k++)
        g_map_name[k] = g_dir[mapi].name[k];
    g_map_name[8] = '\0';
    nthing = nline = nside = nvert = nsect = 0;
    for (unsigned i = after; i < g_nlump && i < after + 8; i++) {
        if (g_dir[i].name[0] == 'T' && g_dir[i].name[1] == 'H')
            nthing = g_dir[i].size / 10;
        if (g_dir[i].name[0] == 'L' && g_dir[i].name[1] == 'I')
            nline = g_dir[i].size / 14;
        if (g_dir[i].name[0] == 'S' && g_dir[i].name[1] == 'I')
            nside = g_dir[i].size / 30;
        if (g_dir[i].name[0] == 'V' && g_dir[i].name[1] == 'E')
            nvert = g_dir[i].size / 4;
        if (g_dir[i].name[0] == 'S' && g_dir[i].name[1] == 'E')
            nsect = g_dir[i].size / 26;
    }
    if (nvert == 0 || nline == 0 || nside == 0 || nsect == 0 || nthing == 0)
        return -1;
    return 0;
}

/* Load a whole level by name (E1M2, ...): geometry, textures, flats, doors,
 * actors and the player start. Returns 0 on success. */
static int load_level(const char *name)
{
    unsigned mapi = g_nlump;
    for (unsigned i = 0; i < g_nlump; i++) {
        if (nm8_eq(g_dir[i].name, name) && g_dir[i].size == 0) {
            mapi = i;
            break;
        }
    }
    if (mapi == g_nlump)
        return -1;
    if (load_map_lumps(mapi) != 0)
        return -2;
    build_textures(g_wad_h, g_dir, g_nlump, 1);
    build_flats(g_wad_h, g_dir, g_nlump, 1);
    init_doors(g_wad_h, g_dir, g_nlump, 1);
    actors_reset();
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
    g_imp_log_t = 0.0f;
    g_block_log_t = 0.0f;
    return 0;
}

static void say_map_name(const char *s)
{
    char b[9];
    int k = 0;
    for (; k < 8 && s[k]; k++)
        b[k] = s[k];
    b[k] = '\0';
    say(b);
}

/* The exit switch was used (or a walk-over exit line crossed): move to the
 * next map of the episode (E1M1 -> E1M2 -> ...), keeping health, armor,
 * ammo, shells, shotgun and score. */
static void trigger_exit(void)
{
    char next[9];
    int ok = 0;
    for (int k = 0; k < 8; k++)
        next[k] = g_map_name[k];
    next[8] = '\0';
    if (next[0] == 'E' && next[1] == '1' && next[2] == 'M' &&
        next[3] >= '1' && next[3] <= '7') {
        next[3] = (char)(next[3] + 1);
        for (unsigned i = 0; i < g_nlump; i++)
            if (nm8_eq(g_dir[i].name, next) && g_dir[i].size == 0) {
                ok = 1;
                break;
            }
    }
    say("pe-doom: exit ");
    say_map_name(g_map_name);
    if (!ok) {
        say(" -> none\r\n");
        return;
    }
    say(" -> ");
    say_map_name(next);
    say("\r\n");
    if (load_level(next) != 0) {
        say("pe-doom: exit failed -> none\r\n");
        return;
    }
    say("pe-doom: level ");
    say_map_name(g_map_name);
    say(" verts=");
    say_dec((long long)nvert);
    say(" lines=");
    say_dec((long long)nline);
    say(" sectors=");
    say_dec((long long)nsect);
    say(" start=");
    say_dec(g_start_x);
    say(",");
    say_dec(g_start_y);
    say(",");
    say_dec(g_start_a);
    say("\r\n");
    say("pe-doom: level ");
    say_map_name(g_map_name);
    say(" textures real=");
    say_dec((long long)g_stat_real);
    say(" fallback=");
    say_dec((long long)g_stat_fallback);
    say("\r\n");
    say("pe-doom: level ");
    say_map_name(g_map_name);
    say(" flats real=");
    say_dec((long long)g_flat_real);
    say(" fallback=");
    say_dec((long long)g_flat_fallback);
    say("\r\n");
    say("pe-doom: level ");
    say_map_name(g_map_name);
    say(" ready imps=");
    say_dec((long long)g_cnt_imp);
    say(" clips=");
    say_dec((long long)g_cnt_clip);
    say(" doors=");
    say_dec((long long)g_ndoor);
    say(" soldiers=");
    say_dec((long long)g_cnt_soldier);
    say(" sergeants=");
    say_dec((long long)g_cnt_sergeant);
    say(" demons=");
    say_dec((long long)g_cnt_demon);
    say(" barons=");
    say_dec((long long)g_cnt_baron);
    say(" cacos=");
    say_dec((long long)g_cnt_caco);
    say(" losts=");
    say_dec((long long)g_cnt_lost);
    say("\r\n");
    if (g_hwnd) {
        char title[24];
        int n = 0;
        const char *pre = "DOOM - ";
        for (int k = 0; pre[k]; k++)
            title[n++] = pre[k];
        for (int k = 0; k < 8 && g_map_name[k]; k++)
            title[n++] = g_map_name[k];
        title[n] = '\0';
        SetWindowTextA(g_hwnd, title);
    }
    hud_log();
}

/* Space near an exit linedef (special 11/52/124 within 80 units). */
static int exit_use(void)
{
    for (unsigned i = 0; i < nline && i < MAX_LINE; i++) {
        if (!line_exit_special(i))
            continue;
        unsigned a = line_v1(i), b = line_v2(i);
        float mx = ((float)vx(a) + (float)vx(b)) * 0.5f;
        float my = ((float)vy(a) + (float)vy(b)) * 0.5f;
        float dx = mx - g_x, dy = my - g_y;
        if (dx * dx + dy * dy <= 80.0f * 80.0f) {
            trigger_exit();
            return 1;
        }
    }
    return 0;
}

/* Walk-over exits (special 52 / 124): crossing within 24 units triggers. */
static int exit_walk(void)
{
    for (unsigned i = 0; i < nline && i < MAX_LINE; i++) {
        unsigned spc = rd16(wad_line + i * 14 + 6);
        if (spc != 52 && spc != 124)
            continue;
        if (point_seg_dist(g_x, g_y, i) <= 24.0f) {
            trigger_exit();
            return 1;
        }
    }
    return 0;
}

/* A line blocks rays and movement when it is one-sided, or a door leaf whose
 * opening is below the player height (DOOR_PASS). */
static int wall_blocks(unsigned i)
{
    if (line_back(i) == 0xFFFF)
        return 1;
    if (i < MAX_LINE) {
        int g = g_line_door[i];
        if (g >= 0 && g_door_h[g] < DOOR_PASS)
            return 1;
    }
    return 0;
}

static int blocked_at(float px, float py, float rad)
{
    for (unsigned i = 0; i < nline; i++) {
        if (!wall_blocks(i))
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

static int blocked(float px, float py)
{
    return blocked_at(px, py, 16.0f);
}

/* 1 when the segment a->b meets no blocking wall or closed door leaf. */
static int clear_line(float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay;
    float dist = fsqrt_(dx * dx + dy * dy);
    if (dist < 1.0f)
        return 1;
    dx /= dist;
    dy /= dist;
    for (unsigned i = 0; i < nline; i++) {
        if (!wall_blocks(i))
            continue;
        unsigned a = line_v1(i), b = line_v2(i);
        float sx = (float)(vx(b) - vx(a)), sy = (float)(vy(b) - vy(a));
        float den = dx * sy - dy * sx;
        if (den > -0.00001f && den < 0.00001f)
            continue;
        float qx = (float)vx(a) - ax, qy = (float)vy(a) - ay;
        float t = (qx * sy - qy * sx) / den;
        if (t <= 0.5f || t >= dist - 2.0f)
            continue;
        float u = (qx * dy - qy * dx) / den;
        if (u < 0.0f || u > 1.0f)
            continue;
        return 0;
    }
    return 1;
}

static void score_changed(void)
{
    if (g_score > g_hi)
        g_hi = g_score;
    say("pe-doom: score ");
    say_dec(g_score);
    say(" hi ");
    say_dec(g_hi);
    say("\r\n");
}

/* Apply `dmg` to monster `best`; a corpse is left when its hp reach 0. */
static void imp_damage(int best, int dmg)
{
    if (best < 0)
        return;
    const char *nm = mon_name(g_mon[best].kind);
    g_mon[best].hp -= dmg;
    if (g_mon[best].hp <= 0) {
        g_mon[best].hp = 0;
        g_mon[best].alive = 0;
        g_mon[best].corpse = 1;
        g_score += 100;
        say("pe-doom: kill ");
        say(nm);
        say(" score=");
        say_dec(g_score);
        say("\r\n");
        say("pe-doom: corpse x=");
        say_dec(iround(g_mon[best].x));
        say(" y=");
        say_dec(iround(g_mon[best].y));
        say("\r\n");
        score_changed();
        play_sound(mon_death_sound(g_mon[best].kind));
    } else {
        say("pe-doom: hit ");
        say(nm);
        say(" hp=");
        say_dec(g_mon[best].hp);
        say("\r\n");
    }
}

/* Gunshot noise: every living monster within 600 units hears it and starts
 * chasing the player even without a line of sight (it walks through open
 * doors and across sectors). Each monster is announced once. */
static void noise_alert(void)
{
    /* The scripted test modes of lots 7/9/10 keep monsters at their posts
     * until they see the player, so their timing stays deterministic. */
    if (g_test_noalert)
        return;
    for (int i = 0; i < g_nmon; i++) {
        struct mon *m = &g_mon[i];
        if (!m->alive || m->alerted)
            continue;
        float dx = g_x - m->x, dy = g_y - m->y;
        float d2 = dx * dx + dy * dy;
        if (d2 > 600.0f * 600.0f)
            continue;
        m->alerted = 1;
        say("pe-doom: alert ");
        say(mon_name(m->kind));
        say(" x=");
        say_dec(iround(m->x));
        say(" y=");
        say_dec(iround(m->y));
        say(" d=");
        say_dec((long long)(fsqrt_(d2) + 0.5f));
        say("\r\n");
    }
}

/* Hitscan along the view direction: nearest alive imp in a 6 degree cone. */
static void player_fire(void)
{
    float dirx = fcos(g_angle), diry = fsin(g_angle);
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < g_nmon; i++) {
        if (!g_mon[i].alive)
            continue;
        float dx = g_mon[i].x - g_x, dy = g_mon[i].y - g_y;
        float dist = fsqrt_(dx * dx + dy * dy);
        if (dist < 8.0f || dist > 900.0f)
            continue;
        float dot = (dx * dirx + dy * diry) / dist;
        if (dot < 0.9945f)          /* cos(6 degrees) */
            continue;
        if (!clear_line(g_x, g_y, g_mon[i].x, g_mon[i].y))
            continue;
        if (dist < bd) { bd = dist; best = i; }
    }
    play_sound("DSPISTOL");
    noise_alert();
    imp_damage(best, 25);
}

/* One shotgun pellet: nearest alive imp along the ray (lateral tolerance
 * 14 units, range 8..600, no wall in between). */
static int pellet_hit(float dx, float dy)
{
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < g_nmon; i++) {
        if (!g_mon[i].alive)
            continue;
        float rx = g_mon[i].x - g_x, ry = g_mon[i].y - g_y;
        float depth = rx * dx + ry * dy;
        if (depth < 8.0f || depth > 600.0f)
            continue;
        float lat = rx * dy - ry * dx;
        if (lat < 0)
            lat = -lat;
        if (lat > 14.0f)
            continue;
        float dist = fsqrt_(rx * rx + ry * ry);
        if (dist < bd && clear_line(g_x, g_y, g_mon[i].x, g_mon[i].y)) {
            bd = dist;
            best = i;
        }
    }
    return best;
}

/* A shotgun shot: 7 pellets in a +-10 degree fan, 8 damage each. */
static void shotgun_fire(void)
{
    static const int offs[7] = { -10, -7, -3, 0, 3, 7, 10 };
    play_sound("DSSHOTGN");
    noise_alert();
    for (int k = 0; k < 7; k++) {
        float a = g_angle + (float)offs[k] * (PI / 180.0f);
        int hit = pellet_hit(fcos(a), fsin(a));
        imp_damage(hit, 8);
    }
}

/* One bullet of a ray fired at angle `a`: nearest living monster within
 * `tol` units of the ray, range 8..range, no blocking wall in between. */
static int ray_hit(float a, float tol, float range)
{
    float dx = fcos(a), dy = fsin(a);
    int best = -1;
    float bd = 1e30f;
    for (int i = 0; i < g_nmon; i++) {
        if (!g_mon[i].alive)
            continue;
        float rx = g_mon[i].x - g_x, ry = g_mon[i].y - g_y;
        float depth = rx * dx + ry * dy;
        if (depth < 8.0f || depth > range)
            continue;
        float lat = rx * dy - ry * dx;
        if (lat < 0)
            lat = -lat;
        if (lat > tol)
            continue;
        float dist = fsqrt_(rx * rx + ry * ry);
        if (dist < bd && clear_line(g_x, g_y, g_mon[i].x, g_mon[i].y)) {
            bd = dist;
            best = i;
        }
    }
    return best;
}

/* Chaingun: one 12-damage bullet per 0.11 s while the button is held, with
 * a rotating dispersion of +-12 degrees (the pistol and the shotgun fire
 * once per click: different cadence and different spread). */
static void chaingun_fire(void)
{
    static const int offs[8] = { 0, 9, -7, 4, -11, 2, 12, -5 };
    int off = offs[g_cg_idx & 7];
    g_cg_idx++;
    g_ammo--;
    if (g_test_ammo && g_ammo == 0)
        g_ammo = 50;
    say("pe-doom: fire chaingun ammo=");
    say_dec(g_ammo);
    say(" spread=");
    say_dec(off);
    say("\r\n");
    hud_log();
    play_sound("DSSAWFUL");
    noise_alert();
    int hit = ray_hit(g_angle + (float)off * (PI / 180.0f), 10.0f, 700.0f);
    imp_damage(hit, 12);
}

/* One ray/segment hit used by the column renderer: nearest line that is
 * either one-sided or a door leaf with a visible slice (0 < h < DOOR_TOP).
 * Returns the distance to that line (0 with *line_out = -1 if none). */
static float cast_hit(float ox, float oy, float dx, float dy,
                      int *line_out, float *u_out, float *len_out)
{
    float best = 1e30f;
    float bu = 0, blen = 1;
    int hit = -1;
    for (unsigned i = 0; i < nline; i++) {
        if (line_back(i) != 0xFFFF) {
            int g = (i < MAX_LINE) ? g_line_door[i] : -1;
            if (g < 0 || g_door_h[g] >= DOOR_TOP)
                continue;
        }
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
        bu = u;
        blen = fsqrt_(sx * sx + sy * sy);
        hit = (int)i;
    }
    *line_out = hit;
    *u_out = bu;
    *len_out = blen;
    if (hit < 0)
        return 0;
    return best;
}

/* A door leaf that is partly open: the ray sees the room behind it through
 * the gap below the leaf, then the top-anchored leaf slice is drawn over. */
struct dslice { float t, perp, wu, h; int tex, fsect; };

/* 16x24 imp sprite: B body, C light body, E eyes, W mouth, . transparent. */
static const char *g_imp_sprite[24] = {
    "......BBBB......",
    "....BBBBBBBB....",
    "...BBBBBBBBBB...",
    "...BBEBBBBEBB...",
    "...BBEBBBBEBB...",
    "...BBBBBBBBBB...",
    "....BBWWWWBB....",
    ".....BWWWWB.....",
    "......BBBB......",
    "...CCBBBBBBCC...",
    "..CCBBBBBBBBCC..",
    "..CBBBBBBBBBBC..",
    "...BBBBBBBBBB...",
    "....BBBBBBBB....",
    "....BB....BB....",
    "....BB....BB....",
    "....BB....BB....",
    "....BB....BB....",
    "....BB....BB....",
    "...BBB....BBB...",
    "..BBBB....BBBB..",
    "..BBB......BBB..",
    "................",
    "................",
};

/* Lot 10 (0.1.801): soldier (16x20, olive helmet, khaki uniform, gun) and
 * sergeant (16x24, dark steel armour, red visor and chest stripe). */
static const char *g_soldier_sprite[20] = {
    "......HHHH......",
    "....HHHHHHHH....",
    "...HHHHHHHHHH...",
    "...HHFFFFFFHH...",
    "...HFFEFFEFFH...",
    "...HFFFFFFFFH...",
    "....HFFFFFFH....",
    "...UUUUUUUUUU...",
    "..UUUUUUUUUUUU..",
    "..UUUUGGGGGUUU..",
    "..UUUUGGGGGUUU..",
    "..UUUUGGGGGUUU..",
    "...UUUUGGGGUU...",
    "...UUUUUUUUUU...",
    "....UUU..UUU....",
    "....UUU..UUU....",
    "....UUU..UUU....",
    "....UUU..UUU....",
    "...BBBB..BBBB...",
    "...BBBB..BBBB...",
};
static const char *g_sergeant_sprite[24] = {
    "....RRRRRRRR....",
    "...RRRRRRRRRR...",
    "..KKKKKKKKKKKK..",
    "..KKKKKKKKKKKK..",
    "..KKDDDDDDDDKK..",
    "..KKKRRRRRRKKK..",
    "..KKKRRRRRRKKK..",
    "..KKKKKKKKKKKK..",
    "...KKKDDDDKKK...",
    "..KKKKKKKKKKKK..",
    ".KKKKKKKKKKKKKK.",
    ".KKDDKKKKKKDDKK.",
    ".KKDDKKRRKKDDKK.",
    ".KKDDKKRRKKDDKK.",
    ".KKDDKKKKKKDDKK.",
    ".KKKKKKKKKKKKKK.",
    "..KKKKKKKKKKKK..",
    "..KKKK....KKKK..",
    "..KKKK....KKKK..",
    "..KKKK....KKKK..",
    "..KKKK....KKKK..",
    "..KKKK....KKKK..",
    ".DDDDD....DDDDD.",
    ".DDDDD....DDDDD.",
};

/* Lot 11: demon (16x20, brown beast with a wide mouth), cacodemon
 * (16x20, blue floating body with one big eye), lost soul (16x18, flaming
 * skull) and baron (16x24, horned green/tan brute). */
static const char *g_demon_sprite[20] = {
    "................",
    "..BB........BB..",
    ".BBBB......BBBB.",
    ".BBBBBBBBBBBBBB.",
    "..BBEBBBBBBEBB..",
    "..BBEBBBBBBEBB..",
    "..BBBBBBBBBBBB..",
    "..BBWWWWWWWWBB..",
    "...BWWBWWBWWB...",
    "..CCBBBBBBBBCC..",
    ".CCBBBBBBBBBBCC.",
    ".CBBBBBBBBBBBBC.",
    "..BBBBBBBBBBBB..",
    "...BBBBBBBBBB...",
    "...BB......BB...",
    "...BB......BB...",
    "...BB......BB...",
    "..BBB......BBB..",
    "..BBB......BBB..",
    "................",
};
static const char *g_caco_sprite[20] = {
    "....BBBBBBBB....",
    "..BBCCCCCCCCBB..",
    ".BCCCCCCCCCCCCB.",
    ".BCCCCCCCCCCCCB.",
    "BCCCCCEEEECCCCCB",
    "BCCCCEEWWWWCCCCB",
    "BCCCCEEWWWCCCCCB",
    "BCCCCCEEWWCCCCCB",
    "BCCCCCCEEEECCCCB",
    "BCCCCCCCCCCCCCCB",
    ".BCCCCCCCCCCCCB.",
    "..BBCCCCCCCCBB..",
    "...BBBBBBBBBB...",
    "..BB..BBBB..BB..",
    ".BB...BBBB...BB.",
    "......BBBB......",
    ".....BBBBBB.....",
    "......B..B......",
    "................",
    "................",
};
static const char *g_lost_sprite[18] = {
    "..C...CC...C....",
    "..CC.CCCC.CC....",
    "...CCCCCCCC.....",
    "..CCBBBBBBCC....",
    "..CBEEBBEEBC....",
    "..CBBBBBBBBC....",
    "..CBWWWWWWBC....",
    "...CBBBBBBC.....",
    "....CBBBBC......",
    "....CCBBCC......",
    "...CCCCCCCC.....",
    "..CCBBBBBBCC....",
    "..CBBBBBBBBC....",
    "...CBBBBBBC.....",
    "....CBBBBC......",
    ".....CBBBC......",
    "......CCC.......",
    "................",
};
static const char *g_baron_sprite[24] = {
    "..HH........HH..",
    ".HHH........HHH.",
    "..HHBBBBBBBBHH..",
    "..BBBBBBBBBBBB..",
    "..BBEEBBBBEEBB..",
    "..BBEEBBBBEEBB..",
    "..BBBBBBBBBBBB..",
    "..BBWWWWWWWWBB..",
    "...BBWWWWWWBB...",
    "....BBBBBBBB....",
    "..CCBBBBBBBBCC..",
    ".CCBBBBBBBBBBCC.",
    ".CBBBBBBBBBBBBC.",
    ".CBBBBBBBBBBBBC.",
    "..BBBBBBBBBBBB..",
    "...BBBBBBBBBB...",
    "...BB......BB...",
    "...BB......BB...",
    "...BB......BB...",
    "...BB......BB...",
    "..BBB......BBB..",
    "..BBB......BBB..",
    "................",
    "................",
};

static const char *const *mon_sprite(int kind, int *rows)
{
    if (kind == MON_SOLDIER) { *rows = 20; return g_soldier_sprite; }
    if (kind == MON_SERGEANT) { *rows = 24; return g_sergeant_sprite; }
    if (kind == MON_DEMON) { *rows = 20; return g_demon_sprite; }
    if (kind == MON_CACO) { *rows = 20; return g_caco_sprite; }
    if (kind == MON_LOST) { *rows = 18; return g_lost_sprite; }
    if (kind == MON_BARON) { *rows = 24; return g_baron_sprite; }
    *rows = 24;
    return g_imp_sprite;
}

static unsigned long mon_colour(int kind, char c)
{
    if (kind == MON_DEMON) {
        if (c == 'B') return 0x9A3A36ul;
        if (c == 'C') return 0xD07068ul;
        if (c == 'E') return 0xFFE040ul;
        if (c == 'W') return 0xF0E8D0ul;
        return 0x2A0C0Cul;
    }
    if (kind == MON_CACO) {
        if (c == 'B') return 0x5030A0ul;
        if (c == 'C') return 0x4060D0ul;
        if (c == 'E') return 0x20E040ul;
        if (c == 'W') return 0xFFFFFFul;
        return 0x10102Aul;
    }
    if (kind == MON_LOST) {
        if (c == 'B') return 0xE8E0C8ul;
        if (c == 'C') return 0xFF8020ul;
        if (c == 'E') return 0xFF2010ul;
        if (c == 'W') return 0x202020ul;
        return 0x100808ul;
    }
    if (kind == MON_BARON) {
        if (c == 'B') return 0xC08050ul;
        if (c == 'C') return 0x4A8A3Aul;
        if (c == 'H') return 0xD8D0B0ul;
        if (c == 'E') return 0xFF3010ul;
        if (c == 'W') return 0xF0F0E0ul;
        return 0x1A140Cul;
    }
    if (kind == MON_SOLDIER) {
        if (c == 'H') return 0x4A6A30ul;
        if (c == 'F') return 0xD8A070ul;
        if (c == 'E') return 0x101010ul;
        if (c == 'U') return 0x94703Aul;
        if (c == 'G') return 0x282828ul;
        if (c == 'B') return 0x2A1E14ul;
        return 0x0E0A06ul;
    }
    if (kind == MON_SERGEANT) {
        if (c == 'R') return 0xD02020ul;
        if (c == 'K') return 0x363A44ul;
        if (c == 'D') return 0x181A20ul;
        return 0x0A0A0Eul;
    }
    if (c == 'B') return 0x8A4A26ul;
    if (c == 'C') return 0xC47A3Cul;
    if (c == 'E') return 0xFFE040ul;
    return 0x1A0C0Cul;
}

static float g_zbuf[FB_W];        /* full occluder distance per screen column */
static float g_doort[FB_W];       /* nearest partly open door leaf t per column */
static int g_doory[FB_W];         /* leaf bottom screen row per column, -1 none */
struct sprite_draw { float depth, cx; int kind, idx; };

/* 1 when a sprite pixel at (x, y) on a sprite at `depth` is hidden by the
 * nearest partly open door leaf (the gap below the leaf stays transparent). */
static int door_hides(int x, int y, float depth)
{
    return depth >= g_doort[x] && y <= g_doory[x];
}

/* Pickup sprites (ASCII, one char per pixel, '.' transparent). */
/* 10x8 ammo clip pickup: G dark box, Y bullets, W highlight */
static const char *g_clip_sprite[8] = {
    "..GGGGGG..",
    ".GGGGGGGG.",
    "GYYYYYYYYG",
    "GYWYYYYYWG",
    "GYWYYYYYWG",
    "GYYYYYYYYG",
    ".GGGGGGGG.",
    "..GGGGGG..",
};
/* 10x8 shells: R red hulls, W brass tips */
static const char *g_shells_sprite[8] = {
    "..RRRRRR..",
    ".RRRRRRRR.",
    "RWRWRWRWRR",
    "RWRWRWRWRR",
    "RWRWRWRWRR",
    "RRRRRRRRRR",
    ".RRRRRRRR.",
    "..RRRRRR..",
};
/* 12x8 medikit: W white box, R red cross */
static const char *g_medikit_sprite[8] = {
    ".WWWWWWWWWW.",
    "WWWWWRRWWWWW",
    "WWWWWRRWWWWW",
    "WWRRRRRRRRWW",
    "WWRRRRRRRRWW",
    "WWWWWRRWWWWW",
    "WWWWWRRWWWWW",
    ".WWWWWWWWWW.",
};
/* 8x6 stimpack: W white, B blue */
static const char *g_stimpack_sprite[6] = {
    ".WWWWWW.",
    "WWWBBWWW",
    "WWBBBBWW",
    "WWWBBWWW",
    "WWWBBWWW",
    ".WWWWWW.",
};
/* 10x10 green armor vest: N green, D dark green */
static const char *g_armor_sprite[10] = {
    "...NNNN...",
    "..NNNNNN..",
    ".NNNNNNNN.",
    "NNNDNNNDNN",
    "NNNDNNNDNN",
    "NNNNNNNNNN",
    "NNNDDDDNNN",
    "NNNNDDNNNN",
    ".NNNNNNNN.",
    "..NN..NN..",
};
/* 8x8 armor bonus shield: N green, D dark green */
static const char *g_armorbonus_sprite[8] = {
    ".NNNNNN.",
    "NNNNNNNN",
    "NNNDDNNN",
    "NNNDDNNN",
    ".NNDDNN.",
    "..NNNN..",
    "...NN...",
    "........",
};
/* 16x6 shotgun: b brown stock, S grey barrel, K dark */
static const char *g_shotgun_sprite[6] = {
    "................",
    "...bbbbbbbbb....",
    "..bSSSSSSSSbbb..",
    ".bSbbbbbbSSSbb..",
    "..bb......bb....",
    "................",
};

static unsigned long pickup_colour(char c)
{
    if (c == 'W') return 0xF0F0F0ul;
    if (c == 'G') return 0x404040ul;
    if (c == 'Y') return 0xD8C040ul;
    if (c == 'R') return 0xC02020ul;
    if (c == 'B') return 0x3050C0ul;
    if (c == 'N') return 0x30A040ul;
    if (c == 'D') return 0x186020ul;
    if (c == 'S') return 0x909090ul;
    if (c == 'b') return 0x8A5A2Aul;
    if (c == 'K') return 0x101010ul;
    return 0x808080ul;
}

static void pickup_pattern(int kind, const char *const **rows, int *w, int *h)
{
    switch (kind) {
    case PICK_SHELLS:
    case PICK_SHELLBOX:
        *rows = g_shells_sprite; *w = 10; *h = 8; break;
    case PICK_MEDIKIT:
        *rows = g_medikit_sprite; *w = 12; *h = 8; break;
    case PICK_STIMPACK:
        *rows = g_stimpack_sprite; *w = 8; *h = 6; break;
    case PICK_GREENARMOR:
        *rows = g_armor_sprite; *w = 10; *h = 10; break;
    case PICK_ARMORBONUS:
        *rows = g_armorbonus_sprite; *w = 8; *h = 8; break;
    case PICK_SHOTGUN:
        *rows = g_shotgun_sprite; *w = 16; *h = 6; break;
    case PICK_CHAINGUN:
        *rows = g_clip_sprite; *w = 10; *h = 8; break;
    default:
        *rows = g_clip_sprite; *w = 10; *h = 8; break;
    }
}

static void draw_sprites(float dirx, float diry, float planex, float planey)
{
    static struct sprite_draw sp[MAX_MON + MAX_BALL + MAX_PICK];
    int n = 0;
    const float fov = 0.66f;
    for (int i = 0; i < g_nmon; i++) {
        int kind;
        if (g_mon[i].alive)
            kind = 0;
        else if (g_mon[i].corpse)
            kind = 2;
        else
            continue;
        float rx = g_mon[i].x - g_x, ry = g_mon[i].y - g_y;
        float depth = rx * dirx + ry * diry;
        if (depth < 8.0f)
            continue;
        float lat = rx * planex + ry * planey;
        float cx = (float)FB_W * 0.5f +
                   (lat / (depth * fov)) * ((float)FB_W * 0.5f);
        if (cx < -80.0f || cx > (float)FB_W + 80.0f)
            continue;
        sp[n].depth = depth;
        sp[n].cx = cx;
        sp[n].kind = kind;
        sp[n].idx = i;
        n++;
    }
    for (int i = 0; i < g_npick; i++) {
        if (g_pick[i].got)
            continue;
        float rx = g_pick[i].x - g_x, ry = g_pick[i].y - g_y;
        float depth = rx * dirx + ry * diry;
        if (depth < 8.0f)
            continue;
        float lat = rx * planex + ry * planey;
        float cx = (float)FB_W * 0.5f +
                   (lat / (depth * fov)) * ((float)FB_W * 0.5f);
        if (cx < -30.0f || cx > (float)FB_W + 30.0f)
            continue;
        sp[n].depth = depth;
        sp[n].cx = cx;
        sp[n].kind = 3;
        sp[n].idx = i;
        n++;
    }
    for (int i = 0; i < MAX_BALL; i++) {
        if (!g_ball[i].alive)
            continue;
        float rx = g_ball[i].x - g_x, ry = g_ball[i].y - g_y;
        float depth = rx * dirx + ry * diry;
        if (depth < 6.0f)
            continue;
        float lat = rx * planex + ry * planey;
        float cx = (float)FB_W * 0.5f +
                   (lat / (depth * fov)) * ((float)FB_W * 0.5f);
        if (cx < -20.0f || cx > (float)FB_W + 20.0f)
            continue;
        sp[n].depth = depth;
        sp[n].cx = cx;
        sp[n].kind = 1;
        sp[n].idx = i;
        n++;
    }
    for (int i = 1; i < n; i++) {           /* far to near */
        struct sprite_draw key = sp[i];
        int j = i - 1;
        while (j >= 0 && sp[j].depth < key.depth) { sp[j + 1] = sp[j]; j--; }
        sp[j + 1] = key;
    }
    for (int s = 0; s < n; s++) {
        float depth = sp[s].depth, cx = sp[s].cx;
        if (sp[s].kind == 1) {
            /* projectile: imp fireball (big orange), soldier bullet and
             * sergeant pellet (small yellow tracers) */
            struct fball *pb = &g_ball[sp[s].idx];
            float wr = pb->kind == BALL_IMP ? 7.5f
                     : pb->kind == BALL_BARON ? 9.0f
                     : pb->kind == BALL_CACO ? 8.0f
                     : pb->kind == BALL_BULLET ? 4.5f : 3.5f;
            float rpx = wr * 320.0f / depth;
            if (rpx < 1.2f) rpx = 1.2f;
            if (rpx > 40.0f) rpx = 40.0f;
            unsigned long c_in, c_out;
            if (pb->kind == BALL_IMP) {
                c_in = 0xFFE080ul; c_out = 0xE07010ul;
            } else if (pb->kind == BALL_BARON) {
                c_in = 0xB0FF90ul; c_out = 0x30A020ul;
            } else if (pb->kind == BALL_CACO) {
                c_in = 0xA0D0FFul; c_out = 0x3040D0ul;
            } else if (pb->kind == BALL_BULLET) {
                c_in = 0xFFFFB0ul; c_out = 0xFFF030ul;
            } else {
                c_in = 0xFFFF90ul; c_out = 0xD8C030ul;
            }
            float cy = (float)(FB_H / 2);
            int sh = 256 - (int)(depth * 0.10f);
            if (sh < 140) sh = 140;
            int x0 = (int)(cx - rpx), x1 = (int)(cx + rpx);
            int y0 = (int)(cy - rpx), y1 = (int)(cy + rpx);
            for (int y = y0; y <= y1; y++) {
                if (y < 0 || y >= FB_H)
                    continue;
                for (int x = x0; x <= x1; x++) {
                    if (x < 0 || x >= FB_W)
                        continue;
                    float ddx = (float)x - cx, ddy = (float)y - cy;
                    float r2 = ddx * ddx + ddy * ddy;
                    if (r2 > rpx * rpx)
                        continue;
                    if (depth >= g_zbuf[x] || door_hides(x, y, depth))
                        continue;
                    unsigned long c = (r2 < rpx * rpx * 0.35f) ? c_in : c_out;
                    g_fb[y * FB_W + x] = shade_rgb(c, sh);
                }
            }
            continue;
        }
        if (sp[s].kind == 3) {
            /* pickup on the floor: ammo clip, shells, medikit, stimpack,
             * armor, armor bonus or shotgun (pattern depends on its kind) */
            const char *const *rows;
            int cols, nrows;
            pickup_pattern(g_pick[sp[s].idx].kind, &rows, &cols, &nrows);
            float hpx = (float)nrows * 1.5f * 320.0f / depth;
            float wpx = (float)cols * 1.6f * 320.0f / depth;
            if (wpx < 2.0f) wpx = 2.0f;
            int sh = 256 - (int)(depth * 0.10f);
            if (sh < 120) sh = 120;
            if (sh > 256) sh = 256;
            float floorY = (float)(FB_H / 2) + 75.0f * 320.0f / depth;
            float topY = floorY - hpx;
            int x0 = (int)(cx - wpx * 0.5f), x1 = (int)(cx + wpx * 0.5f);
            int ya = (int)topY, yb = (int)floorY;
            if (x0 < 0) x0 = 0;
            if (x1 > FB_W - 1) x1 = FB_W - 1;
            if (ya < 0) ya = 0;
            if (yb > FB_H - 1) yb = FB_H - 1;
            for (int x = x0; x <= x1; x++) {
                if (depth >= g_zbuf[x])
                    continue;
                int u = (int)(((float)x - (cx - wpx * 0.5f)) * (float)cols / wpx);
                if (u < 0 || u >= cols)
                    continue;
                for (int y = ya; y <= yb; y++) {
                    if (door_hides(x, y, depth))
                        continue;
                    int v = (int)(((float)y - topY) * (float)nrows / hpx);
                    if (v < 0 || v >= nrows)
                        continue;
                    char c = rows[v][u];
                    if (c == '.' || c == 0)
                        continue;
                    g_fb[y * FB_W + x] = shade_rgb(pickup_colour(c), sh);
                }
            }
            continue;
        }
        int mk = g_mon[sp[s].idx].kind;
        int rowsn = 24;
        const char *const *rows = mon_sprite(mk, &rowsn);
        if (sp[s].kind == 2) {
            /* corpse: the monster's own sprite squashed flat and darkened */
            float hpx = 14.0f * 320.0f / depth;
            float wpx = 26.0f * 320.0f / depth;
            if (wpx < 3.0f) wpx = 3.0f;
            int sh = 150 - (int)(depth * 0.12f);
            if (sh < 70) sh = 70;
            if (sh > 150) sh = 150;
            float floorY = (float)(FB_H / 2) + 75.0f * 320.0f / depth;
            float topY = floorY - hpx;
            int x0 = (int)(cx - wpx * 0.5f), x1 = (int)(cx + wpx * 0.5f);
            int ya = (int)topY, yb = (int)floorY;
            if (x0 < 0) x0 = 0;
            if (x1 > FB_W - 1) x1 = FB_W - 1;
            if (ya < 0) ya = 0;
            if (yb > FB_H - 1) yb = FB_H - 1;
            for (int x = x0; x <= x1; x++) {
                if (depth >= g_zbuf[x])
                    continue;
                int u = (int)(((float)x - (cx - wpx * 0.5f)) * 16.0f / wpx);
                if (u < 0 || u > 15)
                    continue;
                for (int y = ya; y <= yb; y++) {
                    if (door_hides(x, y, depth))
                        continue;
                    int v = (int)(((float)y - topY) * (float)rowsn / hpx);
                    if (v < 0 || v >= rowsn)
                        continue;
                    char c = rows[v][u];
                    if (c == '.' || c == 0)
                        continue;
                    g_fb[y * FB_W + x] = shade_rgb(mon_colour(mk, c) / 2, sh);
                }
            }
            continue;
        }
        float hgt = mk == MON_SOLDIER ? 48.0f
                  : mk == MON_DEMON ? 50.0f
                  : mk == MON_CACO ? 58.0f
                  : mk == MON_LOST ? 44.0f
                  : mk == MON_BARON ? 74.0f : 56.0f;
        float hpx = hgt * 320.0f / depth;
        float wpx = hpx * (16.0f / (float)rowsn);
        if (wpx < 2.0f) wpx = 2.0f;
        int sh = 256 - (int)(depth * 0.10f);
        if (sh < 110) sh = 110;
        if (sh > 256) sh = 256;
        float floorY = (float)(FB_H / 2) + 75.0f * 320.0f / depth;
        float topY = floorY - hpx;
        int x0 = (int)(cx - wpx * 0.5f), x1 = (int)(cx + wpx * 0.5f);
        int ya = (int)topY, yb = (int)floorY;
        if (x0 < 0) x0 = 0;
        if (x1 > FB_W - 1) x1 = FB_W - 1;
        if (ya < 0) ya = 0;
        if (yb > FB_H - 1) yb = FB_H - 1;
        for (int x = x0; x <= x1; x++) {
            if (x < 0 || x >= FB_W)
                continue;
            if (depth >= g_zbuf[x])
                continue;
            int u = (int)(((float)x - (cx - wpx * 0.5f)) * 16.0f / wpx);
            if (u < 0 || u > 15)
                continue;
            for (int y = ya; y <= yb; y++) {
                if (y < 0 || y >= FB_H)
                    continue;
                if (door_hides(x, y, depth))
                    continue;
                int v = (int)(((float)y - topY) * (float)rowsn / hpx);
                if (v < 0 || v >= rowsn)
                    continue;
                char c = rows[v][u];
                if (c == '.' || c == 0)
                    continue;
                g_fb[y * FB_W + x] = shade_rgb(mon_colour(mk, c), sh);
            }
        }
    }
}

static void render_frame(void)
{
    const float fov_plane = 0.66f;           /* tan(33 deg) */
    float dirx = fcos(g_angle), diry = fsin(g_angle);
    float planex = -diry * fov_plane, planey = dirx * fov_plane;
    const int mid = FB_H / 2;

    for (int x = 0; x < FB_W; x++) {
        float camx = (2.0f * (float)x + 1.0f) / (float)FB_W - 1.0f;
        float dx = dirx + planex * camx;
        float dy = diry + planey * camx;
        float norm = fsqrt_(1.0f + camx * camx);

        /* Walk the ray through partly open door leaves (the leaf slides up
         * from the ceiling, so the gap below it lets the ray continue) until
         * it reaches a full wall. */
        struct dslice sl[4];
        int nsl = 0;
        float tbase = 0.0f;
        int wline = -1;
        float wt_t = 0, wt_u = 0;
        for (int hop = 0; hop < 5; hop++) {
            int li = -1;
            float u = 0, len = 1;
            float tt = cast_hit(g_x + dx * tbase, g_y + dy * tbase, dx, dy,
                                &li, &u, &len);
            if (li < 0)
                break;
            float ttot = tbase + tt;
            int g = (li < MAX_LINE) ? g_line_door[li] : -1;
            if (line_back((unsigned)li) != 0xFFFF && g >= 0 &&
                g_door_h[g] > 0.0f && nsl < 4) {
                sl[nsl].t = ttot;
                sl[nsl].perp = ttot / norm;
                sl[nsl].wu = u * len;
                sl[nsl].h = g_door_h[g];
                sl[nsl].tex = g_door_tex[g];
                sl[nsl].fsect = (int)side_sector(line_front((unsigned)li));
                nsl++;
                tbase = ttot + 0.15f;
                continue;
            }
            wline = li;
            wt_t = ttot;
            wt_u = u;
            break;
        }

        float perp = 1e30f;
        if (wline >= 0)
            perp = wt_t / norm;
        g_zbuf[x] = wline >= 0 ? wt_t : 1e30f;
        int top = 0, bot = FB_H - 1, lineh = 0;
        unsigned long cc = 0x404040ul, fc = 0x202020ul;
        int wt = 0, sd = -1;
        if (wline >= 0) {
            float h = 150.0f * 320.0f / (perp > 1.0f ? perp : 1.0f);
            lineh = (int)h;
            if (lineh > 4000)
                lineh = 4000;
            top = mid - lineh / 2;
            bot = mid + lineh / 2;
            unsigned front = line_front((unsigned)wline);
            sd = (int)side_sector(front);
            int dg = (wline < MAX_LINE) ? g_line_door[wline] : -1;
            if (dg >= 0) {
                wt = g_door_tex[dg];
            } else {
                wt = (front < MAX_SIDE && g_side_tex[front] < g_ntex)
                     ? (int)g_side_tex[front] : 0;
            }
            if (sd >= 0 && sd < (int)nsect) {
                cc = pal_rgb(pal_index(sect_flat((unsigned)sd, 1), 0x44));
                fc = pal_rgb(pal_index(sect_flat((unsigned)sd, 0), 0x55));
            }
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
        const unsigned char *bits = g_texbits[wt >= 0 && wt < MAX_TEX ? wt : 0];
        int tx = (int)wt_u & (TEX_W - 1);
        int y0 = top < 0 ? 0 : top;
        int y1 = bot > FB_H - 1 ? FB_H - 1 : bot;
        const unsigned char *cflat = 0, *fflat = 0;
        if (sd >= 0 && sd < MAX_SECT) {
            if (g_sect_flat[sd][1] < g_nflat)
                cflat = g_flatbits[g_sect_flat[sd][1]];
            if (g_sect_flat[sd][0] < g_nflat)
                fflat = g_flatbits[g_sect_flat[sd][0]];
        }
        for (int y = 0; y < FB_H; y++) {
            unsigned long rgb;
            if (wline >= 0 && lineh > 0 && y >= y0 && y <= y1) {
                int ty = ((y - top) * TEX_H) / lineh;
                if (ty < 0) ty = 0;
                if (ty >= TEX_H) ty = TEX_H - 1;
                rgb = g_shpal[lev][bits[ty * TEX_W + tx]];
            } else if (y < mid) {
                /* textured ceiling (flat casting) */
                int dyv = mid - y;
                float d = 24000.0f / (float)dyv;
                if (cflat) {
                    int fxi = ((int)(g_x + dx * d)) & 63;
                    int fyi = ((int)(g_y + dy * d)) & 63;
                    int lf = 8 - (int)(d / 110.0f);
                    if (lf < 0) lf = 0;
                    if (lf > 8) lf = 8;
                    rgb = g_shpal[lf][cflat[fyi * 64 + fxi]];
                } else {
                    rgb = crgb;
                }
            } else {
                /* textured floor (flat casting) */
                int dyv = y - mid;
                if (dyv < 1) dyv = 1;
                float d = 24000.0f / (float)dyv;
                if (fflat) {
                    int fxi = ((int)(g_x + dx * d)) & 63;
                    int fyi = ((int)(g_y + dy * d)) & 63;
                    int lf = 8 - (int)(d / 110.0f);
                    if (lf < 0) lf = 0;
                    if (lf > 8) lf = 8;
                    rgb = g_shpal[lf][fflat[fyi * 64 + fxi]];
                } else {
                    rgb = frgb;
                }
            }
            g_fb[y * FB_W + x] = rgb;
        }

        /* Draw the partly open door leaves over the geometry behind them,
         * far leaf first.  The gap below the leaf shows the front floor. */
        g_doort[x] = 1e30f;
        g_doory[x] = -1;
        for (int si = nsl - 1; si >= 0; si--) {
            const struct dslice *s = &sl[si];
            float p = s->perp > 1.0f ? s->perp : 1.0f;
            float hgt = 150.0f * 320.0f / p;
            float topf = (float)mid - hgt * 0.5f;
            float botf = topf + (DOOR_TOP - s->h) * 320.0f / p;
            int ytop = (int)topf;
            int ybot = (int)botf;
            const unsigned char *sflat = 0;
            if (s->fsect >= 0 && s->fsect < MAX_SECT &&
                g_sect_flat[s->fsect][0] < g_nflat)
                sflat = g_flatbits[g_sect_flat[s->fsect][0]];
            int gy0 = ybot + 1;
            if (gy0 < mid + 1) gy0 = mid + 1;
            for (int y = gy0; y < FB_H; y++) {
                int dyv = y - mid;
                float d = 24000.0f / (float)dyv;
                unsigned long rgb = 0x202020ul;
                if (sflat) {
                    int fxi = ((int)(g_x + dx * d)) & 63;
                    int fyi = ((int)(g_y + dy * d)) & 63;
                    int lf = 8 - (int)(d / 110.0f);
                    if (lf < 0) lf = 0;
                    if (lf > 8) lf = 8;
                    rgb = g_shpal[lf][sflat[fyi * 64 + fxi]];
                }
                g_fb[y * FB_W + x] = rgb;
            }
            int sh = 256 - (int)(p * 0.16f);
            if (sh < 128) sh = 128;
            if (sh > 256) sh = 256;
            int slev = (sh - 128) >> 4;
            if (slev > 8) slev = 8;
            if (slev < 0) slev = 0;
            const unsigned char *sbits =
                g_texbits[s->tex >= 0 && s->tex < MAX_TEX ? s->tex : 0];
            int stx = (int)s->wu & (TEX_W - 1);
            int sy0 = ytop < 0 ? 0 : ytop;
            int sy1 = ybot > FB_H - 1 ? FB_H - 1 : ybot;
            for (int y = sy0; y <= sy1; y++) {
                int ty = (int)(((float)y - topf) * (float)TEX_H / hgt);
                if (ty < 0) ty = 0;
                if (ty >= TEX_H) ty = TEX_H - 1;
                g_fb[y * FB_W + x] = g_shpal[slev][sbits[ty * TEX_W + stx]];
            }
            if (si == 0) {
                g_doort[x] = s->t;
                g_doory[x] = sy1;
            }
        }
    }
    draw_sprites(dirx, diry, planex, planey);
    if (g_dead) {
        for (int i = 0; i < FB_W * FB_H; i++) {
            unsigned long px = g_fb[i];
            unsigned long r = (px >> 16) & 255, gg = (px >> 8) & 255, b = px & 255;
            r = r / 2 + 96;
            if (r > 255) r = 255;
            gg /= 4;
            b /= 4;
            g_fb[i] = (r << 16) | (gg << 8) | b;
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
static const int DIK_SPACE = 0x39;
static const int DIK_1 = 0x02, DIK_2 = 0x03, DIK_3 = 0x04, DIK_4 = 0x05;
static const int DIK_MINUS = 0x0C, DIK_EQUALS = 0x0D;
static const int DIK_F6 = 0x40, DIK_F9 = 0x43;

static struct { const char *name; int dik; int down; } g_keys[] = {
    { "W", 0x11, 0 }, { "S", 0x1F, 0 }, { "A", 0x1E, 0 }, { "D", 0x20, 0 },
    { "LEFT", 0xCB, 0 }, { "RIGHT", 0xCD, 0 }, { "F12", 0x58, 0 },
    { "SPACE", 0x39, 0 }, { "1", 0x02, 0 }, { "2", 0x03, 0 },
    { "3", 0x04, 0 }, { "4", 0x05, 0 }, { "-", 0x0C, 0 }, { "=", 0x0D, 0 },
    { "F6", 0x40, 0 }, { "F9", 0x43, 0 },
};
#define NKEYS ((int)(sizeof g_keys / sizeof g_keys[0]))

static int g_ok = 1;
static int g_fire_down;
static int g_first_frame;
static int g_space_prev;
static int g_w1_prev, g_w2_prev, g_w3_prev, g_w4_prev;
static int g_vm_prev, g_vp_prev;
static int g_f6_prev, g_f9_prev;
static int key_down(int dik);
static void doom_save(void);
static void doom_load(void);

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

static const char *weapon_name(int w)
{
    return w == 2 ? "chaingun" : w == 1 ? "shotgun" : "pistol";
}

/* Keyboard weapon switch: 1 = pistol, 2 = shotgun, 3 = chaingun (when
 * picked up). */
static void weapon_select(int w)
{
    if (g_dead)
        return;
    if (w == 1 && !g_shotgun_owned) {
        say("pe-doom: weapon none\r\n");
        return;
    }
    if (w == 2 && !g_chaingun_owned) {
        say("pe-doom: weapon none\r\n");
        return;
    }
    if (g_weapon != w) {
        g_weapon = w;
        say("pe-doom: weapon ");
        say(weapon_name(w));
        say("\r\n");
        hud_log();
    }
}

/* Mouse wheel: cycle through the owned weapons (up = next, down = previous). */
static void weapon_wheel(int dz)
{
    say("pe-doom: wheel dz=");
    say_dec(dz);
    if (g_dead) {
        say("\r\n");
        return;
    }
    int w = g_weapon;
    for (int k = 0; k < 3; k++) {
        w = (w + (dz > 0 ? 1 : 2)) % 3;
        if (w == 0 || (w == 1 && g_shotgun_owned) ||
            (w == 2 && g_chaingun_owned))
            break;
    }
    say(" weapon=");
    say(weapon_name(w));
    say("\r\n");
    if (w != g_weapon) {
        g_weapon = w;
        hud_log();
    }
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
        int k1 = key_down(DIK_1), k2 = key_down(DIK_2);
        int k3 = key_down(DIK_3), k4 = key_down(DIK_4);
        if (k1 && !g_w1_prev)
            weapon_select(0);
        if (k2 && !g_w2_prev)
            weapon_select(0);
        if (k3 && !g_w3_prev)
            weapon_select(1);
        if (k4 && !g_w4_prev)
            weapon_select(2);
        g_w1_prev = k1;
        g_w2_prev = k2;
        g_w3_prev = k3;
        g_w4_prev = k4;
        int km = key_down(DIK_MINUS), kp = key_down(DIK_EQUALS);
        if (km && !g_vm_prev)
            snd_vol_step(-10);
        if (kp && !g_vp_prev)
            snd_vol_step(10);
        g_vm_prev = km;
        g_vp_prev = kp;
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
        if (ms.z != 0)
            weapon_wheel(ms.z);
        int fire = (ms.btn[0] & 0x80) ? 1 : 0;
        if (g_weapon == 2) {
            /* Chaingun: automatic fire while the button stays down. */
            if (fire && g_cg_cd <= 0.0f) {
                if (g_ammo > 0) {
                    g_cg_cd = 0.11f;
                    chaingun_fire();
                } else {
                    if (!g_fire_down)
                        say("pe-doom: fire empty\r\n");
                    g_cg_cd = 0.3f;
                }
            }
        } else if (fire && !g_fire_down) {
            if (g_weapon == 1) {
                if (g_shells > 0) {
                    g_shells--;
                    if (g_test_ammo && g_shells == 0)
                        g_shells = 20;
                    say("pe-doom: fire shotgun shells=");
                    say_dec(g_shells);
                    say("\r\n");
                    hud_log();
                    shotgun_fire();
                } else {
                    say("pe-doom: fire empty\r\n");
                }
            } else if (g_ammo > 0) {
                g_ammo--;
                if (g_test_ammo && g_ammo == 0)
                    g_ammo = 50;
                say("pe-doom: fire ammo=");
                say_dec(g_ammo);
                say("\r\n");
                hud_log();
                player_fire();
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

static void restart_scene(void)
{
    g_x = (float)g_start_x;
    g_y = (float)g_start_y;
    g_angle = (float)g_start_a * PI / 180.0f;
    g_health = 100;
    g_armor = 0;
    g_ammo = 50;
    g_shells = 0;
    g_weapon = 0;
    g_shotgun_owned = 0;
    g_chaingun_owned = 0;
    g_cg_cd = 0.0f;
    g_cg_idx = 0;
    g_score = 0;
    g_dead = 0;
    g_dead_t = 0.0f;
    if (g_test_invulnerable)
        g_test_inv_after = 1;
    g_imp_log_t = 0.0f;
    g_block_log_t = 0.0f;
    g_w1_prev = 0;
    g_w2_prev = 0;
    g_w3_prev = 0;
    g_w4_prev = 0;
    actors_reset();
    for (int g = 0; g < g_ndoor; g++) {
        g_door_h[g] = 0.0f;
        g_door_state[g] = DOOR_CLOSED;
        g_door_hold[g] = 0.0f;
    }
    say("pe-doom: restart health=100 ammo=50\r\n");
    hud_log();
}

/* 1 when a living imp stands within 32 units of (px, py): blocks the player. */
static int imp_blocks(float px, float py)
{
    for (int i = 0; i < g_nmon; i++) {
        if (!g_mon[i].alive)
            continue;
        float dx = px - g_mon[i].x, dy = py - g_mon[i].y;
        if (dx * dx + dy * dy < 32.0f * 32.0f)
            return 1;
    }
    return 0;
}

/* 1 when an imp can move to (x, y): no wall, not inside the personal space
 * of the player or of another living imp. */
static int imp_spot_ok(int self, float x, float y)
{
    if (blocked_at(x, y, 16.0f))
        return 0;
    float dx = x - g_x, dy = y - g_y;
    if (dx * dx + dy * dy < 28.0f * 28.0f)
        return 0;
    for (int j = 0; j < g_nmon; j++) {
        if (j == self || !g_mon[j].alive)
            continue;
        dx = x - g_mon[j].x;
        dy = y - g_mon[j].y;
        if (dx * dx + dy * dy < 28.0f * 28.0f)
            return 0;
    }
    return 1;
}

/* Apply one hit to the player: green armor absorbs one third of each hit
 * while it lasts, god/invulnerable floor health at 20, death starts the
 * death screen and saves the high score. */
static void hurt_player(int dmg)
{
    int absorb = dmg / 3;
    if (absorb > g_armor)
        absorb = g_armor;
    g_armor -= absorb;
    g_health -= dmg - absorb;
    if (g_health < 0)
        g_health = 0;
    if ((g_test_invulnerable && g_test_inv_after) || g_test_god) {
        if (g_health < 20)
            g_health = 20;
    }
    say("pe-doom: hurt dmg=");
    say_dec(dmg);
    say(" health=");
    say_dec(g_health);
    say(" armor=");
    say_dec(g_armor);
    say("\r\n");
    hud_log();
    if (g_health <= 0) {
        say("pe-doom: dead score=");
        say_dec(g_score);
        say("\r\n");
        g_dead = 1;
        g_dead_t = 2.5f;
        say("pe-doom: death screen score=");
        say_dec(g_score);
        say(" hi=");
        say_dec(g_hi);
        say("\r\n");
        play_sound("DSOOF");
        save_scores();
        return;
    }
    play_sound("DSPLPAIN");
}

static void update(float dt)
{
    if (g_cg_cd > 0.0f)
        g_cg_cd -= dt;
    /* doors: open in 0.8 s, stay open 4 s (wait while occupied), close 0.8 s */
    for (int g = 0; g < g_ndoor; g++) {
        if (g_door_state[g] == DOOR_OPENING) {
            g_door_h[g] += DOOR_SPEED * dt;
            if (g_door_h[g] >= DOOR_TOP) {
                g_door_h[g] = DOOR_TOP;
                g_door_state[g] = DOOR_OPEN;
                g_door_hold[g] = DOOR_HOLD;
                say("pe-doom: door fully open tag=");
                say_dec(g_door_tag[g]);
                say("\r\n");
            }
        } else if (g_door_state[g] == DOOR_OPEN) {
            g_door_hold[g] -= dt;
            if (g_door_hold[g] <= 0.0f) {
                if (door_occupied(g)) {
                    g_door_hold[g] = 0.25f;
                } else {
                    g_door_state[g] = DOOR_CLOSING;
                    say("pe-doom: door closing tag=");
                    say_dec(g_door_tag[g]);
                    say("\r\n");
                    play_sound("DSDORCLS");
                }
            }
        } else if (g_door_state[g] == DOOR_CLOSING) {
            g_door_h[g] -= DOOR_SPEED * dt;
            if (g_door_h[g] <= 0.0f) {
                g_door_h[g] = 0.0f;
                g_door_state[g] = DOOR_CLOSED;
                say("pe-doom: door closed tag=");
                say_dec(g_door_tag[g]);
                say("\r\n");
            }
        }
    }
    if (g_block_log_t > 0.0f)
        g_block_log_t -= dt;

    if (g_dead) {
        g_dead_t -= dt;
        if (g_dead_t <= 0.0f)
            restart_scene();
        return;
    }

    /* Monsters act by kind: imps, demons and lost souls walk to contact
     * (imps throw a fireball, demons and lost souls bite); soldiers and
     * sergeants hold range; barons and cacodemons throw their own balls.
     * A monster that sees the player chases at full speed; one that only
     * heard a gunshot (alerted) walks to the noise at half speed and can
     * cross sectors through open doors without a line of sight. */
    for (int i = 0; i < g_nmon; i++) {
        struct mon *m = &g_mon[i];
        if (!m->alive)
            continue;
        float mx = g_x - m->x, my = g_y - m->y;
        float dist = fsqrt_(mx * mx + my * my);
        if (dist > 900.0f)
            continue;
        int los = clear_line(m->x, m->y, g_x, g_y);
        if (!los && !m->alerted)
            continue;
        float stop = m->kind == MON_IMP || m->kind == MON_LOST ? 30.0f
                   : m->kind == MON_DEMON ? 46.0f
                   : m->kind == MON_CACO ? 200.0f
                   : m->kind == MON_BARON ? 220.0f : 180.0f;
        if (dist > stop) {
            float ux = mx / dist, uy = my / dist;
            float step = mon_speed(m->kind) * dt * (los ? 1.0f : 0.5f);
            if (los && dist - step < stop)
                step = dist - stop;
            if (step > 0.0f) {
                float nx = m->x + ux * step, ny = m->y + uy * step;
                if (imp_spot_ok(i, nx, ny)) {
                    m->x = nx;
                    m->y = ny;
                } else if (imp_spot_ok(i, nx, m->y)) {
                    m->x = nx;
                } else if (imp_spot_ok(i, m->x, ny)) {
                    m->y = ny;
                }
            }
            mx = g_x - m->x;
            my = g_y - m->y;
            dist = fsqrt_(mx * mx + my * my);
        }
        if (!los)
            continue;
        m->t_attack -= dt;
        if (m->t_attack > 0.0f)
            continue;
        m->t_attack = mon_interval(m->kind);
        float nx = dist > 1.0f ? mx / dist : 1.0f;
        float ny = dist > 1.0f ? my / dist : 0.0f;
        if (m->kind == MON_DEMON || m->kind == MON_LOST) {
            if (dist > stop + 40.0f) {
                m->t_attack = 0.25f;
                continue;
            }
            int mdmg = m->kind == MON_DEMON ? 8 : 6;
            say("pe-doom: ");
            say(m->kind == MON_DEMON ? "demon bite" : "lost charge");
            say("\r\n");
            play_sound(m->kind == MON_DEMON ? "DSPUNCH" : "DSCACSIT");
            hurt_player(mdmg);
            if (g_dead)
                break;
            continue;
        }
        int shots = m->kind == MON_SERGEANT ? 3 : 1;
        float sp, dmg;
        int bk;
        const char *flog, *asnd;
        if (m->kind == MON_IMP) {
            bk = BALL_IMP; sp = 180.0f; dmg = 10.0f; flog = "imp fire";
            asnd = "DSFIRSHT";
        } else if (m->kind == MON_SOLDIER) {
            bk = BALL_BULLET; sp = 300.0f; dmg = 4.0f; flog = "soldier fire";
            asnd = "DSPISTOL";
        } else if (m->kind == MON_SERGEANT) {
            bk = BALL_PELLET; sp = 280.0f; dmg = 3.0f; flog = "sergeant fire";
            asnd = "DSPISTOL";
        } else if (m->kind == MON_BARON) {
            bk = BALL_BARON; sp = 240.0f; dmg = 16.0f; flog = "baron fire";
            asnd = "DSBRSSIT";
        } else {
            bk = BALL_CACO; sp = 220.0f; dmg = 12.0f; flog = "caco fire";
            asnd = "DSCACSIT";
        }
        int fired = 0;
        for (int s = 0; s < shots; s++) {
            int b;
            for (b = 0; b < MAX_BALL; b++)
                if (!g_ball[b].alive)
                    break;
            if (b >= MAX_BALL)
                break;
            float off = shots == 1 ? 0.0f : (s == 0 ? -0.14f : s == 1 ? 0.0f : 0.14f);
            float ca = fcos(off), sa = fsin(off);
            g_ball[b].x = m->x;
            g_ball[b].y = m->y;
            g_ball[b].vx = (nx * ca - ny * sa) * sp;
            g_ball[b].vy = (nx * sa + ny * ca) * sp;
            g_ball[b].ttl = 4.0f;
            g_ball[b].kind = bk;
            g_ball[b].dmg = (int)dmg;
            g_ball[b].alive = 1;
            fired++;
        }
        if (fired) {
            say("pe-doom: ");
            say(flog);
            say("\r\n");
            play_sound(asnd);
        }
    }
    /* nearest living monster (kind=) and nearest imp trace every 0.5 s */
    g_imp_log_t -= dt;
    if (g_imp_log_t <= 0.0f) {
        g_imp_log_t = 0.5f;
        int best = -1, best_imp = -1;
        float bd = 1e30f, bd_imp = 1e30f;
        for (int i = 0; i < g_nmon; i++) {
            if (!g_mon[i].alive)
                continue;
            float dx = g_mon[i].x - g_x, dy = g_mon[i].y - g_y;
            float d2 = dx * dx + dy * dy;
            if (d2 < bd) { bd = d2; best = i; }
            if (g_mon[i].kind == MON_IMP && d2 < bd_imp) {
                bd_imp = d2;
                best_imp = i;
            }
        }
        if (best >= 0) {
            say("pe-doom: mon kind=");
            say(mon_name(g_mon[best].kind));
            say(" x=");
            say_dec(iround(g_mon[best].x));
            say(" y=");
            say_dec(iround(g_mon[best].y));
            say(" d=");
            say_dec((long long)(fsqrt_(bd) + 0.5f));
            say("\r\n");
        }
        if (best_imp >= 0) {
            say("pe-doom: imp x=");
            say_dec(iround(g_mon[best_imp].x));
            say(" y=");
            say_dec(iround(g_mon[best_imp].y));
            say(" d=");
            say_dec((long long)(fsqrt_(bd_imp) + 0.5f));
            say("\r\n");
        }
    }
    /* pickups: walk over them (24 units). A full player leaves medikits,
     * stimpacks, armor and ammo where they are. */
    for (int i = 0; i < g_npick; i++) {
        if (g_pick[i].got)
            continue;
        float dx = g_pick[i].x - g_x, dy = g_pick[i].y - g_y;
        if (dx * dx + dy * dy > 24.0f * 24.0f)
            continue;
        int kind = g_pick[i].kind;
        int took = 1;
        if (kind == PICK_CLIP) {
            if (g_ammo >= 200)
                took = 0;
            else {
                g_ammo += 10;
                if (g_ammo > 200)
                    g_ammo = 200;
                say("pe-doom: pickup clip ammo=");
                say_dec(g_ammo);
                say("\r\n");
            }
        } else if (kind == PICK_SHELLS || kind == PICK_SHELLBOX) {
            if (g_shells >= 50)
                took = 0;
            else {
                g_shells += (kind == PICK_SHELLBOX) ? 20 : 4;
                if (g_shells > 50)
                    g_shells = 50;
                say("pe-doom: pickup shells shells=");
                say_dec(g_shells);
                say("\r\n");
            }
        } else if (kind == PICK_MEDIKIT) {
            if (g_health >= 100)
                took = 0;
            else {
                g_health += 25;
                if (g_health > 100 || g_test_god)
                    g_health = 100;
                say("pe-doom: pickup medikit health=");
                say_dec(g_health);
                say("\r\n");
            }
        } else if (kind == PICK_STIMPACK) {
            if (g_health >= 100)
                took = 0;
            else {
                g_health += 10;
                if (g_health > 100)
                    g_health = 100;
                say("pe-doom: pickup stimpack health=");
                say_dec(g_health);
                say("\r\n");
            }
        } else if (kind == PICK_GREENARMOR) {
            if (g_armor >= 100)
                took = 0;
            else {
                g_armor = 100;
                say("pe-doom: pickup armor armor=");
                say_dec(g_armor);
                say("\r\n");
            }
        } else if (kind == PICK_ARMORBONUS) {
            if (g_armor >= 200)
                took = 0;
            else {
                g_armor += 1;
                say("pe-doom: pickup armor bonus armor=");
                say_dec(g_armor);
                say("\r\n");
            }
        } else if (kind == PICK_SHOTGUN) {
            g_shotgun_owned = 1;
            say("pe-doom: pickup shotgun\r\n");
        } else if (kind == PICK_CHAINGUN) {
            g_chaingun_owned = 1;
            say("pe-doom: pickup chaingun\r\n");
        }
        if (!took)
            continue;
        g_pick[i].got = 1;
        hud_log();
        play_sound("DSITEMUP");
    }
    /* walk-over exits (special 52 / 124) */
    if (exit_walk())
        return;
    /* projectiles (imp fireballs, soldier bullets, sergeant pellets): move,
     * die on walls, hurt the player within 16 units */
    for (int b = 0; b < MAX_BALL; b++) {
        struct fball *fb = &g_ball[b];
        if (!fb->alive)
            continue;
        fb->x += fb->vx * dt;
        fb->y += fb->vy * dt;
        fb->ttl -= dt;
        if (fb->ttl <= 0.0f || blocked_at(fb->x, fb->y, 4.0f)) {
            fb->alive = 0;
            continue;
        }
        float bx = fb->x - g_x, by = fb->y - g_y;
        if (bx * bx + by * by < 16.0f * 16.0f) {
            fb->alive = 0;
            hurt_player(fb->dmg > 0 ? fb->dmg : 10);
            if (g_dead)
                break;
        }
    }
    if (g_dead)
        return;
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
    int impblk = 0;
    if (!blocked(g_x + vx_, g_y)) {
        if (g_test_noblock || !imp_blocks(g_x + vx_, g_y))
            g_x += vx_;
        else
            impblk = 1;
    }
    if (!blocked(g_x, g_y + vy_)) {
        if (g_test_noblock || !imp_blocks(g_x, g_y + vy_))
            g_y += vy_;
        else
            impblk = 1;
    }
    if (impblk && g_block_log_t <= 0.0f) {
        g_block_log_t = 0.4f;
        say("pe-doom: blocked imp\r\n");
    }
}

/* --- window ------------------------------------------------------------- */
static char g_hud[128];
static const char g_help[] =
    "WASD move  mouse turn  click fire  SPACE use  1/2/3/4+wheel  -/= vol  F6/F9 save/load  F12 quit";

/* Current sector: the side of the nearest linedef where the point stands
 * (front when the point is on the right of the a->b direction, back else). */
static int sector_at(float px, float py)
{
    int best = -1;
    float bd = 1e30f;
    for (unsigned i = 0; i < nline; i++) {
        float d = point_seg_dist(px, py, i);
        if (d < bd) { bd = d; best = (int)i; }
    }
    if (best < 0)
        return 0;
    unsigned fi = (unsigned)best;
    if (line_back(fi) == 0xFFFF)
        return (int)side_sector(line_front(fi));
    unsigned a = line_v1(fi), b = line_v2(fi);
    float cr = ((float)vx(b) - (float)vx(a)) * (py - (float)vy(a)) -
               ((float)vy(b) - (float)vy(a)) * (px - (float)vx(a));
    if (cr > 0.0f)
        return (int)side_sector(line_front(fi));
    return (int)side_sector(line_back(fi));
}

/* --- game save: D:/doom.sav (text, magic WCD1) ------------------------- */
static char g_save_path[32];
static const char *const g_save_cand[3] = {
    "D:/doom.sav", "E:/doom.sav", "F:/doom.sav"
};

static int s_app(char *b, int n, const char *s)
{
    while (*s && n < 16000)
        b[n++] = *s++;
    return n;
}

static int s_num(char *b, int n, long v)
{
    char t[16];
    int k = 0;
    if (v < 0 && n < 16000) {
        b[n++] = '-';
        v = -v;
    }
    if (v == 0)
        t[k++] = '0';
    while (v > 0 && k < 15) {
        t[k++] = (char)('0' + (int)(v % 10));
        v /= 10;
    }
    while (k > 0 && n < 16000)
        b[n++] = t[--k];
    return n;
}

static int gi_round(float v)
{
    return (int)(v < 0 ? v * 100.0f - 0.5f : v * 100.0f + 0.5f);
}

static const char *s_skip(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    return p;
}

static int s_int(const char **pp, long *out)
{
    const char *p = s_skip(*pp);
    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    if (*p < '0' || *p > '9')
        return 0;
    long v = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
    *out = neg ? -v : v;
    *pp = s_skip(p);
    return 1;
}

static int s_word(const char **pp, char *out, int cap)
{
    const char *p = s_skip(*pp);
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (n + 1 < cap)
            out[n++] = *p;
        p++;
    }
    out[n] = '\0';
    *pp = s_skip(p);
    return n > 0;
}

static void doom_save(void)
{
    static char buf[16384];
    int n = 0;
    int alive = 0, corpses = 0;
    for (int i = 0; i < g_nmon; i++) {
        if (g_mon[i].alive) alive++;
        else if (g_mon[i].corpse) corpses++;
    }
    int sec = sector_at(g_x, g_y);
    int deg = (int)(norm_deg(g_angle) * 100.0f + 0.5f) % 36000;
    n = s_app(buf, n, "WCD1\nmap ");
    n = s_app(buf, n, g_map_name);
    n = s_app(buf, n, "\npose ");
    n = s_num(buf, n, gi_round(g_x));
    buf[n++] = ' ';
    n = s_num(buf, n, gi_round(g_y));
    buf[n++] = ' ';
    n = s_num(buf, n, deg);
    n = s_app(buf, n, "\nstats ");
    n = s_num(buf, n, g_health); buf[n++] = ' ';
    n = s_num(buf, n, g_armor); buf[n++] = ' ';
    n = s_num(buf, n, g_ammo); buf[n++] = ' ';
    n = s_num(buf, n, g_shells); buf[n++] = ' ';
    n = s_num(buf, n, g_weapon); buf[n++] = ' ';
    n = s_num(buf, n, g_shotgun_owned); buf[n++] = ' ';
    n = s_num(buf, n, g_chaingun_owned); buf[n++] = ' ';
    n = s_num(buf, n, g_score); buf[n++] = ' ';
    n = s_num(buf, n, g_hi);
    n = s_app(buf, n, "\nsector ");
    n = s_num(buf, n, sec);
    n = s_app(buf, n, "\nmonsters ");
    n = s_num(buf, n, g_nmon); buf[n++] = ' ';
    n = s_num(buf, n, alive); buf[n++] = ' ';
    n = s_num(buf, n, corpses);
    for (int i = 0; i < g_nmon; i++) {
        n = s_app(buf, n, "\nm ");
        n = s_num(buf, n, g_mon[i].kind); buf[n++] = ' ';
        n = s_num(buf, n, gi_round(g_mon[i].x)); buf[n++] = ' ';
        n = s_num(buf, n, gi_round(g_mon[i].y)); buf[n++] = ' ';
        n = s_num(buf, n, g_mon[i].hp); buf[n++] = ' ';
        n = s_num(buf, n, g_mon[i].alive); buf[n++] = ' ';
        n = s_num(buf, n, g_mon[i].corpse); buf[n++] = ' ';
        n = s_num(buf, n, g_mon[i].alerted);
    }
    n = s_app(buf, n, "\npicks ");
    n = s_num(buf, n, g_npick);
    for (int i = 0; i < g_npick; i++) {
        n = s_app(buf, n, "\np ");
        n = s_num(buf, n, i); buf[n++] = ' ';
        n = s_num(buf, n, g_pick[i].got);
    }
    buf[n++] = '\n';
    int wrote = 0;
    for (int c = 0; c < 3 && !wrote; c++) {
        HANDLE h = CreateFileA(g_save_cand[c], GENERIC_WRITE, 0, 0,
                               CREATE_ALWAYS, 0, 0);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        DWORD wr = 0;
        if (WriteFile(h, buf, (DWORD)n, &wr, 0) && (int)wr == n) {
            int k = 0;
            for (; g_save_cand[c][k] && k < 31; k++)
                g_save_path[k] = g_save_cand[c][k];
            g_save_path[k] = '\0';
            wrote = 1;
        }
        CloseHandle(h);
    }
    if (!wrote) {
        say("pe-doom: save failed\r\n");
        return;
    }
    say("pe-doom: save file ");
    say(g_save_path);
    say(" map ");
    say(g_map_name);
    say(" x=");
    say_dec(iround(g_x));
    say(" y=");
    say_dec(iround(g_y));
    say(" angle=");
    say_dec((deg + 50) / 100 % 360);
    say(" health=");
    say_dec(g_health);
    say(" armor=");
    say_dec(g_armor);
    say(" ammo=");
    say_dec(g_ammo);
    say(" shells=");
    say_dec(g_shells);
    say(" weapon=");
    say(weapon_name(g_weapon));
    say(" sector=");
    say_dec(sec);
    say(" monsters=");
    say_dec(alive);
    say(" corpses=");
    say_dec(corpses);
    say("\r\n");
}

static void doom_load(void)
{
    static char buf[16384];
    int got = -1;
    for (int c = 0; c < 3 && got < 0; c++) {
        HANDLE h = CreateFileA(g_save_cand[c], GENERIC_READ, FILE_SHARE_READ, 0,
                               OPEN_EXISTING, 0, 0);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        DWORD sz = GetFileSize(h, 0);
        if (sz == (DWORD)-1 || sz >= sizeof buf) {
            CloseHandle(h);
            continue;
        }
        DWORD rd = 0;
        if (sz > 0 && ReadFile(h, buf, sz, &rd, 0))
            got = (int)rd;
        CloseHandle(h);
        if (got >= 0) {
            int k = 0;
            for (; g_save_cand[c][k] && k < 31; k++)
                g_save_path[k] = g_save_cand[c][k];
            g_save_path[k] = '\0';
        }
    }
    if (got < 0) {
        say("pe-doom: load none\r\n");
        return;
    }
    buf[got] = '\0';
    const char *p = buf;
    char w[32];
    if (!s_word(&p, w, sizeof w) || w[0] != 'W' || w[1] != 'C' || w[2] != 'D' ||
        w[3] != '1') {
        fail_line("save magic");
        return;
    }
    char map[12] = { 0 };
    long v = 0, v2 = 0, v3 = 0;
    if (!s_word(&p, w, sizeof w) || !s_word(&p, map, sizeof map)) {
        fail_line("save map");
        return;
    }
    if (!nm8_eq(g_map_name, map)) {
        if (load_level(map) != 0) {
            say("pe-doom: load failed map\r\n");
            return;
        }
    }
    long px = 0, py = 0, deg = 0;
    long health = 100, armor = 0, ammo = 50, shells = 0, weapon = 0;
    long sg = 0, cg = 0, score = 0, hi = 0, sec = 0, nmon = 0, alive = 0, corpses = 0;
    long npick = 0;
    if (!s_word(&p, w, sizeof w) || !s_int(&p, &px) || !s_int(&p, &py) ||
        !s_int(&p, &deg))
        goto bad;
    if (!s_word(&p, w, sizeof w) || !s_int(&p, &health) || !s_int(&p, &armor) ||
        !s_int(&p, &ammo) || !s_int(&p, &shells) || !s_int(&p, &weapon) ||
        !s_int(&p, &sg) || !s_int(&p, &cg) || !s_int(&p, &score) ||
        !s_int(&p, &hi))
        goto bad;
    if (!s_word(&p, w, sizeof w) || !s_int(&p, &sec))
        goto bad;
    if (!s_word(&p, w, sizeof w) || !s_int(&p, &nmon) || !s_int(&p, &alive) ||
        !s_int(&p, &corpses))
        goto bad;
    if (nmon < 0 || nmon > MAX_MON)
        goto bad;
    g_nmon = (int)nmon;
    for (int i = 0; i < g_nmon; i++) {
        if (!s_word(&p, w, sizeof w))
            goto bad;
        for (int k = 0; k < 7; k++)
            if (!s_int(&p, &v))
                goto bad;
    }
    if (!s_word(&p, w, sizeof w) || !s_int(&p, &npick) || npick < 0 ||
        npick > MAX_PICK)
        goto bad;
    for (long i = 0; i < npick; i++) {
        long idx = 0, g = 0;
        if (!s_word(&p, w, sizeof w) || !s_int(&p, &idx) || !s_int(&p, &g))
            goto bad;
        if (idx >= 0 && idx < g_npick)
            g_pick[idx].got = (int)g;
    }
    (void)v; (void)v2; (void)v3;
    {
        /* second pass: the monster rows (the validation pass above consumed
         * the tokens; re-read them from the saved buffer position). */
        const char *q = buf;
        s_word(&q, w, sizeof w);         /* WCD1 */
        s_word(&q, w, sizeof w); s_word(&q, map, sizeof map);
        s_word(&q, w, sizeof w); s_int(&q, &px); s_int(&q, &py); s_int(&q, &deg);
        s_word(&q, w, sizeof w);
        for (int k = 0; k < 9; k++) s_int(&q, &v);
        s_word(&q, w, sizeof w); s_int(&q, &sec);
        s_word(&q, w, sizeof w); s_int(&q, &nmon); s_int(&q, &alive);
        s_int(&q, &corpses);
        for (int i = 0; i < g_nmon; i++) {
            long kind = 0, mx = 0, my = 0, hp = 0, al = 0, co = 0, alert = 0;
            if (!s_word(&q, w, sizeof w) || !s_int(&q, &kind) ||
                !s_int(&q, &mx) || !s_int(&q, &my) || !s_int(&q, &hp) ||
                !s_int(&q, &al) || !s_int(&q, &co) || !s_int(&q, &alert))
                goto bad;
            if (kind < 0 || kind > MON_LOST)
                kind = MON_IMP;
            g_mon[i].kind = (int)kind;
            g_mon[i].x = (float)mx / 100.0f;
            g_mon[i].y = (float)my / 100.0f;
            g_mon[i].hp = (int)hp;
            g_mon[i].alive = (int)al;
            g_mon[i].corpse = (int)co;
            g_mon[i].alerted = (int)alert;
            g_mon[i].t_attack = 0.8f + (float)(i % 4) * 0.35f;
        }
    }
    g_x = (float)px / 100.0f;
    g_y = (float)py / 100.0f;
    g_angle = norm_deg((float)deg / 100.0f) * PI / 180.0f;
    g_health = (int)health;
    g_armor = (int)armor;
    g_ammo = (int)ammo;
    g_shells = (int)shells;
    g_weapon = (int)weapon;
    g_shotgun_owned = (int)sg;
    g_chaingun_owned = (int)cg;
    g_score = (int)score;
    g_hi = (int)hi;
    g_dead = 0;
    g_dead_t = 0.0f;
    g_cg_cd = 0.0f;
    int nowsec = sector_at(g_x, g_y);
    say("pe-doom: load file ");
    say(g_save_path);
    say(" map ");
    say(g_map_name);
    say(" x=");
    say_dec(iround(g_x));
    say(" y=");
    say_dec(iround(g_y));
    say(" angle=");
    say_dec((int)((float)deg / 100.0f + 0.5f) % 360);
    say(" health=");
    say_dec(g_health);
    say(" armor=");
    say_dec(g_armor);
    say(" ammo=");
    say_dec(g_ammo);
    say(" shells=");
    say_dec(g_shells);
    say(" weapon=");
    say(weapon_name(g_weapon));
    say(" sector=");
    say_dec(sec);
    say(" sector_now=");
    say_dec(nowsec);
    say(" monsters=");
    say_dec(alive);
    say(" corpses=");
    say_dec(corpses);
    say(" resumed\r\n");
    hud_log();
    return;
bad:
    fail_line("save format");
}

/* Serial copy of the HUD counters: health, armor, ammo, shells, the active
 * weapon, score and high score, printed whenever one of them changes. */
static void hud_log(void)
{
    say("pe-doom: hud health=");
    say_dec(g_health);
    say(" armor=");
    say_dec(g_armor);
    say(" ammo=");
    say_dec(g_ammo);
    say(" shells=");
    say_dec(g_shells);
    say(" weapon=");
    say(weapon_name(g_weapon));
    say(" score=");
    say_dec(g_score);
    say(" hi=");
    say_dec(g_hi);
    say(" arms=");
    say_dec(1 + (g_shotgun_owned ? 1 : 0) + (g_chaingun_owned ? 1 : 0));
    say("/3");
    say("\r\n");
}

static void hud_str(int *n, const char *s)
{
    for (int i = 0; s[i] && *n < 124; i++)
        g_hud[(*n)++] = s[i];
}

static void hud_num(int *n, int v)
{
    char b[12];
    int k = 0;
    if (v == 0)
        b[k++] = '0';
    while (v > 0 && k < 11) {
        b[k++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (k > 0 && *n < 124)
        g_hud[(*n)++] = b[--k];
}

static void hud_text(void)
{
    int n = 0;
    hud_str(&n, "HEALTH ");
    hud_num(&n, g_health);
    hud_str(&n, "  ARMOR ");
    hud_num(&n, g_armor);
    hud_str(&n, "  AMMO ");
    hud_num(&n, g_ammo);
    hud_str(&n, "  SHELLS ");
    hud_num(&n, g_shells);
    hud_str(&n, "  SCORE ");
    hud_num(&n, g_score);
    hud_str(&n, "  HI ");
    hud_num(&n, g_hi);
    hud_str(&n, g_weapon == 2 ? "  CHAINGUN"
                   : g_weapon == 1 ? "  SHOTGUN" : "  PISTOL");
    hud_str(&n, "  ARMS ");
    hud_num(&n, 1 + (g_shotgun_owned ? 1 : 0) + (g_chaingun_owned ? 1 : 0));
    hud_str(&n, "/3");
    g_hud[n] = '\0';
}

static int app_str(char *b, int n, const char *s)
{
    while (*s && n < 46)
        b[n++] = *s++;
    return n;
}

static int app_num(char *b, int n, int v)
{
    char t[12];
    int k = 0;
    if (v == 0)
        t[k++] = '0';
    while (v > 0 && k < 11) {
        t[k++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (k > 0 && n < 46)
        b[n++] = t[--k];
    return n;
}

static void draw_screen(HDC dc)
{
    StretchDIBits(dc, 0, 0, WIN_W, WIN_H, 0, 0, FB_W, FB_H, g_fb, &g_bmi,
                  DIB_RGB_COLORS, SRCCOPY);
    {
        char head[40];
        int n = 0;
        const char *pre = "DOOM ";
        for (int k = 0; pre[k]; k++)
            head[n++] = pre[k];
        for (int k = 0; k < 8 && g_map_name[k]; k++)
            head[n++] = g_map_name[k];
        const char *post = " - FREEDOOM";
        for (int k = 0; post[k]; k++)
            head[n++] = post[k];
        head[n] = '\0';
        TextOutA(dc, 8, 6, head, n);
    }
    hud_text();
    TextOutA(dc, 8, WIN_H - 34, g_hud, slen(g_hud));
    TextOutA(dc, 8, WIN_H - 18, g_help, slen(g_help));
    if (g_dead) {
        char b[48];
        int k = 0;
        TextOutA(dc, 176, 108, "YOU DIED", 8);
        k = app_str(b, k, "SCORE ");
        k = app_num(b, k, g_score);
        k = app_str(b, k, "  HI ");
        k = app_num(b, k, g_hi);
        TextOutA(dc, 150, 128, b, k);
    }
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

/* Lot 12 self-test (--test-lot12): monster counts of E1M2..E1M4 read from
 * the WAD THINGS, per-kind stats, and the sound events of the game. */
static void run_lot12_tests(const char *startmap)
{
    static const char *maps[3] = { "E1M2", "E1M3", "E1M4" };
    say("pe-doom: test-lot12\r\n");
    for (int mi = 0; mi < 3; mi++) {
        if (load_level(maps[mi]) != 0) {
            fail_line("lot12 map");
            return;
        }
        say("pe-doom: lot12 map ");
        say(maps[mi]);
        say(" imps=");
        say_dec(g_cnt_imp);
        say(" soldiers=");
        say_dec(g_cnt_soldier);
        say(" sergeants=");
        say_dec(g_cnt_sergeant);
        say(" demons=");
        say_dec(g_cnt_demon);
        say(" barons=");
        say_dec(g_cnt_baron);
        say(" cacos=");
        say_dec(g_cnt_caco);
        say(" losts=");
        say_dec(g_cnt_lost);
        say("\r\n");
    }
    for (int k = 0; k < 7; k++) {
        say("pe-doom: lot12 monster ");
        say(mon_name(k));
        say(" hp=");
        say_dec(mon_hp(k));
        say(" speed=");
        say_dec((long long)mon_speed(k));
        say(" sprite=");
        say_dec(k + 1);
        say("\r\n");
    }
    if (load_level(startmap) != 0) {
        fail_line("lot12 reload");
        return;
    }
    g_health = 100;
    g_armor = 0;
    g_dead = 0;
    g_dead_t = 0.0f;
    g_ammo = 20;
    g_shells = 10;
    play_sound("DSITEMUP");       /* item pickup */
    player_fire();                /* pistol shot: DSPISTOL */
    shotgun_fire();               /* shotgun: DSSHOTGN */
    chaingun_fire();              /* chaingun: DSSAWFUL */
    int imp = -1;
    for (int i = 0; i < g_nmon; i++)
        if (g_mon[i].alive && g_mon[i].kind == MON_IMP) { imp = i; break; }
    if (imp < 0)
        for (int i = 0; i < g_nmon; i++)
            if (g_mon[i].alive) { imp = i; break; }
    if (imp >= 0)
        imp_damage(imp, 100000);  /* hit and kill: DSPODTH1 */
    else
        fail_line("lot12 monster");
    hurt_player(1);               /* non-fatal hit: DSPLPAIN */
    snd_vol_step(-40);            /* volume 60 */
    play_sound("DSPISTOL");       /* played at volume 60 */
    snd_vol_step(40);             /* back to 100 */
    hurt_player(10000);           /* death: DSOOF */
    g_dead = 0;
    g_dead_t = 0.0f;
    g_health = 100;
    g_armor = 0;
    g_ammo = 50;
    g_shells = 0;
    g_weapon = 0;
    g_shotgun_owned = 0;
    g_chaingun_owned = 0;
    g_cg_cd = 0.0f;
    g_cg_idx = 0;
    g_score = 0;
    g_snd_vol = 100;
    g_vm_prev = 0;
    g_vp_prev = 0;
    say("pe-doom: test-lot12 done\r\n");
}

/* --- main --------------------------------------------------------------- */
int WINAPI WinMainCRTStartup(void)
{
    g_out = GetStdHandle(STD_OUTPUT_HANDLE);
    say("pe-doom: start\r\n");
    say("pe-doom: cmdline ");
    say(GetCommandLineA() ? GetCommandLineA() : "(null)");
    say("\r\n");
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-lot12"))
        g_test_lot12 = 1;
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-lot11")) {
        /* Short combined test flag: god + ammo refill + no block + E2M1
         * bestiary (demon, caco, lost soul, baron in view) + weapons. */
        g_test_god = 1;
        g_test_ammo = 1;
        g_test_noblock = 1;
        g_test_lot11 = 1;
        say("pe-doom: test-lot11\r\n");
    }
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-lot10a")) {
        /* Short combined test flag (the shell command line is 60 chars):
         * god + ammo refill + imps do not block + E1M1 imp-only. */
        g_test_god = 1;
        g_test_ammo = 1;
        g_test_noblock = 1;
        g_test_imps_only = 1;
        g_test_noalert = 1;
        say("pe-doom: test-lot10a\r\n");
    }
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-lot10b")) {
        /* Short combined test flag: invulnerable + imps do not block +
         * E1M1 imp-only. */
        g_test_invulnerable = 1;
        g_test_inv_after = 1;   /* lot 11: protected from the start (no death screen here) */
        g_test_noblock = 1;
        g_test_imps_only = 1;
        g_test_noalert = 1;
        say("pe-doom: test-lot10b\r\n");
    }
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-invulnerable")) {
        g_test_invulnerable = 1;
        g_test_noalert = 1;
        say("pe-doom: test-invulnerable\r\n");
    }
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-god")) {
        g_test_god = 1;
        say("pe-doom: test-god\r\n");
    }
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-ammo")) {
        g_test_ammo = 1;
        say("pe-doom: test-ammo\r\n");
    }
    if (GetCommandLineA() && has_flag(GetCommandLineA(), "--test-noblock")) {
        g_test_noblock = 1;
        say("pe-doom: test-noblock\r\n");
    }
    if (GetCommandLineA() && (has_flag(GetCommandLineA(), "--test-imps-only") ||
                              has_flag(GetCommandLineA(), "--test-imps"))) {
        g_test_imps_only = 1;
        g_test_noalert = 1;
        say("pe-doom: test-imps-only\r\n");
    }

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
    g_wad_h = h;
    g_dir = dir;
    g_nlump = nlump;
    unsigned mapi = nlump;
    /* --test-start-map E1Mx (test-only): start on another map so a scenario
     * can exercise E1M2/E1M3 without replaying the E1M1 walk. */
    char startmap[5] = "E1M1";
    {
        const char *cl = GetCommandLineA();
        if (cl != 0 && has_flag(cl, "--test-e1m2")) {
            /* short alias (the shell line is 62 columns) */
            startmap[3] = '2';
            say("pe-doom: test-start-map E1M2\r\n");
        }
        if (cl != 0 && has_flag(cl, "--test-lot11")) {
            startmap[1] = '2';
            startmap[3] = '1';
            say("pe-doom: test-start-map E2M1\r\n");
        }
        if (cl != 0 && has_flag(cl, "--test-start-map")) {
            for (const char *p = cl; *p; p++) {
                const char *a = p, *b = "--test-start-map";
                while (*a && *b && *a == *b) { a++; b++; }
                if (*b == '\0') {
                    while (*a == ' ')
                        a++;
                    if (a[0] == 'E' && a[1] >= '1' && a[1] <= '4' &&
                        a[2] == 'M' && a[3] >= '1' && a[3] <= '9') {
                        startmap[0] = a[0]; startmap[1] = a[1];
                        startmap[2] = a[2]; startmap[3] = a[3];
                        say("pe-doom: test-start-map ");
                        say_map_name(startmap);
                        say("\r\n");
                    }
                    break;
                }
            }
        }
    }
    for (unsigned i = 0; i < nlump; i++)
        if (dir[i].name[0] == startmap[0] && dir[i].name[1] == startmap[1] &&
            dir[i].name[2] == startmap[2] && dir[i].name[3] == startmap[3] &&
            dir[i].size == 0) {
            mapi = i;
            break;
        }
    if (mapi == nlump) {
        fail_line("map E1M1 missing");
        return 1;
    }
    if (load_lump(h, dir, nlump, 0, "PLAYPAL", wad_pal, sizeof wad_pal,
                  0, 0) != 0) { fail_line("lump PLAYPAL"); return 1; }
    if (load_map_lumps(mapi) != 0) { fail_line("lump counts"); return 1; }

    /* Palette: keep the indices whose colour is visible on screen. */
    g_ngood = 0;
    for (unsigned i = 0; i < 256; i++) {
        unsigned r = wad_pal[i * 3], g = wad_pal[i * 3 + 1], b = wad_pal[i * 3 + 2];
        unsigned luma = (r * 3 + g * 6 + b) / 10;
        if (luma >= 45 && luma <= 220)
            g_good[g_ngood++] = (unsigned char)i;
    }
    g_sh = h;
    g_sdir = dir;
    g_snlump = nlump;
    build_shpal();
    build_textures(h, dir, nlump, 0);
    build_flats(h, dir, nlump, 0);
    init_doors(h, dir, nlump, 0);
    init_monsters();
    load_scores();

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
    if (g_test_lot12)
        run_lot12_tests(startmap);

    say("pe-doom: map ");
    say_map_name(g_map_name);
    say(" vertices=");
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
    hud_log();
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
        if (key_down(DIK_F6) && !g_f6_prev)
            doom_save();
        g_f6_prev = key_down(DIK_F6);
        if (key_down(DIK_F9) && !g_f9_prev)
            doom_load();
        g_f9_prev = key_down(DIK_F9);
        if (key_down(DIK_SPACE) && !g_space_prev) {
            if (!exit_use())
                door_use();
        }
        g_space_prev = key_down(DIK_SPACE);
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

    save_scores();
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
