/* 6.7.9_block_static_member_nonconstant.c — LANG-6.7.9-04 (#273).
 * Verify=compile-fail, one test per ROW (-DROW=n). A member's value is not a
 * constant expression (6.6p7-p9), so it cannot initialize a block-scope
 * static (6.7.9p4). Like host cc, the error is at the member name: through
 * `.` and `->`, in a chain of members, in a braced aggregate initializer and
 * inside a cast to the member's own type (rows 1-5). An element of a member
 * array (row 6) and a member array that decays (row 7) are reported at their
 * start, as before #273. Each row is one error.
 * Controls: 6.7.9_block_static_member_constant_controls.c. */
struct P { int m; int arr[2]; } gs = { 1, { 2, 3 } };
struct N { int k; struct P in; } gn;
int main(void) {
    struct P *pp = &gs;
    (void)pp;
#if ROW == 1
    static int v = gs.m;
#elif ROW == 2
    static int v = pp->m;
#elif ROW == 3
    static int v = gn.in.m;
#elif ROW == 4
    static int v[2] = { 1, gs.m };
#elif ROW == 5
    static int v = (int)gs.m;
#elif ROW == 6
    static int v = gs.arr[0];
#elif ROW == 7
    static int *v = pp->arr;
#else
#error "select a row with -DROW=1..7"
#endif
    (void)v;
    return 0;
}
