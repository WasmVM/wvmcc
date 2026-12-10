/* tests/standard/libc/float/flt_max.c — *_MAX.
 * Catalog: LIBC-float-FLT_MAX-01 (ISO C17 5.2.4.2.2p12).
 * Maximum representable finite floating-point number; the standard
 * requires each to be >= 1E37.
 * Verify=exit. Each comparison has floating operands, so it is not an
 * integer constant expression (6.6p6) and cannot be a _Static_assert; it is
 * an arithmetic constant expression (6.6p8), so it initializes a
 * static-storage int at translation time (6.7.9p4) and main checks the
 * values. */
#include <float.h>

static const int ok[] = {
    FLT_MAX >= 1E37F,           /* FLT_MAX must be >= 1E37 */
    DBL_MAX >= 1E37,            /* DBL_MAX must be >= 1E37 */
    LDBL_MAX >= 1E37L,          /* LDBL_MAX must be >= 1E37 */

    /* 6.2.5p10: value-set nesting float <= double <= long double. */
    DBL_MAX >= FLT_MAX,         /* DBL_MAX >= FLT_MAX */
    LDBL_MAX >= DBL_MAX,        /* LDBL_MAX >= DBL_MAX */
};

int main(void) {
    for (int i = 0; i < (int)(sizeof ok / sizeof ok[0]); ++i)
        if (ok[i] != 1) return i + 1;
    return 0;
}
