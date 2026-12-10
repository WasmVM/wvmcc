/* tests/standard/libc/float/flt_epsilon.c — *_EPSILON.
 * Catalog: LIBC-float-FLT_EPSILON-01 (ISO C17 5.2.4.2.2p13).
 * Difference between 1 and the least value greater than 1 representable
 * in the type. Standard maximums: FLT_EPSILON <= 1E-5,
 * DBL_EPSILON <= 1E-9, LDBL_EPSILON <= 1E-9.
 * Verify=exit. Each comparison has floating operands, so it is not an
 * integer constant expression (6.6p6) and cannot be a _Static_assert; it is
 * an arithmetic constant expression (6.6p8), so it initializes a
 * static-storage int at translation time (6.7.9p4) and main checks the
 * values. */
#include <float.h>

static const int ok[] = {
    FLT_EPSILON <= 1E-5F,       /* FLT_EPSILON must be <= 1E-5 */
    DBL_EPSILON <= 1E-9,        /* DBL_EPSILON must be <= 1E-9 */
    LDBL_EPSILON <= 1E-9L,      /* LDBL_EPSILON must be <= 1E-9 */

    FLT_EPSILON > 0,            /* FLT_EPSILON must be positive */
    DBL_EPSILON > 0,            /* DBL_EPSILON must be positive */
    LDBL_EPSILON > 0,           /* LDBL_EPSILON must be positive */

    /* 1 + EPSILON must be distinguishable from 1 in the type. */
    1.0F + FLT_EPSILON > 1.0F,  /* 1+FLT_EPSILON > 1 */
    1.0 + DBL_EPSILON > 1.0,    /* 1+DBL_EPSILON > 1 */
    1.0L + LDBL_EPSILON > 1.0L, /* 1+LDBL_EPSILON > 1 */
};

int main(void) {
    for (int i = 0; i < (int)(sizeof ok / sizeof ok[0]); ++i)
        if (ok[i] != 1) return i + 1;
    return 0;
}
