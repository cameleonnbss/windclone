/* WindClone — C++ natural-order comparator shared by Explorer and host tests.
 *
 * Explorer sorts folder trees and file lists with Windows' natural ordering:
 * "f2" comes before "f10", digits compare by numeric value, letters compare
 * case-insensitively, and exact ties fall back to a byte-safe raw compare so
 * the order is deterministic. The core lives in a C++17 header with no libc
 * or libstdc++ dependency: the kernel compiles explorer_nat.cpp with
 * -ffreestanding -fno-exceptions, and tests/cxx builds the same header with
 * ordinary g++.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef WINDCLONE_EXPLORER_NAT_HPP
#define WINDCLONE_EXPLORER_NAT_HPP

namespace wcex {

inline bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

inline char fold_case(char c)
{
    if (c >= 'A' && c <= 'Z')
        return static_cast<char>(c - 'A' + 'a');
    return c;
}

/* Byte-safe raw comparison (same result as C strcmp on unsigned char). */
inline int raw_cmp(const char *a, const char *b)
{
    const unsigned char *ua = reinterpret_cast<const unsigned char *>(a);
    const unsigned char *ub = reinterpret_cast<const unsigned char *>(b);
    while (*ua != 0 && *ua == *ub) {
        ++ua;
        ++ub;
    }
    if (*ua < *ub)
        return -1;
    if (*ua > *ub)
        return 1;
    return 0;
}

class NaturalOrder {
public:
    /* Negative when a sorts before b, positive when after, 0 when equal. */
    static int compare(const char *a, const char *b)
    {
        const char *origin_a = a;
        const char *origin_b = b;
        while (*a != 0 && *b != 0) {
            if (is_digit(*a) && is_digit(*b)) {
                while (*a == '0')
                    ++a;
                while (*b == '0')
                    ++b;
                const char *sa = a;
                const char *sb = b;
                while (is_digit(*sa))
                    ++sa;
                while (is_digit(*sb))
                    ++sb;
                const int la = static_cast<int>(sa - a);
                const int lb = static_cast<int>(sb - b);
                if (la != lb)
                    return la < lb ? -1 : 1;
                while (a < sa) {
                    if (*a != *b)
                        return *a < *b ? -1 : 1;
                    ++a;
                    ++b;
                }
                continue;
            }
            const char ca = fold_case(*a);
            const char cb = fold_case(*b);
            if (ca != cb)
                return static_cast<unsigned char>(ca) <
                               static_cast<unsigned char>(cb)
                           ? -1
                           : 1;
            ++a;
            ++b;
        }
        if (*a != 0 || *b != 0)
            return *a != 0 ? 1 : -1;
        return raw_cmp(origin_a, origin_b);
    }

    bool operator()(const char *a, const char *b) const
    {
        return compare(a, b) < 0;
    }
};

inline int natcmp(const char *a, const char *b)
{
    return NaturalOrder::compare(a, b);
}

} // namespace wcex

#endif
