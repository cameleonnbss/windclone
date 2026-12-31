/* WindClone — lot 10 (0.1.801) child program started by CreateProcess.
 *
 * Prints its command line (so the parent can prove the arguments and the
 * quoting arrived) and exits with the number given after --code (default 7),
 * which the parent reads back with GetExitCodeProcess.
 *
 * SPDX-License-Identifier: MIT
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE hout;
static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}
static void say(const char *s)
{
    DWORD w = 0;
    WriteFile(hout, s, slen(s), &w, 0);
}
static void say_num(int v)
{
    char b[16];
    int n = 0;
    if (v < 0) {
        say("-");
        v = -v;
    }
    if (v == 0)
        b[n++] = '0';
    else {
        char t[16];
        int k = 0;
        while (v > 0) {
            t[k++] = (char)('0' + v % 10);
            v /= 10;
        }
        while (k > 0)
            b[n++] = t[--k];
    }
    b[n] = '\0';
    say(b);
}

void mainCRTStartup(void)
{
    hout = GetStdHandle(STD_OUTPUT_HANDLE);
    const char *cmd = GetCommandLineA();
    say("pe-child: running cmd=");
    say(cmd ? cmd : "(null)");
    say("\n");
    int code = 7;
    if (cmd != 0) {
        for (const char *p = cmd; *p; p++) {
            if (p[0] == '-' && p[1] == '-' && p[2] == 'c' && p[3] == 'o' &&
                p[4] == 'd' && p[5] == 'e' && p[6] == ' ') {
                const char *q = p + 7;
                while (*q == ' ')
                    q++;
                int v = 0, any = 0;
                while (*q >= '0' && *q <= '9') {
                    v = v * 10 + (*q - '0');
                    q++;
                    any = 1;
                }
                if (any)
                    code = v;
                break;
            }
        }
    }
    say("pe-child: exit code ");
    say_num(code);
    say("\n");
    ExitProcess((UINT)code);
}
