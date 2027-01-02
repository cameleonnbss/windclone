/* WindClone — C++ side of the Explorer search/filter component.
 *
 * Compiled freestanding into the kernel (no libstdc++, no exceptions, no
 * RTTI). explorer.c calls ex_filter_match() from ex_scan() for every row;
 * the boot self-test checks the query/wildcard/exclusion and type/date/size
 * rules.
 *
 * SPDX-License-Identifier: MIT
 */
#include "explorer_filter.hpp"
#include "explorer_filter.h"

extern "C" void serial_write(const char *s);
extern "C" void panic(const char *reason) __attribute__((noreturn));

extern "C" int ex_filter_match(const char *name, const char *full, int is_dir,
                               unsigned long long mtime, unsigned int size,
                               const char *query, int ftype, int fdate,
                               int fsize, unsigned long long now)
{
    wcex::FilterSpec spec;
    spec.query = query;
    spec.ftype = ftype;
    spec.fdate = fdate;
    spec.fsize = fsize;
    spec.now = now;
    return wcex::ExplorerFilter::matches(name, full, is_dir != 0, mtime, size,
                                         spec) ? 1 : 0;
}

static void fcheck(const char *name, int got, int want)
{
    if (got != want) {
        serial_write("cxx: explorer_filter selftest case failed: ");
        serial_write(name);
        serial_write("\n");
        panic("cxx: explorer_filter selftest failed");
    }
}

extern "C" void explorer_filter_selftest(void)
{
    serial_write("cxx: explorer filter selftest (query + type/date/size, C++17)\n");
    const unsigned long long now = 20812ULL * 86400ULL + 3600ULL;
    const unsigned long long today = now - 120ULL;
    const unsigned long long old8 = now - 8ULL * 86400ULL;
    const unsigned long long old40 = now - 40ULL * 86400ULL;

    fcheck("substring case", wcex::query_matches("Aube.png", "aube"), 1);
    fcheck("substring miss", wcex::query_matches("Aube.png", "mer"), 0);
    fcheck("empty query", wcex::query_matches("readme.txt", ""), 1);
    fcheck("wildcard ext", wcex::query_matches("notes.txt", "*.txt"), 1);
    fcheck("wildcard miss", wcex::query_matches("notes.md", "*.txt"), 0);
    fcheck("wildcard ?", wcex::query_matches("aube.png", "?ube.*"), 1);
    fcheck("tokens AND", wcex::query_matches("aube.png", "aube png"), 1);
    fcheck("tokens AND miss", wcex::query_matches("aube.png", "aube zip"), 0);
    fcheck("exclude -", wcex::query_matches("notes.txt", "*.txt -readme"), 1);
    fcheck("exclude hit", wcex::query_matches("readme.txt", "*.txt -readme"), 0);
    fcheck("exclude !", wcex::query_matches("readme.txt", "!readme"), 0);

    wcex::FilterSpec spec = { "", 0, 0, 0, now };
    fcheck("all pass", wcex::ExplorerFilter::matches("a.png", "docs/a.png", 0,
                                                     today, 500, spec), 1);
    spec.ftype = 1;
    fcheck("type txt", wcex::ExplorerFilter::matches("a.TXT", "a.TXT", 0,
                                                      today, 1, spec), 1);
    fcheck("type txt miss", wcex::ExplorerFilter::matches("a.md", "a.md", 0,
                                                           today, 1, spec), 0);
    fcheck("type txt dir", wcex::ExplorerFilter::matches("d.txt", "d.txt", 1,
                                                         today, 0, spec), 0);
    spec.ftype = 2;
    fcheck("type png", wcex::ExplorerFilter::matches("a.PNG", "a.PNG", 0,
                                                      today, 1, spec), 1);
    fcheck("type png jpg miss", wcex::ExplorerFilter::matches("a.jpg", "a.jpg", 0,
                                                               today, 1, spec), 0);
    spec.ftype = 3;
    fcheck("type jpg", wcex::ExplorerFilter::matches("a.JPG", "a.JPG", 0,
                                                      today, 1, spec), 1);
    fcheck("type jpg png miss", wcex::ExplorerFilter::matches("a.png", "a.png", 0,
                                                               today, 1, spec), 0);
    spec.ftype = 4;
    fcheck("type bmp", wcex::ExplorerFilter::matches("a.BMP", "a.BMP", 0,
                                                      today, 1, spec), 1);
    fcheck("type bmp miss", wcex::ExplorerFilter::matches("a.gif", "a.gif", 0,
                                                           today, 1, spec), 0);
    spec.ftype = 5;
    fcheck("type exe", wcex::ExplorerFilter::matches("a.EXE", "a.EXE", 0,
                                                      today, 1, spec), 1);
    fcheck("type exe bat miss", wcex::ExplorerFilter::matches("a.bat", "a.bat", 0,
                                                               today, 1, spec), 0);
    spec.ftype = 6;
    fcheck("type dirs", wcex::ExplorerFilter::matches("docs", "docs", 1,
                                                      today, 0, spec), 1);
    fcheck("type dirs file", wcex::ExplorerFilter::matches("a.txt", "a.txt", 0,
                                                           today, 0, spec), 0);

    spec.ftype = 0;
    spec.fdate = 1;
    fcheck("date today", wcex::ExplorerFilter::matches("a", "a", 0, today, 1, spec), 1);
    fcheck("date yesterday", wcex::ExplorerFilter::matches("a", "a", 0,
                                                            now - 2ULL * 86400ULL, 1, spec), 0);
    fcheck("date unknown", wcex::ExplorerFilter::matches("a", "a", 0, 0, 1, spec), 0);
    spec.fdate = 2;
    fcheck("date 7d in", wcex::ExplorerFilter::matches("a", "a", 0, today, 1, spec), 1);
    fcheck("date 7d out", wcex::ExplorerFilter::matches("a", "a", 0, old8, 1, spec), 0);
    spec.fdate = 3;
    fcheck("date 30d in", wcex::ExplorerFilter::matches("a", "a", 0, old8, 1, spec), 1);
    fcheck("date 30d out", wcex::ExplorerFilter::matches("a", "a", 0, old40, 1, spec), 0);

    spec.fdate = 0;
    spec.fsize = 1;
    fcheck("size small", wcex::ExplorerFilter::matches("a", "a", 0, today, 512, spec), 1);
    fcheck("size small out", wcex::ExplorerFilter::matches("a", "a", 0, today, 1024, spec), 0);
    spec.fsize = 2;
    fcheck("size medium", wcex::ExplorerFilter::matches("a", "a", 0, today, 4096, spec), 1);
    fcheck("size medium out", wcex::ExplorerFilter::matches("a", "a", 0, today, 10240 + 1, spec), 0);
    spec.fsize = 3;
    fcheck("size large", wcex::ExplorerFilter::matches("a", "a", 0, today, 20000, spec), 1);

    spec.query = "aube *.png";
    spec.fsize = 0;
    fcheck("combined pass", wcex::ExplorerFilter::matches("aube.png", "docs/aube.png",
                                                          0, today, 20000, spec), 1);
    fcheck("combined miss", wcex::ExplorerFilter::matches("aube.txt", "docs/aube.txt",
                                                          0, today, 20000, spec), 0);

    fcheck("c abi", ex_filter_match("aube.png", "docs/aube.png", 0, today, 20000,
                                    "aube *.png", 0, 0, 0, now), 1);
    serial_write("cxx: query substring/wildcard/AND/exclude and type/date/size filters ok\n");
    serial_write("step: cxx explorer filter ok (C++ query matcher + type/date/size filters)\n");
}
