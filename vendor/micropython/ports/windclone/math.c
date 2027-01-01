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

// Base math module (MicroPython 1.24.1 py/modmath.c, enabled 0.1.869):
// exp/log/trigonometry/frexp/ldexp/modf/trunc without a hosted libm.
#define WC_PI 3.14159265358979323846
#define WC_TWO_PI 6.28318530717958647693

double exp(double x) {
    return wc_exp(x);
}

double log(double x) {
    return wc_ln(x);
}

double trunc(double x) {
    if (x != x || x == INFINITY || x == -INFINITY)
        return x;
    return x < 0.0 ? ceil(x) : floor(x);
}

double ldexp(double x, int e) {
    if (x == 0.0 || x != x || x == INFINITY || x == -INFINITY)
        return x;
    while (e > 0) {
        x *= 2.0;
        e--;
    }
    while (e < 0) {
        x *= 0.5;
        e++;
    }
    return x;
}

double frexp(double x, int *e) {
    *e = 0;
    if (x == 0.0 || x != x || x == INFINITY || x == -INFINITY)
        return x;
    wc_du v;
    v.d = x;
    int e2 = (int)((v.u >> 52) & 0x7ff);
    if (e2 == 0) {
        v.d = x * 18014398509481984.0; // 2^54
        e2 = (int)((v.u >> 52) & 0x7ff) - 54;
    }
    *e = e2 - 1022;
    v.u = (v.u & 0x800fffffffffffffULL) | (1022ULL << 52);
    return v.d;
}

double modf(double x, double *ip) {
    if (x != x || x == INFINITY || x == -INFINITY) {
        *ip = x;
        return copysign(0.0, x);
    }
    double t = trunc(x);
    *ip = t;
    return x - t;
}

static double wc_sin_series(double r) {
    double term = r, sum = r, r2 = r * r;
    for (int k = 1; k <= 12; k++) {
        term *= -r2 / (double)((2 * k) * (2 * k + 1));
        sum += term;
    }
    return sum;
}

static double wc_cos_series(double r) {
    double term = 1.0, sum = 1.0, r2 = r * r;
    for (int k = 1; k <= 12; k++) {
        term *= -r2 / (double)((2 * k - 1) * (2 * k));
        sum += term;
    }
    return sum;
}

double sin(double x) {
    if (x != x || x == INFINITY || x == -INFINITY)
        return NAN;
    double q = nearbyint(x / WC_TWO_PI);
    return wc_sin_series(x - q * WC_TWO_PI);
}

double cos(double x) {
    if (x != x || x == INFINITY || x == -INFINITY)
        return NAN;
    double q = nearbyint(x / WC_TWO_PI);
    return wc_cos_series(x - q * WC_TWO_PI);
}

double tan(double x) {
    if (x != x || x == INFINITY || x == -INFINITY)
        return NAN;
    double c = cos(x);
    if (c == 0.0)
        return NAN;
    return sin(x) / c;
}

static double wc_atan_small(double z) {
    double z2 = z * z, term = z, sum = z;
    for (int k = 1; k <= 24; k++) {
        term *= -z2;
        sum += term / (double)(2 * k + 1);
    }
    return sum;
}

static double wc_atan_pos(double x) {
    // Two half-angle reductions bring |x| <= 1 down to |z| <= 0.2; the
    // 24-term series then converges to full double precision.
    double z = x / (1.0 + sqrt(1.0 + x * x));
    z = z / (1.0 + sqrt(1.0 + z * z));
    return 4.0 * wc_atan_small(z);
}

double atan(double x) {
    if (x != x)
        return x;
    int neg = x < 0.0;
    double ax = neg ? -x : x;
    double r = (ax > 1.0) ? (WC_PI / 2.0 - wc_atan_pos(1.0 / ax)) : wc_atan_pos(ax);
    return neg ? -r : r;
}

double asin(double x) {
    if (x != x || x > 1.0 || x < -1.0)
        return NAN;
    if (x == 1.0)
        return WC_PI / 2.0;
    if (x == -1.0)
        return -WC_PI / 2.0;
    return atan(x / sqrt(1.0 - x * x));
}

double acos(double x) {
    if (x != x || x > 1.0 || x < -1.0)
        return NAN;
    return WC_PI / 2.0 - asin(x);
}

double atan2(double y, double x) {
    if (x != x || y != y)
        return NAN;
    if (x > 0.0)
        return atan(y / x);
    if (x < 0.0)
        return atan(y / x) + (y < 0.0 ? -WC_PI : WC_PI);
    if (y > 0.0)
        return WC_PI / 2.0;
    if (y < 0.0)
        return -WC_PI / 2.0;
    return 0.0;
}
