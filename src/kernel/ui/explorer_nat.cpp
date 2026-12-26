/* WindClone — C++ side of the Explorer natural-order component.
 *
 * Compiled freestanding into the kernel (no libstdc++, no exceptions, no
 * RTTI). explorer.c calls ex_natcmp_c() for folder trees, name/type/date sort
 * modes and insertion sort; the boot self-test checks the ordering contract.
 *
 * SPDX-License-Identifier: MIT
 */
#include "explorer_nat.hpp"
#include "explorer_nat.h"

extern "C" void serial_write(const char *s);
extern "C" void panic(const char *reason) __attribute__((noreturn));

extern "C" int ex_natcmp_c(const char *a, const char *b)
{
    return wcex::natcmp(a, b);
}

static void ncheck(const char *name, const char *a, const char *b, int sign)
{
    const int got = wcex::natcmp(a, b);
    const int want = sign < 0 ? -1 : (sign > 0 ? 1 : 0);
    if ((got < 0 ? -1 : (got > 0 ? 1 : 0)) != want) {
        serial_write("cxx: explorer_nat selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("cxx: explorer_nat selftest failed");
    }
}

extern "C" void explorer_nat_selftest(void)
{
    serial_write("cxx: explorer natural-order selftest (C++ template, RAII-free core)\n");
    ncheck("f2<f10", "f2", "f10", -1);
    ncheck("f10>f2", "f10", "f2", 1);
    ncheck("case", "ReadMe.txt", "readme.txt", -1);
    ncheck("digits", "a2b", "a10b", -1);
    ncheck("leading zero", "f02", "f2", -1);
    ncheck("raw tie", "alpha", "alpha", 0);
    ncheck("tail", "file", "file2", -1);
    ncheck("extension", "a.txt", "a2.txt", -1);
    serial_write("cxx: natural f2<f10, leading zeros, case folding and raw ties ok\n");
    serial_write("step: cxx explorer ok (C++ natural sort shared with Explorer)\n");
}
