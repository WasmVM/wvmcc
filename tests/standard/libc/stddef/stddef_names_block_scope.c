/* tests/standard/libc/stddef/stddef_names_block_scope.c — #174 (e). Verify=exit.
 * 7.19p2: size_t, ptrdiff_t and wchar_t are types; 7.1.3p1 reserves the
 * identifiers a header declares with file scope only at file scope, so a
 * block-scope object may use these names, hiding the type in that block
 * only. R1-R3 failed before #174 (e), when <stddef.h> defined them as
 * macros; R4-R7 already worked and guard the types' widths. One row per line. */
#include <stddef.h>

static size_t big(void) { return (size_t)1 << 40; }

int main(void) {
    { int size_t = 3; if (size_t != 3) return 1; } { size_t after = (size_t)1 << 35; if (after >> 35 != 1) return 11; } /* R1 */
    { int wchar_t = 4; if (wchar_t != 4) return 2; } { wchar_t after = -2; if (after != -2) return 12; }                    /* R2 */
    { int ptrdiff_t = 5; if (ptrdiff_t != 5) return 3; } { ptrdiff_t after = -((ptrdiff_t)1 << 36); if (after >= 0) return 13; } /* R3 */
    { size_t s = big(); if (sizeof(size_t) != 8 || s >> 40 != 1) return 4; }                       /* R4 */
    { size_t a[2] = { (size_t)3 << 33, 1 }; if (a[0] >> 33 != 3) return 5; }                       /* R5 */
    { int v[4]; ptrdiff_t d = &v[3] - &v[0]; if (sizeof(ptrdiff_t) != 8 || d != 3) return 6; }    /* R6 */
    { wchar_t w = -1; if (sizeof(wchar_t) != 4 || w >= 0) return 7; }                              /* R7 */
    return 0;
}
