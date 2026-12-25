/* WindClone — C ABI to the C++ Explorer search/filter engine. */
#ifndef WINDCLONE_EXPLORER_FILTER_H
#define WINDCLONE_EXPLORER_FILTER_H

#ifdef __cplusplus
extern "C" {
#endif

/* 1 when the row passes the query/type/date/size filters. */
int ex_filter_match(const char *name, const char *full, int is_dir,
                    unsigned long long mtime, unsigned int size,
                    const char *query, int ftype, int fdate, int fsize,
                    unsigned long long now);

/* Boot self-test: prints markers and panics on a mismatch. */
void explorer_filter_selftest(void);

#ifdef __cplusplus
}
#endif

#endif
