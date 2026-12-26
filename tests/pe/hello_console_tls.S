/* WindClone — TLS template, index and callback list for hello_console.exe.
 *
 * A real Windows PE TLS layout, produced by mingw-w64's linker because the
 * object defines the .tls section and the `_tls_used` directory the PE format
 * names. The loader copies .tls into a fresh user page, writes 0 into
 * _tls_index, points the TEB's ThreadLocalStoragePointer at a pointer array
 * and calls the callback before the entry point.
 *
 * SPDX-License-Identifier: MIT
 */
.att_syntax

.section .tls
.globl _tls_start
_tls_start:
    .ascii "WCTLS"
.globl _tls_end
_tls_end:

.section .rdata
.globl _tls_used
_tls_used:
    .quad _tls_start
    .quad _tls_end
    .quad _tls_index
    .quad _tls_callbacks
    .long 0
    .long 0

.data
.globl _tls_index
_tls_index:
    .long 0

.globl _tls_callbacks
_tls_callbacks:
    .quad tls_cb
    .quad 0
