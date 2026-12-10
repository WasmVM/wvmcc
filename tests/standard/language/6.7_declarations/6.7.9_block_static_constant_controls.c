/* 6.7.9_block_static_constant_controls.c — LANG-6.7.9-04 (#259).
 * Verify=exit 0. Controls for 6.7.9_block_static_nonconstant.c: block-scope
 * static scalars whose initializers are constant expressions (6.6) stay
 * accepted, with host cc's values: an enumeration constant, address
 * constants of objects with static storage (a block-scope static, an array
 * element, a member, a string literal, a block-scope extern array, the
 * object being declared), an integer cast to a function pointer, and
 * arithmetic constants; and the address of an
 * ordinary file-scope static object (c15) and of an ordinary object a
 * block-scope extern declares (c16), unlike a _Thread_local one, and of an
 * element of an array a block-scope extern declares (c17, #274). Each
 * check returns its own code. A pointer cast to an integer (c7, `(long)&gv`)
 * was here until #280: it is not a constant expression (6.6p8, p9), so it is
 * row 25 of 6.7.9_block_static_nonconstant.c. */
int ga[3] = { 1, 2, 3 };
struct P { int m; } gs = { 9 };
enum { E = 3 };
int gv = 4;
static int fsv = 6;

int main(void) {
    enum { L = 2 };
    static int sv = 5;
    static int sa[3] = { 6, 7, 8 };
    static int c1 = E + sizeof(int);
    static int *c2 = &sv;
    static int *c3 = sa;
    static int *c4 = &sa[2];
    static int *c5 = &gs.m;
    static const char *c6 = &"abc"[1];
    static void (*c8)(void) = (void (*)(void))16;
    static int c9 = 1 ? 2 : 3;
    static double c10 = 2.5 * 2;
    static int *c11 = ga + 1;
    extern int ga[3];
    static int *c12 = ga;
    static void *c13 = &c13;
    static int c14 = L + 1;
    static int *c15 = &fsv;
    extern int late;
    static int *c16 = &late;
    extern int ea[3];
    static int *c17 = &ea[1];   /* #274: an element of a block-scope extern array */
    if (c1 != 3 + (int)sizeof(int)) return 1;
    if (c2 != &sv || *c2 != 5) return 2;
    if (c3 != sa || *c3 != 6) return 3;
    if (*c4 != 8) return 4;
    if (*c5 != 9) return 5;
    if (*c6 != 'b') return 6;
    if (c8 != (void (*)(void))16) return 8;
    if (c9 != 2) return 9;
    if (c10 != 5.0) return 10;
    if (*c11 != 2) return 11;
    if (c12 != ga) return 12;
    if (c13 != (void *)&c13) return 13;
    if (c14 != 3) return 14;
    if (c15 != &fsv || *c15 != 6) return 15;
    if (c16 != &late || *c16 != 7) return 16;
    if (c17 != &ea[1] || *c17 != 20) return 17;
    return 0;
}

int late = 7;
int ea[3] = { 10, 20, 30 };
