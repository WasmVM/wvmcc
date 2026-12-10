/* 6.7.9_block_static_nonconstant.c — LANG-6.7.9-04 (#259).
 * Verify=compile-fail, one test per ROW (-DROW=n). The initializer of a
 * block-scope static or _Thread_local scalar is a constant expression
 * (6.7.9p4); one that is not is an error at host cc's line and column: the
 * operator of a binary operation, the `(` of a type-changing cast or of a
 * compound literal, otherwise the start of the expression, seen through
 * parentheses and casts to the operand's own type. Each is reported once.
 * Rows 19-22 take the address of a file-scope _Thread_local object, which has
 * thread storage duration, so it is not an address constant (6.6p9); rows
 * 23-24 the same for an object a block-scope extern _Thread_local declares.
 * Before #259 every row compiled and the object was initialized at run time. */
int gv = 4;
int f(void) { return 1; }
struct P { int m; } gs;
_Thread_local int tls = 1;
_Thread_local struct P tst = { 2 };
_Thread_local int tla[3] = { 3, 4, 5 };
int main(int argc, char **argv) {
    int lv = 1; int la[3] = { 0 }; struct P *pp = &gs; static int sv;
    (void)argv; (void)lv; (void)la; (void)pp; (void)sv;
#if ROW == 1
    static int v = gv;
#elif ROW == 2
    static int v = argc;
#elif ROW == 3
    static int v = gv + 1;
#elif ROW == 4
    static int v = (int)gv;
#elif ROW == 5
    static long v = (long)gv;
#elif ROW == 6
    static int v = -gv;
#elif ROW == 7
    static int v = f();
#elif ROW == 8
    static int v = 1 ? gv : 2;
#elif ROW == 9
    static int *v = &lv;
#elif ROW == 10
    static int *v = la;
#elif ROW == 11
    static int *v = &pp->m;
#elif ROW == 12
    static int *v = (int[]){ 1, 2 };
#elif ROW == 13
    static int v = sv;
#elif ROW == 14
    static double v = gv;
#elif ROW == 15
    static _Thread_local int v = gv;
#elif ROW == 16
    static int v = { gv };
#elif ROW == 17
    static int v = (gv, 1);
#elif ROW == 18
    static int v = (int)(gv + 1);
#elif ROW == 19
    static int *v = &tls;
#elif ROW == 20
    static int *v = &tst.m;
#elif ROW == 21
    static int *v = &tla[1];
#elif ROW == 22
    static int *v = tla;
#elif ROW == 23
    extern _Thread_local int etl;
    static int *v = &etl;
#elif ROW == 24
    extern _Thread_local int etla[3];
    static int *v = etla;
#elif ROW == 25
    /* #280: neither arithmetic (6.6p8) nor an address constant (6.6p9). */
    static long v = (long)&gv;
#elif ROW == 26
    /* #274: an element of an array a block-scope extern _Thread_local names. */
    extern _Thread_local int ta[3];
    static int *v = &ta[1];
#else
#error "select a row with -DROW=1..26"
#endif
    (void)v;
    return 0;
}
