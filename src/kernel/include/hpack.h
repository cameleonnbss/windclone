/* HPACK (RFC 7541) for WindClone's HTTP/2 client.
 * Static table, dynamic table and Huffman coding live here; no external code. */
#ifndef WC_HPACK_H
#define WC_HPACK_H

#include <stdint.h>

#define HPACK_DYN_MAX 64
#define HPACK_NAME_MAX 128
#define HPACK_VALUE_MAX 256

struct hpack_entry {
    int used;
    uint32_t size;
    char name[HPACK_NAME_MAX];
    char value[HPACK_VALUE_MAX];
};

struct hpack_ctx {
    struct hpack_entry dyn[HPACK_DYN_MAX];
    int count;
    uint32_t size;
    uint32_t max_size;
};

typedef void (*hpack_cb)(void *ctx, const char *name, const char *value);

void hpack_ctx_init(struct hpack_ctx *c);
void hpack_ctx_set_max(struct hpack_ctx *c, uint32_t max_size);

/* Decode one complete header block. Returns header count, or -1 on error. */
int hpack_decode_block(struct hpack_ctx *c, const uint8_t *in, int len,
                       hpack_cb cb, void *ctx);

/* Encode one header field into out (returns bytes written, or -1). */
int hpack_encode_field(struct hpack_ctx *c, uint8_t *out, int cap,
                       const char *name, const char *value);

int hpack_huff_decode(const uint8_t *in, int len, char *out, int cap);

#endif
