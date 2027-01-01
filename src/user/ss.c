/* WindClone — /bin/ss : sockets en ecoute et connexions etablies (0.1.909). */
#include "utools.h"
#include "netshow.h"
void _start(int argc, char **argv) { wc_exit(ns_run(argc, argv, 0)); }
