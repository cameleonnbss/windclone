/* WindClone libc shim: everything in wc_libc.h */
#include "wc_libc.h"
int *__errno_location(void);
#define errno (*__errno_location())
#define EISDIR 21
#define ENOENT 2
#define EACCES 13
#define EINVAL 22
