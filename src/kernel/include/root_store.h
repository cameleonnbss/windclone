#ifndef ROOT_STORE_H
#define ROOT_STORE_H
#include <stddef.h>

typedef struct {
    const unsigned char *der;
    size_t len;
    const char *name;
    const char *label;
} root_cert_t;

extern const root_cert_t root_store[];
extern const size_t root_store_count;

int verify_hostname_simple(const char *host, const char *cert_cn);
#endif
