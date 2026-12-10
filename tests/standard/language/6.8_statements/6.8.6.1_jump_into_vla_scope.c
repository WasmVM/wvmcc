/* 6.8.6.1_jump_into_vla_scope.c — LANG-6.8.6.1-02 and LANG-6.8.4.2-06 (#297).
 * Verify=compile-fail, one test per ROW (-DROW=n). A goto shall not jump from
 * outside the scope of an identifier with a variably modified type to inside
 * it (6.8.6.1p1), and a switch shall not reach a case or default label inside
 * such a scope from outside it (6.8.4.2p2). The goto rows are diagnosed at the
 * `goto`, the switch rows at the label's keyword, once per offending jump;
 * positions are host cc's (-pedantic-errors). Rows 8 and 9 are controls and
 * live in 6.8.6.1_jump_into_vla_scope_controls.c. Before #297 every row
 * compiled without a diagnostic. */
int f(int n, int x) {
#if ROW == 1
    goto L;                                   /* forward, into a nested block */
    { int a[n]; L: a[0] = 1; return a[0]; }
#elif ROW == 2
    { int a[n]; L: a[0] = 1; if (x) return a[0]; }
    x = 1; goto L;                            /* backward, re-entering */
#elif ROW == 3
    goto L;                                   /* past the declaration, same block */
    int a[n];
    L: return 0;
#elif ROW == 4
    switch (x) { int a[n]; case 1: return 1; }          /* case in the body's scope */
#elif ROW == 5
    switch (x) { case 0: { int a[n]; default: return 2; } }  /* default in a nested scope */
#elif ROW == 6
    goto L;                                   /* into a for whose clause-1 is a VLA */
    for (int a[n]; x; ) { L: return 1; }
#elif ROW == 7
    { int a[n]; goto L; int b[n]; L: return 1; }        /* from a's scope into b's */
#elif ROW == 10
    goto L; goto L;                           /* two offending gotos, two errors */
    { int a[n]; L: return 1; }
#elif ROW == 11
    goto L;                                   /* into an if branch */
    if (x) { int a[n]; L: return 1; }
#elif ROW == 12
    if (x) { int a[n]; a[0] = 1; goto L; }    /* sibling scope: same depth, other VLA */
    { int b[n]; L: b[0] = 2; return b[0]; }
#elif ROW == 13
    goto L;                                   /* into a pointer to a VLA's scope (#295) */
    { int (*p)[n] = 0; L: return p == 0; }
#elif ROW == 14
    switch (x) { int (*p)[n]; case 1: return 1; }       /* a pointer to a VLA (#295) */
#elif ROW == 15
    goto L;                                   /* into a VM typedef's scope (#295) */
    { typedef int T[n]; L: return (int)sizeof(T); }
#endif
    return 0;
}
int main(void) { return f(2, 1); }
