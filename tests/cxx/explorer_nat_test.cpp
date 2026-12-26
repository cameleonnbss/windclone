/* Host test for the C++ Explorer natural-order component
 * (src/kernel/include/explorer_nat.hpp).
 *
 * The same header is compiled freestanding into the kernel by
 * src/kernel/ui/explorer_nat.cpp and exercised by the boot self-test in QEMU.
 *
 * SPDX-License-Identifier: MIT
 */
#include <cstdio>
#include <cstring>

#include "../../src/kernel/include/explorer_nat.hpp"

static int failures;

static void expect(const char *name, const char *a, const char *b, int sign)
{
    const int got = wcex::natcmp(a, b);
    const int norm = got < 0 ? -1 : (got > 0 ? 1 : 0);
    if (norm != sign) {
        std::printf("FAIL %-22s %s vs %s -> %d want %d\n", name, a, b, got, sign);
        failures++;
    } else {
        std::printf("ok   %-22s %s vs %s -> %d\n", name, a, b, sign);
    }
}

int main()
{
    expect("f2 before f10", "f2", "f10", -1);
    expect("f10 after f2", "f10", "f2", 1);
    expect("case-insensitive", "ReadMe.txt", "readme.txt", -1);
    expect("digits mid-name", "a2b", "a10b", -1);
    expect("leading zeros", "f02", "f2", -1);
    expect("equal", "alpha", "alpha", 0);
    expect("prefix shorter", "file", "file2", -1);
    expect("extension numeric", "a.txt", "a2.txt", -1);
    expect("digits big", "x999999999", "x1000000000", -1);
    expect("zero vs zero", "0", "00", -1);
    expect("empty prefix", "", "a", -1);
    expect("natural chain", "img12", "img2", 1);
    expect("case tie raw", "Abc", "abc", -1);

    /* NaturalOrder is usable as a comparator object (e.g. sort predicates). */
    wcex::NaturalOrder less;
    if (!less("f2", "f10") || less("f10", "f2")) {
        std::printf("FAIL NaturalOrder functor\n");
        failures++;
    }

    if (failures != 0) {
        std::printf("CXX EXPLORER NAT TEST FAILED (%d)\n", failures);
        return 1;
    }
    std::printf("CXX EXPLORER NAT TEST OK\n");
    return 0;
}
