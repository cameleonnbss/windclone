// WindClone port — minimal double math for the freestanding MicroPython core.
// Arithmetic itself uses libgcc's soft-float helpers (no SSE, no libm).
// SPDX-License-Identifier: MIT
#include <stdint.h>
#include <math.h>

typedef union { double d; uint64_t u; } wc_du;

double nearbyint(double x) {
    if (x != x || x >= 9223372036854775808.0 || x <= -9223372036854775808.0)
        return x;
    double f = floor(x);
    double d = x - f;
    if (d > 0.5)
        return f + 1.0;
    if (d < 0.5)
        return f;
    long long fi = (long long)f;
    return (fi & 1) ? f + 1.0 : f;
}

double fabs(double x) {
    wc_du v; v.d = x; v.u &= 0x7fffffffffffffffULL; return v.d;
}

double copysign(double x, double y) {
    wc_du a, b;
    a.d = x; b.d = y;
    a.u = (a.u & 0x7fffffffffffffffULL) | (b.u & 0x8000000000000000ULL);
    return a.d;
}

double floor(double x) {
    if (x != x || x >= 9223372036854775808.0 || x <= -9223372036854775808.0)
        return x;
    long long i = (long long)x;
    if ((double)i > x)
        i--;
    return (double)i;
}

double ceil(double x) {
    if (x != x || x >= 9223372036854775808.0 || x <= -9223372036854775808.0)
        return x;
    long long i = (long long)x;
    if ((double)i < x)
        i++;
    return (double)i;
}

double fmod(double x, double y) {
    if (y == 0.0 || x != x || y != y || x == INFINITY || x == -INFINITY)
        return NAN;
    if (y == INFINITY || y == -INFINITY)
        return x;
    double q = x / y;
    if (q > 9.0e18 || q < -9.0e18) {
        // Very large quotient: not used by the shell scripts; keep finite.
        return NAN;
    }
    long long qi = (long long)q;
    double r = x - (double)qi * y;
    return r;
}

double sqrt(double x) {
    if (x < 0.0 || x != x)
        return NAN;
    if (x == 0.0 || x == INFINITY)
        return x;
    double r = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 64; i++) {
        double n = 0.5 * (r + x / r);
        if (n == r || fabs(n - r) <= fabs(n) * 1e-16)
            return n;
        r = n;
    }
    return r;
}

static double wc_ln(double x) {
    if (x < 0.0 || x != x)
        return NAN;
    if (x == 0.0)
        return -INFINITY;
    if (x == INFINITY)
        return INFINITY;
    wc_du v;
    v.d = x;
    int e = (int)((v.u >> 52) & 0x7ff) - 1023;
    v.u = (v.u & 0x000fffffffffffffULL) | (1023ULL << 52);
    double m = v.d;                    // [1, 2)
    if (m > 1.4142135623730951) {
        m *= 0.5;
        e++;
    }
    double z = (m - 1.0) / (m + 1.0);
    double z2 = z * z;
    double term = z;
    double sum = 0.0;
    for (int k = 1; k <= 19; k += 2) {
        sum += term / (double)k;
        term *= z2;
    }
    return 2.0 * sum + (double)e * 0.6931471805599453094172;
}

static double wc_exp(double x) {
    if (x != x)
        return NAN;
    if (x > 709.782712893384)
        return INFINITY;
    if (x < -745.1332191019411)
        return 0.0;
    const double ln2 = 0.6931471805599453094172;
    int k = (int)(x / ln2 + (x >= 0.0 ? 0.5 : -0.5));
    double r = x - (double)k * ln2;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i <= 18; i++) {
        term *= r / (double)i;
        sum += term;
    }
    if (k > 1023)
        return INFINITY;
    if (k < -1074)
        return 0.0;
    if (k >= -1022) {
        wc_du s;
        s.u = (uint64_t)(k + 1023) << 52;
        return sum * s.d;
    }
    return 0.0;
}

double pow(double x, double y) {
    if (y == 0.0)
        return 1.0;
    if (x != x || y != y)
        return NAN;
    // Integer exponent: repeated squaring (exact powers of ten for fmt).
    if (y >= -2147483647.0 && y <= 2147483647.0 &&
        (double)(long long)y == y) {
        long long e = (long long)y;
        int neg = e < 0;
        unsigned long long n = neg ? (unsigned long long)(-e)
                                   : (unsigned long long)e;
        double base = x, res = 1.0;
        while (n) {
            if (n & 1)
                res *= base;
            n >>= 1;
            if (n)
                base *= base;
        }
        return neg ? 1.0 / res : res;
    }
    if (x == 0.0) {
        if (y < 0.0)
            return INFINITY;
        return 0.0;
    }
    if (x < 0.0)
        return NAN;
    return wc_exp(y * wc_ln(x));
}

double nan(const char *tag) {
    (void)tag;
    return NAN;
}
