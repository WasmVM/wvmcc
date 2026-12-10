/* 6.7.9_block_static_aggregate_nonconstant.c — LANG-6.7.9-04 (#264).
 * Verify=compile-fail, one test per ROW (-DROW=n). Every expression in the
 * braced initializer of a block-scope static or _Thread_local array, struct
 * or union is a constant expression or a string literal (6.7.9p4); one that
 * is not is an error at host cc's line and column, judged as for a scalar
 * (#259), through nested braces, brace elision and designators. One error
 * per initializer, like host cc: row 15 has two non-constant elements and is
 * reported once, at the first. Row 16 initializes a struct element from a
 * struct object. Before #264 every row compiled. */
int gv = 4;
int f(void) { return 1; }
struct P { int m; } gs;
struct Q { int a; int b; };
union U { int i; double d; };
struct S { int a; double b; };
struct S gst = { 7, 8.5 };
_Thread_local int tls = 1;
int main(int argc, char **argv) {
    int lv = 1; int la[3] = { 0 }; static int sv;
    (void)argv; (void)lv; (void)la; (void)sv;
#if ROW == 1
    static int v[2] = { gv, 1 };
#elif ROW == 2
    static int v[2] = { 1, argc };
#elif ROW == 3
    static int v[2] = { 1, gv + 1 };
#elif ROW == 4
    static long v[1] = { (long)gv };
#elif ROW == 5
    static int v[1] = { f() };
#elif ROW == 6
    static int *v[1] = { &lv };
#elif ROW == 7
    static int *v[1] = { (int[]){ 1, 2 } };
#elif ROW == 8
    static int *v[1] = { &tls };
#elif ROW == 9
    static union U v = { gv };
#elif ROW == 10
    static int v[2][2] = { { 1, 2 }, { 3, gv } };
#elif ROW == 11
    static int v[2][2] = { 1, 2, 3, gv };
#elif ROW == 12
    static int v[3] = { [2] = gv };
#elif ROW == 13
    static struct Q v = { gv };
#elif ROW == 14
    static _Thread_local int v[1] = { gv };
#elif ROW == 15
    static int v[3] = { gv, 1, argc + 1 };
#elif ROW == 16
    static struct S v[1] = { gst };
#else
#error "select a row with -DROW=1..16"
#endif
    (void)v;
    return 0;
}
