/*
 * An integer constant expression of type unsigned int is computed modulo
 * 2^32 (6.3.1.3p2, 6.2.5p9), in the type the usual arithmetic conversions
 * give (6.3.1.8). #244: wvmcc's constant evaluator computed every value in
 * 64 bits, so `-1 + 0u` was -1 rather than 4294967295; static initializers,
 * _Static_assert, array sizes, case labels and enumeration constants all
 * saw the wrong value.
 *
 * Expected values are constants; host cc gives the same. Signed rows and a
 * 64-bit unsigned row are controls. The preprocessor computes #if in
 * intmax_t / uintmax_t (6.10.1p4) and must not change: two #if rows.
 */

/* _Static_assert and an array size */
_Static_assert(-1 + 0u == 4294967295u, "unsigned int wraps");
_Static_assert((0u - 1) / 0x10000000u == 15, "unsigned int division");
_Static_assert(-1 == 4294967295u, "-1 converts to unsigned int");
_Static_assert((0u - 1) < 0x100000000LL, "unsigned int converts to long long");

/* enumeration constants */
enum { E1 = (0u - 1) > 0x100000000LL, E2 = (int)((0u - 1) >> 28) };

/* file scope */
long long g1 = -1 + 0u;
long long g2 = ~0u;
long long g3 = -0x80000000;           /* 0x80000000 is unsigned int */
long long g4 = 0xFFFFFFFFu * 2u;
long long g5 = -1 / 2u;               /* -1 converts to 4294967295 first */
long long g6 = 0xFFFFFFFFu << 4;
long long g7 = 1 ? -1 : 2u;           /* the common type is unsigned int */
unsigned long long g8 = 0u - 1;

/* controls: signed, and 64-bit unsigned */
long long c1 = -1 + 0;
long long c2 = -1L + 0u;              /* unsigned int converts to long */
unsigned long long c3 = -1 + 0ul;     /* 64-bit unsigned: all ones */
long long c4 = (unsigned)-1;          /* a cast was already right */

/* the preprocessor: intmax_t / uintmax_t */
#if (0u - 1) > 0x100000000LL
#define PP1 1
#else
#define PP1 0
#endif
#if -1 + 0u == 4294967295u
#define PP2 1
#else
#define PP2 0
#endif

int main(void) {
    static long long s1 = -1 + 0u;
    static long long s2 = 1 ? -1 : 2u;
    static unsigned long long s3 = 0u - 1;
    char a[(0u - 1) / 0x10000000u];

    if (g1 != 4294967295LL) return 1;
    if (g2 != 4294967295LL) return 2;
    if (g3 != 2147483648LL) return 3;
    if (g4 != 4294967294LL) return 4;
    if (g5 != 2147483647LL) return 5;
    if (g6 != 4294967280LL) return 6;
    if (g7 != 4294967295LL) return 7;
    if (g8 != 4294967295ULL) return 8;
    if (s1 != 4294967295LL) return 11;
    if (s2 != 4294967295LL) return 12;
    if (s3 != 4294967295ULL) return 13;
    if (sizeof a != 15) return 14;
    if (E1 != 0) return 15;
    if (E2 != 15) return 16;

    long long x = 4294967295LL;
    switch (x) {
    case -1 + 0u: break;
    default: return 17;
    }

    if (c1 != -1) return 21;
    if (c2 != -1) return 22;
    if (c3 != 18446744073709551615ULL) return 23;
    if (c4 != 4294967295LL) return 24;
    if (PP1 != 1) return 25;
    if (PP2 != 0) return 26;
    return 0;
}
