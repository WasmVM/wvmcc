/* tests/standard/libc/float/flt_min.c — *_MIN.
 * Catalog: LIBC-float-FLT_MIN-01 (ISO C17 5.2.4.2.2p13).
 * Minimum normalized positive floating-point number; the standard
 * requires each to be <= 1E-37.
 * Verify=exit. Each comparison has floating operands, so it is not an
 * integer constant expression (6.6p6) and cannot be a _Static_assert; it is
 * an arithmetic constant expression (6.6p8), so it initializes a
 * static-storage int at translation time (6.7.9p4) and main checks the
 * values. */
#include <float.h>

static const int ok[] = {
    FLT_MIN <= 1E-37F,          /* FLT_MIN must be <= 1E-37 */
    DBL_MIN <= 1E-37,           /* DBL_MIN must be <= 1E-37 */
    LDBL_MIN <= 1E-37L,         /* LDBL_MIN must be <= 1E-37 */

    FLT_MIN > 0,                /* FLT_MIN must be positive */
    DBL_MIN > 0,                /* DBL_MIN must be positive */
    LDBL_MIN > 0,               /* LDBL_MIN must be positive */
};

int main(void) {
    for (int i = 0; i < (int)(sizeof ok / sizeof ok[0]); ++i)
        if (ok[i] != 1) return i + 1;
    return 0;
}
