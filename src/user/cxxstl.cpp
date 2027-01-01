/* WindClone — /bin/cxxstl: C++ STL subset and exceptions in ring 3.
 *
 * Uses src/user/cxx/stl.hpp (templates, containers, iterators, algorithms)
 * and src/user/cxx/exception.hpp on the freestanding C++ runtime. Proves in
 * the real userland that vector<string>/vector<int>, sort, optional, string
 * and throw/catch work with the unwinder tables registered by wcxx::init().
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"
#include "cxx/runtime.hpp"
#include "cxx/stl.hpp"

namespace {

char g_buf[256];
size_t g_len;

void reset() { g_len = 0; }

void putc(char c)
{
    if (g_len < sizeof g_buf)
        g_buf[g_len++] = c;
}

void puts(const char *s)
{
    while (*s != '\0')
        putc(*s++);
}

void putlong(long long v)
{
    char tmp[24];
    size_t n = 0;
    unsigned long long mag;
    bool neg = v < 0;
    mag = neg ? 0ULL - static_cast<unsigned long long>(v)
              : static_cast<unsigned long long>(v);
    if (mag == 0)
        tmp[n++] = '0';
    while (mag > 0) {
        tmp[n++] = static_cast<char>('0' + (mag % 10ULL));
        mag /= 10ULL;
    }
    if (neg)
        putc('-');
    while (n > 0)
        putc(tmp[--n]);
}

void flush()
{
    if (g_len < sizeof g_buf)
        g_buf[g_len++] = '\n';
    wc_write(STDOUT_FILENO, g_buf, g_len);
}

} // namespace

extern "C" void _start(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    wcxx::init();

    wcxx::vector<int> v;
    v.push_back(5);
    v.push_back(1);
    v.push_back(8);
    v.push_back(3);
    v.push_back(2);
    wcxx::sort(v.begin(), v.end());

    reset();
    puts("cxxstl: sorted=");
    for (size_t i = 0; i < v.size(); i++) {
        if (i != 0)
            putc(',');
        putlong(v[i]);
    }
    flush();

    wcxx::vector<wcxx::string> words;
    words.push_back(wcxx::string("beta"));
    words.push_back(wcxx::string("alpha"));
    words.push_back(wcxx::string("gamma"));
    wcxx::sort(words.begin(), words.end());

    reset();
    puts("cxxstl: words=");
    for (size_t i = 0; i < words.size(); i++) {
        if (i != 0)
            putc(',');
        puts(words[i].c_str());
    }
    flush();

    wcxx::optional<int> opt(42);
    wcxx::optional<int> none;
    reset();
    puts("cxxstl: opt=");
    putlong(opt.value_or(0));
    putc(' ');
    putlong(none.value_or(7));
    flush();

    const char *caught = "none";
    try {
        (void)v.at(99);
    } catch (const wcxx::out_of_range &) {
        caught = "out_of_range";
    } catch (...) {
        caught = "other";
    }
    bool caught_str = false;
    try {
        wcxx::string s("WindClone");
        (void)s.at(20);
    } catch (const wcxx::logic_error &) {
        caught_str = true;
    }
    reset();
    puts("cxxstl: caught=");
    puts(caught);
    puts(caught_str ? " string=ok" : " string=bad");
    flush();

    wc_exit(0);
}
