/* tests/standard/libc/float/flt_true_min.c — *_TRUE_MIN.
 * Catalog: LIBC-float-FLT_TRUE_MIN-01 (ISO C17 5.2.4.2.2p13).
 * Minimum positive floating-point number (subnormal when supported);
 * the standard requires each to be <= 1E-37 and positive, and it cannot
 * exceed the corresponding normalized minimum *_MIN.
 * Verify=exit. Each comparison has floating operands, so it is not an
 * integer constant expression (6.6p6) and cannot be a _Static_assert; it is
 * an arithmetic constant expression (6.6p8), so it initializes a
 * static-storage int at translation time (6.7.9p4) and main checks the
 * values. */
#include <float.h>

static const int ok[] = {
    FLT_TRUE_MIN > 0,           /* FLT_TRUE_MIN must be positive */
    DBL_TRUE_MIN > 0,           /* DBL_TRUE_MIN must be positive */
    LDBL_TRUE_MIN > 0,          /* LDBL_TRUE_MIN must be positive */

    FLT_TRUE_MIN <= 1E-37F,     /* FLT_TRUE_MIN must be <= 1E-37 */
    DBL_TRUE_MIN <= 1E-37,      /* DBL_TRUE_MIN must be <= 1E-37 */
    LDBL_TRUE_MIN <= 1E-37L,    /* LDBL_TRUE_MIN must be <= 1E-37 */

    FLT_TRUE_MIN <= FLT_MIN,    /* FLT_TRUE_MIN <= FLT_MIN */
    DBL_TRUE_MIN <= DBL_MIN,    /* DBL_TRUE_MIN <= DBL_MIN */
    LDBL_TRUE_MIN <= LDBL_MIN,  /* LDBL_TRUE_MIN <= LDBL_MIN */
};

int main(void) {
    for (int i = 0; i < (int)(sizeof ok / sizeof ok[0]); ++i)
        if (ok[i] != 1) return i + 1;
    return 0;
}
