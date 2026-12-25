/* Host test for the C++ expression component (src/user/cxx/expr_core.hpp).
 *
 * Runs with ordinary g++ on the build machine: the same header /bin/expr
 * compiles freestanding, with the host's new/delete and exception runtime.
 * The freestanding side (registering .eh_frame, __cxa_* hooks, libsupc++ link)
 * is exercised by the kernel boot selftest in QEMU.
 *
 * SPDX-License-Identifier: MIT
 */
#include <cstdio>
#include <cstring>

#include "../../src/user/cxx/expr_core.hpp"

static int failures;

static void expect_value(const char *text, long long want)
{
    try {
        const long long got = wcxx::evaluate(text, std::strlen(text));
        if (got != want) {
            std::printf("FAIL value %-24s got %lld want %lld\n", text, got, want);
            failures++;
        } else {
            std::printf("ok   value %-24s = %lld\n", text, got);
        }
    } catch (const wcxx::ExprError &e) {
        std::printf("FAIL value %-24s threw kind=%d pos=%zu\n",
                    text, static_cast<int>(e.kind()), e.pos());
        failures++;
    }
}

static void expect_error(const char *text, wcxx::ExprError::Kind want, size_t want_pos)
{
    try {
        const long long got = wcxx::evaluate(text, std::strlen(text));
        std::printf("FAIL error %-24s returned %lld, expected throw\n", text, got);
        failures++;
    } catch (const wcxx::ExprError &e) {
        if (e.kind() != want || e.pos() != want_pos) {
            std::printf("FAIL error %-24s kind=%d pos=%zu want kind=%d pos=%zu\n",
                        text, static_cast<int>(e.kind()), e.pos(),
                        static_cast<int>(want), want_pos);
            failures++;
        } else {
            std::printf("ok   error %-24s kind=%d pos=%zu\n",
                        text, static_cast<int>(e.kind()), e.pos());
        }
    }
}

int main()
{
    expect_value("2+3*4", 14);
    expect_value("(1+2)*3", 9);
    expect_value(" 7 - 10 / 2 ", 2);
    expect_value("2*(3+4)-5", 9);
    expect_value("-5 + 12", 7);
    expect_value("--4", 4);
    expect_value("17 % 5", 2);
    expect_value("0", 0);
    expect_value("1000000*1000000", 1000000000000LL);
    expect_error("10/0", wcxx::ExprError::DivZero, 0);
    expect_error("10 % (2-2)", wcxx::ExprError::DivZero, 0);
    expect_error("1+", wcxx::ExprError::Syntax, 2);
    expect_error("(1+2", wcxx::ExprError::Syntax, 4);
    expect_error("1 2", wcxx::ExprError::Syntax, 2);
    expect_error("2^3", wcxx::ExprError::BadChar, 1);
    expect_error("99999999999999999999", wcxx::ExprError::Overflow, 0);
    expect_error("", wcxx::ExprError::Syntax, 0);

    if (failures != 0) {
        std::printf("CXX EXPR TEST FAILED (%d)\n", failures);
        return 1;
    }
    std::printf("CXX EXPR TEST OK\n");
    return 0;
}
