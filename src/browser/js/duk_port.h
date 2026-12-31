/* WindClone — Duktape port hooks shared by browser_js.c. */
#ifndef WINDCLONE_DUK_PORT_H
#define WINDCLONE_DUK_PORT_H

void *duk_port_alloc(void *udata, unsigned long size);
void *duk_port_realloc(void *udata, void *ptr, unsigned long size);
void  duk_port_free(void *udata, void *ptr);
/* Unmap the whole Duktape heap once no live timer/animation needs it. */
void  duk_port_release(void);
/* Duktape internal fatal errors: logged, counted, never kill the process. */
unsigned long wc_port_fatal_count(void);
void wc_port_reset_fatal(void);

#endif
