/* LANG-6.5.3.4-07 — 6.5.3p1 (ISO C17): the operand of _Alignof is a
 * parenthesized type-name; there is no `_Alignof unary-expression` or
 * `_Alignof ( expression )` form. wvmcc reports an expression operand at the
 * _Alignof keyword, where host cc reports it with -pedantic-errors (#258).
 * Compile-fail: each -DROW=n has one such operand. */
struct S { int m; } s;
_Alignas(16) char c16;
long long g;
int arr[4];
int *gp;
int fn(void);
typedef int T;

#if ROW == 1
unsigned long r1 = _Alignof(g);
#elif ROW == 2
unsigned long r2 = _Alignof(c16);
#elif ROW == 3
_Static_assert(_Alignof(c16) == 16, "object");
#elif ROW == 4
_Static_assert(_Alignof(s.m) == 4, "member");
#elif ROW == 5
_Static_assert(_Alignof(arr[0]) == 4, "subscript");
#elif ROW == 6
_Static_assert(_Alignof(*gp) == 4, "indirection");
#elif ROW == 7
_Static_assert(_Alignof((g)) == 8, "parenthesized object");
#elif ROW == 8
_Static_assert(_Alignof(1) == 4, "integer constant");
#elif ROW == 9
_Static_assert(_Alignof("ab") == 1, "string literal");
#elif ROW == 10
_Static_assert(_Alignof((int)g) == 4, "cast");
#elif ROW == 11
_Static_assert(_Alignof(fn()) == 4, "call");
#elif ROW == 12
enum { E1 = _Alignof(g) };
#elif ROW == 13
int bound[_Alignof(g)];
#elif ROW == 14
struct A { _Alignas(_Alignof(g)) char c; };
#elif ROW == 15
_Alignas(_Alignof(c16)) char c2;
#elif ROW == 16
unsigned long b16(void) { long long v = 1; unsigned long a = _Alignof(v); return a; }
#elif ROW == 17
unsigned long b17(void) { T t2 = 0; unsigned long a = _Alignof(t2); return a; }
#elif ROW == 18
void b18(void) { long long v = 1; _Static_assert(_Alignof(v) == 8, "block"); (void)v; }
#elif ROW == 19
unsigned long b19(void) { int T = 1; unsigned long a = _Alignof(T); return a; }
#elif ROW == 20
unsigned long r20 = _Alignof g;
#endif
