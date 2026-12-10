/* tests/standard/libc/setjmp/setjmp_outside_p4.c — LIBC-setjmp-setjmp-03 (#187).
 * Verify=compile-fail, one test per ROW (-DROW=n). Each row puts setjmp in a
 * context 7.13.1.1p4 does not list; p5 makes that undefined, and wvmcc rejects
 * it. Rows 1-10 compiled without a diagnostic before #187; row 11 did before
 * #204, and row 12 was already rejected (kept as a regression row). Row 13
 * could not be parsed before #210 and compiled without a diagnostic before #204. */
#include <setjmp.h>

static jmp_buf env;
static int k = 1;
static int g(int v) { return v; }

int f(void) {
    int r = 0;
#if ROW == 1
    r = setjmp(env);                          /* assignment */
#elif ROW == 2
    return setjmp(env);                       /* return value */
#elif ROW == 3
    r = 1 + setjmp(env);                      /* arithmetic operand */
#elif ROW == 4
    g(setjmp(env));                           /* function argument */
#elif ROW == 5
    if (setjmp(env) == k) r = 1;              /* compared with a non-constant */
#elif ROW == 6
    if (setjmp(env) + 1) r = 1;               /* arithmetic in a controlling expression */
#elif ROW == 7
    for (int i = 0; i < 1; setjmp(env)) i++;  /* third expression of a for */
#elif ROW == 8
    r = (setjmp(env), 1);                     /* comma operand */
#elif ROW == 9
    r = k ? setjmp(env) : 0;                  /* conditional operand */
#elif ROW == 10
    r += setjmp(env);                         /* compound assignment */
#elif ROW == 11
    for (setjmp(env); r < 1; ) r++;           /* for clause-1 expression (#204) */
#elif ROW == 12
    for (int i = setjmp(env); i < 1; i++) r++; /* for clause-1 declaration (#204) */
#elif ROW == 13
    for ((void)setjmp(env); r < 1; ) r++;     /* for clause-1 cast to void (#204, after #210) */
#else
#error "select a row with -DROW=1..13"
#endif
    return r + g(k);
}
