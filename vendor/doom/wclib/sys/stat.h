#include "../wc_libc.h"
typedef unsigned int mode_t;
struct stat { int st_mode; long st_size; };
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_ISDIR(m) (((m) & 0170000) == S_IFDIR)
#define S_ISREG(m) (((m) & 0170000) == S_IFREG)
#define S_IRWXU 0700
