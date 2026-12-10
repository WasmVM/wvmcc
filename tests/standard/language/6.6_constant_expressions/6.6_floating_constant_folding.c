/* #228 — 6.6p7,p8: an arithmetic constant expression with floating
 * operands (constants, unary + -, binary + - * /, casts between arithmetic
 * types, parentheses) initializes an object with static storage duration.
 * Such an object used to be left 0 unless its initializer was a single
 * constant.
 *
 * Each row is written three times: a file-scope object and a block-scope
 * static (both folded by the compiler) and an automatic object (computed by
 * the generated code at run time). All three must have the expected bits,
 * which are host cc's (Apple clang 21, -std=c17); so translation-time folding
 * matches run-time evaluation bit for bit (6.6p5, 6.6p11, F.8.2).
 *
 * fma1 / fma2: the product rounds to 1, so a*b+c is 0 when the multiply and
 * the add are rounded separately and -2^-54 (double) / -2^-26 (float) when
 * they are fused. wvmcc never contracts (docs/spec.md); the pragma keeps host
 * cc from contracting the automatic copies, so it runs this test too.
 * Verify=exit: 0 on success, otherwise the first failing row's number. */
#pragma STDC FP_CONTRACT OFF
#include <string.h>

typedef float F;
enum { K = 4 };

static double s_d1 = 1.5 * 4.0 + 0.25;
static float s_f1 = 5.0f / 2.0f;
static double s_d2 = (double)5 / 2;
static double s_d3 = (double)(5 / 2);
static double s_d4 = K * 2.5;
static double s_d5 = 'A' + 1.0;
static float s_f2 = (float)(3.0 - 0.5);
static float s_f3 = 0.1f * 3.0f;
static double s_d6 = 0.1f * 3.0f;
static double s_d7 = 0.1 * 3.0;
static float s_f4 = 0.1 * 3.0;
static float s_f5 = 1.0f / 3.0f;
static double s_d8 = 4294967295u + 1.0;
static double s_d9 = -2.5 * -2;
static double s_d10 = 1e308 * 10.0;
static double s_d11 = 1.0 / 0.0;
static double s_d12 = 18446744073709551615u + 0.0;
static float s_f6 = 16777217 + 0.0f;
static float s_f7 = (float)16777217.0;
static double s_d13 = 1.0 / 3.0;
static double s_d14 = 7 / 2;
static double s_fma1 = (1.0 + 0x1p-27) * (1.0 - 0x1p-27) + -1.0;
static float s_fma2 = (1.0f + 0x1p-13f) * (1.0f - 0x1p-13f) + -1.0f;
static double s_tdf = (F)0.1 * 3;
static int s_i1 = (int)(2.5 * 3.0);
static int s_i2 = 2.5 * 3.0;
static int s_i3 = (int)(2.5 * 3.0) + 1;
static int s_i4 = -7.9;
static unsigned char s_uc = 200.7;
static _Bool s_bo = 0.5;
static long long s_ll = 1e18 * 2;
static unsigned long s_ul = 1.5e19;
static double s_c1 = 2.5;
static float s_c2 = -1.25f;
static double s_c3 = 7;
static int s_c4 = 6 * 7;

static unsigned long long bits(const void *p, size_t n)
{
    unsigned long long b = 0;
    memcpy(&b, p, n);
    return b;
}

#define ROW(n, T, E, want)                                                \
    do {                                                                  \
        T a = E;                                                          \
        static T ls = E;                                                  \
        ++row;                                                            \
        if (bits(&s_##n, sizeof s_##n) != want##ull) return row;          \
        if (bits(&ls, sizeof ls) != want##ull) return row;                \
        if (bits(&a, sizeof a) != want##ull) return row;                  \
    } while (0)

/* The same without the automatic copy: converting a double to _Bool in an
 * initializer or an assignment gives 0 for 0.5 at run time (#233; an
 * explicit cast is right), so only the two folded copies are checked here. */
#define ROW_FOLDED(n, T, E, want)                                         \
    do {                                                                  \
        static T ls = E;                                                  \
        ++row;                                                            \
        if (bits(&s_##n, sizeof s_##n) != want##ull) return row;          \
        if (bits(&ls, sizeof ls) != want##ull) return row;                \
    } while (0)

int main(void)
{
    int row = 0;
    ROW(d1, double, 1.5 * 4.0 + 0.25, 0x4019000000000000);
    ROW(f1, float, 5.0f / 2.0f, 0x40200000);
    ROW(d2, double, (double)5 / 2, 0x4004000000000000);
    ROW(d3, double, (double)(5 / 2), 0x4000000000000000);
    ROW(d4, double, K * 2.5, 0x4024000000000000);
    ROW(d5, double, 'A' + 1.0, 0x4050800000000000);
    ROW(f2, float, (float)(3.0 - 0.5), 0x40200000);
    ROW(f3, float, 0.1f * 3.0f, 0x3e99999a);
    ROW(d6, double, 0.1f * 3.0f, 0x3fd3333340000000);
    ROW(d7, double, 0.1 * 3.0, 0x3fd3333333333334);
    ROW(f4, float, 0.1 * 3.0, 0x3e99999a);
    ROW(f5, float, 1.0f / 3.0f, 0x3eaaaaab);
    ROW(d8, double, 4294967295u + 1.0, 0x41f0000000000000);
    ROW(d9, double, -2.5 * -2, 0x4014000000000000);
    ROW(d10, double, 1e308 * 10.0, 0x7ff0000000000000);
    ROW(d11, double, 1.0 / 0.0, 0x7ff0000000000000);
    ROW(d12, double, 18446744073709551615u + 0.0, 0x43f0000000000000);
    ROW(f6, float, 16777217 + 0.0f, 0x4b800000);
    ROW(f7, float, (float)16777217.0, 0x4b800000);
    ROW(d13, double, 1.0 / 3.0, 0x3fd5555555555555);
    ROW(d14, double, 7 / 2, 0x4008000000000000);
    ROW(fma1, double, (1.0 + 0x1p-27) * (1.0 - 0x1p-27) + -1.0, 0x0);
    ROW(fma2, float, (1.0f + 0x1p-13f) * (1.0f - 0x1p-13f) + -1.0f, 0x0);
    ROW(tdf, double, (F)0.1 * 3, 0x3fd3333340000000);
    ROW(i1, int, (int)(2.5 * 3.0), 0x7);
    ROW(i2, int, 2.5 * 3.0, 0x7);
    ROW(i3, int, (int)(2.5 * 3.0) + 1, 0x8);
    ROW(i4, int, -7.9, 0xfffffff9);
    ROW(uc, unsigned char, 200.7, 0xc8);
    ROW_FOLDED(bo, _Bool, 0.5, 0x1);
    ROW(ll, long long, 1e18 * 2, 0x1bc16d674ec80000);
    ROW(ul, unsigned long, 1.5e19, 0xd02ab486cedc0000);
    ROW(c1, double, 2.5, 0x4004000000000000);
    ROW(c2, float, -1.25f, 0xbfa00000);
    ROW(c3, double, 7, 0x401c000000000000);
    ROW(c4, int, 6 * 7, 0x2a);
    return 0;
}
