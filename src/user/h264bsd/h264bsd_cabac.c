/*
 * CABAC arithmetic decoder for H.264
 */

#include "h264bsd_cabac.h"
#include "h264bsd_stream.h"
#include <string.h>

/* Range LPS table (Table 9-44) */
const u8 cabac_range_lps[64][4] = {
    {128,176,208,240},{128,167,197,227},{128,158,187,216},{123,150,178,205},
    {116,142,169,195},{111,135,160,185},{105,128,152,175},{100,122,144,166},
    {95,116,137,158},{90,110,130,150},{85,104,123,142},{81,99,117,135},
    {77,94,111,128},{73,89,105,122},{69,85,100,116},{66,80,95,110},
    {62,76,90,104},{59,72,86,99},{56,69,81,94},{53,65,77,89},
    {51,62,73,85},{48,59,69,80},{46,56,66,76},{43,53,63,72},
    {41,50,59,69},{39,48,56,65},{37,45,54,62},{35,43,51,59},
    {33,41,48,56},{32,39,46,53},{30,37,43,50},{29,35,41,48},
    {27,33,39,45},{26,31,37,43},{24,30,35,41},{23,28,33,39},
    {22,27,32,37},{21,26,30,35},{20,24,29,33},{19,23,27,31},
    {18,22,26,30},{17,21,25,28},{16,20,23,27},{15,19,22,25},
    {14,18,21,24},{14,17,20,23},{13,16,19,22},{12,15,18,21},
    {12,14,17,20},{11,14,16,19},{11,13,15,18},{10,12,15,17},
    {10,12,14,16},{9,11,13,15},{9,11,12,14},{8,10,12,14},
    {8,9,11,13},{7,9,11,12},{7,9,10,12},{7,8,10,11},
    {6,8,9,11},{6,7,9,10},{6,7,8,9},{2,2,2,2}
};

const u8 cabac_mps_state[64] = {
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,
    33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,
    49,50,51,52,53,54,55,56,57,58,59,60,61,62,62,63
};

const u8 cabac_lps_state[64] = {
    0,0,1,2,2,4,4,5,6,7,8,9,9,11,11,12,
    13,13,15,15,16,16,18,18,19,19,21,21,22,22,23,24,
    24,25,26,26,27,27,28,29,29,30,30,30,31,32,32,33,
    33,33,34,34,35,35,35,36,36,36,37,37,37,38,38,63
};

#include "rh264_cabac_tables.h"

static void init_contexts(cabacDec_t *c, u32 slice_qp, u32 cabac_init_idc, u32 slice_type)
{
    int i;
    const int8_t (*tab)[2];
    int is_intra = (slice_type == 2 || slice_type == 7 || slice_type == 4);

    if (is_intra) {
        tab = (const int8_t (*)[2])rh264_cabac_init_I;
    } else {
        if (cabac_init_idc > 2) cabac_init_idc = 2;
        tab = (const int8_t (*)[2])rh264_cabac_init_PB[cabac_init_idc];
    }

    for (i = 0; i < 1024; i++) {
        int m = tab[i][0];
        int n = tab[i][1];
        int pre = ((m * (int)slice_qp) >> 4) + n;
        if (pre < 1) pre = 1;
        if (pre > 126) pre = 126;
        if (pre <= 63) {
            c->ctx[i] = (u8)((63 - pre) << 1);
        } else {
            c->ctx[i] = (u8)(((pre - 64) << 1) | 1);
        }
    }
}

u32 h264bsdCabacInit(cabacDec_t *c, strmData_t *pStrmData,
                      u32 slice_qp, u32 cabac_init_idc, u32 slice_type)
{
    int i;
    memset(c, 0, sizeof(cabacDec_t));
    c->pStrmData = pStrmData;
    c->slice_qp = slice_qp;
    c->cabac_init_idc = cabac_init_idc;
    c->slice_type = slice_type;

    c->range = 510;
    c->value = 0;

    for (i = 0; i < 9; i++) {
        c->value = (c->value << 1) | h264bsdGetBits(pStrmData, 1);
    }

    init_contexts(c, slice_qp, cabac_init_idc, slice_type);

    return HANTRO_OK;
}

static u32 cabac_read_bit(cabacDec_t *c)
{
    return h264bsdGetBits(c->pStrmData, 1);
}

u32 h264bsdCabacDecodeBin(cabacDec_t *c, u32 ctx_idx)
{
    u32 q_idx = (c->range >> 6) & 3;
    u8 state = c->ctx[ctx_idx] >> 1;
    u8 mps = c->ctx[ctx_idx] & 1;
    u32 lps_range = cabac_range_lps[state][q_idx];
    u32 bin;

    c->range -= lps_range;

    if (c->value < c->range) {
        bin = mps;
        c->ctx[ctx_idx] = (u8)((cabac_mps_state[state] << 1) | mps);
    } else {
        c->value -= c->range;
        c->range = lps_range;
        bin = 1 - mps;
        if (state == 0) {
            mps = 1 - mps;
        }
        c->ctx[ctx_idx] = (u8)((cabac_lps_state[state] << 1) | mps);
    }

    while (c->range < 256) {
        c->range <<= 1;
        c->value = (c->value << 1) | cabac_read_bit(c);
    }

    return bin;
}

u32 h264bsdCabacDecodeBypass(cabacDec_t *c)
{
    c->value = (c->value << 1) | cabac_read_bit(c);
    if (c->value >= c->range) {
        c->value -= c->range;
        return 1;
    }
    return 0;
}

u32 h264bsdCabacDecodeTerminate(cabacDec_t *c)
{
    c->range -= 2;
    if (c->value >= c->range) {
        return 1;
    }
    while (c->range < 256) {
        c->range <<= 1;
        c->value = (c->value << 1) | cabac_read_bit(c);
    }
    return 0;
}

u32 h264bsdCabacUnary(cabacDec_t *c, u32 ctx_idx, u32 max_bins)
{
    u32 val = 0;
    u32 ci = ctx_idx;
    while (val < max_bins && h264bsdCabacDecodeBin(c, ci)) {
        val++;
        if (ci < ctx_idx + 3) ci++;
    }
    return val;
}

u32 h264bsdCabacTruncUnary(cabacDec_t *c, u32 ctx_idx, u32 max_val)
{
    u32 val = 0;
    while (val < max_val && h264bsdCabacDecodeBin(c, ctx_idx)) {
        val++;
    }
    return val;
}

u32 h264bsdCabacExpGolomb(cabacDec_t *c, u32 ctx_idx, u32 k)
{
    u32 val = 0;
    while (h264bsdCabacDecodeBin(c, ctx_idx)) {
        val++;
        if (val > 32) break;
    }
    u32 result = (1u << val) - 1;
    for (u32 i = 0; i < val; i++) {
        result += h264bsdCabacDecodeBypass(c) << (val - 1 - i);
    }
    return result;
}