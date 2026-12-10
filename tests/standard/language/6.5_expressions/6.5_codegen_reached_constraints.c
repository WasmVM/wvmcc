/* #324 — constraint violations that Semantic let through to codegen, or that
 * were reported as parse errors. Each row is in an unused static function, so
 * with the AST passes on (the default) the function is removed before codegen;
 * each row must still be rejected with exactly one error.
 *   1-3   an undeclared identifier in an array bound (6.5.1p2): a block-scope
 *         object, a `sizeof` type name, a block-scope typedef
 *   4-6   a call through a pointer to an object type (6.5.2.2p1): `void *`,
 *         `int *`, and `*vp` (type `void`)
 *   7-11  _Alignof of a function type or an incomplete type (6.5.3.4p1):
 *         `int(void)`, a typedef of function type, `void`, `struct X`, `int[]` */
#if ROW == 1
static int f(void) { int a[undecl_n]; return a[0]; }
#elif ROW == 2
static long f(void) { return sizeof(int[undecl_n]); }
#elif ROW == 3
static int f(void) { typedef int T[undecl_n]; return 0; }
#elif ROW == 4
static int f(void *vp) { return vp(); }
#elif ROW == 5
static int f(int *p) { return p(); }
#elif ROW == 6
static int f(void *vp) { return (*vp)(); }
#elif ROW == 7
static long f(void) { return _Alignof(int(void)); }
#elif ROW == 8
typedef int F(void);
static long f(void) { return _Alignof(F); }
#elif ROW == 9
static long f(void) { return _Alignof(void); }
#elif ROW == 10
struct X;
static long f(void) { return _Alignof(struct X); }
#elif ROW == 11
static long f(void) { return _Alignof(int[]); }
#endif
int main(void) { return 0; }
