/* 6.7.9_block_scalar_excess.c — LANG-6.7.9-02 (#237).
 * Verify=compile-fail, one test per ROW (-DROW=n). 6.7.9p2, p11: the
 * initializer for a scalar is a single expression, optionally braced; a
 * second value in the braces has no object to initialize. Each row passes
 * only on one error at the first excess value, host cc's line and column;
 * before #237 rows 1-6 and 8 compiled with no diagnostic. Row 7 is a
 * block-scope extern, already an error (6.7.9p5), and must stay one error. */
typedef int T;
int main(void) {
#if ROW == 1
    int v = { 1, 2 };                   /* automatic (the issue's v) */
#elif ROW == 2
    static int v = { 3, 4 };            /* static (the issue's w) */
#elif ROW == 3
    int v = { 1, 2, 3 };                /* two excess values, one error */
#elif ROW == 4
    const int v = { 1, 2 };             /* qualified */
#elif ROW == 5
    int *v = { 0, 0 };                  /* pointer, automatic */
#elif ROW == 6
    static int *v = { 0, 0 };           /* pointer, static */
#elif ROW == 7
    extern int v = { 1, 2 };            /* block extern: the 6.7.9p5 error only */
#elif ROW == 8
    T v = { 1, 2 };                     /* scalar through a typedef-name */
#else
#error "select a row with -DROW=1..8"
#endif
    (void)v;
    return 0;
}
