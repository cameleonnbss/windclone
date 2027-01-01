/* --- lot 0.1.662: UCRT minimale (jq 1.7.1), GDI snake et SHLWAPI ----- */
/* Les fonctions ci-dessous sont exposees par WIN32.DLL (ids 259..428) et
 * repondent aux imports api-ms-win-crt-*, ucrtbase, kernel32, user32, gdi32
 * et shlwapi. Les pointeurs utilisateur sont toujours verifies. */

static uint64_t ucrt_heap_ptr(uint64_t bytes, uint64_t *size_out)
{
    uint64_t p = heap_alloc_user(bytes + 16, 0);
    if (p == 0) {
        serial_write("ucrt: alloc failed ");
        serial_write_dec(bytes);
        serial_write("\n");
        return 0;
    }
    uint64_t sz = bytes;
    if (!u_write(p, &sz, 8))
        return 0;
    if (size_out != NULL)
        *size_out = sz;
    return p + 16;
}

static int64_t ucrt_malloc(uint64_t bytes)
{
    if (bytes == 0)
        bytes = 1;
    return (int64_t)ucrt_heap_ptr(bytes, NULL);
}

static int64_t ucrt_calloc(uint64_t n, uint64_t sz)
{
    if (n != 0 && sz > 0x7FFFFFFFULL / n)
        return 0;
    uint64_t total = n * sz;
    uint64_t p = ucrt_heap_ptr(total, NULL);
    if (p == 0)
        return 0;
    if (total != 0) {
        uint64_t done = 0;
        while (done < total) {
            uint64_t chunk = total - done;
            if (chunk > 256)
                chunk = 256;
            uint8_t z[256];
            memset(z, 0, (size_t)chunk);
            if (!u_write(p + done, z, chunk))
                return 0;
            done += chunk;
        }
    }
    return (int64_t)p;
}

static void ucrt_free(uint64_t p)
{
    (void)p;   /* tas a bump : la memoire est rendue a win32_end() */
}

static int64_t ucrt_realloc(uint64_t p, uint64_t bytes)
{
    if (p == 0)
        return ucrt_malloc(bytes);
    if (bytes == 0)
        bytes = 1;
    uint64_t old = 0;
    if (!u_read(p - 16, &old, 8))
        old = 0;
    uint64_t np = ucrt_heap_ptr(bytes, NULL);
    if (np == 0)
        return 0;
    uint64_t n = old < bytes ? old : bytes;
    if (n != 0) {
        uint64_t done = 0;
        while (done < n) {
            uint64_t chunk = n - done;
            if (chunk > 256)
                chunk = 256;
            uint8_t tmp[256];
            if (!u_read(p + done, tmp, chunk) || !u_write(np + done, tmp, chunk))
                return 0;
            done += chunk;
        }
    }
    return (int64_t)np;
}

/* --- chaines utilisateur -------------------------------------------- */
static uint64_t ucrt_strlen(uint64_t s)
{
    uint64_t n = 0;
    if (s == 0)
        return 0;
    for (;;) {
        if (!u_ok(s + n, 1, 0))
            return n;
        char c;
        if (!u_read(s + n, &c, 1) || c == '\0')
            return n;
        n++;
    }
}

static int64_t ucrt_strcmp2(uint64_t a, uint64_t b)
{
    for (uint64_t i = 0; ; i++) {
        uint8_t ca = 0, cb = 0;
        if (a != 0 && !u_read(a + i, &ca, 1)) ca = 0;
        if (b != 0 && !u_read(b + i, &cb, 1)) cb = 0;
        if (ca != cb)
            return (int64_t)ca - (int64_t)cb;
        if (ca == 0)
            return 0;
    }
}

static uint64_t ucrt_wcslen(uint64_t s)
{
    uint64_t n = 0;
    if (s == 0)
        return 0;
    for (;;) {
        uint16_t c = 0;
        if (!u_read(s + n * 2, &c, 2) || c == 0)
            return n;
        n++;
    }
}

static int64_t ucrt_memcmp2(uint64_t a, uint64_t b, uint64_t n)
{
    for (uint64_t i = 0; i < n; i++) {
        uint8_t ca = 0, cb = 0;
        if (!u_read(a + i, &ca, 1) || !u_read(b + i, &cb, 1))
            return 0;
        if (ca != cb)
            return (int64_t)ca - (int64_t)cb;
    }
    return 0;
}

static uint64_t ucrt_memchr(uint64_t s, int c, uint64_t n)
{
    for (uint64_t i = 0; i < n; i++) {
        uint8_t ch = 0;
        if (!u_read(s + i, &ch, 1))
            return 0;
        if (ch == (uint8_t)c)
            return s + i;
    }
    return 0;
}

static uint64_t ucrt_memcpy2(uint64_t d, uint64_t s, uint64_t n)
{
    if (n == 0)
        return d;
    if (u_ok(d, n, 1) && u_ok(s, n, 0)) {
        memmove((void *)(uintptr_t)d, (const void *)(uintptr_t)s, (size_t)n);
        return d;
    }
    for (uint64_t i = 0; i < n; i++) {
        uint8_t c = 0;
        if (!u_read(s + i, &c, 1) || !u_write(d + i, &c, 1))
            break;
    }
    return d;
}

static uint64_t ucrt_memset2(uint64_t d, int c, uint64_t n)
{
    if (n == 0)
        return d;
    if (u_ok(d, n, 1)) {
        memset((void *)(uintptr_t)d, c, (size_t)n);
        return d;
    }
    uint8_t b = (uint8_t)c;
    for (uint64_t i = 0; i < n; i++)
        if (!u_write(d + i, &b, 1))
            break;
    return d;
}

/* --- nombres, UCRT runtime ------------------------------------------ */
typedef union { double d; uint64_t u; } uf_bits;

static int ucrt_isdigit(int c) { return c >= '0' && c <= '9'; }
static uint64_t ucrt_fmt_uint(char *out, uint64_t cap, uint64_t *pos,
                              uint64_t v, int base, int upper)
{
    char tmp[24];
    int n = 0;
    const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0)
        tmp[n++] = '0';
    while (v != 0 && n < 24) {
        tmp[n++] = dig[v % (uint64_t)base];
        v /= (uint64_t)base;
    }
    while (n > 0 && *pos + 1 < cap)
        out[(*pos)++] = tmp[--n];
    return *pos;
}

/* Formate `fmt` avec une va_list utilisateur pointee par `va` (pile Win64:
 * chaque argument occupe 8 octets). Rend le nombre d'octets produits. */
static int ucrt_vformat(char *out, uint64_t cap, const char *fmt, uint64_t va)
{
    uint64_t pos = 0;
    uint64_t argp = va;
    int nargs = 0;
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            if (pos + 1 < cap)
                out[pos++] = *p;
            continue;
        }
        p++;
        if (*p == '%') {
            if (pos + 1 < cap)
                out[pos++] = '%';
            continue;
        }
        int left = 0, zero = 0, width = 0;
        for (; *p == '-' || *p == '0' || *p == '+' || *p == ' ' || *p == '#'; p++) {
            if (*p == '-') left = 1;
            if (*p == '0') zero = 1;
        }
        if (*p == '*') {
            uint64_t wv = 0;
            if (u_read(argp, &wv, 8)) { width = (int)wv; argp += 8; }
            p++;
        } else {
            while (ucrt_isdigit(*p)) { width = width * 10 + (*p - '0'); p++; }
        }
        int prec = -1;
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') {
                uint64_t pv = 0;
                if (u_read(argp, &pv, 8)) { prec = (int)pv; argp += 8; }
                p++;
            } else {
                while (ucrt_isdigit(*p)) { prec = prec * 10 + (*p - '0'); p++; }
            }
        }
        int lng = 0;
        while (*p == 'l' || *p == 'h' || *p == 'z' || *p == 'I' || *p == '6' || *p == '4') {
            if (*p == 'l') lng++;
            if (*p == 'h') lng--;
            p++;
            if (*p == '6' || *p == '4') { lng++; }
        }
        char conv = *p;
        if (conv == '\0')
            break;
        char tmp[600];
        int len = 0;
        if (conv == 's') {
            uint64_t sp = 0;
            if (u_read(argp, &sp, 8)) argp += 8;
            if (sp == 0) {
                const char *ns = "(null)";
                while (ns[len]) { tmp[len] = ns[len]; len++; }
            } else {
                unsigned maxn = prec >= 0 ? (unsigned)prec : 500;
                if (maxn > 500) maxn = 500;
                while ((unsigned)len < maxn) {
                    char c = 0;
                    if (!u_read(sp + (uint64_t)len, &c, 1) || c == '\0')
                        break;
                    tmp[len++] = c;
                }
            }
        } else if (conv == 'c') {
            uint64_t cv = 0;
            if (u_read(argp, &cv, 8)) argp += 8;
            tmp[0] = (char)(cv & 0xFF);
            len = 1;
        } else if (conv == 'd' || conv == 'i') {
            uint64_t v = 0;
            if (u_read(argp, &v, 8)) argp += 8;
            int64_t sv;
            if (lng <= 0) sv = (int32_t)(uint32_t)v;
            else if (lng == 1) sv = (int64_t)(int32_t)v;
            else sv = (int64_t)v;
            if (sv < 0) { tmp[len++] = '-'; v = (uint64_t)(-sv); }
            else v = (uint64_t)sv;
            uint64_t q = (uint64_t)len;
            ucrt_fmt_uint(tmp, sizeof tmp, &q, v, 10, 0);
            len = (int)q;
        } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o' || conv == 'p') {
            uint64_t v = 0;
            if (u_read(argp, &v, 8)) argp += 8;
            if (lng <= 0 && conv != 'p')
                v = (uint32_t)v;
            int base = conv == 'o' ? 8 : (conv == 'u' || conv == 'd' ? 10 : 16);
            uint64_t q = 0;
            if (conv == 'p') {
                tmp[q++] = '0'; tmp[q++] = 'x';
            }
            ucrt_fmt_uint(tmp, sizeof tmp, &q, v, base, conv == 'X');
            len = (int)q;
        } else if (conv == 'f' || conv == 'F' || conv == 'e' || conv == 'E' ||
                   conv == 'g' || conv == 'G') {
            uint64_t bits = 0;
            if (u_read(argp, &bits, 8)) argp += 8;
            int sign = (int)(bits >> 63);
            int exp = (int)((bits >> 52) & 0x7FF);
            uint64_t mant = bits & 0x000FFFFFFFFFFFFFULL;
            if (prec < 0) prec = 6;
            if (prec > 9) prec = 9;
            if (sign) tmp[len++] = '-';
            uint64_t ip = 0;
            uint64_t rem = 0;
            int shift = 0;
            if (exp == 0x7FF) {
                const char *inf = "inf";
                for (int k = 0; k < 3; k++) tmp[len++] = inf[k];
            } else {
                uint64_t m = (exp == 0) ? mant : (mant | (1ULL << 52));
                int e2 = (exp == 0 ? -1022 : exp - 1023) - 52;
                if (e2 >= 0) {
                    if (e2 <= 20) ip = m << e2;
                } else {
                    shift = -e2;
                    if (shift < 64) {
                        if (shift == 0) ip = m;
                        else { ip = m >> shift; rem = m & ((1ULL << shift) - 1); }
                    }
                }
                uint64_t q = (uint64_t)len;
                ucrt_fmt_uint(tmp, sizeof tmp, &q, ip, 10, 0);
                len = (int)q;
                if (prec > 0 && len < 500) {
                    tmp[len++] = '.';
                    for (int i = 0; i < prec; i++) {
                        int dg = 0;
                        if (shift > 0 && shift < 60) {
                            rem *= 10;
                            dg = (int)(rem >> shift);
                            rem &= (1ULL << shift) - 1;
                        }
                        tmp[len++] = (char)('0' + (dg > 9 ? 9 : dg));
                    }
                }
            }
        } else {
            tmp[len++] = '%';
            tmp[len++] = conv;
        }
        (void)nargs;
        int pad = width > len ? width - len : 0;
        if (!left)
            for (int i = 0; i < pad; i++)
                if (pos + 1 < cap) out[pos++] = zero ? '0' : ' ';
        for (int i = 0; i < len; i++)
            if (pos + 1 < cap) out[pos++] = tmp[i];
        if (left)
            for (int i = 0; i < pad; i++)
                if (pos + 1 < cap) out[pos++] = ' ';
    }
    if (cap > 0)
        out[pos < cap ? pos : cap - 1] = '\0';
    return (int)pos;
}

static uint64_t ucrt_argc_ptr;
static uint64_t ucrt_argv_ptr;
static uint64_t ucrt_wargv_ptr;
static int ucrt_args_built;
static uint64_t ucrt_iob_handles[3];
static uint64_t ucrt_errno_cell;
static uint64_t ucrt_strerror_buf;

static void ucrt_reset(void)
{
    ucrt_args_built = 0;
    ucrt_argc_ptr = 0;
    ucrt_argv_ptr = 0;
    ucrt_wargv_ptr = 0;
    ucrt_iob_handles[0] = ucrt_iob_handles[1] = ucrt_iob_handles[2] = 0;
    ucrt_errno_cell = 0;
    ucrt_strerror_buf = 0;
}

static void ucrt_build_args(void)
{
    if (ucrt_args_built)
        return;
    ucrt_args_built = 1;
    uint64_t argc_cell = heap_alloc_user(4, 1);
    uint64_t argv_cell = heap_alloc_user(8, 1);
    uint64_t wargv_cell = heap_alloc_user(8, 1);
    uint64_t arr = heap_alloc_user(8 * 64, 1);
    uint64_t warr = heap_alloc_user(8 * 64, 1);
    int argc = 0;
    char tok[256];
    int tl = 0, quote = 0;
    for (uint64_t i = 0; ; i++) {
        char c = 0;
        if (!u_read(st.cmdline + i, &c, 1))
            c = 0;
        if (c == '"') { quote = !quote; continue; }
        if ((c == ' ' || c == '\t' || c == '\0') && !quote) {
            if (tl > 0 && argc < 63) {
                tok[tl] = '\0';
                uint64_t cp = heap_alloc_user((uint64_t)tl + 1, 1);
                if (cp != 0) {
                    for (int k = 0; k <= tl; k++)
                        u_write(cp + (uint64_t)k, &tok[k], 1);
                    uint64_t slot = cp;
                    u_write(arr + (uint64_t)argc * 8, &slot, 8);
                    uint64_t n = (uint64_t)tl;
                    uint64_t wp = heap_alloc_user((n + 1) * 2, 1);
                    for (uint64_t k = 0; k <= n; k++) {
                        uint16_t w = k < n ? (uint16_t)(unsigned char)tok[k] : 0;
                        u_write(wp + k * 2, &w, 2);
                    }
                    u_write(warr + (uint64_t)argc * 8, &wp, 8);
                    argc++;
                }
            }
            tl = 0;
            if (c == '\0')
                break;
            continue;
        }
        if (tl < 255)
            tok[tl++] = c;
    }
    (void)quote;
    uint64_t zero = 0;
    u_write(arr + (uint64_t)argc * 8, &zero, 8);
    u_write(warr + (uint64_t)argc * 8, &zero, 8);
    u_write(argv_cell, &arr, 8);
    u_write(wargv_cell, &warr, 8);
    int32_t ac = argc;
    u_write(argc_cell, &ac, 4);
    ucrt_argc_ptr = argc_cell;
    ucrt_argv_ptr = argv_cell;
    ucrt_wargv_ptr = wargv_cell;
}

static int64_t ucrt_stream_fd(uint64_t stream)
{
    int32_t fd = -1;
    if (stream == 0 || !u_read(stream, &fd, 4))
        return -1;
    return fd;
}

static uint64_t ucrt_iob(int idx)
{
    if (idx < 0 || idx > 2)
        return 0;
    if (ucrt_iob_handles[idx] == 0) {
        uint64_t p = heap_alloc_user(64, 1);
        if (p == 0)
            return 0;
        int32_t fd = idx;
        u_write(p, &fd, 4);
        ucrt_iob_handles[idx] = p;
    }
    return ucrt_iob_handles[idx];
}

/* v0.1.677: read from a UCRT file descriptor. fd 0 is the shell's pipeline
 * bytes (`a | prog`) or `<` file, then EOF: a prompt's keyboard is not a
 * stream that ends, so a program that reads it would block forever. Real
 * files go through vfs_read. Returns bytes read, 0 at EOF, -1 on error. */
static int64_t ucrt_fd_read(int fd, uint64_t ubuf, uint64_t count)
{
    if (count == 0)
        return 0;
    if (count > 4096)
        count = 4096;
    uint8_t tmp[4096];
    int64_t got;
    if (fd == 0) {
        if (shell_pipe_bound())
            got = (int64_t)shell_pipe_read(tmp, count);
        else if (shell_input_bound())
            got = (int64_t)shell_input_read(tmp, count);
        else
            got = 0;
    } else if (fd == 1 || fd == 2) {
        got = -1;
    } else if (fd >= WIN32_PIPE_FD_BASE) {
        got = win32_pipe_fd_read(fd, tmp, count);
    } else {
        got = vfs_read(fd, tmp, count);
        if (got < 0)
            got = -1;
    }
    if (got > 0 && !u_write(ubuf, tmp, (uint64_t)got))
        return -1;
    return got;
}

/* Kernel-buffer variants: fgets/getc/fputc pass a kernel stack byte, which
 * u_read/u_write rightly reject because it is not in the user window. */
static int64_t ucrt_fd_read_k(int fd, void *dst, uint64_t count)
{
    if (count == 0)
        return 0;
    if (fd == 0) {
        if (shell_pipe_bound())
            return (int64_t)shell_pipe_read(dst, count);
        if (shell_input_bound())
            return (int64_t)shell_input_read(dst, count);
        return 0;
    }
    if (fd == 1 || fd == 2)
        return -1;
    if (fd >= WIN32_PIPE_FD_BASE)
        return win32_pipe_fd_read(fd, dst, count);
    return vfs_read(fd, dst, count);
}

static int64_t ucrt_fd_write_k(int fd, const void *src, uint64_t count)
{
    if (count == 0)
        return 0;
    if (fd < 0)
        return -1;
    if (fd == 1 || fd == 2)
        return vfs_write(fd, src, count);
    if (fd >= WIN32_PIPE_FD_BASE)
        return win32_pipe_fd_write(fd, src, count);
    return vfs_write(fd, src, count);
}

static int64_t ucrt_fd_write(int fd, uint64_t buf, uint64_t count)
{
    if (count == 0)
        return 0;
    if (fd == 1 || fd == 2) {
        uint64_t h = fd == 2 ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
        return console_emit(h, buf, count, 0) ? (int64_t)count : 0;
    }
    if (count > 65536)
        count = 65536;
    uint8_t *tmp = (uint8_t *)kmalloc((size_t)count);
    if (tmp == NULL)
        return 0;
    if (!u_read(buf, tmp, count)) {
        kfree(tmp);
        return 0;
    }
    int64_t w = (fd >= WIN32_PIPE_FD_BASE)
                    ? win32_pipe_fd_write(fd, tmp, count)
                    : vfs_write(fd, tmp, count);
    kfree(tmp);
    return w;
}

/* Stream layout of a UCRT FILE* (64 bytes, zeroed at creation):
 * int32 fd @0, int32 eof @4, int32 err @8, int32 owned @12. */
static uint64_t ucrt_stream_new(int fd, int owned)
{
    uint64_t p = heap_alloc_user(64, 1);
    if (p == 0)
        return 0;
    int32_t f32 = fd;
    if (!u_write(p, &f32, 4))
        return 0;
    if (owned) {
        int32_t o = 1;
        u_write(p + 12, &o, 4);
    }
    return p;
}

static void ucrt_stream_flag(uint64_t stream, unsigned off, int32_t val)
{
    if (stream != 0)
        u_write(stream + off, &val, 4);
}

static int32_t ucrt_stream_get(uint64_t stream, unsigned off)
{
    int32_t v = 0;
    if (stream != 0)
        u_read(stream + off, &v, 4);
    return v;
}

/* Open a normalized VFS path with a C mode string (r/w/a, optional + and b). */
static int64_t ucrt_open_mode(const char *rawpath, const char *mode)
{
    char path[160];
    if (rawpath == NULL || rawpath[0] == '\0')
        return -1;
    if (win32_normalize_path(rawpath, path, sizeof path) != 0)
        return -1;
    int plus = 0;
    for (unsigned i = 0; mode[i]; i++)
        if (mode[i] == '+')
            plus = 1;
    uint32_t flags;
    if (mode[0] == 'w') {
        flags = (plus ? WC_O_RDWR : WC_O_WRONLY) | WC_O_CREAT | WC_O_TRUNC;
    } else if (mode[0] == 'a') {
        flags = (plus ? WC_O_RDWR : WC_O_WRONLY) | WC_O_CREAT | WC_O_APPEND;
    } else {
        flags = plus ? WC_O_RDWR : WC_O_RDONLY;
    }
    int64_t fd = vfs_open_flags(path, flags);
    if (fd < 0)
        return -1;
    return fd;
}

static int64_t ucrt_fopen_common(const char *rawpath, const char *mode)
{
    int64_t fd = ucrt_open_mode(rawpath, mode);
    if (fd < 0)
        return 0;
    uint64_t s = ucrt_stream_new((int)fd, 1);
    if (s == 0) {
        vfs_close((int)fd);
        return 0;
    }
    serial_write("ucrt: fopen '");
    serial_write(rawpath);
    serial_write("' mode '");
    serial_write(mode);
    serial_write("'\n");
    return (int64_t)s;
}

static void ucrt_exit_logged(int code)
{
    serial_write("win32: ExitProcess code ");
    serial_write_signed(code);
    serial_write("\n");
    usermode_exit(code);
}

static int64_t ucrt_stdout_printf(uint64_t stream, uint64_t ufmt, uint64_t va)
{
    char fmt[512], out[2048];
    if (u_cstr(ufmt, fmt, sizeof fmt) < 0)
        return -1;
    int n = ucrt_vformat(out, sizeof out, fmt, va);
    int fd = (int)ucrt_stream_fd(stream);
    if (fd < 0)
        fd = 1;
    if (n > 0)
        vfs_write(fd, out, (uint64_t)n);
    return n;
}

static void ucrt_fill_stat_ex(uint64_t buf, int64_t size, int is_dir, uint64_t mtime)
{
    uint8_t b[64];
    memset(b, 0, sizeof b);
    uint16_t mode = is_dir ? 0x41ED : 0x81A4;
    int16_t nlink = 1;
    int64_t sz = is_dir ? 0 : (size < 0 ? 0 : size);
    int64_t now = 1767225600 + (int64_t)(timer_ticks() / 100);
    if (mtime != 0)
        now = (int64_t)mtime;
    memcpy(b + 6, &mode, 2);
    memcpy(b + 8, &nlink, 2);
    memcpy(b + 16, &sz, 8);
    memcpy(b + 24, &now, 8);
    memcpy(b + 32, &now, 8);
    memcpy(b + 40, &now, 8);
    u_write(buf, b, 48);
}

static void ucrt_fill_stat(uint64_t buf, int64_t size)
{
    ucrt_fill_stat_ex(buf, size, 0, 0);
}

/* v0.1.764: _stat64 on real files and directories through vfs_stat. */
static int64_t ucrt_stat_path(uint64_t upath, uint64_t ubuf)
{
    char raw[128], path[128];
    if (u_cstr(upath, raw, sizeof raw) < 0)
        return -1;
    if (win32_normalize_path(raw, path, sizeof path) != 0)
        return -1;
    struct wc_stat ws;
    memset(&ws, 0, sizeof ws);
    if (vfs_stat(path, &ws) != 0) {
        serial_write("ucrt: _stat64 '");
        serial_write(raw);
        serial_write("' failed\n");
        return -1;
    }
    int is_dir = ws.type == WC_ENTRY_DIR;
    ucrt_fill_stat_ex(ubuf, (int64_t)ws.size, is_dir, ws.mtime);
    serial_write("ucrt: _stat64 '");
    serial_write(raw);
    serial_write("' type ");
    serial_write(is_dir ? "dir" : "file");
    serial_write(" size ");
    serial_write_dec(is_dir ? 0 : ws.size);
    serial_write("\n");
    return 0;
}

struct ucrt_tm {
    int32_t sec, min, hour, mday, mon, year, wday, yday, isdst;
};

static void ucrt_gmtime_core(int64_t t, struct ucrt_tm *tm)
{
    int64_t days = t / 86400;
    int64_t rem = t % 86400;
    if (rem < 0) { rem += 86400; days--; }
    tm->hour = (int32_t)(rem / 3600);
    tm->min = (int32_t)((rem % 3600) / 60);
    tm->sec = (int32_t)(rem % 60);
    tm->wday = (int32_t)((days + 4) % 7);
    int64_t y = 1970;
    for (;;) {
        int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
        int dy = leap ? 366 : 365;
        if (days < dy)
            break;
        days -= dy;
        y++;
    }
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    int m = 0;
    for (; m < 12; m++) {
        int dm = mdays[m] + (m == 1 && leap ? 1 : 0);
        if (days < dm)
            break;
        days -= dm;
    }
    if (m > 11) m = 11;
    tm->year = (int32_t)(y - 1900);
    tm->mon = m;
    tm->mday = (int32_t)days + 1;
    tm->yday = (int32_t)days;
    tm->isdst = 0;
}

static uint64_t ucrt_tm_out;

static uint64_t ucrt_make_tm(const struct ucrt_tm *tm)
{
    if (ucrt_tm_out == 0)
        ucrt_tm_out = heap_alloc_user(sizeof(struct ucrt_tm), 1);
    if (ucrt_tm_out != 0)
        u_write(ucrt_tm_out, tm, sizeof(struct ucrt_tm));
    return ucrt_tm_out;
}

extern int64_t win32_math_call(unsigned id, uint64_t a1, uint64_t a2, uint64_t a3);
extern int64_t win32_qsort_call(struct syscall_frame *f, uint64_t base, uint64_t num, uint64_t width, uint64_t cmp, int *upcalled);
extern uint64_t win32_math_frexp(uint64_t bits, int32_t *exp_out);
extern uint64_t win32_math_modf(uint64_t bits, uint64_t *ip_out);
extern uint64_t win32_math_wcstod(const uint16_t *chars, int maxc, int *used);
extern void win32_math_sincos_bits(uint64_t xb, uint64_t *sb, uint64_t *cb);
extern void win32_math_set_xmm0(uint64_t bits);

static int64_t ucrt_dispatch(struct syscall_frame *f, unsigned id,
                             uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
                             int *upcalled)
{
    if (id >= WIN32_API__fdopen && id <= WIN32_API_tgamma &&
        id != WIN32_API_frexp && id != WIN32_API_modf)
        return win32_math_call(id, a1, a2, a3);
    if (id >= WIN32_API_DirectInput8Create &&
        id <= WIN32_API_DInputDevice_GetObjectInfo)
        return dinput_call(f, id, a1, a2, a3, a4, upcalled);
    switch (id) {
    /* --- kernel32 manquantes pour jq --------------------------------- */
    case WIN32_API_AreFileApisANSI:
        return 1;
    case WIN32_API_GetHandleInformation:
        if (a2 != 0) { uint32_t fl = 1; if (!u_write(a2, &fl, 4)) return 0; }
        return 1;
    case WIN32_API_GetThreadPriority:
        return st.thread_priority;
    case WIN32_API_GetTimeZoneInformation:
        if (a1 != 0) {
            uint8_t z[172];
            memset(z, 0, sizeof z);
            /* UTC: zero bias, standard name at offset 0, no daylight rule. */
            const char *nm = "Coordinated Universal Time";
            uint16_t w[64];
            unsigned k = 0;
            while (nm[k] && k < 63) { w[k] = (uint16_t)nm[k]; k++; }
            w[k] = 0;
            memcpy(z + 4, w, (k + 1) * 2);
            u_write(a1, z, sizeof z);
        }
        return 0;
    case WIN32_API_IsDBCSLeadByteEx:
        return 0;
    case WIN32_API_IsProcessorFeaturePresent:
        return 1;
    case WIN32_API_OpenProcess:
        return (int64_t)(0x7200ULL | (a3 & 0xFFF));
    case WIN32_API_OutputDebugStringA: {
        char s[256];
        if (u_cstr(a1, s, sizeof s) >= 0) {
            serial_write("win32: OutputDebugString ");
            serial_write(s);
            serial_write("\n");
        }
        return 0;
    }
    case WIN32_API_RaiseException:
        /* v0.1.695: real software exception through the SEH dispatcher. */
        return seh_raise(f, (uint32_t)a1, (uint32_t)a2, (uint32_t)a3, a4,
                         upcalled);
    case WIN32_API_RtlUnwind:
        /* v0.1.702: RtlUnwind(TargetFrame, TargetIp, ExceptionRecord, ReturnValue) */
        return seh_rtl_unwind(f, a1, a2, a3, a4, 0, upcalled);
    case WIN32_API_RtlUnwindEx:
        /* v0.1.702: RtlUnwindEx(..., ContextRecord, HistoryTable): the two
         * extra stack arguments are accepted and ignored. */
        return seh_rtl_unwind(f, a1, a2, a3, a4, 1, upcalled);
    case WIN32_API_RemoveVectoredExceptionHandler:
        return 1;
    case WIN32_API_SetConsoleMode:
        return 1;
    case WIN32_API_SetProcessAffinityMask:
        return 1;
    case WIN32_API_SetThreadPriority: {
        int pr = (int32_t)a2;
        if (pr < -15) pr = -15;
        if (pr > 15) pr = 15;
        st.thread_priority = pr;
        return 1;
    }
    case WIN32_API_TerminateProcess:
        ucrt_exit_logged((int)(uint32_t)a2);
        return 1;
    case WIN32_API_TryEnterCriticalSection:
        /* Lot 0.1.873 : vraie tentative non bloquante (recursion admise,
         * 0 si un autre thread possede la section). */
        return wt_cs_try_acquire(a1, wt_tid()) ? 1 : 0;

    /* --- shlwapi ------------------------------------------------------ */
    case WIN32_API_PathIsRelativeA: {
        char s[256];
        if (u_cstr(a1, s, sizeof s) < 0)
            return 1;
        if (s[0] == '\\' || s[0] == '/')
            return 0;
        if (s[0] != '\0' && s[1] == ':')
            return 0;
        return 1;
    }

    /* --- snake : user32/gdi32 ---------------------------------------- */
    case WIN32_API_RegisterClassExA: {
        uint8_t wc[72];
        if (!u_read(a1, wc, sizeof wc))
            return 0;
        uint64_t proc;
        memcpy(&proc, wc + 8, 8);
        uint32_t brush;
        memcpy(&brush, wc + 48, 4);
        uint64_t nameptr;
        memcpy(&nameptr, wc + 64, 8);
        char name[64];
        if (u_cstr(nameptr, name, sizeof name) < 0)
            return 0;
        for (unsigned i = 0; i < WIN32_MAX_CLASSES; i++) {
            if (!st.classes[i].used) {
                st.classes[i].used = 1;
                st.classes[i].proc = proc;
                st.classes[i].brush = brush;
                st.classes[i].is_wide = 0;
                copy_str(st.classes[i].name, sizeof st.classes[i].name, name);
                serial_write("win32: RegisterClassExA ");
                serial_write(name);
                serial_write("\n");
                return 0xC001 + (int64_t)i;
            }
        }
        return 0;
    }
    case WIN32_API_LoadIconA:
        return 1;
    case WIN32_API_AdjustWindowRectEx: {
        int32_t r[4];
        if (!u_read(a1, r, 16)) return 0;
        r[0] -= 8; r[1] -= 31; r[2] += 8; r[3] += 31;
        return u_write(a1, r, 16);
    }
    case WIN32_API_CreateFontA: {
        int h = (int)(int32_t)a1;
        if (h < 0) h = -h;
        if (h > 255) h = 255;
        return (int64_t)(0x04000000ULL | ((uint64_t)(unsigned)h << 8));
    }
    case WIN32_API_RoundRect: {
        struct win32_window *w = win_for_dc(a1);
        if (w == NULL) return 0;
        int l = (int32_t)a2, t = (int32_t)a3, r = (int32_t)a4;
        int b = (int32_t)arg_on_stack(f, 5);
        int cx = (int)(int32_t)arg_on_stack(f, 6);
        int cy = (int)(int32_t)arg_on_stack(f, 7);
        if (r < l) { int tmp = l; l = r; r = tmp; }
        if (b < t) { int tmp = t; t = b; b = tmp; }
        int rx = cx > 0 ? cx / 2 : 0, ry = cy > 0 ? cy / 2 : 0;
        if (rx > (r - l) / 2) rx = (r - l) / 2;
        if (ry > (b - t) / 2) ry = (b - t) / 2;
        if (rx < 1 || ry < 1) {
            raster_fill(w, l + 1, t + 1, r, b, w->gdi_brush);
            raster_rect(w, l, t, r, b, w->gdi_pen);
            return 1;
        }
        raster_fill(w, l + rx, t + 1, r - rx, b, w->gdi_brush);
        raster_fill(w, l + 1, t + ry, r, b - ry, w->gdi_brush);
        raster_ellipse(w, l, t, l + 2 * rx, t + 2 * ry, w->gdi_pen, w->gdi_brush);
        raster_ellipse(w, r - 2 * rx, t, r, t + 2 * ry, w->gdi_pen, w->gdi_brush);
        raster_ellipse(w, l, b - 2 * ry, l + 2 * rx, b, w->gdi_pen, w->gdi_brush);
        raster_ellipse(w, r - 2 * rx, b - 2 * ry, r, b, w->gdi_pen, w->gdi_brush);
        return 1;
    }

    /* --- UCRT : tas --------------------------------------------------- */
    case WIN32_API_malloc: return ucrt_malloc(a1);
    case WIN32_API_calloc: return ucrt_calloc(a1, a2);
    case WIN32_API_realloc: return ucrt_realloc(a1, a2);
    case WIN32_API_free: ucrt_free(a1); return 0;
    case WIN32_API__set_new_mode: return 0;

    /* --- UCRT : chaines ----------------------------------------------- */
    case WIN32_API_strlen: return (int64_t)ucrt_strlen(a1);
    case WIN32_API_wcslen: return (int64_t)ucrt_wcslen(a1);
    case WIN32_API_strcmp: return ucrt_strcmp2(a1, a2);
    case WIN32_API_strcpy: {
        char tmp[1024];
        unsigned i = 0;
        for (; i + 1 < sizeof tmp; i++) {
            char c = 0;
            if (!u_read(a2 + i, &c, 1)) break;
            tmp[i] = c;
            if (c == '\0') break;
        }
        tmp[sizeof tmp - 1] = '\0';
        for (unsigned k = 0; k <= i && k < sizeof tmp; k++)
            u_write(a1 + k, &tmp[k], 1);
        return (int64_t)a1;
    }
    case WIN32_API_strncpy: {
        uint64_t n = ucrt_strlen(a2);
        uint64_t lim = n < a3 ? n : a3;
        for (uint64_t i = 0; i < lim; i++) {
            char c = 0;
            u_read(a2 + i, &c, 1);
            u_write(a1 + i, &c, 1);
        }
        for (uint64_t i = lim; i < a3; i++) {
            char c = 0;
            u_write(a1 + i, &c, 1);
        }
        return (int64_t)a1;
    }
    case WIN32_API_strncmp: {
        for (uint64_t i = 0; i < a3; i++) {
            uint8_t ca = 0, cb = 0;
            u_read(a1 + i, &ca, 1);
            u_read(a2 + i, &cb, 1);
            if (ca != cb) return (int64_t)ca - (int64_t)cb;
            if (ca == 0) return 0;
        }
        return 0;
    }
    case WIN32_API__strnicmp: {
        for (uint64_t i = 0; i < a3; i++) {
            uint8_t ca = 0, cb = 0;
            u_read(a1 + i, &ca, 1);
            u_read(a2 + i, &cb, 1);
            if (ca >= 'A' && ca <= 'Z') ca = (uint8_t)(ca + 32);
            if (cb >= 'A' && cb <= 'Z') cb = (uint8_t)(cb + 32);
            if (ca != cb) return (int64_t)ca - (int64_t)cb;
            if (ca == 0) return 0;
        }
        return 0;
    }
    case WIN32_API_strcat: {
        uint64_t n = ucrt_strlen(a1), m = ucrt_strlen(a2);
        for (uint64_t i = 0; i <= m; i++) {
            char c = 0;
            if (i < m)
                u_read(a2 + i, &c, 1);
            if (!u_write(a1 + n + i, &c, 1))
                return 0;
        }
        return (int64_t)a1;
    }
    case WIN32_API_strcspn: {
        uint64_t n = 0;
        for (;;) {
            char c = 0;
            if (!u_read(a1 + n, &c, 1) || c == '\0') break;
            int found = 0;
            for (uint64_t j = 0; ; j++) {
                char d = 0;
                if (!u_read(a2 + j, &d, 1) || d == '\0') break;
                if (d == c) { found = 1; break; }
            }
            if (found) break;
            n++;
        }
        return (int64_t)n;
    }
    case WIN32_API_strpbrk: {
        for (uint64_t i = 0; ; i++) {
            char c = 0;
            if (!u_read(a1 + i, &c, 1) || c == '\0') return 0;
            for (uint64_t j = 0; ; j++) {
                char d = 0;
                if (!u_read(a2 + j, &d, 1) || d == '\0') break;
                if (d == c) return (int64_t)(a1 + i);
            }
        }
    }
    case WIN32_API_strtol:
    case WIN32_API_strtoul:
    case WIN32_API_strtoll:
    case WIN32_API_strtoull: {
        int64_t base = (int64_t)a3;
        uint64_t p = a1;
        char c = 0;
        u_read(p, &c, 1);
        while (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            p++; u_read(p, &c, 1);
        }
        int neg = 0;
        if (c == '+' || c == '-') { neg = c == '-'; p++; u_read(p, &c, 1); }
        if (base == 0) {
            if (c == '0') {
                uint64_t q = p + 1; char d = 0; u_read(q, &d, 1);
                if (d == 'x' || d == 'X') { base = 16; p = q + 1; u_read(p, &c, 1); }
                else base = 8;
            } else base = 10;
        } else if (base == 16 && c == '0') {
            uint64_t q = p + 1; char d = 0; u_read(q, &d, 1);
            if (d == 'x' || d == 'X') { p = q + 1; u_read(p, &c, 1); }
        }
        if (base < 2 || base > 36) return 0;
        uint64_t val = 0; int any = 0;
        for (;;) {
            int d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'Z') d = c - 'A' + 36;
            if (d < 0 || d >= base) break;
            any = 1;
            if (val > (0xFFFFFFFFFFFFFFFFULL - (uint64_t)d) / (uint64_t)base) {
                val = 0xFFFFFFFFFFFFFFFFULL; /* saturate like strtoull */
            } else val = val * (uint64_t)base + (uint64_t)d;
            p++; u_read(p, &c, 1);
        }
        if (a2 != 0) {
            uint64_t end = any ? p : a1;
            u_write(a2, &end, 8);
        }
        if (neg) val = (uint64_t)(-(int64_t)val);
        return (int64_t)val;
    }
    case WIN32_API_strspn: {
        uint64_t n = 0;
        for (;;) {
            char c = 0;
            if (!u_read(a1 + n, &c, 1) || c == '\0') break;
            int found = 0;
            for (uint64_t j = 0; ; j++) {
                char d = 0;
                if (!u_read(a2 + j, &d, 1) || d == '\0') break;
                if (d == c) { found = 1; break; }
            }
            if (!found) break;
            n++;
        }
        return (int64_t)n;
    }
    case WIN32_API__strdup: {
        uint64_t n = ucrt_strlen(a1);
        uint64_t p = heap_alloc_user(n + 1, 1);
        if (p == 0) return 0;
        for (uint64_t i = 0; i <= n; i++) {
            char c = 0;
            if (i < n) u_read(a1 + i, &c, 1);
            u_write(p + i, &c, 1);
        }
        return (int64_t)p;
    }
    case WIN32_API_isalnum:
        return ((a1 >= '0' && a1 <= '9') || (a1 >= 'a' && a1 <= 'z') || (a1 >= 'A' && a1 <= 'Z')) ? 1 : 0;
    case WIN32_API_isalpha:
        return ((a1 >= 'a' && a1 <= 'z') || (a1 >= 'A' && a1 <= 'Z')) ? 1 : 0;
    case WIN32_API_isspace:
        return (a1 == ' ' || a1 == '\t' || a1 == '\n' || a1 == '\r' || a1 == '\f' || a1 == '\v') ? 1 : 0;
    /* Lot 0.1.854: ctype/strings for nasm.exe. */
    case WIN32_API_iscntrl:
        return ((a1 < 32) || a1 == 127) ? 1 : 0;
    case WIN32_API_ispunct:
        return (a1 > 32 && a1 < 127 && !((a1 >= '0' && a1 <= '9') ||
                (a1 >= 'a' && a1 <= 'z') || (a1 >= 'A' && a1 <= 'Z'))) ? 1 : 0;
    case WIN32_API_isxdigit:
        return ((a1 >= '0' && a1 <= '9') || (a1 >= 'a' && a1 <= 'f') ||
                (a1 >= 'A' && a1 <= 'F')) ? 1 : 0;
    case WIN32_API_tolower:
        return (a1 >= 'A' && a1 <= 'Z') ? (int64_t)(a1 + 32) : (int64_t)a1;
    case WIN32_API_toupper:
        return (a1 >= 'a' && a1 <= 'z') ? (int64_t)(a1 - 32) : (int64_t)a1;
    case WIN32_API_memcpy: return (int64_t)ucrt_memcpy2(a1, a2, a3);
    case WIN32_API_memmove: return (int64_t)ucrt_memcpy2(a1, a2, a3);
    case WIN32_API_memset: return (int64_t)ucrt_memset2(a1, (int)a2, a3);
    case WIN32_API_memcmp: return ucrt_memcmp2(a1, a2, a3);
    case WIN32_API_memchr: return (int64_t)ucrt_memchr(a1, (int)a2, a3);
    case WIN32_API_strchr: {
        uint64_t n = ucrt_strlen(a1);
        return (int64_t)ucrt_memchr(a1, (int)a2, n + 1);
    }
    case WIN32_API_strrchr: {
        uint64_t n = ucrt_strlen(a1);
        uint64_t r = 0;
        for (uint64_t i = 0; i <= n; i++) {
            char c = 0;
            u_read(a1 + i, &c, 1);
            if ((uint8_t)c == (uint8_t)a2) r = a1 + i;
        }
        return (int64_t)r;
    }
    case WIN32_API_strstr: {
        uint64_t n = ucrt_strlen(a1), m = ucrt_strlen(a2);
        if (m == 0) return (int64_t)a1;
        for (uint64_t i = 0; i + m <= n; i++) {
            uint64_t j = 0;
            for (; j < m; j++) {
                char ca = 0, cb = 0;
                u_read(a1 + i + j, &ca, 1);
                u_read(a2 + j, &cb, 1);
                if (ca != cb) break;
            }
            if (j == m) return (int64_t)(a1 + i);
        }
        return 0;
    }

    /* --- UCRT : conversion, locale, environnement -------------------- */
    case WIN32_API_atoi: {
        char s[64];
        if (u_cstr(a1, s, sizeof s) < 0) return 0;
        int v = 0, neg = 0, i = 0;
        while (s[i] == ' ' || s[i] == '\t') i++;
        if (s[i] == '-') { neg = 1; i++; }
        else if (s[i] == '+') i++;
        while (s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i] - '0'); i++; }
        return neg ? -v : v;
    }
    case WIN32_API__ultoa: {
        char tmp[32];
        int n = 0;
        uint32_t v = (uint32_t)a1;
        int radix = (int)a3;
        if (radix < 2 || radix > 36) radix = 10;
        if (v == 0) tmp[n++] = '0';
        while (v != 0) {
            uint32_t d = v % (uint32_t)radix;
            tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
            v /= (uint32_t)radix;
        }
        for (int i = 0; i < n; i++)
            u_write(a2 + (uint64_t)i, &tmp[n - 1 - i], 1);
        char z = 0;
        u_write(a2 + (uint64_t)n, &z, 1);
        return (int64_t)a2;
    }
    case WIN32_API_mbrtowc: {
        if (a2 == 0 || a3 == 0) return 0;
        uint8_t c = 0;
        u_read(a2, &c, 1);
        if (a1 != 0) { uint16_t w = c; u_write(a1, &w, 2); }
        return c ? 1 : 0;
    }
    case WIN32_API_wcrtomb: {
        if (a1 == 0) return 0;
        uint16_t w = 0;
        u_read(a2, &w, 2);
        uint8_t c = (uint8_t)(w & 0xFF);
        u_write(a1, &c, 1);
        return 1;
    }
    case WIN32_API_getenv: {
        char name[64];
        if (u_cstr(a1, name, sizeof name) < 0) return 0;
        if (lcase_eq(name, "TEMP") || lcase_eq(name, "TMP")) {
            static const char v[] = "C:\\tmp";
            uint64_t p = heap_alloc_user(sizeof v, 1);
            u_write(p, v, sizeof v);
            return (int64_t)p;
        }
        return 0;
    }
    case WIN32_API___p__environ:
    case WIN32_API___p__wenviron: {
        uint64_t env = heap_alloc_user(8, 1);
        uint64_t cell = heap_alloc_user(8, 1);
        u_write(cell, &env, 8);
        return (int64_t)cell;
    }
    case WIN32_API_setlocale: {
        static const char loc[] = "C";
        uint64_t p = heap_alloc_user(2, 1);
        u_write(p, loc, 2);
        return (int64_t)p;
    }
    case WIN32_API_localeconv: {
        uint64_t p = heap_alloc_user(128, 1);
        uint64_t dp = heap_alloc_user(2, 1);
        uint64_t z = heap_alloc_user(1, 1);
        char dot[2] = { '.', 0 };
        u_write(dp, dot, 2);
        u_write(p, &dp, 8);
        u_write(p + 8, &z, 8);
        return (int64_t)p;
    }
    case WIN32_API___setusermatherr:
        return 0;

    /* --- UCRT : fichiers ---------------------------------------------- */
    case WIN32_API__stat64: return ucrt_stat_path(a1, a2);
    case WIN32_API__wstat64:
    case WIN32_API__waccess: {
        char raw[128], path[128];
        if (u_wstr_ascii(a1, raw, sizeof raw) < 0) return -1;
        if (win32_normalize_path(raw, path, sizeof path) != 0) return -1;
        struct wc_stat ws;
        memset(&ws, 0, sizeof ws);
        if (vfs_stat(path, &ws) != 0) return -1;
        if (id == WIN32_API__wstat64)
            ucrt_fill_stat_ex(a2, (int64_t)ws.size, ws.type == WC_ENTRY_DIR, ws.mtime);
        return 0;
    }
    case WIN32_API__fstat64: {
        int fd = (int)ucrt_stream_fd(a1);
        if (fd < 0)
            return -1;
        int64_t sz = fd > 2 ? vfs_size(fd) : 0;
        ucrt_fill_stat(a2, sz);
        return 0;
    }
    case WIN32_API__fullpath: {
        char s[256];
        if (u_cstr(a2, s, sizeof s) < 0) s[0] = '\0';
        unsigned n = 0;
        for (; s[n] && n + 1 < (unsigned)a3; n++)
            u_write(a1 + n, &s[n], 1);
        char z = 0;
        u_write(a1 + n, &z, 1);
        return (int64_t)a1;
    }
    case WIN32_API__lock_file:
    case WIN32_API__unlock_file:
        return 0;

    /* --- UCRT : stdio ------------------------------------------------- */
    case WIN32_API___acrt_iob_func:
        return (int64_t)ucrt_iob((int)a1);
    case WIN32_API___p__commode:
    case WIN32_API___p__fmode: {
        static uint64_t cell;
        cell = heap_alloc_user(4, 1);
        return (int64_t)cell;
    }
    case WIN32_API___stdio_common_vfprintf:
        return ucrt_stdout_printf(a2, a3, arg_on_stack(f, 5));
    case WIN32_API___mingw_vfprintf:
        return ucrt_stdout_printf(a1, a2, a3);
    case WIN32_API___stdio_common_vfwprintf:
        return 0;
    case WIN32_API___stdio_common_vsprintf: {
        char fmt[512], out[2048];
        if (u_cstr(a4, fmt, sizeof fmt) < 0) return -1;
        int n = ucrt_vformat(out, sizeof out, fmt, arg_on_stack(f, 6));
        uint64_t cap = a3;
        if (cap > 0) {
            uint64_t lim = (uint64_t)n < cap - 1 ? (uint64_t)n : cap - 1;
            u_write(a2, out, lim);
            char z = 0;
            u_write(a2 + lim, &z, 1);
        }
        return n;
    }
    case WIN32_API_fwrite: {
        uint64_t total = a2 * a3;
        int fd = (int)ucrt_stream_fd(a4);
        if (fd < 0 || a2 == 0) return 0;
        if (total > 0x7FFFFFFFULL) total = 0x7FFFFFFFULL;
        uint64_t done = 0;
        while (done < total) {
            uint64_t chunk = total - done;
            if (chunk > 32768) chunk = 32768;
            int64_t w = ucrt_fd_write(fd, a1 + done, chunk);
            if (w <= 0) {
                ucrt_stream_flag(a4, 8, 1);
                break;
            }
            done += (uint64_t)w;
        }
        return (int64_t)(done / a2);
    }
    case WIN32_API_fputs: {
        int fd = (int)ucrt_stream_fd(a2);
        if (fd < 0) return -1;
        for (uint64_t i = 0; i < 65536; i++) {
            char c = 0;
            if (!u_read(a1 + i, &c, 1)) return -1;
            if (c == '\0') return 0;
            if (ucrt_fd_write_k(fd, &c, 1) <= 0) return -1;
        }
        return 0;
    }
    case WIN32_API_ungetc: {
        int fd = (int)ucrt_stream_fd(a2);
        if (fd < 3) return -1;
        if (vfs_seek(fd, -1, 1) < 0) return -1;
        ucrt_stream_flag(a2, 4, 0);
        return (int64_t)(uint8_t)a1;
    }
    case WIN32_API_fputc:
    case WIN32_API_putc: {
        int fd = (int)ucrt_stream_fd(a2);
        if (fd < 0) return -1;
        char c = (char)a1;
        if (ucrt_fd_write_k(fd, &c, 1) <= 0)
            return -1;
        return (int64_t)(uint8_t)a1;
    }
    case WIN32_API_fgets: {
        if (a1 == 0 || a2 <= 0)
            return 0;
        int fd = (int)ucrt_stream_fd(a3);
        if (fd < 0)
            return 0;
        uint64_t i = 0;
        int got_any = 0;
        while (i + 1 < a2) {
            char c = 0;
            int64_t r = ucrt_fd_read_k(fd, &c, 1);
            if (r < 0) {
                ucrt_stream_flag(a3, 8, 1);
                break;
            }
            if (r == 0) {
                ucrt_stream_flag(a3, 4, 1);
                break;
            }
            got_any = 1;
            if (!u_write(a1 + i, &c, 1))
                return 0;
            i++;
            if (c == '\n')
                break;
        }
        if (!got_any)
            return 0;
        char z = 0;
        if (!u_write(a1 + i, &z, 1))
            return 0;
        return (int64_t)a1;
    }
    case WIN32_API_fread: {
        if (a1 == 0 || a2 == 0 || a3 == 0)
            return 0;
        int fd = (int)ucrt_stream_fd(a4);
        if (fd < 0)
            return 0;
        uint64_t total = a2 * a3;
        uint64_t done = 0;
        while (done < total) {
            uint64_t chunk = total - done;
            if (chunk > 32768) chunk = 32768;
            int64_t r = ucrt_fd_read(fd, a1 + done, chunk);
            if (r < 0) {
                ucrt_stream_flag(a4, 8, 1);
                break;
            }
            if (r == 0) {
                ucrt_stream_flag(a4, 4, 1);
                break;
            }
            done += (uint64_t)r;
        }
        return (int64_t)(done / a2);
    }
    case WIN32_API_getc:
    case WIN32_API_fgetc: {
        int fd = (int)ucrt_stream_fd(a1);
        if (fd < 0)
            return -1;
        uint8_t c = 0;
        int64_t r = ucrt_fd_read_k(fd, &c, 1);
        if (r < 0) {
            ucrt_stream_flag(a1, 8, 1);
            return -1;
        }
        if (r == 0) {
            ucrt_stream_flag(a1, 4, 1);
            return -1;
        }
        return (int64_t)c;
    }
    case WIN32_API_fflush:
        return 0;
    case WIN32_API_fclose: {
        if (a1 == 0)
            return -1;
        int fd = (int)ucrt_stream_fd(a1);
        int owned = ucrt_stream_get(a1, 12);
        if (owned && fd >= WIN32_PIPE_FD_BASE)
            win32_pipe_fd_close(fd);
        else if (fd > 2 && owned)
            vfs_close(fd);
        int32_t dead = -1;
        u_write(a1, &dead, 4);
        return 0;
    }
    case WIN32_API_feof:
        return ucrt_stream_get(a1, 4) ? 1 : 0;
    case WIN32_API_ferror:
        return ucrt_stream_get(a1, 8) ? 1 : 0;
    case WIN32_API_clearerr:
        ucrt_stream_flag(a1, 4, 0);
        ucrt_stream_flag(a1, 8, 0);
        return 0;
    case WIN32_API__write:
        return ucrt_fd_write((int)a1, a2, a3);
    case WIN32_API__read:
        return ucrt_fd_read((int)a1, a2, a3);
    case WIN32_API__fseeki64: {
        int fd = (int)ucrt_stream_fd(a1);
        if (fd < 3) return -1;
        int64_t r = vfs_seek(fd, (int64_t)a2, (int)a3);
        return r < 0 ? -1 : 0;
    }
    case WIN32_API__ftelli64: {
        int fd = (int)ucrt_stream_fd(a1);
        if (fd < 3) return -1;
        return vfs_seek(fd, 0, 1);
    }
    case WIN32_API__chsize_s: {
        int fd = (int)(int32_t)a1;
        if (fd < 3) return 9;
        int64_t r = vfs_ftruncate(fd, a2);
        return r < 0 ? -1 : 0;
    }
    case WIN32_API__lseeki64: {
        int fd = (int)a1;
        if (fd < 3)
            return -1;
        int64_t r = vfs_seek(fd, (int64_t)a2, (int)a3);
        return r < 0 ? -1 : r;
    }
    case WIN32_API__close: {
        int fd = (int)a1;
        if (fd < 3)
            return -1;
        if (fd >= WIN32_PIPE_FD_BASE)
            return win32_pipe_fd_close(fd) == 0 ? 0 : -1;
        return vfs_close(fd) == 0 ? 0 : -1;
    }
    case WIN32_API__fileno:
    case WIN32_API_fileno:
        return (int64_t)ucrt_stream_fd(a1);
    case WIN32_API__get_osfhandle: {
        if (a1 == 0) return (int64_t)STD_INPUT_HANDLE;
        if (a1 == 1) return (int64_t)STD_OUTPUT_HANDLE;
        if (a1 == 2) return (int64_t)STD_ERROR_HANDLE;
        uint64_t idx = a1 - 0x100;
        if (a1 >= 0x100 && idx < WIN32_MAX_FILE_HANDLES && st.files[idx].used &&
            st.files[idx].fd == (int)a1)
            return (int64_t)a1;
        /* Map a bare VFS descriptor into a Win32 file handle slot. */
        for (unsigned i = 0; i < WIN32_MAX_FILE_HANDLES; i++) {
            if (!st.files[i].used) {
                st.files[i].used = 1;
                st.files[i].fd = (int)a1;
                return (int64_t)(0x100 + i);
            }
        }
        return -1;
    }
    case WIN32_API__isatty:
        return 0;   /* la console WindClone ne traite pas les codes ANSI */
    case WIN32_API__open: {
        char raw[160];
        if (u_cstr(a1, raw, sizeof raw) < 0)
            return -1;
        char path[160];
        if (win32_normalize_path(raw, path, sizeof path) != 0)
            return -1;
        uint32_t of = (uint32_t)a2;
        uint32_t flags;
        uint32_t acc = of & 3;
        flags = acc == 1 ? WC_O_WRONLY : (acc == 2 ? WC_O_RDWR : WC_O_RDONLY);
        if (of & 0x100) flags |= WC_O_CREAT;
        if (of & 0x200) flags |= WC_O_TRUNC;
        if (of & 0x400) flags |= WC_O_EXCL;
        if (of & 0x8)   flags |= WC_O_APPEND;
        int64_t fd = vfs_open_flags(path, flags);
        return fd < 0 ? -1 : fd;
    }
    case WIN32_API__setmode:
    case WIN32_API_setmode:
        return 0;
    case WIN32_API__wfopen: {
        char raw[160], mode[16];
        if (u_wcstr(a1, raw, sizeof raw) < 0 ||
            u_wcstr(a2, mode, sizeof mode) < 0)
            return 0;
        return ucrt_fopen_common(raw, mode);
    }
    case WIN32_API_fopen: {
        char raw[160], mode[16];
        if (u_cstr(a1, raw, sizeof raw) < 0 ||
            u_cstr(a2, mode, sizeof mode) < 0)
            return 0;
        return ucrt_fopen_common(raw, mode);
    }
    case WIN32_API__fdopen:
    case WIN32_API_fdopen: {
        if (a1 > 0x7FFFFFFFULL)
            return 0;
        int fd = (int)a1;
        /* fdopen(fileno(stdout), "wb") must keep writing to the console. */
        if (fd >= 0 && fd <= 2 && ucrt_iob_handles[fd] != 0)
            return (int64_t)ucrt_iob_handles[fd];
        return (int64_t)ucrt_stream_new(fd, 0);
    }
    case WIN32_API_unlink:
    case WIN32_API_remove: {
        char raw[160], path[160];
        if (u_cstr(a1, raw, sizeof raw) < 0)
            return -1;
        if (win32_normalize_path(raw, path, sizeof path) != 0)
            return -1;
        return vfs_remove(path) == 0 ? 0 : -1;
    }
    case WIN32_API_mbrlen: {
        if (a1 == 0 || a2 == 0) return 0;
        uint8_t b = 0;
        u_read(a1, &b, 1);
        if (b == 0) return 0;
        return b < 0x80 ? 1 : -1;   /* ASCII only: no multibyte locale */
    }
    case WIN32_API_mbsrtowcs: {
        uint64_t src = 0;
        if (a2 == 0 || !u_read(a2, &src, 8) || src == 0) return -1;
        uint64_t n = 0;
        for (;;) {
            char c = 0;
            if (!u_read(src + n, &c, 1)) return -1;
            if (c == '\0') {
                if (a1 != 0 && n < a3) { uint16_t z = 0; u_write(a1 + n * 2, &z, 2); }
                if (a1 != 0) { uint64_t z = 0; u_write(a2, &z, 8); }
                return (int64_t)n;
            }
            if (a1 != 0) {
                if (n >= a3) { uint64_t end = src + n; u_write(a2, &end, 8); return (int64_t)n; }
                uint16_t w = (uint16_t)(uint8_t)c;
                u_write(a1 + n * 2, &w, 2);
            }
            n++;
        }
    }

    /* --- UCRT : runtime ----------------------------------------------- */
    case WIN32_API___p___argc:
        ucrt_build_args();
        return (int64_t)ucrt_argc_ptr;
    case WIN32_API___p___argv:
        ucrt_build_args();
        return (int64_t)ucrt_argv_ptr;
    case WIN32_API___p___wargv:
        ucrt_build_args();
        return (int64_t)ucrt_wargv_ptr;
    case WIN32_API__configure_narrow_argv:
    case WIN32_API__configure_wide_argv:
    case WIN32_API__initialize_narrow_environment:
    case WIN32_API__initialize_wide_environment:
    case WIN32_API__set_app_type:
    case WIN32_API__cexit:
    case WIN32_API__set_invalid_parameter_handler:
        return 0;
    case WIN32_API__initterm: {
        uint64_t p = a1, fn = 0;
        while (p + 8 <= a2) {
            if (!u_read(p, &fn, 8)) break;
            if (fn != 0)
                break;
            p += 8;
        }
        if (p + 8 > a2)
            return 0;
        st.init_cur = p + 8;
        st.init_end = a2;
        if (prepare_upcall(f, fn, 0, 0, 0, 0, CB_INITTERM)) {
            *upcalled = 1;
            return 0;
        }
        return 0;
    }
    case WIN32_API__crt_atexit:
    case WIN32_API__crt_at_quick_exit:
        return 0;
    case WIN32_API__errno: {
        if (ucrt_errno_cell == 0)
            ucrt_errno_cell = heap_alloc_user(4, 1);
        return (int64_t)ucrt_errno_cell;
    }
    case WIN32_API_exit:
    case WIN32_API__exit:
        ucrt_exit_logged((int)(uint32_t)a1);
        return 0;
    case WIN32_API_abort:
        serial_write("ucrt: abort\n");
        ucrt_exit_logged(3);
        return 0;
    case WIN32_API__wassert:
        serial_write("ucrt: _wassert\n");
        return 0;
    case WIN32_API_perror: {
        char s[128];
        if (a1 != 0 && u_cstr(a1, s, sizeof s) >= 0) {
            serial_write("ucrt: perror ");
            serial_write(s);
            serial_write("\n");
        }
        return 0;
    }
    case WIN32_API_raise:
        return 0;
    case WIN32_API_signal:
        return 0;
    case WIN32_API_strerror: {
        if (ucrt_strerror_buf == 0) {
            ucrt_strerror_buf = heap_alloc_user(16, 1);
            const char msg[] = "error";
            for (unsigned i = 0; i < 6; i++)
                u_write(ucrt_strerror_buf + i, &msg[i], 1);
        }
        return (int64_t)ucrt_strerror_buf;
    }
    case WIN32_API___C_specific_handler:
        return 0;
    case WIN32_API___intrinsic_setjmpex:
        return 0;
    case WIN32_API_longjmp:
        serial_write("ucrt: longjmp\n");
        ucrt_exit_logged(3);
        return 0;
    case WIN32_API__beginthreadex: {
        uint64_t tidptr = arg_on_stack(f, 6);
        uint64_t h = wt_create_thread(a3, a4, tidptr);
        return (int64_t)h;
    }
    case WIN32_API__endthreadex:
        serial_write("ucrt: _endthreadex code ");
        serial_write_signed((int)(uint32_t)a1);
        serial_write("\n");
        wt_exit_current(f, (int)(uint32_t)a1, upcalled);
        return 0;

    /* --- UCRT : temps -------------------------------------------------- */
    case WIN32_API__time64: {
        int64_t t = 1767225600 + (int64_t)(timer_ticks() / 100);
        if (a1 != 0) u_write(a1, &t, 8);
        return (int64_t)t;
    }
    case WIN32_API__gmtime64:
    case WIN32_API__localtime64: {
        int64_t t = 0;
        if (a1 != 0) u_read(a1, &t, 8);
        struct ucrt_tm tm;
        ucrt_gmtime_core(t, &tm);
        return (int64_t)ucrt_make_tm(&tm);
    }
    case WIN32_API__localtime64_s: {
        int64_t t = 0;
        if (a2 != 0) u_read(a2, &t, 8);
        struct ucrt_tm tm;
        ucrt_gmtime_core(t, &tm);
        if (a1 != 0) u_write(a1, &tm, sizeof tm);
        return 0;
    }
    case WIN32_API__mkgmtime64: {
        struct ucrt_tm tm;
        if (!u_read(a1, &tm, sizeof tm)) return -1;
        int64_t y = tm.year + 1900;
        int64_t days = 0;
        for (int64_t yy = 1970; yy < y; yy++) {
            int leap = (yy % 4 == 0 && (yy % 100 != 0 || yy % 400 == 0));
            days += leap ? 366 : 365;
        }
        static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
        for (int m = 0; m < tm.mon && m < 12; m++)
            days += mdays[m] + (m == 1 && leap ? 1 : 0);
        days += tm.mday - 1;
        return days * 86400 + (int64_t)tm.hour * 3600 + (int64_t)tm.min * 60 + tm.sec;
    }
    case WIN32_API__tzset:
        return 0;
    case WIN32_API___daylight:
    case WIN32_API___timezone: {
        static uint64_t cell;
        cell = heap_alloc_user(4, 1);
        return (int64_t)cell;
    }
    case WIN32_API___tzname: {
        uint64_t p = heap_alloc_user(16, 1);
        return (int64_t)p;
    }
    case WIN32_API_strftime: {
        char fmt[128];
        if (u_cstr(a3, fmt, sizeof fmt) < 0) return 0;
        struct ucrt_tm tm;
        if (!u_read(a4, &tm, sizeof tm)) return 0;
        char out[256];
        unsigned n = 0;
        for (unsigned i = 0; fmt[i] && n + 8 < sizeof out; i++) {
            if (fmt[i] != '%' || fmt[i + 1] == 0) { out[n++] = fmt[i]; continue; }
            char c = fmt[++i];
            char tmp[16];
            int tl = 0;
            if (c == 'Y') {
                int y = tm.year + 1900;
                char b[8];
                int bl = 0;
                if (y == 0) b[bl++] = '0';
                while (y > 0) { b[bl++] = (char)('0' + y % 10); y /= 10; }
                for (int k = 0; k < bl; k++) tmp[tl++] = b[bl - 1 - k];
            } else if (c == 'm') {
                tmp[tl++] = (char)('0' + (tm.mon + 1) / 10);
                tmp[tl++] = (char)('0' + (tm.mon + 1) % 10);
            } else if (c == 'd') {
                tmp[tl++] = (char)('0' + tm.mday / 10);
                tmp[tl++] = (char)('0' + tm.mday % 10);
            } else if (c == 'H') {
                tmp[tl++] = (char)('0' + tm.hour / 10);
                tmp[tl++] = (char)('0' + tm.hour % 10);
            } else if (c == 'M') {
                tmp[tl++] = (char)('0' + tm.min / 10);
                tmp[tl++] = (char)('0' + tm.min % 10);
            } else if (c == 'S') {
                tmp[tl++] = (char)('0' + tm.sec / 10);
                tmp[tl++] = (char)('0' + tm.sec % 10);
            } else if (c == '%') {
                tmp[tl++] = '%';
            } else {
                tmp[tl++] = c;
            }
            for (int k = 0; k < tl && n + 1 < sizeof out; k++) out[n++] = tmp[k];
        }
        if (a2 < n + 1) return 0;
        for (unsigned i = 0; i <= n; i++) {
            char c = i < n ? out[i] : 0;
            u_write(a1 + i, &c, 1);
        }
        return (int64_t)n;
    }

    /* --- UCRT : maths (frexp/modf), alea, tri ------------------------- */
    case WIN32_API_frexp: {
        int32_t e32 = 0;
        uint64_t r = win32_math_frexp(a1, &e32);
        if (a2 != 0) u_write(a2, &e32, 4);
        return (int64_t)r;
    }
    case WIN32_API_modf: {
        uint64_t ip = 0;
        uint64_t r = win32_math_modf(a1, &ip);
        if (a2 != 0) u_write(a2, &ip, 8);
        return (int64_t)r;
    }
    case WIN32_API_rand: {
        uint64_t x = (uint64_t)timer_ticks() * 1664525ULL + 1013904223ULL;
        return (int64_t)((x >> 16) & 0x7FFF);
    }
    case WIN32_API_rand_s: {
        if (a1 != 0) {
            uint32_t v = (uint32_t)(timer_ticks() * 2654435761u) ^ 0xA5A5A5A5u;
            u_write(a1, &v, 4);
        }
        return 0;
    }
    case WIN32_API_qsort:
        return win32_qsort_call(f, a1, a2, a3, a4, upcalled);

    default:
        break;
    }
    serial_write("win32: unknown ucrt api ");
    serial_write_dec(id);
    serial_write("\n");
    return 0;
}

