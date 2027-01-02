/* WinCraft — 3D drawing (included by wincraft.c after the world, textures,
 * mobs and player state). Voxel rasterizer: every exposed block face is kept
 * in a per-chunk list; each frame the visible chunks are walked, faces are
 * projected with a true perspective (focal = (height/2) / tan(fov/2)), clipped
 * against the near plane and the screen guard band, then scan-converted with a
 * depth buffer and perspective-correct texture mapping (u/z, v/z and 1/z are
 * linear in screen space). Shading is one multiplier per face (face direction,
 * day light, per-block variation) and distance fog is per pixel.
 * SPDX-License-Identifier: MIT */

/* ---- fast 1/x in Q16 (no FPU): table seed + two Newton steps ----------- */
static const uint32_t rcp_tab[32] = {
    2114445438u, 2051327663u, 1991868890u, 1935759908u, 1882725390u, 1832519379u,
    1784921473u, 1739733588u, 1696777203u, 1655891005u, 1616928864u, 1579758085u,
    1544257904u, 1510318170u, 1477838209u, 1446725826u, 1416896427u, 1388272257u,
    1360781717u, 1334358771u, 1308942414u, 1284476200u, 1260907830u, 1238188770u,
    1216273924u, 1195121334u, 1174691910u, 1154949188u, 1135859119u, 1117389865u,
    1099511627u, 1082196484u
};

/* a > 0 (Q16), returns 2^32 / a (Q16 reciprocal of a). */
static inline fix rcp16(fix a)
{
    uint32_t A = (uint32_t)a;
    int k = 31 - __builtin_clz(A);
    if (k < 1) return 1;
    uint32_t m = A << (30 - k);
    int idx = (int)(m >> 25) - 32;
    if (idx < 0) idx = 0;
    if (idx > 31) idx = 31;
    fix x = (fix)(rcp_tab[idx] >> (k - 1));
    /* one Newton step: the 5-bit table gives 1.5% error, the step brings it
     * under 0.03%, well inside what texture and fog lookup need */
    int64_t ax = (int64_t)A * x;
    int64_t t2 = ((int64_t)2 << 32) - ax;
    x = (fix)(((int64_t)x * t2) >> 32);
    return x;
}

/* ---- block face lists, one list per 8x8 chunk -------------------------- */
#define CH 8
#define NCX (WX / CH)
#define NCZ (WZ / CH)
#define NCH (NCX * NCZ)
#define FACES_PER_CHUNK 1536
static uint32_t (*chunk_faces)[FACES_PER_CHUNK];
static uint16_t chunk_nfaces[NCH];
static uint8_t chunk_ymin[NCH], chunk_ymax[NCH];
/* torches: camera-facing billboards with an animated flame (draw_torch) */
#define TORCH_PER_CHUNK 32
static uint16_t chunk_torch[NCH][TORCH_PER_CHUNK];
static uint8_t chunk_ntorch[NCH];
/* doors: one quad per cell, packed lx | lz<<3 | y<<6 | kind<<12
 * (kind: state 0..3 in bits 0..1, wood 0..3 in bits 2..3, facing in bits 4..5) */
#define DOOR_PER_CHUNK 32
static uint32_t chunk_door[NCH][DOOR_PER_CHUNK];
static uint8_t chunk_ndoor[NCH];
/* slabs, stairs and beds: boxes drawn in 1/16 block units (draw_shape),
 * packed lx | lz<<3 | y<<6 | blk<<12 */
#define BOX_PER_CHUNK 64
static uint32_t chunk_box[NCH][BOX_PER_CHUNK];
static uint8_t chunk_nbox[NCH];
/* water and lava faces: drawn after the opaque ones, blended, far to near */
#define TFACES_PER_CHUNK 512
static uint32_t chunk_tfaces[NCH][TFACES_PER_CHUNK];
static uint16_t chunk_ntfaces[NCH];
/* alpha of the blended pass in 0..255; 0 = opaque pass (writes the z-buffer) */
static int r_blend;

/* plants: crossed cut-out quads, they never hide a neighbouring face */
static inline int is_plant(int b)
{
    return b == WC_B_TALL_GRASS || b == WC_B_FLOWER || b == WC_B_NETHER_WART ||
           (b >= WC_B_WHEAT_0 && b <= WC_B_WHEAT_3) || is_torch(b);
}

/* is_door() comes from wincraft.c (also used by the ray cast) */
static inline int is_liquid(int b)
{
    return b == WC_B_WATER || b == WC_B_LAVA;
}

/* the Nether portal is drawn in the blended pass like the liquids, but it
 * is not a liquid for the flow rules (bdef solid = 0, so it is passable) */
static inline int is_portal(int b) { return b == WC_B_NETHER_PORTAL; }

static inline int face_transparent(int nb, int blk)
{
    if (nb == WC_B_AIR) return 1;
    if (nb == WC_B_GLASS) return blk != WC_B_GLASS;   /* see through a glass pane */
    if (wc_partial(nb)) return 1;     /* partial shapes never hide a full face */
    if (nb == blk) return 0;          /* one shell of faces per canopy / liquid body */
    if (is_plant(nb)) return 1;
    /* water and lava are drawn in a second, blended pass (see render_world):
     * a solid face next to a liquid stays visible (seabed seen through the
     * water), a liquid face against a solid block is hidden, and a water
     * face next to lava (or the reverse) is kept */
    if (is_liquid(blk)) {
        if (nb == blk) return 0;      /* same liquid on both sides: no face */
        if (is_liquid(nb)) return blk == WC_B_WATER;   /* water/lava boundary: one face */
        return !bdef[nb].solid;
    }
    if (is_liquid(nb)) return 1;
    return !bdef[nb].solid;
}

static void fill_chunk(int cx, int cz)
{
    int ci = cz * NCX + cx;
    int n = 0;
    int tn = 0;
    int ymin = WY, ymax = 0;
    chunk_ntorch[ci] = 0;
    chunk_ndoor[ci] = 0;
    chunk_nbox[ci] = 0;
    /* terrain surface (top solid block, tree canopies ignored) of each
     * column of the chunk plus a one block margin: faces deeper than a few
     * blocks below it belong to dark caves, far too many to draw and
     * invisible without a light source, and skipping them never opens a hole
     * in the ground or in a ravine wall */
    int top10[CH + 2][CH + 2];
    for (int lz = -1; lz <= CH; lz++)
        for (int lx = -1; lx <= CH; lx++) {
            int wx = cx * CH + lx, wz = cz * CH + lz;
            int t = 0;
            if (wx >= 0 && wx < WX && wz >= 0 && wz < WZ)
                for (int y = WY - 1; y >= 0; y--) {
                    uint8_t b = world[widx(wx, y, wz)];
                    if (b == WC_B_AIR || !bdef[b].solid) continue;
                    if (b == WC_B_OAK_LEAVES || b == WC_B_BIRCH_LEAVES ||
                        b == WC_B_SPRUCE_LEAVES || b == WC_B_ACACIA_LEAVES) continue;
                    t = y; break;
                }
            top10[lz + 1][lx + 1] = t;
        }
    for (int lz = 0; lz < CH; lz++) {
        for (int lx = 0; lx < CH; lx++) {
            int x = cx * CH + lx, z = cz * CH + lz;
            int hi = -1;
            for (int y = WY - 1; y >= 0; y--)
                if (world[widx(x, y, z)] != WC_B_AIR) { hi = y; break; }
            if (hi < 0) continue;
            for (int y = hi; y >= 0; y--) {
                uint8_t blk = world[widx(x, y, z)];
                if (blk == WC_B_AIR) continue;
                if (is_torch(blk)) {
                    /* no cube face: a camera-facing sprite (draw_torch); kind 0
                     * stands on the floor, 1..4 lean on the wall in +x, -x,
                     * +z, -z, 5 hangs from the ceiling head down */
                    int tk = blk == WC_B_TORCH ? 0 : blk == WC_B_TORCH_PX ? 1 :
                             blk == WC_B_TORCH_NX ? 2 : blk == WC_B_TORCH_PZ ? 3 :
                             blk == WC_B_TORCH_NZ ? 4 : blk == WC_B_TORCH_CEIL ? 5 :
                             blk == WC_B_REDSTONE_TORCH ? 6 : 7;
                    if (chunk_ntorch[ci] < TORCH_PER_CHUNK)
                        chunk_torch[ci][chunk_ntorch[ci]++] = (uint16_t)(lx | (lz << 3) | (y << 6) | (tk << 12));
                    if (y < ymin) ymin = y;
                    if (y > ymax) ymax = y;
                    continue;
                }
                if (is_door(blk)) {
                    /* no cube face: a door is one flat quad (draw_door) */
                    int kind = door_state(blk) | (door_wood(blk) << 2) |
                               ((int)door_dir[x + z * WX] << 5);
                    if (chunk_ndoor[ci] < DOOR_PER_CHUNK)
                        chunk_door[ci][chunk_ndoor[ci]++] = (uint32_t)(lx | (lz << 3) | (y << 6) | (kind << 12));
                    if (y < ymin) ymin = y;
                    if (y > ymax) ymax = y;
                    continue;
                }
                if (wc_partial(blk)) {
                    /* slab, stairs, bed: boxes at fractional bounds (draw_shape) */
                    if (chunk_nbox[ci] < BOX_PER_CHUNK)
                        chunk_box[ci][chunk_nbox[ci]++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | ((uint32_t)blk << 12);
                    if (y < ymin) ymin = y;
                    if (y > ymax) ymax = y;
                    continue;
                }
                if (is_plant(blk) || (!bdef[blk].solid && blk != WC_B_WATER && blk != WC_B_LAVA && !is_portal(blk))) {
                    /* tall grass, flower: two crossed cut-out quads (torches
                     * took the billboard branch above) */
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (6u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (6u << 12) | ((uint32_t)blk << 15);
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (7u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (7u << 12) | ((uint32_t)blk << 15);
                    if (y < ymin) ymin = y;
                    if (y > ymax) ymax = y;
                    continue;
                }
                int lit = (blk == WC_B_LAVA || blk == WC_B_TORCH);
                if ((lit || y + 1 >= top10[lz + 1][lx + 1] - 3) &&
                    (y + 1 >= WY || face_transparent(world[widx(x, y + 1, z)], blk))) {
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (2u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (2u << 12) | ((uint32_t)blk << 15);
                }
                if ((lit || y - 1 >= top10[lz + 1][lx + 1] - 3) &&
                    (y == 0 || face_transparent(world[widx(x, y - 1, z)], blk))) {
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (3u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (3u << 12) | ((uint32_t)blk << 15);
                }
                if ((lit || y >= top10[lz + 1][lx + 2] - 3) &&
                    x + 1 < WX && face_transparent(world[widx(x + 1, y, z)], blk)) {
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (0u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (0u << 12) | ((uint32_t)blk << 15);
                }
                if ((lit || y >= top10[lz + 1][lx] - 3) &&
                    x > 0 && face_transparent(world[widx(x - 1, y, z)], blk)) {
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (1u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (1u << 12) | ((uint32_t)blk << 15);
                }
                if ((lit || y >= top10[lz + 2][lx + 1] - 3) &&
                    z + 1 < WZ && face_transparent(world[widx(x, y, z + 1)], blk)) {
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (4u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (4u << 12) | ((uint32_t)blk << 15);
                }
                if ((lit || y >= top10[lz][lx + 1] - 3) &&
                    z > 0 && face_transparent(world[widx(x, y, z - 1)], blk)) {
                    if (is_liquid(blk) || is_portal(blk) || blk == WC_B_GLASS) { if (tn < TFACES_PER_CHUNK) chunk_tfaces[ci][tn++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (5u << 12) | ((uint32_t)blk << 15); }
                    else if (n < FACES_PER_CHUNK) chunk_faces[ci][n++] = (uint32_t)lx | ((uint32_t)lz << 3) | ((uint32_t)y << 6) | (5u << 12) | ((uint32_t)blk << 15);
                }
                if (y < ymin) ymin = y;
                if (y > ymax) ymax = y;
            }
        }
    }
    chunk_nfaces[ci] = (uint16_t)n;
    chunk_ntfaces[ci] = (uint16_t)tn;
    if (ymax < ymin) { ymin = 0; ymax = 0; }
    chunk_ymin[ci] = (uint8_t)ymin;
    chunk_ymax[ci] = (uint8_t)ymax;
}

static void rebuild_all_faces(void)
{
    for (int cz = 0; cz < NCZ; cz++)
        for (int cx = 0; cx < NCX; cx++)
            fill_chunk(cx, cz);
}

static void rebuild_faces_around(int x, int z)
{
    int cxa = (x - 1) >> 3, cxb = (x + 1) >> 3;
    int cza = (z - 1) >> 3, czb = (z + 1) >> 3;
    if (cxa < 0) cxa = 0;
    if (cza < 0) cza = 0;
    if (cxb >= NCX) cxb = NCX - 1;
    if (czb >= NCZ) czb = NCZ - 1;
    for (int cz = cza; cz <= czb; cz++)
        for (int cx = cxa; cx <= cxb; cx++)
            fill_chunk(cx, cz);
}

/* ---- sky --------------------------------------------------------------- */

static int sky_row_sunctr;   /* 1 when this row can cross the sun/moon square */
static int sky_row_stars;    /* 1 when this row is in the night sky above the horizon */

static uint32_t sky_pixel_color(fix dx, fix dz, int x)
{
    fix r = sky_row_r, g = sky_row_g, b = sky_row_b;
    fix dy = sky_row_dy;
    if (dim) {
        /* Nether sky (lot 0.1.859): deep crimson ceiling, glowing ash haze
         * hugging the horizon, dark and hot smoke banks drifting on the
         * cloud density map, and sparse embers that twinkle. No sun, moon,
         * stars or overworld clouds in the Nether. */
        fix t = dy < 0 ? 0 : dy;
        if (t > FQ) t = FQ;
        int hh = (int)((FQ - t) >> 8);        /* 256 at the horizon, 0 overhead */
        int rr = (int)(sky_row_r >> 16), gg = (int)(sky_row_g >> 16), bb = (int)(sky_row_b >> 16);
        {
            int glow = (hh * hh) >> 8;         /* hot band low in the sky */
            rr += (glow * 96) >> 8;
            gg += (glow * 34) >> 8;
            bb += (glow * 9) >> 8;
        }
        uint64_t tb = timer_ticks();
        {
            /* smoke: bilinear sample of the 64x64 cloud density map on an
             * ash plane stretched toward the horizon, slowly swirling */
            fix invh = fdiv((fix)(46 << 16), dy + 9000);
            fix cu = fmul(dx, invh) + (fix)((int64_t)tb * 262);
            fix cv = fmul(dz, invh) - (fix)((int64_t)tb * 110);
            int ix = (int)((cu >> 16) & 63), iz = (int)((cv >> 16) & 63);
            int fx = (int)((cu >> 8) & 255), fz = (int)((cv >> 8) & 255);
            int ix1 = (ix + 1) & 63, iz1 = (iz + 1) & 63;
            int d00 = wcenv_clouds[(iz << 6) | ix], d01 = wcenv_clouds[(iz << 6) | ix1];
            int d10 = wcenv_clouds[(iz1 << 6) | ix], d11 = wcenv_clouds[(iz1 << 6) | ix1];
            int d = ((d00 * (256 - fx) + d01 * fx) * (256 - fz) +
                     (d10 * (256 - fx) + d11 * fx) * fz) >> 16;
            int hot = d - 96;
            if (hot > 0) {
                int k = (hot * (hh + 40)) >> 8;       /* hot smoke, brighter low */
                rr += (k * 150) >> 8; gg += (k * 46) >> 8; bb += (k * 12) >> 8;
            } else {
                int c = (-hot * 72) >> 8;             /* dark smoke banks */
                rr -= (rr * c) >> 8; gg -= (gg * c) >> 8; bb -= (bb * c) >> 8;
            }
        }
        {
            /* embers: sparse glowing flecks, twinkling and rising slowly */
            uint32_t ph = (uint32_t)(tb & 15);
            uint32_t e = hash_u32((uint32_t)(dx >> 8), (uint32_t)(dz >> 8) + ph * 71,
                                  (uint32_t)(dy >> 8), 0x51ED270Bu);
            if ((e & 511) < 6) {
                int eb = 140 + (int)((e >> 24) & 115);
                rr += eb; gg += (eb * 3) >> 3; bb += eb >> 3;
            }
        }
        if (rr > 255) rr = 255;
        if (gg > 255) gg = 255;
        if (bb > 255) bb = 255;
        return pack_rgb(rr, gg, bb);
    }
    if (sky_row_sunctr) {
        fix dot = sky_row_sun0 + ((x * sky_row_dsun) >> 7);
        if (sun_dy > 0) {
            if (dot > 63000) {
                fix ra = fmul(dx, sun_ax) + fmul(dy, sun_ay) + fmul(dz, sun_az);
                fix rb = fmul(dx, sun_bx) + fmul(dy, sun_by) + fmul(dz, sun_bz);
                if (ra > -4800 && ra < 4800 && rb > -4800 && rb < 4800) {
                    /* sun sprite: wcenv_sun (bright core of sun.png), 32x32 */
                    int su = (int)(((int64_t)(ra + 4800) * WCENV_SUN_W) / 9600);
                    int sv = (int)(((int64_t)(rb + 4800) * WCENV_SUN_H) / 9600);
                    if (su < 0) su = 0;
                    if (su >= WCENV_SUN_W) su = WCENV_SUN_W - 1;
                    if (sv < 0) sv = 0;
                    if (sv >= WCENV_SUN_H) sv = WCENV_SUN_H - 1;
                    uint32_t t = wcenv_sun[sv * WCENV_SUN_W + su];
                    r = (int)((t >> 16) & 255) << 16;
                    g = (int)((t >> 8) & 255) << 16;
                    b = (int)(t & 255) << 16;
                } else if (ra > -8200 && ra < 8200 && rb > -8200 && rb < 8200) {
                    /* halo: full sun.png (wcenv_sun_glow, core + halo) added
                     * to the sky; its black corners add nothing, so the halo
                     * fades out with no visible square edge */
                    int gu = (int)(((int64_t)(ra + 8200) * WCENV_SUN_W) / 16400);
                    int gv = (int)(((int64_t)(rb + 8200) * WCENV_SUN_H) / 16400);
                    if (gu < 0) gu = 0;
                    if (gu >= WCENV_SUN_W) gu = WCENV_SUN_W - 1;
                    if (gv < 0) gv = 0;
                    if (gv >= WCENV_SUN_H) gv = WCENV_SUN_H - 1;
                    uint32_t t = wcenv_sun_glow[gv * WCENV_SUN_W + gu];
                    r += (int)((t >> 16) & 255) << 16;
                    g += (int)((t >> 8) & 255) << 16;
                    b += (int)(t & 255) << 16;
                    if (r > 255 << 16) r = 255 << 16;
                    if (g > 255 << 16) g = 255 << 16;
                    if (b > 255 << 16) b = 255 << 16;
                }
            }
        } else if (dot < -63000) {
            fix ra = fmul(dx, sun_ax) + fmul(dy, sun_ay) + fmul(dz, sun_az);
            fix rb = fmul(dx, sun_bx) + fmul(dy, sun_by) + fmul(dz, sun_bz);
            if (ra > -4300 && ra < 4300 && rb > -4300 && rb < 4300) {
                /* moon sprite: wcenv_moon (full moon face of moon_phases.png) */
                int mu = (int)(((int64_t)(ra + 4300) * WCENV_MOON_W) / 8600);
                int mv = (int)(((int64_t)(rb + 4300) * WCENV_MOON_H) / 8600);
                if (mu < 0) mu = 0;
                if (mu >= WCENV_MOON_W) mu = WCENV_MOON_W - 1;
                if (mv < 0) mv = 0;
                if (mv >= WCENV_MOON_H) mv = WCENV_MOON_H - 1;
                uint32_t t = wcenv_moon[mv * WCENV_MOON_W + mu];
                r = (int)((t >> 16) & 255) << 16;
                g = (int)((t >> 8) & 255) << 16;
                b = (int)(t & 255) << 16;
            }
        }
    }
    if (sky_row_fade) {
        /* clouds: bilinear sample of the 64x64 density map (soft edges, no
         * blocky texels), drifting with cloud_x/cloud_z; the +X neighbour
         * gives a light gradient for the cloud shading */
        fix cu = sky_row_cx0 + ((x * sky_row_dcx) >> 7);
        fix cv = sky_row_cz0 + ((x * sky_row_dcz) >> 7);
        int ix = (int)((cu >> 16) & 63), iz = (int)((cv >> 16) & 63);
        int fx = (int)((cu >> 8) & 255), fz = (int)((cv >> 8) & 255);
        int ix1 = (ix + 1) & 63, iz1 = (iz + 1) & 63;
        int d00 = wcenv_clouds[(iz << 6) | ix], d01 = wcenv_clouds[(iz << 6) | ix1];
        int d10 = wcenv_clouds[(iz1 << 6) | ix], d11 = wcenv_clouds[(iz1 << 6) | ix1];
        int d = ((d00 * (256 - fx) + d01 * fx) * (256 - fz) +
                 (d10 * (256 - fx) + d11 * fx) * fz) >> 16;
        if (d > 120) {
            int al = (d - 120) * 7;
            if (al > 225) al = 225;
            al = (al * sky_row_fade) >> 8;
            int e = d01 + d10;
            int lv = d - (e >> 1);
            int sh = 210 + (lv > 0 ? lv / 2 : lv / 4);
            if (sh < 150) sh = 150;
            if (sh > 255) sh = 255;
            fix cr = (fix)sh * (cloud_cr >> 8), cg = (fix)sh * (cloud_cg >> 8), cb = (fix)sh * (cloud_cb >> 8);
            r += (((cr - r) >> 8) * al);
            g += (((cg - g) >> 8) * al);
            b += (((cb - b) >> 8) * al);
        }
    }
    if (sky_row_stars) {
        /* star map: wcenv_stars (end_sky.png), 64x64, fixed on the sky dome */
        int su = (int)((uint32_t)(dx >> 10) & (WCENV_STAR_W - 1));
        int sv = (int)((((uint32_t)(dz >> 10)) + (uint32_t)(dy >> 11)) & (WCENV_STAR_H - 1));
        if (wcenv_stars[sv * WCENV_STAR_W + su] > 165) { r = 224 << 16; g = 224 << 16; b = 238 << 16; }
    }
    return pack_rgb(r >> 16, g >> 16, b >> 16);
}

/* ---- perspective voxel rasterizer -------------------------------------- */
#define NEAR_Q 3277          /* near clipping plane: 0.05 block in Q16 */
#define GUARD_PX 12          /* screen guard band (pixels) around the view */

static fix cam_focal_q;      /* focal length in Q16 pixels */
static fix cam_rx, cam_rz, cam_ux, cam_uy, cam_uz, cam_fx, cam_fy, cam_fz;
static fix cam_ox, cam_oy, cam_oz;
static fix r_limx, r_tanh;      /* frustum side limits: |x| <= z*limx, |y| <= z*tanh */
static int r_maxd;              /* view distance in blocks */

struct cpoly { fix x, y, z, u, v; };
struct pvert { int64_t sx, sy; fix invz, tu, tv; };
struct svert { int32_t x, y; fix invz, tu, tv; };

struct fcorner { int8_t dx, dy, dz; uint8_t u, v; };
static const struct fcorner fcorn[8][4] = {
    /* +X */ { {1,1,1,0,0}, {1,0,1,0,1}, {1,0,0,1,1}, {1,1,0,1,0} },
    /* -X */ { {0,1,0,0,0}, {0,0,0,0,1}, {0,0,1,1,1}, {0,1,1,1,0} },
    /* +Y */ { {0,1,0,0,0}, {0,1,1,0,1}, {1,1,1,1,1}, {1,1,0,1,0} },
    /* -Y */ { {0,0,1,0,0}, {0,0,0,0,1}, {1,0,0,1,1}, {1,0,1,1,0} },
    /* +Z */ { {0,1,1,0,0}, {0,0,1,0,1}, {1,0,1,1,1}, {1,1,1,1,0} },
    /* -Z */ { {1,1,0,0,0}, {1,0,0,0,1}, {0,0,0,1,1}, {0,1,0,1,0} },
    /* diagonal A (x = z) */ { {0,1,0,0,0}, {0,0,0,0,1}, {1,0,1,1,1}, {1,1,1,1,0} },
    /* diagonal B (x + z = 1) */ { {1,1,0,0,0}, {1,0,0,0,1}, {0,0,1,1,1}, {0,1,1,1,0} },
};

static int clip_near(const struct cpoly *in, int n, struct cpoly *out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const struct cpoly *a = &in[i], *b = &in[(i + 1) % n];
        int ina = a->z >= NEAR_Q, inb = b->z >= NEAR_Q;
        if (ina) out[m++] = *a;
        if (ina != inb) {
            int64_t dz = (int64_t)b->z - a->z;
            if (dz != 0) {
                int64_t t = (((int64_t)NEAR_Q - a->z) << 16) / dz;
                struct cpoly c;
                c.x = a->x + (fix)((((int64_t)b->x - a->x) * t) >> 16);
                c.y = a->y + (fix)((((int64_t)b->y - a->y) * t) >> 16);
                c.z = NEAR_Q;
                c.u = a->u + (fix)((((int64_t)b->u - a->u) * t) >> 16);
                c.v = a->v + (fix)((((int64_t)b->v - a->v) * t) >> 16);
                out[m++] = c;
            }
        }
    }
    return m;
}

/* Clip a screen-space polygon against one rectangle side. axis 0 = x, 1 = y;
 * keep = (coord <= bound) when keep_lt, else (coord >= bound). */
static int clip_side(const struct pvert *in, int n, struct pvert *out,
                     int axis, int64_t bound, int keep_lt)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const struct pvert *a = &in[i], *b = &in[(i + 1) % n];
        int64_t ca = axis ? a->sy : a->sx, cb = axis ? b->sy : b->sx;
        int ina = keep_lt ? (ca <= bound) : (ca >= bound);
        int inb = keep_lt ? (cb <= bound) : (cb >= bound);
        if (ina) out[m++] = *a;
        if (ina != inb) {
            int64_t d = cb - ca;
            if (d != 0) {
                int64_t t = ((bound - ca) << 16) / d;
                struct pvert c;
                c.sx = a->sx + (((b->sx - a->sx) * t) >> 16);
                c.sy = a->sy + (((b->sy - a->sy) * t) >> 16);
                if (axis == 0) c.sx = bound; else c.sy = bound;
                c.invz = a->invz + (fix)((((int64_t)b->invz - a->invz) * t) >> 16);
                c.tu = a->tu + (fix)((((int64_t)b->tu - a->tu) * t) >> 16);
                c.tv = a->tv + (fix)((((int64_t)b->tv - a->tv) * t) >> 16);
                out[m++] = c;
            }
        }
    }
    return m;
}

/* Per-face state for the rasterizer (set by draw_face, read by raster_tri). */
static const uint32_t *r_tex;
static int r_tile;         /* atlas tile of r_tex, selects the mip chain */

/* Mip level pointer of a 16x16 tile (level 0 = 16x16, 1 = 8x8, 2 = 4x4,
 * 3 = 2x2, 4 = 1x1 averaged texel). */
static inline const uint32_t *mip_level(int t, int lv)
{
    if (lv <= 0) return tex_atlas[t];
    if (lv == 1) return tex_m1[t];
    if (lv == 2) return tex_m2[t];
    if (lv == 3) return tex_m3[t];
    return tex_m4[t];
}

/* Bilinear sample of one mip level of a 16x16 tile. tu and tv are Q8 texel
 * coordinates in the 16x16 base tile (0..16*256): the level position is
 * tu * n / 16 in Q8, so every level samples the same point of the tile. */
static inline __attribute__((always_inline)) uint32_t bilin_lv(const uint32_t *mt, int lv, int32_t tu, int32_t tv)
{
    int n = 16 >> lv;                    /* texels per side at this level */
    int sh = 4 - lv;
    int32_t fx = (tu * n) >> 4;          /* Q8 position in level texels */
    int32_t fy = (tv * n) >> 4;
    int x0 = (fx >> 8) & (n - 1), y0 = (fy >> 8) & (n - 1);
    int x1 = (x0 + 1) & (n - 1), y1 = (y0 + 1) & (n - 1);
    int ax = fx & 255, ay = fy & 255;
    uint32_t c00 = mt[(y0 << sh) | x0], c01 = mt[(y0 << sh) | x1];
    uint32_t c10 = mt[(y1 << sh) | x0], c11 = mt[(y1 << sh) | x1];
    /* three lerps per channel (a + ((b - a) * t >> 8)) instead of the four
     * weighted products: 9 multiplies instead of 18 (lot 0.1.859) */
    int t00 = (int)((c00 >> 16) & 255), t01 = (int)((c01 >> 16) & 255);
    int t10 = (int)((c10 >> 16) & 255), t11 = (int)((c11 >> 16) & 255);
    int r0 = t00 + (((t01 - t00) * ax) >> 8), r1 = t10 + (((t11 - t10) * ax) >> 8);
    int rr = r0 + (((r1 - r0) * ay) >> 8);
    t00 = (int)((c00 >> 8) & 255); t01 = (int)((c01 >> 8) & 255);
    t10 = (int)((c10 >> 8) & 255); t11 = (int)((c11 >> 8) & 255);
    r0 = t00 + (((t01 - t00) * ax) >> 8); r1 = t10 + (((t11 - t10) * ax) >> 8);
    int gg = r0 + (((r1 - r0) * ay) >> 8);
    t00 = (int)(c00 & 255); t01 = (int)(c01 & 255);
    t10 = (int)(c10 & 255); t11 = (int)(c11 & 255);
    r0 = t00 + (((t01 - t00) * ax) >> 8); r1 = t10 + (((t11 - t10) * ax) >> 8);
    int bb = r0 + (((r1 - r0) * ay) >> 8);
    if (rr < 0) rr = 0;
    if (gg < 0) gg = 0;
    if (bb < 0) bb = 0;
    uint32_t tc = ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
    return tc ? tc : 1;
}

/* Reciprocal table for the pixel loop: z_Q8 = 256 * 65536 / ciz, linear
 * interpolation over 64-unit steps (relative error below 0.01%). It turns
 * 1/z into three 32-bit multiplies per pixel: no 64-bit multiply and no
 * division in the hot loop, which is what keeps a native 818x581 frame
 * inside the frame budget of the emulated CPU. */
#define RCPSH 6
#define RCPSZ 20600
static uint32_t rcptab[RCPSZ];
static int rcptab_ok;
static void rcp8_init(void)
{
    if (rcptab_ok) return;
    rcptab_ok = 1;
    for (int i = 1; i < RCPSZ; i++) rcptab[i] = 16777216u / ((uint32_t)i << RCPSH);
}
static int r_m, r_cut, r_small, r_fast;   /* r_small: 16x16 sprite; r_fast: fast filter tier */
/* lot 0.1.859: r_alpha_tex reads the per-texel alpha (red channel) of the
 * shadow blob; r_soft forces the bilinear sample for that blob */
static int r_alpha_tex, r_soft;
/* lot 0.1.859: SSAA tier: one bilinear tap at the footprint mip (see the
 * filter in raster_tri); set by render_world when supersampling is active */
static int r_ssaa_tier;
static fix r_fogstart, r_fogk;
static fix r_fogstart0, r_fogk0, r_fogmaxt;   /* base fog, before height tuning */
static int r_fog_on, r_fr, r_fg, r_fb;
/* lot 0.1.886: smooth lighting (Minecraft-style): the 4 corner light factors
 * of the face (Q8 relative to the face centre brightness) are interpolated
 * across the face in the rasterizer, with ambient occlusion at the corners */
static int r_smooth;
static int r_s00, r_s10, r_s01, r_s11;
/* lot 0.1.934: per-face light colour (Q8, 256 = neutral): cool sky light and
 * warm torch/lava light tint the face channels; the corner smoothing above
 * still scales the intensity. Reset to 256 by every non-face primitive. */
static int r_lr = 256, r_lg = 256, r_lb = 256;
/* lot 0.1.707: per-face colour tint (biome greens), water sky reflection
 * weight and colour (0..256) */
static int r_tint_r = 256, r_tint_g = 256, r_tint_b = 256;
static int r_refl, r_rl_r, r_rl_g, r_rl_b;


static void raster_tri(struct svert a, struct svert b, struct svert c)
{
    /* lot 0.1.859: water and lava tiles scroll: a continuous coordinate
     * offset (Q8 texel units, one tile = 4096) is added after the
     * perspective divide, so the texture wraps seamlessly inside its 16x16
     * tile while every sampling branch stays unchanged. The 8-frame morph
     * stays on top (atlas frame swap in render_world). */
    int32_t sou = 0, sov = 0;
    if (r_tile == T_WATER || r_tile == T_LAVA) {
        uint64_t tk = timer_ticks();
        if (r_tile == T_WATER) {
            sou = (int32_t)((tk * 9) & 4095);       /* slight sideways drift */
            sov = (int32_t)((tk * 34) & 4095);      /* 13.3 texels/s down */
        } else {
            sou = (int32_t)((tk * 5) & 4095);
            sov = (int32_t)((tk * 17) & 4095);      /* lava flows at half speed */
        }
    }
    if (b.y < a.y) { struct svert t = a; a = b; b = t; }
    if (c.y < b.y) { struct svert t = b; b = c; c = t; }
    if (b.y < a.y) { struct svert t = a; a = b; b = t; }
    int y0 = a.y, y1 = b.y, y2 = c.y;
    if (y2 == y0) return;
    int64_t dyac = (int64_t)y2 - y0;
    int64_t sx_ac = (((int64_t)c.x - a.x) << 16) / dyac;
    int64_t si_ac = (((int64_t)c.invz - a.invz) << 16) / dyac;
    int64_t su_ac = (((int64_t)c.tu - a.tu) << 16) / dyac;
    int64_t sv_ac = (((int64_t)c.tv - a.tv) << 16) / dyac;
    int64_t dyab = (int64_t)y1 - y0;
    int64_t sx_ab = dyab > 0 ? (((int64_t)b.x - a.x) << 16) / dyab : 0;
    int64_t si_ab = dyab > 0 ? (((int64_t)b.invz - a.invz) << 16) / dyab : 0;
    int64_t su_ab = dyab > 0 ? (((int64_t)b.tu - a.tu) << 16) / dyab : 0;
    int64_t sv_ab = dyab > 0 ? (((int64_t)b.tv - a.tv) << 16) / dyab : 0;
    int64_t dybc = (int64_t)y2 - y1;
    int64_t sx_bc = dybc > 0 ? (((int64_t)c.x - b.x) << 16) / dybc : 0;
    int64_t si_bc = dybc > 0 ? (((int64_t)c.invz - b.invz) << 16) / dybc : 0;
    int64_t su_bc = dybc > 0 ? (((int64_t)c.tu - b.tu) << 16) / dybc : 0;
    int64_t sv_bc = dybc > 0 ? (((int64_t)c.tv - b.tv) << 16) / dybc : 0;

    int ry0 = (y0 + 32768) >> 16;
    int ry1 = (y2 - 32768) >> 16;
    if (ry0 < 0) ry0 = 0;
    if (ry1 > view_rh - 1) ry1 = view_rh - 1;
    /* texture gradient along y at the left (ac) and right (ab or bc) edge:
     * used for the anisotropic footprint (see the pixel loop) */
    int32_t say = (int32_t)su_ac, sby = 0, svay = (int32_t)sv_ac, svby = 0;

    for (int ry = ry0; ry <= ry1; ry++) {
        int64_t yc = ((int64_t)ry << 16) + 32768;
        int64_t d0 = yc - y0;
        int64_t xa = (int64_t)a.x + ((sx_ac * d0) >> 16);
        int64_t ia = (int64_t)a.invz + ((si_ac * d0) >> 16);
        int64_t ua = (int64_t)a.tu + ((su_ac * d0) >> 16);
        int64_t va = (int64_t)a.tv + ((sv_ac * d0) >> 16);
        int64_t xb, ib, ub, vb;
        if (yc < (int64_t)y1) {
            xb = (int64_t)a.x + ((sx_ab * d0) >> 16);
            ib = (int64_t)a.invz + ((si_ab * d0) >> 16);
            ub = (int64_t)a.tu + ((su_ab * d0) >> 16);
            vb = (int64_t)a.tv + ((sv_ab * d0) >> 16);
            sby = (int32_t)su_ab; svby = (int32_t)sv_ab;
        } else {
            int64_t d1 = yc - y1;
            xb = (int64_t)b.x + ((sx_bc * d1) >> 16);
            ib = (int64_t)b.invz + ((si_bc * d1) >> 16);
            ub = (int64_t)b.tu + ((su_bc * d1) >> 16);
            vb = (int64_t)b.tv + ((sv_bc * d1) >> 16);
            sby = (int32_t)su_bc; svby = (int32_t)sv_bc;
        }
        int64_t xl = xa, xr = xb, il = ia, ir = ib, ul = ua, ur = ub, vl = va, vr = vb;
        int32_t syl = say, syr = sby, svyl = svay, svyr = svby;
        if (xa > xb) {
            xl = xb; xr = xa; il = ib; ir = ia; ul = ub; ur = ua; vl = vb; vr = va;
            syl = sby; syr = say; svyl = svby; svyr = svay;
        }
        int px0 = (int)((xl + 65535) >> 16);
        int px1 = (int)(xr >> 16);
        if (px0 < 0) px0 = 0;
        if (px1 > view_rw - 1) px1 = view_rw - 1;
        if (px0 > px1) continue;
        int64_t dx = xr - xl;
        if (dx <= 0) dx = 1;
        if (dx > 0x3fffffff) dx = 0x3fffffff;
        fix inv_dx = rcp16((fix)dx);            /* Q16: 65536 / dx */
        int64_t di = fmul((fix)(ir - il), inv_dx);
        int64_t du = fmul((fix)(ur - ul), inv_dx);
        int64_t dv = fmul((fix)(vr - vl), inv_dx);
        int64_t off = (((int64_t)px0 << 16) + 32768) - xl;
        int32_t ciz = (int32_t)(il + ((di * off) >> 16));
        int32_t ctu = (int32_t)(ul + ((du * off) >> 16));
        int32_t ctv = (int32_t)(vl + ((dv * off) >> 16));
        int32_t di32 = (int32_t)di, du32 = (int32_t)du, dv32 = (int32_t)dv;
        /* weight of the right edge at the first pixel, Q16; step per pixel */
        int32_t cw = (int32_t)(((int64_t)off * inv_dx) >> 16);
        int32_t dw32 = (int32_t)inv_dx;
        int32_t dsy = syr - syl, dsvy = svyr - svyl;
        int row = ry * view_rw;
        uint32_t *zrow = &view_zb[row];
        uint32_t *frow = &view_fb[row];
        int fog_on = r_fog_on, fogst = r_fogstart >> 8, fogk = r_fogk >> 8;
        int rm = r_m, rcut = r_cut, rblend = r_blend;
        int rt_r = r_tint_r, rt_g = r_tint_g, rt_b = r_tint_b, rrefl = r_refl;
        int rl_r = r_rl_r, rl_g = r_rl_g, rl_b = r_rl_b;
        int ralpha = r_alpha_tex, rsoft = r_soft, rsup = r_ssaa_tier;
        int32_t stu = du32 < 0 ? -du32 : du32, stv = dv32 < 0 ? -dv32 : dv32;
        int32_t tstep = (stu > stv ? stu : stv) >> 8;   /* texture step, per pixel */
        int rtl = r_tile;
        int rsmooth = r_smooth, s00 = r_s00, s01 = r_s01, s10 = r_s10, s11 = r_s11;
        int rcol_r = r_lr, rcol_g = r_lg, rcol_b = r_lb;
        for (int px = px0; px <= px1; px++) {
            if (ciz > 0) {
                uint32_t *zp = &zrow[px];
                if ((uint32_t)ciz > *zp) {
                    uint32_t zi = (uint32_t)ciz >> RCPSH;
                    if (zi < 1) zi = 1;
                    if (zi > RCPSZ - 2) zi = RCPSZ - 2;
                    int frac = ciz & ((1 << RCPSH) - 1);
                    int32_t zq8 = (int32_t)rcptab[zi] - (((int32_t)(rcptab[zi] - rcptab[zi + 1]) * frac) >> RCPSH);
                    int32_t tu = (((ctu >> 8) * zq8) >> 8) + sou;
                    int32_t tv = (((ctv >> 8) * zq8) >> 8) + sov;
                    uint32_t tc;
                    /* Footprint of one rendered pixel in the 16x16 tile:
                     * tsx along x (known from du/dv), tsy along y (from the
                     * interpolated du/dy, dv/dy), in texels. Filtering:
                     * bilinear inside each level of the 5-level mip chain
                     * (16, 8, 4, 2, 1), trilinear blend between the two
                     * neighbouring levels; the full tier adds four bilinear
                     * taps along the LONG axis at the mip of the SHORT axis
                     * when the footprint is stretched 3:1 or more (4x
                     * anisotropic filtering). Cut-out tiles and 16x16 sprites
                     * stay on nearest so their transparent texels stay clean. */
                    if (r_small) {
                        tc = r_tex[(((tv >> 8) & 15) << 4) | ((tu >> 8) & 15)];
                    } else if (rcut) {
                        tc = r_tex[(((tv >> 8) & 15) << 4) | ((tu >> 8) & 15)];
                    } else {
                        int tsx = (int)(((int64_t)tstep * zq8) >> 14);
                        int32_t duy = syl + (int32_t)fmul((fix)cw, (fix)dsy);
                        int32_t dvy = svyl + (int32_t)fmul((fix)cw, (fix)dsvy);
                        int32_t suy = duy < 0 ? -duy : duy, svy = dvy < 0 ? -dvy : dvy;
                        int32_t tstepy = (suy > svy ? suy : svy) >> 8;
                        int tsy = (int)(((int64_t)tstepy * zq8) >> 14);
                        int tsmin = tsx < tsy ? tsx : tsy, tsmax = tsx > tsy ? tsx : tsy;
                        if (tsmax < 1) {
                            /* magnified tile: one texel per pixel or more,
                             * nearest keeps the 16x16 pixel art crisp, exactly
                             * like Minecraft close up */
                            tc = r_tex[(((tv >> 8) & 15) << 4) | ((tu >> 8) & 15)];
                        } else if (r_fast) {
                            /* fast tier (edge-filter AA, low-end host):
                             * nearest texel of the mip of the footprint
                             * (16x16 at 1:1, then 8x8, 4x4, 2x2, 1x1):
                             * crisp pixel art close up like Minecraft with
                             * mipmaps, already-averaged far texels, one load
                             * per pixel and no anisotropic taps, which keeps
                             * the frame rate on the emulated CPU. */
                            int lv = tsmax < 2 ? 0 : tsmax < 4 ? 1 : tsmax < 8 ? 2 :
                                     tsmax < 16 ? 3 : 4;
                            int msk = (16 >> lv) - 1;
                            tc = mip_level(rtl, lv)[((tv >> (8 + lv)) & msk) |
                                                    (((tu >> (8 + lv)) & msk) << (4 - lv))];
                        } else if (tsmax < 2) {
                            /* full tier up to 2 texels per pixel: nearest texel
                             * of the 16x16 tile keeps the pixel art sharp like
                             * Minecraft instead of bilinear smearing it */
                            tc = r_tex[(((tv >> 8) & 15) << 4) | ((tu >> 8) & 15)];
                        } else if (rsup) {
                            /* SSAA tier (lot 0.1.859): 2x supersampling already
                             * averages 4 samples per output pixel, so a single
                             * bilinear tap at the mip of the footprint gives
                             * the same final detail as the trilinear + 4x
                             * anisotropic path (which stays for the FXAA/auto
                             * path) for a fraction of the per-pixel work; the
                             * render profile shows the rasterizer is ~85% of
                             * an SSAA frame. Lot 0.1.886: the mip now starts at
                             * 16x16 (level 0) as soon as the footprint reaches
                             * one texel per pixel instead of jumping to the 8x8
                             * level, so 1 to 2 texel/pixel faces keep the full
                             * 16x16 detail with bilinear edges (sharper, like
                             * Minecraft mipmapped textures). */
                            int lv = tsmax < 2 ? 0 : tsmax < 4 ? 1 : tsmax < 8 ? 2 :
                                     tsmax < 16 ? 3 : 4;
                            tc = bilin_lv(mip_level(rtl, lv), lv, tu, tv);
                        } else if (tsmin > 0 && tsmax >= 3 * tsmin && tsmax >= 4) {
                            /* anisotropic 4x: mip of the short axis, 4 bilinear
                             * taps along the long axis at +-1/8 and +-3/8 of
                             * the pixel step */
                            int lv = tsmin < 2 ? 0 : tsmin < 4 ? 1 : tsmin < 8 ? 2 :
                                     tsmin < 16 ? 3 : 4;
                            const uint32_t *mt = mip_level(rtl, lv);
                            int32_t sx_ = (int32_t)(((int64_t)(tsx >= tsy ? du32 : duy) * zq8) >> 16);
                            int32_t sy_ = (int32_t)(((int64_t)(tsx >= tsy ? dv32 : dvy) * zq8) >> 16);
                            int32_t ox = sx_ >> 3, oy = sy_ >> 3;
                            uint32_t c0 = bilin_lv(mt, lv, tu - 3 * ox, tv - 3 * oy);
                            uint32_t c1 = bilin_lv(mt, lv, tu - ox, tv - oy);
                            uint32_t c2 = bilin_lv(mt, lv, tu + ox, tv + oy);
                            uint32_t c3 = bilin_lv(mt, lv, tu + 3 * ox, tv + 3 * oy);
                            int r_ = (int)((c0 >> 16) & 255) + (int)((c1 >> 16) & 255) + (int)((c2 >> 16) & 255) + (int)((c3 >> 16) & 255);
                            int g_ = (int)((c0 >> 8) & 255) + (int)((c1 >> 8) & 255) + (int)((c2 >> 8) & 255) + (int)((c3 >> 8) & 255);
                            int b_ = (int)(c0 & 255) + (int)(c1 & 255) + (int)(c2 & 255) + (int)(c3 & 255);
                            tc = ((uint32_t)(r_ >> 2) << 16) | ((uint32_t)(g_ >> 2) << 8) | (uint32_t)(b_ >> 2);
                        } else {
                            /* full tier: bilinear inside each level of the
                             * 5-level mip chain (16, 8, 4, 2, 1), trilinear
                             * blend between the two neighbouring levels */
                            int lv = tsmax < 2 ? 0 : tsmax < 4 ? 1 : tsmax < 8 ? 2 :
                                     tsmax < 16 ? 3 : 4;
                            if (lv == 4) {
                                tc = mip_level(rtl, 4)[0];
                            } else {
                                int w = tsmax < 2 ? ((tsmax - 1) << 8) : (((tsmax - (1 << lv)) << 8) >> lv);
                                if (w < 42) {
                                    tc = bilin_lv(mip_level(rtl, lv), lv, tu, tv);
                                } else if (w > 214) {
                                    tc = bilin_lv(mip_level(rtl, lv + 1), lv + 1, tu, tv);
                                } else {
                                    uint32_t c0 = bilin_lv(mip_level(rtl, lv), lv, tu, tv);
                                    uint32_t c1 = bilin_lv(mip_level(rtl, lv + 1), lv + 1, tu, tv);
                                    int iw = 256 - w;
                                    int r_ = ((int)((c0 >> 16) & 255) * iw + (int)((c1 >> 16) & 255) * w) >> 8;
                                    int g_ = ((int)((c0 >> 8) & 255) * iw + (int)((c1 >> 8) & 255) * w) >> 8;
                                    int b_ = ((int)(c0 & 255) * iw + (int)(c1 & 255) * w) >> 8;
                                    tc = ((uint32_t)r_ << 16) | ((uint32_t)g_ << 8) | (uint32_t)b_;
                                }
                            }
                        }
                    }
                    if (rsoft) tc = bilin_lv(r_tex, 0, tu, tv);
                    if (rcut && tc == 0) { ciz += di32; ctu += du32; ctv += dv32; cw += dw32; continue; }
                    int mm = rm;
                    if (rsmooth) {
                        /* bilinear corner-light factor across the face */
                        int32_t fu = tu - sou, fv = tv - sov;
                        if (fu < 0) fu = 0; else if (fu > 4096) fu = 4096;
                        if (fv < 0) fv = 0; else if (fv > 4096) fv = 4096;
                        int ra = s00 + (((s10 - s00) * fu) >> 12);
                        int rb = s01 + (((s11 - s01) * fu) >> 12);
                        int lf = ra + (((rb - ra) * fv) >> 12);
                        if (lf < 0) lf = 0;
                        if (lf > 512) lf = 512;
                        mm = (rm * lf) >> 8;
                    }
                    int r = (int)(((tc >> 16) & 255) * mm) >> 8;
                    int g = (int)(((tc >> 8) & 255) * mm) >> 8;
                    int b = (int)((tc & 255) * mm) >> 8;
                    /* lot 0.1.934: per-face light colour (cool sky, warm block) */
                    r = (r * rcol_r) >> 8; if (r > 255) r = 255;
                    g = (g * rcol_g) >> 8; if (g > 255) g = 255;
                    b = (b * rcol_b) >> 8; if (b > 255) b = 255;
                    if (rt_r != 256 || rt_g != 256 || rt_b != 256) {
                        r = (r * rt_r) >> 8; if (r > 255) r = 255;
                        g = (g * rt_g) >> 8; if (g > 255) g = 255;
                        b = (b * rt_b) >> 8; if (b > 255) b = 255;
                    }
                    if (fog_on && zq8 > fogst) {
                        int f = (int)(((int64_t)(zq8 - fogst) * fogk) >> 8);
                        if (f > 256) f = 256;
                        /* smoothstep distance fog: gentle start near the
                         * player, smooth arrival into the horizon colour */
                        f = (f * f * (384 - f)) >> 15;
                        r += ((r_fr - r) * f) >> 8;
                        g += ((r_fg - g) * f) >> 8;
                        b += ((r_fb - b) * f) >> 8;
                    }
                    if (rrefl) {
                        /* water reflection: sky and horizon colour mixed in
                         * by the grazing weight of the face (Fresnel-like) */
                        r += ((rl_r - r) * rrefl) >> 8;
                        g += ((rl_g - g) * rrefl) >> 8;
                        b += ((rl_b - b) * rrefl) >> 8;
                    }
                    if (rblend) {
                        /* water / lava pass: blend over what is already
                         * there, do not write the block z-buffer; view_lzb
                         * keeps the depth of the nearest liquid blended at
                         * this pixel, so a fragment that arrives behind it
                         * (out of order) is refused: a farther liquid face
                         * is never drawn over a nearer one */
                        uint32_t *lzp = &view_lzb[row + px];
                        if ((uint32_t)ciz <= *lzp) { ciz += di32; ctu += du32; ctv += dv32; cw += dw32; continue; }
                        uint32_t dst = frow[px];
                        int bl = rblend;
                        if (ralpha) {
                            /* soft shadow blob: per-texel alpha (red channel) */
                            bl = (bl * (int)((tc >> 16) & 255)) >> 8;
                            if (bl <= 0) { ciz += di32; ctu += du32; ctv += dv32; cw += dw32; continue; }
                        }
                        int ia = 256 - bl;
                        r = (r * bl + (int)((dst >> 16) & 255) * ia) >> 8;
                        g = (g * bl + (int)((dst >> 8) & 255) * ia) >> 8;
                        b = (b * bl + (int)(dst & 255) * ia) >> 8;
                        *lzp = (uint32_t)ciz;
                    } else {
                        *zp = (uint32_t)ciz;
                    }
                    frow[px] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
            }
            ciz += di32; ctu += du32; ctv += dv32; cw += dw32;
        }
    }
}

/* Soft sun shadow (lot 0.1.859): 6 rays in a wider disc around the cell; a
 * ray that meets a blocker after i half-block steps contributes a weight
 * that falls with i (a low wall gives a dark core, a high canopy a light
 * penumbra), so block shadows get a smooth distance-softened edge instead
 * of a few hard steps. Glass lets the sun through. */
static int sun_occlusion(int x, int y, int z)
{
    if (sun_dy <= 0) return 0;
    static const int16_t tapx[4] = { 0, 24000, -24000, 0 };
    static const int16_t tapz[4] = { 0, 0, 0, -30000 };
    fix ox0 = (fix)((x << 16) + 32768), oy0 = (fix)((y << 16) + 32768), oz0 = (fix)((z << 16) + 32768);
    fix sx = sun_dx >> 1, sy = sun_dy >> 1, sz = sun_dz >> 1;
    int occ = 0;
    for (int t = 0; t < 4; t++) {
        fix ox = ox0 + (fix)tapx[t], oy = oy0, oz = oz0 + (fix)tapz[t];
        for (int i = 1; i <= 24; i++) {
            ox += sx; oy += sy; oz += sz;
            int bx = ox >> 16, by = oy >> 16, bz = oz >> 16;
            if (by >= WY) break;
            if (by < 0 || bx < 0 || bx >= WX || bz < 0 || bz >= WZ) continue;
            uint8_t b = world[widx(bx, by, bz)];
            if (b != WC_B_AIR && b != WC_B_GLASS && bdef[b].solid) {
                int w = 25 - i;                 /* penumbra: far blockers fade */
                if (w < 2) w = 2;
                occ += w;
                break;
            }
        }
    }
    return occ;                                 /* 0..96 */
}

static const int face_doff[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };

/* Brightness multiplier of a face: direction, day light, per-block variation,
 * directional sun and block shadows. *out_lum gets the sampled light (0..255)
 * so the smooth-light corners can be expressed relative to the face centre. */
static int face_shade_ex(int dir, int blk, int x, int y, int z, int *out_lum)
{
    static const int dirshade[8] = { 153, 153, 256, 128, 204, 204, 232, 232 }; /* +X -X +Y -Y +Z -Z diagonals */
    /* light sampled in the open cell in front of the face: sky light scaled
     * by the time of day plus the warm torch/lava light (see light_sample) */
    const int (*doff)[3] = face_doff;
    int lr, lg, lb;
    if (dir < 6) light_sample(x + doff[dir][0], y + doff[dir][1], z + doff[dir][2], &lr, &lg, &lb);
    else light_sample(x, y, z, &lr, &lg, &lb);
    int lw = lr * 2 + lg * 3 + lb;
    int light = lw / 6;
    if (out_lum) *out_lum = light;
    /* lot 0.1.934: colour of this face's light, relative to its brightness
     * (256 = neutral): cool sky light, warm amber torch/lava light. */
    {
        int d = lw > 0 ? lw : 1;
        r_lr = (int)(((int64_t)lr * 6 * 256) / d);
        r_lg = (int)(((int64_t)lg * 6 * 256) / d);
        r_lb = (int)(((int64_t)lb * 6 * 256) / d);
        if (r_lr < 96) r_lr = 96; else if (r_lr > 640) r_lr = 640;
        if (r_lg < 96) r_lg = 96; else if (r_lg > 640) r_lg = 640;
        if (r_lb < 96) r_lb = 96; else if (r_lb > 640) r_lb = 640;
    }
    int m;
    if (blk == WC_B_TORCH || blk == WC_B_LAVA) m = 256;
    else {
        m = (dirshade[dir] * light) >> 8;
        uint32_t h = hash_u32((uint32_t)x, (uint32_t)y + (uint32_t)(z << 8), (uint32_t)z, 0x9E3779B9u);
        m = (m * (228 + (int)(h & 27))) >> 8;      /* +-6% per block, stays <= 255 */
        int dayf = (int)(day_light >> 16);
        if (dir < 6 && sun_dy > 0 && dayf > 40) {
            int64_t dot = (int64_t)doff[dir][0] * sun_dx + (int64_t)doff[dir][1] * sun_dy +
                          (int64_t)doff[dir][2] * sun_dz;     /* facing the sun > 0, Q16 */
            /* only the sunlit faces need the occlusion rays (a face turned
             * away from the sun already gets the cool 224/256 factor) */
            int occ = dot > 0 ? sun_occlusion(x + doff[dir][0], y + doff[dir][1], z + doff[dir][2]) : 0;
            int occ2 = (occ * 3) >> 1;                   /* 0..144 */
            if (occ) m = (m * (256 - (occ2 >> 1))) >> 8;  /* penumbra: up to 50% shade */
            if (dot > 0) {
                int warm = (int)((dot * (84 - ((occ2 * 15) >> 6))) >> 16);
                if (warm < 0) warm = 0;
                m += (m * warm) >> 8;                        /* sunlit face brighter */
            } else {
                m = (m * 224) >> 8;                          /* facing away: cooler */
            }
        }
        if (m > 255) m = 255;
        if (m < 8) m = 8;
    }
    return m;
}

static int face_shade(int dir, int blk, int x, int y, int z)
{
    return face_shade_ex(dir, blk, x, y, z, 0);
}

/* lot 0.1.886: smooth lighting helpers (Minecraft-style). A face corner
 * averages the light of the 4 non-solid cells that meet at that corner in
 * the open plane of the face, and ambient occlusion darkens a corner that
 * is hemmed in by solid neighbours. Returns a Q8 factor relative to the
 * face centre light (256 = same as the centre). */
static int face_cell_solid(int x, int y, int z)
{
    if (x < 0 || x >= WX || y < 0 || y >= WY || z < 0 || z >= WZ) return 0;
    uint8_t b = world[widx(x, y, z)];
    return b != WC_B_AIR && b != WC_B_GLASS && bdef[b].solid;
}

static int face_cell_lum(int x, int y, int z)
{
    int lr, lg, lb;
    light_sample(x, y, z, &lr, &lg, &lb);
    return (lr * 2 + lg * 3 + lb) / 6;
}

static int face_corner_factor(int bx, int by, int bz, int dir, int k, int center)
{
    static const int ao_lut[4] = { 128, 176, 216, 256 };
    const struct fcorner *c = &fcorn[dir][k];
    int t1x = 0, t1y = 0, t1z = 0, t2x = 0, t2y = 0, t2z = 0;
    if (dir < 2) { t1y = 1; t2z = 1; }
    else if (dir < 4) { t1x = 1; t2z = 1; }
    else { t1x = 1; t2y = 1; }
    int s1 = t1x ? (c->dx ? 1 : -1) : t1y ? (c->dy ? 1 : -1) : (c->dz ? 1 : -1);
    int s2 = t2x ? (c->dx ? 1 : -1) : t2y ? (c->dy ? 1 : -1) : (c->dz ? 1 : -1);
    int ox = s1 * t1x + s2 * t2x;
    int oy = s1 * t1y + s2 * t2y;
    int oz = s1 * t1z + s2 * t2z;
    int cx = bx + face_doff[dir][0], cy = by + face_doff[dir][1], cz = bz + face_doff[dir][2];
    int side1 = face_cell_solid(cx + s1 * t1x, cy + s1 * t1y, cz + s1 * t1z);
    int side2 = face_cell_solid(cx + s2 * t2x, cy + s2 * t2y, cz + s2 * t2z);
    int cornr = face_cell_solid(cx + ox, cy + oy, cz + oz);
    int ao = (side1 && side2) ? 0 : 3 - (side1 + side2 + cornr);
    int sum = 0, n = 0;
    for (int a = 0; a < 2; a++)
        for (int b = 0; b < 2; b++) {
            int x = cx + a * s1 * t1x + b * s2 * t2x;
            int y = cy + a * s1 * t1y + b * s2 * t2y;
            int z = cz + a * s1 * t1z + b * s2 * t2z;
            if (face_cell_solid(x, y, z)) continue;
            sum += face_cell_lum(x, y, z);
            n++;
        }
    int l = n ? sum / n : 0;
    l = (l * ao_lut[ao]) >> 8;
    if (center < 1) center = 1;
    int f = (l << 8) / center;
    if (f > 384) f = 384;
    return f;
}

static void raster_poly(const struct cpoly *cin);

static void draw_face(int bx, int by, int bz, int dir, int blk)
{
    uint8_t b = (uint8_t)blk;
    {
        int dx = bx - (cam_ox >> 16), dy = by - (cam_oy >> 16), dz = bz - (cam_oz >> 16);
        int md = r_maxd + 1;
        if (dx * dx + dy * dy + dz * dz > md * md) return;
    }
    /* quick reject from the face centre: most faces of a visible chunk are
     * behind the camera or outside the view cone. One transform + two plane
     * tests cost far less than transforming and clipping the four corners. */
    {
        fix wx = (fix)((((bx << 16) + 32768)) - cam_ox);
        fix wy = (fix)((((by << 16) + 32768)) - cam_oy);
        fix wz = (fix)((((bz << 16) + 32768)) - cam_oz);
        fix cx = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        fix cy = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        fix cz = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        if (cz < -(FQ + FQ / 2)) return;
        if (cz > 0) {
            fix lx = fmul(cz, r_limx) + FQ;
            fix ly = fmul(cz, r_tanh) + FQ;
            if (cx > lx || cx < -lx || cy > ly || cy < -ly) return;
        }
    }
    int tile;
    if (dir == 2) tile = bdef[b].top;
    else if (dir == 3) tile = bdef[b].bottom;
    else tile = bdef[b].side;
    r_tex = tex_atlas[tile];
    r_tile = tile;
    r_small = 0;
    int face_lum = 0;
    r_m = face_shade_ex(dir, blk, bx, by, bz, &face_lum);
    r_smooth = 0;
    r_cut = (is_plant(blk) || tile == T_LEAVES || tile == T_GLASS) ? 1 : 0;
    r_fog_on = !(blk == WC_B_TORCH || blk == WC_B_LAVA);
    if (r_fog_on) {
        /* height fog: low faces sit in thicker mist, high ones clear earlier */
        fix fs = r_fogstart0;
        if (by <= SEA_LEVEL + 1) fs = fmul(r_fogstart0, 30000);
        else if (by >= SEA_LEVEL + 14) fs = fmul(r_fogstart0, 56000);
        if (fs >= r_fogmaxt) fs = fmul(r_fogmaxt, 30000);
        r_fogstart = fs;
        r_fogk = (fix)(((int64_t)256 << 16) / (r_fogmaxt - fs));
    }
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    if (tile == T_GRASS_TOP || tile == T_LEAVES || tile == T_BIRCH_LEAVES ||
        tile == T_SPRUCE_LEAVES || tile == T_ACACIA_LEAVES) {
        /* biome colour: lush forest greens, dry desert grass, pale snow */
        int bi = (bx >= 0 && bx < WX && bz >= 0 && bz < WZ) ? biome_map[bz * WX + bx] : WC_BIOME_PLAINS;
        if (bi == WC_BIOME_FOREST) { r_tint_r = 200; r_tint_g = 252; r_tint_b = 190; }
        else if (bi == WC_BIOME_DESERT) { r_tint_r = 318; r_tint_g = 278; r_tint_b = 158; }
        else if (bi == WC_BIOME_SNOW) { r_tint_r = 212; r_tint_g = 230; r_tint_b = 252; }
        else if (bi == WC_BIOME_BEACH) { r_tint_r = 268; r_tint_g = 268; r_tint_b = 200; }
        else if (bi == WC_BIOME_OCEAN) { r_tint_r = 204; r_tint_g = 240; r_tint_b = 216; }
    }
    if (blk == WC_B_WATER) {
        /* reflection weight from the grazing angle: top faces seen from near
         * the horizon mirror the sky, side faces reflect a little */
        if (dir == 2) {
            fix sp = cam_fy < 0 ? -cam_fy : cam_fy;
            r_refl = 256 - (int)(sp >> 8);
            if (r_refl < 40) r_refl = 40;
            if (r_refl > 216) r_refl = 216;
        } else r_refl = 32;
    }

    struct cpoly in[4];
    int smooth_ok = dir < 6 && !is_liquid(blk) && blk != WC_B_TORCH &&
                    blk != WC_B_LAVA && face_lum > 0;
    for (int k = 0; k < 4; k++) {
        const struct fcorner *c = &fcorn[dir][k];
        fix wx = (fix)(((bx + c->dx) << 16) - cam_ox);
        fix wy = (fix)(((by + c->dy) << 16) - cam_oy);
        fix wz = (fix)(((bz + c->dz) << 16) - cam_oz);
        in[k].x = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        in[k].y = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        in[k].z = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        /* texel units: the rasterizer maps u, v = 0..16 onto the 16x16 tile
         * (Q8 0..16*256); scaled from 0..1 this way a full face shows the
         * whole texture instead of a single texel */
        in[k].u = (fix)c->u << 20;
        in[k].v = (fix)c->v << 20;
        if (smooth_ok) {
            int f = face_corner_factor(bx, by, bz, dir, k, face_lum);
            if (!c->u && !c->v) r_s00 = f;
            else if (c->u && !c->v) r_s10 = f;
            else if (!c->u && c->v) r_s01 = f;
            else r_s11 = f;
        }
    }
    r_smooth = smooth_ok;
    raster_poly(in);
    r_smooth = 0;
}

/* Rasterize one convex polygon given in camera space (x right, y up, z
 * forward, u/v texture in 0..1): near clip, project, clip to the guard
 * band, then triangle fill with the depth test. Tex, shading, cut-out
 * and fog come from the r_* globals set by the caller. */
static void raster_poly(const struct cpoly *cin)
{
    struct cpoly in[4];
    struct cpoly cl[8];
    for (int k = 0; k < 4; k++) in[k] = cin[k];
    if (in[0].z < NEAR_Q && in[1].z < NEAR_Q && in[2].z < NEAR_Q && in[3].z < NEAR_Q) return;
    {
        /* reject faces fully outside one side of the view frustum */
        int alll = 1, allr = 1, allt = 1, allb = 1, anyneg = 0;
        for (int k = 0; k < 4; k++) {
            if (in[k].z < 0) { anyneg = 1; continue; }
            fix lx = fmul(in[k].z, r_limx) + FQ / 4, ly = fmul(in[k].z, r_tanh) + FQ / 4;
            if (in[k].x <= lx) allr = 0;
            if (in[k].x >= -lx) alll = 0;
            if (in[k].y <= ly) allt = 0;
            if (in[k].y >= -ly) allb = 0;
        }
        if (!anyneg && (alll || allr || allt || allb)) return;
    }
    int n = 4;
    struct cpoly *src = in;
    if (!(in[0].z >= NEAR_Q && in[1].z >= NEAR_Q && in[2].z >= NEAR_Q && in[3].z >= NEAR_Q)) {
        n = clip_near(in, 4, cl);
        src = cl;
        if (n < 3) return;
    }
    struct pvert pv[8], pv2[8];
    for (int i = 0; i < n; i++) {
        fix inv = rcp16(src[i].z);
        fix f = fmul(cam_focal_q, inv);
        pv[i].sx = ((int64_t)view_rw << 15) + (((int64_t)src[i].x * f) >> 16);
        pv[i].sy = ((int64_t)view_rh << 15) - (((int64_t)src[i].y * f) >> 16);
        pv[i].invz = inv;
        pv[i].tu = fmul(src[i].u, inv);
        pv[i].tv = fmul(src[i].v, inv);
    }
    /* screen guard band clip */
    int64_t limx = (int64_t)(view_rw + GUARD_PX) << 16;
    int64_t limy = (int64_t)(view_rh + GUARD_PX) << 16;
    struct pvert *q = pv, *t = pv2;
    n = clip_side(q, n, t, 0, limx, 1); if (n < 3) return;
    { struct pvert *s = q; q = t; t = s; }
    n = clip_side(q, n, t, 0, -limx, 0); if (n < 3) return;
    { struct pvert *s = q; q = t; t = s; }
    n = clip_side(q, n, t, 1, limy, 1); if (n < 3) return;
    { struct pvert *s = q; q = t; t = s; }
    n = clip_side(q, n, t, 1, -limy, 0); if (n < 3) return;
    struct svert sv[8];
    for (int i = 0; i < n; i++) {
        sv[i].x = (int32_t)q[i].sx;
        sv[i].y = (int32_t)q[i].sy;
        sv[i].invz = q[i].invz;
        sv[i].tu = q[i].tu;
        sv[i].tv = q[i].tv;
    }
    for (int i = 1; i + 1 < n; i++)
        raster_tri(sv[0], sv[i], sv[i + 1]);
}

/* Torch sprite: one camera-facing cut-out quad (right = camera right) whose
 * axis is the torch itself; the 16x16 cut-out texture holds the 2 px stick
 * (rows 7..15) and the flame frame (rows 1..6). kind 0 is a floor torch: a
 * vertical quad 12/16 block high anchored at the cell bottom (the ink is
 * then 0.70 block tall, the stick standing on the ground). kind 1..4 is a
 * wall torch leaning on the +x, -x, +z or -z wall: the quad starts at cell
 * centre + 2/16 toward the wall at by + 1/16 and goes up 11/16 while moving
 * 4/16 more toward the wall, so the top of the stick touches the wall face
 * and the flame sits above it. kind 5 is a ceiling torch: it hangs from the
 * top of the cell down 12/16 and its texture is flipped vertically, so the
 * flame is at the bottom, head down. Full brightness, no fog, depth-tested
 * like the block faces. */
static void draw_torch(int bx, int by, int bz, int kind, const uint32_t *tex)
{
    {
        int dx = bx - (cam_ox >> 16), dy = by - (cam_oy >> 16), dz = bz - (cam_oz >> 16);
        int md = r_maxd + 1;
        if (dx * dx + dy * dy + dz * dz > md * md) return;
    }
    r_tex = tex;
    r_m = 256;
    r_lr = r_lg = r_lb = 256;
    r_cut = 1;
    r_small = 1;
    r_fog_on = 0;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    fix cxp = (fix)((bx << 16) + 32768), cyp = (fix)(by << 16), czp = (fix)((bz << 16) + 32768);
    fix upx = 0, upy = 0, upz = 0;                /* base centre -> top centre */
    if (kind == 0) {
        upy = (fix)(FQ * 12 / 16);
    } else if (kind == 5) {
        cyp += (fix)FQ;                           /* attach under the ceiling */
        upy = -(fix)(FQ * 12 / 16);
    } else {
        int sx = kind == 1 ? 1 : kind == 2 ? -1 : 0;
        int sz = kind == 3 ? 1 : kind == 4 ? -1 : 0;
        fix off = (fix)(FQ * 2 / 16), lean = (fix)(FQ * 4 / 16);
        cxp += sx * off; czp += sz * off; cyp += (fix)(FQ / 16);
        upx = sx * lean; upz = sz * lean; upy = (fix)(FQ * 11 / 16);
    }
    fix hx = fmul(cam_rx, 32768), hz = fmul(cam_rz, 32768);
    struct cpoly in[4];
    const fix T16 = 16 * FQ;                      /* one tile = 16 texels */
    fix vb = kind == 5 ? 0 : T16, vt = kind == 5 ? T16 : 0;
    in[0].x = cxp - hx; in[0].y = cyp; in[0].z = czp - hz; in[0].u = 0;   in[0].v = vb;
    in[1].x = cxp + hx; in[1].y = cyp; in[1].z = czp + hz; in[1].u = T16; in[1].v = vb;
    in[2].x = cxp + hx + upx; in[2].y = cyp + upy; in[2].z = czp + hz + upz; in[2].u = T16; in[2].v = vt;
    in[3].x = cxp - hx + upx; in[3].y = cyp + upy; in[3].z = czp - hz + upz; in[3].u = 0;   in[3].v = vt;
    for (int k = 0; k < 4; k++) {
        fix wx = in[k].x - cam_ox, wy = in[k].y - cam_oy, wz = in[k].z - cam_oz;
        fix qx = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        fix qy = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        fix qz = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        in[k].x = qx; in[k].y = qy; in[k].z = qz;
    }
    raster_poly(in);
}


/* Door: one two-sided quad inside the block cell, no back-face culling.
 * kind: state 0..3 in bits 0..1 (0 closed low, 1 closed up, 2 open low,
 * 3 open up), wood in bits 2..3 (oak, birch, spruce, acacia: each wood has
 * its own low and up tile), facing in bits 4..5 (+x, -x, +z, -z: the
 * direction the player looked when placing it).
 * The door turns with its axis: the closed slab (2/16 thick, 14/16 wide)
 * lies against the cell side away from the player, its full width along
 * the perpendicular axis. Opened, the same slab pivots 90 degrees about
 * its vertical hinge at the slab corner, so it lies along the cell side
 * instead of across the middle and never sticks out of its cell. Both
 * faces are drawn; on the back side U is swapped so the artwork stays
 * un-mirrored. Same z-test as the block faces (door tiles have no
 * cut-out), fog and cell light. */
static void draw_door(int bx, int by, int bz, int kind)
{
    {
        int dx = bx - (cam_ox >> 16), dy = by - (cam_oy >> 16), dz = bz - (cam_oz >> 16);
        int md = r_maxd + 1;
        if (dx * dx + dy * dy + dz * dz > md * md) return;
    }
    int upper = (kind & 1) ? 1 : 0, open = ((kind >> 1) & 1) ? 1 : 0, f = (kind >> 5) & 3;
    int wood = (kind >> 2) & 7;
    static const uint8_t dlo[5] = { T_DOOR_LOW, T_DOOR_BIRCH_LOW, T_DOOR_SPRUCE_LOW, T_DOOR_ACACIA_LOW, T_IRON_DOOR_LOW };
    static const uint8_t dup[5] = { T_DOOR_UP, T_DOOR_BIRCH_UP, T_DOOR_SPRUCE_UP, T_DOOR_ACACIA_UP, T_IRON_DOOR_UP };
    if (wood > 4) wood = 4;
    r_tile = upper ? dup[wood] : dlo[wood];
    r_tex = tex_atlas[r_tile];
    /* the door cell itself blocks light: take the brightest of the cell and
     * its four horizontal neighbours, so a torch beside the door lights it */
    static const int loff[5][2] = { {0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    int lr, lg, lb, m = 0;
    for (int q = 0; q < 5; q++) {
        light_sample(bx + loff[q][0], by, bz + loff[q][1], &lr, &lg, &lb);
        int l = (lr * 2 + lg * 3 + lb) / 6;
        if (l > m) m = l;
    }
    if (m > 255) m = 255;
    r_m = m;
    r_lr = r_lg = r_lb = 256;
    r_cut = 0;
    r_small = 0;
    r_fog_on = 1;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    const fix INS = FQ / 16;                      /* 1/16 block margin */
    fix x0 = (fix)(bx << 16), y0 = (fix)(by << 16), z0 = (fix)(bz << 16);
    /* slab mid-plane segment, in 1/16 block units from the cell origin:
     * A is the left edge seen from the front, B the right edge (U 0..16) */
    static const int8_t seg[8][2][2] = {
        /* closed */ { {14, 1}, {14, 15} }, { {2, 15}, {2, 1} },
                     { {15, 14}, {1, 14} }, { {1, 2}, {15, 2} },
        /* open   */ { {0, 15}, {14, 15} }, { {16, 1}, {2, 1} },
                     { {15, 14}, {15, 0} }, { {1, 2}, {1, 16} },
    };
    /* front normal: the side the player saw when placing the door, turned
     * with the slab when open */
    static const int8_t nrm[8][2] = {
        {-1, 0}, {1, 0}, {0, -1}, {0, 1},      /* closed */
        {0, 1}, {0, -1}, {1, 0}, {-1, 0},      /* open */
    };
    const int8_t *A = seg[open * 4 + f][0], *B = seg[open * 4 + f][1];
    const int8_t *N = nrm[open * 4 + f];
    int front;
    if (N[0]) front = (cam_ox - (x0 + (fix)A[0] * INS)) * N[0] > 0;
    else front = (cam_oz - (z0 + (fix)A[1] * INS)) * N[1] > 0;
    fix wx[4], wy[4], wz[4];
    wx[0] = x0 + (fix)A[0] * INS; wz[0] = z0 + (fix)A[1] * INS;
    wx[1] = x0 + (fix)B[0] * INS; wz[1] = z0 + (fix)B[1] * INS;
    wx[2] = wx[1]; wz[2] = wz[1];
    wx[3] = wx[0]; wz[3] = wz[0];
    wy[0] = y0; wy[1] = y0; wy[2] = y0 + FQ; wy[3] = y0 + FQ;
    const fix T16 = 16 * FQ;
    /* The door is one quad seen from both sides. On the back side the U
     * coordinates are swapped, so the artwork (panels, window, handle) keeps
     * its true orientation from either side instead of a mirror image. */
    fix us[4];
    if (front) { us[0] = 0; us[1] = T16; us[2] = T16; us[3] = 0; }
    else { us[0] = T16; us[1] = 0; us[2] = 0; us[3] = T16; }
    fix vs[4]; vs[0] = T16; vs[1] = T16; vs[2] = 0; vs[3] = 0;
    struct cpoly in[4];
    for (int k = 0; k < 4; k++) {
        fix qx = wx[k] - cam_ox, qy = wy[k] - cam_oy, qz = wz[k] - cam_oz;
        in[k].x = fmul(qx, cam_rx) + fmul(qz, cam_rz);
        in[k].y = fmul(qx, cam_ux) + fmul(qy, cam_uy) + fmul(qz, cam_uz);
        in[k].z = fmul(qx, cam_fx) + fmul(qy, cam_fy) + fmul(qz, cam_fz);
        in[k].u = us[k];
        in[k].v = vs[k];
    }
    raster_poly(in);
}

/* One face of an axis-aligned box inside a block cell (bounds x0..x1,
 * y0..y1, z0..z1 in 1/16 block units, 0..16), dir as draw_face (0 +x, 1 -x,
 * 2 +y, 3 -y, 4 +z, 5 -z). tex_rot turns the texture of the top face (bed:
 * 0 none, 1 v flipped, 2 u and v swapped, 3 swapped and v flipped) so the
 * pillow points to the head. Same z-test, light, fog and depth test as a
 * cube face. */
static void draw_box_face(int bx, int by, int bz, int x0, int y0, int z0,
                          int x1, int y1, int z1, int dir, int blk, int tex_rot,
                          int tile_force)
{
    {
        int dx = bx - (cam_ox >> 16), dy = by - (cam_oy >> 16), dz = bz - (cam_oz >> 16);
        int md = r_maxd + 1;
        if (dx * dx + dy * dy + dz * dz > md * md) return;
    }
    int tile;
    if (tile_force > 0) tile = tile_force;   /* bed legs: plain planks */
    else if (dir == 2) tile = bdef[blk].top;
    else if (dir == 3) tile = bdef[blk].bottom;
    else tile = bdef[blk].side;
    r_tex = tex_atlas[tile];
    r_tile = tile;
    r_small = 0;
    r_m = face_shade(dir, blk, bx, by, bz);
    r_cut = 0;
    r_fog_on = 1;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    const fix INS = FQ / 16;
    fix xs[2], ys[2], zs[2];
    xs[0] = (fix)(bx << 16) + (fix)x0 * INS; xs[1] = (fix)(bx << 16) + (fix)x1 * INS;
    ys[0] = (fix)(by << 16) + (fix)y0 * INS; ys[1] = (fix)(by << 16) + (fix)y1 * INS;
    zs[0] = (fix)(bz << 16) + (fix)z0 * INS; zs[1] = (fix)(bz << 16) + (fix)z1 * INS;
    struct cpoly in[4];
    for (int k = 0; k < 4; k++) {
        const struct fcorner *c = &fcorn[dir][k];
        fix wx = (c->dx ? xs[1] : xs[0]) - cam_ox;
        fix wy = (c->dy ? ys[1] : ys[0]) - cam_oy;
        fix wz = (c->dz ? zs[1] : zs[0]) - cam_oz;
        in[k].x = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        in[k].y = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        in[k].z = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        int u = c->u, v = c->v;
        if (tex_rot == 1) v = 1 - v;
        else if (tex_rot == 2) { int t = u; u = v; v = t; }
        else if (tex_rot == 3) { int t = u; u = v; v = 1 - t; }
        in[k].u = (fix)u << 20;
        in[k].v = (fix)v << 20;
    }
    raster_poly(in);
}

/* does box j of the list (other than i) cover the face of box i at plane
 * coordinate p on axis a? */
static int box_covers(const int *b0, const int *b1, int n, int i, int a, int p, int plus)
{
    for (int j = 0; j < n; j++) {
        if (j == i) continue;
        if (plus) { if (!(b0[j * 3 + a] <= p && b1[j * 3 + a] > p)) continue; }
        else { if (!(b0[j * 3 + a] < p && b1[j * 3 + a] >= p)) continue; }
        int a1 = (a + 1) % 3, a2 = (a + 2) % 3;
        if (b0[j * 3 + a1] > b0[i * 3 + a1] || b1[j * 3 + a1] < b1[i * 3 + a1]) continue;
        if (b0[j * 3 + a2] > b0[i * 3 + a2] || b1[j * 3 + a2] < b1[i * 3 + a2]) continue;
        return 1;
    }
    return 0;
}

/* Slab, stairs and bed drawn as boxes in 1/16 block units: one box for a
 * slab, two for a stair (the half slab and the high quarter), five for a
 * bed (the mattress on four corner legs, like the Minecraft bed model).
 * A face on the cell wall hides the neighbour cube face (face_transparent),
 * and the faces between two boxes of the same shape are skipped. */
static void draw_shape(int bx, int by, int bz, int blk)
{
    {
        int dx = bx - (cam_ox >> 16), dy = by - (cam_oy >> 16), dz = bz - (cam_oz >> 16);
        int md = r_maxd + 1;
        if (dx * dx + dy * dy + dz * dz > md * md) return;
    }
    int b0[27], b1[27], bt[9] = { 0, 0, 0, 0, 0, 0, 0, 0, 0 }, n = 0, rot = 0;
    if (is_fence(blk)) {
        /* lot 0.1.844: nether brick fence - a 4/16 post, 16 high, and two
         * rails (2/16 wide, at heights 6/16 and 12/16) to each neighbour
         * that is solid or a partial shape, like the Minecraft fence */
        b0[0] = 6; b0[1] = 0; b0[2] = 6;
        b1[0] = 10; b1[1] = 16; b1[2] = 10;
        n = 1;
        static const int8_t fdx[4] = { 1, -1, 0, 0 }, fdz[4] = { 0, 0, 1, -1 };
        for (int d = 0; d < 4 && n <= 7; d++) {
            int nx = bx + fdx[d], nz = bz + fdz[d];
            if (nx < 0 || nx >= WX || nz < 0 || nz >= WZ) continue;
            uint8_t nb = world[widx(nx, by, nz)];
            if (nb == WC_B_AIR || !bdef[nb].solid) continue;
            for (int r = 0; r < 2 && n < 8; r++) {
                int y0 = r ? 12 : 6, y1 = y0 + 3;
                int x0 = 6, x1 = 10, z0 = 6, z1 = 10;
                if (fdx[d] > 0) { x1 = 16; } else if (fdx[d] < 0) { x0 = 0; }
                else if (fdz[d] > 0) { z1 = 16; } else { z0 = 0; }
                b0[n * 3] = x0; b0[n * 3 + 1] = y0; b0[n * 3 + 2] = z0;
                b1[n * 3] = x1; b1[n * 3 + 1] = y1; b1[n * 3 + 2] = z1;
                n++;
            }
        }
    } else if (is_slab(blk)) {
        int top = (blk - WC_B_SLAB_BASE) & 1;
        b0[0] = 0; b0[1] = top ? 8 : 0; b0[2] = 0;
        b1[0] = 16; b1[1] = top ? 16 : 8; b1[2] = 16;
        n = 1;
    } else if (is_stairs(blk)) {
        int k = blk - WC_B_STAIRS_BASE, half = (k >> 2) & 1, f = k & 3;
        /* the half slab (bottom 0..8 or top 8..16) and the step between it
         * and the far side of the cell, on the facing half */
        b0[0] = 0; b0[1] = half ? 8 : 0; b0[2] = 0;
        b1[0] = 16; b1[1] = half ? 16 : 8; b1[2] = 16;
        int sx0 = 0, sx1 = 16, sz0 = 0, sz1 = 16;
        if (f == 0) sx0 = 8; else if (f == 1) sx1 = 8; else if (f == 2) sz0 = 8; else sz1 = 8;
        b0[3] = sx0; b0[4] = half ? 0 : 8; b0[5] = sz0;
        b1[3] = sx1; b1[4] = half ? 8 : 16; b1[5] = sz1;
        n = 2;
    } else if (is_bed(blk)) {
        int k = blk - WC_B_BED_BASE, f = k >> 1;
        /* four legs (3/16 square, 0..3/16 high) at the corners and the
         * mattress above them (3/16..9/16, full cell); the mattress top
         * texture turns so the pillow band (head, T_BED_TOP) or the foot band
         * (foot, T_BED_FOOT) ends on the facing side */
        static const int8_t lx[4] = { 0, 13, 0, 13 }, lz[4] = { 0, 0, 13, 13 };
        for (int i = 0; i < 4; i++) {
            b0[i * 3] = lx[i]; b0[i * 3 + 1] = 0; b0[i * 3 + 2] = lz[i];
            b1[i * 3] = lx[i] + 3; b1[i * 3 + 1] = 3; b1[i * 3 + 2] = lz[i] + 3;
            bt[i] = T_PLANKS;
        }
        b0[12] = 0; b0[13] = 3; b0[14] = 0;
        b1[12] = 16; b1[13] = 9; b1[14] = 16;
        n = 5;
        rot = (3 - f) & 3;
    }
    static const int8_t nd[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    for (int i = 0; i < n; i++) {
        for (int dir = 0; dir < 6; dir++) {
            int a = dir >> 1, plus = !(dir & 1);
            int a1 = (a + 1) % 3, a2 = (a + 2) % 3;
            /* the two other axes: the box face spans the same range as the box */
            int p = plus ? b1[i * 3 + a] : b0[i * 3 + a];
            if (plus ? p >= 16 : p <= 0) {
                /* on the cell wall: hidden when the neighbouring cell is an
                 * opaque full block (a partial one never hides it) */
                int wx = bx + (a == 0 ? (plus ? 1 : -1) : 0);
                int wy = by + (a == 1 ? (plus ? 1 : -1) : 0);
                int wz = bz + (a == 2 ? (plus ? 1 : -1) : 0);
                if (wx < 0 || wx >= WX || wy < 0 || wy >= WY || wz < 0 || wz >= WZ) continue;
                uint8_t nb = world[widx(wx, wy, wz)];
                if (nb != WC_B_AIR && !wc_partial(nb) && !is_liquid(nb) && !is_plant(nb) && bdef[nb].solid) continue;
            } else if (box_covers(b0, b1, n, i, a, p, plus)) continue;
            int x0 = b0[i * 3], y0 = b0[i * 3 + 1], z0 = b0[i * 3 + 2];
            int x1 = b1[i * 3], y1 = b1[i * 3 + 1], z1 = b1[i * 3 + 2];
            (void)a1; (void)a2; (void)nd;
            draw_box_face(bx, by, bz, x0, y0, z0, x1, y1, z1, dir, blk, dir == 2 ? rot : 0, bt[i]);
        }
    }
}

/* Selected block outline: the real frame image from Kenney's "Fantasy UI
 * Borders" panel-border-015.png (CC0 1.0), recomposed to the 16x16 tile
 * wcsel_frame (white 1-texel ring, transparent inside; tools/assets/
 * mkwchud.py). The 6 faces of the targeted cube are drawn slightly dilated
 * (1/128 block) over the world with the block rasterizer: the transparent
 * interior keeps the block visible and the ring frames every visible face. */
static void draw_selection_box(void)
{
    const fix eps = FQ / 128;
    fix lo[3], hi[3];
    lo[0] = (fix)(tx_b << 16) - eps; hi[0] = (fix)((tx_b + 1) << 16) + eps;
    lo[1] = (fix)(ty_b << 16) - eps; hi[1] = (fix)((ty_b + 1) << 16) + eps;
    lo[2] = (fix)(tz_b << 16) - eps; hi[2] = (fix)((tz_b + 1) << 16) + eps;
    int save_m = r_m, save_cut = r_cut, save_fog = r_fog_on, save_blend = r_blend;
    r_tex = wcsel_frame;
    r_m = 256;
    r_lr = r_lg = r_lb = 256;
    r_cut = 1;
    r_small = 1;
    r_fog_on = 0;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    for (int dir = 0; dir < 6; dir++) {
        struct cpoly in[4];
        for (int k = 0; k < 4; k++) {
            const struct fcorner *c = &fcorn[dir][k];
            fix wx = (c->dx ? hi[0] : lo[0]) - cam_ox;
            fix wy = (c->dy ? hi[1] : lo[1]) - cam_oy;
            fix wz = (c->dz ? hi[2] : lo[2]) - cam_oz;
            in[k].x = fmul(wx, cam_rx) + fmul(wz, cam_rz);
            in[k].y = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
            in[k].z = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
            in[k].u = (fix)c->u << 20;
            in[k].v = (fix)c->v << 20;
        }
        raster_poly(in);
    }
    r_m = save_m; r_cut = save_cut; r_fog_on = save_fog; r_blend = save_blend;
}

static inline int aa_lum(uint32_t c)
{
    return ((int)((c >> 16) & 255) * 77 + (int)((c >> 8) & 255) * 150 + (int)(c & 255) * 29) >> 8;
}

/* ---- mob models: textured boxes from the CC0 skin faces ----------------
 * One box per body part, in 1/16 block units: x right, y up from the feet,
 * z forward (the side the mob faces). part: 0 head, 1 body, 2 leg, 3 arm
 * into wcmob_tex[type][] (16x16 face textures, tools/assets/mkwcmobs.py). */
struct mobpart { int8_t part, x0, y0, z0, x1, y1, z1; };
static const struct mobpart mm_creeper[] = {
    { 2, -4, 0, -5, -1, 6, -2 }, { 2, 1, 0, -5, 4, 6, -2 },
    { 2, -4, 0, 2, -1, 6, 5 },   { 2, 1, 0, 2, 4, 6, 5 },
    { 1, -4, 6, -5, 4, 18, 5 },  { 0, -4, 18, -4, 4, 27, 4 },
};
static const struct mobpart mm_zombie[] = {
    { 2, -4, 0, -2, 0, 11, 2 },  { 2, 0, 0, -2, 4, 11, 2 },
    { 1, -4, 11, -2, 4, 22, 2 },
    { 3, -8, 11, -2, -4, 21, 2 }, { 3, 4, 11, -2, 8, 21, 2 },
    { 0, -4, 22, -4, 4, 30, 4 },
};
static const struct mobpart mm_skeleton[] = {
    { 2, -4, 0, -2, -1, 11, 2 }, { 2, 1, 0, -2, 4, 11, 2 },
    { 1, -4, 11, -2, 4, 22, 2 },
    { 3, -7, 11, -2, -4, 21, 2 }, { 3, 4, 11, -2, 7, 21, 2 },
    { 0, -4, 22, -4, 4, 30, 4 },
};
static const struct mobpart mm_spider[] = {
    { 1, -6, 4, -9, 6, 11, 3 },  { 0, -4, 4, 3, 4, 10, 8 },
    { 2, 6, 4, -7, 14, 6, -5 },  { 2, -14, 4, -7, -6, 6, -5 },
    { 2, 6, 4, -3, 14, 6, -1 },  { 2, -14, 4, -3, -6, 6, -1 },
    { 2, 6, 4, 1, 14, 6, 3 },    { 2, -14, 4, 1, -6, 6, 3 },
    { 2, 6, 4, 5, 14, 6, 7 },    { 2, -14, 4, 5, -6, 6, 7 },
};
static const struct mobpart mm_cow[] = {
    { 2, -4, 0, -7, -1, 9, -4 }, { 2, 1, 0, -7, 4, 9, -4 },
    { 2, -4, 0, 3, -1, 9, 6 },   { 2, 1, 0, 3, 4, 9, 6 },
    { 1, -5, 9, -8, 5, 18, 7 },
    { 0, -3, 12, 7, 3, 21, 12 },
};
static const struct mobpart mm_pig[] = {
    { 2, -3, 0, -5, -1, 4, -3 }, { 2, 1, 0, -5, 3, 4, -3 },
    { 2, -3, 0, 2, -1, 4, 4 },   { 2, 1, 0, 2, 3, 4, 4 },
    { 1, -4, 4, -7, 4, 10, 5 },
    { 0, -3, 5, 5, 3, 13, 10 },
};
static const struct mobpart mm_chicken[] = {
    { 2, -2, 0, -1, -1, 3, 1 },  { 2, 1, 0, -1, 2, 3, 1 },
    { 1, -3, 3, -4, 3, 8, 4 },
    { 0, -2, 6, 2, 2, 10, 6 },
};
static const struct mobpart mm_sheep[] = {
    { 2, -3, 0, -6, -1, 8, -4 }, { 2, 1, 0, -6, 3, 8, -4 },
    { 2, -3, 0, 3, -1, 8, 5 },   { 2, 1, 0, 3, 3, 8, 5 },
    { 1, -5, 8, -7, 5, 16, 6 },
    { 0, -3, 11, 6, 3, 20, 10 },
};
static const struct mobpart mm_villager[] = {
    { 2, -4, 0, -2, 0, 12, 2 },  { 2, 0, 0, -2, 4, 12, 2 },
    { 1, -4, 12, -2, 4, 23, 2 },
    { 3, -8, 12, -2, -4, 22, 2 }, { 3, 4, 12, -2, 8, 22, 2 },
    { 0, -4, 23, -4, 4, 31, 4 },
};
/* blaze: a floating head over a stack of yellow rods (leg + arm textures) */
static const struct mobpart mm_blaze[] = {
    { 1, -3, 8, -3, 3, 20, 3 },
    { 2, -7, 10, -2, -3, 20, 2 }, { 2, 3, 10, -2, 7, 20, 2 },
    { 2, -2, 10, -7, 2, 20, -3 }, { 2, -2, 10, 3, 2, 20, 7 },
    { 2, -6, 0, -6, -2, 8, -2 },  { 2, 2, 0, -6, 6, 8, -2 },
    { 0, -4, 20, -4, 4, 28, 4 },
};
static const struct mobpart *const mob_models[MOB_TYPES] = {
    mm_creeper, mm_zombie, mm_skeleton, mm_spider, mm_cow, mm_pig, mm_chicken, mm_sheep, mm_villager,
    mm_blaze
};
static const uint8_t mob_model_n[MOB_TYPES] = { 6, 6, 6, 10, 6, 6, 4, 6, 6, 8 };

/* One textured box of a mob model: 6 faces, back faces culled, depth-tested
 * in the same z-buffer as the world, lit by the cell light of the mob. */
static void draw_mob_box(const uint32_t *tex, const uint32_t *btex, fix mx, fix my, fix mz,
                         fix x0, fix y0, fix z0, fix x1, fix y1, fix z1,
                         int cs, int sn, int light)
{
    static const int8_t bn[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
    static const int bshade[6] = { 153, 153, 256, 128, 204, 204 };
    for (int dir = 0; dir < 6; dir++) {
        fix fcx = dir == 0 ? x1 : dir == 1 ? x0 : (x0 + x1) >> 1;
        fix fcy = dir == 2 ? y1 : dir == 3 ? y0 : (y0 + y1) >> 1;
        fix fcz = dir == 4 ? z1 : dir == 5 ? z0 : (z0 + z1) >> 1;
        fix wx = mx + fmul(fcx, cs) + fmul(fcz, sn);
        fix wz = mz + fmul(fcx, sn) - fmul(fcz, cs);
        fix wy = my + fcy;
        fix wnx = (fix)((int64_t)bn[dir][0] << 16), wny = (fix)((int64_t)bn[dir][1] << 16), wnz = (fix)((int64_t)bn[dir][2] << 16);
        fix nx = fmul(wnx, cs) + fmul(wnz, sn);
        fix nz = fmul(wnx, sn) - fmul(wnz, cs);
        fix vx = cam_ox - wx, vy = cam_oy - wy, vz = cam_oz - wz;
        if (fmul(vx, nx) + fmul(vy, wny) + fmul(vz, nz) <= 0) continue;
        struct cpoly in[4];
        for (int k = 0; k < 4; k++) {
            const struct fcorner *c = &fcorn[dir][k];
            fix lx = c->dx ? x1 : x0, ly = c->dy ? y1 : y0, lz = c->dz ? z1 : z0;
            fix px_ = mx + fmul(lx, cs) + fmul(lz, sn);
            fix pz_ = mz + fmul(lx, sn) - fmul(lz, cs);
            fix py_ = my + ly;
            fix dx = px_ - cam_ox, dy = py_ - cam_oy, dz = pz_ - cam_oz;
            in[k].x = fmul(dx, cam_rx) + fmul(dz, cam_rz);
            in[k].y = fmul(dx, cam_ux) + fmul(dy, cam_uy) + fmul(dz, cam_uz);
            in[k].z = fmul(dx, cam_fx) + fmul(dy, cam_fy) + fmul(dz, cam_fz);
            in[k].u = (fix)c->u << 20;
            in[k].v = (fix)c->v << 20;
        }
        r_tex = (btex && dir != 4) ? btex : tex;   /* player: front tile on the front face only, skin back on the other faces */
        r_m = (bshade[dir] * light) >> 8;
        r_lr = r_lg = r_lb = 256;
        r_cut = 1;                     /* nearest texels, no mip chain */
        r_small = 1;                   /* 16x16 face tile */
        r_fog_on = 1;
        r_blend = 0;
        r_refl = 0;
        r_tint_r = r_tint_g = r_tint_b = 256;
        r_tile = 0;
        raster_poly(in);
    }
}

/* lot 0.1.962: real armor textures, one 16x16 tile per piece and material.
 * Each piece has its own pattern: helmet shell with a rim and rivets, and a
 * front tile with the open face window; chestplate with a neck opening and
 * a belt; leggings with knee guards; boots with a cuff and a dark sole.
 * Materials: 1 leather, 2 iron, 3 diamond, 4 gold. Transparent texels (0)
 * are cut out by the rasterizer, so the face and the neck show through. */
static uint32_t wc_armor_tex[5][5][256];   /* [tier][piece 0..3, 4 = helmet front] */
static int wc_armor_tex_ready;
static void armor_tex_build(void)
{
    if (wc_armor_tex_ready) return;
    wc_armor_tex_ready = 1;
    static const int pal[5][3][3] = {
        { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } },
        { { 92, 58, 34 }, { 150, 98, 62 }, { 198, 144, 98 } },       /* leather */
        { { 118, 122, 130 }, { 200, 204, 212 }, { 246, 248, 253 } }, /* iron */
        { { 34, 132, 136 }, { 84, 218, 212 }, { 172, 248, 240 } },   /* diamond */
        { { 162, 116, 20 }, { 244, 202, 60 }, { 255, 240, 150 } },   /* gold */
    };
    for (int t = 1; t <= 4; t++)
        for (int p = 0; p < 5; p++)
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++) {
                    int on = 1, sh = 1;      /* sh: 0 dark, 1 base, 2 light */
                    if (p == 0) {            /* helmet shell: rim + rivets */
                        if (y < 2 || y > 13) sh = 0;
                        else if (y >= 5 && y <= 10 && (x == 2 || x == 13)) sh = 0;
                        else if ((y == 3 || y == 11) && (x & 1) == 0) sh = 2;
                        else if (x == 0 || x == 15) sh = 0;
                    } else if (p == 4) {     /* helmet front: open face window */
                        if (y >= 4 && y <= 13 && x >= 3 && x <= 12) on = 0;
                        else if (y < 2 || y > 13) sh = 0;
                        else if (x <= 2 || x >= 13) sh = (y == 3 || y == 11) ? 2 : 1;
                    } else if (p == 1) {     /* chestplate: neck, belt, plates */
                        if (y <= 1 && x >= 6 && x <= 9) on = 0;
                        else if (y >= 13) sh = 0;
                        else if (y == 12) sh = 2;
                        else if (x == 0 || x == 15) sh = 0;
                        else if ((x == 3 || x == 12) && y >= 3 && y <= 10) sh = (y & 1) ? 2 : 0;
                        else if (y == 4 || y == 5) sh = 2;
                    } else if (p == 2) {     /* leggings: knees + seam */
                        if ((x == 7 || x == 8) && y >= 3) on = 0;
                        else if (y < 2) sh = 0;
                        else if (y == 2) sh = 2;
                        else if (y == 8 || y == 9) sh = 2;
                        else if (x == 0 || x == 15) sh = 0;
                    } else {                 /* boots: cuff + dark sole */
                        if (y >= 13) sh = 0;
                        else if (y <= 2) sh = 2;
                        else if ((x == 0 || x == 15) || (y == 3 && x > 0 && x < 15)) sh = 0;
                        else if (y == 6 && (x & 1)) sh = 0;
                    }
                    if (!on) { wc_armor_tex[t][p][y * 16 + x] = 0; continue; }
                    int r = pal[t][sh][0], g = pal[t][sh][1], b = pal[t][sh][2];
                    /* light diagonal sheen on the base metal */
                    if (sh == 1 && ((x + y) & 7) == 1) {
                        r = r * 112 / 100; g = g * 112 / 100; b = b * 112 / 100;
                        if (r > 255) r = 255;
                        if (g > 255) g = 255;
                        if (b > 255) b = 255;
                    }
                    wc_armor_tex[t][p][y * 16 + x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
}
/* Worn armor overlay around the humanoid model (mob or player). Boxes are
 * half a 1/16 block larger than the body parts, in 1/32 block units:
 * helmet over the head (front tile with the face opening), chestplate over
 * the torso and the upper arms (short sleeves), leggings over both legs
 * (with a gap between them) and boots at the feet. */
#define APX(n) ((fix)(n) * 2048)
static void draw_armor_set(fix mx, fix my, fix mz, int cs, int sn, int light, const int tier[4])
{
    if (!tier[0] && !tier[1] && !tier[2] && !tier[3]) return;
    armor_tex_build();
    if (tier[0]) {
        draw_mob_box(wc_armor_tex[tier[0]][4], wc_armor_tex[tier[0]][0], mx, my, mz,
                     APX(-9), APX(43), APX(-9), APX(9), APX(61), APX(9), cs, sn, light);
    }
    if (tier[1]) {
        const uint32_t *ct = wc_armor_tex[tier[1]][1];
        draw_mob_box(ct, ct, mx, my, mz,
                     APX(-8), APX(21), APX(-5), APX(8), APX(45), APX(5), cs, sn, light);
        draw_mob_box(ct, ct, mx, my, mz,
                     APX(-17), APX(21), APX(-5), APX(-8), APX(43), APX(5), cs, sn, light);
        draw_mob_box(ct, ct, mx, my, mz,
                     APX(8), APX(21), APX(-5), APX(17), APX(43), APX(5), cs, sn, light);
    }
    if (tier[2]) {
        const uint32_t *lt = wc_armor_tex[tier[2]][2];
        draw_mob_box(lt, lt, mx, my, mz,
                     APX(-9), APX(2), APX(-5), APX(-1), APX(23), APX(5), cs, sn, light);
        draw_mob_box(lt, lt, mx, my, mz,
                     APX(1), APX(2), APX(-5), APX(9), APX(23), APX(5), cs, sn, light);
    }
    if (tier[3]) {
        const uint32_t *bt = wc_armor_tex[tier[3]][3];
        draw_mob_box(bt, bt, mx, my, mz,
                     APX(-9), APX(0), APX(-5), APX(-1), APX(9), APX(5), cs, sn, light);
        draw_mob_box(bt, bt, mx, my, mz,
                     APX(1), APX(0), APX(-5), APX(9), APX(9), APX(5), cs, sn, light);
    }
}

/* Entity shadow: dark translucent quad on the ground under a mob, shifted
 * away from the sun by the height over the sun elevation (lot 0.1.707).
 * Drawn with the blended pass (view_lzb) over the ground, z-tested. */
static uint32_t shadow_tex[256];
static void draw_mob_shadow(struct mob *m)
{
    if (sun_dy <= 6000) return;
    static int shadow_init;
    if (!shadow_init) {
        /* lot 0.1.859: soft shadow blob, 16x16 radial smoothstep in the red
         * channel (read as per-texel alpha by the blended pass) */
        shadow_init = 1;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                int ddx = 2 * x - 15, ddy = 2 * y - 15;
                int d2 = ddx * ddx + ddy * ddy;          /* 0 centre .. 450 corners */
                int a = d2 >= 450 ? 0 : 450 - d2;
                a = (a * a) >> 8;                        /* squared: softer rim */
                if (a > 255) a = 255;
                shadow_tex[y * 16 + x] = (uint32_t)a << 16;
            }
    }
    fix h = mobdefs[m->type].height_q;
    int64_t den = sun_dy > 8000 ? sun_dy : 8000;
    fix offx = (fix)(-((int64_t)sun_dx * (h >> 1)) / den);
    fix offz = (fix)(-((int64_t)sun_dz * (h >> 1)) / den);
    if (offx > 2 * FQ) offx = 2 * FQ;
    if (offx < -2 * FQ) offx = -2 * FQ;
    if (offz > 2 * FQ) offz = 2 * FQ;
    if (offz < -2 * FQ) offz = -2 * FQ;
    fix cx = m->x + offx, cz = m->z + offz;
    fix top = (fix)((m->y >> 16) << 16) + 6144;
    if (top > m->y + 16384) top = m->y + 6144;
    fix hw = 23000 + (h >> 4);
    r_tex = shadow_tex;
    r_small = 0;
    r_soft = 1;
    r_cut = 0;
    r_m = 0;
    r_lr = r_lg = r_lb = 256;
    r_blend = 120;
    r_fog_on = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    r_tile = 0;
    fix cwx[4] = { cx - hw, cx - hw, cx + hw, cx + hw };
    fix cwz[4] = { cz - hw, cz + hw, cz + hw, cz - hw };
    struct cpoly in[4];
    for (int k = 0; k < 4; k++) {
        fix wx = cwx[k] - cam_ox, wy = top - cam_oy, wz = cwz[k] - cam_oz;
        in[k].x = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        in[k].y = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        in[k].z = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        in[k].u = (k < 2 ? 0 : 16 * FQ);
        in[k].v = (k == 0 || k == 3) ? 16 * FQ : 0;
    }
    r_alpha_tex = 1;
    raster_poly(in);
    r_alpha_tex = 0;
    r_soft = 0;
}

/* Player model for the third-person camera: the same blocky layout as the
 * humanoid mobs (legs, body, arms, head in 1/16 block units, 1.875 blocks
 * tall), textured with the player's own skin (steve.png, WCMOB_PLAYER). */
static const struct mobpart mm_player[] = {
    { 2, -4, 0, -2, 0, 11, 2 },  { 2, 0, 0, -2, 4, 11, 2 },
    { 1, -4, 11, -2, 4, 22, 2 },
    { 3, -8, 11, -2, -4, 21, 2 }, { 3, 4, 11, -2, 8, 21, 2 },
    { 0, -4, 22, -4, 4, 30, 4 },
};
static void draw_player_model(void)
{
    int cs = qcos(yaw), sn = qsin(yaw);
    int lr, lg, lb;
    light_sample(px >> 16, (py >> 16) + 1, pz >> 16, &lr, &lg, &lb);
    int light = (lr * 2 + lg * 3 + lb) / 6;
    if (light > 255) light = 255;
    if (light < 24) light = 24;
    for (int i = 0; i < 6; i++) {
        const struct mobpart *p = &mm_player[i];
        draw_mob_box(mob_tex[WCMOB_PLAYER][p->part], player_back_tex[p->part], px, py, pz,
                     (fix)p->x0 << 12, (fix)p->y0 << 12, (fix)p->z0 << 12,
                     (fix)p->x1 << 12, (fix)p->y1 << 12, (fix)p->z1 << 12,
                     cs, sn, light);
    }
    /* lot 0.1.962: the armor worn by the player, same per-piece textured
     * overlay as the humanoid mobs (leather, iron, diamond or gold) */
    {
        int at[4];
        for (int i = 0; i < 4; i++) at[i] = wcui_armor_tier(i);
        draw_armor_set(px, py, pz, cs, sn, light, at);
    }
}

/* One camera-facing cut-out quad for an arrow stuck in a mob (lot 0.1.883). */
static void draw_stuck_arrow_quad(fix cx, fix cy, fix cz, const uint32_t *tex, int l)
{
    r_tex = tex;
    r_m = l;
    r_lr = r_lg = r_lb = 256;
    r_cut = 1;
    r_small = 1;
    r_fog_on = 1;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    r_tile = 0;
    fix hw = FQ / 10, hh = FQ / 4;
    fix hx = fmul(cam_rx, hw), hz = fmul(cam_rz, hw);
    const fix T16 = 16 * FQ;
    struct cpoly in[4];
    in[0].x = cx - hx; in[0].y = cy;      in[0].z = cz - hz; in[0].u = 0;   in[0].v = T16;
    in[1].x = cx + hx; in[1].y = cy;      in[1].z = cz + hz; in[1].u = T16; in[1].v = T16;
    in[2].x = cx + hx; in[2].y = cy + hh; in[2].z = cz + hz; in[2].u = T16; in[2].v = 0;
    in[3].x = cx - hx; in[3].y = cy + hh; in[3].z = cz - hz; in[3].u = 0;   in[3].v = 0;
    for (int k = 0; k < 4; k++) {
        fix wx = in[k].x - cam_ox, wy = in[k].y - cam_oy, wz = in[k].z - cam_oz;
        fix qx = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        fix qy = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        fix qz = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        in[k].x = qx; in[k].y = qy; in[k].z = qz;
    }
    raster_poly(in);
}

static void draw_mob_model(struct mob *m)
{
    int cs = qcos(m->yaw), sn = qsin(m->yaw);
    int lr, lg, lb;
    light_sample(m->x >> 16, (m->y >> 16) + 1, m->z >> 16, &lr, &lg, &lb);
    int light = (lr * 2 + lg * 3 + lb) / 6;
    if (light > 255) light = 255;
    if (light < 24) light = 24;
    const struct mobpart *pp = mob_models[m->type];
    int n = mob_model_n[m->type];
    for (int i = 0; i < n; i++) {
        draw_mob_box(mob_tex[m->type][pp[i].part], (const uint32_t *)0, m->x, m->y, m->z,
                     (fix)pp[i].x0 << 12, (fix)pp[i].y0 << 12, (fix)pp[i].z0 << 12,
                     (fix)pp[i].x1 << 12, (fix)pp[i].y1 << 12, (fix)pp[i].z1 << 12,
                     cs, sn, light);
    }
    /* lot 0.1.952: the weapon held in the right hand (zombie iron sword or
     * shovel, skeleton bow), a thin box textured with the item icon */
    if (m->weapon > 0) {
        const uint32_t *wtex = item_tex[m->weapon - WC_I_STICK];
        int wtop = m->weapon == WC_I_IRON_SWORD ? 24 : m->weapon == WC_I_BOW ? 23 : 21;
        draw_mob_box(wtex, (const uint32_t *)0, m->x, m->y, m->z,
                     (fix)5 << 12, (fix)11 << 12, (fix)2 << 12,
                     (fix)7 << 12, (fix)wtop << 12, (fix)4 << 12,
                     cs, sn, light);
    }
    /* lot 0.1.962: real per-piece armor textures (helmet, chestplate,
     * leggings, boots) in leather, iron, diamond or gold on the mob model */
    {
        int at[4];
        for (int ai = 0; ai < 4; ai++) at[ai] = m->armor[ai];
        draw_armor_set(m->x, m->y, m->z, cs, sn, light, at);
    }
    /* lot 0.1.883: the player's arrows stick out of the mob, visible until
     * the mob dies (up to four) */
    if (m->stuck > 0) {
        const uint32_t *atex = item_tex[WC_I_ARROW - WC_I_STICK];
        int na = m->stuck > 4 ? 4 : m->stuck;
        for (int k = 0; k < na; k++) {
            fix ox = (k & 1) ? FQ / 7 : -FQ / 7;
            fix oz = (k & 2) ? FQ / 7 : -FQ / 7;
            fix ay = m->y + (mobdefs[m->type].height_q * 3) / 4;
            draw_stuck_arrow_quad(m->x + ox, ay, m->z + oz, atex, light);
        }
    }
}

/* Dropped item: one camera-facing cut-out quad of its 16x16 icon, 0.25
 * block wide, bobbing a little above the ground where it lies. Lit by the
 * cell light like a mob, depth-tested in the world z-buffer. */
static void draw_drop(struct drop *d)
{
    int bx = d->x >> 16, by = d->y >> 16, bz = d->z >> 16;
    int dx = bx - (cam_ox >> 16), dy = by - (cam_oy >> 16), dz = bz - (cam_oz >> 16);
    int md = r_maxd + 1;
    if (dx * dx + dy * dy + dz * dz > md * md) return;
    fix bob = (fix)(((timer_ticks() >> 1) & 15) << 11);
    fix cx = d->x, cy = d->y + (fix)(FQ / 6) + bob, cz = d->z;
    /* spin around the vertical axis: the billboard width follows |cos| and
     * the texture mirrors past the half turn, like a turning Minecraft item */
    int ang = (int)((timer_ticks() * 4) & 1023);
    fix cs = qcos(ang);
    fix wsc = cs < 0 ? -cs : cs;
    fix hw = fmul(FQ / 8, wsc), hh = FQ / 4;
    int flip = cs < 0;
    int lr, lg, lb;
    light_sample(bx, by + 1, bz, &lr, &lg, &lb);
    int l = (lr * 2 + lg * 3 + lb) / 6;
    if (l > 255) l = 255;
    if (l < 48) l = 48;
    r_tex = d->tex;
    r_m = l;
    r_lr = r_lg = r_lb = 256;
    r_cut = 1;
    r_small = 1;
    r_fog_on = 1;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = r_tint_g = r_tint_b = 256;
    r_tile = 0;
    fix hx = fmul(cam_rx, hw), hz = fmul(cam_rz, hw);
    const fix T16 = 16 * FQ;
    struct cpoly in[4];
    fix u0 = flip ? T16 : 0, u1 = flip ? 0 : T16;
    in[0].x = cx - hx; in[0].y = cy;      in[0].z = cz - hz; in[0].u = u0; in[0].v = T16;
    in[1].x = cx + hx; in[1].y = cy;      in[1].z = cz + hz; in[1].u = u1; in[1].v = T16;
    in[2].x = cx + hx; in[2].y = cy + hh; in[2].z = cz + hz; in[2].u = u1; in[2].v = 0;
    in[3].x = cx - hx; in[3].y = cy + hh; in[3].z = cz - hz; in[3].u = u0; in[3].v = 0;
    for (int k = 0; k < 4; k++) {
        fix wx = in[k].x - cam_ox, wy = in[k].y - cam_oy, wz = in[k].z - cam_oz;
        fix qx = fmul(wx, cam_rx) + fmul(wz, cam_rz);
        fix qy = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
        fix qz = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
        in[k].x = qx; in[k].y = qy; in[k].z = qz;
    }
    raster_poly(in);
}

/* First-person arm: two textured quads in camera space (top and inner face of
 * a blocky arm entering from the bottom right), texture wchand_arm (16x16:
 * the sleeve then the skin of steve.png's right arm, CC0 Rosources).
 * Lot 0.1.893: the equipped armor is drawn on the arm as tinted bands of the
 * same arm tile: helmet shoulder cap (t 0..180), chestplate sleeve
 * (t 120..620), leggings cuff (t 620..790) and boots glove (t 850..1000),
 * each in its material colour, like Minecraft shows the armor on the arm. */
#define ARM_P0X 30802
#define ARM_P0Y (-23593)
#define ARM_P0Z 28836
#define ARM_P1X 17039
#define ARM_P1Y (-12452)
#define ARM_P1Z 32768
static void arm_band(int t0, int t1, fix lift, fix toward,
                     int tr, int tg, int tb, int shade)
{
    const fix Uy = 5243;                                   /* thickness 0.08 up */
    const fix Vx = 1966, Vz = 2621;                        /* depth (0.03, 0.04) */
    fix ax = ARM_P0X + (fix)(((int64_t)(ARM_P1X - ARM_P0X) * t0) / 1000);
    fix ay = ARM_P0Y + (fix)(((int64_t)(ARM_P1Y - ARM_P0Y) * t0) / 1000);
    fix az = ARM_P0Z + (fix)(((int64_t)(ARM_P1Z - ARM_P0Z) * t0) / 1000);
    fix bx = ARM_P0X + (fix)(((int64_t)(ARM_P1X - ARM_P0X) * t1) / 1000);
    fix by = ARM_P0Y + (fix)(((int64_t)(ARM_P1Y - ARM_P0Y) * t1) / 1000);
    fix bz = ARM_P0Z + (fix)(((int64_t)(ARM_P1Z - ARM_P0Z) * t1) / 1000);
    ay += lift; by += lift; az -= toward; bz -= toward;
    r_tex = wchand_arm;
    r_cut = 1;
    r_small = 1;
    r_fog_on = 0;
    r_blend = 0;
    r_refl = 0;
    r_tint_r = tr; r_tint_g = tg; r_tint_b = tb;
    r_tile = 0;
    for (int face = 0; face < 2; face++) {
        fix px[4], py[4], pz[4], uu[4], vv[4];
        if (face == 0) {
            /* front face: A (u0 v0), A+U (u16 v0), B+U (u16 v16), B */
            px[0] = ax;       py[0] = ay;       pz[0] = az;
            px[1] = ax;       py[1] = ay + Uy;  pz[1] = az;
            px[2] = bx;       py[2] = by + Uy;  pz[2] = bz;
            px[3] = bx;       py[3] = by;       pz[3] = bz;
            uu[0] = 0; uu[1] = 16 * FQ; uu[2] = 16 * FQ; uu[3] = 0;
            vv[0] = 0; vv[1] = 0;       vv[2] = 16 * FQ; vv[3] = 16 * FQ;
            r_m = shade;
            r_lr = r_lg = r_lb = 256;
        } else {
            /* top face: A+U, A+U+V, B+U+V, B+U */
            px[0] = ax;       py[0] = ay + Uy; pz[0] = az;
            px[1] = ax + Vx;  py[1] = ay + Uy; pz[1] = az + Vz;
            px[2] = bx + Vx;  py[2] = by + Uy; pz[2] = bz + Vz;
            px[3] = bx;       py[3] = by + Uy; pz[3] = bz;
            uu[0] = 0; uu[1] = 16 * FQ; uu[2] = 16 * FQ; uu[3] = 0;
            vv[0] = 0; vv[1] = 0;       vv[2] = 16 * FQ; vv[3] = 16 * FQ;
            r_m = 252;
            r_lr = r_lg = r_lb = 256;
        }
        struct cpoly in[4];
        for (int k = 0; k < 4; k++) {
            in[k].x = px[k]; in[k].y = py[k]; in[k].z = pz[k];
            in[k].u = uu[k]; in[k].v = vv[k];
        }
        raster_poly(in);
    }
}
static void draw_arm_view(void)
{
    arm_band(0, 1000, 0, 0, 256, 256, 256, 232);
    /* armor colours per tier: 1 leather, 2 iron, 3 diamond, 4 gold */
    static const int acol[5][3] = {
        { 256, 256, 256 }, { 214, 168, 122 }, { 236, 240, 248 }, { 150, 228, 242 },
        { 250, 208, 76 }
    };
    int tier[4];
    for (int i = 0; i < 4; i++) tier[i] = wcui_armor_tier(i);
    if (tier[0] > 0) arm_band(0, 180, 260, 420, acol[tier[0]][0], acol[tier[0]][1], acol[tier[0]][2], 236);
    if (tier[1] > 0) arm_band(150, 620, 0, 380, acol[tier[1]][0], acol[tier[1]][1], acol[tier[1]][2], 232);
    if (tier[2] > 0) arm_band(620, 790, 0, 380, acol[tier[2]][0], acol[tier[2]][1], acol[tier[2]][2], 232);
    if (tier[3] > 0) arm_band(850, 1000, 0, 380, acol[tier[3]][0], acol[tier[3]][1], acol[tier[3]][2], 232);
}

/* Filmic tonemap + saturation (lot 0.1.707): a gentle S-curve LUT lifts the
 * contrast of the 8-bit render and the chroma is boosted by ~17%, so the
 * picture is richer without clipping the highlights. */
static uint8_t tm_lut[256];
static int tm_ready;
static void tonemap_init(void)
{
    for (int i = 0; i < 256; i++) {
        int s = (int)(((int64_t)i * i * (3 * 255 - 2 * i)) / (255 * 255));
        int v = ((i * 170 + s * 86) >> 8) + 8;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        tm_lut[i] = (uint8_t)v;
    }
    tm_ready = 1;
}
static inline uint32_t tone_px(uint32_t c)
{
    int r = (int)((c >> 16) & 255), g = (int)((c >> 8) & 255), b = (int)(c & 255);
    int l = (r * 77 + g * 150 + b * 29) >> 8;
    r = l + (((r - l) * 300) >> 8);
    g = l + (((g - l) * 300) >> 8);
    b = l + (((b - l) * 300) >> 8);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return ((uint32_t)tm_lut[r] << 16) | ((uint32_t)tm_lut[g] << 8) | (uint32_t)tm_lut[b];
}

/* Panorama camera (title screen): the world seen from a slowly turning point. */
static int pano_mode;
static fix pano_x, pano_y, pano_z;
static int pano_yaw, pano_pitch;


/* Thin blended line between two world points (Q16), z-tested against the
 * opaque z-buffer: shoreline foam along water edges and the glass frame. */
static void draw_edge_line(fix x0, fix y0, fix z0, fix x1, fix y1, fix z1,
                           int r, int g, int b, int alpha)
{
    fix ax = x0 - cam_ox, ay = y0 - cam_oy, az = z0 - cam_oz;
    fix bx = x1 - cam_ox, by = y1 - cam_oy, bz = z1 - cam_oz;
    fix da = fmul(ax, cam_fx) + fmul(ay, cam_fy) + fmul(az, cam_fz);
    fix db = fmul(bx, cam_fx) + fmul(by, cam_fy) + fmul(bz, cam_fz);
    if (da < FQ / 4 || db < FQ / 4) return;
    fix acx = fmul(ax, cam_rx) + fmul(az, cam_rz);
    fix acy = fmul(ax, cam_ux) + fmul(ay, cam_uy) + fmul(az, cam_uz);
    fix bcx = fmul(bx, cam_rx) + fmul(bz, cam_rz);
    fix bcy = fmul(bx, cam_ux) + fmul(by, cam_uy) + fmul(bz, cam_uz);
    fix ia = rcp16(da), ib = rcp16(db);
    fix fa = fmul(cam_focal_q, ia), fb = fmul(cam_focal_q, ib);
    int x0p = view_rw / 2 + (int)(((int64_t)acx * fa) >> 32);
    int y0p = view_rh / 2 - (int)(((int64_t)acy * fa) >> 32);
    int x1p = view_rw / 2 + (int)(((int64_t)bcx * fb) >> 32);
    int y1p = view_rh / 2 - (int)(((int64_t)bcy * fb) >> 32);
    int dx = x1p - x0p, dy = y1p - y0p;
    int sx = dx < 0 ? -dx : dx, sy = dy < 0 ? -dy : dy;
    int steps = sx > sy ? sx : sy;
    if (steps < 1) steps = 1;
    if (steps > 500) return;
    for (int i = 0; i <= steps; i++) {
        int x = x0p + (dx * i) / steps, y = y0p + (dy * i) / steps;
        if (x < 0 || y < 0 || x >= view_rw || y >= view_rh) continue;
        int p = y * view_rw + x;
        int32_t invz = (int32_t)(ia + ((int64_t)(ib - ia) * i) / steps);
        if ((uint32_t)invz <= view_zb[p]) continue;
        uint32_t dst = view_fb[p];
        int k = alpha, ik = 256 - k;
        int dr = (((int)((dst >> 16) & 255)) * ik + r * k) >> 8;
        int dg = (((int)((dst >> 8) & 255)) * ik + g * k) >> 8;
        int dbl = (((int)(dst & 255)) * ik + b * k) >> 8;
        view_fb[p] = pack_rgb(dr, dg, dbl);
    }
}

/* Particles (lot 0.1.764): camera-facing soft dots for torch smoke and lava
 * embers, short slanted streaks for rain, blended over the frame and depth
 * tested against the opaque z-buffer. */
static void draw_particles(void)
{
    int dayl = (int)(day_light >> 16);
    if (dayl < 40) dayl = 40;
    for (int i = 0; i < MAX_PARTICLES; i++) {
        struct particle *p = &parts[i];
        if (!p->life) continue;
        fix vx = p->x - cam_ox, vy = p->y - cam_oy, vz = p->z - cam_oz;
        fix camx = fmul(vx, cam_rx) + fmul(vz, cam_rz);
        fix camy = fmul(vx, cam_ux) + fmul(vy, cam_uy) + fmul(vz, cam_uz);
        fix camz = fmul(vx, cam_fx) + fmul(vy, cam_fy) + fmul(vz, cam_fz);
        if (camz < FQ / 2) continue;
        if (camz > (r_maxd << 16)) continue;
        fix fc = fmul(cam_focal_q, rcp16(camz));
        uint32_t invz = (uint32_t)rcp16(camz);
        int sx = view_rw / 2 + (int)(((int64_t)camx * fc) >> 32);
        int sy = view_rh / 2 - (int)(((int64_t)camy * fc) >> 32);
        if (p->kind == PART_RAIN) {
            int len = (int)(((int64_t)(FQ * 2 / 5) * fc) >> 32);
            if (len < 2) len = 2;
            if (len > 16) len = 16;
            int slant = len / 4;
            int fade = 150 * p->life / p->maxlife;
            for (int t = 0; t <= len; t++) {
                int x = sx - (slant * t) / len, y = sy + t;
                if (x < 0 || y < 0 || x >= view_rw || y >= view_rh) continue;
                int q = y * view_rw + x;
                if (invz <= view_zb[q]) continue;
                uint32_t dst = view_fb[q];
                int k = fade, ik = 256 - k;
                view_fb[q] = pack_rgb((((int)((dst >> 16) & 255)) * ik + 190 * k) >> 8,
                                      (((int)((dst >> 8) & 255)) * ik + 210 * k) >> 8,
                                      (((int)(dst & 255)) * ik + 240 * k) >> 8);
            }
            continue;
        }
        int rad = (int)(((int64_t)(p->kind == PART_SMOKE ? (FQ / 7) : (FQ / 14)) * fc) >> 32);
        if (p->kind == PART_SMOKE) rad += p->size;
        if (rad < 1) rad = 1;
        if (rad > 9) rad = 9;
        int lifeq = (int)p->life * 200 / (int)p->maxlife;
        int cr, cg, cb;
        if (p->kind == PART_SMOKE) {
            cr = 170 * dayl / 255; cg = 170 * dayl / 255; cb = 176 * dayl / 255;
        } else {
            cr = 255; cg = 150 + (int)((p->life * 70) % 70); cb = 48;
        }
        int r2 = rad * rad;
        for (int dy = -rad; dy <= rad; dy++) {
            int y = sy + dy;
            if (y < 0 || y >= view_rh) continue;
            for (int dx = -rad; dx <= rad; dx++) {
                if (dx * dx + dy * dy > r2) continue;
                int x = sx + dx;
                if (x < 0 || x >= view_rw) continue;
                int q = y * view_rw + x;
                if (invz <= view_zb[q]) continue;
                uint32_t dst = view_fb[q];
                int k = lifeq, ik = 256 - k;
                view_fb[q] = pack_rgb((((int)((dst >> 16) & 255)) * ik + cr * k) >> 8,
                                      (((int)((dst >> 8) & 255)) * ik + cg * k) >> 8,
                                      (((int)(dst & 255)) * ik + cb * k) >> 8);
            }
        }
    }
}

/* Edge filter (FXAA-like) on a wxh image: at a pixel whose luminance jumps
 * against its 4 neighbours the edge axis is the one with the larger luminance
 * step; the pixel is then blended half way with the two neighbours ON that
 * edge (the other axis). Flat areas keep their exact colour. Luminance is
 * computed once per pixel into three rolling rows, so the pass is cheap on
 * the emulated CPU. No tonemap here: the caller applies it. */
static void fxaa_filter(const uint32_t *src, uint32_t *dst, int w, int h)
{
    static uint16_t lrow[3][MAX_RW];
    int lf = -1;
    for (int y = 0; y < h; y++) {
        int y0 = y > 0 ? y - 1 : 0, y1 = y + 1 < h ? y + 1 : h - 1;
        while (lf < y1) {
            lf++;
            const uint32_t *lr = &src[lf * w];
            uint16_t *ld = lrow[lf % 3];
            for (int x = 0; x < w; x++) ld[x] = (uint16_t)aa_lum(lr[x]);
        }
        const uint32_t *row = &src[y * w];
        const uint32_t *rown = &src[y0 * w];
        const uint32_t *rows = &src[y1 * w];
        const uint16_t *lc_ = lrow[y % 3];
        const uint16_t *ln_ = lrow[y0 % 3];
        const uint16_t *ls_ = lrow[y1 % 3];
        uint32_t *d = &dst[y * w];
        for (int x = 0; x < w; x++) {
            int x0 = x > 0 ? x - 1 : 0, x1 = x + 1 < w ? x + 1 : w - 1;
            uint32_t c = row[x];
            int lc = lc_[x], ln = ln_[x], ls = ls_[x], lw = lc_[x0], le = lc_[x1];
            int lo = lc, hi = lc;
            if (ln < lo) lo = ln; else if (ln > hi) hi = ln;
            if (ls < lo) lo = ls; else if (ls > hi) hi = ls;
            if (lw < lo) lo = lw; else if (lw > hi) hi = lw;
            if (le < lo) lo = le; else if (le > hi) hi = le;
            uint32_t res = c;
            if (hi - lo > 28) {
                int dh = ln - ls; if (dh < 0) dh = -dh;
                int dv = lw - le; if (dv < 0) dv = -dv;
                uint32_t a, b; int la, lb;
                if (dh >= dv) { a = row[x0]; b = row[x1]; la = lw; lb = le; }
                else { a = rown[x]; b = rows[x]; la = ln; lb = ls; }
                int ld = la - lb; if (ld < 0) ld = -ld;
                if (ld < hi - lo) {
                    int r = ((int)((c >> 16) & 255) * 2 + (int)((a >> 16) & 255) + (int)((b >> 16) & 255)) >> 2;
                    int g = ((int)((c >> 8) & 255) * 2 + (int)((a >> 8) & 255) + (int)((b >> 8) & 255)) >> 2;
                    int bl = ((int)(c & 255) * 2 + (int)(a & 255) + (int)(b & 255)) >> 2;
                    res = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
                }
            }
            d[x] = tone_px(res);
        }
    }
}

static void render_world(int ww, int wh)
{
    /* Anti-aliasing mode (aa_ssaa in wincraft.c, /aa and auto fallback):
     *   SSAA 2x: the scene is rendered at 2x the output resolution into the
     *            frame buffer and every output pixel is the box average of
     *            its 2x2 internal samples (real 2x supersampling).
     *   FXAA:    one internal pixel per output pixel, then the edge filter
     *            post pass at the end of this function.
     * view_out always holds the output frame, view_w x view_h, blitted 1:1. */
    int ow = ww, oh = wh;
    if (ow < 1) ow = 1;
    if (oh < 1) oh = 1;
    if (ow > MAX_OW) ow = MAX_OW;
    if (oh > MAX_OH) oh = MAX_OH;
    int ssaa = aa_ssaa;
    int ssf = ssaa ? (aa_ssf >= 3 ? 3 : 2) : 0;   /* supersampling factor: 2x or 3x */
    if (ssf > 2 && (ow * ssf > MAX_RW || oh * ssf > MAX_RH)) ssf = 2;
    int half = aa_half && !ssaa;   /* last-resort slow host tier: half res + FXAA + bilinear 2x upscale */
    r_fast = !ssaa;                /* full trilinear + 4x aniso on the FXAA path */
    r_ssaa_tier = ssaa;            /* SSAA path: one bilinear tap at the footprint mip */
    int rw = ssf ? ow * ssf : half ? (ow + 1) / 2 : ow;
    int rh = ssf ? oh * ssf : half ? (oh + 1) / 2 : oh;
    if (rw > MAX_RW) { rw = ow = MAX_RW / 2; }
    if (rh > MAX_RH) { rh = oh = MAX_RH / 2; }
    view_w = ow; view_h = oh;
    view_rw = rw; view_rh = rh;
    {
        /* render-mode proof: one line each time the active render path or
         * the frame sizes change, so a capture log shows the real path */
        static int plog_sig = -1, plog_w = -1, plog_h = -1;
        int sig = ssaa ? (ssf >= 3 ? 3 : 2) : half ? 1 : 0;
        if (sig != plog_sig || ow != plog_w || oh != plog_h) {
            plog_sig = sig; plog_w = ow; plog_h = oh;
            serial_write("wincraft: frame ");
            serial_write_dec((uint64_t)ow); serial_write("x"); serial_write_dec((uint64_t)oh);
            serial_write(" render "); serial_write_dec((uint64_t)rw); serial_write("x"); serial_write_dec((uint64_t)rh);
            if (ssaa) {
                serial_write(" aa ssaa"); serial_write_dec((uint64_t)ssf); serial_write("x full-res\n");
            } else if (half) {
                serial_write(" aa half-res bilinear fxaa\n");
            } else {
                serial_write(" aa fxaa full-res\n");
            }
        }
    }
    uint64_t pf0 = timer_ticks(), pf_sky, pf_clr, pf_blk, pf_liq, pf_ent, pf_end;
    rcp8_init();
    r_blend = 0;
    /* water and lava animation: 8 frames each, about 25 frames per second */
    {
        int af = (int)((timer_ticks() >> 2) & 7);
        for (int i = 0; i < TEX_TEXELS; i++) {
            tex_atlas[T_WATER][i] = water_anim[af][i];
            tex_atlas[T_LAVA][i] = lava_anim[af][i];
        }
        tex_mip_build(T_WATER);
        tex_mip_build(T_LAVA);
    }

    compute_sky();
    if (weather_rain && !dim) {
        /* rainy sky: darker zenith and horizon, greyer clouds */
        sky_r = fmul(sky_r, 53000); sky_g = fmul(sky_g, 53000); sky_b = fmul(sky_b, 53000);
        horizon_r = fmul(horizon_r, 53000); horizon_g = fmul(horizon_g, 53000); horizon_b = fmul(horizon_b, 53000);
    }
    {
        int l = (int)(day_light >> 16);
        if (weather_rain && !dim) l = l * 4 / 5;
        if (l > 235) l = 235;
        int cr = l + 18, cg = l + 18, cb = l + 24;
        if (cr > 255) cr = 255;
        if (cg > 255) cg = 255;
        if (cb > 255) cb = 255;
        cloud_cr = cr << 16; cloud_cg = cg << 16; cloud_cb = cb << 16;
    }
    int vyaw = pano_mode ? pano_yaw : yaw;
    int vpitch = pano_mode ? pano_pitch : pitch;
    fix vox = pano_mode ? pano_x : px;
    fix voy = (pano_mode ? pano_y : py) + EYE_HEIGHT;
    fix voz = pano_mode ? pano_z : pz;
    /* third-person camera (lot 0.1.814): the eye stays the ray-cast origin,
     * the camera moves 4 blocks back (mode 1) or 4 blocks in front and turns
     * around to face the player (mode 2). The boom stops before a solid
     * block so the camera never sits inside terrain. */
    if (!pano_mode && cam_mode) {
        int sy = qsin(yaw), cy = qcos(yaw), sp = qsin(pitch), cp = qcos(pitch);
        fix fx = fmul(sy, cp), fy = sp, fz = -fmul(cy, cp);
        fix dx = cam_mode == 1 ? -fx : fx;
        fix dy = cam_mode == 1 ? -fy : fy;
        fix dz = cam_mode == 1 ? -fz : fz;
        fix dist = 4 * FQ;
        fix ey = py + EYE_HEIGHT;
        for (fix d = FQ / 4; d <= 4 * FQ; d += FQ / 8) {
            int bx = (int)((px + fmul(dx, d)) >> 16);
            int by = (int)((ey + fmul(dy, d)) >> 16);
            int bz = (int)((pz + fmul(dz, d)) >> 16);
            if (bx < 0 || bx >= WX || by < 0 || by >= WY || bz < 0 || bz >= WZ) { dist = d - FQ / 8; break; }
            uint8_t b = world[widx(bx, by, bz)];
            if (bdef[b].solid && !is_liquid(b) && !is_plant(b)) { dist = d - FQ / 8; break; }
        }
        if (dist < FQ / 4) dist = FQ / 4;
        vox = px + fmul(dx, dist);
        voy = ey + fmul(dy, dist);
        voz = pz + fmul(dz, dist);
        if (cam_mode == 2) { vyaw = (yaw + 512) & 1023; vpitch = -pitch; }
    }
    {
        int sy = qsin(vyaw), cy = qcos(vyaw), sp = qsin(vpitch), cp = qcos(vpitch);
        cam_fx = fmul(sy, cp); cam_fy = sp; cam_fz = -fmul(cy, cp);
        cam_rx = cy; cam_rz = sy;
        cam_ux = -fmul(sp, sy); cam_uy = cp; cam_uz = fmul(sp, cy);
    }
    cam_ox = vox; cam_oy = voy; cam_oz = voz;
    fix tanh = tan_half_q16();
    fix aspect = (fix)(((int64_t)rw << 16) / rh);
    cam_focal_q = (fix)(((int64_t)(rh / 2) << 32) / tanh);   /* Q16 pixels */
    int maxdist = wcui_opt_distance();
    if (maxdist > 48) maxdist = 48;
    r_maxd = maxdist;
    fix max_t = maxdist << 16;
    /* lot 0.1.841: dense crimson haze in the Nether (fog colour comes from
     * the horizon colour set by compute_sky) */
    fix fogstart = fmul(max_t, dim ? 34000 : 64000);   /* lot 0.1.934: 64 % (Nether 34 %) */
    r_fogstart0 = fogstart;
    r_fogmaxt = max_t;
    r_fogk0 = (fix)(((int64_t)256 << 16) / (max_t - fogstart));
    r_fogstart = fogstart;
    r_fogk = r_fogk0;
    r_fr = (int)(horizon_r >> 16); r_fg = (int)(horizon_g >> 16); r_fb = (int)(horizon_b >> 16);
    /* water reflection colour: sky zenith blended with the horizon */
    r_rl_r = ((int)(sky_r >> 16) + (int)(horizon_r >> 16)) / 2;
    r_rl_g = ((int)(sky_g >> 16) + (int)(horizon_g >> 16)) / 2;
    r_rl_b = ((int)(sky_b >> 16) + (int)(horizon_b >> 16)) / 2;

    /* --- sky: gradient, sun, moon, stars, clouds (128x96 grid, bilinear) --- */
    fix denom = fmul(aspect, tanh);
    {
        enum { SW = 128, SH = 96 };
        static uint32_t sky_coarse[SW * SH];
        for (int j = 0; j < SH; j++) {
            int yc = (j * rh + rh / 2) / SH;                 /* pixel row of the tile centre */
            fix v = (fix)(((int64_t)(rh - 2 * yc - 1) * tanh) / rh);
            fix upv_x = fmul(cam_ux, v), upv_y = fmul(cam_uy, v), upv_z = fmul(cam_uz, v);
            fix row_dy = cam_fy + upv_y;
            sky_row_dy = row_dy;
            fix t = row_dy < 0 ? 0 : row_dy;
            if (t > FQ) t = FQ;
            sky_row_r = horizon_r + fmul(t, sky_r - horizon_r);
            sky_row_g = horizon_g + fmul(t, sky_g - horizon_g);
            sky_row_b = horizon_b + fmul(t, sky_b - horizon_b);
            fix u0 = (fix)(((int64_t)(1 - rw) * denom) / rw);
            fix u1 = (fix)(((int64_t)(rw - 1) * denom) / rw);
            fix dx0 = cam_fx + fmul(cam_rx, u0) + upv_x, dx1 = cam_fx + fmul(cam_rx, u1) + upv_x;
            fix dz0 = cam_fz + fmul(cam_rz, u0) + upv_z, dz1 = cam_fz + fmul(cam_rz, u1) + upv_z;
            fix sdy = fmul(row_dy, sun_dy);
            fix s0 = fmul(dx0, sun_dx) + sdy + fmul(dz0, sun_dz);
            fix s1 = fmul(dx1, sun_dx) + sdy + fmul(dz1, sun_dz);
            sky_row_sun0 = s0;
            sky_row_dsun = (fix)(((int64_t)(s1 - s0) * 128) / rw);
            sky_row_sunctr = (!dim && sun_dy > 0) ? ((s0 > 60000 || s1 > 60000)) : ((s0 < -60000 || s1 < -60000));
            sky_row_stars = (!dim && is_night_now && row_dy > 0) ? 1 : 0;
            if (!dim && CLOUDS_ON && row_dy > 6000) {
                fix invh = fdiv((fix)(56 << 16), row_dy);
                fix cx0 = fmul(dx0, invh) + cloud_x, cx1 = fmul(dx1, invh) + cloud_x;
                fix cz0 = fmul(dz0, invh) + cloud_z, cz1 = fmul(dz1, invh) + cloud_z;
                int fade = ((row_dy - 6000) * 110) >> 14;
                if (fade > 150) fade = 150;
                sky_row_cx0 = (fix)(cx0 >> 3);
                sky_row_dcx = (fix)((((int64_t)(cx1 - cx0) * 128) / rw) >> 3);
                sky_row_cz0 = (fix)(cz0 >> 3);
                sky_row_dcz = (fix)((((int64_t)(cz1 - cz0) * 128) / rw) >> 3);
                sky_row_fade = fade;
            } else {
                sky_row_fade = 0;
            }
            for (int i = 0; i < SW; i++) {
                int xp = (i * rw + rw / 2) / SW;
                fix u = (fix)(((int64_t)(2 * xp + 1 - rw) * denom) / rw);
                fix dx = cam_fx + fmul(cam_rx, u) + upv_x;
                fix dz = cam_fz + fmul(cam_rz, u) + upv_z;
                sky_coarse[j * SW + i] = sky_pixel_color(dx, dz, xp);
            }
        }
        /* expand the sky grid to the frame with bilinear interpolation:
         * smooth gradient, smooth cloud shapes and soft sun halo, no
         * blocky sky tiles */
        static int16_t sx0[MAX_RW], sfx[MAX_RW];
        for (int x = 0; x < rw; x++) {
            int gx = (int)(((int64_t)((2 * x + 1) * SW - rw) * 256) / (2 * rw));
            if (gx < 0) gx = 0;
            sx0[x] = (int16_t)(gx >> 8);
            sfx[x] = (int16_t)(gx & 255);
        }
        /* separable expansion (lot 0.1.859): each coarse row is expanded
         * horizontally once into sky_hrow (SH rows, 12x fewer pixels than
         * the frame), then every output row only blends the two neighbouring
         * expanded rows: the image is identical to the 4-tap per-pixel
         * expansion but costs about half the work in SSAA */
        static uint32_t sky_hrow[SH][MAX_RW];
        for (int j = 0; j < SH; j++) {
            const uint32_t *r0 = &sky_coarse[j * SW];
            uint32_t *hr = sky_hrow[j];
            for (int x = 0; x < rw; x++) {
                int i0 = sx0[x], i1 = i0 + 1 < SW ? i0 + 1 : SW - 1;
                int fx = sfx[x], ix = 256 - fx;
                uint32_t a = r0[i0], b = r0[i1];
                int rr = ((int)((a >> 16) & 255) * ix + (int)((b >> 16) & 255) * fx) >> 8;
                int gg = ((int)((a >> 8) & 255) * ix + (int)((b >> 8) & 255) * fx) >> 8;
                int bb = ((int)(a & 255) * ix + (int)(b & 255) * fx) >> 8;
                hr[x] = ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
        }
        for (int y = 0; y < rh; y++) {
            int gy = (int)(((int64_t)((2 * y + 1) * SH - rh) * 256) / (2 * rh));
            if (gy < 0) gy = 0;
            int j0 = gy >> 8, fy = gy & 255;
            if (j0 > SH - 1) { j0 = SH - 1; fy = 0; }
            int j1 = j0 + 1 < SH ? j0 + 1 : SH - 1;
            const uint32_t *r0 = sky_hrow[j0];
            const uint32_t *r1 = sky_hrow[j1];
            uint32_t *rowp = &view_fb[y * rw];
            int iy = 256 - fy;
            for (int x = 0; x < rw; x++) {
                uint32_t a = r0[x], b = r1[x];
                int rr = ((int)((a >> 16) & 255) * iy + (int)((b >> 16) & 255) * fy) >> 8;
                int gg = ((int)((a >> 8) & 255) * iy + (int)((b >> 8) & 255) * fy) >> 8;
                int bb = ((int)(a & 255) * iy + (int)(b & 255) * fy) >> 8;
                rowp[x] = ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
        }
    }
    pf_sky = timer_ticks();
    memset(view_zb, 0, (size_t)rw * rh * 4);
    memset(view_lzb, 0, (size_t)rw * rh * 4);
    pf_clr = timer_ticks();

    /* --- block faces: walk the visible chunks ----------------------------- */
    fix limx = fmul(aspect, tanh);
    r_limx = limx;
    r_tanh = tanh;
    int radc = (maxdist + CH) / CH;
    int ccx = (int)(cam_ox >> 16) / CH, ccz = (int)(cam_oz >> 16) / CH;
    /* keep the chunks that pass the distance and frustum tests, nearest first:
     * nearer faces fill the z-buffer early and reject the far ones cheaply */
    enum { MAX_CL = (2 * 7 + 1) * (2 * 7 + 1) };
    int clist[MAX_CL]; int64_t cdist[MAX_CL]; int nc = 0;
    for (int cz = ccz - radc; cz <= ccz + radc; cz++) {
        if (cz < 0 || cz >= NCZ) continue;
        for (int cx = ccx - radc; cx <= ccx + radc; cx++) {
            if (cx < 0 || cx >= NCX) continue;
            int ci = cz * NCX + cx;
            if (!chunk_nfaces[ci]) continue;
            fix dxc = ((cx * CH + CH / 2) << 16) - cam_ox;
            fix dzc = ((cz * CH + CH / 2) << 16) - cam_oz;
            int64_t d2 = (int64_t)dxc * dxc + (int64_t)dzc * dzc;
            int64_t lim = (int64_t)(maxdist + CH) << 16;
            if (d2 > lim * lim) continue;
            int x0 = cx * CH, z0 = cz * CH;
            int ya = chunk_ymin[ci], yb = chunk_ymax[ci] + 1;
            int all_left = 1, all_right = 1, all_top = 1, all_bot = 1, all_back = 1;
            for (int k = 0; k < 8; k++) {
                fix wx = (fix)(((x0 + ((k & 1) ? CH : 0)) << 16) - cam_ox);
                fix wy = (fix)(((k & 2) ? yb : ya) << 16) - cam_oy;
                fix wz = (fix)(((z0 + ((k & 4) ? CH : 0)) << 16) - cam_oz);
                fix px_ = fmul(wx, cam_rx) + fmul(wz, cam_rz);
                fix py_ = fmul(wx, cam_ux) + fmul(wy, cam_uy) + fmul(wz, cam_uz);
                fix pz_ = fmul(wx, cam_fx) + fmul(wy, cam_fy) + fmul(wz, cam_fz);
                if (pz_ >= -FQ) all_back = 0;
                if (px_ <= fmul(pz_, limx) + FQ) all_right = 0;
                if (px_ >= -fmul(pz_, limx) - FQ) all_left = 0;
                if (py_ <= fmul(pz_, tanh) + FQ) all_top = 0;
                if (py_ >= -fmul(pz_, tanh) - FQ) all_bot = 0;
            }
            if (all_left || all_right || all_top || all_bot || all_back) continue;
            if (nc >= MAX_CL) break;
            int q = nc++;
            while (q > 0 && cdist[q - 1] > d2) { clist[q] = clist[q - 1]; cdist[q] = cdist[q - 1]; q--; }
            clist[q] = ci; cdist[q] = d2;
        }
    }
    const uint32_t *ttex = torch_anim[(int)((timer_ticks() >> 2) & 3)];
    for (int k = 0; k < nc; k++) {
        int ci = clist[k];
        int cx = ci % NCX, cz = ci / NCX;
        int x0 = cx * CH, z0 = cz * CH;
        int nf = chunk_nfaces[ci];
        const uint32_t *fl = chunk_faces[ci];
        for (int i = 0; i < nf; i++) {
            uint32_t f = fl[i];
            int lx = (int)(f & 7), lz = (int)((f >> 3) & 7), fy = (int)((f >> 6) & 63);
            int dir = (int)((f >> 12) & 7), blk = (int)((f >> 15) & 255);
            draw_face(x0 + lx, fy, z0 + lz, dir, blk);
        }
        int nt = chunk_ntorch[ci];
        for (int i = 0; i < nt; i++) {
            uint16_t t = chunk_torch[ci][i];
            {
                int tk = (int)((t >> 12) & 7);
                const uint32_t *tt = tk == 6 ? rt_torch_tex[0] : tk == 7 ? rt_torch_tex[1] : ttex;
                draw_torch(x0 + (int)(t & 7), (int)((t >> 6) & 63), z0 + (int)((t >> 3) & 7), tk, tt);
            }
        }
        int nd = chunk_ndoor[ci];
        for (int i = 0; i < nd; i++) {
            uint32_t t = chunk_door[ci][i];
            draw_door(x0 + (int)(t & 7), (int)((t >> 6) & 63), z0 + (int)((t >> 3) & 7), (int)((t >> 12) & 127));
        }
        int nb = chunk_nbox[ci];
        for (int i = 0; i < nb; i++) {
            uint32_t t = chunk_box[ci][i];
            draw_shape(x0 + (int)(t & 7), (int)((t >> 6) & 63), z0 + (int)((t >> 3) & 7), (int)((t >> 12) & 255));
        }
    }

    pf_blk = timer_ticks();
    /* --- water and lava: blended pass, far to near -------------------------
     * Nothing was written to the z-buffer for them: each pixel is depth-tested
     * against the opaque geometry only (hidden under a nearer block, drawn
     * in front of a farther seabed) and blended with the pixel already in
     * the frame. The faces are sorted by depth along the view axis (farthest
     * first), and view_lzb refuses any liquid fragment that would land behind
     * one already blended at that pixel, so liquid faces always composite
     * from the far one to the near one. Faces between two cells of the same
     * liquid do not exist (face_transparent). */
    {
        enum { MAX_TF = 1536, WATER_ALPHA = 140, GLASS_ALPHA = 168, LAVA_ALPHA = 232 };
        static int16_t tf_x0[MAX_TF], tf_z0[MAX_TF];
        static int32_t tf_d[MAX_TF];
        static uint32_t tf_f[MAX_TF];
        int ntf = 0;
        for (int k = 0; k < nc; k++) {
            int ci = clist[k];
            int nt = chunk_ntfaces[ci];
            if (!nt) continue;
            int x0 = (ci % NCX) * CH, z0 = (ci / NCX) * CH;
            const uint32_t *fl = chunk_tfaces[ci];
            for (int i = 0; i < nt && ntf < MAX_TF; i++) {
                uint32_t f = fl[i];
                int dx = x0 + (int)(f & 7) - (cam_ox >> 16);
                int dy = (int)((f >> 6) & 63) - (cam_oy >> 16);
                int dz = z0 + (int)((f >> 3) & 7) - (cam_oz >> 16);
                int q = ntf++;
                tf_f[q] = f; tf_x0[q] = (int16_t)x0; tf_z0[q] = (int16_t)z0;
                tf_d[q] = fmul(dx * FQ, cam_fx) + fmul(dy * FQ, cam_fy) + fmul(dz * FQ, cam_fz);
                while (q > 0 && tf_d[q - 1] < tf_d[q]) {      /* farthest first along the view axis */
                    int32_t td = tf_d[q - 1]; tf_d[q - 1] = tf_d[q]; tf_d[q] = td;
                    uint32_t tff = tf_f[q - 1]; tf_f[q - 1] = tf_f[q]; tf_f[q] = tff;
                    int16_t tx = tf_x0[q - 1]; tf_x0[q - 1] = tf_x0[q]; tf_x0[q] = tx;
                    int16_t tz = tf_z0[q - 1]; tf_z0[q - 1] = tf_z0[q]; tf_z0[q] = tz;
                    q--;
                }
            }
        }
        for (int k = 0; k < ntf; k++) {
            uint32_t f = tf_f[k];
            int blk = (int)((f >> 15) & 255);
            r_blend = (blk == WC_B_WATER) ? WATER_ALPHA : (blk == WC_B_GLASS) ? GLASS_ALPHA :
                      is_portal(blk) ? GLASS_ALPHA : LAVA_ALPHA;
            int bx_ = tf_x0[k] + (int)(f & 7), by_ = (int)((f >> 6) & 63), bz_ = tf_z0[k] + (int)((f >> 3) & 7);
            int fdir = (int)((f >> 12) & 7);
            draw_face(bx_, by_, bz_, fdir, blk);
            r_blend = 0;
            if (blk == WC_B_WATER && fdir == 2) {
                /* shoreline foam: bright line along each top edge whose
                 * horizontal neighbour is not water */
                fix x0w = (fix)(bx_ << 16), x1w = (fix)((bx_ + 1) << 16);
                fix z0w = (fix)(bz_ << 16), z1w = (fix)((bz_ + 1) << 16);
                fix yw = (fix)((by_ << 16) + 4500);
                int nb;
                if (bx_ > 0) { nb = world[widx(bx_ - 1, by_, bz_)]; if (nb != WC_B_WATER && nb != WC_B_ICE) draw_edge_line(x0w, yw, z0w, x0w, yw, z1w, 232, 244, 255, 120); }
                if (bx_ < WX - 1) { nb = world[widx(bx_ + 1, by_, bz_)]; if (nb != WC_B_WATER && nb != WC_B_ICE) draw_edge_line(x1w, yw, z0w, x1w, yw, z1w, 232, 244, 255, 120); }
                if (bz_ > 0) { nb = world[widx(bx_, by_, bz_ - 1)]; if (nb != WC_B_WATER && nb != WC_B_ICE) draw_edge_line(x0w, yw, z0w, x1w, yw, z0w, 232, 244, 255, 120); }
                if (bz_ < WZ - 1) { nb = world[widx(bx_, by_, bz_ + 1)]; if (nb != WC_B_WATER && nb != WC_B_ICE) draw_edge_line(x0w, yw, z1w, x1w, yw, z1w, 232, 244, 255, 120); }
            } else if (blk == WC_B_GLASS) {
                /* glass frame: bright outline on each edge of the pane */
                for (int e = 0; e < 4; e++) {
                    const struct fcorner *c0 = &fcorn[fdir][e], *c1 = &fcorn[fdir][(e + 1) & 3];
                    draw_edge_line((fix)((bx_ + c0->dx) << 16), (fix)((by_ + c0->dy) << 16), (fix)((bz_ + c0->dz) << 16),
                                   (fix)((bx_ + c1->dx) << 16), (fix)((by_ + c1->dy) << 16), (fix)((bz_ + c1->dz) << 16),
                                   240, 248, 255, 90);
                }
            }
        }
    }

    pf_liq = timer_ticks();
    /* --- crosshair target outline: textured frame over the targeted block -- */
    if (target_valid && !pano_mode) draw_selection_box();

    /* --- mobs: 3D box models, far to near ----------------------------------
     * Each entity is sorted by its real camera distance (squared 3D distance
     * from the eye to the entity centre, not the order of creation and not
     * the view-axis depth alone): the farthest mob is drawn first, so a mob
     * behind another one (pig behind cow) is always submitted after it. The
     * per-pixel z-buffer of the rasterizer then settles every overlapping
     * fragment, so the far mob can never paint over the near one. */
    if (!pano_mode) {
        fix focalXs = cam_focal_q;
        int order[MAX_MOBS]; int64_t d2s[MAX_MOBS]; int count = 0;
        for (int i = 0; i < MAX_MOBS; i++) if (mobs[i].alive) {
            struct mob *m = &mobs[i];
            int64_t vx = (int64_t)m->x - cam_ox, vy = (int64_t)(m->y + (mobdefs[m->type].height_q / 2)) - cam_oy, vz = (int64_t)m->z - cam_oz;
            fix camz = fmul((fix)vx, cam_fx) + fmul((fix)vy, cam_fy) + fmul((fix)vz, cam_fz);
            if (camz < 0) continue;
            order[count] = i; d2s[count] = (vx * vx >> 16) + (vy * vy >> 16) + (vz * vz >> 16); count++;
        }
        for (int a = 0; a < count; a++)
            for (int b = a + 1; b < count; b++)
                if (d2s[b] > d2s[a]) { int64_t t = d2s[a]; d2s[a] = d2s[b]; d2s[b] = t; int q = order[a]; order[a] = order[b]; order[b] = q; }
        for (int k = 0; k < count; k++) {
            struct mob *m = &mobs[order[k]];
            fix vx = m->x - cam_ox, vy = (m->y + (mobdefs[m->type].height_q / 2)) - cam_oy, vz = m->z - cam_oz;
            fix camz = fmul(vx, cam_fx) + fmul(vy, cam_fy) + fmul(vz, cam_fz);
            if (camz < 1 * FQ) continue;
            if (camz > max_t) continue;
            draw_mob_shadow(m);
            draw_mob_model(m);
        }
        if (cam_mode) draw_player_model();
        if (cam_mode == 0) draw_arm_view();
        for (int i = 0; i < MAX_DROPS; i++)
            if (drops[i].alive) draw_drop(&drops[i]);
        for (int i = 0; i < MAX_ARROWS; i++) {
            if (!arrows[i].alive) continue;
            struct arrow *a = &arrows[i];
            fix vx = a->x - cam_ox, vy = a->y - cam_oy, vz = a->z - cam_oz;
            fix camx = fmul(vx, cam_rx) + fmul(vz, cam_rz);
            fix camy = fmul(vx, cam_ux) + fmul(vy, cam_uy) + fmul(vz, cam_uz);
            fix camz = fmul(vx, cam_fx) + fmul(vy, cam_fy) + fmul(vz, cam_fz);
            if (camz < FQ) continue;
            fix fc = fmul(focalXs, rcp16(camz));
            int cx = rw / 2 + (int)(((int64_t)camx * fc) >> 32);
            int cy = rh / 2 - (int)(((int64_t)camy * fc) >> 32);
            uint32_t invb = (uint32_t)rcp16(camz);
            for (int yy = -3; yy <= 3; yy++)
                for (int xx = -1; xx <= 1; xx++) {
                    int x2 = cx + xx, y2 = cy + yy;
                    if (x2 < 0 || y2 < 0 || x2 >= rw || y2 >= rh) continue;
                    if (invb <= view_zb[y2 * rw + x2]) continue;
                    view_fb[y2 * rw + x2] = 0xD8D0B8;
                }
        }
        draw_particles();
    }
    pf_ent = timer_ticks();
    int tm_inline = 0;
    if (!tm_ready) tonemap_init();
    if (ssaa) {
        /* Supersampling resolve: box average of the ssf x ssf internal samples
         * (view_fb is rw x rh = ssf*ow x ssf*oh). 2x by default, 3x with
         * /aa ssaa3 when the window fits (lot 0.1.707); no post filter is
         * needed: geometry, textures and cut-out edges were sampled on the
         * supersampled grid. */
        int div = ssf * ssf;
        for (int y = 0; y < oh; y++) {
            uint32_t *d = &view_out[y * ow];
            for (int x = 0; x < ow; x++) {
                int rr = 0, gg = 0, bb = 0;
                for (int j = 0; j < ssf; j++) {
                    const uint32_t *rp = &view_fb[(ssf * y + j) * rw];
                    for (int i = 0; i < ssf; i++) {
                        uint32_t a = rp[ssf * x + i];
                        rr += (int)((a >> 16) & 255);
                        gg += (int)((a >> 8) & 255);
                        bb += (int)(a & 255);
                    }
                }
                rr = (rr + div / 2) / div; gg = (gg + div / 2) / div; bb = (bb + div / 2) / div;
                d[x] = ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
        }
    } else if (half) {
        /* slow-host tier (auto only): the 3D view was rendered at half
         * resolution; FXAA smooths its edges and applies the tonemap at that
         * resolution (scratch in view_zb, no longer needed), then the frame is
         * upscaled 2x with a separable bilinear filter (vertical blend into
         * one row, horizontal blend onto the output row; no tonemap per output
         * pixel, the half-res pixels are already toned). The 2x2 block copy of
         * the old fallback is gone: the upscaled view is soft, never pixelated
         * blocks, and the HUD stays at full resolution. */
        static uint32_t vrow[MAX_RW];
        fxaa_filter(view_fb, view_zb, rw, rh);
        for (int y = 0; y < oh; y++) {
            int vy = y * 32768 - 16384;          /* (y+0.5)/2 - 0.5 in Q16 */
            int y0 = vy >> 16, fy = (vy >> 8) & 255;
            if (y0 < 0) { y0 = 0; fy = 0; }
            int y1 = y0 + 1 < rh ? y0 + 1 : rh - 1;
            const uint32_t *r0 = &view_zb[y0 * rw];
            const uint32_t *r1 = &view_zb[y1 * rw];
            int iy = 256 - fy;
            for (int x = 0; x < rw; x++) {
                uint32_t a = r0[x], b = r1[x];
                int rr = ((int)((a >> 16) & 255) * iy + (int)((b >> 16) & 255) * fy) >> 8;
                int gg = ((int)((a >> 8) & 255) * iy + (int)((b >> 8) & 255) * fy) >> 8;
                int bb = ((int)(a & 255) * iy + (int)(b & 255) * fy) >> 8;
                vrow[x] = ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
            uint32_t *d = &view_out[y * ow];
            for (int x = 0; x < ow; x++) {
                int vx = x * 32768 - 16384;
                int x0 = vx >> 16, fx = (vx >> 8) & 255;
                if (x0 < 0) { x0 = 0; fx = 0; }
                int x1 = x0 + 1 < rw ? x0 + 1 : rw - 1;
                uint32_t a = vrow[x0], b = vrow[x1];
                int ix = 256 - fx;
                int rr = ((int)((a >> 16) & 255) * ix + (int)((b >> 16) & 255) * fx) >> 8;
                int gg = ((int)((a >> 8) & 255) * ix + (int)((b >> 8) & 255) * fx) >> 8;
                int bb = ((int)(a & 255) * ix + (int)(b & 255) * fx) >> 8;
                d[x] = ((uint32_t)rr << 16) | ((uint32_t)gg << 8) | (uint32_t)bb;
            }
        }
        tm_inline = 1;
    } else {
        /* Edge filter (FXAA-like, one pass at output resolution, no extra
         * framebuffer): used when 2x supersampling is not active (/aa fxaa,
         * or the automatic fallback when the host cannot keep 2x SSAA fast
         * enough). At a pixel whose luminance jumps against its 4 neighbours
         * the edge axis is the one with the larger luminance step; the pixel
         * is then blended half way with the two neighbours ON that edge (the
         * other axis), which smooths stair-stepped block silhouettes, water
         * edges and thin sprites while flat areas keep their exact colour.
         * Luminance is computed once per internal pixel into three rolling
         * rows (cheaper on the emulated CPU), and the filmic tonemap is
         * applied inline so the frame is not walked a second time. */
        static uint16_t lrow[3][MAX_RW];
        int lf = -1;
        for (int y = 0; y < oh; y++) {
            int y0 = y > 0 ? y - 1 : 0, y1 = y + 1 < rh ? y + 1 : rh - 1;
            while (lf < y1) {
                lf++;
                const uint32_t *lr = &view_fb[lf * rw];
                uint16_t *ld = lrow[lf % 3];
                for (int x = 0; x < rw; x++) ld[x] = (uint16_t)aa_lum(lr[x]);
            }
            const uint32_t *row = &view_fb[y * rw];
            const uint32_t *rown = &view_fb[y0 * rw];
            const uint32_t *rows = &view_fb[y1 * rw];
            const uint16_t *lc_ = lrow[y % 3];
            const uint16_t *ln_ = lrow[y0 % 3];
            const uint16_t *ls_ = lrow[y1 % 3];
            uint32_t *d = &view_out[y * ow];
            for (int x = 0; x < ow; x++) {
                int x0 = x > 0 ? x - 1 : 0, x1 = x + 1 < rw ? x + 1 : rw - 1;
                uint32_t c = row[x];
                int lc = lc_[x], ln = ln_[x], ls = ls_[x], lw = lc_[x0], le = lc_[x1];
                int lo = lc, hi = lc;
                if (ln < lo) lo = ln; else if (ln > hi) hi = ln;
                if (ls < lo) lo = ls; else if (ls > hi) hi = ls;
                if (lw < lo) lo = lw; else if (lw > hi) hi = lw;
                if (le < lo) lo = le; else if (le > hi) hi = le;
                uint32_t res = c;
                if (hi - lo > 28) {
                    int dh = ln - ls; if (dh < 0) dh = -dh;
                    int dv = lw - le; if (dv < 0) dv = -dv;
                    uint32_t a, b; int la, lb;
                    if (dh >= dv) { a = row[x0]; b = row[x1]; la = lw; lb = le; }   /* horizontal edge: blend along x */
                    else { a = rown[x]; b = rows[x]; la = ln; lb = ls; }
                    int ld = la - lb; if (ld < 0) ld = -ld;
                    if (ld < hi - lo) {
                        int r = ((int)((c >> 16) & 255) * 2 + (int)((a >> 16) & 255) + (int)((b >> 16) & 255)) >> 2;
                        int g = ((int)((c >> 8) & 255) * 2 + (int)((a >> 8) & 255) + (int)((b >> 8) & 255)) >> 2;
                        int bl = ((int)(c & 255) * 2 + (int)(a & 255) + (int)(b & 255)) >> 2;
                        res = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
                    }
                }
                d[x] = tone_px(res);
            }
        }
        tm_inline = 1;
    }
    /* filmic tonemap + saturation pass on the output frame (SSAA resolve
     * only; the edge-filter path applies it inline above) */
    if (!tm_inline) {
        int np = ow * oh;
        for (int i = 0; i < np; i++) view_out[i] = tone_px(view_out[i]);
    }
    pf_end = timer_ticks();
    if (ssaa) {
        /* render phase profile (lot 0.1.859): 10 ms timer ticks spent in the
         * sky/clear, block faces, liquid pass, entities, resolve+tonemap, and
         * the whole frame; one line every 4 frames while SSAA is active */
        static int prof_n;
        prof_n++;
        if ((prof_n & 3) == 1) {
            serial_write("wincraft: prof ");
            serial_write_dec((uint64_t)rw); serial_write("x"); serial_write_dec((uint64_t)rh);
            serial_write(" sky "); serial_write_dec(pf_sky - pf0);
            serial_write(" clear "); serial_write_dec(pf_clr - pf_sky);
            serial_write(" blocks "); serial_write_dec(pf_blk - pf_clr);
            serial_write(" liquid "); serial_write_dec(pf_liq - pf_blk);
            serial_write(" entities "); serial_write_dec(pf_ent - pf_liq);
            serial_write(" resolve "); serial_write_dec(pf_end - pf_ent);
            serial_write(" total "); serial_write_dec(pf_end - pf0);
            serial_write(" ticks10ms\n");
        }
    }
    view_valid = 1;
    r_fast = 0;
}
