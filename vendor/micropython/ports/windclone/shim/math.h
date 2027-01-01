#ifndef WC_MATH_H
#define WC_MATH_H
// Minimal freestanding math for MicroPython floats: soft-float arithmetic
// comes from libgcc, the few libm entry points are in math.c.
#define INFINITY (__builtin_inf())
#define NAN (__builtin_nan(""))
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
double fabs(double x);
double nearbyint(double x);
double floor(double x);
double ceil(double x);
double fmod(double x, double y);
double pow(double x, double y);
double copysign(double x, double y);
double sqrt(double x);
double nan(const char *tag);
double exp(double x);
double log(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double trunc(double x);
double ldexp(double x, int e);
double frexp(double x, int *e);
double modf(double x, double *ip);
#endif
