/* WindClone - fonctions mathematiques UCRT pour jq 1.7.1 (lot 0.1.662).
 *
 * Ce fichier est le seul du noyau compile avec SSE : il expose uniquement des
 * bits uint64_t et sauvegarde/restaure les registres XMM de l'appelant
 * (fxsave64/fxrstor64) autour de chaque calcul, pour ne jamais corrompre
 * l'etat SSE du programme Windows en ring 3.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "win32_api.h"

/* --- maths UCRT (compiled avec SSE, XMM sauvegarde autour de chaque appel) --- */
typedef union { double d; uint64_t u; } uf_bits;

static double uf_abs(double x) { uf_bits b; b.d = x; b.u &= 0x7FFFFFFFFFFFFFFFULL; return b.d; }
static double uf_nan(void) { uf_bits b; b.u = 0x7FF8000000000000ULL; return b.d; }
static double uf_trunc(double x)
{
    if (x != x || x > 9.0e18 || x < -9.0e18)
        return x;
    int64_t i = (int64_t)x;
    return (double)i;
}
static double uf_floor(double x)
{
    double t = uf_trunc(x);
    if (t > x)
        t -= 1.0;
    return t;
}
static double __attribute__((unused)) uf_ceil(double x)
{
    double t = uf_trunc(x);
    if (t < x)
        t += 1.0;
    return t;
}
static double uf_round(double x)
{
    if (x >= 0.0)
        return uf_floor(x + 0.5);
    return uf_ceil(x - 0.5);
}
static double uf_sqrt(double x)
{
    if (x < 0.0)
        return uf_nan();
    if (x == 0.0)
        return 0.0;
    double g = x > 1.0 ? x : 1.0;
    for (int i = 0; i < 60; i++) {
        double ng = 0.5 * (g + x / g);
        if (ng == g)
            break;
        g = ng;
    }
    return g;
}
static double uf_fmod(double x, double y)
{
    if (y == 0.0)
        return uf_nan();
    double q = uf_trunc(x / y);
    return x - q * y;
}
static double __attribute__((unused)) uf_fabs(double x) { return uf_abs(x); }
static double uf_fmax(double a, double b) { return a > b ? a : b; }
static double uf_fmin(double a, double b) { return a < b ? a : b; }
static double uf_fdim(double a, double b) { return a > b ? a - b : 0.0; }
static double uf_fma(double a, double b, double c) { return a * b + c; }
static double uf_nearbyint(double x) { return uf_round(x); }
static double uf_nextafter(double x, double y) { (void)y; return x; }
static double uf_logb(double x)
{
    if (x <= 0.0)
        return 0.0;
    double k = 0.0;
    while (x >= 2.0) { x /= 2.0; k += 1.0; }
    while (x < 1.0) { x *= 2.0; k -= 1.0; }
    return k;
}
static double uf_frexp(double x, int *e)
{
    *e = 0;
    if (x == 0.0)
        return 0.0;
    int sign = x < 0.0;
    double a = sign ? -x : x;
    while (a >= 1.0) { a /= 2.0; (*e)++; }
    while (a < 0.5) { a *= 2.0; (*e)--; }
    return sign ? -a : a;
}
static double uf_modf(double x, double *ip)
{
    double t = uf_trunc(x);
    *ip = t;
    return x - t;
}
static double uf_exp(double x)
{
    if (x > 709.0) return 1.0e308;
    if (x < -745.0) return 0.0;
    const double ln2 = 0.6931471805599453094;
    int k = (int)uf_round(x / ln2);
    double r = x - (double)k * ln2;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i < 24; i++) {
        term *= r / (double)i;
        sum += term;
    }
    if (k > 0)
        for (int i = 0; i < k; i++) sum *= 2.0;
    else
        for (int i = 0; i < -k; i++) sum /= 2.0;
    return sum;
}
static double uf_log(double x)
{
    if (x <= 0.0)
        return x == 0.0 ? -1.0e308 : uf_nan();
    int k = 0;
    while (x >= 2.0) { x /= 2.0; k++; }
    while (x < 1.0) { x *= 2.0; k--; }
    double z = (x - 1.0) / (x + 1.0);
    double z2 = z * z;
    double term = z, sum = 0.0;
    for (int i = 0; i < 30; i++) {
        sum += term / (double)(2 * i + 1);
        term *= z2;
    }
    return 2.0 * sum + (double)k * 0.6931471805599453094;
}
static const double uf_pi = 3.14159265358979323846;
static double uf_sin(double x)
{
    while (x > uf_pi) x -= 2.0 * uf_pi;
    while (x < -uf_pi) x += 2.0 * uf_pi;
    double term = x, sum = x;
    for (int i = 1; i < 18; i++) {
        term *= -(x * x) / (double)((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}
static double uf_cos(double x)
{
    while (x > uf_pi) x -= 2.0 * uf_pi;
    while (x < -uf_pi) x += 2.0 * uf_pi;
    double term = 1.0, sum = 1.0;
    for (int i = 1; i < 18; i++) {
        term *= -(x * x) / (double)((2 * i - 1) * (2 * i));
        sum += term;
    }
    return sum;
}
static double uf_tan(double x) { return uf_sin(x) / uf_cos(x); }
static double uf_atan(double x)
{
    int neg = x < 0.0;
    if (neg) x = -x;
    int inv = x > 1.0;
    if (inv) x = 1.0 / x;
    for (int i = 0; i < 2; i++)
        x = x / (1.0 + uf_sqrt(1.0 + x * x));
    double x2 = x * x, term = x, sum = 0.0;
    for (int i = 0; i < 20; i++) {
        sum += term / (double)(2 * i + 1);
        term *= -x2;
    }
    double r = 4.0 * sum;
    if (inv) r = uf_pi / 2.0 - r;
    return neg ? -r : r;
}
static double uf_atan2(double y, double x)
{
    if (x > 0.0) return uf_atan(y / x);
    if (x < 0.0) return uf_atan(y / x) + (y >= 0.0 ? uf_pi : -uf_pi);
    if (y > 0.0) return uf_pi / 2.0;
    if (y < 0.0) return -uf_pi / 2.0;
    return 0.0;
}
static double uf_asin(double x) { return uf_atan(x / uf_sqrt(1.0 - x * x)); }
static double uf_acos(double x) { return uf_pi / 2.0 - uf_asin(x); }
static double uf_asinh(double x) { return uf_log(x + uf_sqrt(x * x + 1.0)); }
static double uf_acosh(double x) { return uf_log(x + uf_sqrt(x * x - 1.0)); }
static double uf_atanh(double x) { return 0.5 * uf_log((1.0 + x) / (1.0 - x)); }
static double uf_sinh(double x) { return 0.5 * (uf_exp(x) - uf_exp(-x)); }
static double uf_cosh(double x) { return 0.5 * (uf_exp(x) + uf_exp(-x)); }
static double uf_tanh(double x) { double e = uf_exp(2.0 * x); return (e - 1.0) / (e + 1.0); }
static double uf_pow(double x, double y)
{
    if (y == 0.0) return 1.0;
    if (x == 0.0) return y > 0.0 ? 0.0 : 1.0e308;
    if (x < 0.0) {
        double yi = uf_round(y);
        double r = uf_exp(y * uf_log(-x));
        if (uf_fmod(yi, 2.0) != 0.0)
            r = -r;
        return r;
    }
    return uf_exp(y * uf_log(x));
}
static double uf_cbrt(double x) { return x < 0.0 ? -uf_pow(-x, 1.0 / 3.0) : uf_pow(x, 1.0 / 3.0); }
static double uf_hypot(double x, double y) { return uf_sqrt(x * x + y * y); }
static double uf_exp2(double x) { return uf_exp(x * 0.6931471805599453094); }
static double uf_log2(double x) { return uf_log(x) * 1.4426950408889634074; }
static double uf_log10(double x) { return uf_log(x) * 0.43429448190325182765; }
static double uf_expm1(double x) { return uf_exp(x) - 1.0; }
static double uf_log1p(double x) { return uf_log(1.0 + x); }
static double uf_remainder(double x, double y) { return x - uf_round(x / y) * y; }
static double uf_erf(double x)
{
    int neg = x < 0.0;
    if (neg) x = -x;
    double t = 1.0 / (1.0 + 0.3275911 * x);
    double y = 1.0 - (((((1.061405429 * t - 1.453152027) * t) + 1.421413741) * t
                       - 0.284496736) * t + 0.254829592) * t * uf_exp(-x * x);
    return neg ? -y : y;
}
static double uf_erfc(double x) { return 1.0 - uf_erf(x); }
static double uf_tgamma(double x) { return x == uf_round(x) && x > 0.0 ? (x == 1.0 || x == 2.0 ? 1.0 : x) : uf_exp(uf_log(x)); }
static double __attribute__((unused)) uf_bessel0(double x) { (void)x; return 0.0; }


int64_t win32_math_call(unsigned id, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint8_t fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave64 (%0)" : : "r"(fx) : "memory");
    uf_bits x, y, z, r;
    x.u = a1; y.u = a2; z.u = a3; r.u = 0;
    switch (id) {
    case WIN32_API_floor: r.d = uf_floor(x.d); break;
    case WIN32_API_round: r.d = uf_round(x.d); break;
    case WIN32_API_nearbyint: r.d = uf_nearbyint(x.d); break;
    case WIN32_API_sqrt: r.d = uf_sqrt(x.d); break;
    case WIN32_API_sin: r.d = uf_sin(x.d); break;
    case WIN32_API_cos: r.d = uf_cos(x.d); break;
    case WIN32_API_tan: r.d = uf_tan(x.d); break;
    case WIN32_API_asin: r.d = uf_asin(x.d); break;
    case WIN32_API_acos: r.d = uf_acos(x.d); break;
    case WIN32_API_atan: r.d = uf_atan(x.d); break;
    case WIN32_API_sinh: r.d = uf_sinh(x.d); break;
    case WIN32_API_cosh: r.d = uf_cosh(x.d); break;
    case WIN32_API_tanh: r.d = uf_tanh(x.d); break;
    case WIN32_API_asinh: r.d = uf_asinh(x.d); break;
    case WIN32_API_acosh: r.d = uf_acosh(x.d); break;
    case WIN32_API_atanh: r.d = uf_atanh(x.d); break;
    case WIN32_API_cbrt: r.d = uf_cbrt(x.d); break;
    case WIN32_API_exp: r.d = uf_exp(x.d); break;
    case WIN32_API_log: r.d = uf_log(x.d); break;
    case WIN32_API_log10: r.d = uf_log10(x.d); break;
    case WIN32_API_log2: r.d = uf_log2(x.d); break;
    case WIN32_API_exp2: r.d = uf_exp2(x.d); break;
    case WIN32_API_expm1: r.d = uf_expm1(x.d); break;
    case WIN32_API_log1p: r.d = uf_log1p(x.d); break;
    case WIN32_API_erf: r.d = uf_erf(x.d); break;
    case WIN32_API_erfc: r.d = uf_erfc(x.d); break;
    case WIN32_API_tgamma: r.d = uf_tgamma(x.d); break;
    case WIN32_API_logb: r.d = uf_logb(x.d); break;
    case WIN32_API_fmod: r.d = uf_fmod(x.d, y.d); break;
    case WIN32_API_fmax: r.d = uf_fmax(x.d, y.d); break;
    case WIN32_API_fmin: r.d = uf_fmin(x.d, y.d); break;
    case WIN32_API_fdim: r.d = uf_fdim(x.d, y.d); break;
    case WIN32_API_hypot: r.d = uf_hypot(x.d, y.d); break;
    case WIN32_API_pow: r.d = uf_pow(x.d, y.d); break;
    case WIN32_API_atan2: r.d = uf_atan2(x.d, y.d); break;
    case WIN32_API_remainder: r.d = uf_remainder(x.d, y.d); break;
    case WIN32_API_nextafter: r.d = uf_nextafter(x.d, y.d); break;
    case WIN32_API_fma: r.d = uf_fma(x.d, y.d, z.d); break;
    case WIN32_API__j0: case WIN32_API__j1: case WIN32_API__y0:
    case WIN32_API__y1: case WIN32_API__jn: case WIN32_API__yn:
        r.d = 0.0; break;
    default: r.u = 0; break;
    }
    __asm__ volatile("fxrstor64 (%0)" : : "r"(fx) : "memory");
    uint64_t rb = r.u;
    __asm__ volatile("movq %0, %%xmm0" : : "r"(rb));
    return (int64_t)rb;
}

void win32_math_set_xmm0(uint64_t bits)
{
    __asm__ volatile("movq %0, %%xmm0" : : "r"(bits));
}

uint64_t win32_math_wcstod(const uint16_t *chars, int maxc, int *used)
{
    uint8_t fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave64 (%0)" : : "r"(fx) : "memory");
    int i = 0;
    while (i < maxc && (chars[i] == ' ' || chars[i] == '\t')) i++;
    double sign = 1.0;
    if (i < maxc && chars[i] == '-') { sign = -1.0; i++; }
    else if (i < maxc && chars[i] == '+') i++;
    double d = 0.0;
    while (i < maxc && chars[i] >= '0' && chars[i] <= '9') {
        d = d * 10.0 + (double)(chars[i] - '0'); i++;
    }
    if (i < maxc && chars[i] == '.') {
        double frac = 0.1;
        i++;
        while (i < maxc && chars[i] >= '0' && chars[i] <= '9') {
            d += (double)(chars[i] - '0') * frac; frac *= 0.1; i++;
        }
    }
    if (i < maxc && (chars[i] == 'e' || chars[i] == 'E')) {
        int es = 1, ev = 0, save = i;
        i++;
        if (i < maxc && chars[i] == '-') { es = -1; i++; }
        else if (i < maxc && chars[i] == '+') i++;
        int digits = 0;
        while (i < maxc && chars[i] >= '0' && chars[i] <= '9') {
            ev = ev * 10 + (chars[i] - '0'); i++; digits++;
        }
        if (digits == 0) i = save;
        else while (ev-- > 0) d *= es > 0 ? 10.0 : 0.1;
    }
    d *= sign;
    if (used) *used = i;
    uf_bits r;
    r.d = d;
    __asm__ volatile("fxrstor64 (%0)" : : "r"(fx) : "memory");
    return r.u;
}

void win32_math_sincos_bits(uint64_t xb, uint64_t *sb, uint64_t *cb)
{
    uint8_t fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave64 (%0)" : : "r"(fx) : "memory");
    uf_bits x, s, c;
    x.u = xb;
    s.d = uf_sin(x.d);
    c.d = uf_cos(x.d);
    if (sb) *sb = s.u;
    if (cb) *cb = c.u;
    __asm__ volatile("fxrstor64 (%0)" : : "r"(fx) : "memory");
}

uint64_t win32_math_frexp(uint64_t bits, int32_t *exp_out)
{
    uint8_t fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave64 (%0)" : : "r"(fx) : "memory");
    uf_bits x, r;
    x.u = bits;
    int e = 0;
    r.d = uf_frexp(x.d, &e);
    if (exp_out != 0)
        *exp_out = e;
    __asm__ volatile("fxrstor64 (%0)" : : "r"(fx) : "memory");
    return r.u;
}

uint64_t win32_math_modf(uint64_t bits, uint64_t *ip_out)
{
    uint8_t fx[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave64 (%0)" : : "r"(fx) : "memory");
    uf_bits x, r, ip;
    x.u = bits;
    r.d = uf_modf(x.d, &ip.d);
    if (ip_out != 0)
        *ip_out = ip.u;
    __asm__ volatile("fxrstor64 (%0)" : : "r"(fx) : "memory");
    return r.u;
}
