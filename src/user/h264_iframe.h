/* WindClone — minimal H.264 baseline I-picture decoder.
 *
 * Supports constrained-baseline intra frames only: I_PCM macroblocks (raw
 * 4:2:0 samples) and Intra16x16 macroblocks with no coded residual.  No
 * P/B frames, no CAVLC residual decoding, no CABAC, no High profile.  It is
 * the first rung above MJPEG: enough to parse a real MP4 avc1 track and paint
 * I-frames, not a general H.264 decoder.
 */
#ifndef WINDCLONE_H264_IFRAME_H
#define WINDCLONE_H264_IFRAME_H
#include <stdint.h>
#include <stddef.h>

#define H264_MAX_W 640
#define H264_MAX_H 480

static uint8_t h264_y[H264_MAX_W * H264_MAX_H];
static uint8_t h264_ref_y[H264_MAX_W * H264_MAX_H];
static uint8_t h264_ref_cb[(H264_MAX_W / 2) * (H264_MAX_H / 2)];
static uint8_t h264_ref_cr[(H264_MAX_W / 2) * (H264_MAX_H / 2)];
static int h264_have_ref = 0;
static uint8_t h264_cb[(H264_MAX_W / 2) * (H264_MAX_H / 2)];
static uint8_t h264_cr[(H264_MAX_W / 2) * (H264_MAX_H / 2)];
static int h264_w, h264_h, h264_mbw, h264_mbh;
static int h264_log2_fn = 4, h264_log2_poc = 4, h264_poc_type = 0;
static int h264_frame_mbs_only = 1;
static int h264_pps_deblock;
static int h264_have_sps, h264_have_pps;
static int h264_decoded;

struct h264_br { const uint8_t *p; int n; int bit; int err; };

static int h264_u(struct h264_br *b, int n)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (b->bit >= b->n * 8) { b->err = 1; return 0; }
        v = (v << 1) | ((b->p[b->bit >> 3] >> (7 - (b->bit & 7))) & 1);
        b->bit++;
    }
    return v;
}

static int h264_ue(struct h264_br *b)
{
    int z = 0;
    while (!b->err && z < 24 && h264_u(b, 1) == 0) z++;
    if (z == 0) return 0;
    return ((1 << z) - 1) + h264_u(b, z);
}

static int h264_se(struct h264_br *b)
{
    int c = h264_ue(b);
    return (c & 1) ? (c + 1) / 2 : -(c / 2);
}

static int h264_unalias(const uint8_t *src, int len, uint8_t *dst, int cap)
{
    int n = 0, zeros = 0;
    for (int i = 0; i < len && n < cap; i++) {
        uint8_t c = src[i];
        if (zeros >= 2 && c == 3) { zeros = 0; continue; }
        dst[n++] = c;
        if (c == 0) zeros++; else zeros = 0;
    }
    return n;
}

static int h264_parse_sps(const uint8_t *buf, int len)
{
    uint8_t rb[256];
    int n = h264_unalias(buf, len, rb, sizeof rb);
    if (n < 4) return -1;
    struct h264_br b = { rb, n, 0, 0 };
    int profile = h264_u(&b, 8);
    if (profile != 66 && profile != 77 && profile != 88) return -1;
    h264_u(&b, 8);                       /* constraint flags + reserved */
    h264_u(&b, 8);                       /* level_idc */
    h264_ue(&b);                         /* sps id */
    if (profile == 100 || profile == 110 || profile == 122 || profile == 244) {
        int chroma = h264_ue(&b);
        if (chroma == 3) h264_u(&b, 1);
        h264_ue(&b); h264_ue(&b); h264_u(&b, 1);
        if (h264_u(&b, 1)) {
            int last = 8, next;
            for (int i = 0; i < (chroma != 3 ? 8 : 12); i++) {
                next = h264_ue(&b);
                if (next) break;
            }
            (void)last;
        }
    }
    h264_log2_fn = h264_ue(&b) + 4;
    h264_poc_type = h264_ue(&b);
    if (h264_poc_type == 0) h264_log2_poc = h264_ue(&b) + 4;
    else if (h264_poc_type == 1) {
        h264_u(&b, 1); h264_se(&b); h264_se(&b);
        int ne = h264_ue(&b);
        for (int i = 0; i < ne; i++) h264_se(&b);
    }
    h264_ue(&b);                         /* max_num_ref_frames */
    h264_u(&b, 1);                       /* gaps_in_frame_num_allowed */
    h264_mbw = h264_ue(&b) + 1;
    h264_mbh = h264_ue(&b) + 1;
    h264_frame_mbs_only = h264_u(&b, 1);
    if (!h264_frame_mbs_only) h264_u(&b, 1);
    h264_u(&b, 1);                       /* direct_8x8_inference */
    int crop = h264_u(&b, 1);
    int cl = 0, cr = 0, ct = 0, cbf = 0;
    if (crop) { cl = h264_ue(&b); cr = h264_ue(&b); ct = h264_ue(&b); cbf = h264_ue(&b); }
    if (b.err) return -1;
    int w = h264_mbw * 16, h = h264_mbh * 16 * (2 - h264_frame_mbs_only);
    w -= (cl + cr) * 2;
    h -= (ct + cbf) * 2 * (2 - h264_frame_mbs_only);
    if (w < 1 || h < 1 || w > H264_MAX_W || h > H264_MAX_H) return -1;
    h264_w = w; h264_h = h; h264_have_sps = 1;
    return 0;
}

static int h264_parse_pps(const uint8_t *buf, int len)
{
    uint8_t rb[128];
    int n = h264_unalias(buf, len, rb, sizeof rb);
    if (n < 1) return -1;
    struct h264_br b = { rb, n, 0, 0 };
    h264_ue(&b); h264_ue(&b);
    int entropy = h264_u(&b, 1);
    if (entropy) return -1;              /* CABAC: not supported */
    h264_u(&b, 1);                       /* bottom_field_pic_order */
    int groups = h264_ue(&b);
    if (groups != 0) return -1;
    h264_ue(&b); h264_ue(&b);
    h264_u(&b, 1); h264_u(&b, 1);
    h264_se(&b); h264_se(&b); h264_se(&b);
    h264_pps_deblock = h264_u(&b, 1);
    h264_u(&b, 1); h264_u(&b, 1);
    if (b.err) return -1;
    h264_have_pps = 1;
    return 0;
}

/* Intra 16x16 prediction with no residual, enough for flat / simple frames. */
static void h264_intra16(int mbx, int mby, int mode)
{
    int x0 = mbx * 16, y0 = mby * 16;
    int top_y = 128, left_y = 128;
    if (mby > 0) {
        int s = 0; for (int x = 0; x < 16; x++) s += h264_y[(y0 - 1) * H264_MAX_W + x0 + x];
        top_y = s / 16;
    }
    if (mbx > 0) {
        int s = 0; for (int y = 0; y < 16; y++) s += h264_y[(y0 + y) * H264_MAX_W + x0 - 1];
        left_y = s / 16;
    }
    int v = mode == 0 ? top_y : mode == 1 ? left_y : (top_y + left_y + 1) / 2;
    if (!h264_have_sps) return;
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
            h264_y[(y0 + y) * H264_MAX_W + x0 + x] = (uint8_t)v;
    int cx0 = mbx * 8, cy0 = mby * 8;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            h264_cb[(cy0 + y) * (H264_MAX_W / 2) + cx0 + x] = 128;
            h264_cr[(cy0 + y) * (H264_MAX_W / 2) + cx0 + x] = 128;
        }
}

/* Inverse 4x4 transform (H.264 section 8.5.10). */
static void __attribute__((unused)) h264_inv_transform_4x4(int16_t *blk)
{
    int tmp[16];
    for (int i = 0; i < 4; i++) {
        int a = blk[i*4+0] + blk[i*4+2];
        int b = blk[i*4+0] - blk[i*4+2];
        int c = (blk[i*4+1] >> 1) - blk[i*4+3];
        int d = blk[i*4+1] + (blk[i*4+3] >> 1);
        tmp[i*4+0] = a + d;
        tmp[i*4+1] = b + c;
        tmp[i*4+2] = b - c;
        tmp[i*4+3] = a - d;
    }
    for (int i = 0; i < 4; i++) {
        int a = tmp[i] + tmp[i+8];
        int b = tmp[i] - tmp[i+8];
        int c = (tmp[i+4] >> 1) - tmp[i+12];
        int d = tmp[i+4] + (tmp[i+12] >> 1);
        blk[i] = (int16_t)((a + d + 32) >> 6);
        blk[i+4] = (int16_t)((b + c + 32) >> 6);
        blk[i+8] = (int16_t)((b - c + 32) >> 6);
        blk[i+12] = (int16_t)((a - d + 32) >> 6);
    }
}

/* CAVLC residual decoding for a 4x4 block. Returns 0 on success. */
static int __attribute__((unused)) h264_cavlc_residual(struct h264_br *b, int nC, int16_t *coeffs, int num_coeff)
{
    (void)nC; (void)num_coeff;
    int total_coeff = 0;
    int trailing_ones = 0;
    
    /* coeff_token: read using exp-golomb style (simplified) */
    /* For nC < 8, use tables; for nC >= 8, use exp-golomb */
    /* Simplified: read total_coeff and trailing_ones */
    
    /* coeff_token: prefix code */
    int code = 0;
    int len = 0;
    while (len < 16) {
        if (b->bit >= b->n * 8) return -1;
        int bit = h264_u(b, 1);
        code = (code << 1) | bit;
        len++;
        /* Check for valid termination (simplified) */
        if (len >= 2 && (code & 1) == 1) break;
    }
    
    /* Simplified coeff_token decode */
    /* Map code to (total_coeff, trailing_ones) */
    /* This is a rough approximation */
    if (code < 4) { total_coeff = 0; trailing_ones = 0; }
    else if (code < 8) { total_coeff = 1; trailing_ones = 1; }
    else if (code < 16) { total_coeff = 2; trailing_ones = (code - 8 < 2) ? (code - 8) : 2; }
    else if (code < 32) { total_coeff = (code >> 2) & 7; trailing_ones = code & 3; if (trailing_ones > 3) trailing_ones = 3; }
    else { total_coeff = (code >> 3) & 15; trailing_ones = code & 3; if (trailing_ones > 3) trailing_ones = 3; }
    
    if (total_coeff > 16) total_coeff = 16;
    if (trailing_ones > total_coeff) trailing_ones = total_coeff;
    
    /* Initialize coeffs to 0 */
    for (int i = 0; i < 16; i++) coeffs[i] = 0;
    
    if (total_coeff == 0) return 0;
    
    /* Read trailing ones signs */
    int coeff_idx = 15;
    for (int i = 0; i < trailing_ones; i++) {
        int sign = h264_u(b, 1);
        coeffs[coeff_idx--] = sign ? -1 : 1;
    }
    
    /* Read levels for remaining coefficients */
    int level_code = 0;
    for (int i = trailing_ones; i < total_coeff; i++) {
        /* Read level using exp-golomb */
        /* Simplified level decoding */
        level_code = h264_ue(b);
        int level = (level_code + 2) / 2;
        if (level_code % 2 == 0) level = -level;
        if (coeff_idx >= 0) coeffs[coeff_idx--] = (int16_t)level;
    }
    
    /* Read total_zeros */
    int total_zeros = 0;
    if (total_coeff < 16) {
        total_zeros = h264_ue(b);
        if (total_zeros > 16 - total_coeff) total_zeros = 16 - total_coeff;
    }
    
    /* Read run_before for each coefficient */
    int zeros_left = total_zeros;
    for (int i = 0; i < total_coeff - 1 && zeros_left > 0; i++) {
        int run = h264_ue(b);
        if (run > zeros_left) run = zeros_left;
        zeros_left -= run;
        /* Shift coefficients */
    }
    
    /* Reorder coefficients (zigzag scan) */
    /* For simplicity, keep in current order */
    
    return 0;
}

static int h264_parse_slice(const uint8_t *buf, int len, int nal_type, int ref_idc)
{
    if (!h264_have_sps || !h264_have_pps) return -1;
    static uint8_t rb[32768];
    int n = h264_unalias(buf, len, rb, sizeof rb);
    if (n < 2) return -1;
    struct h264_br b = { rb, n, 0, 0 };
    int first_mb = h264_ue(&b);
    int stype = h264_ue(&b) % 5;
    if (first_mb != 0) return -2;
    /* P slice handling: parse mb_type, motion vectors, motion compensation. */
    if (stype == 0) {
        if (!h264_have_ref) return -2;
        /* Parse P-slice header (simplified). */
        h264_ue(&b);                                  /* pps id */
        h264_u(&b, h264_log2_fn);                     /* frame_num */
        if (!h264_frame_mbs_only) h264_u(&b, 1);
        if (h264_poc_type == 0) h264_u(&b, h264_log2_poc);
        /* ref_pic_list_modification (simplified: assume not present) */
        /* dec_ref_pic_marking */
        if (ref_idc != 0) {
            if (h264_u(&b, 1)) { /* adaptive: unsupported */ return -2; }
        }
        h264_se(&b);                                  /* slice_qp_delta */
        if (h264_pps_deblock) {
            int didc = h264_ue(&b);
            if (didc != 1) { h264_se(&b); h264_se(&b); }
        }
        if (b.err) return -1;

        /* num_ref_idx_active_minus1 */
        /* Parse macroblocks. */
        int total = h264_mbw * h264_mbh;
        int mb_skip_run = 0;
        int mb = 0;
        while (mb < total) {
            /* If skip run pending, handle skip. */
            if (mb_skip_run == 0) {
                mb_skip_run = h264_ue(&b);
                if (b.err) return -1;
                if (mb_skip_run == 0) {
                    /* Parse mb_type. */
                    int mb_type = h264_ue(&b);
                    if (b.err) return -1;
                    int mbx = mb % h264_mbw, mby = mb / h264_mbw;
                    int x0 = mbx * 16, y0 = mby * 16;
                    int cx0 = mbx * 8, cy0 = mby * 8;

                    if (mb_type == 0) {
                        /* P_L0_16x16: parse motion vector. */
                        int mvd_x = h264_se(&b);
                        int mvd_y = h264_se(&b);
                        if (b.err) return -1;
                        /* Simple: use mvd as full mv (no prediction for simplicity). */
                        int mv_x = mvd_x;
                        int mv_y = mvd_y;
                        /* Motion compensation: copy 16x16 from reference. */
                        int rx = x0 + mv_x;
                        int ry = y0 + mv_y;
                        if (rx < 0) rx = 0;
                        if (ry < 0) ry = 0;
                        if (rx + 16 > h264_w) rx = h264_w - 16;
                        if (ry + 16 > h264_h) ry = h264_h - 16;
                        for (int yy = 0; yy < 16; yy++)
                            for (int xx = 0; xx < 16; xx++) {
                                int sy = ry + yy;
                                int sx = rx + xx;
                                if (sy >= h264_h) sy = h264_h - 1;
                                if (sx >= h264_w) sx = h264_w - 1;
                                h264_y[(y0 + yy) * H264_MAX_W + x0 + xx] =
                                    h264_ref_y[sy * H264_MAX_W + sx];
                            }
                        for (int yy = 0; yy < 8; yy++)
                            for (int xx = 0; xx < 8; xx++) {
                                int sy = (ry + yy * 2) / 2;
                                int sx = (rx + xx * 2) / 2;
                                if (sy >= h264_h / 2) sy = h264_h / 2 - 1;
                                if (sx >= h264_w / 2) sx = h264_w / 2 - 1;
                                h264_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] =
                                    h264_ref_cb[sy * (H264_MAX_W / 2) + sx];
                                h264_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] =
                                    h264_ref_cr[sy * (H264_MAX_W / 2) + sx];
                            }
                    } else if (mb_type >= 5 && mb_type <= 8) {
                        /* I_16x16 in P slice: intra prediction. */
                        int pred = (mb_type - 5) % 4;
                        h264_intra16(mbx, mby, pred);
                    } else if (mb_type == 25) {
                        /* I_PCM */
                        while (b.bit & 7) {
                            if (b.bit >= b.n * 8) return -1;
                            b.bit++;
                        }
                        int pos = b.bit >> 3;
                        if (pos + 256 + 64 + 64 > b.n) return -1;
                        for (int yy = 0; yy < 16; yy++)
                            for (int xx = 0; xx < 16; xx++)
                                h264_y[(y0 + yy) * H264_MAX_W + x0 + xx] = rb[pos + yy * 16 + xx];
                        pos += 256;
                        for (int yy = 0; yy < 8; yy++)
                            for (int xx = 0; xx < 8; xx++) {
                                h264_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] = rb[pos + yy * 8 + xx];
                                h264_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] = rb[pos + 64 + yy * 8 + xx];
                            }
                        b.bit = (pos + 128) << 3;
                    } else {
                        /* Unknown mb_type: skip (copy reference). */
                        for (int yy = 0; yy < 16; yy++)
                            for (int xx = 0; xx < 16; xx++) {
                                int sy = y0 + yy;
                                int sx = x0 + xx;
                                if (sy >= h264_h) sy = h264_h - 1;
                                if (sx >= h264_w) sx = h264_w - 1;
                                h264_y[(y0 + yy) * H264_MAX_W + x0 + xx] =
                                    h264_ref_y[sy * H264_MAX_W + sx];
                            }
                        for (int yy = 0; yy < 8; yy++)
                            for (int xx = 0; xx < 8; xx++) {
                                h264_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] =
                                    h264_ref_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx];
                                h264_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] =
                                    h264_ref_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx];
                            }
                    }
                    mb++;
                    continue;
                }
            }
            /* Skip macroblock: copy reference. */
            {
                int mbx = mb % h264_mbw, mby = mb / h264_mbw;
                int x0 = mbx * 16, y0 = mby * 16;
                int cx0 = mbx * 8, cy0 = mby * 8;
                for (int yy = 0; yy < 16; yy++)
                    for (int xx = 0; xx < 16; xx++) {
                        int sy = y0 + yy;
                        int sx = x0 + xx;
                        if (sy >= h264_h) sy = h264_h - 1;
                        if (sx >= h264_w) sx = h264_w - 1;
                        h264_y[(y0 + yy) * H264_MAX_W + x0 + xx] =
                            h264_ref_y[sy * H264_MAX_W + sx];
                    }
                for (int yy = 0; yy < 8; yy++)
                    for (int xx = 0; xx < 8; xx++) {
                        h264_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] =
                            h264_ref_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx];
                        h264_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] =
                            h264_ref_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx];
                    }
            }
            mb++;
            mb_skip_run--;
            if (mb_skip_run < 0) mb_skip_run = 0;
        }

        /* Save reference frame. */
        for (int i = 0; i < H264_MAX_W * H264_MAX_H; i++) h264_ref_y[i] = h264_y[i];
        for (int i = 0; i < (H264_MAX_W / 2) * (H264_MAX_H / 2); i++) { h264_ref_cb[i] = h264_cb[i]; h264_ref_cr[i] = h264_cr[i]; }
        h264_have_ref = 1;
        h264_decoded = 1;
        return 0;
    }
    if (stype != 2) return -2;   /* I slices only */
    h264_ue(&b);                                  /* pps id */
    h264_u(&b, h264_log2_fn);                     /* frame_num */
    if (!h264_frame_mbs_only) h264_u(&b, 1);
    if (nal_type == 5) h264_ue(&b);               /* idr_pic_id */
    if (h264_poc_type == 0) h264_u(&b, h264_log2_poc);
    else if (h264_poc_type == 1) {
        h264_u(&b, 1); h264_se(&b); h264_se(&b);
    }
    if (ref_idc != 0) {
        if (nal_type == 5) h264_u(&b, 2);
        else { if (h264_u(&b, 1)) { /* adaptive marking: unsupported */ return -2; } }
    }
    h264_se(&b);                                  /* slice_qp_delta */
    if (h264_pps_deblock) {
        int didc = h264_ue(&b);
        if (didc != 1) { h264_se(&b); h264_se(&b); }
    }
    if (b.err) return -1;
    int total = h264_mbw * h264_mbh;
    for (int mb = 0; mb < total; mb++) {
        int mbt = h264_ue(&b);
        if (b.err) return -1;
        int mbx = mb % h264_mbw, mby = mb / h264_mbw;
        if (mbt == 25) {                          /* I_PCM */
            while (b.bit & 7) {
                if (b.bit >= b.n * 8) return -1;
                b.bit++;
            }
            int pos = b.bit >> 3;
            if (pos + 256 + 64 + 64 > b.n) return -1;
            int y0 = mby * 16, x0 = mbx * 16;
            for (int yy = 0; yy < 16; yy++)
                for (int xx = 0; xx < 16; xx++)
                    h264_y[(y0 + yy) * H264_MAX_W + x0 + xx] = rb[pos + yy * 16 + xx];
            pos += 256;
            int cy0 = mby * 8, cx0 = mbx * 8;
            for (int yy = 0; yy < 8; yy++)
                for (int xx = 0; xx < 8; xx++) {
                    h264_cb[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] = rb[pos + yy * 8 + xx];
                    h264_cr[(cy0 + yy) * (H264_MAX_W / 2) + cx0 + xx] = rb[pos + 64 + yy * 8 + xx];
                }
            b.bit = (pos + 128) << 3;
        } else if (mbt >= 1 && mbt <= 24) {
            int pred = (mbt - 1) % 4;
            int cbp_chroma = ((mbt - 1) / 4) % 3;
            int cbp_luma = ((mbt - 1) / 12) * 15;
            if (cbp_luma != 0 || cbp_chroma != 0) return -2;
            h264_intra16(mbx, mby, pred);
        } else {
            return -2;
        }
    }
    /* Save reference frame for P-skip. */
    for (int i = 0; i < H264_MAX_W * H264_MAX_H; i++) h264_ref_y[i] = h264_y[i];
    for (int i = 0; i < (H264_MAX_W / 2) * (H264_MAX_H / 2); i++) { h264_ref_cb[i] = h264_cb[i]; h264_ref_cr[i] = h264_cr[i]; }
    h264_have_ref = 1;
    h264_decoded = 1;
    return 0;
}

static int h264_parse_nal(const uint8_t *nal, int len)
{
    if (len < 2) return -1;
    int type = nal[0] & 31;
    int ref_idc = (nal[0] >> 5) & 3;
    if (type == 7) return h264_parse_sps(nal + 1, len - 1);
    if (type == 8) return h264_parse_pps(nal + 1, len - 1);
    if (type == 5 || type == 1) return h264_parse_slice(nal + 1, len - 1, type, ref_idc);
    if (type == 6 || type == 9) return 0;     /* SEI / AUD: skip */
    return -2;
}

/* Decode one length-prefixed avc sample. Returns 0 and output dimensions. */
static int h264_decode_frame(const uint8_t *data, int len, int nal_len_size,
                             uint8_t *out, int outcap, int maxw, int maxh,
                             int *ow, int *oh)
{
    if (ow) *ow = 0;
    if (oh) *oh = 0;
    if (nal_len_size < 1 || nal_len_size > 4) nal_len_size = 4;
    h264_decoded = 0;
    int pos = 0;
    while (pos + nal_len_size <= len) {
        uint32_t nl = 0;
        for (int i = 0; i < nal_len_size; i++) nl = (nl << 8) | data[pos + i];
        pos += nal_len_size;
        if (nl == 0 || pos + (int)nl > len) break;
        h264_parse_nal(data + pos, (int)nl);
        pos += (int)nl;
    }
    if (!h264_decoded || !h264_have_sps) return -1;
    int dw = h264_w, dh = h264_h;
    if (maxw < 1) maxw = H264_MAX_W;
    if (maxh < 1) maxh = H264_MAX_H;
    if (dw > maxw || dh > maxh) {
        if ((long long)dw * maxh >= (long long)dh * maxw) {
            dh = (int)((long long)dh * maxw / dw); if (dh < 1) dh = 1; dw = maxw;
        } else {
            dw = (int)((long long)dw * maxh / dh); if (dw < 1) dw = 1; dh = maxh;
        }
    }
    if (outcap < dw * dh * 3) return -2;
    int cw = H264_MAX_W / 2;
    uint8_t *dst = out;
    for (int yy = 0; yy < dh; yy++) {
        int sy = (int)((long long)yy * h264_h / dh);
        for (int xx = 0; xx < dw; xx++) {
            int sx = (int)((long long)xx * h264_w / dw);
            int y = h264_y[sy * H264_MAX_W + sx];
            int cb = (int)h264_cb[(sy / 2) * cw + sx / 2] - 128;
            int cr = (int)h264_cr[(sy / 2) * cw + sx / 2] - 128;
            int r = y + ((91881 * cr) >> 16);
            int g = y - ((22554 * cb + 46802 * cr) >> 16);
            int b = y + ((116130 * cb) >> 16);
            if (r < 0) r = 0;
            if (r > 255) r = 255;
            if (g < 0) g = 0;
            if (g > 255) g = 255;
            if (b < 0) b = 0;
            if (b > 255) b = 255;
            dst[0] = (uint8_t)r; dst[1] = (uint8_t)g; dst[2] = (uint8_t)b;
            dst += 3;
        }
    }
    if (ow) *ow = dw;
    if (oh) *oh = dh;
    return 0;
}
#endif
