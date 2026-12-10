/* 6.7.9_static_union_excess.c — LANG-6.7.9-11 (#200).
 * Verify=compile-fail, one test per ROW (-DROW=n), each passing only on
 * "excess elements in initializer". 6.7.9p2: a union has no member after the
 * one a clause initializes, so a value without a designator after the first
 * clause provides a value for no object. File scope. */
struct In { int x, y; };
union U { int a; struct In in; };
union W { int a; long b; };
#if ROW == 1
static union W v = { 1, 2 };                /* a second value */
#elif ROW == 2
static union W v = { .a = 1, 2 };           /* a value after a designated member */
#elif ROW == 3
static union U v = { .in.x = 1, 2, 3 };     /* a value past the chain's member */
#else
#error "select a row with -DROW=1..3"
#endif
int main(void) { return 0; }
