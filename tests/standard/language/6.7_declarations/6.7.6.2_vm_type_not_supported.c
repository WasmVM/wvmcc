/* #299 — the variably modified types wvmcc does not support
 * (`docs/spec.md`). Each row must be rejected with exactly one error,
 * "variably modified type is not supported here", at the bound.
 *   1      a function definition whose return type is variably modified
 *   2, 3   a block-scope function declaration with such a return type
 *   4      a typedef of such a function type, at block scope
 *   5-7    a type name outside a block: `sizeof` in a file-scope bound,
 *          `_Alignas`, a cast in a file-scope initializer
 *   8, 9   a type name in a parameter list: a prototype's, a definition's
 *   10, 11 the type of `__builtin_offsetof` */
#if ROW == 1
int (*f(int n))[n] { (void)n; return 0; }
#elif ROW == 2
int f(void) { int n = 2; int (*g(void))[n]; (void)g; return 0; }
#elif ROW == 3
int f(void) { int n = 2; extern int (*h(void))[n]; return 0; }
#elif ROW == 4
int f(void) { volatile int n = 3; typedef int (*F(void))[n]; F *pf = 0; return pf ? 1 : 7; }
#elif ROW == 5
int n = 3;
int a[sizeof(int[n])];
#elif ROW == 6
int n = 3;
_Alignas(int[n]) int x;
#elif ROW == 7
int n = 3;
long x = (long)(int (*)[n])0;
#elif ROW == 8
void f(int n, int a[sizeof(int[n])]);
#elif ROW == 9
int f(int n, int (*a)[sizeof(int[n])]) { return (int)sizeof *a; }
#elif ROW == 10
struct S { int a; };
int f(void) { int n = 1; return (int)__builtin_offsetof(struct S[n], a); }
#elif ROW == 11
struct S { int a; int b; };
int f(void) { volatile int n = 3; return (int)__builtin_offsetof(struct S[n], b); }
#endif
