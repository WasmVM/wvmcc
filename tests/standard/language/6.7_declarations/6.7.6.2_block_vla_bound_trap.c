/* LANG-6.7.6.2-03 (#293, #294) — 6.7.6.2p5: each time a non-constant size
 * expression is evaluated it shall have a value greater than zero; wvmcc
 * traps when it does not (a zero or negative bound, in a declaration or in a
 * `sizeof` type name). Each row must trap before `return 0`. Row 4 (#295):
 * every bound of a multi-dimensional VLA is evaluated, the inner one too.
 * Rows 5 and 6 (#295): so is the bound of a pointer to a VLA, and of a
 * typedef, which allocate nothing. */

static volatile int zero = 0, minus = -1;

int main(void) {
#if ROW == 1
    int a[zero];
    (void)a;
#elif ROW == 2
    int a[minus];
    (void)a;
#elif ROW == 3
    unsigned long s = sizeof(int[zero]);
    (void)s;
#elif ROW == 4
    int a[2][zero];
    (void)a;
#elif ROW == 5
    int (*p)[zero] = 0;
    (void)p;
#elif ROW == 6
    typedef int T[zero];
#endif
    return 0;
}
