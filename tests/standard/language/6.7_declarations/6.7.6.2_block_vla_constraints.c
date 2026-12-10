/* #293, #294, #295 — block-scope declarations of a variably modified type
 * that C17 forbids. Each row must be rejected with exactly one error.
 *   1, 2  6.7.6.2p2: no static or thread storage duration for a VLA
 *   3, 9  6.7.6.2p2: an identifier with a VM type has no linkage
 *   4     6.7.9p3: a VLA cannot be initialized
 *   10    6.5.1.1p2: no _Generic association of VM type; 11: 6.6p6;
 *   12-15 a VLA typedef: rows 1, #281's member, 10, a VLA compound literal
 * Rows 6-8, rejected until #295, are run rows of 6.7.6.2_block_vla_multidim.c. */
int f(int n) {
#if ROW == 1
    static int a[n];
#elif ROW == 2
    static _Thread_local int a[n];
#elif ROW == 3
    extern int a[n];
#elif ROW == 4
    int a[n] = { 0 };
#elif ROW == 9
    extern int (*p)[n];
#elif ROW == 10
    int (*p)[n] = 0;
    return _Generic(p, int (*)[n]: 1, default: 0);
#elif ROW == 11
    int (*p)[n] = 0;
    enum { E = sizeof *p };
    return E;
#elif ROW == 12
    typedef int T[n];
    static T x;
#elif ROW == 13
    typedef int T[n];
    struct S { T m; } s;
#elif ROW == 14
    typedef int T[n];
    return _Generic(0, T *: 1, default: 0);
#elif ROW == 15
    typedef int T[n];
    return (T){ 0 }[0];
#endif
#if ROW <= 4
    return a[0];
#else
    return 0;
#endif
}
