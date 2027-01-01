/* WindClone console startup and shims for c4 (MIT).
 * c4.c is the unmodified GPL-2.0 "C in four functions" by Robert Swierczek.
 * The C library helpers c4 calls but WIN32.DLL does not export under those
 * names (open, read, close) are forwarded to the UCRT _open/_read/_close,
 * and mainCRTStartup passes the real argc/argv then calls ExitProcess. */
typedef int (*wc_main_fn)(int, char **);
extern int main(int argc, char **argv);
extern int *__p___argc(void);
extern char ***__p___argv(void);
extern void ExitProcess(unsigned int code);
extern int __cdecl _open(const char *path, int flags, ...);
extern int __cdecl _read(int fd, void *buf, unsigned int count);
extern int __cdecl _close(int fd);

void __main(void) {}

__attribute__((naked)) void ___chkstk_ms(void)
{
    __asm__ volatile("ret");
}

int open(const char *path, int flags, ...)
{
    return _open(path, flags);
}

int read(int fd, void *buf, unsigned int count)
{
    return _read(fd, buf, count);
}

int close(int fd)
{
    return _close(fd);
}

void mainCRTStartup(void)
{
    int argc = 0;
    char **argv = 0;
    int *ac = __p___argc();
    char ***av = __p___argv();
    if (ac != 0) argc = *ac;
    if (av != 0) argv = *av;
    int rc = main(argc, argv);
    ExitProcess((unsigned int)rc);
}
