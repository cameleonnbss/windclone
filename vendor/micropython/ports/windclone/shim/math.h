#ifndef WC_MATH_H
#define WC_MATH_H
// Minimal freestanding math for MicroPython floats: soft-float arithmetic
// comes from libgcc, the few libm entry points are in math.c.
#define INFINITY (__builtin_inf())
#define NAN (__builtin_nan(""))
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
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
#endif
