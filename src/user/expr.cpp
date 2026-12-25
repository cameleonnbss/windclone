/* WindClone — /bin/expr: C++ arithmetic expression evaluator (first C++ user
 * program, built on the freestanding C++ runtime in src/user/cxx/).
 *
 * C++ is used where it is strongest: the expression is a small tree of
 * polymorphic Node objects (virtual eval), owned through a move-only RAII
 * pointer, parsed by a Lexer/Parser pair, and every error travels as a real
 * C++ exception (throw ExprError -> catch (const ExprError &)) instead of an
 * error flag threaded through each call. Division by zero is thrown from
 * eval(), after parsing has succeeded, exactly like a hosted C++ program.
 *
 * Usage: expr <expression>          (arguments are joined without spaces so
 *                                    both `expr 2+3*4` and `expr 2 + 3 * 4`
 *                                    work at the WindClone prompt)
 * Output: `expr: <expression> = <value>` on success.
 * Errors: `expr: error: ...` on stdout, exit code 2.
 *
 * SPDX-License-Identifier: MIT
 */
#include "wcuser.h"
#include "cxx/runtime.hpp"
#include "cxx/expr_core.hpp"

namespace {

constexpr size_t kInputMax = 128;

char g_out[160];
size_t g_out_len;

void out_reset() { g_out_len = 0; }

void out_char(char c)
{
    if (g_out_len < sizeof g_out)
        g_out[g_out_len++] = c;
}

void out_str(const char *s)
{
    while (*s != '\0' && g_out_len < sizeof g_out)
        g_out[g_out_len++] = *s++;
}

void out_long(long long v)
{
    char tmp[24];
    size_t n = 0;
    unsigned long long mag;
    if (v < 0) {
        out_char('-');
        mag = 0ULL - static_cast<unsigned long long>(v);
    } else {
        mag = static_cast<unsigned long long>(v);
    }
    if (mag == 0)
        tmp[n++] = '0';
    while (mag > 0) {
        tmp[n++] = static_cast<char>('0' + (mag % 10ULL));
        mag /= 10ULL;
    }
    while (n > 0)
        out_char(tmp[--n]);
}

void emit()
{
    if (g_out_len < sizeof g_out)
        g_out[g_out_len++] = '\n';
    wc_write(STDOUT_FILENO, g_out, g_out_len);
}

void say_error(const char *kind, size_t pos, bool has_pos)
{
    out_reset();
    out_str("expr: error: ");
    out_str(kind);
    if (has_pos) {
        out_str(" at ");
        out_long(static_cast<long long>(pos));
    }
    emit();
}

} // namespace

extern "C" void _start(int argc, char **argv)
{
    wcxx::init();

    if (argc < 2) {
        out_reset();
        out_str("expr: usage: expr <expression>");
        emit();
        wc_exit(2);
    }

    char input[kInputMax];
    size_t len = 0;
    for (int i = 1; i < argc; i++) {
        for (const char *p = argv[i]; *p != '\0'; p++) {
            if (len + 1 >= sizeof input) {
                say_error("expression too long", 0, false);
                wc_exit(2);
            }
            input[len++] = *p;
        }
    }
    input[len] = '\0';
    if (len == 0) {
        out_reset();
        out_str("expr: usage: expr <expression>");
        emit();
        wc_exit(2);
    }

    try {
        const long long value = wcxx::evaluate(input, len);
        out_reset();
        out_str("expr: ");
        out_str(input);
        out_str(" = ");
        out_long(value);
        emit();
        wc_exit(0);
    } catch (const wcxx::ExprError &e) {
        switch (e.kind()) {
        case wcxx::ExprError::DivZero:
            say_error("division by zero", 0, false);
            break;
        case wcxx::ExprError::BadChar:
            say_error("invalid character", e.pos(), true);
            break;
        case wcxx::ExprError::Overflow:
            say_error("number out of range", e.pos(), true);
            break;
        case wcxx::ExprError::Syntax:
        default:
            say_error("syntax error", e.pos(), true);
            break;
        }
        wc_exit(2);
    }
}
