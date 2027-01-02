/* Host test for the C++ Explorer search/filter component
 * (src/kernel/include/explorer_filter.hpp).
 *
 * The same header is compiled freestanding into the kernel by
 * src/kernel/ui/explorer_filter.cpp and exercised by the boot self-test in QEMU.
 *
 * SPDX-License-Identifier: MIT
 */
#include <cstdio>
#include <cstring>

#include "../../src/kernel/include/explorer_filter.hpp"

using wcex::ExplorerFilter;
using wcex::FilterSpec;
using wcex::query_matches;

static int failures;

static void check(const char *name, int got, int want)
{
    if ((got != 0) != (want != 0)) {
        std::printf("FAIL %-22s got %d want %d\n", name, got, want);
        failures++;
    } else {
        std::printf("ok   %-22s %d\n", name, got);
    }
}

int main()
{
    const unsigned long long now = 20812ULL * 86400ULL + 3600ULL;
    const unsigned long long today = now - 120ULL;
    const unsigned long long old8 = now - 8ULL * 86400ULL;
    const unsigned long long old40 = now - 40ULL * 86400ULL;

    check("substring case", query_matches("Aube.png", "aube"), 1);
    check("substring miss", query_matches("Aube.png", "mer"), 0);
    check("empty query", query_matches("readme.txt", ""), 1);
    check("wildcard ext", query_matches("notes.txt", "*.txt"), 1);
    check("wildcard miss", query_matches("notes.md", "*.txt"), 0);
    check("wildcard ?", query_matches("aube.png", "?ube.*"), 1);
    check("wildcard mid", query_matches("windclone-notes.txt", "wind*notes*"), 1);
    check("tokens AND", query_matches("aube.png", "aube png"), 1);
    check("tokens AND miss", query_matches("aube.png", "aube zip"), 0);
    check("exclude -", query_matches("notes.txt", "*.txt -readme"), 1);
    check("exclude hit", query_matches("readme.txt", "*.txt -readme"), 0);
    check("exclude !", query_matches("readme.txt", "!readme"), 0);
    check("null query", query_matches("x", 0), 1);
    check("whitespace query", query_matches("x", "   "), 1);
    check("star only", query_matches("anything", "*"), 1);

    FilterSpec spec = { "", 0, 0, 0, now };
    check("all pass", ExplorerFilter::matches("a.png", "docs/a.png", false,
                                              today, 500, spec), 1);
    spec.ftype = 1;
    check("type txt", ExplorerFilter::matches("a.TXT", "a.TXT", false,
                                              today, 1, spec), 1);
    check("type txt miss", ExplorerFilter::matches("a.md", "a.md", false,
                                                   today, 1, spec), 0);
    check("type txt dir", ExplorerFilter::matches("d.txt", "d.txt", true,
                                                  today, 0, spec), 0);
    spec.ftype = 2;
    check("type png", ExplorerFilter::matches("a.PNG", "a.PNG", false,
                                              today, 1, spec), 1);
    check("type png jpg miss", ExplorerFilter::matches("a.jpg", "a.jpg", false,
                                                       today, 1, spec), 0);
    spec.ftype = 3;
    check("type jpg", ExplorerFilter::matches("a.JPG", "a.JPG", false,
                                              today, 1, spec), 1);
    check("type jpg png miss", ExplorerFilter::matches("a.png", "a.png", false,
                                                       today, 1, spec), 0);
    spec.ftype = 4;
    check("type bmp", ExplorerFilter::matches("a.BMP", "a.BMP", false,
                                              today, 1, spec), 1);
    check("type bmp miss", ExplorerFilter::matches("a.gif", "a.gif", false,
                                                   today, 1, spec), 0);
    spec.ftype = 5;
    check("type exe", ExplorerFilter::matches("a.EXE", "a.EXE", false,
                                              today, 1, spec), 1);
    check("type exe bat miss", ExplorerFilter::matches("a.bat", "a.bat", false,
                                                       today, 1, spec), 0);
    spec.ftype = 6;
    check("type dirs", ExplorerFilter::matches("docs", "docs", true,
                                               today, 0, spec), 1);
    check("type dirs file", ExplorerFilter::matches("a.txt", "a.txt", false,
                                                    today, 0, spec), 0);

    spec.ftype = 0;
    spec.fdate = 1;
    check("date today", ExplorerFilter::matches("a", "a", false, today, 1, spec), 1);
    check("date yesterday", ExplorerFilter::matches("a", "a", false,
                                                    now - 2ULL * 86400ULL, 1, spec), 0);
    check("date unknown", ExplorerFilter::matches("a", "a", false, 0, 1, spec), 0);
    spec.fdate = 2;
    check("date 7d in", ExplorerFilter::matches("a", "a", false, today, 1, spec), 1);
    check("date 7d out", ExplorerFilter::matches("a", "a", false, old8, 1, spec), 0);
    spec.fdate = 3;
    check("date 30d in", ExplorerFilter::matches("a", "a", false, old8, 1, spec), 1);
    check("date 30d out", ExplorerFilter::matches("a", "a", false, old40, 1, spec), 0);

    spec.fdate = 0;
    spec.fsize = 1;
    check("size small", ExplorerFilter::matches("a", "a", false, today, 512, spec), 1);
    check("size small out", ExplorerFilter::matches("a", "a", false, today, 1024, spec), 0);
    spec.fsize = 2;
    check("size medium", ExplorerFilter::matches("a", "a", false, today, 4096, spec), 1);
    check("size medium out", ExplorerFilter::matches("a", "a", false, today, 10240 + 1, spec), 0);
    spec.fsize = 3;
    check("size large", ExplorerFilter::matches("a", "a", false, today, 20000, spec), 1);

    spec.query = "aube *.png";
    spec.fsize = 0;
    check("combined pass", ExplorerFilter::matches("aube.png", "docs/aube.png",
                                                   false, today, 20000, spec), 1);
    check("combined miss", ExplorerFilter::matches("aube.txt", "docs/aube.txt",
                                                   false, today, 20000, spec), 0);

    if (failures != 0) {
        std::printf("CXX EXPLORER FILTER TEST FAILED (%d)\n", failures);
        return 1;
    }
    std::printf("CXX EXPLORER FILTER TEST OK\n");
    return 0;
}
