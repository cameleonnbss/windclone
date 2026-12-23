/* WindClone — Export PDF (texte du Bloc-notes et image Paint). */
#ifndef PDFOUT_H
#define PDFOUT_H

int pdfout_write_text(const char *path, const char *name, const char *date,
                      const char *text, int len,
                      int *bytes_out, int *pages_out, int *lines_out);
int pdfout_write_image(const char *path, const char *name, const char *date,
                       const uint32_t *pixels, int stride, int w, int h,
                       int *bytes_out);

#endif
