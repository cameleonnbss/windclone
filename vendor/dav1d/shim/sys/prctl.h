#ifndef WC_DAV1D_PRCTL_H
#define WC_DAV1D_PRCTL_H
#define PR_SET_NAME 15
static inline int prctl(int op, const char *name) { (void)op; (void)name; return 0; }
#endif
