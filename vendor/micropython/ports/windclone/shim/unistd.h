#ifndef WC_UNISTD_H
#define WC_UNISTD_H
#include <stddef.h>
typedef long ssize_t;
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
ssize_t read(int fd, void *buf, size_t n);
ssize_t write(int fd, const void *buf, size_t n);
#endif
