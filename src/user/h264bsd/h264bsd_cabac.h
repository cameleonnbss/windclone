#ifndef H264BSD_CABAC_H
#define H264BSD_CABAC_H

#include "basetype.h"
#include "h264bsd_stream.h"

/* CABAC arithmetic decoder state */
typedef struct {
    strmData_t *pStrmData;
    u32 range;
    u32 value;
    u32 slice_qp;
    u32 cabac_init_idc;
    u32 slice_type;
    /* context models: 1024 contexts, each is a u8 (6-bit state + MPS bit) */
    u8 ctx[1024];
} cabacDec_t;

/* Range LPS lookup table: [state][quantized_range] */
extern const u8 cabac_range_lps[64][4];

/* MPS state transition: state -> new state on MPS */
extern const u8 cabac_mps_state[64];

/* LPS state transition: state -> new state on LPS */
extern const u8 cabac_lps_state[64];

/* Renormalization table */
extern const u8 cabac_renorm_table[256];

/* Initialize CABAC decoder at start of slice */
u32 h264bsdCabacInit(cabacDec_t *c, strmData_t *pStrmData,
                      u32 slice_qp, u32 cabac_init_idc, u32 slice_type);

/* Decode a single bin with given context index */
u32 h264bsdCabacDecodeBin(cabacDec_t *c, u32 ctx_idx);

/* Decode a bypass bin (equiprobable) */
u32 h264bsdCabacDecodeBypass(cabacDec_t *c);

/* Decode terminate bin */
u32 h264bsdCabacDecodeTerminate(cabacDec_t *c);

/* Unary bin decode (for mb_type, etc.) */
u32 h264bsdCabacUnary(cabacDec_t *c, u32 ctx_idx, u32 max_bins);

/* Truncated unary */
u32 h264bsdCabacTruncUnary(cabacDec_t *c, u32 ctx_idx, u32 max_val);

/* Exp-Golomb via CABAC */
u32 h264bsdCabacExpGolomb(cabacDec_t *c, u32 ctx_idx, u32 k);

/* Context initialization tables */
void h264bsdCabacInitContexts(cabacDec_t *c, u32 slice_qp, u32 cabac_init_idc, u32 slice_type);

#endif /* H264BSD_CABAC_H */