/* WindClone — tiny shared library loaded by the kernel at startup.
 * Compiled -fPIC; exports data, PLT functions and a global-dynamic TLS value.
 * SPDX-License-Identifier: MIT */
int libwc_data = 40;
__thread int libwc_tls = 3;

int libwc_add(int a, int b)
{
    return a + b;
}

int libwc_tls_get(void)
{
    return libwc_tls;
}

int libwc_tls_set(int v)
{
    libwc_tls = v;
    return libwc_tls;
}
