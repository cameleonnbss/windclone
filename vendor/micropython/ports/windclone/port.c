#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include "wcuser.h"
#include "py/mpconfig.h"
#include "py/runtime.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/builtin.h"
#include "py/parsenum.h"
#include "py/mperrno.h"
#include "py/stream.h"
#include "py/obj.h"

extern void *memcpy(void *, const void *, size_t);
extern void *memmove(void *, const void *, size_t);
extern void *memset(void *, int, size_t);
extern int memcmp(const void *, const void *, size_t);
extern size_t strlen(const char *);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, size_t);
extern char *strcpy(char *, const char *);
extern char *strchr(const char *, int);

void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst; const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst; const unsigned char *s = (const unsigned char *)src;
    if (d < s) { while (n--) *d++ = *s++; }
    else if (d > s) { d += n; s += n; while (n--) *--d = *--s; }
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    unsigned char *d = (unsigned char *)dst; while (n--) *d++ = (unsigned char)c; return dst;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    while (n--) { if (*x != *y) return (int)*x - (int)*y; x++; y++; }
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n == 0 ? 0 : (int)(unsigned char)*a - (int)(unsigned char)*b;
}
char *strcpy(char *dst, const char *src) { char *d = dst; while ((*d++ = *src++)) {} return dst; }
char *strchr(const char *s, int c) { while (*s) { if (*s == (char)c) return (char *)s; s++; } return c == 0 ? (char *)s : 0; }

int mp_hal_stdin_rx_chr(void) {
    unsigned char c = 0;
    long r = wc_read(0, &c, 1);
    return r == 1 ? (int)c : 4;
}
mp_uint_t mp_hal_stdout_tx_strn(const char *str, size_t len) {
    wc_write(1, str, len);
    return len;
}
void mp_hal_stdout_tx_strn_cooked(const char *str, size_t len) {
    wc_write(1, str, len);
}

void nlr_jump_fail(void *val) {
    (void)val;
    wc_write(2, "mpy: nlr jump failed\n", 21);
    wc_exit(70);
    for (;;) {}
}
void __fatal_error(const char *msg) {
    if (msg) wc_write(2, msg, strlen(msg));
    wc_write(2, "\n", 1);
    wc_exit(70);
    for (;;) {}
}
/* --- filesystem import of Python modules ----------------------------- */

mp_import_stat_t mp_import_stat(const char *path) {
    struct wc_stat st;
    if (path == NULL || wc_stat(path, &st) != 0)
        return MP_IMPORT_STAT_NO_EXIST;
    if (st.type == WC_ENTRY_DIR || (st.mode & WC_S_IFDIR))
        return MP_IMPORT_STAT_DIR;
    return MP_IMPORT_STAT_FILE;
}

#define MPY_IMPORT_MAX (64u * 1024u)

mp_lexer_t *mp_lexer_new_from_file(qstr filename) {
    const char *path = qstr_str(filename);
    long fd = wc_open(path);
    if (fd < 0)
        mp_raise_OSError(MP_ENOENT);
    char *buf = m_new(char, MPY_IMPORT_MAX);
    size_t n = 0;
    while (n < MPY_IMPORT_MAX) {
        long r = wc_read(fd, buf + n, (unsigned long)(MPY_IMPORT_MAX - n));
        if (r < 0) {
            wc_close(fd);
            m_del(char, buf, MPY_IMPORT_MAX);
            mp_raise_OSError(MP_EIO);
        }
        if (r == 0)
            break;
        n += (size_t)r;
    }
    wc_close(fd);
    return mp_lexer_new_from_str_len(filename, buf, n, MPY_IMPORT_MAX);
}

/* --- Python open() backed by WindClone file descriptors ---------------- */

typedef struct _wc_file_t {
    mp_obj_base_t base;
    long fd;
} wc_file_t;

static mp_uint_t wc_file_read(mp_obj_t self_in, void *buf, mp_uint_t size, int *errcode) {
    wc_file_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->fd < 0) {
        *errcode = MP_EBADF;
        return MP_STREAM_ERROR;
    }
    long r = wc_read(self->fd, buf, (unsigned long)size);
    if (r < 0) {
        *errcode = (int)(-r);
        return MP_STREAM_ERROR;
    }
    return (mp_uint_t)r;
}

static mp_uint_t wc_file_write(mp_obj_t self_in, const void *buf, mp_uint_t size, int *errcode) {
    wc_file_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->fd < 0) {
        *errcode = MP_EBADF;
        return MP_STREAM_ERROR;
    }
    long r = wc_write(self->fd, buf, (unsigned long)size);
    if (r < 0) {
        *errcode = (int)(-r);
        return MP_STREAM_ERROR;
    }
    return (mp_uint_t)r;
}

static mp_uint_t wc_file_ioctl(mp_obj_t self_in, mp_uint_t request, uintptr_t arg, int *errcode) {
    wc_file_t *self = MP_OBJ_TO_PTR(self_in);
    switch (request) {
    case MP_STREAM_CLOSE:
        if (self->fd >= 0) {
            wc_close(self->fd);
            self->fd = -1;
        }
        return 0;
    case MP_STREAM_FLUSH:
        return 0;
    case MP_STREAM_SEEK: {
        struct mp_stream_seek_t *s = (struct mp_stream_seek_t *)arg;
        long r = wc_lseek(self->fd, (long)s->offset, (long)s->whence);
        if (r < 0) {
            *errcode = (int)(-r);
            return MP_STREAM_ERROR;
        }
        s->offset = (mp_off_t)r;
        return 0;
    }
    case MP_STREAM_GET_FILENO:
        return (mp_uint_t)self->fd;
    default:
        *errcode = MP_EINVAL;
        return MP_STREAM_ERROR;
    }
}

static const mp_stream_p_t wc_file_stream_p = {
    .read = wc_file_read,
    .write = wc_file_write,
    .ioctl = wc_file_ioctl,
    .is_text = true,
};

static const mp_rom_map_elem_t wc_file_locals_dict_table[] = {
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj) },
    { MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj) },
    { MP_ROM_QSTR(MP_QSTR_readlines), MP_ROM_PTR(&mp_stream_unbuffered_readlines_obj) },
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&mp_stream_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_seek), MP_ROM_PTR(&mp_stream_seek_obj) },
    { MP_ROM_QSTR(MP_QSTR_tell), MP_ROM_PTR(&mp_stream_tell_obj) },
    { MP_ROM_QSTR(MP_QSTR_flush), MP_ROM_PTR(&mp_stream_flush_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mp_stream_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj) },
    { MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&mp_stream___exit___obj) },
};
static MP_DEFINE_CONST_DICT(wc_file_locals_dict, wc_file_locals_dict_table);

static MP_DEFINE_CONST_OBJ_TYPE(
    mp_type_wc_file,
    MP_QSTR_file,
    MP_TYPE_FLAG_ITER_IS_STREAM,
    protocol, &wc_file_stream_p,
    locals_dict, &wc_file_locals_dict
    );

static const char *wc_kw_str(mp_map_t *kwargs, qstr key, const char *dflt) {
    if (kwargs == NULL)
        return dflt;
    mp_map_elem_t *el = mp_map_lookup(kwargs, MP_OBJ_NEW_QSTR(key), MP_MAP_LOOKUP);
    if (el == NULL)
        return dflt;
    return mp_obj_str_get_str(el->value);
}

static mp_obj_t wc_builtin_open(size_t n_args, const mp_obj_t *args, mp_map_t *kwargs) {
    if (n_args < 1 && wc_kw_str(kwargs, MP_QSTR_filename, NULL) == NULL)
        mp_raise_TypeError(MP_ERROR_TEXT("open needs a filename"));
    const char *path;
    if (n_args >= 1)
        path = mp_obj_str_get_str(args[0]);
    else
        path = wc_kw_str(kwargs, MP_QSTR_filename, "");
    const char *mode = n_args >= 2 ? mp_obj_str_get_str(args[1])
                                   : wc_kw_str(kwargs, MP_QSTR_mode, "r");
    long flags = 0;
    if (mode[0] == 'w')
        flags = WC_O_WRONLY | WC_O_CREAT | WC_O_TRUNC;
    else if (mode[0] == 'a')
        flags = WC_O_WRONLY | WC_O_CREAT | WC_O_APPEND;
    for (const char *m = mode; *m; m++) {
        if (*m == '+') {
            flags = (flags & ~WC_O_ACCMODE) | WC_O_RDWR;
        } else if (*m == 'x') {
            flags |= WC_O_EXCL;
        }
    }
    long fd = wc_open_flags(path, flags);
    if (fd < 0)
        mp_raise_OSError(MP_ENOENT);
    wc_file_t *o = mp_obj_malloc(wc_file_t, &mp_type_wc_file);
    o->fd = fd;
    return MP_OBJ_FROM_PTR(o);
}
MP_DEFINE_CONST_FUN_OBJ_KW(mp_builtin_open_obj, 1, wc_builtin_open);
