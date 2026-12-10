// #176: the float (`f`) and long double (`l`) forms of the <math.h> functions
// (7.12.4-7.12.13), except the erf/erfc/lgamma/tgamma group (catalog-deferred)
// and fmaf, which math.c already defines.
//
// long double is binary64 in wvmcc, the same format as double (float.h,
// TypeMap), so each `l` form calls its double function and returns exactly
// what it returns.
//
// Each `f` form widens its arguments to double, calls the double function and
// narrows the result. Widening is exact, and the double functions set errno
// for domain and pole errors and for double overflow (7.12.1, MATH_ERRNO).
// narrowf() adds the one case that is new for float: a finite double result
// beyond the float range overflows on narrowing, which is a range error
// (7.12.1p5). nextafterf and nexttowardf step by one *float* representation,
// so they work on the float bit pattern instead of going through double.
// No ULP bound is claimed (docs/spec.md).
#include <math.h>
#include <errno.h>
#include <string.h>

typedef unsigned int u32;

static float narrowf(double r) {
    float f = (float)r;
    if (__isinf((double)f) && __isfinite(r)) errno = ERANGE;   // 7.12.1p5
    return f;
}

// One argument, floating result.
#define FL1(fn)                                                         \
    float fn##f(float x) { return narrowf(fn((double)x)); }             \
    long double fn##l(long double x) { return fn((double)x); }

FL1(fabs)
FL1(ceil)
FL1(floor)
FL1(trunc)
FL1(round)
FL1(nearbyint)
FL1(rint)
FL1(sqrt)
FL1(cbrt)
FL1(exp)
FL1(exp2)
FL1(expm1)
FL1(log)
FL1(log2)
FL1(log10)
FL1(log1p)
FL1(logb)
FL1(sin)
FL1(cos)
FL1(tan)
FL1(asin)
FL1(acos)
FL1(atan)
FL1(sinh)
FL1(cosh)
FL1(tanh)
FL1(asinh)
FL1(acosh)
FL1(atanh)

// Two arguments, floating result.
#define FL2(fn)                                                                   \
    float fn##f(float x, float y) { return narrowf(fn((double)x, (double)y)); }   \
    long double fn##l(long double x, long double y) { return fn((double)x, (double)y); }

FL2(copysign)
FL2(fmax)
FL2(fmin)
FL2(fdim)
FL2(fmod)
FL2(remainder)
FL2(pow)
FL2(hypot)
FL2(atan2)

// Integer results: the double function rounds or classifies the widened value.
#define FLI(rt, fn)                                                     \
    rt fn##f(float x) { return fn((double)x); }                         \
    rt fn##l(long double x) { return fn((double)x); }

FLI(long, lround)
FLI(long long, llround)
FLI(long, lrint)
FLI(long long, llrint)
FLI(int, ilogb)

float nanf(const char *tagp) { return (float)nan(tagp); }
long double nanl(const char *tagp) { return nan(tagp); }

float frexpf(float x, int *exp) { return (float)frexp((double)x, exp); }
long double frexpl(long double x, int *exp) { return frexp((double)x, exp); }

float ldexpf(float x, int n) { return narrowf(ldexp((double)x, n)); }
long double ldexpl(long double x, int n) { return ldexp((double)x, n); }

float scalbnf(float x, int n) { return narrowf(scalbn((double)x, n)); }
long double scalbnl(long double x, int n) { return scalbn((double)x, n); }

float scalblnf(float x, long n) { return narrowf(scalbln((double)x, n)); }
long double scalblnl(long double x, long n) { return scalbln((double)x, n); }

float modff(float x, float *iptr) {
    double ip;
    float r = (float)modf((double)x, &ip);
    *iptr = (float)ip;
    return r;
}
long double modfl(long double x, long double *iptr) {
    double ip;
    double r = modf((double)x, &ip);
    *iptr = ip;
    return r;
}

float remquof(float x, float y, int *quo) { return (float)remquo((double)x, (double)y, quo); }
long double remquol(long double x, long double y, int *quo) { return remquo((double)x, (double)y, quo); }

long double fmal(long double x, long double y, long double z) {
    return fma((double)x, (double)y, (double)z);
}

// 7.12.11.3/7.12.11.4: the next representable *float* after x toward y.
// Parameters are copied to locals before their bits are taken.
static u32 fbits(float x) { float y = x; u32 u; memcpy(&u, &y, 4); return u; }
static float fof(u32 u) { u32 v = u; float x; memcpy(&x, &v, 4); return x; }

static float step_toward(float x, double y) {
    if (x == 0.0f)                         // the smallest subnormal toward y
        return fof((y < 0.0 ? 0x80000000u : 0u) | 1u);
    u32 a = fbits(x);
    // Incrementing the magnitude bits moves away from zero (toward ±inf).
    if (((double)x > 0.0) == (y > (double)x)) a += 1; else a -= 1;
    return fof(a);
}

float nextafterf(float x, float y) {
    if (__isnan((double)x) || __isnan((double)y)) return (float)__wvmcc_nan();
    if (x == y) return y;                  // includes ±0 == ∓0
    return step_toward(x, (double)y);
}
long double nextafterl(long double x, long double y) { return nextafter((double)x, (double)y); }

float nexttowardf(float x, long double y) {
    if (__isnan((double)x) || __isnan((double)y)) return (float)__wvmcc_nan();
    if ((double)x == (double)y) return (float)y;
    return step_toward(x, (double)y);
}
long double nexttowardl(long double x, long double y) { return nextafter((double)x, (double)y); }
