/* WindClone — helpers shared by the print previews (WordPad and PDF).
 * Builds a stable path under /Impression from the document name and the
 * current date/time, creates the folder and writes the printable body. */
#ifndef WINDCLONE_PRINTPREVIEW_H
#define WINDCLONE_PRINTPREVIEW_H

/* Write body[0..len) to /Impression/<stem>-<YYYYMMDD-HHMM>.txt.
 * kind is kept for future prefixes; base is a file name or path.
 * Returns 0 and fills out_path / out_bytes on success, -1 on failure. */
int printpreview_emit(const char *kind, const char *base,
                      const char *body, int len,
                      char *out_path, int path_cap, int *out_bytes);

#endif
