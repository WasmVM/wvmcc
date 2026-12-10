// M2-17: <math.h>.
//
// Minimal subset: IEEE 754 classification and sign manipulation.
// Wasm-native transcendentals (sqrt, sin, cos, …) are deferred until
// the compiler grows an intrinsic mechanism — issue notes the gap.
#ifndef _WVMCC_MATH_H
#define _WVMCC_MATH_H

#define M_PI 3.14159265358979323846
#define M_E  2.71828182845904523536

// 7.12p2 — most-efficient evaluation types. wvmcc has FLT_EVAL_METHOD == 0, so
// they are exactly float and double.
typedef float  float_t;
typedef double double_t;

// NaN / Infinity helpers. wvmcc's constant folder doesn't currently
// evaluate `0.0 / 0.0` (NaN) or `1.0 / 0.0` (+inf) at compile time, so
// file-scope `const double` initializers using those expressions land as
// 0.0. Expose them through tiny runtime functions that construct the
// IEEE 754 bit pattern via memcpy — fully resolved at link time.
double __wvmcc_nan(void);
double __wvmcc_inf(void);
#define NAN      (__wvmcc_nan())
#define INFINITY (__wvmcc_inf())
#define HUGE_VAL  INFINITY
#define HUGE_VALF ((float)INFINITY)
#define HUGE_VALL ((long double)INFINITY)

#define FP_NAN       0
#define FP_INFINITE  1
#define FP_ZERO      2
#define FP_SUBNORMAL 3
#define FP_NORMAL    4

// 7.12p8: ilogb returns INT_MIN for 0 and for NaN (runtime/src/math.c).
#define FP_ILOGB0    (-2147483647 - 1)
#define FP_ILOGBNAN  (-2147483647 - 1)

int __fpclassify(double);
int __isnan(double);
int __isinf(double);
int __isfinite(double);
int __isnormal(double);
int __signbit(double);

#define fpclassify(x) __fpclassify((double)(x))
#define isnan(x)      __isnan((double)(x))
#define isinf(x)      __isinf((double)(x))
#define isfinite(x)   __isfinite((double)(x))
#define isnormal(x)   __isnormal((double)(x))
#define signbit(x)    __signbit((double)(x))

double copysign(double x, double y);
double fabs(double x);

/* 7.12.14 — quiet comparison macros: like the relational operators but never
 * raise "invalid" on a NaN operand (every relation but isunordered is false
 * when either argument is a NaN). */
#define isunordered(x, y)    (isnan(x) || isnan(y))
#define isgreater(x, y)      (!isunordered((x), (y)) && (x) >  (y))
#define isgreaterequal(x, y) (!isunordered((x), (y)) && (x) >= (y))
#define isless(x, y)         (!isunordered((x), (y)) && (x) <  (y))
#define islessequal(x, y)    (!isunordered((x), (y)) && (x) <= (y))
#define islessgreater(x, y)  (!isunordered((x), (y)) && ((x) < (y) || (x) > (y)))

/* 7.12p9 — error-handling capabilities. wvmcc reports math errors via errno
 * (`docs/spec.md`), so math_errhandling == MATH_ERRNO. */
#define MATH_ERRNO       1
#define MATH_ERREXCEPT   2
#define math_errhandling MATH_ERRNO

/* 7.12.12 — fdim/fmax/fmin (a NaN argument is treated as missing data, F.10.9). */
double fmax(double x, double y);
double fmin(double x, double y);
double fdim(double x, double y);

/* 7.12.9 — nearest-integer functions. round() rounds halfway cases away from
 * zero; rint/nearbyint use the default round-to-nearest (ties to even). */
double    ceil(double x);
double    floor(double x);
double    trunc(double x);
double    round(double x);
long      lround(double x);
long long llround(double x);
double    nearbyint(double x);
double    rint(double x);
long      lrint(double x);
long long llrint(double x);

/* 7.12.11 — manipulation functions. */
double nan(const char *tagp);
double nextafter(double x, double y);
double nexttoward(double x, long double y);

/* 7.12.10 — remainder functions. */
double fmod(double x, double y);
double remainder(double x, double y);
double remquo(double x, double y, int *quo);

/* 7.12.7 — power & roots. */
double sqrt(double x);
double cbrt(double x);
double pow(double x, double y);
double hypot(double x, double y);

/* 7.12.6 — exponential & logarithmic. */
double exp(double x);
double exp2(double x);
double expm1(double x);
double log(double x);
double log2(double x);
double log10(double x);
double log1p(double x);
double frexp(double x, int *exp);
double ldexp(double x, int n);
double modf(double x, double *iptr);
double scalbn(double x, int n);
double scalbln(double x, long n);
int    ilogb(double x);
double logb(double x);

/* 7.12.4 — trigonometric. */
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);

/* 7.12.5 — hyperbolic. */
double sinh(double x);
double cosh(double x);
double tanh(double x);
double asinh(double x);
double acosh(double x);
double atanh(double x);

/* 7.12.13 — fused multiply-add. */
double fma(double x, double y, double z);
float  fmaf(float x, float y, float z);

// #176: the float and long double forms (runtime/src/math_fl.c). long double
// is binary64, the same format as double. erf/erfc/lgamma/tgamma are not
// provided in any form (catalog-deferred).
float       copysignf(float x, float y);       long double copysignl(long double x, long double y);
float       fabsf(float x);                    long double fabsl(long double x);
float       fmaxf(float x, float y);           long double fmaxl(long double x, long double y);
float       fminf(float x, float y);           long double fminl(long double x, long double y);
float       fdimf(float x, float y);           long double fdiml(long double x, long double y);
float       ceilf(float x);                    long double ceill(long double x);
float       floorf(float x);                   long double floorl(long double x);
float       truncf(float x);                   long double truncl(long double x);
float       roundf(float x);                   long double roundl(long double x);
long        lroundf(float x);                  long        lroundl(long double x);
long long   llroundf(float x);                 long long   llroundl(long double x);
float       nearbyintf(float x);               long double nearbyintl(long double x);
float       rintf(float x);                    long double rintl(long double x);
long        lrintf(float x);                   long        lrintl(long double x);
long long   llrintf(float x);                  long long   llrintl(long double x);
float       nanf(const char *tagp);            long double nanl(const char *tagp);
float       nextafterf(float x, float y);      long double nextafterl(long double x, long double y);
float       nexttowardf(float x, long double y); long double nexttowardl(long double x, long double y);
float       fmodf(float x, float y);           long double fmodl(long double x, long double y);
float       remainderf(float x, float y);      long double remainderl(long double x, long double y);
float       remquof(float x, float y, int *quo); long double remquol(long double x, long double y, int *quo);
float       sqrtf(float x);                    long double sqrtl(long double x);
float       cbrtf(float x);                    long double cbrtl(long double x);
float       powf(float x, float y);            long double powl(long double x, long double y);
float       hypotf(float x, float y);          long double hypotl(long double x, long double y);
float       expf(float x);                     long double expl(long double x);
float       exp2f(float x);                    long double exp2l(long double x);
float       expm1f(float x);                   long double expm1l(long double x);
float       logf(float x);                     long double logl(long double x);
float       log2f(float x);                    long double log2l(long double x);
float       log10f(float x);                   long double log10l(long double x);
float       log1pf(float x);                   long double log1pl(long double x);
float       frexpf(float x, int *exp);         long double frexpl(long double x, int *exp);
float       ldexpf(float x, int n);            long double ldexpl(long double x, int n);
float       modff(float x, float *iptr);       long double modfl(long double x, long double *iptr);
float       scalbnf(float x, int n);           long double scalbnl(long double x, int n);
float       scalblnf(float x, long n);         long double scalblnl(long double x, long n);
int         ilogbf(float x);                   int         ilogbl(long double x);
float       logbf(float x);                    long double logbl(long double x);
float       sinf(float x);                     long double sinl(long double x);
float       cosf(float x);                     long double cosl(long double x);
float       tanf(float x);                     long double tanl(long double x);
float       asinf(float x);                    long double asinl(long double x);
float       acosf(float x);                    long double acosl(long double x);
float       atanf(float x);                    long double atanl(long double x);
float       atan2f(float y, float x);          long double atan2l(long double y, long double x);
float       sinhf(float x);                    long double sinhl(long double x);
float       coshf(float x);                    long double coshl(long double x);
float       tanhf(float x);                    long double tanhl(long double x);
float       asinhf(float x);                   long double asinhl(long double x);
float       acoshf(float x);                   long double acoshl(long double x);
float       atanhf(float x);                   long double atanhl(long double x);
long double fmal(long double x, long double y, long double z);

#endif // _WVMCC_MATH_H
